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
#include "base/spawn.h"
#include "dial.h"
#include "launcher/dirs.h"
#include "launcher/launcher.h"
#include "launcher/zcomp.h"
#include "widgets/entry.h"
#include "xdg/apps.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define HINT                                                                   \
  "Enter run · Esc shell · 1-9 pinned · alt+1-9 folder · Tab complete"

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
} DIAL_UI;

/* the line as the filter sees it, and whether zsh completes it: its
 * arguments, not a search's words */
static const char *zsh_line(DIAL_UI *ui) {
  const char *in = ui->input + strspn(ui->input, " ");
  char url[4096], canon[2200];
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

static int handle_zsh(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  DIAL_UI *ui = self->widget_data;
  int r = ctui_wm_zcomp_read(&ui->zsh);
  if (r < 0) {
    zsh_stop(ui, "gone");
  } else if (r == 0) {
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
  struct timespec t0, t;
  clock_gettime(CLOCK_MONOTONIC, &t0);
  while (zsh_line(ui) && !ui->d.zsh_rows) {
    clock_gettime(CLOCK_MONOTONIC, &t);
    long left = 500 - ((t.tv_sec - t0.tv_sec) * 1000 +
                       (t.tv_nsec - t0.tv_nsec) / 1000000);
    int r = left > 0 ? ctui_wm_zcomp_wait(&ui->zsh, (int)left) : 0;
    if (r < 0) {
      zsh_stop(ui, "gone");
    } else if (r == 0) {
      break;
    }
    refilter(ui);
  }
}

/* what the line completes against, read after the first frame (the
 * Meta launcher's way, launchview.c): every desktop entry and $PATH. A
 * key typed meanwhile waits behind this (the run loop fires timers
 * first), so nothing picks against the partial index */
static int handle_scan(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  DIAL_UI *ui = self->widget_data;
  ctui_timer_cancel(ui->scan);
  ui->scan = NULL;
  ctui_wm_apps_scan(&ui->l.apps, NULL);
  ctui_wm_launcher_scan_path(&ui->l, NULL);
  zsh_start(ui);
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
  } else if (age < 3600) {
    snprintf(out, cap, "%ld min ago", age / 60);
  } else if (age < 86400) {
    snprintf(out, cap, "%ld h ago", age / 3600);
  } else if (age < 2 * 86400) {
    snprintf(out, cap, "yesterday");
  } else {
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
  const CTUI_WM_CAND *c = &ui->l.cands[index];
  size_t n = strlen(c->label);
  int slash = c->is_dir && (n == 0 || c->label[n - 1] != '/');
  snprintf(out, cap, "%s%s", c->label, slash ? "/" : "");
}

static void main_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  DIAL_UI *ui = self->widget_data;
  const CTUI_STYLE *st = &ui->sh.style;
  const CTUI_WM_DIAL *d = &ui->d;
  int w = self->w, h = self->h;
  ui->hit_count = 0;
  char buf[4200];

  ctui_wm_dial_tilde(d->home, ui->here, buf, sizeof buf);
  ctui_widget_puts_cut(self, comp, 0, 1, buf, w - 2, st->title_fg, st->bg);
  ctui_widget_puts(self, comp, 1, 1, "\xe2\x9d\xaf", st->mark_fg, st->bg);
  ctui_entry_draw(self, comp, 1, 3, w - 4, &ui->entry, 1);
  if (!ui->input[0]) { /* the entry shows its placeholder only unfocused */
    ctui_widget_puts_cut(self, comp, 1, 5,
                         "type to filter, or a command to run", w - 6,
                         st->dim_fg, st->bg);
  }

  int y = 3;
  int bottom = h - (h > 8 ? 2 : 0); /* the hint row and one above it */
  if (d->tile_rows && y < bottom) {
    ctui_widget_puts(self, comp, y++, 1, "Pinned", st->dim_fg, st->bg);
    int cellw = 6; /* a key, a blank, a short label */
    for (int i = 0; i < d->tile_rows; i++) {
      ctui_wm_dial_tile_label(d, d->rows[i].index, buf, sizeof buf);
      int lw = ctui_utf8_width(buf) + 5;
      cellw = lw > cellw ? lw : cellw;
    }
    cellw = cellw > 28 ? 28 : cellw;
    int per = (w - 2) / cellw > 0 ? (w - 2) / cellw : 1;
    for (int i = 0; i < d->tile_rows && y < bottom; i++) {
      int x = 1 + (i % per) * cellw;
      int sel = ui->sel == i;
      unsigned char fg = sel ? st->sel_fg : st->fg,
                    bg = sel ? st->sel_bg : st->bg;
      char key[4] = "  ";
      if (d->rows[i].key >= 0) {
        snprintf(key, sizeof key, "%d", d->rows[i].key);
      }
      ctui_widget_puts(self, comp, y, x, key, sel ? fg : st->mark_fg, bg);
      ctui_wm_dial_tile_label(d, d->rows[i].index, buf, sizeof buf);
      ctui_widget_putc(self, comp, y, x + 1, ' ', fg, bg);
      int n =
          ctui_widget_puts_cut(self, comp, y, x + 2, buf, cellw - 4, fg, bg);
      for (int k = x + 2 + n; sel && k < x + cellw - 2; k++) {
        ctui_widget_putc(self, comp, y, k, ' ', fg, bg);
      }
      hit_add(ui, y, x, x + cellw - 2, i);
      if (i % per == per - 1 || i == d->tile_rows - 1) {
        y++;
      }
    }
    y++;
  }
  if (d->dir_rows && y < bottom) {
    ctui_widget_puts(self, comp, y++, 1, "Recent folders", st->dim_fg, st->bg);
    for (int i = d->tile_rows; i < d->tile_rows + d->dir_rows && y < bottom;
         i++) {
      const CTUI_WM_DIR *dir = &d->dirs.d[d->rows[i].index];
      char path[4200], when[64], line[4400];
      ctui_wm_dial_tilde(d->home, dir->path, path, sizeof path);
      age_text(d->now - dir->last, when, sizeof when);
      char key[8] = "  ";
      if (d->rows[i].key >= 0) {
        snprintf(key, sizeof key, "%d", d->rows[i].key);
      }
      snprintf(line, sizeof line, "%s %s", key, path);
      ctui_wm_appshell_list_row(&ui->sh, self, comp, y, 1, w - 2, line,
                                ui->sel == i);
      char right[96];
      snprintf(right, sizeof right, "%d\xc3\x97  %s", dir->count, when);
      int rw = ctui_utf8_width(right);
      if (w - 2 - rw > ctui_utf8_width(line) + 4) {
        ctui_widget_puts(self, comp, y, w - 2 - rw, right,
                         ui->sel == i ? st->sel_fg : st->dim_fg,
                         ui->sel == i ? st->sel_bg : st->bg);
      }
      hit_add(ui, y, 1, w - 1, i);
      y++;
    }
    y++;
  }
  int first = d->tile_rows + d->dir_rows;
  int cands = d->row_count - first;
  if (cands > 0 && y < bottom) {
    ctui_widget_puts(self, comp, y++, 1, "Run", st->dim_fg, st->bg);
    int room = bottom - y;
    if (ui->sel >= first) {
      int at = ui->sel - first;
      if (at < ui->cand_top) {
        ui->cand_top = at;
      } else if (room > 0 && at >= ui->cand_top + room) {
        ui->cand_top = at - room + 1;
      }
    }
    for (int i = first + ui->cand_top; i < d->row_count && y < bottom; i++) {
      const CTUI_WM_CAND *c = &ui->l.cands[d->rows[i].index];
      cand_text(ui, d->rows[i].index, buf, sizeof buf);
      char line[4300];
      snprintf(line, sizeof line, "  %s", buf);
      ctui_wm_appshell_list_row(&ui->sh, self, comp, y, 1, w - 2, line,
                                ui->sel == i);
      int lw = ctui_utf8_width(line);
      if (c->detail && *c->detail && lw + 4 < w - 2) {
        ctui_widget_puts_cut(self, comp, y, 1 + lw + 2, c->detail,
                             w - 3 - lw - 2,
                             ui->sel == i ? st->sel_fg : st->dim_fg,
                             ui->sel == i ? st->sel_bg : st->bg);
      }
      hit_add(ui, y, 1, w - 1, i);
      y++;
    }
  }
  if (h > 8) {
    const char *hint = ui->status[0] ? ui->status : HINT;
    ctui_widget_puts_cut(self, comp, h - 1, 1, hint, w - 2,
                         ui->status[0] ? st->error_fg : st->dim_fg, st->bg);
  }
}

static void pick(DIAL_UI *ui, int row) {
  ui->status[0] = '\0';
  if (ctui_wm_dial_accept(&ui->d, ui->input, row, &ui->act) ==
      CTUI_WM_DIAL_NONE) {
    snprintf(ui->status, sizeof ui->status, "nothing to run there%s",
             row >= 0 && ui->d.rows[row].kind == CTUI_WM_DIAL_ROW_TILE
                 ? " (is its app installed?)"
                 : "");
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
  int n = ui->d.row_count;
  if (!n) {
    return;
  }
  int s = ui->sel + by;
  ui->sel = s < -1 ? n - 1 : s >= n ? -1 : s;
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  DIAL_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  int alt = (kp->mods & CTUI_MOD_ALT) != 0;
  if (kp->type == CTUI_KEY_CHAR && kp->ch >= '0' && kp->ch <= '9' &&
      (alt || !ui->input[0])) {
    int row = ctui_wm_dial_key_row(&ui->d, (int)(kp->ch - '0'), alt);
    if (row >= 0) {
      pick(ui, row);
      return 1;
    }
    if (alt) {
      return 0;
    }
  }
  switch (kp->type) {
  case CTUI_KEY_ENTER:
    pick(ui, ui->sel);
    return 1;
  case CTUI_KEY_ESC:
    if (ui->input[0]) {
      ctui_entry_clear(&ui->entry);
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
    const CTUI_WM_DIAL_ROW *r = ui->sel >= 0 ? &ui->d.rows[ui->sel] : NULL;
    char out[sizeof ui->input];
    if (r && r->kind == CTUI_WM_DIAL_ROW_DIR) {
      ctui_wm_dial_tilde(ui->d.home, ui->d.dirs.d[r->index].path, out,
                         sizeof out);
      size_t n = strlen(out);
      snprintf(out + n, sizeof out - n, "/");
    } else if (!ctui_wm_launcher_tab(
                   &ui->l, ui->input,
                   r && r->kind == CTUI_WM_DIAL_ROW_CAND ? r->index : -1, out,
                   sizeof out)) {
      return 0;
    }
    ctui_entry_set(&ui->entry, out);
    refilter(ui);
    return 1;
  }
  case CTUI_KEY_CHAR:
    if (kp->ch == 0x04 && !ui->input[0] && ui->reopened) {
      ui->close_pane = ui->done = 1;
      ctui_app_quit();
      return 0;
    }
    if (kp->ch == 0x03 || (kp->ch == 0x04 && !ui->input[0])) {
      plain_shell(ui);
      return 0;
    }
    break;
  default:
    break;
  }
  if (ctui_entry_key(&ui->entry, kp)) {
    ui->status[0] = '\0';
    refilter(ui);
    return 1;
  }
  return 0;
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  DIAL_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    move_sel(ui, m->action == CTUI_MOUSE_SCROLL_UP ? -1 : 1);
    return 1;
  }
  int over = -1;
  for (int i = 0; i < ui->hit_count; i++) {
    const HIT *h = &ui->hits[i];
    if (m->row == h->y && m->col >= h->x0 && m->col < h->x1) {
      over = h->row;
    }
  }
  if (ctui_wm_appshell_hovering(m)) {
    if (over >= 0 && over != ui->sel) {
      ui->sel = over;
      return 1;
    }
    return 0;
  }
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0 && over >= 0) {
    pick(ui, over);
    return 1;
  }
  return 0;
}

