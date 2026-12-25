/* mkstemp, fchmod, utimensat, strdup are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "web/cache.h"

#include "ctui.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* 2 added where a redirect led; 1's entries still read */
#define MAGIC "ctui-wm-cache 2\n"
#define MAGIC1 "ctui-wm-cache 1\n"

int ctui_wm_cache_dir(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CACHE_HOME");
  const char *home = getenv("HOME");
  int written = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-wm/web", xdg)
                : home && home[0]
                    ? snprintf(out, cap, "%s/.cache/ctui-wm/web", home)
                    : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

/* url's file in dir: FNV-1a 64 of the URL */
static int path_of(const char *dir, const char *url, char *out, size_t cap) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (const unsigned char *c = (const unsigned char *)url; *c; c++) {
    h = (h ^ *c) * 0x100000001b3ULL;
  }

  int written = snprintf(out, cap, "%s/%016llx", dir, (unsigned long long)h);
  return written > 0 && (size_t)written < cap ? 0 : -1;
}

/* dir and its parents made (0700: what was fetched is the user's) */
static int mkdirs(const char *dir) {
  char path[4096];
  size_t len = strlen(dir);

  if (len >= sizeof path) {
    return -1;
  }

  memcpy(path, dir, len + 1);
  for (size_t i = 1; i <= len; i++) {
    if (path[i] == '/' || path[i] == '\0') {
      char ch = path[i];
      path[i] = '\0';

      if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
      }

      path[i] = ch;
    }
  }

  return 0;
}

void ctui_wm_cache_cached_free(CTUI_WM_CACHED *cached) {
  free(cached->body);
  free(cached->where);
  memset(cached, 0, sizeof *cached);
}

/* the next header line of an entry (up to '\n') copied into out */
static int field(const char **cur_at, const char *end, char *out, size_t cap) {
  const char *newline = memchr(*cur_at, '\n', (size_t)(end - *cur_at));
  if (!newline || (size_t)(newline - *cur_at) >= cap) {
    return -1;
  }

  memcpy(out, *cur_at, (size_t)(newline - *cur_at));
  out[newline - *cur_at] = '\0';
  *cur_at = newline + 1;

  return 0;
}

int ctui_wm_cache_get(const char *dir, const char *url,
                      CTUI_WM_CACHED *cached) {
  memset(cached, 0, sizeof *cached);
  char path[4200];

  if (path_of(dir, url, path, sizeof path) != 0) {
    return 0;
  }

  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return 0;
  }

  struct stat file_info;
  char *buf = NULL;
  size_t size = 0;

  if (fstat(fd, &file_info) == 0 && file_info.st_size > 0 &&
      (buf = malloc((size_t)file_info.st_size + 1)) != NULL) {
    ssize_t got;
    while (size < (size_t)file_info.st_size &&
           (got = read(fd, buf + size, (size_t)file_info.st_size - size)) > 0) {
      size += (size_t)got;
    }
  }

  close(fd);
  if (!buf) {
    return 0;
  }

  const char *cur = buf;
  const char *end = buf + size;
  char entry_url[4096 + 256];
  char where[4096 + 256] = "";
  char num[2][32];
  int is_v2 =
      size >= sizeof MAGIC - 1 && memcmp(buf, MAGIC, sizeof MAGIC - 1) == 0;

  if (size < sizeof MAGIC - 1 ||
      (!is_v2 && memcmp(buf, MAGIC1, sizeof MAGIC1 - 1) != 0) ||
      (cur += sizeof MAGIC - 1,
       field(&cur, end, entry_url, sizeof entry_url)) != 0 ||
      strcmp(entry_url, url) != 0 ||
      field(&cur, end, cached->etag, sizeof cached->etag) ||
      field(&cur, end, cached->modified, sizeof cached->modified) ||
      field(&cur, end, cached->type, sizeof cached->type) ||
      (is_v2 && field(&cur, end, where, sizeof where)) ||
      field(&cur, end, num[0], sizeof num[0]) ||
      field(&cur, end, num[1], sizeof num[1]) || cur >= end || *cur != '\n') {
    free(buf);
    memset(cached, 0, sizeof *cached);
    return 0;
  }

  cur++;
  if (where[0] && (cached->where = strdup(where)) == NULL) {
    free(buf);
    memset(cached, 0, sizeof *cached);
    return 0;
  }

  cached->fetched = strtoll(num[0], NULL, 10);
  cached->max_age = strtoll(num[1], NULL, 10);
  /* the body moved to the buffer's start */
  cached->len = (size_t)(end - cur);
  memmove(buf, cur, cached->len);
  buf[cached->len] = '\0';
  cached->body = buf;
  utimensat(AT_FDCWD, path, NULL, 0);

  return 1;
}

