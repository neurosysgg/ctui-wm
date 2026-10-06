/* previews: the thumbnail cache (thumb.h) */
#define _GNU_SOURCE

#include "thumb.h"

#include "ops.h"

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

/* --- md5 (RFC 1321), for the cache's names --- */

static const uint32_t MD5_K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a,
    0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
    0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
    0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8,
    0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
    0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
    0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92,
    0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
    0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
static const int MD5_R[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

static void md5_block(uint32_t h[4], const unsigned char *p) {
  uint32_t w[16];
  for (int i = 0; i < 16; i++) {
    w[i] = (uint32_t)p[i * 4] | (uint32_t)p[i * 4 + 1] << 8 |
           (uint32_t)p[i * 4 + 2] << 16 | (uint32_t)p[i * 4 + 3] << 24;
  }
  uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
  for (int i = 0; i < 64; i++) {
    uint32_t f;
    int g;
    if (i < 16) {
      f = (b & c) | (~b & d);
      g = i;
    } else if (i < 32) {
      f = (d & b) | (~d & c);
      g = (5 * i + 1) % 16;
    } else if (i < 48) {
      f = b ^ c ^ d;
      g = (3 * i + 5) % 16;
    } else {
      f = c ^ (b | ~d);
      g = (7 * i) % 16;
    }
    uint32_t t = d;
    d = c;
    c = b;
    uint32_t x = a + f + MD5_K[i] + w[g];
    b = b + (x << MD5_R[i] | x >> (32 - MD5_R[i]));
    a = t;
  }
  h[0] += a;
  h[1] += b;
  h[2] += c;
  h[3] += d;
}

void ctui_wm_files_md5_hex(const void *data, size_t len, char out[33]) {
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  const unsigned char *p = data;
  size_t full = len / 64 * 64;
  for (size_t i = 0; i < full; i += 64) {
    md5_block(h, p + i);
  }
  unsigned char tail[128] = {0};
  size_t rest = len - full;
  memcpy(tail, p + full, rest);
  tail[rest] = 0x80;
  size_t blocks = rest + 9 <= 64 ? 1 : 2;
  uint64_t bits = (uint64_t)len * 8;
  for (int i = 0; i < 8; i++) {
    tail[blocks * 64 - 8 + i] = (unsigned char)(bits >> (8 * i));
  }
  for (size_t b = 0; b < blocks; b++) {
    md5_block(h, tail + b * 64);
  }
  static const char hex[] = "0123456789abcdef";
  for (int i = 0; i < 16; i++) {
    unsigned char byte = (unsigned char)(h[i / 4] >> (8 * (i % 4)));
    out[i * 2] = hex[byte >> 4];
    out[i * 2 + 1] = hex[byte & 15];
  }
  out[32] = '\0';
}

/* --- the cache --- */

int ctui_wm_files_png_text(const char *png, const char *key, char *out,
                           size_t cap) {
  FILE *f = fopen(png, "rb");
  if (!f) {
    return -1;
  }
  unsigned char sig[8];
  int rc = -1;
  size_t kl = strlen(key);
  if (fread(sig, 1, 8, f) != 8 || memcmp(sig, "\x89PNG\r\n\x1a\n", 8)) {
    fclose(f);
    return -1;
  }
  for (;;) {
    unsigned char hdr[8];
    if (fread(hdr, 1, 8, f) != 8) {
      break;
    }
    uint32_t n = (uint32_t)hdr[0] << 24 | (uint32_t)hdr[1] << 16 |
                 (uint32_t)hdr[2] << 8 | hdr[3];
    if (!memcmp(hdr + 4, "IEND", 4) || n > (1u << 24)) {
      break;
    }
    if (!memcmp(hdr + 4, "tEXt", 4) && n > kl && n < 8192) {
      char buf[8192];
      if (fread(buf, 1, n, f) != n) {
        break;
      }
      if (!memcmp(buf, key, kl) && buf[kl] == '\0') {
        snprintf(out, cap, "%.*s", (int)(n - kl - 1), buf + kl + 1);
        rc = 0;
        break;
      }
      fseek(f, 4, SEEK_CUR); /* the CRC */
    } else if (fseek(f, (long)n + 4, SEEK_CUR) != 0) {
      break;
    }
  }
  fclose(f);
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
  return 0;
}

static void thumb_name(const char *path, char out[37]) {
  char uri[PATH_MAX * 3 + 16], md5[33];
  ctui_wm_files_uri(path, uri, sizeof uri);
  ctui_wm_files_md5_hex(uri, strlen(uri), md5);
  snprintf(out, 37, "%s.png", md5);
}

int ctui_wm_files_thumb_find(const char *cache, const char *path, time_t mtime,
                             char *out, size_t cap) {
  static const char *const SIZES[] = {"xx-large", "x-large", "large", "normal"};
  char name[37], want[32], got[32];
  thumb_name(path, name);
  snprintf(want, sizeof want, "%lld", (long long)mtime);
  for (size_t i = 0; i < sizeof SIZES / sizeof *SIZES; i++) {
    char p[PATH_MAX + 64];
    snprintf(p, sizeof p, "%s/%s/%s", cache, SIZES[i], name);
    if (ctui_wm_files_png_text(p, "Thumb::MTime", got, sizeof got) == 0 &&
        !strcmp(got, want) && strlen(p) < cap) {
      snprintf(out, cap, "%s", p);
      return 0;
    }
  }
  return -1;
}

int ctui_wm_files_thumb_target(const char *cache, const char *path, char *out,
                               size_t cap) {
  char dir[PATH_MAX + 16], name[37];
  snprintf(dir, sizeof dir, "%s/x-large", cache);
  for (char *p = dir + 1; *p; p++) { /* mkdir -p, 0700 as the spec says */
    if (*p == '/') {
      *p = '\0';
      mkdir(dir, 0700);
      *p = '/';
    }
  }
  if (mkdir(dir, 0700) != 0 && errno != EEXIST) {
    return -1;
  }
  thumb_name(path, name);
  int n = snprintf(out, cap, "%s/%s", dir, name);
  return n < 0 || (size_t)n >= cap ? -1 : 0;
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
  if (!kind) {
    return NULL;
  }
  char uri[PATH_MAX * 3 + 16], esc[PATH_MAX * 6 + 32], mt[32],
      k[2] = {(char)kind, 0};
  ctui_wm_files_uri(path, uri, sizeof uri);
  size_t o = 0;
  for (const char *s = uri; *s && o + 2 < sizeof esc; s++) {
    esc[o++] = *s;
    if (*s == '%') {
      esc[o++] = '%';
    }
  }
  esc[o] = '\0';
  snprintf(mt, sizeof mt, "%lld", (long long)mtime);
  char px[16];
  snprintf(px, sizeof px, "%d", CTUI_WM_FILES_THUMB_PX);
  const char *args[] = {"sh", "-c", SCRIPT, "thumb", path, target,
                        esc,  mt,   k,      px,      NULL};
  size_t n = sizeof args / sizeof *args;
  char **argv = calloc(n, sizeof *argv);
  for (size_t i = 0; i + 1 < n; i++) {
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
  char mt[32];
  snprintf(mt, sizeof mt, "%lld", (long long)mtime);
  const char *args[] = {self, "--thumb", path, target, mt, NULL};
  size_t n = sizeof args / sizeof *args;
  char **argv = calloc(n, sizeof *argv);
  for (size_t i = 0; argv && i + 1 < n; i++) {
    argv[i] = strdup(args[i]);
  }
  return argv;
}

/* the file's bytes, mapped (a RAW is tens of MB: not copied) */
static const void *map_file(const char *path, size_t *len, char *err,
                            size_t err_cap) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  struct stat st;
  int bad = fd < 0 || fstat(fd, &st) != 0;
  if (bad || st.st_size <= 0) {
    snprintf(err, err_cap, "%s: %s", path, bad ? strerror(errno) : "empty");
    if (fd >= 0) {
      close(fd);
    }
    return NULL;
  }
  void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (m == MAP_FAILED) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    return NULL;
  }
  *len = (size_t)st.st_size;
  return m;
}

