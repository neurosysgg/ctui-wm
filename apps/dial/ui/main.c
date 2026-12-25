/* ctui-dial: a blank tab's first screen (notes/dial.md, docs/dial.md). The
 * config's pinned tiles, the recent directories and a line that filters
 * them and completes like the launcher; a pick execs the shell (with the
 * line it runs, in the folder it opens), so nothing of the dial stays in
 * the pane.
 *
 * Keys: type to filter; Enter runs the selection (or the line as typed,
 * or a plain shell); up/down move; Tab completes; a digit on an empty line
 * picks a tile, alt+digit a recent folder; Esc clears the line, then
 * (like ctrl+c, or ctrl+d on an empty line) leaves a plain shell -- in a
 * pane ctui-term reopened it in after its shell ended, ctrl+d closes the
 * pane instead. A click runs a row. */
/* chdir/execvp/getcwd are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "app/appshell.h"
#include "base/config.h"
#include "base/hub.h"
#include "base/hubconn.h"
#include "base/spawn.h"
#include "dial.h"
#include "launcher/dirs.h"
#include "launcher/launcher.h"
#include "launcher/zcomp.h"
#include "look/icon.h"
#include "widgets/entry.h"
#include "xdg/apps.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define HINT                                                                   \
  "Enter run · Esc shell · 1-9 pinned · alt+1-9 folder · Tab complete"

/* names asked about: the tiles' and the listed apps' */
#define DIAL_ICONS 128
/* asked again for the names still looked up: after DIAL_ICON_MS, doubling
 * to a second, DIAL_ICON_TRIES times (~15 s: a cold cache's lookups, each
 * an SVG converted and filtered, take seconds for a dozen) */
#define DIAL_ICON_MS 250
#define DIAL_ICON_TRIES 18

/* where a row was drawn, for a click */
typedef struct {
  int y, x0, x1;
  int row; /* index into the dial's rows */
} HIT;

typedef struct {
  CTUI_WM_APPSHELL sh;
  CTUI_APP app;
  CTUI_WIDGET main_w;
  CTUI_WM_CONFIG *cfg;
  CTUI_WM_DIAL_CFG none; /* no "dial" object: no tiles */
  CTUI_WM_LAUNCHER l;
  CTUI_WM_DIAL d;
  char here[4096];
  char input[1024];
  CTUI_ENTRY entry;
  int sel;      /* a row of d, -1 none */
  int cand_top; /* the first candidate row shown */
  HIT hits[128];
  int hit_count;
  int done;             /* a pick (or a plain shell) was made */
  CTUI_WM_DIAL_ACT act; /* ... this one */
  char status[256];     /* why the last pick did nothing */
  CTUI_TIMER *scan;     /* the full scans, after the first frame */
  /* Tier 2: zsh's completion for a line's arguments, as the Meta
   * launcher's (launchview.c); started with the scans */
  CTUI_WM_ZCOMP zsh;
  CTUI_IO_WATCH *zsh_watch;
  int zsh_on;
  /* ctui-term's --on-exit brought it back after a shell ended
   * ($CTUI_WM_DIAL_REOPENED): ctrl+d on an empty line ends it, closing
   * the pane, instead of a plain shell */
  int reopened, close_pane;
  /* the icons of the tiles and the listed apps: Icon= names, their PNGs
   * from the supervisor (its "icon-paths": the Meta launcher's lookup) */
  CTUI_WM_HUBCONN conn;
  struct {
    char *name;
    char *path; /* NULL: not answered yet; "": none */
  } icons[DIAL_ICONS];
  int icon_count;
  CTUI_TIMER *icon_timer;
  int icon_tries;
  int icon_new; /* the screen wants a name not asked about yet */
} DIAL_UI;

/* the line as the filter sees it, and whether zsh completes it: its
 * arguments, not a search's words */
static const char *zsh_line(DIAL_UI *ui) {
  const char *in = ui->input + strspn(ui->input, " ");
  char url[4096];
  char canon[2200];

  if (!ui->zsh_on || ctui_wm_launcher_arg_start(in) < 0 ||
      ctui_wm_launcher_search(&ui->l, in, NULL, url, sizeof url, canon,
                              sizeof canon) == 2) {
    return NULL;
  }

  return in;
}

/* zsh's answer when it's for the line; else asks it (a query still out
 * for another line is aborted) and the paths show until it answers */
static const char *zsh_rows(DIAL_UI *ui) {
  const char *in = zsh_line(ui);
  CTUI_WM_ZCOMP *z = &ui->zsh;

  if (!in) {
    return NULL;
  }

  if (z->answered && strcmp(z->line, in) == 0) {
    return z->rows;
  }

  if (!z->busy || strcmp(z->line, in) != 0) {
    ctui_wm_zcomp_ask(z, in); /* not ready yet: the rc's end asks again */
  }

  return NULL;
}

static void refilter(DIAL_UI *ui) {
  ui->d.zsh_rows = zsh_rows(ui);
  ctui_wm_dial_filter(&ui->d, ui->input);
  ui->sel = -1;
  ui->cand_top = 0;

  /* a search the launcher preselects (`!gh x`) stays preselected */
  if (ui->l.presel >= 0) {
    for (int i = 0; i < ui->d.row_count; i++) {
      if (ui->d.rows[i].kind == CTUI_WM_DIAL_ROW_CAND &&
          ui->d.rows[i].index == ui->l.presel) {
        ui->sel = i;
      }
    }
  }
}

/* --- icons --- */

static int icon_find(const DIAL_UI *ui, const char *name) {
  for (int i = 0; i < ui->icon_count; i++) {
    if (strcmp(ui->icons[i].name, name) == 0) {
      return i;
    }
  }

  return -1;
}

