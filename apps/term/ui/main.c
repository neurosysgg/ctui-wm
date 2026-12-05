/* ctui-term: a terminal of our own (notes/terminal.md t1-t2) -- tabs of
 * panes (apps/term/termmux.h), each a program on a pty emulated by
 * libghostty-vt (apps/term/vt.h), the active tab drawn as one grid of
 * ctui cells with borders between its panes: `-w` a window on the
 * desktop's ctui-host (ctui's link/hostwin.h: its Vulkan, no device of ours),
 * else inside the terminal it's started from (the harness's, a check against
 * kitty).
 *
 * Its own keys, ahead of the program's (docs/term.md "Keys"):
 * ctrl+shift+c / v copy and paste, ctrl+shift+f finds (Enter / Down the
 * next match, shift+Enter / Up the one before, Esc closes), shift+PgUp /
 * PgDn / Home / End scroll the history; ctrl+shift+t a new tab,
 * ctrl+shift+Enter a split beside, ctrl+shift+alt+1..4 the presets
 * (halves, stack, 55/27.5, quad), ctrl+shift+w closes the pane,
 * ctrl+shift+left / right the tab before / after, ctrl+alt+arrows the
 * pane that way. The left button
 * focuses a pane and selects (shift with it while the program takes the
 * mouse). */
#define _GNU_SOURCE

#include "base/config.h"
#include "compositor/wlsel.h"
#include "ctui.h"
#include "launcher/dirs.h"
#include "link/hostwin.h"
#include "look/drawn.h"
#include "look/icon.h"
#include "look/lookconf.h"
#include "pty.h"
#include "term_ui.h"
#include "termdnd.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static TERM_UI term_ui; /* the app's one state object: the hooks' context */

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

static CTUI_WM_TERM_RECT area_of(const TERM_UI *ui) {
  return (CTUI_WM_TERM_RECT){0, 0, ui->cols, ui->rows};
}

static TERM_PANE *pane_data(const TERM_UI *ui, int pane_id) {
  CTUI_WM_TERM_PANE *p = ctui_wm_term_mux_pane(&ui->mux, pane_id, NULL);
  return p ? p->data : NULL;
}

TERM_PANE *term_ui_pane(TERM_UI *ui, int id) { return pane_data(ui, id); }

static TERM_PANE *focused_pane(const TERM_UI *ui) {
  CTUI_WM_TERM_PANE *p = ctui_wm_term_mux_focused(&ui->mux);
  return p ? p->data : NULL;
}

/* the active tab laid out: its places into pl, their count */
static int places(const TERM_UI *ui, CTUI_WM_TERM_PLACE *pl) {
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(&ui->mux);
  int n = t ? ctui_wm_term_mux_layout(t, area_of(ui), pl, TERM_MAX_PLACES) : 0;
  return n < TERM_MAX_PLACES ? n : TERM_MAX_PLACES;
}

TERM_PANE *term_ui_pane_at(TERM_UI *ui, int row, int col,
                           CTUI_WM_TERM_RECT *r) {
  CTUI_WM_TERM_PLACE pl[TERM_MAX_PLACES];
  int n = places(ui, pl);
  for (int i = 0; i < n; i++) {
    const CTUI_WM_TERM_RECT *q = &pl[i].r;
    int x = col - ui->grid_w.x, y = row - ui->grid_w.y;
    if (pl[i].pane && x >= q->x && x < q->x + q->w && y >= q->y &&
        y < q->y + q->h) {
      *r = *q;
      return pl[i].pane->data;
    }
  }
  return NULL;
}

static void send(TERM_PANE *tp, const char *b, size_t n) {
  /* behind drag and drop's codes still waiting for the pty, if any */
  if (n && tp->ui->dnd && ctui_wm_term_dnd_write(tp->ui->dnd, tp->id, b, n)) {
    return;
  }
  if (n && ctui_wm_term_pty_write(tp->fd, b, n) < (long)n) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - pane %d's pty took %zu bytes short\n",
              tp->id, n);
  }
}

/* the window's title: the focused pane's */
static void retitle(TERM_UI *ui) {
  CTUI_WM_TERM_PANE *p = ctui_wm_term_mux_focused(&ui->mux);
  const char *t = p && p->title ? p->title : "ctui-term";
  /* a zone's surface has no caption to show it */
  if (!ui->hostwin || ui->zone || (ui->title && strcmp(ui->title, t) == 0)) {
    return;
  }
  free(ui->title);
  ui->title = strdup(t);
  ctui_hostwin_title(ui->hostwin, t);
}

/* the focus reports: the pane that had it told it's gone, the one that
 * has it now told (while the window has the keyboard) */
static void tell_focus(TERM_UI *ui) {
  TERM_PANE *f = ui->focused ? focused_pane(ui) : NULL;
  int now = f ? f->id : 0;
  if (now == ui->told) {
    return;
  }
  char out[8];
  TERM_PANE *was = ui->told ? pane_data(ui, ui->told) : NULL;
  for (int i = 0; i < 2; i++) {
    TERM_PANE *tp = i ? f : was;
    if (!tp) {
      continue;
    }
    CTUI_FOCUS_EVENT_DATA fd = {.focused = i};
    CTUI_EVENT fev = {.type = CTUI_FOCUS_EVENT, .event_data = &fd};
    if (!term_link_event(tp, &fev)) {
      size_t n = ctui_wm_term_vt_focus(tp->vt, i, out, sizeof out);
      send(tp, out, n);
    }
  }
  ui->told = now;
}

/* --- panes --- */

static void on_reply(void *ctx, const void *data, size_t n) {
  send(ctx, data, n);
}

/* a pane's OSC 72 (kitty's drag and drop) */
static void on_dnd(void *ctx, const char *body, size_t n) {
  TERM_PANE *tp = ctx;
  if (tp->ui->dnd) {
    ctui_wm_term_dnd_code(tp->ui->dnd, tp->id, body, n);
  }
}

void term_ui_pane_title(TERM_PANE *tp, const char *title) {
  CTUI_WM_TERM_PANE *p = ctui_wm_term_mux_pane(&tp->ui->mux, tp->id, NULL);
  if (p) {
    ctui_wm_term_mux_set_title(p, title);
  }
  retitle(tp->ui);
  term_nodes_update(tp->ui);
  term_hub_dirty(tp->ui); /* the tick tells the window list */
}

const char *term_ui_pane_title_of(TERM_PANE *tp) {
  CTUI_WM_TERM_PANE *p = ctui_wm_term_mux_pane(&tp->ui->mux, tp->id, NULL);
  return p ? p->title : NULL;
}

static void on_title(void *ctx, const char *title) {
  term_ui_pane_title(ctx, title);
}

static int on_pty(CTUI_WIDGET *self, CTUI_EVENT *ev);

/* a program setting the clipboard (OSC 52): served as ours is, text
 * under the names X11 apps ask for too */
static int on_clip(void *ctx, const CTUI_WM_TERM_VT_CLIP *items, int n) {
  (void)ctx;
  if (n == 0) {
    return ctui_wm_wlsel_clear();
  }
  CTUI_WM_WLSEL_ITEM out[12];
  int m = 0;
  const CTUI_WM_TERM_VT_CLIP *text = NULL;
  for (int i = 0; i < n && m < 8; i++) {
    out[m++] = (CTUI_WM_WLSEL_ITEM){items[i].mime, items[i].data, items[i].len};
    if (strncmp(items[i].mime, "text/plain", 10) == 0 && !text) {
      text = &items[i];
    }
  }
  static const char *const ALSO[] = {"text/plain;charset=utf-8", "text/plain",
                                     "UTF8_STRING", "TEXT"};
  for (size_t a = 0; text && a < sizeof ALSO / sizeof *ALSO; a++) {
    int have = 0;
    for (int i = 0; i < m; i++) {
      have |= strcmp(out[i].mime, ALSO[a]) == 0;
    }
    if (!have) {
      out[m++] = (CTUI_WM_WLSEL_ITEM){ALSO[a], text->data, text->len};
    }
  }
  return ctui_wm_wlsel_serve(out, m);
}

