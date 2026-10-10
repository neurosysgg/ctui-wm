/* mkstemp, fchmod, strdup, strndup are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "recent.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FILE_MAX (1 << 20)

int ctui_wm_web_recent_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-web/recent", xdg)
          : home && home[0]
              ? snprintf(out, cap, "%s/.local/state/ctui-web/recent", home)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

static void clear(CTUI_WM_WEB_RECENT *r) {
  for (int i = 0; i < r->n; i++) {
    free(r->p[i].url);
    free(r->p[i].title);
  }
  r->n = 0;
}

void ctui_wm_web_recent_free(CTUI_WM_WEB_RECENT *r) { clear(r); }

/* a field copied, tabs and line breaks (and other controls) as spaces */
static char *field(const char *s, size_t n) {
  char *d = malloc(n + 1);
  if (!d) {
    return NULL;
  }
  for (size_t i = 0; i < n; i++) {
    d[i] = (unsigned char)s[i] < 0x20 ? ' ' : s[i];
  }
  d[n] = '\0';
  return d;
}

static int find(const CTUI_WM_WEB_RECENT *r, const char *url) {
  for (int i = 0; i < r->n; i++) {
    if (!strcmp(r->p[i].url, url)) {
      return i;
    }
  }
  return -1;
}

void ctui_wm_web_recent_parse(CTUI_WM_WEB_RECENT *r, const char *s, size_t n) {
  clear(r);
  for (size_t i = 0; i < n && r->n < CTUI_WM_WEB_RECENT_MAX;) {
    const char *nl = memchr(s + i, '\n', n - i);
    size_t ll = nl ? (size_t)(nl - (s + i)) : n - i;
    const char *l = s + i, *e = l + ll;
    i += ll + 1;
    const char *t1 = memchr(l, '\t', ll);
    const char *t2 = t1 ? memchr(t1 + 1, '\t', (size_t)(e - t1 - 1)) : NULL;
    if (!t2 || t2 == t1 + 1) {
      continue;
    }
    /* the seconds: digits up to the tab (the buffer isn't a string) */
    long long when = 0;
    const char *d = l;
    while (d < t1 && *d >= '0' && *d <= '9' && when < 1000000000000LL) {
      when = when * 10 + (*d++ - '0');
    }
    char *url = d == t1 && d > l ? field(t1 + 1, (size_t)(t2 - t1 - 1)) : NULL;
    if (!url || find(r, url) >= 0) {
      free(url);
      continue;
    }
    char *title = field(t2 + 1, (size_t)(e - t2 - 1));
    if (!title) {
      free(url);
      continue;
    }
    r->p[r->n++] = (CTUI_WM_WEB_RECENT_PAGE){when, url, title};
  }
}

static void load(CTUI_WM_WEB_RECENT *r) {
  FILE *f = r->path[0] ? fopen(r->path, "r") : NULL;
  if (!f) {
    return;
  }
  char *buf = malloc(FILE_MAX);
  size_t n = buf ? fread(buf, 1, FILE_MAX, f) : 0;
  fclose(f);
  if (buf) {
    ctui_wm_web_recent_parse(r, buf, n);
  }
  free(buf);
}

void ctui_wm_web_recent_open(CTUI_WM_WEB_RECENT *r, const char *path) {
  memset(r, 0, sizeof *r);
  if (path) {
    snprintf(r->path, sizeof r->path, "%s", path);
  }
  load(r);
}

/* path's folder and its parents made (0700) */
static int mkdirs(const char *path) {
  char p[4096];
  snprintf(p, sizeof p, "%s", path);
  char *slash = strrchr(p, '/');
  if (!slash || slash == p) {
    return 0;
  }
  *slash = '\0';
  for (char *c = p + 1;; c++) {
    if (*c == '/' || *c == '\0') {
      char k = *c;
      *c = '\0';
      if (mkdir(p, 0700) != 0 && errno != EEXIST) {
        return -1;
      }
      if (!k) {
        return 0;
      }
      *c = k;
    }
  }
}

