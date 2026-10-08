/* The user's own style sheets (userstyles.h). */
#define _GNU_SOURCE

#include "userstyles.h"

#include "ctui.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* a folder's worth; a sheet bigger than this is left out */
#define FILES_MAX 256
#define FILE_MAX (1 << 20)

typedef struct {
  char *name;
  char *text;
  size_t len;
  long long mtime_ns;
  long long size;
} SHEET;

static struct {
  char *dir;
  SHEET *v;
  int n;
  int off;
} g_us;

int ctui_wm_userstyles_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-web/styles", xdg)
          : home && home[0]
              ? snprintf(out, cap, "%s/.config/ctui-web/styles", home)
              : -1;
  return n < 0 || (size_t)n >= cap ? -1 : 0;
}

static void sheet_free(SHEET *s) {
  free(s->name);
  free(s->text);
}

void ctui_wm_userstyles_close(void) {
  for (int i = 0; i < g_us.n; i++) {
    sheet_free(&g_us.v[i]);
  }
  free(g_us.v);
  free(g_us.dir);
  memset(&g_us, 0, sizeof g_us);
}

int ctui_wm_userstyles_open(const char *dir) {
  ctui_wm_userstyles_close();
  if (!dir || !(g_us.dir = strdup(dir))) {
    return dir ? -1 : 0;
  }
  ctui_wm_userstyles_refresh();
  return 0;
}

static int css_name(const char *n) {
  size_t l = strlen(n);
  return n[0] != '.' && l > 4 && !strcmp(n + l - 4, ".css");
}

static int by_name(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

/* path's text (a regular file, FILE_MAX at most), NULL else */
static char *slurp(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    return NULL;
  }
  char *t = malloc(FILE_MAX + 1);
  size_t n = t ? fread(t, 1, FILE_MAX + 1, f) : 0;
  fclose(f);
  if (!t || n > FILE_MAX) {
    free(t);
    return NULL;
  }
  t[n] = '\0';
  *len = n;
  return t;
}

int ctui_wm_userstyles_refresh(void) {
  if (!g_us.dir) {
    return 0;
  }
  char *names[FILES_MAX];
  int nn = 0;
  DIR *d = opendir(g_us.dir);
  for (struct dirent *e; d && (e = readdir(d)) && nn < FILES_MAX;) {
    if (css_name(e->d_name) && (names[nn] = strdup(e->d_name))) {
      nn++;
    }
  }
  if (d) {
    closedir(d);
  }
  if (nn) {
    qsort(names, (size_t)nn, sizeof *names, by_name);
  }
  SHEET *v = nn ? calloc((size_t)nn, sizeof *v) : NULL;
  if (nn && !v) {
    for (int i = 0; i < nn; i++) {
      free(names[i]);
    }
    return 0;
  }
  int n = 0, changed = 0;
  for (int i = 0; i < nn; i++) {
    char path[4096];
    struct stat st;
    snprintf(path, sizeof path, "%s/%s", g_us.dir, names[i]);
    int ok = stat(path, &st) == 0 && S_ISREG(st.st_mode);
    if (!ok || st.st_size > FILE_MAX) {
      if (ok) {
        ctui_logf(E_INF, "[CTUI_WM:USERSTYLES] - %s left out: over %d KB\n",
                  path, FILE_MAX >> 10);
      }
      free(names[i]);
      continue;
    }
    long long mt =
        (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
    SHEET *old = NULL;
    for (int k = 0; k < g_us.n && !old; k++) {
      old = g_us.v[k].name && !strcmp(g_us.v[k].name, names[i]) ? &g_us.v[k]
                                                                : NULL;
    }
    SHEET *s = &v[n];
    if (old && old->mtime_ns == mt && old->size == (long long)st.st_size) {
      *s = *old;
      memset(old, 0, sizeof *old);
      free(names[i]);
      n++;
      continue;
    }
    s->name = names[i];
    s->mtime_ns = mt;
    s->size = (long long)st.st_size;
    s->text = slurp(path, &s->len);
    if (!s->text) {
      ctui_logf(E_WRN, "[CTUI_WM:USERSTYLES] - %s left out: unreadable\n",
                path);
      free(s->name);
      memset(s, 0, sizeof *s);
      continue;
    }
    ctui_logf(E_INF, "[CTUI_WM:USERSTYLES] - %s read (%zu bytes)\n", path,
              s->len);
    changed = 1;
    n++;
  }
  /* those left over are gone */
  for (int k = 0; k < g_us.n; k++) {
    changed |= g_us.v[k].name != NULL;
    sheet_free(&g_us.v[k]);
  }
  free(g_us.v);
  g_us.v = v;
  g_us.n = n;
  return changed;
}

const char *ctui_wm_userstyles_get(int i, size_t *len, const char **name) {
  if (g_us.off || i < 0 || i >= g_us.n) {
    return NULL;
  }
  *len = g_us.v[i].len;
  *name = g_us.v[i].name;
  return g_us.v[i].text;
}

void ctui_wm_userstyles_set_on(int on) { g_us.off = !on; }

int ctui_wm_userstyles_on(void) { return !g_us.off; }

int ctui_wm_userstyles_count(void) { return g_us.n; }
