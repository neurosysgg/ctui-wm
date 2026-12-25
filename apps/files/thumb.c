/* previews: the thumbnail cache (thumb.h) */
#define _GNU_SOURCE

#include "thumb.h"

#include "ops.h"

#include "base/md5.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* --- the cache --- */

int ctui_wm_files_png_text(const char *png, const char *key, char *out,
                           size_t cap) {
  FILE *file = fopen(png, "rb");
  if (!file) {
    return -1;
  }

  unsigned char sig[8];
  int rc = -1;
  size_t len = strlen(key);

  if (fread(sig, 1, 8, file) != 8 || memcmp(sig, "\x89PNG\r\n\x1a\n", 8)) {
    fclose(file);
    return -1;
  }

  for (;;) {
    unsigned char hdr[8];
    if (fread(hdr, 1, 8, file) != 8) {
      break;
    }

    uint32_t chunk_len = (uint32_t)hdr[0] << 24 | (uint32_t)hdr[1] << 16 |
                         (uint32_t)hdr[2] << 8 | hdr[3];
    if (!memcmp(hdr + 4, "IEND", 4) || chunk_len > (1u << 24)) {
      break;
    }

    if (!memcmp(hdr + 4, "tEXt", 4) && chunk_len > len && chunk_len < 8192) {
      char buf[8192];
      if (fread(buf, 1, chunk_len, file) != chunk_len) {
        break;
      }

      if (!memcmp(buf, key, len) && buf[len] == '\0') {
        snprintf(out, cap, "%.*s", (int)(chunk_len - len - 1), buf + len + 1);
        rc = 0;
        break;
      }

      fseek(file, 4, SEEK_CUR); /* the CRC */
    }

    else if (fseek(file, (long)chunk_len + 4, SEEK_CUR) != 0) {
      break;
    }
  }

  fclose(file);
  return rc;
}

int ctui_wm_files_thumb_kind(const char *type) {
  if (!strcmp(type, "image/svg+xml")) {
    return 's';
  }

  if (!strncmp(type, "image/", 6)) {
    return 'i';
  }

  if (!strcmp(type, "application/pdf")) {
    return 'p';
  }

  if (!strncmp(type, "video/", 6)) {
    return 'v';
  }

  if (!strncmp(type, "audio/", 6)) {
    return 'a';
  }

  return 0;
}

static void thumb_name(const char *path, char out[37]) {
  char uri[PATH_MAX * 3 + 16];
  char md5[33];

  ctui_wm_files_uri(path, uri, sizeof uri);
  ctui_wm_md5_hex(uri, strlen(uri), md5);
  snprintf(out, 37, "%s.png", md5);
}

int ctui_wm_files_thumb_find(const char *cache, const char *path, time_t mtime,
                             char *out, size_t cap) {
  static const char *const SIZES[] = {"xx-large", "x-large", "large", "normal"};
  char name[37];
  char want[32];
  char got[32];

  thumb_name(path, name);
  snprintf(want, sizeof want, "%lld", (long long)mtime);

  for (size_t i = 0; i < sizeof SIZES / sizeof *SIZES; i++) {
    char text[PATH_MAX + 64];
    snprintf(text, sizeof text, "%s/%s/%s", cache, SIZES[i], name);

    if (ctui_wm_files_png_text(text, "Thumb::MTime", got, sizeof got) == 0 &&
        !strcmp(got, want) && strlen(text) < cap) {
      snprintf(out, cap, "%s", text);
      return 0;
    }
  }

  return -1;
}

int ctui_wm_files_thumb_target(const char *cache, const char *path, char *out,
                               size_t cap) {
  char dir[PATH_MAX + 16];
  char name[37];

  snprintf(dir, sizeof dir, "%s/x-large", cache);
  for (char *cur = dir + 1; *cur; cur++) {
    /* mkdir -p, 0700 as the spec says */
    if (*cur == '/') {
      *cur = '\0';
      mkdir(dir, 0700);
      *cur = '/';
    }
  }

  if (mkdir(dir, 0700) != 0 && errno != EEXIST) {
    return -1;
  }

  thumb_name(path, name);
  int written = snprintf(out, cap, "%s/%s", dir, name);
  return written < 0 || (size_t)written >= cap ? -1 : 0;
}

/* the args: $1 file, $2 target, $3 URI (% doubled for magick's -set),
 * $4 mtime, $5 kind, $6 px. Written to a temp file next to the target,
 * tagged, renamed in: a thumbnail is never seen half made. */
