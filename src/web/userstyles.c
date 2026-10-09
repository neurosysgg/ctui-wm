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

typedef struct CTUI_WM_USERSHEET {
  char *name;
  char *text;
  size_t len;
  long long mtime_ns;
  long long size;
} SHEET;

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

void ctui_wm_userstyles_close(CTUI_WM_USERSTYLES *us) {
  for (int i = 0; i < us->n; i++) {
    sheet_free(&us->v[i]);
  }
  free(us->v);
  free(us->dir);
  memset(us, 0, sizeof *us);
}

int ctui_wm_userstyles_open(CTUI_WM_USERSTYLES *us, const char *dir) {
  ctui_wm_userstyles_close(us);
  if (!dir || !(us->dir = strdup(dir))) {
    return dir ? -1 : 0;
  }
  ctui_wm_userstyles_refresh(us);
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

int ctui_wm_userstyles_refresh(CTUI_WM_USERSTYLES *us) {
  if (!us->dir) {
    return 0;
  }
  char *names[FILES_MAX];
  int nn = 0;
  DIR *d = opendir(us->dir);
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
    snprintf(path, sizeof path, "%s/%s", us->dir, names[i]);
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
    for (int k = 0; k < us->n && !old; k++) {
      old =
          us->v[k].name && !strcmp(us->v[k].name, names[i]) ? &us->v[k] : NULL;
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
  for (int k = 0; k < us->n; k++) {
    changed |= us->v[k].name != NULL;
    sheet_free(&us->v[k]);
  }
  free(us->v);
  us->v = v;
  us->n = n;
  return changed;
}

const char *ctui_wm_userstyles_get(const CTUI_WM_USERSTYLES *us, int i,
                                   size_t *len, const char **name) {
  if (us->off || i < 0 || i >= us->n) {
    return NULL;
  }
  *len = us->v[i].len;
  *name = us->v[i].name;
  return us->v[i].text;
}

void ctui_wm_userstyles_set_on(CTUI_WM_USERSTYLES *us, int on) {
  us->off = !on;
}

int ctui_wm_userstyles_on(const CTUI_WM_USERSTYLES *us) { return !us->off; }

int ctui_wm_userstyles_count(const CTUI_WM_USERSTYLES *us) { return us->n; }