/* name's image id, wanting it if it's new (0: none, or not yet) */
static unsigned int icon_id(DIAL_UI *ui, const char *name) {
  if (!name || !*name || !ctui_icon_enabled()) {
    return 0;
  }

  int i = icon_find(ui, name);
  if (i < 0 && ui->icon_count < DIAL_ICONS) {
    i = ui->icon_count++;
    ui->icons[i].name = strdup(name);
    ui->icons[i].path = NULL;
    ui->icon_new = 1;
  }

  return i >= 0 && ui->icons[i].path ? ctui_icon_id(ui->icons[i].path) : 0;
}

/* a tile's: its app's Icon=, a folder's, a line's terminal */
static const char *tile_icon(const DIAL_UI *ui, int tile) {
  const CTUI_WM_DIAL_TILE *dial_tile = &ui->d.cfg->tiles[tile];
  if (dial_tile->kind == CTUI_WM_DIAL_APP) {
    const CTUI_WM_APP *app =
        dial_tile->app ? ctui_wm_apps_find(&ui->l.apps, dial_tile->app) : NULL;
    return app ? app->icon : NULL;
  }

  return dial_tile->kind == CTUI_WM_DIAL_DIR         ? "folder"
         : dial_tile->kind == CTUI_WM_DIAL_WORKSPACE ? "view-split-left-right"
                                                     : "utilities-terminal";
}

static const char *cand_icon(const DIAL_UI *ui, int index) {
  const CTUI_WM_CAND *cand = &ui->l.cands[index];
  return cand->kind == CTUI_WM_CAND_APP && cand->app >= 0 &&
                 cand->app < ui->l.apps.count
             ? ui->l.apps.apps[cand->app].icon
             : NULL;
}

/* the names not answered yet, asked about; 1 if one was */
static int icons_ask(DIAL_UI *ui) {
  if (!ctui_wm_hubconn_connected(&ui->conn)) {
    return 0;
  }

  CTUI_BUF buf = {0};
  static const char head[] =
      "{\"cmd\":\"launcher\",\"action\":\"icon-paths\",\"names\":[";
  ctui_buf_add(&buf, head, sizeof head - 1);
  int count = 0;

  for (int i = 0; i < ui->icon_count; i++) {
    if (!ui->icons[i].path) {
      if (count++) {
        ctui_buf_add(&buf, ",", 1);
      }

      ctui_json_quote(&buf, ui->icons[i].name);
    }
  }

  ctui_buf_add(&buf, "]}", 2);
  if (count) {
    ctui_wm_hubconn_send(&ui->conn, buf.s);
  }

  free(buf.s);
  return count > 0;
}

static int handle_icon_timer(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  DIAL_UI *ui = self->widget_data;

  ctui_timer_cancel(ui->icon_timer);
  ui->icon_timer = NULL;

  if (icons_ask(ui) && ++ui->icon_tries < DIAL_ICON_TRIES) {
    int ms = DIAL_ICON_MS << (ui->icon_tries < 3 ? ui->icon_tries - 1 : 2);
    ui->icon_timer = ctui_timer_register(ms, self, handle_icon_timer);
  }

  return 0;
}

/* names wanted since the last ask (the screen drew new ones): asked soon */
static void icons_later(DIAL_UI *ui) {
  if (!ui->icon_timer && ctui_wm_hubconn_connected(&ui->conn)) {
    ui->icon_tries = 0;
    ui->icon_timer = ctui_timer_register(1, &ui->main_w, handle_icon_timer);
  }
}

static int on_hub(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  DIAL_UI *ui = conn->userdata;
  const CTUI_JSON *paths = msg ? ctui_json_get(msg, "icon_paths") : NULL;

  if (!msg) {
    return 0;
  }

  if (!paths) {
    return 0;
  }

  int changed = 0;
  for (int k = 0; paths->type == CTUI_JSON_OBJECT && k < paths->count; k++) {
    int i = icon_find(ui, paths->keys[k]);
    if (i >= 0 && !ui->icons[i].path) {
      ui->icons[i].path = strdup(ctui_json_str(&paths->items[k], ""));
      changed |= *ui->icons[i].path != '\0';
    }
  }

  return changed;
}

static void icons_free(DIAL_UI *ui) {
  for (int i = 0; i < ui->icon_count; i++) {
    free(ui->icons[i].name);
    free(ui->icons[i].path);
  }

  ui->icon_count = 0;
}

static void zsh_stop(DIAL_UI *ui, const char *why) {
  if (ui->zsh_on) {
    ctui_logf(E_INF, "[CTUI_WM:DIAL] - zsh completion off (%s) @ tick %d\n",
              why, ctui_tick_advance());
  }

  if (ui->zsh_watch) {
    ctui_io_unwatch(ui->zsh_watch);
    ui->zsh_watch = NULL;
  }

  ctui_wm_zcomp_stop(&ui->zsh);
  ui->zsh_on = 0;
}

static int handle_zsh(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  DIAL_UI *ui = self->widget_data;
  int rc = ctui_wm_zcomp_read(&ui->zsh);

  if (rc < 0) {
    zsh_stop(ui, "gone");
  }

  else if (rc == 0) {
    return 0;
  }

  refilter(ui); /* takes the answer (or, now that it's ready, asks) */
  return 1;
}

/* the launcher's "zsh" setting (on unless false); its rc beside the
 * hub's socket, as the Meta launcher's */
