/* mkstemp, strndup are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "opentabs.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FILE_MAX (4 << 20)
#define FIRST "ctui-web tabs 1"

int ctui_wm_web_opentabs_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-web/tabs", xdg)
          : home && home[0]
              ? snprintf(out, cap, "%s/.local/state/ctui-web/tabs", home)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* s as a field: tabs and line breaks (and other controls) as spaces */
static void put_field(CTUI_BUF *b, const char *s) {
  char t[512];
  size_t k = 0;
  for (; s && *s; s++) {
    if (k + 1 == sizeof t) {
      ctui_buf_add(b, t, k);
      k = 0;
    }
    t[k++] = (unsigned char)*s < 0x20 ? ' ' : *s;
  }
  if (k) {
    ctui_buf_add(b, t, k);
  }
}

void ctui_wm_web_opentabs_begin(CTUI_BUF *b) {
  ctui_buf_add(b, FIRST "\n", sizeof FIRST);
}

void ctui_wm_web_opentabs_tab(CTUI_BUF *b, int shown, const char *name) {
  ctui_buf_printf(b, "tab\t%d\t", shown ? 1 : 0);
  put_field(b, name);
  ctui_buf_add(b, "\n", 1);
}

void ctui_wm_web_opentabs_page(CTUI_BUF *b, int where, const char *url,
                               const char *title, int top, int sel) {
  ctui_buf_printf(b, "%s\t%d\t%d\t",
                  where < 0   ? "back"
                  : where > 0 ? "fwd"
                              : "here",
                  top, sel);
  put_field(b, url);
  ctui_buf_add(b, "\t", 1);
  put_field(b, title);
  ctui_buf_add(b, "\n", 1);
}

static void tab_free(CTUI_WM_WEB_OPENTAB *t) {
  for (int i = 0; i < t->n; i++) {
    free(t->pages[i].url);
    free(t->pages[i].title);
  }
  free(t->pages);
  memset(t, 0, sizeof *t);
}

void ctui_wm_web_opentabs_free(CTUI_WM_WEB_OPENTABS *t) {
  for (int i = 0; i < t->n; i++) {
    tab_free(&t->tabs[i]);
  }
  t->n = 0;
  t->shown = 0;
}

/* the line's fields split at its tabs into f (in place: l is ours), how
 * many */
static int split(char *l, char **f, int max) {
  int n = 0;
  f[n++] = l;
  for (char *c = l; *c && n < max; c++) {
    if (*c == '\t') {
      *c = '\0';
      f[n++] = c + 1;
    }
  }
  return n;
}

/* a number's field: -1 up to a million, else bad (*ok 0) */
static int num(const char *s, int *ok) {
  char *e;
  long v = strtol(s, &e, 10);
  if (e == s || *e || v < -1 || v > 1000000) {
    *ok = 0;
    return -1;
  }
  return (int)v;
}

/* the last tab read done: kept if it shows a page, its pages each way cut
 * to the most */
static void tab_end(CTUI_WM_WEB_OPENTABS *t) {
  CTUI_WM_WEB_OPENTAB *b = t->n ? &t->tabs[t->n - 1] : NULL;
  if (!b) {
    return;
  }
  if (b->here < 0) {
    tab_free(b);
    if (t->shown == t->n - 1) {
      t->shown = 0;
    }
    t->n--;
    return;
  }
  int over = b->here - CTUI_WM_WEB_OPENTABS_STOPS;
  for (int i = 0; i < over; i++) {
    free(b->pages[i].url);
    free(b->pages[i].title);
  }
  if (over > 0) {
    memmove(b->pages, b->pages + over,
            (size_t)(b->n - over) * sizeof *b->pages);
    b->n -= over;
    b->here -= over;
  }
}