static int save(const CTUI_WM_WEB_RECENT *r) {
  if (!r->path[0]) {
    return 0;
  }
  char tmp[sizeof r->path + 16];
  snprintf(tmp, sizeof tmp, "%s.XXXXXX", r->path);
  int fd = mkdirs(r->path) == 0 ? mkstemp(tmp) : -1;
  FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
  if (!f) {
    if (fd >= 0) {
      close(fd);
      unlink(tmp);
    }
    return -1;
  }
  int ok = 1;
  for (int i = 0; ok && i < r->n; i++) {
    ok = fprintf(f, "%lld\t%s\t%s\n", r->p[i].when, r->p[i].url,
                 r->p[i].title) > 0;
  }
  if (fclose(f) != 0 || !ok || rename(tmp, r->path) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

int ctui_wm_web_recent_add(CTUI_WM_WEB_RECENT *r, const char *url,
                           const char *title, long long now) {
  /* the file as it is now: another ctui-web may have added since */
  load(r);
  char *u = field(url, strcspn(url, "#"));
  char *t = field(title && *title ? title : url,
                  strlen(title && *title ? title : url));
  if (!u || !t || !*u) {
    free(u);
    free(t);
    return -1;
  }
  int at = find(r, u);
  if (at >= 0) {
    free(r->p[at].url);
    free(r->p[at].title);
    memmove(&r->p[at], &r->p[at + 1], (size_t)(r->n - at - 1) * sizeof *r->p);
    r->n--;
  } else if (r->n == CTUI_WM_WEB_RECENT_MAX) {
    r->n--;
    free(r->p[r->n].url);
    free(r->p[r->n].title);
  }
  memmove(&r->p[1], &r->p[0], (size_t)r->n * sizeof *r->p);
  r->p[0] = (CTUI_WM_WEB_RECENT_PAGE){now, u, t};
  r->n++;
  return save(r);
}

/* a page and where it came from: the jar's before the imported ones */
typedef struct {
  CTUI_WM_WEB_RECENT_PAGE p;
  int at;
} SLOT;

/* newest first; a tie (an import has many pages a second) in arrival
 * order, so the jar's title wins the dedup (qsort isn't stable) */
static int newest_first(const void *a, const void *b) {
  const SLOT *x = a, *y = b;
  if (x->p.when != y->p.when) {
    return (x->p.when < y->p.when) - (x->p.when > y->p.when);
  }
  return (x->at > y->at) - (x->at < y->at);
}

int ctui_wm_web_recent_merge(CTUI_WM_WEB_RECENT *r,
                             const CTUI_WM_WEB_RECENT_PAGE *in, int n) {
  load(r);
  SLOT *all = malloc(sizeof *all * (size_t)(r->n + (n > 0 ? n : 0) + 1));
  if (!all) {
    return -1;
  }
  int k = 0, bad = 0;
  for (int i = 0; i < r->n; i++) {
    all[k] = (SLOT){r->p[i], k}; /* taken over */
    k++;
  }
  r->n = 0;
  for (int i = 0; i < n; i++) {
    const char *t = in[i].title && *in[i].title ? in[i].title : in[i].url;
    char *u = field(in[i].url, strcspn(in[i].url, "#"));
    char *tt = field(t, strlen(t));
    if (!u || !tt || !*u) {
      free(u);
      free(tt);
      bad |= !u || !tt;
      continue;
    }
    all[k] = (SLOT){{in[i].when, u, tt}, k};
    k++;
  }
  qsort(all, (size_t)k, sizeof *all, newest_first);
  for (int i = 0; i < k; i++) {
    if (r->n < CTUI_WM_WEB_RECENT_MAX && find(r, all[i].p.url) < 0) {
      r->p[r->n++] = all[i].p;
    } else {
      free(all[i].p.url);
      free(all[i].p.title);
    }
  }
  free(all);
  return bad ? -1 : save(r);
}