static void zsh_start(DIAL_UI *ui) {
  const CTUI_JSON *on =
      ui->cfg ? ctui_json_get(ui->cfg->launcher.settings, "zsh") : NULL;
  if (!ctui_json_bool(on, 1)) {
    return;
  }

  char dir[4096];
  snprintf(dir, sizeof dir, "%s", ctui_wm_hub_socket());
  char *slash = strrchr(dir, '/');

  if (!slash) {
    return;
  }

  *slash = '\0';
  mkdir(dir, 0700); /* there without a supervisor too (run by hand) */
  snprintf(slash, sizeof dir - (size_t)(slash - dir), "/zsh");

  if (ctui_wm_zcomp_start(&ui->zsh, dir, ui->here) != 0) {
    return;
  }

  ui->zsh_watch =
      ctui_io_watch(ui->zsh.fd, CTUI_IO_READ, &ui->main_w, handle_zsh);
  ui->zsh_on = ui->zsh_watch != NULL;

  if (!ui->zsh_on) {
    ctui_wm_zcomp_stop(&ui->zsh);
  }
}

/* Tab on a line zsh completes: its answer first, for at most 500 ms */
static void zsh_settle(DIAL_UI *ui) {
  struct timespec now;
  struct timespec now_ts;

  clock_gettime(CLOCK_MONOTONIC, &now);
  while (zsh_line(ui) && !ui->d.zsh_rows) {
    clock_gettime(CLOCK_MONOTONIC, &now_ts);
    long left = 500 - ((now_ts.tv_sec - now.tv_sec) * 1000 +
                       (now_ts.tv_nsec - now.tv_nsec) / 1000000);
    int rc = left > 0 ? ctui_wm_zcomp_wait(&ui->zsh, (int)left) : 0;

    if (rc < 0) {
      zsh_stop(ui, "gone");
    }

    else if (rc == 0) {
      break;
    }

    refilter(ui);
  }
}

/* what the line completes against, read after the first frame (the
 * Meta launcher's way, launchview.c): every desktop entry and $PATH. A
 * key typed meanwhile waits behind this (the run loop fires timers
 * first), so nothing picks against the partial index */
static int handle_scan(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  DIAL_UI *ui = self->widget_data;

  ctui_timer_cancel(ui->scan);
  ui->scan = NULL;
  ctui_wm_apps_scan(&ui->l.apps, NULL);
  ctui_wm_launcher_scan_path(&ui->l, NULL);
  zsh_start(ui);

  if (ctui_icon_enabled()) {
    ui->conn = (CTUI_WM_HUBCONN){
        .role = "dial", .widget = self, .on_message = on_hub, .userdata = ui};
    ctui_wm_hubconn_start(&ui->conn);
    icons_later(ui);
  }

  int sel = ui->sel;
  refilter(ui);

  if (sel >= 0 && sel < ui->d.row_count) {
    ui->sel = sel;
  }

  return 1;
}

static void age_text(long age, char *out, size_t cap) {
  if (age < 60) {
    snprintf(out, cap, "just now");
  }

  else if (age < 3600) {
    snprintf(out, cap, "%ld min ago", age / 60);
  }

  else if (age < 86400) {
    snprintf(out, cap, "%ld h ago", age / 3600);
  }

  else if (age < 2 * 86400) {
    snprintf(out, cap, "yesterday");
  }

  else {
    snprintf(out, cap, "%ld days ago", age / 86400);
  }
}

static void hit_add(DIAL_UI *ui, int y, int x0, int x1, int row) {
  if (ui->hit_count < (int)(sizeof ui->hits / sizeof *ui->hits)) {
    ui->hits[ui->hit_count++] = (HIT){y, x0, x1, row};
  }
}

static void main_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

/* a candidate's line: its label, its detail dimmed after it */
static void cand_text(const DIAL_UI *ui, int index, char *out, size_t cap) {
  const CTUI_WM_CAND *cand = &ui->l.cands[index];
  size_t len = strlen(cand->label);
  int slash = cand->is_dir && (len == 0 || cand->label[len - 1] != '/');

  snprintf(out, cap, "%s%s", cand->label, slash ? "/" : "");
}

/* a tile's label, a "›" after it when it opens on its program's folders */
static void tile_text(const CTUI_WM_DIAL *dial, int i, char *out, size_t cap) {
  ctui_wm_dial_tile_label(dial, i, out, cap);
  size_t len = strlen(out);

  if (ctui_wm_dial_opens(dial, i) && len + 5 < cap) {
    snprintf(out + len, cap - len, " \xe2\x80\xba");
  }
}

/* a folder's row: its key, pre and the path (~ for home) on the left,
 * how often and when on the right */
static void folder_row(DIAL_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       int y, int w, int i, const char *pre,
                       const CTUI_WM_DIR *dir) {
  const CTUI_STYLE *style = &ui->sh.style;
  const CTUI_WM_DIAL *dial = &ui->d;
  char path[4200];
  char when[64];
  char line[4600];

  ctui_wm_dial_tilde(dial->home, dir->path, path, sizeof path);
  age_text(dial->now - dir->last, when, sizeof when);
  char key[8] = "  ";

  if (dial->rows[i].key >= 0) {
    snprintf(key, sizeof key, "%d", dial->rows[i].key);
  }

  snprintf(line, sizeof line, "%s %s%s", key, pre, path);
  ctui_wm_appshell_list_row(&ui->sh, self, comp, y, 1, w - 2, line,
                            ui->sel == i);
  char right[96];
  snprintf(right, sizeof right, "%d\xc3\x97  %s", dir->count, when);
  int width = ctui_utf8_width(right);

  if (w - 2 - width > ctui_utf8_width(line) + 4) {
    ctui_widget_puts(self, comp, y, w - 2 - width, right,
                     ui->sel == i ? style->sel_fg : style->dim_fg,
                     ui->sel == i ? style->sel_bg : style->bg);
  }

  hit_add(ui, y, 1, w - 1, i);
}

