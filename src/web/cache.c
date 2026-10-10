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
  const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-wm/web", xdg)
          : home && home[0] ? snprintf(out, cap, "%s/.cache/ctui-wm/web", home)
                            : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* url's file in dir: FNV-1a 64 of the URL */
static int path_of(const char *dir, const char *url, char *out, size_t cap) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (const unsigned char *c = (const unsigned char *)url; *c; c++) {
    h = (h ^ *c) * 0x100000001b3ULL;
  }
  int n = snprintf(out, cap, "%s/%016llx", dir, (unsigned long long)h);
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* dir and its parents made (0700: what was fetched is the user's) */
static int mkdirs(const char *dir) {
  char p[4096];
  size_t n = strlen(dir);
  if (n >= sizeof p) {
    return -1;
  }
  memcpy(p, dir, n + 1);
  for (size_t i = 1; i <= n; i++) {
    if (p[i] == '/' || p[i] == '\0') {
      char c = p[i];
      p[i] = '\0';
      if (mkdir(p, 0700) != 0 && errno != EEXIST) {
        return -1;
      }
      p[i] = c;
    }
  }
  return 0;
}

void ctui_wm_cache_cached_free(CTUI_WM_CACHED *c) {
  free(c->body);
  free(c->where);
  memset(c, 0, sizeof *c);
}

/* the next header line of an entry (up to '\n') copied into out */
static int field(const char **p, const char *end, char *out, size_t cap) {
  const char *nl = memchr(*p, '\n', (size_t)(end - *p));
  if (!nl || (size_t)(nl - *p) >= cap) {
    return -1;
  }
  memcpy(out, *p, (size_t)(nl - *p));
  out[nl - *p] = '\0';
  *p = nl + 1;
  return 0;
}

int ctui_wm_cache_get(const char *dir, const char *url, CTUI_WM_CACHED *c) {
  memset(c, 0, sizeof *c);
  char path[4200];
  if (path_of(dir, url, path, sizeof path) != 0) {
    return 0;
  }
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return 0;
  }
  struct stat st;
  char *buf = NULL;
  size_t n = 0;
  if (fstat(fd, &st) == 0 && st.st_size > 0 &&
      (buf = malloc((size_t)st.st_size + 1)) != NULL) {
    ssize_t r;
    while (n < (size_t)st.st_size &&
           (r = read(fd, buf + n, (size_t)st.st_size - n)) > 0) {
      n += (size_t)r;
    }
  }
  close(fd);
  if (!buf) {
    return 0;
  }
  const char *p = buf, *end = buf + n;
  char u[4096 + 256], where[4096 + 256] = "", num[2][32];
  int v2 = n >= sizeof MAGIC - 1 && memcmp(buf, MAGIC, sizeof MAGIC - 1) == 0;
  if (n < sizeof MAGIC - 1 ||
      (!v2 && memcmp(buf, MAGIC1, sizeof MAGIC1 - 1) != 0) ||
      (p += sizeof MAGIC - 1, field(&p, end, u, sizeof u)) != 0 ||
      strcmp(u, url) != 0 || field(&p, end, c->etag, sizeof c->etag) ||
      field(&p, end, c->modified, sizeof c->modified) ||
      field(&p, end, c->type, sizeof c->type) ||
      (v2 && field(&p, end, where, sizeof where)) ||
      field(&p, end, num[0], sizeof num[0]) ||
      field(&p, end, num[1], sizeof num[1]) || p >= end || *p != '\n') {
    free(buf);
    memset(c, 0, sizeof *c);
    return 0;
  }
  p++;
  if (where[0] && (c->where = strdup(where)) == NULL) {
    free(buf);
    memset(c, 0, sizeof *c);
    return 0;
  }
  c->fetched = strtoll(num[0], NULL, 10);
  c->max_age = strtoll(num[1], NULL, 10);
  /* the body moved to the buffer's start */
  c->len = (size_t)(end - p);
  memmove(buf, p, c->len);
  buf[c->len] = '\0';
  c->body = buf;
  utimensat(AT_FDCWD, path, NULL, 0);
  return 1;
}

static int clean(const char *s) { return !strpbrk(s, "\r\n"); }

int ctui_wm_cache_put(const char *dir, const char *url,
                      const CTUI_WM_CACHED *c) {
  char path[4200], tmp[4200];
  if (!clean(url) || !clean(c->etag) || !clean(c->modified) ||
      !clean(c->type) || (c->where && !clean(c->where)) ||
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
  FILE *f = fdopen(fd, "wb");
  if (!f) {
    close(fd);
    unlink(tmp);
    return -1;
  }
  fprintf(f, MAGIC "%s\n%s\n%s\n%s\n%s\n%lld\n%lld\n\n", url, c->etag,
          c->modified, c->type, c->where ? c->where : "", c->fetched,
          c->max_age);
  if (c->len) {
    fwrite(c->body, 1, c->len, f);
  }
  int bad = ferror(f);
  if (fclose(f) != 0 || bad || rename(tmp, path) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:WEB] - cache: writing %s failed\n", path);
    unlink(tmp);
    return -1;
  }
  return 0;
}

int ctui_wm_cache_fresh(const CTUI_WM_CACHED *c, long long now) {
  return c->max_age > 0 && now >= c->fetched && now - c->fetched < c->max_age;
}

typedef struct {
  char name[32];
  long long size, used;
} ENTRY;

static int by_use(const void *a, const void *b) {
  const ENTRY *p = a, *q = b;
  long long x = p->used, y = q->used;
  return x != y ? (x < y ? -1 : 1) : strcmp(p->name, q->name);
}

int ctui_wm_cache_trim(const char *dir, long long cap) {
  DIR *d = opendir(dir);
  int fd = d ? dirfd(d) : -1;
  if (fd < 0) {
    if (d) {
      closedir(d);
    }
    return 0;
  }
  ENTRY *e = NULL;
  size_t n = 0, ecap = 0;
  long long total = 0;
  for (struct dirent *de; (de = readdir(d));) {
    struct stat st;
    /* entries only: their names are 16 hex digits */
    if (strlen(de->d_name) != 16 ||
        strspn(de->d_name, "0123456789abcdef") != 16 ||
        fstatat(fd, de->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(st.st_mode)) {
      continue;
    }
    if (n == ecap) {
      ecap = ecap ? ecap * 2 : 64;
      ENTRY *ne = realloc(e, ecap * sizeof *e);
      if (!ne) {
        break;
      }
      e = ne;
    }
    snprintf(e[n].name, sizeof e[n].name, "%s", de->d_name);
    e[n].size = (long long)st.st_size;
    e[n].used = (long long)st.st_mtime;
    total += e[n].size;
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
