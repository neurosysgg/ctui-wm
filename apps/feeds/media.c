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
  const char *xdg = getenv("XDG_CACHE_HOME");
  const char *home = getenv("HOME");
  int written =
      xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-feeds/media", xdg)
      : home && home[0] ? snprintf(out, cap, "%s/.cache/ctui-feeds/media", home)
                        : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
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
    size_t len = strlen(map[i][0]);
    if (!strncasecmp(type, map[i][0], len) &&
        (!type[len] || type[len] == ';')) {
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
  const char *found = strstr(url, "://");
  found = found ? found + 3 : url;
  size_t end = strcspn(found, "?#");
  const char *seg = found;

  for (size_t i = 0; i < end; i++) {
    if (found[i] == '/') {
      seg = found + i + 1;
    }
  }

  size_t suffix_len = (size_t)(found + end - seg);
  if (seg == found) {
    suffix_len = 0; /* no path: only a host */
  }

  char name[72];
  size_t count = 0;

  for (size_t i = 0; i < suffix_len && count < 60; i++) {
    unsigned char ch = (unsigned char)seg[i];
    name[count++] = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                            (ch >= '0' && ch <= '9') || ch == '.' ||
                            ch == '-' || ch == '_'
                        ? (char)ch
                        : '_';
  }

  while (count && name[count - 1] == '.') {
    count--;
  }

  name[count] = '\0';
  if (!count) {
    snprintf(name, sizeof name, "episode");
  }

  const char *dot = strrchr(name, '.');
  const char *ext = !dot || !dot[1] ? ext_of(type) : NULL;
  int w = snprintf(out, cap, "%s/%016llx-%s%s%s", dir, (unsigned long long)h,
                   name, ext ? "." : "", ext ? ext : "");

  return w > 0 && (size_t)w < cap ? 0 : -1;
}

int ctui_wm_feeds_media_state(const char *path, long long *size) {
  struct stat file_info;
  char part[4200];

  if (size) {
    *size = 0;
  }

  if (stat(path, &file_info) == 0 && S_ISREG(file_info.st_mode)) {
    if (size) {
      *size = (long long)file_info.st_size;
    }

    return CTUI_WM_FEEDS_MEDIA_DONE;
  }

  snprintf(part, sizeof part, "%s.part", path);
  if (stat(part, &file_info) == 0 && S_ISREG(file_info.st_mode)) {
    if (size) {
      *size = (long long)file_info.st_size;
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
  const ENTRY *x = a;
  const ENTRY *y = b;
  return x->used != y->used ? (x->used > y->used) - (x->used < y->used)
                            : strcmp(x->name, y->name);
}

/* a download's file name: 16 hex digits, then '-' */
static int ours(const char *name) {
  return strlen(name) > 17 && strspn(name, "0123456789abcdef") == 16 &&
         name[16] == '-';
}

int ctui_wm_feeds_media_trim(const char *dir, long long cap, const char *keep) {
  DIR *folder = opendir(dir);
  int fd = folder ? dirfd(folder) : -1;

  if (fd < 0) {
    if (folder) {
      closedir(folder);
    }

    return 0;
  }

  const char *kb = keep ? strrchr(keep, '/') : NULL;
  kb = kb ? kb + 1 : keep;
  size_t len = kb ? strlen(kb) : 0;
  ENTRY *entry = NULL;
  size_t count = 0;
  size_t ecap = 0;
  long long total = 0;

  for (struct dirent *dir_entry; (dir_entry = readdir(folder));) {
    struct stat file_info;
    if (!ours(dir_entry->d_name) ||
        strlen(dir_entry->d_name) >= sizeof entry->name ||
        fstatat(fd, dir_entry->d_name, &file_info, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(file_info.st_mode)) {
      continue;
    }

    total += (long long)file_info.st_size;
    /* keep and its .part: counted, never removed */
    if (len && !strncmp(dir_entry->d_name, kb, len) &&
        (!dir_entry->d_name[len] ||
         !strcmp(dir_entry->d_name + len, ".part"))) {
      continue;
    }

    if (count == ecap) {
      ecap = ecap ? ecap * 2 : 32;
      ENTRY *grown = realloc(entry, ecap * sizeof *entry);

      if (!grown) {
        break;
      }

      entry = grown;
    }

    snprintf(entry[count].name, sizeof entry[count].name, "%s",
             dir_entry->d_name);
    entry[count].size = (long long)file_info.st_size;
    entry[count].used = (long long)(file_info.st_atime > file_info.st_mtime
                                        ? file_info.st_atime
                                        : file_info.st_mtime);
    count++;
  }

  if (count) {
    qsort(entry, count, sizeof *entry, by_use);
  }

  int removed = 0;
  for (size_t i = 0; i < count && total > cap; i++) {
    if (unlinkat(fd, entry[i].name, 0) == 0) {
      total -= entry[i].size;
      removed++;
    }
  }

  closedir(folder);
  free(entry);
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