static void main_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  DIAL_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh.style;
  const CTUI_WM_DIAL *dial = &ui->d;
  int w = self->w;
  int h = self->h;
  ui->hit_count = 0;
  char buf[4200];

  ctui_wm_dial_tilde(dial->home, ui->here, buf, sizeof buf);
  ctui_widget_puts_cut(self, comp, 0, 1, buf, w - 2, style->title_fg,
                       style->bg);
  ctui_widget_puts(self, comp, 1, 1, "\xe2\x9d\xaf", style->mark_fg, style->bg);
  ctui_entry_draw(self, comp, 1, 3, w - 4, &ui->entry, 1);

  if (!ui->input[0]) {
    /* the entry shows its placeholder only unfocused */
    ctui_widget_puts_cut(self, comp, 1, 5,
                         "type to filter, or a command to run", w - 6,
                         style->dim_fg, style->bg);
  }

  int y = 3;
  int bottom = h - (h > 8 ? 2 : 0); /* the hint row and one above it */

  /* a tile opened on its program's folders, then "here" */
  if (dial->open >= 0 && y < bottom) {
    ctui_wm_dial_tile_label(dial, dial->open, buf, sizeof buf);
    size_t len = strlen(buf);

    snprintf(buf + len, sizeof buf - len, " in");
    ctui_widget_puts_cut(self, comp, y++, 1, buf, w - 2, style->dim_fg,
                         style->bg);

    for (int i = 0; i < dial->prog_rows && y < bottom; i++) {
      folder_row(ui, self, comp, y++, w, i, "",
                 &dial->progs.d[dial->rows[i].index]);
    }

    for (int i = dial->prog_rows;
         i < dial->prog_rows + dial->dir_rows && y < bottom; i++) {
      /* a workspace's: the recent folders too */
      folder_row(ui, self, comp, y++, w, i, "",
                 &dial->dirs.d[dial->rows[i].index]);
    }

    if (y < bottom) {
      char here[4200];
      char line[4400];
      ctui_wm_dial_tilde(dial->home, ui->here, here, sizeof here);
      int at = dial->prog_rows + dial->dir_rows;

      snprintf(line, sizeof line, "0 here (%s)", here);
      ctui_wm_appshell_list_row(&ui->sh, self, comp, y, 1, w - 2, line,
                                ui->sel == at);
      hit_add(ui, y++, 1, w - 1, at);
    }

    y++;
  }

  if (dial->tile_rows && y < bottom) {
    ctui_widget_puts(self, comp, y++, 1, "Pinned", style->dim_fg, style->bg);
    /* an icon and a blank before the labels, where icons show */
    int icon_w = ctui_icon_enabled() ? CTUI_ICON_COLS + 1 : 0;
    int cellw = 6 + icon_w; /* a key, a blank, a short label */

    for (int i = 0; i < dial->tile_rows; i++) {
      tile_text(dial, dial->rows[i].index, buf, sizeof buf);
      int line_w = ctui_utf8_width(buf) + 5 + icon_w;

      cellw = line_w > cellw ? line_w : cellw;
    }

    cellw = cellw > 28 + icon_w ? 28 + icon_w : cellw;
    int per = (w - 2) / cellw > 0 ? (w - 2) / cellw : 1;

    for (int i = 0; i < dial->tile_rows && y < bottom; i++) {
      int x = 1 + (i % per) * cellw;
      int sel = ui->sel == i;
      unsigned char fg = sel ? style->sel_fg : style->fg;
      unsigned char bg = sel ? style->sel_bg : style->bg;
      char key[4] = "  ";

      if (dial->rows[i].key >= 0) {
        snprintf(key, sizeof key, "%d", dial->rows[i].key);
      }

      ctui_widget_puts(self, comp, y, x, key, sel ? fg : style->mark_fg, bg);
      tile_text(dial, dial->rows[i].index, buf, sizeof buf);
      ctui_widget_putc(self, comp, y, x + 1, ' ', fg, bg);

      if (icon_w) {
        for (int k = 0; k < icon_w; k++) {
          ctui_widget_putc(self, comp, y, x + 2 + k, ' ', fg, bg);
        }

        ctui_icon_put(self, comp, y, x + 2,
                      icon_id(ui, tile_icon(ui, dial->rows[i].index)), bg);
      }

      int count = ctui_widget_puts_cut(self, comp, y, x + 2 + icon_w, buf,
                                       cellw - 4 - icon_w, fg, bg);
      for (int k = x + 2 + icon_w + count; sel && k < x + cellw - 2; k++) {
        ctui_widget_putc(self, comp, y, k, ' ', fg, bg);
      }

      hit_add(ui, y, x, x + cellw - 2, i);
      if (i % per == per - 1 || i == dial->tile_rows - 1) {
        y++;
      }
    }

    y++;
  }

  /* typing a tile's program: its folders ("claude in ~/x") */
  if (dial->open < 0 && dial->prog_rows && y < bottom) {
    for (int i = dial->tile_rows;
         i < dial->tile_rows + dial->prog_rows && y < bottom; i++) {
      char prog[256] = "";
      char pre[300];

      ctui_wm_dial_tile_prog(dial, dial->rows[i].tile, prog, sizeof prog);
      snprintf(pre, sizeof pre, "%s in ", prog);
      folder_row(ui, self, comp, y++, w, i, pre,
                 &dial->progs.d[dial->rows[i].index]);
    }

    y++;
  }

  if (dial->open < 0 && dial->dir_rows && y < bottom) {
    ctui_widget_puts(self, comp, y++, 1, "Recent folders", style->dim_fg,
                     style->bg);
    int from = dial->tile_rows + dial->prog_rows;

    for (int i = from; i < from + dial->dir_rows && y < bottom; i++) {
      folder_row(ui, self, comp, y++, w, i, "",
                 &dial->dirs.d[dial->rows[i].index]);
    }

    y++;
  }

  int first =
      dial->tile_rows + dial->prog_rows + dial->dir_rows + (dial->open >= 0);
  if (dial->open >= 0) {
    first = dial->row_count; /* opened: no candidates */
  }

  int cands = dial->row_count - first;
  if (cands > 0 && y < bottom) {
    ctui_widget_puts(self, comp, y++, 1, "Run", style->dim_fg, style->bg);
    int room = bottom - y;

    if (ui->sel >= first) {
      int at = ui->sel - first;
      if (at < ui->cand_top) {
        ui->cand_top = at;
      }

      else if (room > 0 && at >= ui->cand_top + room) {
        ui->cand_top = at - room + 1;
      }
    }

    for (int i = first + ui->cand_top; i < dial->row_count && y < bottom; i++) {
      const CTUI_WM_CAND *cand = &ui->l.cands[dial->rows[i].index];
      cand_text(ui, dial->rows[i].index, buf, sizeof buf);
      char line[4300];
      /* an app's icon in the row's first cells, its label after a blank */
      unsigned int id = icon_id(ui, cand_icon(ui, dial->rows[i].index));

      snprintf(line, sizeof line, "%s%s", ctui_icon_enabled() ? "   " : "  ",
               buf);
      ctui_wm_appshell_list_row(&ui->sh, self, comp, y, 1, w - 2, line,
                                ui->sel == i);
      ctui_icon_put(self, comp, y, 1, id,
                    ui->sel == i ? style->sel_bg : style->bg);
      int width = ctui_utf8_width(line);

      if (cand->detail && *cand->detail && width + 4 < w - 2) {
        ctui_widget_puts_cut(self, comp, y, 1 + width + 2, cand->detail,
                             w - 3 - width - 2,
                             ui->sel == i ? style->sel_fg : style->dim_fg,
                             ui->sel == i ? style->sel_bg : style->bg);
      }

      hit_add(ui, y, 1, w - 1, i);
      y++;
    }
  }

  if (h > 8) {
    const char *hint =
        ui->status[0]     ? ui->status
        : dial->open >= 0 ? "Enter the top one · 1-9 folder · 0 here · Esc back"
                          : HINT;
    ctui_widget_puts_cut(self, comp, h - 1, 1, hint, w - 2,
                         ui->status[0] ? style->error_fg : style->dim_fg,
                         style->bg);
  }

  if (ui->icon_new) {
    /* asked about after this frame */
    ui->icon_new = 0;
    icons_later(ui);
  }
}