void term_ui_clip_text(TERM_UI *ui, const char *data, size_t n) {
  (void)ui;
  CTUI_WM_TERM_VT_CLIP c = {"text/plain;charset=utf-8", data, n};
  on_clip(NULL, &c, 1);
}

/* the mux's free_data: the program hung up on and reaped if it's gone
 * (the tick reaps the rest) */
static void pane_free(void *data) {
  TERM_PANE *tp = data;
  TERM_UI *ui = tp->ui;
  term_pics_drop(tp);
  term_link_pane_gone(tp);
  if (ui->dnd) {
    ctui_wm_term_dnd_pane_gone(ui->dnd, tp->id);
  }
  if (tp->watch) {
    ctui_io_unwatch(tp->watch);
  }
  if (tp->fd >= 0) {
    close(tp->fd);
  }
  if (tp->pid > 0) {
    kill(tp->pid, SIGHUP);
    int st;
    if (waitpid(tp->pid, &st, WNOHANG) == tp->pid) {
      ui->status = WIFEXITED(st) ? WEXITSTATUS(st) : 0;
    } else if (ui->reaps < TERM_MAX_REAP) {
      ui->reap[ui->reaps++] = tp->pid;
    }
  }
  if (ui->told == tp->id) {
    ui->told = 0;
  }
  if (ui->grab == tp->id) {
    ui->grab = 0;
  }
  ctui_wm_term_vt_free(tp->vt);
  free(tp->noted);
  free(tp);
}

/* a terminal and a program for the mux's new pane p, sized rows x cols
 * until the layout says otherwise. 0/-1 */
static int pane_start_env(TERM_UI *ui, CTUI_WM_TERM_PANE *p, char **prog,
                          int rows, int cols, int reopened) {
  TERM_PANE *tp = calloc(1, sizeof *tp);
  tp->ui = ui;
  tp->id = p->id;
  tp->fd = -1;
  tp->found = -1;
  rows = rows > 0 ? rows : 1;
  cols = cols > 0 ? cols : 1;
  CTUI_WM_TERM_VT_HOOKS hooks = {on_reply, on_title, tp, on_clip, on_dnd};
  int cw = 0, ch = 0;
  ctui_cell_px(&cw, &ch);
  tp->vt = ctui_wm_term_vt_new(rows, cols, TERM_SCROLLBACK,
                               ui->have_pal ? ui->pal : NULL, &hooks);
  /* where `ctui-wm ctl` finds us from inside, and which pane it's in */
  char sock_env[256], pane_env[48], link_env[256];
  char reopened_env[] = TERM_REOPENED_ENV "=1";
  char *env[5] = {NULL};
  int ne = 0;
  if (ui->sock_path &&
      snprintf(sock_env, sizeof sock_env, "%s=%s", CTUI_WM_TERM_SOCKET_ENV,
               ui->sock_path) < (int)sizeof sock_env) {
    env[ne++] = sock_env;
  }
  snprintf(pane_env, sizeof pane_env, "%s=%d", CTUI_WM_TERM_PANE_ENV, p->id);
  env[ne++] = pane_env;
  /* where a ctui app started here draws over the link (termlink.c) */
  if (ui->link_path &&
      snprintf(link_env, sizeof link_env, "%s=%s", CTUI_HOSTWIN_TERM_ENV,
               ui->link_path) < (int)sizeof link_env) {
    env[ne++] = link_env;
  }
  if (reopened) {
    env[ne++] = reopened_env;
  }
  tp->fd = tp->vt ? ctui_wm_term_pty_spawn(prog, p->cwd, env, rows, cols, cw,
                                           ch, &tp->pid)
                  : -1;
  if (tp->fd < 0) {
    ctui_wm_term_vt_free(tp->vt);
    free(tp);
    return -1;
  }
  ctui_wm_term_vt_resize(tp->vt, rows, cols, cw, ch);
  tp->rows = rows;
  tp->cols = cols;
  tp->started_ms = now_ns() / 1000000u;
  /* before ctui_app_init() (the first pane), main() watches it */
  tp->watch = ui->running
                  ? ctui_io_watch(tp->fd, CTUI_IO_READ, &ui->grid_w, on_pty)
                  : NULL;
  p->data = tp;
  /* where it starts isn't a visit: termcwd.c notes where it goes from it */
  char here[4096];
  tp->noted = p->cwd                      ? strdup(p->cwd)
              : getcwd(here, sizeof here) ? strdup(here)
                                          : NULL;
  if (!p->title) {
    /* the program's name until it sets a title (kitty's way) */
    const char *slash = strrchr(prog[0], '/');
    ctui_wm_term_mux_set_title(p, slash ? slash + 1 : prog[0]);
  }
  return 0;
}

static const char *shell_name(const TERM_UI *ui);

static int pane_start(TERM_UI *ui, CTUI_WM_TERM_PANE *p, char **prog, int rows,
                      int cols) {
  return pane_start_env(ui, p, prog, rows, cols, 0);
}

/* p's program replaced by the blank one, at its size, where p's cwd says
 * (its screen and scrollback go with the old one); the shell if that
 * fails. 0, or -1: nothing runs in p any more */
static int pane_restart(TERM_UI *ui, CTUI_WM_TERM_PANE *p, int reopened) {
  TERM_PANE *tp = p->data;
  int rows = tp->rows, cols = tp->cols;
  pane_free(tp);
  p->data = NULL;
  ctui_wm_term_mux_set_title(p, shell_name(ui));
  if (pane_start_env(ui, p, ui->blank, rows, cols, reopened) == 0) {
    return 0;
  }
  ctui_logf(E_WRN, "[CTUI_WM:TERM] - %s didn't start: the shell instead\n",
            ui->blank[0]);
  return pane_start(ui, p, ui->shell, rows, cols);
}

int term_ui_redial(TERM_UI *ui, CTUI_WM_TERM_PANE *p, char *why, size_t cap) {
  TERM_PANE *tp = p ? p->data : NULL;
  if (!ui->blank[0]) {
    snprintf(why, cap, "no dial (--blank)");
    return -1;
  }
  if (!tp || tp->fd < 0) {
    snprintf(why, cap, "no pane");
    return -1;
  }
  /* idle: the shell's own group in front; a program started from it
   * (an editor, a build) is never killed for the dial */
  if (tcgetpgrp(tp->fd) != tp->pid) {
    snprintf(why, cap, "a program is running in the pane");
    return -1;
  }
  term_ui_cwd_refresh(ui, p);
  ctui_logf(E_INF, "[CTUI_WM:TERM] - pane %d: the dial in %s @ tick %d\n",
            tp->id, p->cwd ? p->cwd : "?", ctui_tick_advance());
  if (pane_restart(ui, p, 0) != 0) {
    ctui_wm_term_mux_close(&ui->mux, p->id);
    term_ui_changed(ui);
  }
  return 0;
}

/* --on-exit=blank at a pane's end: the dial again, unless the dial itself
 * ended (its comm still ctui-dial: ctrl+d in a reopened one, or it
 * couldn't exec) or the program lived under a second (a shell that can't
 * start mustn't loop). 1 if reopened */
static int pane_reopen(TERM_UI *ui, CTUI_WM_TERM_PANE *p) {
  TERM_PANE *tp = p->data;
  if (!ui->on_exit_blank || !ui->blank[0] || tp->pid <= 0 ||
      now_ns() / 1000000u - tp->started_ms < 1000) {
    return 0;
  }
  /* a zombie until pane_free() reaps it: its comm is still readable */
  char path[64], comm[64] = "";
  snprintf(path, sizeof path, "/proc/%ld/comm", (long)tp->pid);
  FILE *f = fopen(path, "r");
  if (f) {
    if (!fgets(comm, sizeof comm, f)) {
      comm[0] = '\0';
    }
    fclose(f);
  }
  comm[strcspn(comm, "\n")] = '\0';
  const char *slash = strrchr(ui->blank[0], '/');
  const char *base = slash ? slash + 1 : ui->blank[0];
  if (!comm[0] || strncmp(comm, base, 15) == 0) {
    return 0;
  }
  ctui_logf(E_INF,
            "[CTUI_WM:TERM] - pane %d's %s ended: the dial again @ "
            "tick %d\n",
            tp->id, comm, ctui_tick_advance());
  return pane_restart(ui, p, 1) == 0;
}

