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

#define CANDS FILES_ICON_CANDS
#define KINDS_MAX 512 /* past it the kinds start over */

typedef FILES_KIND KIND;

static void watch_sync(FILES_UI *ui);

static int on_lookup(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  FILES_UI *ui = self->widget_data;
  (void)self, (void)ev;
  struct pollfd p = {
      .fd = ui->ic.icons.fd, .events = POLLIN, .revents = POLLIN};
  pid_t was = ui->ic.icons.pid;
  ctui_wm_icons_dispatch(&ui->ic.icons, &p, 1);
  if (was > 0 && ui->ic.icons.pid != was) {
    /* done (its answer read to the end): reaped here, the supervisor's
     * waitpid(-1) isn't in this process */
    waitpid(was, NULL, 0);
  }
  watch_sync(ui);
  return 1; /* an icon may have come: draw again */
}

/* the running lookup's pipe in the app's loop */
static void watch_sync(FILES_UI *ui) {
  if (ui->ic.watch_fd == ui->ic.icons.fd) {
    return;
  }
  if (ui->ic.watch) {
    ctui_io_unwatch(ui->ic.watch);
    ui->ic.watch = NULL;
  }
  ui->ic.watch_fd = ui->ic.icons.fd;
  if (ui->ic.watch_fd >= 0) {
    ui->ic.watch =
        ctui_io_watch(ui->ic.watch_fd, CTUI_IO_READ, &ui->header_w, on_lookup);
  }
}

static void kinds_clear(FILES_UI *ui) {
  for (int i = 0; i < ui->ic.nkinds; i++) {
    free(ui->ic.kinds[i].key);
    free(ui->ic.kinds[i].path);
  }
  ui->ic.nkinds = 0;
}

static KIND *kind_of(FILES_UI *ui, const CTUI_WM_FILE *f) {
  const char *dot = strchr(f->name + 1, '.'); /* a dotfile's own dot isn't */
  const char *key = f->is_dir ? "/" : dot ? dot : f->name;
  char exe[] = "*";
  if (!f->is_dir && !dot && f->exec) {
    key = exe; /* a program: its own kind, not its name's */
  }
  for (int i = 0; i < ui->ic.nkinds; i++) {
    if (strcmp(ui->ic.kinds[i].key, key) == 0) {
      return &ui->ic.kinds[i];
    }
  }
  if (ui->ic.nkinds == KINDS_MAX) {
    kinds_clear(ui);
  }
  if (ui->ic.nkinds == ui->ic.cap) {
    int cap = ui->ic.cap ? ui->ic.cap * 2 : 32;
    KIND *k = realloc(ui->ic.kinds, (size_t)cap * sizeof *k);
    if (!k) {
      return NULL;
    }
    ui->ic.kinds = k;
    ui->ic.cap = cap;
  }
  KIND *k = &ui->ic.kinds[ui->ic.nkinds];
  *k = (KIND){.key = strdup(key)};
  if (!k->key) {
    return NULL;
  }
  ui->ic.nkinds++;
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
static const char *kind_path(FILES_UI *ui, KIND *k) {
  while (!k->path && k->at < k->ncand) {
    const char *p = ctui_wm_icons_name(&ui->ic.icons, k->cand[k->at], NULL);
    if (p) {
      k->path =
          strdup(ctui_wm_icons_filtered(&ui->ic.icons, p, k->cand[k->at]));
    } else if (ctui_wm_icons_idle(&ui->ic.icons)) {
      k->at++; /* none by that name: the next one */
    } else {
      watch_sync(ui);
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
  FILES_UI *ui = ctx;
  if (col != 0 || w < CTUI_ICON_COLS + 2 || !ctui_icon_enabled() ||
      !ctui_drawn_on()) {
    return 0;
  }
  KIND *k = kind_of(ui, ctui_wm_files_at(&ui->dir, row));
  const char *path = k ? kind_path(ui, k) : NULL;
  unsigned int id = path ? ctui_icon_id(path) : 0;
  ctui_icon_put(self, comp, line, x, id, pen->bg);
  return CTUI_ICON_COLS; /* the slot kept while it's looked up */
}

void ctui_wm_files_ui_icons_setup(FILES_UI *ui) {
  if (!ui->sh.has_look || !ctui_icon_enabled()) {
    return;
  }
  const char *cache = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  char dir[4096];
  if (cache && cache[0]) {
    snprintf(dir, sizeof dir, "%s/ctui-wm/icons", cache);
  } else {
    snprintf(dir, sizeof dir, "%s/.cache/ctui-wm/icons", home ? home : "/tmp");
  }
  ctui_wm_icons_init(&ui->ic.icons, dir);
  ctui_wm_lookicons_filter(&ui->ic.icons, &ui->sh.look);
  ui->table.cell_icon = cell_icon;
  ui->ic.on = 1;
}

void ctui_wm_files_ui_icons_free(FILES_UI *ui) {
  if (!ui->ic.on) {
    return;
  }
  if (ui->ic.watch) {
    ctui_io_unwatch(ui->ic.watch);
    ui->ic.watch = NULL;
  }
  ctui_wm_icons_free(&ui->ic.icons);
  kinds_clear(ui);
  free(ui->ic.kinds);
  ui->ic.kinds = NULL;
  ui->ic.cap = 0;
  ui->ic.on = 0;
}