static void parse_line(CTUI_WM_WEB_OPENTABS *t, char *l) {
  char *f[6];
  int nf = split(l, f, 6), ok = 1;
  if (!strcmp(f[0], "tab") && nf >= 2) {
    tab_end(t);
    if (t->n == CTUI_WM_WEB_OPENTABS_MAX) {
      return;
    }
    CTUI_WM_WEB_OPENTAB *b = &t->tabs[t->n++];
    memset(b, 0, sizeof *b);
    b->here = -1;
    snprintf(b->name, sizeof b->name, "%s", nf >= 3 ? f[2] : "");
    if (!strcmp(f[1], "1")) {
      t->shown = t->n - 1;
    }
    return;
  }
  int where = !strcmp(f[0], "back")   ? -1
              : !strcmp(f[0], "here") ? 0
              : !strcmp(f[0], "fwd")  ? 1
                                      : 2;
  CTUI_WM_WEB_OPENTAB *b = t->n ? &t->tabs[t->n - 1] : NULL;
  if (where == 2 || nf < 4 || !b || !*f[3]) {
    return;
  }
  int top = num(f[1], &ok), sel = num(f[2], &ok);
  /* back pages before the one shown, forward ones after it, one shown */
  if (!ok || (where < 0 && b->here >= 0) || (where == 0 && b->here >= 0) ||
      (where > 0 && b->here < 0) ||
      (where > 0 && b->n - b->here > CTUI_WM_WEB_OPENTABS_STOPS)) {
    return;
  }
  CTUI_WM_WEB_OPENPAGE *g =
      realloc(b->pages, (size_t)(b->n + 1) * sizeof *b->pages);
  if (!g) {
    return;
  }
  b->pages = g;
  CTUI_WM_WEB_OPENPAGE *pg = &b->pages[b->n];
  pg->url = strdup(f[3]);
  pg->title = strdup(nf >= 5 ? f[4] : "");
  pg->top = top;
  pg->sel = sel;
  if (!pg->url || !pg->title) {
    free(pg->url);
    free(pg->title);
    return;
  }
  if (where == 0) {
    b->here = b->n;
  }
  b->n++;
}

void ctui_wm_web_opentabs_parse(CTUI_WM_WEB_OPENTABS *t, const char *s,
                                size_t n) {
  ctui_wm_web_opentabs_free(t);
  size_t fl = strlen(FIRST);
  if (n < fl + 1 || memcmp(s, FIRST, fl) || s[fl] != '\n') {
    return;
  }
  char *line = NULL;
  for (size_t i = fl + 1; i < n;) {
    const char *nl = memchr(s + i, '\n', n - i);
    size_t ll = nl ? (size_t)(nl - (s + i)) : n - i;
    char *l = realloc(line, ll + 1);
    if (!l) {
      break;
    }
    line = l;
    memcpy(line, s + i, ll);
    line[ll] = '\0';
    i += ll + 1;
    /* a NUL inside ends the line there: a field can't hold one */
    parse_line(t, line);
  }
  free(line);
  tab_end(t);
  if (t->shown >= t->n) {
    t->shown = 0;
  }
}

void ctui_wm_web_opentabs_load(CTUI_WM_WEB_OPENTABS *t, const char *path) {
  ctui_wm_web_opentabs_free(t);
  FILE *f = path ? fopen(path, "r") : NULL;
  if (!f) {
    return;
  }
  char *buf = malloc(FILE_MAX);
  size_t n = buf ? fread(buf, 1, FILE_MAX, f) : 0;
  fclose(f);
  if (buf) {
    ctui_wm_web_opentabs_parse(t, buf, n);
  }
  free(buf);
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

int ctui_wm_web_opentabs_save(const char *path, const char *text, size_t n) {
  char tmp[4096 + 16];
  if (!path ||
      snprintf(tmp, sizeof tmp, "%s.XXXXXX", path) >= (int)sizeof tmp) {
    return -1;
  }
  int fd = mkdirs(path) == 0 ? mkstemp(tmp) : -1;
  FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
  if (!f) {
    if (fd >= 0) {
      close(fd);
      unlink(tmp);
    }
    return -1;
  }
  int ok = fwrite(text, 1, n, f) == n;
  if (fclose(f) != 0 || !ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}