int term_ui_spawn(TERM_UI *ui, CTUI_WM_TERM_PANE *p) {
  if (!p) {
    return -1;
  }
  if (pane_start(ui, p, ui->shell, ui->rows / 2, ui->cols / 2) != 0) {
    ctui_wm_term_mux_close(&ui->mux, p->id);
    return -1;
  }
  return 0;
}

/* the shell's name: what a blank tab's program becomes */
static const char *shell_name(const TERM_UI *ui) {
  const char *slash = strrchr(ui->shell[0], '/');
  return slash ? slash + 1 : ui->shell[0];
}

int term_ui_spawn_blank(TERM_UI *ui, CTUI_WM_TERM_PANE *p) {
  if (!ui->blank[0]) {
    return term_ui_spawn(ui, p);
  }
  if (!p) {
    return -1;
  }
  if (!p->title) {
    ctui_wm_term_mux_set_title(p, shell_name(ui));
  }
  if (pane_start(ui, p, ui->blank, ui->rows / 2, ui->cols / 2) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - %s didn't start: the shell instead\n",
              ui->blank[0]);
    if (pane_start(ui, p, ui->shell, ui->rows / 2, ui->cols / 2) != 0) {
      ctui_wm_term_mux_close(&ui->mux, p->id);
      return -1;
    }
  }
  return 0;
}

void term_ui_new_tab(TERM_UI *ui) {
  term_ui_cwd_focused(ui);
  CTUI_WM_TERM_PANE *f = ctui_wm_term_mux_focused(&ui->mux);
  term_ui_spawn_blank(ui,
                      ctui_wm_term_mux_new_tab(&ui->mux, f ? f->cwd : NULL));
}

int term_ui_spawn_line(TERM_UI *ui, CTUI_WM_TERM_PANE *p, const char *line) {
  if (!p) {
    return -1;
  }
  /* the line in an interactive shell (aliases work) that stays, so its
   * output does too -- the kitty zone's strip's way (tabstrip.c
   * fill_tab()): eval'd from an argument, so a stray quote can't eat
   * the exec */
  const char *sh = ui->shell[0];
  const char *base = strrchr(sh, '/');
  int fish = strcmp(base ? base + 1 : sh, "fish") == 0;
  char *argv[] = {(char *)sh,
                  "-ic",
                  fish ? "eval $argv[2]; exec $argv[1]"
                       : "eval \"$1\"; exec \"$0\"",
                  (char *)sh,
                  (char *)line,
                  NULL};
  if (pane_start(ui, p, argv, ui->rows / 2, ui->cols / 2) != 0) {
    ctui_wm_term_mux_close(&ui->mux, p->id);
    return -1;
  }
  return 0;
}

/* every pane of the active tab at its place's size */
static void fit(TERM_UI *ui) {
  CTUI_WM_TERM_PLACE pl[TERM_MAX_PLACES];
  int n = places(ui, pl), cw = 0, ch = 0;
  ctui_cell_px(&cw, &ch);
  for (int i = 0; i < n; i++) {
    TERM_PANE *tp = pl[i].pane ? pl[i].pane->data : NULL;
    if (tp && (tp->rows != pl[i].r.h || tp->cols != pl[i].r.w)) {
      tp->rows = pl[i].r.h;
      tp->cols = pl[i].r.w;
      ctui_wm_term_vt_resize(tp->vt, tp->rows, tp->cols, cw, ch);
      ctui_wm_term_pty_resize(tp->fd, tp->rows, tp->cols, cw, ch);
      term_link_resized(tp);
    }
  }
}

void term_ui_changed(TERM_UI *ui) {
  if (!ui->mux.tab_count) {
    ctui_app_quit();
    return;
  }
  fit(ui);
  retitle(ui);
  tell_focus(ui);
  term_nodes_update(ui);
  term_hub_dirty(ui);
  term_hub_report(ui);
}

/* --- drawing --- */

void term_ui_pointer(TERM_UI *ui, const char *shape) {
  if (!ui->pointer || strcmp(shape, ui->pointer) != 0) {
    ui->pointer = shape;
    ctui_pointer_shape(shape);
  }
}

/* under the strip, the rest of the screen (all of it if that's all) */
static void grid_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TERM_UI *ui = self->widget_data;
  int top = ui->strip_rows < comp->rows ? ui->strip_rows : 0;
  self->x = 0;
  self->y = top;
  self->w = comp->cols;
  self->h = comp->rows - top;
  ui->rows = self->h;
  ui->cols = self->w;
  fit(ui);
}

static void swap_colours(CTUI_CELL *c) {
  if (c->color_mode == CTUI_COLOR_MODE_RGB) {
    unsigned char r = c->fg_r, g = c->fg_g, b = c->fg_b;
    c->fg_r = c->bg_r, c->fg_g = c->bg_g, c->fg_b = c->bg_b;
    c->bg_r = r, c->bg_g = g, c->bg_b = b;
    return;
  }
  /* the default colours (a truecolour fg over them reads as plain) */
  c->color_mode = CTUI_COLOR_MODE_BASIC;
  c->fg = CTUI_COLOR_BLACK;
  c->bg = CTUI_COLOR_WHITE;
}

static void paint(CTUI_CELL *c, unsigned rgb_bg) {
  c->color_mode = CTUI_COLOR_MODE_RGB;
  c->fg_r = c->fg_g = c->fg_b = 0x10;
  c->bg_r = (unsigned char)(rgb_bg >> 16);
  c->bg_g = (unsigned char)(rgb_bg >> 8);
  c->bg_b = (unsigned char)rgb_bg;
}

static void find_bar(TERM_PANE *tp, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                     CTUI_WM_TERM_RECT r) {
  CTUI_CELL st;
  memset(&st, 0, sizeof st);
  paint(&st, 0xd0d0d0);
  int y = r.y + r.h - 1;
  for (int x = r.x; x < r.x + r.w; x++) {
    ctui_widget_putc_cell(self, comp, y, x, ' ', &st);
  }
  char line[400];
  if (tp->found < 0) {
    snprintf(line, sizeof line, " Find: %s\xe2\x96\x8f  %s", tp->needle,
             tp->needle[0] ? "no matches" : "");
  } else {
    snprintf(line, sizeof line, " Find: %s\xe2\x96\x8f  %zu of %zu", tp->needle,
             tp->index + 1, tp->total);
  }
  ctui_widget_puts_cut_cell(self, comp, y, r.x, line, r.w, &st);
}

/* a grid cell as drawn: its mark (CTUI_WM_TERM_MARK_*) over it */
static CTUI_CELL marked(CTUI_CELL c, unsigned char mark) {
  switch (mark) {
  case CTUI_WM_TERM_MARK_SELECTED:
    swap_colours(&c);
    break;
  case CTUI_WM_TERM_MARK_MATCH:
    paint(&c, 0xc8b040);
    break;
  case CTUI_WM_TERM_MARK_CURRENT:
    paint(&c, 0xf08030);
    break;
  default:
    break;
  }
  return c;
}

/* a view between rows (the glide): the pane's rows over the screen's next
 * scroll layer, drawn up by its pixels, the row below coming in -- the
 * terminal's overscan row, or under an open find bar (which stays put)
 * the grid's last. Only a pane shown whole, and only on a sink that draws
 * layers (a terminal shows the whole rows) */
