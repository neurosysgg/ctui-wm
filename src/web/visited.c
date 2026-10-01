/* strtoll, fdopen, mkstemp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "web/visited.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* how long a visit counts (browsers' default), and how often one is
 * written again */
#define KEEP_DAYS 90
#define AGAIN_SECONDS 86400
#define MAX_URL 8192

int ctui_wm_visited_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/'
              ? snprintf(out, cap, "%s/ctui-web/visited", xdg)
          : home && home[0]
              ? snprintf(out, cap, "%s/.local/state/ctui-web/visited", home)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

static uint64_t hash_of(const char *s, size_t n) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ (unsigned char)s[i]) * 0x100000001b3ULL;
  }
  return h ? h : 1; /* 0 never: the empty slot's seen tells, but keep it */
}

static CTUI_WM_VISITED_SLOT *find(const CTUI_WM_VISITED *v, uint64_t h) {
  if (!v->cap) {
    return NULL;
  }
  for (size_t i = h & (v->cap - 1);; i = (i + 1) & (v->cap - 1)) {
    CTUI_WM_VISITED_SLOT *s = &v->slot[i];
    if (!s->seen || s->hash == h) {
      return s;
    }
  }
}

static int grow(CTUI_WM_VISITED *v) {
  size_t cap = v->cap ? v->cap * 2 : 1024;
  CTUI_WM_VISITED_SLOT *old = v->slot;
  size_t ocap = v->cap;
  v->slot = calloc(cap, sizeof *v->slot);
  if (!v->slot) {
    v->slot = old;
    return -1;
  }
  v->cap = cap;
  for (size_t i = 0; i < ocap; i++) {
    if (old[i].seen) {
      *find(v, old[i].hash) = old[i];
    }
  }
  free(old);
  return 0;
}

/* h seen at t (the later of two visits kept): 1 if new, -1 no memory */
static int put(CTUI_WM_VISITED *v, uint64_t h, long long t) {
  if ((v->n + 1) * 4 > v->cap * 3 && grow(v) != 0) {
    return -1;
  }
  CTUI_WM_VISITED_SLOT *s = find(v, h);
  if (s->seen) {
    if (t > s->seen) {
      s->seen = t;
    }
    return 0;
  }
  *s = (CTUI_WM_VISITED_SLOT){h, t};
  v->n++;
  return 1;
}

/* dir and its parents made (0700: what was read is the user's) */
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

/* the file written again from what's kept: each URL's last visit. The
 * lines are read once more (the set keeps hashes only); a URL seen twice
 * goes out once, at its latest. */
static void rewrite(CTUI_WM_VISITED *v, long long cut) {
  char tmp[sizeof v->path + 16];
  snprintf(tmp, sizeof tmp, "%s.XXXXXX", v->path);
  int fd = mkstemp(tmp);
  if (fd < 0) {
    return;
  }
  FILE *in = fopen(v->path, "r"), *out = fdopen(fd, "w");
  if (!in || !out) {
    if (in) {
      fclose(in);
    }
    if (out) {
      fclose(out);
    } else {
      close(fd);
    }
    unlink(tmp);
    return;
  }
  /* a URL is written at its line whose time is its slot's (its last) */
  char *line = NULL;
  size_t cap = 0;
  ssize_t n;
  CTUI_WM_VISITED done = {0};
  int ok = 1;
  while ((n = getline(&line, &cap, in)) > 0) {
    char *sp = memchr(line, ' ', (size_t)n);
    if (!sp) {
      continue;
    }
    long long t = strtoll(line, NULL, 10);
    size_t ulen = (size_t)(line + n - (sp + 1));
    ulen -= ulen && sp[ulen] == '\n';
    uint64_t h = hash_of(sp + 1, ulen);
    const CTUI_WM_VISITED_SLOT *s = find(v, h);
    if (t < cut || !s || !s->seen || s->seen != t) {
      continue;
    }
    if (put(&done, h, t) == 1 &&
        fprintf(out, "%lld %.*s\n", t, (int)ulen, sp + 1) < 0) {
      ok = 0;
    }
  }
  free(line);
  ctui_wm_visited_free(&done);
  fclose(in);
  if (fclose(out) != 0 || !ok || rename(tmp, v->path) != 0) {
    unlink(tmp);
  }
}

int ctui_wm_visited_open(CTUI_WM_VISITED *v, const char *path) {
  memset(v, 0, sizeof *v);
  if (grow(v) != 0) {
    return -1;
  }
  if (!path) {
    return 0;
  }
  snprintf(v->path, sizeof v->path, "%s", path);
  FILE *f = fopen(path, "r");
  if (!f) {
    return 0;
  }
  long long cut = (long long)time(NULL) - KEEP_DAYS * 86400LL;
  size_t lines = 0;
  char *line = NULL;
  size_t cap = 0;
  ssize_t n;
  while ((n = getline(&line, &cap, f)) > 0) {
    lines++;
    char *sp = memchr(line, ' ', (size_t)n);
    if (!sp) {
      continue;
    }
    long long t = strtoll(line, NULL, 10);
    size_t ulen = (size_t)(line + n - (sp + 1));
    ulen -= ulen && sp[ulen] == '\n';
    if (t >= cut && ulen && put(v, hash_of(sp + 1, ulen), t) < 0) {
      break;
    }
  }
  free(line);
  fclose(f);
  /* mostly stale or repeated lines: written again */
  if (lines > 256 && lines > v->n * 2) {
    rewrite(v, cut);
  }
  return 0;
}

void ctui_wm_visited_free(CTUI_WM_VISITED *v) {
  free(v->slot);
  v->slot = NULL;
  v->cap = v->n = 0;
}

int ctui_wm_visited_add(CTUI_WM_VISITED *v, const char *url, long long now) {
  size_t len = strlen(url);
  if (!len || len > MAX_URL || strpbrk(url, "\n\r")) {
    return 0;
  }
  uint64_t h = hash_of(url, len);
  const CTUI_WM_VISITED_SLOT *s = find(v, h);
  int again = s && s->seen && now - s->seen >= AGAIN_SECONDS;
  int fresh = put(v, h, now);
  if (fresh < 0) {
    return -1;
  }
  if ((fresh || again) && v->path[0]) {
    char buf[MAX_URL + 32];
    int n = snprintf(buf, sizeof buf, "%lld %s\n", now, url);
    int fd = open(v->path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0 && errno == ENOENT && mkdirs(v->path) == 0) {
      fd = open(v->path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    }
    if (fd < 0 || write(fd, buf, (size_t)n) != n) {
      ctui_logf(E_WRN, "[CTUI_WM:WEB] - visited: can't write %s\n", v->path);
    }
    if (fd >= 0) {
      close(fd);
    }
  }
  return fresh;
}

int ctui_wm_visited_has(const CTUI_WM_VISITED *v, const char *url) {
  const CTUI_WM_VISITED_SLOT *s = find(v, hash_of(url, strlen(url)));
  return s && s->seen;
}
