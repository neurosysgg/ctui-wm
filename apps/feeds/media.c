/* ctui-feeds' downloaded episodes (media.h) */
/* utimensat, strcasecmp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "media.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

int ctui_wm_feeds_media_dir(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-feeds/media", xdg)
          : home && home[0]
              ? snprintf(out, cap, "%s/.cache/ctui-feeds/media", home)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* an extension for type ("audio/mpeg" -> "mp3"), NULL if unknown */
static const char *ext_of(const char *type) {
  static const char *const map[][2] = {
      {"audio/mpeg", "mp3"},  {"audio/mp3", "mp3"},   {"audio/x-m4a", "m4a"},
      {"audio/mp4", "m4a"},   {"audio/aac", "aac"},   {"audio/ogg", "ogg"},
      {"audio/opus", "opus"}, {"audio/flac", "flac"}, {"audio/x-flac", "flac"},
      {"audio/wav", "wav"},   {"audio/x-wav", "wav"}, {"video/mp4", "mp4"},
      {"video/webm", "webm"}};
  for (size_t i = 0; type && i < sizeof map / sizeof *map; i++) {
    size_t l = strlen(map[i][0]);
    if (!strncasecmp(type, map[i][0], l) && (!type[l] || type[l] == ';')) {
      return map[i][1];
    }
  }
  return NULL;
}

int ctui_wm_feeds_media_path(const char *dir, const char *url, const char *type,
                             char *out, size_t cap) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (const unsigned char *c = (const unsigned char *)url; *c; c++) {
    h = (h ^ *c) * 0x100000001b3ULL;
  }
  /* the last path segment: after the host, before ?/# */
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  size_t end = strcspn(p, "?#");
  const char *seg = p;
  for (size_t i = 0; i < end; i++) {
    if (p[i] == '/') {
      seg = p + i + 1;
    }
  }
  size_t sl = (size_t)(p + end - seg);
  if (seg == p) {
    sl = 0; /* no path: only a host */
  }
  char name[72];
  size_t n = 0;
  for (size_t i = 0; i < sl && n < 60; i++) {
    unsigned char c = (unsigned char)seg[i];
    name[n++] = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '-' ||
                        c == '_'
                    ? (char)c
                    : '_';
  }
  while (n && name[n - 1] == '.') {
    n--;
  }
  name[n] = '\0';
  if (!n) {
    snprintf(name, sizeof name, "episode");
  }
  const char *dot = strrchr(name, '.');
  const char *ext = !dot || !dot[1] ? ext_of(type) : NULL;
  int w = snprintf(out, cap, "%s/%016llx-%s%s%s", dir, (unsigned long long)h,
                   name, ext ? "." : "", ext ? ext : "");
  return w > 0 && (size_t)w < cap ? 0 : -1;
}

int ctui_wm_feeds_media_state(const char *path, long long *size) {
  struct stat st;
  char part[4200];
  if (size) {
    *size = 0;
  }
  if (stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
    if (size) {
      *size = (long long)st.st_size;
    }
    return CTUI_WM_FEEDS_MEDIA_DONE;
  }
  snprintf(part, sizeof part, "%s.part", path);
  if (stat(part, &st) == 0 && S_ISREG(st.st_mode)) {
    if (size) {
      *size = (long long)st.st_size;
    }
    return CTUI_WM_FEEDS_MEDIA_PART;
  }
  return CTUI_WM_FEEDS_MEDIA_NONE;
}

int ctui_wm_feeds_media_remove(const char *path) {
  char part[4200];
  snprintf(part, sizeof part, "%s.part", path);
  return (unlink(path) == 0) + (unlink(part) == 0);
}

void ctui_wm_feeds_media_touch(const char *path) {
  utimensat(AT_FDCWD, path, NULL, 0);
}

typedef struct {
  char name[256];
  long long size, used;
} ENTRY;

static int by_use(const void *a, const void *b) {
  const ENTRY *x = a, *y = b;
  return x->used != y->used ? (x->used > y->used) - (x->used < y->used)
                            : strcmp(x->name, y->name);
}

/* a download's file name: 16 hex digits, then '-' */
static int ours(const char *name) {
  return strlen(name) > 17 && strspn(name, "0123456789abcdef") == 16 &&
         name[16] == '-';
}

int ctui_wm_feeds_media_trim(const char *dir, long long cap, const char *keep) {
  DIR *d = opendir(dir);
  int fd = d ? dirfd(d) : -1;
  if (fd < 0) {
    if (d) {
      closedir(d);
    }
    return 0;
  }
  const char *kb = keep ? strrchr(keep, '/') : NULL;
  kb = kb ? kb + 1 : keep;
  size_t kl = kb ? strlen(kb) : 0;
  ENTRY *e = NULL;
  size_t n = 0, ecap = 0;
  long long total = 0;
  for (struct dirent *de; (de = readdir(d));) {
    struct stat st;
    if (!ours(de->d_name) || strlen(de->d_name) >= sizeof e->name ||
        fstatat(fd, de->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(st.st_mode)) {
      continue;
    }
    total += (long long)st.st_size;
    /* keep and its .part: counted, never removed */
    if (kl && !strncmp(de->d_name, kb, kl) &&
        (!de->d_name[kl] || !strcmp(de->d_name + kl, ".part"))) {
      continue;
    }
    if (n == ecap) {
      ecap = ecap ? ecap * 2 : 32;
      ENTRY *ne = realloc(e, ecap * sizeof *e);
      if (!ne) {
        break;
      }
      e = ne;
    }
    snprintf(e[n].name, sizeof e[n].name, "%s", de->d_name);
    e[n].size = (long long)st.st_size;
    e[n].used =
        (long long)(st.st_atime > st.st_mtime ? st.st_atime : st.st_mtime);
    n++;
  }
  if (n) {
    qsort(e, n, sizeof *e, by_use);
  }
  int removed = 0;
  for (size_t i = 0; i < n && total > cap; i++) {
    if (unlinkat(fd, e[i].name, 0) == 0) {
      total -= e[i].size;
      removed++;
    }
  }
  closedir(d);
  free(e);
  return removed;
}

int ctui_wm_feeds_media_ours(const char *path) {
  static const char *const exts[] = {"mp3",  "ogg",  "oga",
                                     "opus", "flac", "wav"};
  const char *dot = strrchr(path, '.');
  const char *slash = strrchr(path, '/');
  if (!dot || (slash && dot < slash)) {
    return 0;
  }
  for (size_t i = 0; i < sizeof exts / sizeof *exts; i++) {
    if (!strcasecmp(dot + 1, exts[i])) {
      return 1;
    }
  }
  return 0;
}