static void glide_layer(TERM_PANE *tp, CTUI_WIDGET *self, CTUI_WM_TERM_RECT r,
                        const CTUI_CELL *g, int rows, int cols) {
  TERM_UI *ui = tp->ui;
  const CTUI_CELL *below = ctui_wm_term_vt_below(tp->vt);
  int lrows = rows - (tp->finding ? 1 : 0);
  if (!tp->glide_dy || !ui->screen || ui->nlayer >= CTUI_LAYERS ||
      rows != tp->rows || cols != tp->cols || lrows < 1 ||
      (!below && !tp->finding)) {
    return;
  }
  int slot = ui->nlayer;
  if (ctui_screen_layer(ui->screen, slot, self->y + r.y, self->x + r.x, lrows,
                        cols) != 0) {
    return;
  }
  ui->nlayer++;
  const unsigned char *marks = ctui_wm_term_vt_marks(tp->vt);
  size_t at = (size_t)lrows * (size_t)tp->cols;
  const CTUI_CELL *row = tp->finding ? g + at : below;
  for (int x = 0; x < cols; x++) {
    *ctui_screen_layer_cell(ui->screen, slot, lrows, x) =
        marked(row[x], marks[at + (size_t)x]);
  }
  ctui_screen_layer_offset(ui->screen, slot, 0, tp->glide_dy);
}

static void pane_draw(TERM_PANE *tp, int focused, CTUI_WIDGET *self,
                      CTUI_COMPOSITOR *comp, CTUI_WM_TERM_RECT r) {
  if (term_link_shown(tp)) {
    term_link_draw(tp, self, comp, r); /* a ctui app's own cells */
    return;
  }
  int changed_rows, crow, ccol;
  /* the view moved by something else than the glide: settled there */
  int back = ctui_wm_term_vt_back(tp->vt, NULL);
  if (back != tp->glide.back) {
    int cw = 0, ch = 0;
    ctui_cell_px(&cw, &ch);
    ctui_wm_term_glide_sync(&tp->glide, back, ch > 0 ? ch : 16);
    tp->glide_dy = 0;
  }
  const CTUI_CELL *g =
      ctui_wm_term_vt_cells(tp->vt, &changed_rows, &crow, &ccol);
  const unsigned char *marks = ctui_wm_term_vt_marks(tp->vt);
  int rows = tp->rows < r.h ? tp->rows : r.h;
  int cols = tp->cols < r.w ? tp->cols : r.w;
  for (int y = 0; y < rows; y++) {
    size_t at = (size_t)y * (size_t)tp->cols;
    for (int x = 0; x < cols; x++) {
      if (g[at + (size_t)x].ch == CTUI_CELL_CONT) {
        continue;
      }
      CTUI_CELL c = marked(g[at + (size_t)x], marks[at + (size_t)x]);
      if (focused && !tp->ui->blink_off && y == crow && x == ccol) {
        swap_colours(&c); /* the cursor: a block */
      }
      ctui_widget_putc_cell(self, comp, r.y + y, r.x + x, c.ch, &c);
    }
  }
  glide_layer(tp, self, r, g, rows, cols);
  if (tp->finding) {
    find_bar(tp, self, comp, r);
  }
  term_pics_draw(tp, self->y + r.y, self->x + r.x);
}

/* the borders as box drawing: a vertical one (a side split's) joins what's
 * above and below it and a horizontal one beside it; a horizontal one the
 * other way round. kind: 0 none, 1 vertical, 2 horizontal, a cell each */
static void borders_draw(TERM_UI *ui, const unsigned char *kind,
                         const unsigned char *lit, CTUI_WIDGET *self,
                         CTUI_COMPOSITOR *comp) {
  /* by arms: up 1, down 2, left 4, right 8 */
  static const uint32_t BOX[16] = {
      0x2500, 0x2502, 0x2502, 0x2502, 0x2500, 0x2518, 0x2510, 0x2524,
      0x2500, 0x2514, 0x250c, 0x251c, 0x2500, 0x2534, 0x252c, 0x253c};
  int W = ui->cols, H = ui->rows;
  CTUI_CELL st;
  memset(&st, 0, sizeof st);
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      int k = kind[y * W + x];
      if (!k) {
        continue;
      }
      int up = y > 0 ? kind[(y - 1) * W + x] : 0;
      int down = y + 1 < H ? kind[(y + 1) * W + x] : 0;
      int left = x > 0 ? kind[y * W + x - 1] : 0;
      int right = x + 1 < W ? kind[y * W + x + 1] : 0;
      int arms;
      if (k == 1) {
        arms = (up ? 1 : 0) | (down ? 2 : 0) | (left == 2 ? 4 : 0) |
               (right == 2 ? 8 : 0);
        arms |= arms & 3 ? 0 : 3;
      } else {
        arms = (left ? 4 : 0) | (right ? 8 : 0) | (up == 1 ? 1 : 0) |
               (down == 1 ? 2 : 0);
        arms |= arms & 12 ? 0 : 12;
      }
      unsigned rgb = lit[y * W + x] ? TERM_ACCENT : TERM_BORDER;
      st.color_mode = CTUI_COLOR_MODE_RGB_FG;
      st.fg_r = (unsigned char)(rgb >> 16);
      st.fg_g = (unsigned char)(rgb >> 8);
      st.fg_b = (unsigned char)rgb;
      ctui_widget_putc_cell(self, comp, y, x, BOX[arms], &st);
    }
  }
}

static void grid_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TERM_UI *ui = self->widget_data;
  CTUI_WM_TERM_PLACE pl[TERM_MAX_PLACES];
  fit(ui);
  ui->frame++;
  ui->nlayer = 0;
  int n = places(ui, pl);
  TERM_PANE *f = focused_pane(ui);
  const CTUI_WM_TERM_RECT *fr = NULL;
  size_t cells = (size_t)ui->rows * (size_t)ui->cols;
  unsigned char *kind = calloc(cells ? cells : 1, 1);
  unsigned char *lit = calloc(cells ? cells : 1, 1);
  for (int i = 0; i < n; i++) {
    if (pl[i].pane) {
      TERM_PANE *tp = pl[i].pane->data;
      fr = tp == f ? &pl[i].r : fr;
      pane_draw(tp, tp == f, self, comp, pl[i].r);
      continue;
    }
    const CTUI_WM_TERM_RECT *r = &pl[i].r;
    for (int y = r->y; y < r->y + r->h; y++) {
      for (int x = r->x; x < r->x + r->w; x++) {
        kind[y * ui->cols + x] = pl[i].split == CTUI_WM_TERM_SIDE ? 1 : 2;
      }
    }
  }
  /* the focused pane's edges in the accent */
  for (int y = fr ? fr->y - 1 : 0; fr && y <= fr->y + fr->h; y++) {
    for (int x = fr->x - 1; x <= fr->x + fr->w; x++) {
      if (y >= 0 && y < ui->rows && x >= 0 && x < ui->cols) {
        lit[y * ui->cols + x] = 1;
      }
    }
  }
  borders_draw(ui, kind, lit, self, comp);
  free(kind);
  free(lit);
  term_pics_hide(ui); /* another tab's pictures */
  term_link_frame_done(ui);
  for (int i = ui->nlayer; ui->screen && i < CTUI_LAYERS; i++) {
    if (ui->screen->layer[i].rows) {
      ctui_screen_layer(ui->screen, i, 0, 0, 0, 0);
    }
  }
  if (!ui->over_strip) {
    const char *lp = f ? term_link_pointer(f) : NULL;
    term_ui_pointer(ui, lp ? lp : f ? ctui_wm_term_vt_pointer(f->vt) : "text");
  }
}

/* --- the program's side --- */