/* `workspace PANE<TAB>ws` to the ctui-term the dial runs in; 0, or -1
 * with why in why (outside ctui-term, or refused) */
static int ws_send(const char *workspace, char *why, size_t cap) {
  const char *sock = getenv("CTUI_WM_TERM_SOCKET");
  const char *pane = getenv("CTUI_WM_TERM_PANE");

  if (!sock || !*sock || !pane || !*pane) {
    snprintf(why, cap, "workspaces need ctui-term");
    return -1;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  if (fd < 0 || strlen(sock) >= sizeof addr.sun_path) {
    if (fd >= 0) {
      close(fd);
    }

    snprintf(why, cap, "ctui-term's socket: %s", strerror(errno));
    return -1;
  }

  memcpy(addr.sun_path, sock, strlen(sock) + 1);
  char reply[256] = "";
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "workspace %s\t%s\n", pane, workspace);
  int ok = connect(fd, (struct sockaddr *)&addr, sizeof addr) == 0 &&
           write(fd, buf.s, buf.len) == (ssize_t)buf.len;
  free(buf.s);
  size_t size = 0;
  struct pollfd poll_fd = {.fd = fd, .events = POLLIN};
  /* the layout resizes this pane: SIGWINCH interrupts the wait, which
   * goes on until the deadline */
  struct timespec now;
  struct timespec now_ts;

  clock_gettime(CLOCK_MONOTONIC, &now);
  while (ok && size + 1 < sizeof reply) {
    clock_gettime(CLOCK_MONOTONIC, &now_ts);
    long left = 2000 - ((now_ts.tv_sec - now.tv_sec) * 1000 +
                        (now_ts.tv_nsec - now.tv_nsec) / 1000000);
    int ready = left > 0 ? poll(&poll_fd, 1, (int)left) : 0;

    if (ready < 0 && errno == EINTR) {
      continue;
    }

    if (ready <= 0) {
      break;
    }

    ssize_t got = read(fd, reply + size, sizeof reply - 1 - size);
    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got <= 0) {
      break;
    }

    size += (size_t)got;
    if (memchr(reply, '\n', size)) {
      break;
    }
  }

  close(fd);
  reply[size] = '\0';
  reply[strcspn(reply, "\n")] = '\0';
  ctui_logf(E_INF, "[CTUI_WM:DIAL] - workspace %s: %s @ tick %d\n", workspace,
            ok ? reply : "not sent", ctui_tick_advance());

  if (ok && strcmp(reply, "ok") == 0) {
    return 0;
  }

  snprintf(why, cap, "workspace: %s",
           ok && *reply ? reply : "ctui-term didn't answer");
  return -1;
}