/* a GUI app, a file or a search: through the hub (the supervisor starts
 * it, as the launcher's do, and counts it), else detached from here */
static void start_elsewhere(DIAL_UI *ui, const CTUI_WM_DIAL_ACT *a) {
  if (a->kind == CTUI_WM_DIAL_OPEN) {
    ctui_wm_appshell_open(&ui->sh, a->arg);
    return;
  }
  int search = a->kind == CTUI_WM_DIAL_SEARCH;
  if (ui->sh.hub) {
    CTUI_BUF b = {0};
    ctui_buf_add(&b, "{\"cmd\":\"launcher\",\"action\":\"run\",\"kind\":", 40);
    ctui_json_quote(&b, search ? "search" : "app");
    ctui_buf_add(&b, ",\"arg\":", 7);
    ctui_json_quote(&b, search ? a->url : a->arg);
    ctui_buf_add(&b, ",\"mode\":\"\",\"line\":", 18);
    ctui_json_quote(&b, search ? a->arg : "");
    ctui_buf_add(&b, "}", 1);
    int rc = ctui_wm_hub_tell(ctui_wm_hub_socket(), b.s);
    ctui_logf(rc == 0 ? E_INF : E_WRN,
              "[CTUI_WM:DIAL] - %s through the hub: %s\n",
              search ? a->url : a->arg, rc == 0 ? "sent" : "failed");
    free(b.s);
    if (rc == 0) {
      return;
    }
  }
  char **argv = NULL;
  const char *url_argv[] = {"xdg-open", a->url, NULL};
  if (!search) {
    const CTUI_WM_APP *app = ctui_wm_apps_find(&ui->l.apps, a->arg);
    argv = app ? ctui_wm_apps_argv(app) : NULL;
  }
  const char *const *run = search ? url_argv : (const char *const *)argv;
  if (run) {
    CTUI_WM_SPAWN s = {.argv = run, .cwd = "~", .flags = CTUI_WM_SPAWN_DETACH};
    CTUI_WM_PROC p;
    int rc = ctui_wm_spawn(&s, &p);
    ctui_logf(rc == 0 ? E_INF : E_WRN, "[CTUI_WM:DIAL] - %s here: %s\n", run[0],
              rc == 0 ? "started" : "failed");
  }
  ctui_wm_apps_argv_free(argv);
}