static int on_pty(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_IO_EVENT_DATA *io = ev->event_data;
  TERM_PANE *tp = NULL;
  CTUI_WM_TERM_TAB *tab = NULL;
  for (int i = 0; !tp && i < ui->mux.tab_count; i++) {
    CTUI_WM_TERM_PANE *ps[TERM_MAX_PLACES];
    int n = ctui_wm_term_mux_panes(ui->mux.tabs[i], ps, TERM_MAX_PLACES);
    for (int j = 0; j < n && j < TERM_MAX_PLACES; j++) {
      TERM_PANE *d = ps[j]->data;
      if (d && d->fd == io->fd) {
        tp = d;
        tab = ui->mux.tabs[i];
      }
    }
  }
  if (!tp) {
    return 0;
  }
  if ((io->ready & CTUI_IO_WRITE) && ui->dnd) {
    /* drag and drop's codes it couldn't take before */
    ctui_wm_term_dnd_pane_writable(ui->dnd, tp->id);
  }
  if (!(io->ready & CTUI_IO_READ)) {
    return 0;
  }
  char buf[65536];
  int got = 0;
  for (int i = 0; i < 16; i++) {
    ssize_t n = read(tp->fd, buf, sizeof buf);
    if (n > 0) {
      ctui_wm_term_vt_feed(tp->vt, buf, (size_t)n);
      got = 1;
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
      break;
    }
    /* EOF / EIO: the program and everything on its pty are gone */
    ctui_logf(E_INF, "[CTUI_WM:TERM] - pane %d's program ended\n", tp->id);
    CTUI_WM_TERM_PANE *p = ctui_wm_term_mux_pane(&ui->mux, tp->id, NULL);
    if (p && pane_reopen(ui, p)) {
      term_ui_changed(ui);
      return 1;
    }
    ctui_wm_term_mux_close(&ui->mux, tp->id);
    term_ui_changed(ui);
    return 1;
  }
  return got && tab == ctui_wm_term_mux_active(&ui->mux);
}

/* the cursor solid again (a key, the focus back), blinking from now */
static int blink_restart(TERM_UI *ui) {
  ui->blink_from = now_ns() / 1000000u;
  int was = ui->blink_off;
  ui->blink_off = 0;
  return was;
}

/* the cursor's half now: off in every second TERM_BLINK_MS while the
 * window has the keyboard, the program lets it blink and a key came
 * within TERM_BLINK_STOP_MS. 1 when that changed */
static int blink_step(TERM_UI *ui) {
  TERM_PANE *f = focused_pane(ui);
  uint64_t t = now_ns() / 1000000u - ui->blink_from;
  int off = ui->focused && f && ctui_wm_term_vt_cursor_blinks(f->vt) &&
            t < TERM_BLINK_STOP_MS && (t / TERM_BLINK_MS) % 2 == 1;
  if (off == ui->blink_off) {
    return 0;
  }
  ui->blink_off = off;
  return 1;
}

/* a held frame's time up with nothing more coming: draw it anyway; the
 * programs hung up on reaped; the cursor's blink */
static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  (void)ev;
  for (int i = 0; i < ui->reaps; i++) {
    if (waitpid(ui->reap[i], NULL, WNOHANG) != 0) {
      ui->reap[i--] = ui->reap[--ui->reaps];
    }
  }
  term_hub_report(ui); /* one the hub wasn't there for */
  term_ui_cwd_tick(ui);
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(&ui->mux);
  CTUI_WM_TERM_PANE *ps[TERM_MAX_PLACES];
  int n = t ? ctui_wm_term_mux_panes(t, ps, TERM_MAX_PLACES) : 0, any = 0;
  for (int i = 0; i < n && i < TERM_MAX_PLACES; i++) {
    int ch, crow, ccol;
    CTUI_WM_TERM_VT *vt = ((TERM_PANE *)ps[i]->data)->vt;
    ctui_wm_term_vt_cells(vt, &ch, &crow, &ccol);
    /* an animation's frame due: drawn again (its picture sent) */
    any |= ch || ctui_wm_term_vt_frame_due(vt) >= 0;
  }
  return blink_step(ui) | any;
}

/* --- the clipboard --- */

static void copy(TERM_PANE *tp) {
  size_t n = 0;
  char *text = ctui_wm_term_vt_selection(tp->vt, &n);
  if (!text) {
    return;
  }
  CTUI_WM_WLSEL_ITEM items[] = {{"text/plain;charset=utf-8", text, n},
                                {"text/plain", text, n},
                                {"UTF8_STRING", text, n},
                                {"TEXT", text, n}};
  if (ctui_wm_wlsel_serve(items, 4) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - no clipboard to copy %zu bytes to\n", n);
  }
  free(text);
}

static void paste(TERM_PANE *tp) {
  static const char *const want[] = {"text/plain;charset=utf-8", "text/plain",
                                     "UTF8_STRING", "TEXT"};
  char *data = NULL, *out = NULL;
  size_t len = 0;
  int which = 0;
  if (ctui_wm_wlsel_get(want, 4, TERM_PASTE_MS, &data, &len, &which) != 0) {
    return;
  }
  size_t n = ctui_wm_term_vt_paste(tp->vt, data, len, &out);
  send(tp, out, n);
  free(out);
  free(data);
}

/* --- keys --- */

static void find_run(TERM_PANE *tp, int dir) {
  tp->found =
      ctui_wm_term_vt_search(tp->vt, tp->needle, dir, &tp->index, &tp->total);
}

static int find_key(TERM_PANE *tp, const CTUI_KEYPRESS_EVENT_DATA *k) {
  size_t n = strlen(tp->needle);
  switch (k->type) {
  case CTUI_KEY_ESC:
    tp->finding = 0;
    ctui_wm_term_vt_search_end(tp->vt);
    return 1;
  case CTUI_KEY_ENTER:
    find_run(tp, (k->mods & CTUI_MOD_SHIFT) ? -1 : 1);
    return 1;
  case CTUI_KEY_DOWN:
    find_run(tp, 1);
    return 1;
  case CTUI_KEY_UP:
    find_run(tp, -1);
    return 1;
  case CTUI_KEY_CHAR:
    if (k->ch == 0x7f || k->ch == 0x08) {
      while (n > 0 && (tp->needle[n - 1] & 0xc0) == 0x80) {
        n--;
      }
      tp->needle[n ? n - 1 : 0] = '\0';
    } else if (k->ch >= 0x20 && n + 5 < sizeof tp->needle) {
      n += (size_t)ctui_utf8_encode(k->ch, tp->needle + n);
      tp->needle[n] = '\0';
    } else {
      return 0;
    }
    find_run(tp, 0);
    return 1;
  default:
    return 0;
  }
}

static void tab_step(TERM_UI *ui, int by) {
  int n = ui->mux.tab_count;
  if (n) {
    ctui_wm_term_mux_focus_tab(&ui->mux,
                               ui->mux.tabs[(ui->mux.active + by + n) % n]->id);
  }
}

/* a digit key, shifted or not (the US layout's place): 1-9, else 0 */
static int digit_of(const CTUI_KEYPRESS_EVENT_DATA *k) {
  static const char SHIFTED[] = "!@#$%^&*(";
  uint32_t c = k->base ? k->base : k->ch;
  if (c >= '1' && c <= '9') {
    return (int)(c - '0');
  }
  const char *s = c < 0x80 && c ? strchr(SHIFTED, (int)c) : NULL;
  return s ? (int)(s - SHIFTED) + 1 : 0;
}