static void pick(DIAL_UI *ui, int row) {
  ui->status[0] = '\0';
  /* a tile whose program has folders opens on them first; opened, Enter
   * with nothing selected takes the top one */
  if (row >= 0 && ui->d.open < 0 &&
      ui->d.rows[row].kind == CTUI_WM_DIAL_ROW_TILE &&
      ctui_wm_dial_open(&ui->d, ui->d.rows[row].index)) {
    ctui_entry_clear(&ui->entry);
    refilter(ui);
    return;
  }

  if (row < 0 && ui->d.open >= 0 && ui->d.row_count > 0) {
    row = 0;
  }

  if (ctui_wm_dial_accept(&ui->d, ui->input, row, &ui->act) ==
      CTUI_WM_DIAL_NONE) {
    snprintf(ui->status, sizeof ui->status, "nothing to run there%s",
             row >= 0 && ui->d.rows[row].kind == CTUI_WM_DIAL_ROW_TILE
                 ? " (is its app installed?)"
                 : "");
    return;
  }

  /* a workspace: ctui-term lays the tab out first (the other panes
   * started), then this pane runs its own part */
  if (ui->act.ws[0] && ws_send(ui->act.ws, ui->status, sizeof ui->status)) {
    return;
  }

  ui->done = 1;
  ctui_app_quit();
}

static void plain_shell(DIAL_UI *ui) {
  ui->act = (CTUI_WM_DIAL_ACT){.kind = CTUI_WM_DIAL_SHELL};
  snprintf(ui->act.cwd, sizeof ui->act.cwd, "%s", ui->here);
  ui->done = 1;
  ctui_app_quit();
}

static void move_sel(DIAL_UI *ui, int by) {
  int count = ui->d.row_count;
  if (!count) {
    return;
  }

  int next_sel = ui->sel + by;
  ui->sel = next_sel < -1 ? count - 1 : next_sel >= count ? -1 : next_sel;
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  DIAL_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;
  int alt = (keypress->mods & CTUI_MOD_ALT) != 0;

  if (keypress->type == CTUI_KEY_CHAR && keypress->ch >= '0' &&
      keypress->ch <= '9' && (alt || !ui->input[0])) {
    int row = ctui_wm_dial_key_row(&ui->d, (int)(keypress->ch - '0'), alt);
    if (row >= 0) {
      pick(ui, row);
      return 1;
    }

    if (alt) {
      return 0;
    }
  }

  switch (keypress->type) {
  case CTUI_KEY_ENTER:
    pick(ui, ui->sel);
    return 1;
  case CTUI_KEY_ESC:
    if (ui->input[0]) {
      ctui_entry_clear(&ui->entry);
      refilter(ui);
      return 1;
    }

    if (ui->d.open >= 0) {
      /* back to the tiles */
      ctui_wm_dial_open(&ui->d, -1);
      refilter(ui);
      return 1;
    }

    plain_shell(ui);
    return 0;
  case CTUI_KEY_UP:
  case CTUI_KEY_BACKTAB:
    move_sel(ui, -1);
    return 1;
  case CTUI_KEY_DOWN:
    move_sel(ui, 1);
    return 1;
  case CTUI_KEY_PGUP:
    move_sel(ui, -5);
    return 1;
  case CTUI_KEY_PGDN:
    move_sel(ui, 5);
    return 1;
  case CTUI_KEY_TAB: {
    if (!ui->input[0]) {
      move_sel(ui, 1);
      return 1;
    }

    if (ui->sel < 0) {
      zsh_settle(ui);
    }

    const CTUI_WM_DIAL_ROW *dial_row =
        ui->sel >= 0 ? &ui->d.rows[ui->sel] : NULL;
    char out[sizeof ui->input];

    if (dial_row && dial_row->kind == CTUI_WM_DIAL_ROW_DIR) {
      ctui_wm_dial_tilde(ui->d.home, ui->d.dirs.d[dial_row->index].path, out,
                         sizeof out);
      size_t len = strlen(out);

      snprintf(out + len, sizeof out - len, "/");
    }

    else if (!ctui_wm_launcher_tab(&ui->l, ui->input,
                                   dial_row && dial_row->kind ==
                                                   CTUI_WM_DIAL_ROW_CAND
                                       ? dial_row->index
                                       : -1,
                                   out, sizeof out)) {
      return 0;
    }

    ctui_entry_set(&ui->entry, out);
    refilter(ui);
    return 1;
  }

  case CTUI_KEY_CHAR:
    if (keypress->ch == 0x04 && !ui->input[0] && ui->reopened) {
      ui->close_pane = ui->done = 1;
      ctui_app_quit();
      return 0;
    }

    if (keypress->ch == 0x03 || (keypress->ch == 0x04 && !ui->input[0])) {
      plain_shell(ui);
      return 0;
    }

    break;
  default:
    break;
  }

  if (ctui_entry_key(&ui->entry, keypress)) {
    ui->status[0] = '\0';
    refilter(ui);
    return 1;
  }

  return 0;
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  DIAL_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    move_sel(ui, mouse->action == CTUI_MOUSE_SCROLL_UP ? -1 : 1);
    return 1;
  }

  int over = -1;
  for (int i = 0; i < ui->hit_count; i++) {
    const HIT *h = &ui->hits[i];
    if (mouse->row == h->y && mouse->col >= h->x0 && mouse->col < h->x1) {
      over = h->row;
    }
  }

  if (ctui_wm_appshell_hovering(mouse)) {
    if (over >= 0 && over != ui->sel) {
      ui->sel = over;
      return 1;
    }

    return 0;
  }

  if (mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0 && over >= 0) {
    pick(ui, over);
    return 1;
  }

  return 0;
}

/* a GUI app, a file or a search: through the hub (the supervisor starts
 * it, as the launcher's do, and counts it), else detached from here */
