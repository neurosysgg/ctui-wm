/* ctui-files: the file icons in the table */
#define _GNU_SOURCE

#include "files_internal.h"

#include "look/drawn.h"
#include "look/icon.h"
#include "widgets/lookicons.h"
#include "xdg/icons.h"
#include "xdg/mime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

/* The files' icons in the table, in a look in kitty: a file's type from
 * its name alone (a folder's inode/directory, never a look inside), the
 * theme's icon for that type looked up once per kind of name through
 * xdg/icons.h (its SVGs converted in a child, so the table never waits),
 * then through the look's period filter as the launcher's are. A kind is
 * what the name ends in from its first dot ("x.tar.gz": ".tar.gz"), or
 * the whole name without one (Makefile): a directory of 2000 photos asks
 * the globs once. */

#define CANDS 4
#define KINDS_MAX 512 /* past it the kinds start over */

typedef struct {
  char *key;
  char cand[CANDS][64]; /* icon names, the best first */
  int ncand, at;        /* the one asked for now */
  char *path;           /* NULL: not yet; "": none */
} KIND;

static CTUI_WM_ICONS g_icons;
static int g_on;
static KIND *g_kinds;
static int g_nkinds, g_cap;
static CTUI_IO_WATCH *g_watch;
static int g_watch_fd = -1;

static void watch_sync(void);

static int on_lookup(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self, (void)ev;
  struct pollfd p = {.fd = g_icons.fd, .events = POLLIN, .revents = POLLIN};
  pid_t was = g_icons.pid;
  ctui_wm_icons_dispatch(&g_icons, &p, 1);
  if (was > 0 && g_icons.pid != was) {
    /* done (its answer read to the end): reaped here, the supervisor's
     * waitpid(-1) isn't in this process */
    waitpid(was, NULL, 0);
  }
  watch_sync();
  return 1; /* an icon may have come: draw again */
}

/* the running lookup's pipe in the app's loop */
static void watch_sync(void) {
  if (g_watch_fd == g_icons.fd) {
    return;
  }
  if (g_watch) {
    ctui_io_unwatch(g_watch);
    g_watch = NULL;
  }
  g_watch_fd = g_icons.fd;
  if (g_watch_fd >= 0) {
    g_watch = ctui_io_watch(g_watch_fd, CTUI_IO_READ, &g_header_w, on_lookup);
  }
}

static void kinds_clear(void) {
  for (int i = 0; i < g_nkinds; i++) {
    free(g_kinds[i].key);
    free(g_kinds[i].path);
  }
  g_nkinds = 0;
}

static KIND *kind_of(const CTUI_WM_FILE *f) {
  const char *dot = strchr(f->name + 1, '.'); /* a dotfile's own dot isn't */
  const char *key = f->is_dir ? "/" : dot ? dot : f->name;
  char exe[] = "*";
  if (!f->is_dir && !dot && f->exec) {
    key = exe; /* a program: its own kind, not its name's */
  }
  for (int i = 0; i < g_nkinds; i++) {
    if (strcmp(g_kinds[i].key, key) == 0) {
      return &g_kinds[i];
    }
  }
  if (g_nkinds == KINDS_MAX) {
    kinds_clear();
  }
  if (g_nkinds == g_cap) {
    int cap = g_cap ? g_cap * 2 : 32;
    KIND *k = realloc(g_kinds, (size_t)cap * sizeof *k);
    if (!k) {
      return NULL;
    }
    g_kinds = k;
    g_cap = cap;
  }
  KIND *k = &g_kinds[g_nkinds];
  *k = (KIND){.key = strdup(key)};
  if (!k->key) {
    return NULL;
  }
  g_nkinds++;
  char type[256] = "application/octet-stream";
  if (f->is_dir) {
    snprintf(type, sizeof type, "inode/directory");
  } else if (key == exe) {
    snprintf(type, sizeof type, "application/x-executable");
  } else {
    ctui_wm_mime_type_of_name(f->name, type, sizeof type);
    if (!type[0]) {
      snprintf(type, sizeof type, "application/octet-stream");
    }
  }
  k->ncand = ctui_wm_mime_icons(type, k->cand, CANDS - 1);
  snprintf(k->cand[k->ncand++], 64, "%s",
           f->is_dir ? "folder" : "text-x-generic");
  return k;
}

/* k's icon: its file, NULL while it's looked up or if there's none */
static const char *kind_path(KIND *k) {
  while (!k->path && k->at < k->ncand) {
    const char *p = ctui_wm_icons_name(&g_icons, k->cand[k->at], NULL);
    if (p) {
      k->path = strdup(ctui_wm_icons_filtered(&g_icons, p, k->cand[k->at]));
    } else if (ctui_wm_icons_idle(&g_icons)) {
      k->at++; /* none by that name: the next one */
    } else {
      watch_sync();
      return NULL; /* asked: on_lookup draws again */
    }
  }
  if (!k->path) {
    k->path = strdup(""); /* nothing in the theme */
  }
  return k->path && k->path[0] ? k->path : NULL;
}

/* the table's cell_icon: column 0's icon before its name */
static int cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                     CTUI_COMPOSITOR *comp, int line, int x, int w,
                     const CTUI_CELL *pen) {
  (void)ctx;
  if (col != 0 || w < CTUI_ICON_COLS + 2 || !ctui_icon_enabled() ||
      !ctui_drawn_on()) {
    return 0;
  }
  KIND *k = kind_of(ctui_wm_files_at(&g_dir, row));
  const char *path = k ? kind_path(k) : NULL;
  unsigned int id = path ? ctui_icon_id(path) : 0;
  ctui_icon_put(self, comp, line, x, id, pen->bg);
  return CTUI_ICON_COLS; /* the slot kept while it's looked up */
}

void ctui_wm_files_ui_icons_setup(void) {
  if (!g_sh.has_look || !ctui_icon_enabled()) {
    return;
  }
  const char *cache = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  char dir[4096];
  if (cache && cache[0]) {
    snprintf(dir, sizeof dir, "%s/ctui-wm/icons", cache);
  } else {
    snprintf(dir, sizeof dir, "%s/.cache/ctui-wm/icons", home ? home : "/tmp");
  }
  ctui_wm_icons_init(&g_icons, dir);
  ctui_wm_lookicons_filter(&g_icons, &g_sh.look);
  g_table.cell_icon = cell_icon;
  g_on = 1;
}

void ctui_wm_files_ui_icons_free(void) {
  if (!g_on) {
    return;
  }
  if (g_watch) {
    ctui_io_unwatch(g_watch);
    g_watch = NULL;
  }
  ctui_wm_icons_free(&g_icons);
  kinds_clear();
  free(g_kinds);
  g_kinds = NULL;
  g_cap = 0;
  g_on = 0;
}