/* the multiplexer's chords: 1 when one was (the mux changed) */
static int mux_key(TERM_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *k) {
  static const char *const PRESETS[] = {"halves", "stack", "55/27.5", "quad"};
  int shift = (k->mods & CTUI_MOD_SHIFT) != 0;
  int alt = (k->mods & CTUI_MOD_ALT) != 0;
  int ctrl = (k->mods & CTUI_MOD_CTRL) != 0;
  CTUI_WM_TERM_PANE *f = ctui_wm_term_mux_focused(&ui->mux);
  if (ctrl && alt && !shift) {
    static const CTUI_WM_TERM_DIR DIRS[] = {
        [CTUI_KEY_LEFT] = CTUI_WM_TERM_LEFT,
        [CTUI_KEY_RIGHT] = CTUI_WM_TERM_RIGHT,
        [CTUI_KEY_UP] = CTUI_WM_TERM_UP,
        [CTUI_KEY_DOWN] = CTUI_WM_TERM_DOWN};
    if (k->type == CTUI_KEY_LEFT || k->type == CTUI_KEY_RIGHT ||
        k->type == CTUI_KEY_UP || k->type == CTUI_KEY_DOWN) {
      ctui_wm_term_mux_focus_dir(&ui->mux, area_of(ui), DIRS[k->type]);
      return 1;
    }
  }
  /* ctrl+shift+alt+digit: the digit's shifted character, its shift
   * dropped (the character says it); 2's '@' comes as its control byte,
   * NUL, the ctrl in it (its base says 2) */
  int ctl = ctrl || (k->type == CTUI_KEY_CHAR && k->ch == 0);
  int d = ctl && alt && k->type == CTUI_KEY_CHAR ? digit_of(k) : 0;
  if (d >= 1 && d <= 4 && f) {
    term_ui_cwd_refresh(ui, f);
    CTUI_WM_TERM_PANE *made[3];
    int m = ctui_wm_term_mux_preset(&ui->mux, PRESETS[d - 1], made);
    for (int i = 0; i < m; i++) {
      term_ui_spawn(ui, made[i]);
    }
    return 1;
  }
  if (!shift || alt || (!ctrl && k->type != CTUI_KEY_CHAR)) {
    return 0;
  }
  switch (k->type) {
  case CTUI_KEY_ENTER:
    if (ctrl && f) {
      term_ui_cwd_refresh(ui, f);
      CTUI_WM_TERM_PANE *p =
          ctui_wm_term_mux_split(&ui->mux, f->id, CTUI_WM_TERM_SIDE, 0.5);
      if (term_ui_spawn(ui, p) == 0) {
        ctui_wm_term_mux_focus(&ui->mux, p->id);
      }
      return 1;
    }
    return 0;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT:
    tab_step(ui, k->type == CTUI_KEY_LEFT ? -1 : 1);
    return 1;
  case CTUI_KEY_CHAR:
    break;
  default:
    return 0;
  }
  /* ctrl+shift+letter: its control byte with shift (ctui's way) */
  switch (k->ch) {
  case 0x14: /* t */
    term_ui_new_tab(ui);
    return 1;
  case 0x17: /* w */
    if (f) {
      ctui_wm_term_mux_close(&ui->mux, f->id);
    }
    return 1;
  default:
    return 0;
  }
}

/* the pane's own keys (copy, paste, find, the history): 1 when one was */
static int pane_key(TERM_PANE *tp, const CTUI_KEYPRESS_EVENT_DATA *k) {
  int shift = (k->mods & CTUI_MOD_SHIFT) != 0;
  if (k->type == CTUI_KEY_CHAR && shift && !(k->mods & CTUI_MOD_ALT)) {
    switch (k->ch) {
    case 0x03:
      copy(tp);
      return 1;
    case 0x16:
      paste(tp);
      return 1;
    case 0x06:
      tp->finding = 1;
      find_run(tp, 0);
      return 1;
    default:
      break;
    }
  }
  if (shift && !(k->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    int page = tp->rows > 2 ? tp->rows - 1 : 1;
    switch (k->type) {
    case CTUI_KEY_PGUP:
      ctui_wm_term_vt_scroll(tp->vt, -page);
      return 1;
    case CTUI_KEY_PGDN:
      ctui_wm_term_vt_scroll(tp->vt, page);
      return 1;
    case CTUI_KEY_HOME:
      ctui_wm_term_vt_scroll(tp->vt, -0x7fffffff);
      return 1;
    case CTUI_KEY_END:
      ctui_wm_term_vt_scroll(tp->vt, 0x7fffffff);
      return 1;
    default:
      break;
    }
  }
  return tp->finding && find_key(tp, k);
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *k = ev->event_data;
  int release = ev->type == CTUI_KEYRELEASE_EVENT;
  int lit = release ? 0 : blink_restart(ui);
  const char *bound = release || term_strip_modal(ui)
                          ? NULL
                          : ctui_wm_term_keys_find(&ui->keys, k);
  if (bound) {
    term_ctl_run(ui, bound);
    return 1;
  }
  if (!release && term_strip_key(ui, k)) {
    return 1;
  }
  if (release && term_strip_modal(ui)) {
    return 0;
  }
  if (!release && mux_key(ui, k)) {
    term_ui_changed(ui);
    return 1;
  }
  TERM_PANE *tp = focused_pane(ui);
  if (!tp) {
    return 0;
  }
  if (term_link_event(tp, ev)) {
    return 1; /* a ctui app's, as it is */
  }
  if (!release && pane_key(tp, k)) {
    return 1;
  }
  char out[128];
  size_t n = ctui_wm_term_vt_key(tp->vt, k, release, out, sizeof out);
  send(tp, out, n);
  return n > 0 || lit;
}

/* --- the mouse --- */

/* the glide's steps: about the display's rate while a view moves */
#define GLIDE_MS 7

/* every gliding pane a step on: its whole rows to the terminal's view,
 * the rest its layer's pixels; the timer gone once none moves */
static int on_glide(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  (void)ev;
  int cw = 0, ch = 0, moving = 0, moved = 0;
  ctui_cell_px(&cw, &ch);
  ch = ch > 0 ? ch : 16;
  uint64_t now = now_ns();
  for (int t = 0; t < ui->mux.tab_count; t++) {
    CTUI_WM_TERM_PANE *ps[TERM_MAX_PLACES];
    int n = ctui_wm_term_mux_panes(ui->mux.tabs[t], ps, TERM_MAX_PLACES);
    for (int i = 0; i < n && i < TERM_MAX_PLACES; i++) {
      TERM_PANE *tp = ps[i]->data;
      if (!tp || !ctui_wm_term_glide_moving(&tp->glide)) {
        continue;
      }
      int was = ctui_wm_term_vt_back(tp->vt, NULL), back, dy;
      moving |= ctui_wm_term_glide_step(&tp->glide, now, ch, &back, &dy);
      if (back != was) {
        ctui_wm_term_vt_scroll(tp->vt, was - back);
      }
      tp->glide_dy = dy;
      moved = 1;
    }
  }
  if (!moving && ui->glide_timer) {
    ctui_timer_cancel(ui->glide_timer);
    ui->glide_timer = NULL;
  }
  return moved;
}

/* a wheel over a pane's history (amount in 120ths, + down): its view
 * aimed there, gliding from the next step */
static void glide_wheel(TERM_UI *ui, TERM_PANE *tp, int amount) {
  int cw = 0, ch = 0, most = 0;
  ctui_cell_px(&cw, &ch);
  ch = ch > 0 ? ch : 16;
  int back = ctui_wm_term_vt_back(tp->vt, &most);
  if (back != tp->glide.back) {
    ctui_wm_term_glide_sync(&tp->glide, back, ch);
    tp->glide_dy = 0;
  }
  ctui_wm_term_glide_wheel(&tp->glide, amount, ch, most, now_ns());
  if (!ui->glide_timer && ctui_wm_term_glide_moving(&tp->glide)) {
    ui->glide_timer = ctui_timer_register(GLIDE_MS, &ui->grid_w, on_glide);
  }
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int cw = 0, ch = 0, scrolled = 0, redraw = 0;
  if (term_strip_modal(ui) ||
      (!ui->grab && !ctui_widget_contains(self, m->row, m->col))) {
    return 0;
  }
  ctui_cell_px(&cw, &ch);
  int left = m->button == 0;
  /* a selection's drag and release stay with the pane it began in */
  TERM_PANE *tp = ui->grab ? pane_data(ui, ui->grab) : NULL;
  CTUI_WM_TERM_RECT r = {0, 0, 0, 0};
  CTUI_WM_TERM_PLACE pl[TERM_MAX_PLACES];
  int n = places(ui, pl);
  for (int i = 0; i < n; i++) {
    const CTUI_WM_TERM_RECT *q = &pl[i].r;
    int inside = m->col - self->x >= q->x && m->col - self->x < q->x + q->w &&
                 m->row - self->y >= q->y && m->row - self->y < q->y + q->h;
    if (pl[i].pane && (tp ? pl[i].pane->data == tp : inside)) {
      tp = pl[i].pane->data;
      r = *q;
    }
  }
  if (!tp) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_PRESS && tp != focused_pane(ui)) {
    ctui_wm_term_mux_focus(&ui->mux, tp->id);
    term_ui_changed(ui);
    redraw = 1;
  }
  int row = m->row - self->y - r.y, col = m->col - self->x - r.x;
  /* the window's pixels from the pane's corner: the grid's own place
   * (under the strip) too, as row and col take it */
  int px = m->px >= 0 ? m->px - (self->x + r.x) * cw : -1;
  int py = m->py >= 0 ? m->py - (self->y + r.y) * ch : -1;
  if (left && ui->dnd) {
    /* a drag's gesture over a program that offers drags (kitty's t=o);
     * its mouse reports go on as they would */
    CTUI_WM_TERM_DND_AT at = {tp->id, row, col, px, py};
    ctui_wm_term_dnd_mouse(ui->dnd, (int)m->action, &at, m->px, m->py);
  }
  if (term_link_shown(tp)) {
    /* a ctui app's: at its own cells and pixels */
    CTUI_MOUSE_EVENT_DATA lm = *m;
    lm.row = row;
    lm.col = col;
    lm.px = px;
    lm.py = py;
    CTUI_EVENT lev = *ev;
    lev.event_data = &lm;
    term_link_event(tp, &lev);
    return redraw;
  }
  int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? -CTUI_SCROLL_CLICK
              : m->action == CTUI_MOUSE_SCROLL_DOWN ? CTUI_SCROLL_CLICK
              : m->action == CTUI_MOUSE_SCROLL      ? m->scroll_y
                                                    : 0;
  if (wheel && !ui->grab && !ctui_wm_term_vt_tracking(tp->vt)) {
    glide_wheel(ui, tp, wheel); /* the history, by pixels */
    return redraw;
  }
  if (!ui->grab &&
      !(left && m->action == CTUI_MOUSE_PRESS && (m->mods & CTUI_MOD_SHIFT))) {
    /* the program's, while it tracks the mouse (shift takes the button
     * back for a selection); else the wheel scrolls the history */
    char out[256];
    size_t sent = ctui_wm_term_vt_mouse(tp->vt, m, row, col, px, py, cw, ch,
                                        &scrolled, out, sizeof out);
    if (sent || scrolled) {
      send(tp, out, sent);
      return scrolled || redraw;
    }
    if (!left || m->action != CTUI_MOUSE_PRESS) {
      return redraw;
    }
  }
  if (m->action == CTUI_MOUSE_PRESS && left) {
    ui->grab = tp->id;
    ctui_wm_term_vt_select(tp->vt, CTUI_WM_TERM_SEL_PRESS, row, col, px, py, cw,
                           ch, now_ns());
  } else if (m->action == CTUI_MOUSE_MOTION && ui->grab) {
    ctui_wm_term_vt_select(tp->vt, CTUI_WM_TERM_SEL_DRAG, row, col, px, py, cw,
                           ch, now_ns());
  } else if (m->action == CTUI_MOUSE_RELEASE && ui->grab) {
    ui->grab = 0;
    ctui_wm_term_vt_select(tp->vt, CTUI_WM_TERM_SEL_RELEASE, row, col, px, py,
                           cw, ch, now_ns());
  } else {
    return redraw;
  }
  return 1;
}