static void start_elsewhere(DIAL_UI *ui, const CTUI_WM_DIAL_ACT *act) {
  if (act->kind == CTUI_WM_DIAL_OPEN) {
    ctui_wm_appshell_open(&ui->sh, act->arg);
    return;
  }

  int search = act->kind == CTUI_WM_DIAL_SEARCH;
  if (ui->sh.hub) {
    CTUI_BUF buf = {0};
    ctui_buf_add(&buf,
                 "{\"cmd\":\"launcher\",\"action\":\"run\",\"kind\":", 40);
    ctui_json_quote(&buf, search ? "search" : "app");
    ctui_buf_add(&buf, ",\"arg\":", 7);
    ctui_json_quote(&buf, search ? act->url : act->arg);
    ctui_buf_add(&buf, ",\"mode\":\"\",\"line\":", 18);
    ctui_json_quote(&buf, search ? act->arg : "");
    ctui_buf_add(&buf, "}", 1);
    int rc = ctui_wm_hub_tell(ctui_wm_hub_socket(), buf.s);

    ctui_logf(rc == 0 ? E_INF : E_WRN,
              "[CTUI_WM:DIAL] - %s through the hub: %s\n",
              search ? act->url : act->arg, rc == 0 ? "sent" : "failed");
    free(buf.s);

    if (rc == 0) {
      return;
    }
  }

  char **argv = NULL;
  const char *url_argv[] = {"xdg-open", act->url, NULL};

  if (!search) {
    const CTUI_WM_APP *app = ctui_wm_apps_find(&ui->l.apps, act->arg);
    argv = app ? ctui_wm_apps_argv(app) : NULL;
  }

  const char *const *run = search ? url_argv : (const char *const *)argv;
  if (run) {
    CTUI_WM_SPAWN spawn = {
        .argv = run, .cwd = "~", .flags = CTUI_WM_SPAWN_DETACH};
    CTUI_WM_PROC proc;
    int rc = ctui_wm_spawn(&spawn, &proc);

    ctui_logf(rc == 0 ? E_INF : E_WRN, "[CTUI_WM:DIAL] - %s here: %s\n", run[0],
              rc == 0 ? "started" : "failed");
  }

  ctui_wm_apps_argv_free(argv);
}

static const char *kind_name(CTUI_WM_DIAL_ACT_KIND kind) {
  static const char *const names[] = {"none", "shell", "line",
                                      "gui",  "open",  "search"};
  return names[kind];
}

static void usage(FILE *file) {
  fprintf(file, "usage: ctui-dial [--config=PATH] [--dry-run]\n"
                "       ctui-dial --note DIR\n"
                "  a blank tab's first screen: pinned tiles, recent folders, a "
                "line that runs;\n"
                "  a pick execs $SHELL (there, or running the line). --dry-run "
                "prints the pick\n"
                "  instead; --note adds DIR to the recent folders (a chpwd "
                "hook's)\n");
}

