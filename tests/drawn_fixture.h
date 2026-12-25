/* A look turned on for a widget test (widgets/drawn.h): the win95 look,
 * kitty icons on, 9x20 px cells, the PNGs in a scratch runtime dir. The
 * widget tests render their one-row forms between drawn_begin() and
 * drawn_end() and find the drawn controls as placeholder cells. */
#ifndef CTUI_WM_DRAWN_FIXTURE_H
#define CTUI_WM_DRAWN_FIXTURE_H

/* (the test defines _POSIX_C_SOURCE first: setenv(), mkdtemp()) */

#include "look/drawn.h"
#include "look/icon.h"
#include "look/look.h"
#include "widgets/lookicons.h"

#include "ctui.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char g_drawn_root[64];
static char *g_drawn_old_runtime;

static void drawn_begin(void) {
  const char *old = getenv("XDG_RUNTIME_DIR");
  g_drawn_old_runtime = old ? strdup(old) : NULL;
  snprintf(g_drawn_root, sizeof g_drawn_root, "/tmp/drawn_test.XXXXXX");

  if (!mkdtemp(g_drawn_root)) {
    g_drawn_root[0] = '\0';
    return;
  }

  setenv("XDG_RUNTIME_DIR", g_drawn_root, 1);
  CTUI_LOOK l;
  ctui_look_builtin("win95", &l);
  ctui_wm_lookicons_set(&l);
  ctui_drawn_cell(9, 20);
  ctui_icon_enable(1);
}

static void drawn_end(void) {
  ctui_icon_enable(0);
  ctui_icon_reset();
  ctui_drawn_cell(0, 0);
  ctui_wm_lookicons_set(NULL);

  if (g_drawn_root[0]) {
    char dir[128];
    snprintf(dir, sizeof dir, "%s/ctui-wm", g_drawn_root);
    DIR *d = opendir(dir);

    for (struct dirent *e; d && (e = readdir(d));) {
      if (e->d_name[0] != '.') {
        char p[512];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        unlink(p);
      }
    }

    if (d) {
      closedir(d);
    }

    rmdir(dir);
    rmdir(g_drawn_root);
  }

  if (g_drawn_old_runtime) {
    setenv("XDG_RUNTIME_DIR", g_drawn_old_runtime, 1);
    free(g_drawn_old_runtime);
    g_drawn_old_runtime = NULL;
  }

  else {
    unsetenv("XDG_RUNTIME_DIR");
  }
}

/* whether cells col..col+n-1 of row are one image's placeholders (and the
 * cells either side are not) */
static inline int drawn_at(const CTUI_SCREEN *s, int row, int col, int n) {
  const CTUI_CELL *r = &s->cells[row * s->cols];
  for (int i = 0; i < n; i++) {
    if (col + i >= s->cols || r[col + i].ch != CTUI_GFX_KITTY_PLACEHOLDER ||
        memcmp(&r[col + i].fg_r, &r[col].fg_r, 3) != 0) {
      return 0;
    }
  }

  int after = col + n;
  return after >= s->cols || r[after].ch != CTUI_GFX_KITTY_PLACEHOLDER ||
         memcmp(&r[after].fg_r, &r[col].fg_r, 3) != 0;
}

/* how many cells of row are placeholders */
static inline int drawn_cells(const CTUI_SCREEN *s, int row) {
  int n = 0;
  for (int c = 0; c < s->cols; c++) {
    n += s->cells[row * s->cols + c].ch == CTUI_GFX_KITTY_PLACEHOLDER;
  }

  return n;
}

#endif