static int on_focus(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_FOCUS_EVENT_DATA *f = ev->event_data;
  ui->focused = f->focused;
  int lit = blink_restart(ui);
  tell_focus(ui);
  term_hub_dirty(ui);
  term_hub_report(ui);
  return lit;
}

/* SIGTERM / SIGHUP: out of the loop the normal way (the programs hung
 * up on, the socket removed), through a self-pipe */
static int term_quit_pipe[2] = {-1, -1};

static void on_quit_signal(int sig) {
  (void)sig;
  int saved = errno;
  if (write(term_quit_pipe[1], "q", 1) < 0) {
    /* nothing to do in a handler */
  }
  errno = saved;
}

static int on_quit(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_app_quit();
  return 0;
}

static void quit_on_signals(TERM_UI *ui) {
  if (pipe2(term_quit_pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
    return;
  }
  struct sigaction sa = {.sa_handler = on_quit_signal};
  sigemptyset(&sa.sa_mask);
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGHUP, &sa, NULL);
  ctui_io_watch(term_quit_pipe[0], CTUI_IO_READ, &ui->grid_w, on_quit);
}

/* ctui-wm's "look" (its config's), the strip's tabs drawn in it -- as
 * the kitty zone's strip is -- where pictures reach the screen: the
 * host's (a zone, a window), or a kitty's */