int main(int argc, char **argv) {
  static DIAL_UI state;
  DIAL_UI *ui = &state;

  if (ctui_wm_appshell_init(&ui->sh, "dial", &argc, argv) != 0) {
    return 2;
  }

  int dry = 0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
      usage(stdout);
      return 0;
    }

    else if (!strcmp(argv[i], "--dry-run")) {
      dry = 1;
    }

    else if (!strcmp(argv[i], "--note") && i + 1 < argc) {
      char file[4096];
      char abs[4096];

      ctui_wm_dirs_path(file, sizeof file);
      if (!getcwd(abs, sizeof abs)) {
        return 1;
      }

      char dir[4096];
      ctui_wm_dial_expand(getenv("HOME") ? getenv("HOME") : "/", abs,
                          argv[i + 1], dir, sizeof dir);
      return ctui_wm_dirs_note(file, dir, (long)time(NULL)) == 0 ? 0 : 1;
    }

    else {
      usage(stderr);
      return 2;
    }
  }

  const char *value = getenv("CTUI_WM_DIAL_REOPENED");
  ui->reopened = value && strcmp(value, "1") == 0;
  unsetenv("CTUI_WM_DIAL_REOPENED"); /* not the shell's, nor a dial's in it */
  const char *shell = getenv("SHELL");

  shell = shell && *shell ? shell : "/bin/sh";
  if (!getcwd(ui->here, sizeof ui->here)) {
    snprintf(ui->here, sizeof ui->here, "%s",
             getenv("HOME") ? getenv("HOME") : "/");
  }

  char err[512];
  ui->cfg = ctui_wm_config_load(ui->sh.config, err, sizeof err);

  if (!ui->cfg) {
    ctui_logf(E_WRN, "[CTUI_WM:DIAL] - %s: %s: no tiles\n", ui->sh.config, err);
  }

  ui->none = (CTUI_WM_DIAL_CFG){.recent = 8};
  const CTUI_WM_DIAL_CFG *dial_cfg = ui->cfg ? &ui->cfg->dial : &ui->none;

  long now = (long)time(NULL);
  ctui_wm_launcher_init(&ui->l);
  /* the first frame needs only the pinned apps' names: their own files;
   * every .desktop and $PATH (~8 ms of ~11) come after it (handle_scan) */
  const char *ids[CTUI_WM_DIAL_TILES] = {0};
  int nid = 0;

  for (int i = 0; i < dial_cfg->tile_count; i++) {
    if (dial_cfg->tiles[i].kind == CTUI_WM_DIAL_APP && dial_cfg->tiles[i].app) {
      ids[nid++] = dial_cfg->tiles[i].app;
    }
  }

  ctui_wm_apps_scan_ids(&ui->l.apps, NULL, ids, nid);
  ctui_wm_sites_load(&ui->l.sites);
  ui->l.now = now;
  char file[4096];
  const char *st = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");

  if (st && *st) {
    snprintf(file, sizeof file, "%s/ctui-wm/launcher.json", st);
  }

  else {
    snprintf(file, sizeof file, "%s/.local/state/ctui-wm/launcher.json",
             home && *home ? home : "/tmp");
  }

  ctui_wm_launcher_hist_read(&ui->l, file); /* the Meta launcher's, read */
  CTUI_WM_DIRS dirs = {0};

  ctui_wm_dirs_path(file, sizeof file);
  ctui_wm_dirs_read(&dirs, file);
  ctui_wm_dirs_prune(&dirs, NULL);
  ctui_wm_dial_init(&ui->d, dial_cfg, &ui->l, &dirs, ui->here, now);
  CTUI_WM_DIRS progs = {0};
  char progs_file[4096];

  ctui_wm_dirs_progs_path(progs_file, sizeof progs_file);
  ctui_wm_dirs_read(&progs, progs_file);
  ctui_wm_dirs_prune(&progs, NULL);
  ctui_wm_dial_set_progs(&ui->d, &progs);
  ui->entry = (CTUI_ENTRY){
      .buf = ui->input, .cap = sizeof ui->input, .style = &ui->sh.style};
  refilter(ui);

  CTUI_GFX_MODE mode = CTUI_GFX_ANSI16;
  int rows;
  int cols;

  if (ctui_wm_appshell_start(&ui->sh, E_WRN | E_ERR, &mode, &rows, &cols) !=
      0) {
    fprintf(stderr, "ctui-dial: no terminal: a plain shell\n");
    execl(shell, shell, (char *)NULL);
    return 1;
  }

  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  ui->main_w = ctui_widget_make(0, 0, 0, 0, ui, main_render, main_layout);
  CTUI_WIDGET *widgets[] = {&ui->main_w};

  if (ctui_app_init(&ui->app, widgets, 1, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-dial: can't set up the app\n");
    return 1;
  }

  ctui_wm_appshell_setup(&ui->sh, &ui->app, &ui->main_w);
  ui->app.quit_on_esc = 0;
  ctui_ui_name(ui->sh.ui, &ui->entry, "line", CTUI_UI_RDONLY, NULL, NULL);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->main_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->main_w, on_mouse);
  ui->scan = ctui_timer_register(1, &ui->main_w, handle_scan);

  if (!ui->scan) {
    handle_scan(&ui->main_w, NULL);
  }

  ctui_wm_appshell_attach(&ui->sh, screen);
  ctui_app_run(&ui->app, screen, 0);
  zsh_stop(ui, "done"); /* not into the shell exec'd next */
  ctui_wm_appshell_done(&ui->sh);
  ctui_app_free(&ui->app);
  ctui_wm_appshell_stop(&ui->sh);
  ctui_screen_free(screen);
  ctui_shutdown();

  if (ui->close_pane) {
    ctui_logf(E_INF, "[CTUI_WM:DIAL] - ctrl+d: the pane closes\n");
    ctui_wm_dial_free(&ui->d);
    icons_free(ui);
    ctui_wm_launcher_free(&ui->l);
    ctui_wm_config_free(ui->cfg);

    return 0;
  }

  CTUI_WM_DIAL_ACT dial_act = ui->act;
  if (!ui->done) {
    /* input ended (the pane closed under us) */
    dial_act = (CTUI_WM_DIAL_ACT){.kind = CTUI_WM_DIAL_SHELL};
    snprintf(dial_act.cwd, sizeof dial_act.cwd, "%s", ui->here);
  }

  if (dial_act.kind == CTUI_WM_DIAL_GUI || dial_act.kind == CTUI_WM_DIAL_OPEN ||
      dial_act.kind == CTUI_WM_DIAL_SEARCH) {
    if (!dry) {
      start_elsewhere(ui, &dial_act);
    }

    snprintf(dial_act.cwd, sizeof dial_act.cwd, "%s", ui->here);
  }

  /* ctui-term notes a pane's folders itself (termcwd.c); elsewhere the
   * dial does, for the folders it opens */
  if (!getenv("CTUI_WM_TERM_PANE") && strcmp(dial_act.cwd, ui->here) != 0 &&
      !dry) {
    ctui_wm_dirs_note(file, dial_act.cwd, now);
  }

  char *exec_argv[6];
  ctui_wm_dial_argv(shell, &dial_act, exec_argv);
  ctui_wm_dial_free(&ui->d);
  icons_free(ui);

  if (dry) {
    char where[4096];
    ctui_wm_dial_tilde(ui->d.home, dial_act.cwd, where, sizeof where);
    printf("%s\t%s\t%s\n", kind_name(dial_act.kind), where,
           dial_act.kind == CTUI_WM_DIAL_LINE ? dial_act.arg : "");
    ctui_wm_launcher_free(&ui->l);
    ctui_wm_config_free(ui->cfg);

    return 0;
  }

  ctui_logf(E_INF, "[CTUI_WM:DIAL] - %s in %s%s%s\n", kind_name(dial_act.kind),
            dial_act.cwd, dial_act.kind == CTUI_WM_DIAL_LINE ? ": " : "",
            dial_act.kind == CTUI_WM_DIAL_LINE ? dial_act.arg : "");
  if (chdir(dial_act.cwd) != 0) {
    fprintf(stderr, "ctui-dial: %s: %s\n", dial_act.cwd, strerror(errno));
  }

  execvp(exec_argv[0], exec_argv);
  fprintf(stderr, "ctui-dial: %s: %s\n", exec_argv[0], strerror(errno));
  execl("/bin/sh", "sh", (char *)NULL);

  return 127;
}