static const char SCRIPT[] =
    "umask 077\n"
    "src=$1 out=$2 uri=$3 mt=$4 kind=$5 px=$6\n"
    "tmp=\"$out.$$.tmp.png\"\n"
    "case $kind in\n"
    "s) rsvg-convert -w \"$px\" -h \"$px\" -a -f png -o \"$tmp\" \"$src\" ;;\n"
    "p) pdftoppm -png -singlefile -scale-to \"$px\" -f 1 -l 1 \"$src\" "
    "\"${tmp%.png}\" ;;\n"
    "v) ffmpeg -v error -nostdin -y -ss 3 -i \"$src\" -frames:v 1 -vf "
    "\"scale='min($px,iw)':-2\" \"$tmp\" && [ -s \"$tmp\" ] ||\n"
    "   ffmpeg -v error -nostdin -y -i \"$src\" -frames:v 1 -vf "
    "\"scale='min($px,iw)':-2\" \"$tmp\" ;;\n"
    "*) magick \"$src[0]\" -auto-orient -thumbnail \"${px}x${px}>\" "
    "\"png:$tmp\" ;;\n"
    "esac || { rm -f \"$tmp\"; exit 1; }\n"
    "magick \"$tmp\" -set Thumb::URI \"$uri\" -set Thumb::MTime \"$mt\" "
    "-set Software ctui-files \"png:$tmp.2\" && mv -f \"$tmp.2\" \"$out\"\n"
    "r=$?\n"
    "rm -f \"$tmp\" \"$tmp.2\"\n"
    "exit $r\n";

char **ctui_wm_files_thumb_argv(const char *path, int kind, time_t mtime,
                                const char *target) {
  if (!kind || kind == 'a') {
    return NULL;
  }

  char uri[PATH_MAX * 3 + 16];
  char esc[PATH_MAX * 6 + 32];
  char mtime_text[32];
  char key[2] = {(char)kind, 0};
  ctui_wm_files_uri(path, uri, sizeof uri);
  size_t off = 0;

  for (const char *text = uri; *text && off + 2 < sizeof esc; text++) {
    esc[off++] = *text;
    if (*text == '%') {
      esc[off++] = '%';
    }
  }

  esc[off] = '\0';
  snprintf(mtime_text, sizeof mtime_text, "%lld", (long long)mtime);
  char px[16];
  snprintf(px, sizeof px, "%d", CTUI_WM_FILES_THUMB_PX);
  const char *args[] = {"sh", "-c",       SCRIPT, "thumb", path, target,
                        esc,  mtime_text, key,    px,      NULL};
  size_t len = sizeof args / sizeof *args;
  char **argv = calloc(len, sizeof *argv);

  for (size_t i = 0; i + 1 < len; i++) {
    argv[i] = strdup(args[i]);
  }

  return argv;
}

void ctui_wm_files_thumb_argv_free(char **argv) {
  for (int i = 0; argv && argv[i]; i++) {
    free(argv[i]);
  }

  free(argv);
}

char **ctui_wm_files_thumb_argv_self(const char *self, const char *path,
                                     time_t mtime, const char *target) {
  char mtime_text[32];
  snprintf(mtime_text, sizeof mtime_text, "%lld", (long long)mtime);
  const char *args[] = {self, "--thumb", path, target, mtime_text, NULL};
  size_t len = sizeof args / sizeof *args;
  char **argv = calloc(len, sizeof *argv);

  for (size_t i = 0; argv && i + 1 < len; i++) {
    argv[i] = strdup(args[i]);
  }

  return argv;
}

/* the file's bytes, mapped (a RAW is tens of MB: not copied) */
static const void *map_file(const char *path, size_t *len, char *err,
                            size_t err_cap) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  struct stat file_info;
  int bad = fd < 0 || fstat(fd, &file_info) != 0;

  if (bad || file_info.st_size <= 0) {
    snprintf(err, err_cap, "%s: %s", path, bad ? strerror(errno) : "empty");
    if (fd >= 0) {
      close(fd);
    }

    return NULL;
  }

  void *mapped =
      mmap(NULL, (size_t)file_info.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);

  if (mapped == MAP_FAILED) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    return NULL;
  }

  *len = (size_t)file_info.st_size;
  return mapped;
}

int ctui_wm_files_thumb_make(const CTUI_WM_PIX_OPS *ops, const char *path,
                             time_t mtime, const char *target, char *err,
                             size_t err_cap) {
  size_t len = 0;
  const void *data = map_file(path, &len, err, err_cap);

  if (!data) {
    return -1;
  }

  int rc = ctui_wm_files_thumb_make_data(ops, data, len, path, mtime, target,
                                         err, err_cap);
  munmap((void *)data, len);
  return rc;
}