int ctui_wm_files_thumb_make(const CTUI_WM_PIX_OPS *pix, const char *path,
                             time_t mtime, const char *target, char *err,
                             size_t err_cap) {
  size_t len = 0;
  const void *data = map_file(path, &len, err, err_cap);
  if (!data) {
    return -1;
  }
  unsigned char *rgba = NULL;
  int w = 0, h = 0;
  int rc = pix->thumb(data, len, CTUI_WM_FILES_THUMB_PX, &rgba, &w, &h, NULL,
                      NULL, err, err_cap);
  munmap((void *)data, len);
  if (rc != 0) {
    return -1;
  }
  char uri[PATH_MAX * 3 + 16], mt[32];
  ctui_wm_files_uri(path, uri, sizeof uri);
  snprintf(mt, sizeof mt, "%lld", (long long)mtime);
  const char *text[] = {"Thumb::URI", uri, "Thumb::MTime", mt, "Software",
                        "ctui-files", NULL};
  unsigned char *png = NULL;
  size_t plen = 0;
  rc = pix->png(rgba, w, h, text, &png, &plen, err, err_cap);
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
    ssize_t k = write(fd, png + done, plen - done);
    if (k < 0 && errno == EINTR) {
      continue;
    }
    if (k <= 0) {
      break;
    }
    done += (size_t)k;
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
static void short_num(double v, char *out, size_t cap) {
  snprintf(out, cap, "%.1f", v);
  size_t n = strlen(out);
  if (n > 2 && !strcmp(out + n - 2, ".0")) {
    out[n - 2] = '\0';
  }
}

int ctui_wm_files_photo_line(const char *meta_json, char *out, size_t cap) {
  char err[64];
  CTUI_JSON *root = ctui_json_parse(meta_json, err, sizeof err);
  const CTUI_JSON *m = root ? ctui_json_get(root, "summary") : NULL;
  out[0] = '\0';
  if (!m) {
    ctui_json_free(root);
    return -1;
  }
  size_t o = 0;
  int parts = 0;
#define PART(...)                                                              \
  do {                                                                         \
    if (o < cap) {                                                             \
      int k_ = snprintf(out + o, cap - o, "%s", parts++ ? "  " : "");          \
      o += k_ > 0 ? (size_t)k_ : 0;                                            \
    }                                                                          \
    if (o < cap) {                                                             \
      int k_ = snprintf(out + o, cap - o, __VA_ARGS__);                        \
      o += k_ > 0 ? (size_t)k_ : 0;                                            \
    }                                                                          \
  } while (0)
  const char *make = ctui_json_str(ctui_json_get(m, "make"), NULL);
  const char *model = ctui_json_str(ctui_json_get(m, "model"), NULL);
  if (model) {
    /* "Canon" + "Canon EOS R5": once; "NIKON CORPORATION" + "NIKON Z 6" */
    size_t w = make ? strcspn(make, " ") : 0;
    if (make && w && strncasecmp(model, make, w) != 0) {
      PART("%.*s %s", (int)w, make, model);
    } else {
      PART("%s", model);
    }
  }
  const char *lens = ctui_json_str(ctui_json_get(m, "lens_model"), NULL);
  if (lens) {
    PART("%s", lens);
  }
  double t = ctui_json_num(ctui_json_get(m, "exposure_time"), 0);
  char num[32];
  if (t > 0 && t < 0.5) {
    PART("1/%.0f s", 1 / t);
  } else if (t > 0) {
    short_num(t, num, sizeof num);
    PART("%s s", num);
  }
  double fn = ctui_json_num(ctui_json_get(m, "f_number"), 0);
  if (fn > 0) {
    short_num(fn, num, sizeof num);
    PART("f/%s", num);
  }
  double iso = ctui_json_num(ctui_json_get(m, "iso"), 0);
  if (iso > 0) {
    PART("ISO %.0f", iso);
  }
  double fl = ctui_json_num(ctui_json_get(m, "focal_length"), 0);
  if (fl > 0) {
    short_num(fl, num, sizeof num);
    PART("%s mm", num);
  }
  const CTUI_JSON *dt = ctui_json_get(m, "capture_time");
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

int ctui_wm_files_photo_info(const CTUI_WM_PIX_OPS *pix, const char *path,
                             char *out, size_t cap) {
  char err[256];
  size_t len = 0;
  const void *data = map_file(path, &len, err, sizeof err);
  if (!data) {
    return -1;
  }
  char *json = pix->meta_json(data, len, err, sizeof err);
  munmap((void *)data, len);
  int rc = json ? ctui_wm_files_photo_line(json, out, cap) : -1;
  free(json);
  return rc;
}