static void look_load(const char *path, int hosted) {
  char err[512] = "";
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(
      path ? path : ctui_wm_config_default_path(), err, sizeof err);
  CTUI_LOOK look;
  char lerr[160];
  int has = cfg && ctui_look_parse(cfg->look, &look, lerr, sizeof lerr) == 1;
  ctui_icon_enable(has &&
                   (hosted || (ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0));
  ctui_drawn_set_dir(ctui_wm_runtime_dir());
  ctui_drawn_set_look(has ? &look : NULL);
  ctui_logf(E_INF, "[CTUI_WM:TERM] - the look: %s @ tick %d\n",
            ctui_drawn_on() ? "drawn"
            : has           ? "text (no pictures here)"
                            : "none",
            ctui_tick_advance());
  ctui_wm_config_free(cfg);
}

static void usage(void) {
  fputs("usage: ctui-term [-v] [-w | --link=FD --zone=SCREEN/ZONE] "
        "[--listen=PATH]\n"
        "                 [--key='CHORD VERB'...] [--config=PATH]\n"
        "                 [-e PROGRAM [ARGS...]]\n"
        "  -w        a window on the desktop's ctui-host, else in this "
        "terminal\n"
        "  --link    a zone's surface the supervisor asked ctui-host for, "
        "its link\n"
        "            on FD; --zone its name, for the keyboard it reports\n"
        "  --listen  the control socket `ctui-wm ctl` talks to (default:\n"
        "            $XDG_RUNTIME_DIR/ctui-wm/term-PID.sock)\n"
        "  --key     \"CHORD VERB...\": the chord runs the verb (as `ctui-wm "
        "ctl`);\n"
        "            again for more (a zone's \"keys\": the supervisor's)\n"
        "  --config  ctui-wm's config, for its \"look\" (default: "
        "ctui-wm's own)\n"
        "  --blank   a blank tab's program, the first pane's too (ctui-dial;\n"
        "            it execs the shell); default: $SHELL\n"
        "  --on-exit=blank  a pane whose shell ends runs --blank's again\n"
        "  -e        the first pane's program (default: --blank's, $SHELL)\n",
        stderr);
}

int main(int argc, char **argv) {
  TERM_UI *ui = &term_ui;
  int window = 0, link_fd = -1, verbose = 0;
  const char *listen_at = NULL, *config = NULL;
  ui->listen_fd = -1;
  ui->shell[0] = getenv("SHELL") ? getenv("SHELL") : "/bin/sh";
  ui->prog = ui->shell;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-w") == 0) {
      window = 1;
    } else if (strcmp(argv[i], "-v") == 0) {
      verbose = 1;
    } else if (strncmp(argv[i], "--link=", 7) == 0 && argv[i][7]) {
      link_fd = atoi(argv[i] + 7);
    } else if (strncmp(argv[i], "--zone=", 7) == 0 && argv[i][7]) {
      ui->zone = argv[i] + 7;
    } else if (strncmp(argv[i], "--config=", 9) == 0 && argv[i][9]) {
      config = argv[i] + 9;
    } else if (strncmp(argv[i], "--listen=", 9) == 0 && argv[i][9]) {
      listen_at = argv[i] + 9;
    } else if (strncmp(argv[i], "--key=", 6) == 0) {
      if (ctui_wm_term_keys_add(&ui->keys, argv[i] + 6) != 0) {
        fprintf(stderr, "ctui-term: no such key in \"%s\"\n", argv[i] + 6);
        return 2;
      }
    } else if (strncmp(argv[i], "--blank=", 8) == 0 && argv[i][8]) {
      ui->blank[0] = argv[i] + 8;
    } else if (strcmp(argv[i], "--on-exit=blank") == 0) {
      ui->on_exit_blank = 1;
    } else if (strcmp(argv[i], "-e") == 0 && i + 1 < argc) {
      ui->prog = argv + i + 1;
      break;
    } else {
      usage();
      return 2;
    }
  }

  if ((link_fd >= 0) != (ui->zone != NULL) || (window && link_fd >= 0)) {
    usage();
    return 2;
  }
  int rows = 24, cols = 80;
  char why[256] = "";
  unsigned levels = E_WRN | E_ERR | (verbose ? E_INF : 0u);
  if (link_fd >= 0) {
    ctui_log_init(levels);
    ui->hostwin = ctui_hostwin_adopt(link_fd, &rows, &cols, why, sizeof why);
    if (!ui->hostwin) {
      fprintf(stderr, "ctui-term: %s: no link on fd %d: %s\n", ui->zone,
              link_fd, why);
      return 1;
    }
    ctui_logf(E_INF, "[CTUI_WM:TERM] - %s through the link: %dx%d\n", ui->zone,
              cols, rows);
  } else if (window) {
    ctui_log_init(levels);
    ui->hostwin = ctui_hostwin_open("Terminal", "ctui-term", 1200, 760, &rows,
                                    &cols, why, sizeof why);
    if (!ui->hostwin) {
      fprintf(stderr, "ctui-term: no window: %s\n", why);
      return 1;
    }
  } else {
    CTUI_GFX_MODE gfx = CTUI_GFX_TRUECOLOR;
    if (ctui_init(levels, &gfx) != 0) {
      fprintf(stderr, "ctui-term: can't set up the terminal\n");
      return 1;
    }
    ctui_get_termsize(&rows, &cols);
  }
  ui->rows = rows;
  ui->cols = cols;
  if (ui->blank[0]) {
    ctui_wm_dirs_path(ui->dirs_file, sizeof ui->dirs_file);
    ctui_wm_dirs_progs_path(ui->progs_file, sizeof ui->progs_file);
    if (ui->prog == ui->shell) {
      ui->prog = ui->blank;
    }
  }
  ui->have_pal = ctui_wm_kitty_palette(ui->pal) == 0;
  look_load(config, ui->hostwin != NULL);
  term_link_open(ui); /* before the first pane: its programs get its path */
  if (term_sock_open(ui, listen_at) != 0) {
    fprintf(stderr, "ctui-term: no control socket (ctui-wm ctl won't reach "
                    "it)\n");
  }

  /* drag and drop over the host's surface (kitty's OSC 72 to the panes) */
  term_drop_init(ui, ctui_hostwin_link(ui->hostwin));
  ctui_wm_term_mux_init(&ui->mux, pane_free);
  /* a zone's cwd is its log's folder: its first shell starts at home, as
   * kitty's does */
  CTUI_WM_TERM_PANE *first =
      ctui_wm_term_mux_new_tab(&ui->mux, ui->zone ? getenv("HOME") : NULL);
  if (ui->prog == ui->blank) {
    ctui_wm_term_mux_set_title(first, shell_name(ui));
  }
  if (pane_start(ui, first, ui->prog, rows, cols) != 0) {
    term_sock_close(ui);
    term_link_close(ui);
    ctui_wm_term_mux_free(&ui->mux);
    term_drop_free(ui);
    ctui_hostwin_close(ui->hostwin);
    ctui_shutdown();
    fprintf(stderr, "ctui-term: can't start %s\n", ui->prog[0]);
    return 1;
  }

  ui->strip = ctui_wm_tabstrip_make();
  ui->strip.in_kitty = 1; /* drawn from our own mux: nothing to ask */
  ui->strip.drawn = 1;
  ui->strip_rows = ui->strip.rows;
  ui->screen = ctui_screen_create(rows, cols);
  ui->strip_w =
      ctui_widget_make(0, 0, 0, 0, ui, term_strip_render, term_strip_layout);
  ui->grid_w = ctui_widget_make(0, 0, 0, 0, ui, grid_render, grid_layout);
  ui->overlay_w = ctui_widget_make(0, 0, 0, 0, ui, term_overlay_render,
                                   term_overlay_layout);
  CTUI_WIDGET *widgets[] = {&ui->strip_w, &ui->grid_w, &ui->overlay_w};
  if (ctui_app_init(&ui->app, widgets, 3, rows, cols) != 0) {
    fprintf(stderr, "ctui-term: can't set up the app\n");
    return 1;
  }
  ui->running = 1;
  ui->app.quit_on_esc = 0;
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->grid_w, on_key);
  ctui_event_register("input", CTUI_KEYRELEASE_EVENT, &ui->grid_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->grid_w, on_mouse);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->strip_w,
                      term_strip_mouse);
  ctui_event_register("input", CTUI_FOCUS_EVENT, &ui->grid_w, on_focus);
  TERM_PANE *tp = first->data;
  tp->watch = ctui_io_watch(tp->fd, CTUI_IO_READ, &ui->grid_w, on_pty);
  ctui_timer_register(TERM_TICK_MS, &ui->grid_w, on_tick);
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  /* a hi-res wheel's or a touchpad's amounts where the host has them: the
   * history by lines, pane apps that ask by theirs (the pane link) */
  ctui_mouse_scroll_fine();
  ctui_mouse_pixels_enable();
  ctui_focus_enable();
  if (!ui->hostwin) {
    ctui_kitty_keys_enable();
  } else {
    ctui_hostwin_attach(ui->hostwin, ui->screen);
  }
  term_sock_watch(ui);
  term_link_watch(ui);
  term_hub_start(ui);
  quit_on_signals(ui);
  term_nodes_open(ui);
  ctui_app_run(&ui->app, ui->screen, 0);
  term_sock_close(ui);
  term_link_close(ui);
  term_nodes_close(ui);

  /* every pane's program hung up on, then waited for */
  pid_t pids[TERM_MAX_PLACES];
  int np = 0;
  for (int i = 0; i < ui->mux.tab_count; i++) {
    CTUI_WM_TERM_PANE *ps[TERM_MAX_PLACES];
    int n = ctui_wm_term_mux_panes(ui->mux.tabs[i], ps, TERM_MAX_PLACES);
    for (int j = 0; j < n && j < TERM_MAX_PLACES && np < TERM_MAX_PLACES; j++) {
      pids[np++] = ((TERM_PANE *)ps[j]->data)->pid;
    }
  }
  ctui_wm_term_mux_free(&ui->mux);
  ctui_wm_mux_free(&ui->strip.mux);
  term_drop_free(ui);
  for (int i = 0; i < np; i++) {
    int st;
    if (waitpid(pids[i], &st, 0) == pids[i]) {
      ui->status = WIFEXITED(st) ? WEXITSTATUS(st) : 0;
    }
  }
  ctui_app_free(&ui->app);
  ctui_hostwin_close(ui->hostwin);
  ctui_screen_free(ui->screen);
  ctui_shutdown();
  free(ui->title);
  term_hub_free(ui);
  ctui_wm_term_keys_free(&ui->keys);
  return ui->status;
}