int ctui_wm_files_thumb_make_data(const CTUI_WM_PIX_OPS *ops, const void *data,
                                  size_t len, const char *path, time_t mtime,
                                  const char *target, char *err,
                                  size_t err_cap) {
  unsigned char *rgba = NULL;
  int w = 0;
  int h = 0;
  int rc = ops->thumb(data, len, CTUI_WM_FILES_THUMB_PX, &rgba, &w, &h, NULL,
                      NULL, err, err_cap);

  if (rc != 0) {
    return -1;
  }

  char uri[PATH_MAX * 3 + 16];
  char mtime_text[32];

  ctui_wm_files_uri(path, uri, sizeof uri);
  snprintf(mtime_text, sizeof mtime_text, "%lld", (long long)mtime);
  const char *text[] = {"Thumb::URI", uri,        "Thumb::MTime",
                        mtime_text,   "Software", "ctui-files",
                        NULL};
  unsigned char *png = NULL;
  size_t plen = 0;

  rc = ops->png(rgba, w, h, text, &png, &plen, err, err_cap);
  free(rgba);

  if (rc != 0) {
    return -1;
  }

  /* never seen half made: a temp file next to it, renamed in (0600, as
   * the spec says) */
  char tmp[PATH_MAX + 32];
  snprintf(tmp, sizeof tmp, "%s.%ld.tmp.png", target, (long)getpid());
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  size_t done = 0;

  while (fd >= 0 && done < plen) {
    ssize_t sent = write(fd, png + done, plen - done);
    if (sent < 0 && errno == EINTR) {
      continue;
    }

    if (sent <= 0) {
      break;
    }

    done += (size_t)sent;
  }

  free(png);
  int ok = fd >= 0 && done == plen;

  if (fd >= 0 && close(fd) != 0) {
    ok = 0;
  }

  if (ok && rename(tmp, target) != 0) {
    ok = 0;
  }

  if (!ok) {
    snprintf(err, err_cap, "%s: %s", fd < 0 ? tmp : target, strerror(errno));
    if (fd >= 0) {
      unlink(tmp);
    }

    return -1;
  }

  return 0;
}

/* a number as short as it reads: 4 -> "4", 5.6 -> "5.6" */
static void short_num(double value, char *out, size_t cap) {
  snprintf(out, cap, "%.1f", value);
  size_t len = strlen(out);

  if (len > 2 && !strcmp(out + len - 2, ".0")) {
    out[len - 2] = '\0';
  }
}

int ctui_wm_files_photo_line(const char *meta_json, char *out, size_t cap) {
  char err[64];
  CTUI_JSON *root = ctui_json_parse(meta_json, err, sizeof err);
  const CTUI_JSON *member = root ? ctui_json_get(root, "summary") : NULL;

  out[0] = '\0';
  if (!member) {
    ctui_json_free(root);
    return -1;
  }

  size_t off = 0;
  int parts = 0;
#define PART(...)                                                              \
  do {                                                                         \
    if (off < cap) {                                                           \
      int wrote_ = snprintf(out + off, cap - off, "%s", parts++ ? "  " : "");  \
      off += wrote_ > 0 ? (size_t)wrote_ : 0;                                  \
    }                                                                          \
    if (off < cap) {                                                           \
      int wrote_ = snprintf(out + off, cap - off, __VA_ARGS__);                \
      off += wrote_ > 0 ? (size_t)wrote_ : 0;                                  \
    }                                                                          \
  } while (0)
  const char *make = ctui_json_str(ctui_json_get(member, "make"), NULL);
  const char *model = ctui_json_str(ctui_json_get(member, "model"), NULL);

  if (model) {
    /* "Canon" + "Canon EOS R5": once; "NIKON CORPORATION" + "NIKON Z 6" */
    size_t w = make ? strcspn(make, " ") : 0;
    if (make && w && strncasecmp(model, make, w) != 0) {
      PART("%.*s %s", (int)w, make, model);
    }

    else {
      PART("%s", model);
    }
  }

  const char *lens = ctui_json_str(ctui_json_get(member, "lens_model"), NULL);
  if (lens) {
    PART("%s", lens);
  }

  double value = ctui_json_num(ctui_json_get(member, "exposure_time"), 0);
  char num[32];

  if (value > 0 && value < 0.5) {
    PART("1/%.0f s", 1 / value);
  }

  else if (value > 0) {
    short_num(value, num, sizeof num);
    PART("%s s", num);
  }

  double fn = ctui_json_num(ctui_json_get(member, "f_number"), 0);
  if (fn > 0) {
    short_num(fn, num, sizeof num);
    PART("f/%s", num);
  }

  double iso = ctui_json_num(ctui_json_get(member, "iso"), 0);
  if (iso > 0) {
    PART("ISO %.0f", iso);
  }

  double number = ctui_json_num(ctui_json_get(member, "focal_length"), 0);
  if (number > 0) {
    short_num(number, num, sizeof num);
    PART("%s mm", num);
  }

  const CTUI_JSON *dt = ctui_json_get(member, "capture_time");
  double y = ctui_json_num(ctui_json_get(dt, "year"), 0);

  if (y > 0) {
    PART("%04.0f-%02.0f-%02.0f %02.0f:%02.0f", y,
         ctui_json_num(ctui_json_get(dt, "month"), 0),
         ctui_json_num(ctui_json_get(dt, "day"), 0),
         ctui_json_num(ctui_json_get(dt, "hour"), 0),
         ctui_json_num(ctui_json_get(dt, "minute"), 0));
  }
#undef PART
  ctui_json_free(root);
  return parts ? 0 : -1;
}

int ctui_wm_files_photo_info(const CTUI_WM_PIX_OPS *ops, const char *path,
                             char *out, size_t cap) {
  char err[256];
  size_t len = 0;
  const void *data = map_file(path, &len, err, sizeof err);

  if (!data) {
    return -1;
  }

  char *json = ops->meta_json(data, len, err, sizeof err);
  munmap((void *)data, len);
  int rc = json ? ctui_wm_files_photo_line(json, out, cap) : -1;

  free(json);
  return rc;
}