static const char *kind_name(CTUI_WM_DIAL_ACT_KIND k) {
  static const char *const names[] = {"none", "shell", "line",
                                      "gui",  "open",  "search"};
  return names[k];
}

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-dial [--config=PATH] [--dry-run]\n"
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
    } else if (!strcmp(argv[i], "--dry-run")) {
      dry = 1;
    } else if (!strcmp(argv[i], "--note") && i + 1 < argc) {
      char file[4096], abs[4096];
      ctui_wm_dirs_path(file, sizeof file);
      if (!getcwd(abs, sizeof abs)) {
        return 1;
      }
      char dir[4096];
      ctui_wm_dial_expand(getenv("HOME") ? getenv("HOME") : "/", abs,
                          argv[i + 1], dir, sizeof dir);
      return ctui_wm_dirs_note(file, dir, (long)time(NULL)) == 0 ? 0 : 1;
    } else {
      usage(stderr);
      return 2;
    }
  }
  const char *re = getenv("CTUI_WM_DIAL_REOPENED");
  ui->reopened = re && strcmp(re, "1") == 0;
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
  const CTUI_WM_DIAL_CFG *dc = ui->cfg ? &ui->cfg->dial : &ui->none;

  long now = (long)time(NULL);
  ctui_wm_launcher_init(&ui->l);
  /* the first frame needs only the pinned apps' names: their own files;
   * every .desktop and $PATH (~8 ms of ~11) come after it (handle_scan) */
  const char *ids[CTUI_WM_DIAL_TILES] = {0};
  int nid = 0;
  for (int i = 0; i < dc->tile_count; i++) {
    if (dc->tiles[i].kind == CTUI_WM_DIAL_APP && dc->tiles[i].app) {
      ids[nid++] = dc->tiles[i].app;
    }
  }
  ctui_wm_apps_scan_ids(&ui->l.apps, NULL, ids, nid);
  ctui_wm_sites_load(&ui->l.sites);
  ui->l.now = now;
  char file[4096];
  const char *st = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  if (st && *st) {
    snprintf(file, sizeof file, "%s/ctui-wm/launcher.json", st);
  } else {
    snprintf(file, sizeof file, "%s/.local/state/ctui-wm/launcher.json",
             home && *home ? home : "/tmp");
  }
  ctui_wm_launcher_hist_read(&ui->l, file); /* the Meta launcher's, read */
  CTUI_WM_DIRS dirs = {0};
  ctui_wm_dirs_path(file, sizeof file);
  ctui_wm_dirs_read(&dirs, file);
  ctui_wm_dirs_prune(&dirs, NULL);
  ctui_wm_dial_init(&ui->d, dc, &ui->l, &dirs, ui->here, now);
  ui->entry = (CTUI_ENTRY){
      .buf = ui->input, .cap = sizeof ui->input, .style = &ui->sh.style};
  refilter(ui);

  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  int rows, cols;
  if (ctui_wm_appshell_start(&ui->sh, E_WRN | E_ERR, &gfx, &rows, &cols) != 0) {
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
    ctui_wm_launcher_free(&ui->l);
    ctui_wm_config_free(ui->cfg);
    return 0;
  }
  CTUI_WM_DIAL_ACT a = ui->act;
  if (!ui->done) { /* input ended (the pane closed under us) */
    a = (CTUI_WM_DIAL_ACT){.kind = CTUI_WM_DIAL_SHELL};
    snprintf(a.cwd, sizeof a.cwd, "%s", ui->here);
  }
  if (a.kind == CTUI_WM_DIAL_GUI || a.kind == CTUI_WM_DIAL_OPEN ||
      a.kind == CTUI_WM_DIAL_SEARCH) {
    if (!dry) {
      start_elsewhere(ui, &a);
    }
    snprintf(a.cwd, sizeof a.cwd, "%s", ui->here);
  }
  /* ctui-term notes a pane's folders itself (termcwd.c); elsewhere the
   * dial does, for the folders it opens */
  if (!getenv("CTUI_WM_TERM_PANE") && strcmp(a.cwd, ui->here) != 0 && !dry) {
    ctui_wm_dirs_note(file, a.cwd, now);
  }
  char *exec_argv[6];
  ctui_wm_dial_argv(shell, &a, exec_argv);
  ctui_wm_dial_free(&ui->d);
  if (dry) {
    char where[4096];
    ctui_wm_dial_tilde(ui->d.home, a.cwd, where, sizeof where);
    printf("%s\t%s\t%s\n", kind_name(a.kind), where,
           a.kind == CTUI_WM_DIAL_LINE ? a.arg : "");
    ctui_wm_launcher_free(&ui->l);
    ctui_wm_config_free(ui->cfg);
    return 0;
  }
  ctui_logf(E_INF, "[CTUI_WM:DIAL] - %s in %s%s%s\n", kind_name(a.kind), a.cwd,
            a.kind == CTUI_WM_DIAL_LINE ? ": " : "",
            a.kind == CTUI_WM_DIAL_LINE ? a.arg : "");
  if (chdir(a.cwd) != 0) {
    fprintf(stderr, "ctui-dial: %s: %s\n", a.cwd, strerror(errno));
  }
  execvp(exec_argv[0], exec_argv);
  fprintf(stderr, "ctui-dial: %s: %s\n", exec_argv[0], strerror(errno));
  execl("/bin/sh", "sh", (char *)NULL);
  return 127;
}