static int clean(const char *text) { return !strpbrk(text, "\r\n"); }

int ctui_wm_cache_put(const char *dir, const char *url,
                      const CTUI_WM_CACHED *cached) {
  char path[4200];
  char tmp[4200];

  if (!clean(url) || !clean(cached->etag) || !clean(cached->modified) ||
      !clean(cached->type) || (cached->where && !clean(cached->where)) ||
      path_of(dir, url, path, sizeof path) != 0 ||
      snprintf(tmp, sizeof tmp, "%s/.put-XXXXXX", dir) >= (int)sizeof tmp) {
    return -1;
  }

  if (mkdirs(dir) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:WEB] - cache: can't make %s: %s\n", dir,
              strerror(errno));
    return -1;
  }

  int fd = mkstemp(tmp);
  if (fd < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:WEB] - cache: %s: %s\n", tmp, strerror(errno));
    return -1;
  }

  FILE *file = fdopen(fd, "wb");
  if (!file) {
    close(fd);
    unlink(tmp);
    return -1;
  }

  fprintf(file, MAGIC "%s\n%s\n%s\n%s\n%s\n%lld\n%lld\n\n", url, cached->etag,
          cached->modified, cached->type, cached->where ? cached->where : "",
          cached->fetched, cached->max_age);
  if (cached->len) {
    fwrite(cached->body, 1, cached->len, file);
  }

  int bad = ferror(file);
  if (fclose(file) != 0 || bad || rename(tmp, path) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:WEB] - cache: writing %s failed\n", path);
    unlink(tmp);
    return -1;
  }

  return 0;
}

int ctui_wm_cache_fresh(const CTUI_WM_CACHED *cached, long long now) {
  return cached->max_age > 0 && now >= cached->fetched &&
         now - cached->fetched < cached->max_age;
}

typedef struct {
  char name[32];
  long long size, used;
} ENTRY;

static int by_use(const void *a, const void *b) {
  const ENTRY *entry = a;
  const ENTRY *other = b;
  long long x = entry->used;
  long long y = other->used;

  return x != y ? (x < y ? -1 : 1) : strcmp(entry->name, other->name);
}

int ctui_wm_cache_trim(const char *dir, long long cap) {
  DIR *folder = opendir(dir);
  int fd = folder ? dirfd(folder) : -1;

  if (fd < 0) {
    if (folder) {
      closedir(folder);
    }

    return 0;
  }

  ENTRY *entry = NULL;
  size_t count = 0;
  size_t ecap = 0;
  long long total = 0;

  for (struct dirent *dir_entry; (dir_entry = readdir(folder));) {
    struct stat file_info;
    /* entries only: their names are 16 hex digits */
    if (strlen(dir_entry->d_name) != 16 ||
        strspn(dir_entry->d_name, "0123456789abcdef") != 16 ||
        fstatat(fd, dir_entry->d_name, &file_info, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(file_info.st_mode)) {
      continue;
    }

    if (count == ecap) {
      ecap = ecap ? ecap * 2 : 64;
      ENTRY *grown = realloc(entry, ecap * sizeof *entry);

      if (!grown) {
        break;
      }

      entry = grown;
    }

    snprintf(entry[count].name, sizeof entry[count].name, "%s",
             dir_entry->d_name);
    entry[count].size = (long long)file_info.st_size;
    entry[count].used = (long long)file_info.st_mtime;
    total += entry[count].size;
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
