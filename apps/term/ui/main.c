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
#include "look/remote.h"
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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
}

static CTUI_WM_TERM_RECT area_of(const TERM_UI *ui) {
  return (CTUI_WM_TERM_RECT){0, 0, ui->cols, ui->rows};
}

static TERM_PANE *pane_data(const TERM_UI *ui, int pane_id) {
  CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_pane(&ui->mux, pane_id, NULL);
  return pane ? pane->data : NULL;
}

TERM_PANE *term_ui_pane(TERM_UI *ui, int id) { return pane_data(ui, id); }

static TERM_PANE *focused_pane(const TERM_UI *ui) {
  CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_focused(&ui->mux);
  return pane ? pane->data : NULL;
}

/* the active tab laid out: its places into `place`, their count */
static int places(const TERM_UI *ui, CTUI_WM_TERM_PLACE *place) {
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(&ui->mux);
  int count =
      tab ? ctui_wm_term_mux_layout(tab, area_of(ui), place, TERM_MAX_PLACES)
          : 0;
  return count < TERM_MAX_PLACES ? count : TERM_MAX_PLACES;
}

TERM_PANE *term_ui_pane_at(TERM_UI *ui, int row, int col,
                           CTUI_WM_TERM_RECT *rect) {
  CTUI_WM_TERM_PLACE placed[TERM_MAX_PLACES];
  int count = places(ui, placed);

  for (int i = 0; i < count; i++) {
    const CTUI_WM_TERM_RECT *term_rect = &placed[i].r;
    int x = col - ui->grid_w.x;
    int y = row - ui->grid_w.y;

    if (placed[i].pane && x >= term_rect->x &&
        x < term_rect->x + term_rect->w && y >= term_rect->y &&
        y < term_rect->y + term_rect->h) {
      *rect = *term_rect;
      return placed[i].pane->data;
    }
  }

  return NULL;
}

static void send(TERM_PANE *pane, const char *buf, size_t len) {
  /* behind drag and drop's codes still waiting for the pty, if any */
  if (len && pane->ui->dnd &&
      ctui_wm_term_dnd_write(pane->ui->dnd, pane->id, buf, len)) {
    return;
  }

  if (len && ctui_wm_term_pty_write(pane->fd, buf, len) < (long)len) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - pane %d's pty took %zu bytes short\n",
              pane->id, len);
  }
}

/* the window's title: the focused pane's */
static void retitle(TERM_UI *ui) {
  CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_focused(&ui->mux);
  const char *text = pane && pane->title ? pane->title : "ctui-term";

  /* a zone's surface has no caption to show it */
  if (!ui->hostwin || ui->zone || (ui->title && strcmp(ui->title, text) == 0)) {
    return;
  }

  free(ui->title);
  ui->title = strdup(text);
  ctui_hostwin_title(ui->hostwin, text);
}

/* the focus reports: the pane that had it told it's gone, the one that
 * has it now told (while the window has the keyboard) */
static void tell_focus(TERM_UI *ui) {
  TERM_PANE *term_pane = ui->focused ? focused_pane(ui) : NULL;
  int now = term_pane ? term_pane->id : 0;

  if (now == ui->told) {
    return;
  }

  char out[8];
  TERM_PANE *was = ui->told ? pane_data(ui, ui->told) : NULL;

  for (int i = 0; i < 2; i++) {
    TERM_PANE *pane = i ? term_pane : was;
    if (!pane) {
      continue;
    }

    CTUI_FOCUS_EVENT_DATA fd = {.focused = i};
    CTUI_EVENT fev = {.type = CTUI_FOCUS_EVENT, .event_data = &fd};

    if (!term_link_event(pane, &fev)) {
      size_t len = ctui_wm_term_vt_focus(pane->vt, i, out, sizeof out);
      send(pane, out, len);
    }
  }

  ui->told = now;
}

/* --- panes --- */

static void on_reply(void *ctx, const void *data, size_t len) {
  send(ctx, data, len);
}

/* a pane's OSC 72 (kitty's drag and drop) */
static void on_dnd(void *ctx, const char *body, size_t len) {
  TERM_PANE *pane = ctx;
  if (pane->ui->dnd) {
    ctui_wm_term_dnd_code(pane->ui->dnd, pane->id, body, len);
  }
}

void term_ui_pane_title(TERM_PANE *term_pane, const char *title) {
  CTUI_WM_TERM_PANE *pane =
      ctui_wm_term_mux_pane(&term_pane->ui->mux, term_pane->id, NULL);
  if (pane) {
    ctui_wm_term_mux_set_title(pane, title);
  }

  retitle(term_pane->ui);
  term_nodes_update(term_pane->ui);
  term_hub_dirty(term_pane->ui); /* the tick tells the window list */
}

const char *term_ui_pane_title_of(TERM_PANE *term_pane) {
  CTUI_WM_TERM_PANE *pane =
      ctui_wm_term_mux_pane(&term_pane->ui->mux, term_pane->id, NULL);
  return pane ? pane->title : NULL;
}

static void on_title(void *ctx, const char *title) {
  term_ui_pane_title(ctx, title);
}

static int on_pty(CTUI_WIDGET *self, CTUI_EVENT *event);

/* a program setting the clipboard (OSC 52): served as ours is, text
 * under the names X11 apps ask for too */
static int on_clip(void *ctx, const CTUI_WM_TERM_VT_CLIP *items, int count) {
  (void)ctx;
  if (count == 0) {
    return ctui_wm_wlsel_clear();
  }

  CTUI_WM_WLSEL_ITEM out[12];
  int match = 0;
  const CTUI_WM_TERM_VT_CLIP *text = NULL;

  for (int i = 0; i < count && match < 8; i++) {
    out[match++] =
        (CTUI_WM_WLSEL_ITEM){items[i].mime, items[i].data, items[i].len};
    if (strncmp(items[i].mime, "text/plain", 10) == 0 && !text) {
      text = &items[i];
    }
  }

  static const char *const ALSO[] = {"text/plain;charset=utf-8", "text/plain",
                                     "UTF8_STRING", "TEXT"};
  for (size_t start = 0; text && start < sizeof ALSO / sizeof *ALSO; start++) {
    int have = 0;
    for (int i = 0; i < match; i++) {
      have |= strcmp(out[i].mime, ALSO[start]) == 0;
    }

    if (!have) {
      out[match++] = (CTUI_WM_WLSEL_ITEM){ALSO[start], text->data, text->len};
    }
  }

  return ctui_wm_wlsel_serve(out, match);
}

void term_ui_clip_text(TERM_UI *ui, const char *data, size_t len) {
  (void)ui;
  CTUI_WM_TERM_VT_CLIP clip = {"text/plain;charset=utf-8", data, len};

  on_clip(NULL, &clip, 1);
}

/* the mux's free_data: the program hung up on and reaped if it's gone
 * (the tick reaps the rest) */
static void pane_free(void *data) {
  TERM_PANE *pane = data;
  TERM_UI *ui = pane->ui;

  term_pics_drop(pane);
  term_link_pane_gone(pane);

  if (ui->dnd) {
    ctui_wm_term_dnd_pane_gone(ui->dnd, pane->id);
  }

  if (pane->watch) {
    ctui_io_unwatch(pane->watch);
  }

  if (pane->fd >= 0) {
    close(pane->fd);
  }

  if (pane->pid > 0) {
    kill(pane->pid, SIGHUP);
    int st;

    if (waitpid(pane->pid, &st, WNOHANG) == pane->pid) {
      ui->status = WIFEXITED(st) ? WEXITSTATUS(st) : 0;
    }

    else if (ui->reaps < TERM_MAX_REAP) {
      ui->reap[ui->reaps++] = pane->pid;
    }
  }

  if (ui->told == pane->id) {
    ui->told = 0;
  }

  if (ui->grab == pane->id) {
    ui->grab = 0;
  }

  ctui_wm_term_vt_free(pane->vt);
  free(pane->noted);
  free(pane);
}

/* a terminal and a program for the mux's new `pane`, sized rows x cols
 * until the layout says otherwise. 0/-1 */
static int pane_start_env(TERM_UI *ui, CTUI_WM_TERM_PANE *pane, char **prog,
                          int rows, int cols, int reopened) {
  TERM_PANE *term_pane = calloc(1, sizeof *term_pane);
  term_pane->ui = ui;
  term_pane->id = pane->id;
  term_pane->fd = -1;
  term_pane->found = -1;
  rows = rows > 0 ? rows : 1;
  cols = cols > 0 ? cols : 1;
  CTUI_WM_TERM_VT_HOOKS hooks = {on_reply, on_title, term_pane, on_clip,
                                 on_dnd};
  int cell_w = 0;
  int cell_h = 0;

  ctui_cell_px(&cell_w, &cell_h);
  term_pane->vt = ctui_wm_term_vt_new(rows, cols, TERM_SCROLLBACK,
                                      ui->have_pal ? ui->pal : NULL, &hooks);
  if (term_pane->vt) {
    ctui_wm_term_vt_set_look(term_pane->vt,
                             ctui_drawn_on() ? ctui_drawn_look() : NULL);
  }

  /* where `ctui-wm ctl` finds us from inside, and which pane it's in */
  char sock_env[256];
  char pane_env[48];
  char link_env[256];
  char reopened_env[] = TERM_REOPENED_ENV "=1";
  char *env[5] = {NULL};
  int new_count = 0;

  if (ui->sock_path &&
      snprintf(sock_env, sizeof sock_env, "%s=%s", CTUI_WM_TERM_SOCKET_ENV,
               ui->sock_path) < (int)sizeof sock_env) {
    env[new_count++] = sock_env;
  }

  snprintf(pane_env, sizeof pane_env, "%s=%d", CTUI_WM_TERM_PANE_ENV, pane->id);
  env[new_count++] = pane_env;

  /* where a ctui app started here draws over the link (termlink.c) */
  if (ui->link_path &&
      snprintf(link_env, sizeof link_env, "%s=%s", CTUI_HOSTWIN_TERM_ENV,
               ui->link_path) < (int)sizeof link_env) {
    env[new_count++] = link_env;
  }

  if (reopened) {
    env[new_count++] = reopened_env;
  }

  term_pane->fd = term_pane->vt
                      ? ctui_wm_term_pty_spawn(prog, pane->cwd, env, rows, cols,
                                               cell_w, cell_h, &term_pane->pid)
                      : -1;
  if (term_pane->fd < 0) {
    ctui_wm_term_vt_free(term_pane->vt);
    free(term_pane);
    return -1;
  }

  ctui_wm_term_vt_resize(term_pane->vt, rows, cols, cell_w, cell_h);
  term_pane->rows = rows;
  term_pane->cols = cols;
  term_pane->started_ms = now_ns() / 1000000u;
  /* before ctui_app_init() (the first pane), main() watches it */
  term_pane->watch = ui->running ? ctui_io_watch(term_pane->fd, CTUI_IO_READ,
                                                 &ui->grid_w, on_pty)
                                 : NULL;
  pane->data = term_pane;
  /* where it starts isn't a visit: termcwd.c notes where it goes from it */
  char here[4096];

  term_pane->noted = pane->cwd                   ? strdup(pane->cwd)
                     : getcwd(here, sizeof here) ? strdup(here)
                                                 : NULL;
  if (!pane->title) {
    /* the program's name until it sets a title (kitty's way) */
    const char *slash = strrchr(prog[0], '/');
    ctui_wm_term_mux_set_title(pane, slash ? slash + 1 : prog[0]);
  }

  return 0;
}

static const char *shell_name(const TERM_UI *ui);

static int pane_start(TERM_UI *ui, CTUI_WM_TERM_PANE *pane, char **prog,
                      int rows, int cols) {
  return pane_start_env(ui, pane, prog, rows, cols, 0);
}

/* `pane`'s program replaced by the blank one, at its size, where `pane`'s cwd
 * says (its screen and scrollback go with the old one); the shell if that
 * fails. 0, or -1: nothing runs in `pane` any more */
static int pane_restart(TERM_UI *ui, CTUI_WM_TERM_PANE *pane, int reopened) {
  TERM_PANE *term_pane = pane->data;
  int rows = term_pane->rows;
  int cols = term_pane->cols;

  pane_free(term_pane);
  pane->data = NULL;
  ctui_wm_term_mux_set_title(pane, shell_name(ui));

  if (pane_start_env(ui, pane, ui->blank, rows, cols, reopened) == 0) {
    return 0;
  }

  ctui_logf(E_WRN, "[CTUI_WM:TERM] - %s didn't start: the shell instead\n",
            ui->blank[0]);
  return pane_start(ui, pane, ui->shell, rows, cols);
}

int term_ui_redial(TERM_UI *ui, CTUI_WM_TERM_PANE *pane, char *why,
                   size_t cap) {
  TERM_PANE *term_pane = pane ? pane->data : NULL;
  if (!ui->blank[0]) {
    snprintf(why, cap, "no dial (--blank)");
    return -1;
  }

  if (!term_pane || term_pane->fd < 0) {
    snprintf(why, cap, "no pane");
    return -1;
  }

  /* idle: the shell's own group in front; a program started from it
   * (an editor, a build) is never killed for the dial */
  if (tcgetpgrp(term_pane->fd) != term_pane->pid) {
    snprintf(why, cap, "a program is running in the pane");
    return -1;
  }

  term_ui_cwd_refresh(ui, pane);
  ctui_logf(E_INF, "[CTUI_WM:TERM] - pane %d: the dial in %s @ tick %d\n",
            term_pane->id, pane->cwd ? pane->cwd : "?", ctui_tick_advance());

  if (pane_restart(ui, pane, 0) != 0) {
    ctui_wm_term_mux_close(&ui->mux, pane->id);
    term_ui_changed(ui);
  }

  return 0;
}

/* --on-exit=blank at a pane's end: the dial again, unless the dial itself
 * ended (its comm still ctui-dial: ctrl+d in a reopened one, or it
 * couldn't exec) or the program lived under a second (a shell that can't
 * start mustn't loop). 1 if reopened */
static int pane_reopen(TERM_UI *ui, CTUI_WM_TERM_PANE *pane) {
  TERM_PANE *term_pane = pane->data;
  if (!ui->on_exit_blank || !ui->blank[0] || term_pane->pid <= 0 ||
      now_ns() / 1000000u - term_pane->started_ms < 1000) {
    return 0;
  }

  /* a zombie until pane_free() reaps it: its comm is still readable */
  char path[64];
  char comm[64] = "";
  snprintf(path, sizeof path, "/proc/%ld/comm", (long)term_pane->pid);
  FILE *file = fopen(path, "r");

  if (file) {
    if (!fgets(comm, sizeof comm, file)) {
      comm[0] = '\0';
    }

    fclose(file);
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
            term_pane->id, comm, ctui_tick_advance());
  return pane_restart(ui, pane, 1) == 0;
}

int term_ui_spawn(TERM_UI *ui, CTUI_WM_TERM_PANE *pane) {
  if (!pane) {
    return -1;
  }

  if (pane_start(ui, pane, ui->shell, ui->rows / 2, ui->cols / 2) != 0) {
    ctui_wm_term_mux_close(&ui->mux, pane->id);
    return -1;
  }

  return 0;
}

/* the shell's name: what a blank tab's program becomes */
static const char *shell_name(const TERM_UI *ui) {
  const char *slash = strrchr(ui->shell[0], '/');
  return slash ? slash + 1 : ui->shell[0];
}

int term_ui_spawn_blank(TERM_UI *ui, CTUI_WM_TERM_PANE *pane) {
  if (!ui->blank[0]) {
    return term_ui_spawn(ui, pane);
  }

  if (!pane) {
    return -1;
  }

  if (!pane->title) {
    ctui_wm_term_mux_set_title(pane, shell_name(ui));
  }

  if (pane_start(ui, pane, ui->blank, ui->rows / 2, ui->cols / 2) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - %s didn't start: the shell instead\n",
              ui->blank[0]);
    if (pane_start(ui, pane, ui->shell, ui->rows / 2, ui->cols / 2) != 0) {
      ctui_wm_term_mux_close(&ui->mux, pane->id);
      return -1;
    }
  }

  return 0;
}

void term_ui_new_tab(TERM_UI *ui) {
  term_ui_cwd_focused(ui);
  CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_focused(&ui->mux);

  term_ui_spawn_blank(
      ui, ctui_wm_term_mux_new_tab(&ui->mux, pane ? pane->cwd : NULL));
}

int term_ui_spawn_line(TERM_UI *ui, CTUI_WM_TERM_PANE *pane, const char *line) {
  if (!pane) {
    return -1;
  }

  /* the line in an interactive shell (aliases work) that stays, so its
   * output does too -- the kitty zone's strip's way (tabstrip.c
   * fill_tab()): eval'd from an argument, so a stray quote can't eat
   * the exec */
  const char *shell = ui->shell[0];
  const char *base = strrchr(shell, '/');
  int fish = strcmp(base ? base + 1 : shell, "fish") == 0;
  char *argv[] = {(char *)shell,
                  "-ic",
                  fish ? "eval $argv[2]; exec $argv[1]"
                       : "eval \"$1\"; exec \"$0\"",
                  (char *)shell,
                  (char *)line,
                  NULL};

  if (pane_start(ui, pane, argv, ui->rows / 2, ui->cols / 2) != 0) {
    ctui_wm_term_mux_close(&ui->mux, pane->id);
    return -1;
  }

  return 0;
}

/* every pane of the active tab at its place's size */
static void fit(TERM_UI *ui) {
  CTUI_WM_TERM_PLACE placed[TERM_MAX_PLACES];
  int count = places(ui, placed);
  int cell_w = 0;
  int cell_h = 0;

  ctui_cell_px(&cell_w, &cell_h);
  for (int i = 0; i < count; i++) {
    TERM_PANE *pane = placed[i].pane ? placed[i].pane->data : NULL;
    if (pane && (pane->rows != placed[i].r.h || pane->cols != placed[i].r.w)) {
      pane->rows = placed[i].r.h;
      pane->cols = placed[i].r.w;
      ctui_wm_term_vt_resize(pane->vt, pane->rows, pane->cols, cell_w, cell_h);
      ctui_wm_term_pty_resize(pane->fd, pane->rows, pane->cols, cell_w, cell_h);
      term_link_resized(pane);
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

static void swap_colours(CTUI_CELL *cell) {
  if (cell->color_mode == CTUI_COLOR_MODE_RGB) {
    unsigned char r = cell->fg_r;
    unsigned char g = cell->fg_g;
    unsigned char b = cell->fg_b;

    cell->fg_r = cell->bg_r;
    cell->fg_g = cell->bg_g;
    cell->fg_b = cell->bg_b;
    cell->bg_r = r;
    cell->bg_g = g;
    cell->bg_b = b;

    return;
  }

  /* the default colours (a truecolour fg over them reads as plain) */
  cell->color_mode = CTUI_COLOR_MODE_BASIC;
  cell->fg = CTUI_COLOR_BLACK;
  cell->bg = CTUI_COLOR_WHITE;
}

static void paint(CTUI_CELL *cell, unsigned rgb_bg) {
  cell->color_mode = CTUI_COLOR_MODE_RGB;
  cell->fg_r = cell->fg_g = cell->fg_b = 0x10;
  cell->bg_r = (unsigned char)(rgb_bg >> 16);
  cell->bg_g = (unsigned char)(rgb_bg >> 8);
  cell->bg_b = (unsigned char)rgb_bg;
}

static void find_bar(TERM_PANE *pane, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                     CTUI_WM_TERM_RECT rect) {
  CTUI_CELL st;
  memset(&st, 0, sizeof st);
  paint(&st, 0xd0d0d0);
  int y = rect.y + rect.h - 1;

  for (int x = rect.x; x < rect.x + rect.w; x++) {
    ctui_widget_putc_cell(self, comp, y, x, ' ', &st);
  }

  char line[400];
  if (pane->found < 0) {
    snprintf(line, sizeof line, " Find: %s\xe2\x96\x8f  %s", pane->needle,
             pane->needle[0] ? "no matches" : "");
  }

  else {
    snprintf(line, sizeof line, " Find: %s\xe2\x96\x8f  %zu of %zu",
             pane->needle, pane->index + 1, pane->total);
  }

  ctui_widget_puts_cut_cell(self, comp, y, rect.x, line, rect.w, &st);
}

/* a grid cell as drawn: its mark (CTUI_WM_TERM_MARK_*) over it */
static CTUI_CELL marked(CTUI_CELL cell, unsigned char mark) {
  switch (mark) {
  case CTUI_WM_TERM_MARK_SELECTED:
    swap_colours(&cell);
    break;
  case CTUI_WM_TERM_MARK_MATCH:
    paint(&cell, 0xc8b040);
    break;
  case CTUI_WM_TERM_MARK_CURRENT:
    paint(&cell, 0xf08030);
    break;
  default:
    break;
  }

  return cell;
}

/* a view between rows (the glide): the pane's rows over the screen's next
 * scroll layer, drawn up by its pixels, the row below coming in -- the
 * terminal's overscan row, or under an open find bar (which stays put)
 * the grid's last. Only a pane shown whole, and only on a sink that draws
 * layers (a terminal shows the whole rows) */
static void glide_layer(TERM_PANE *pane, CTUI_WIDGET *self,
                        CTUI_COMPOSITOR *comp, CTUI_WM_TERM_RECT rect,
                        const CTUI_CELL *cell, int rows, int cols) {
  const CTUI_CELL *below = ctui_wm_term_vt_below(pane->vt);
  int lrows = rows - (pane->finding ? 1 : 0);

  if (!pane->glide_dy || rows != pane->rows || cols != pane->cols ||
      lrows < 1 || (!below && !pane->finding)) {
    return;
  }

  int slot = ctui_compositor_layer(comp, self->y + rect.y, self->x + rect.x,
                                   lrows, cols);
  if (slot < 0) {
    return;
  }

  const unsigned char *marks = ctui_wm_term_vt_marks(pane->vt);
  size_t at = (size_t)lrows * (size_t)pane->cols;
  const CTUI_CELL *row = pane->finding ? cell + at : below;

  for (int x = 0; x < cols; x++) {
    *ctui_compositor_layer_cell(comp, slot, lrows, x) =
        marked(row[x], marks[at + (size_t)x]);
  }

  ctui_compositor_layer_offset(comp, slot, 0, pane->glide_dy);
}

static void pane_draw(TERM_PANE *pane, int focused, CTUI_WIDGET *self,
                      CTUI_COMPOSITOR *comp, CTUI_WM_TERM_RECT rect) {
  if (term_link_shown(pane)) {
    term_link_draw(pane, self, comp, rect); /* a ctui app's own cells */
    return;
  }

  int changed_rows;
  int crow;
  int ccol;
  /* the view moved by something else than the glide: settled there */
  int back = ctui_wm_term_vt_back(pane->vt, NULL);

  if (back != pane->glide.back) {
    int cell_w = 0;
    int cell_h = 0;

    ctui_cell_px(&cell_w, &cell_h);
    ctui_wm_term_glide_sync(&pane->glide, back, cell_h > 0 ? cell_h : 16);
    pane->glide_dy = 0;
  }

  const CTUI_CELL *grid =
      ctui_wm_term_vt_cells(pane->vt, &changed_rows, &crow, &ccol);
  const unsigned char *marks = ctui_wm_term_vt_marks(pane->vt);
  int rows = pane->rows < rect.h ? pane->rows : rect.h;
  int cols = pane->cols < rect.w ? pane->cols : rect.w;

  for (int y = 0; y < rows; y++) {
    size_t at = (size_t)y * (size_t)pane->cols;
    for (int x = 0; x < cols; x++) {
      if (grid[at + (size_t)x].ch == CTUI_CELL_CONT) {
        continue;
      }

      CTUI_CELL cell = marked(grid[at + (size_t)x], marks[at + (size_t)x]);
      if (focused && !pane->ui->blink_off && y == crow && x == ccol) {
        swap_colours(&cell); /* the cursor: a block */
      }

      ctui_widget_putc_cell(self, comp, rect.y + y, rect.x + x, cell.ch, &cell);
    }
  }

  glide_layer(pane, self, comp, rect, grid, rows, cols);
  if (pane->finding) {
    find_bar(pane, self, comp, rect);
  }

  term_pics_draw(pane, self->y + rect.y, self->x + rect.x);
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
  int all_w = ui->cols;
  int all_h = ui->rows;
  CTUI_CELL st;
  memset(&st, 0, sizeof st);

  for (int y = 0; y < all_h; y++) {
    for (int x = 0; x < all_w; x++) {
      int border_kind = kind[y * all_w + x];
      if (!border_kind) {
        continue;
      }

      int up = y > 0 ? kind[(y - 1) * all_w + x] : 0;
      int down = y + 1 < all_h ? kind[(y + 1) * all_w + x] : 0;
      int left = x > 0 ? kind[y * all_w + x - 1] : 0;
      int right = x + 1 < all_w ? kind[y * all_w + x + 1] : 0;
      int arms;

      if (border_kind == 1) {
        arms = (up ? 1 : 0) | (down ? 2 : 0) | (left == 2 ? 4 : 0) |
               (right == 2 ? 8 : 0);
        arms |= arms & 3 ? 0 : 3;
      }

      else {
        arms = (left ? 4 : 0) | (right ? 8 : 0) | (up == 1 ? 1 : 0) |
               (down == 1 ? 2 : 0);
        arms |= arms & 12 ? 0 : 12;
      }

      unsigned rgb = lit[y * all_w + x] ? TERM_ACCENT : TERM_BORDER;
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
  CTUI_WM_TERM_PLACE placed[TERM_MAX_PLACES];

  fit(ui);
  ui->frame++;
  int count = places(ui, placed);
  TERM_PANE *term_pane = focused_pane(ui);
  const CTUI_WM_TERM_RECT *frame_rect = NULL;
  size_t cells = (size_t)ui->rows * (size_t)ui->cols;
  unsigned char *kind = calloc(cells ? cells : 1, 1);
  unsigned char *lit = calloc(cells ? cells : 1, 1);

  for (int i = 0; i < count; i++) {
    if (placed[i].pane) {
      TERM_PANE *pane = placed[i].pane->data;
      frame_rect = pane == term_pane ? &placed[i].r : frame_rect;
      pane_draw(pane, pane == term_pane, self, comp, placed[i].r);
      continue;
    }

    const CTUI_WM_TERM_RECT *rect = &placed[i].r;
    for (int y = rect->y; y < rect->y + rect->h; y++) {
      for (int x = rect->x; x < rect->x + rect->w; x++) {
        kind[y * ui->cols + x] = placed[i].split == CTUI_WM_TERM_SIDE ? 1 : 2;
      }
    }
  }

  /* the focused pane's edges in the accent */
  for (int y = frame_rect ? frame_rect->y - 1 : 0;
       frame_rect && y <= frame_rect->y + frame_rect->h; y++) {
    for (int x = frame_rect->x - 1; x <= frame_rect->x + frame_rect->w; x++) {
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

  if (!ui->over_strip) {
    const char *pointer = term_pane ? term_link_pointer(term_pane) : NULL;
    term_ui_pointer(ui, pointer     ? pointer
                        : term_pane ? ctui_wm_term_vt_pointer(term_pane->vt)
                                    : "text");
  }
}

/* --- the program's side --- */

static int on_pty(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TERM_UI *ui = self->widget_data;
  const CTUI_IO_EVENT_DATA *io = event->event_data;
  TERM_PANE *term_pane = NULL;
  CTUI_WM_TERM_TAB *tab = NULL;

  for (int i = 0; !term_pane && i < ui->mux.tab_count; i++) {
    CTUI_WM_TERM_PANE *panes[TERM_MAX_PLACES];
    int count = ctui_wm_term_mux_panes(ui->mux.tabs[i], panes, TERM_MAX_PLACES);

    for (int j = 0; j < count && j < TERM_MAX_PLACES; j++) {
      TERM_PANE *pane = panes[j]->data;
      if (pane && pane->fd == io->fd) {
        term_pane = pane;
        tab = ui->mux.tabs[i];
      }
    }
  }

  if (!term_pane) {
    return 0;
  }

  if ((io->ready & CTUI_IO_WRITE) && ui->dnd) {
    /* drag and drop's codes it couldn't take before */
    ctui_wm_term_dnd_pane_writable(ui->dnd, term_pane->id);
  }

  if (!(io->ready & CTUI_IO_READ)) {
    return 0;
  }

  char buf[65536];
  int got = 0;

  for (int i = 0; i < 16; i++) {
    ssize_t got_len = read(term_pane->fd, buf, sizeof buf);
    if (got_len > 0) {
      ctui_wm_term_vt_feed(term_pane->vt, buf, (size_t)got_len);
      got = 1;
      continue;
    }

    if (got_len < 0 && (errno == EAGAIN || errno == EINTR)) {
      break;
    }

    /* EOF / EIO: the program and everything on its pty are gone */
    ctui_logf(E_INF, "[CTUI_WM:TERM] - pane %d's program ended\n",
              term_pane->id);
    CTUI_WM_TERM_PANE *pane =
        ctui_wm_term_mux_pane(&ui->mux, term_pane->id, NULL);

    if (pane && pane_reopen(ui, pane)) {
      term_ui_changed(ui);
      return 1;
    }

    ctui_wm_term_mux_close(&ui->mux, term_pane->id);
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
  TERM_PANE *pane = focused_pane(ui);
  uint64_t elapsed = now_ns() / 1000000u - ui->blink_from;
  int off = ui->focused && pane && ctui_wm_term_vt_cursor_blinks(pane->vt) &&
            elapsed < TERM_BLINK_STOP_MS && (elapsed / TERM_BLINK_MS) % 2 == 1;

  if (off == ui->blink_off) {
    return 0;
  }

  ui->blink_off = off;
  return 1;
}

/* a held frame's time up with nothing more coming: draw it anyway; the
 * programs hung up on reaped; the cursor's blink */
static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TERM_UI *ui = self->widget_data;
  (void)event;

  for (int i = 0; i < ui->reaps; i++) {
    if (waitpid(ui->reap[i], NULL, WNOHANG) != 0) {
      ui->reap[i--] = ui->reap[--ui->reaps];
    }
  }

  term_hub_report(ui); /* one the hub wasn't there for */
  term_ui_cwd_tick(ui);
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(&ui->mux);
  CTUI_WM_TERM_PANE *panes[TERM_MAX_PLACES];
  int count = tab ? ctui_wm_term_mux_panes(tab, panes, TERM_MAX_PLACES) : 0;
  int any = 0;

  for (int i = 0; i < count && i < TERM_MAX_PLACES; i++) {
    int is_changed;
    int crow;
    int ccol;
    CTUI_WM_TERM_VT *vt = ((TERM_PANE *)panes[i]->data)->vt;

    ctui_wm_term_vt_cells(vt, &is_changed, &crow, &ccol);
    /* an animation's frame due: drawn again (its picture sent) */
    any |= is_changed || ctui_wm_term_vt_frame_due(vt) >= 0;
  }

  return blink_step(ui) | any;
}

/* --- the clipboard --- */

static void copy(TERM_PANE *pane) {
  size_t len = 0;
  char *text = ctui_wm_term_vt_selection(pane->vt, &len);

  if (!text) {
    return;
  }

  CTUI_WM_WLSEL_ITEM items[] = {{"text/plain;charset=utf-8", text, len},
                                {"text/plain", text, len},
                                {"UTF8_STRING", text, len},
                                {"TEXT", text, len}};
  if (ctui_wm_wlsel_serve(items, 4) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - no clipboard to copy %zu bytes to\n",
              len);
  }

  free(text);
}

static void paste(TERM_PANE *pane) {
  static const char *const want[] = {"text/plain;charset=utf-8", "text/plain",
                                     "UTF8_STRING", "TEXT"};
  char *data = NULL;
  char *out = NULL;
  size_t len = 0;
  int which = 0;

  if (ctui_wm_wlsel_get(want, 4, TERM_PASTE_MS, &data, &len, &which) != 0) {
    return;
  }

  size_t size = ctui_wm_term_vt_paste(pane->vt, data, len, &out);
  send(pane, out, size);
  free(out);
  free(data);
}

/* --- keys --- */

static void find_run(TERM_PANE *pane, int dir) {
  pane->found = ctui_wm_term_vt_search(pane->vt, pane->needle, dir,
                                       &pane->index, &pane->total);
}

static int find_key(TERM_PANE *pane, const CTUI_KEYPRESS_EVENT_DATA *data) {
  size_t len = strlen(pane->needle);
  switch (data->type) {
  case CTUI_KEY_ESC:
    pane->finding = 0;
    ctui_wm_term_vt_search_end(pane->vt);
    return 1;
  case CTUI_KEY_ENTER:
    find_run(pane, (data->mods & CTUI_MOD_SHIFT) ? -1 : 1);
    return 1;
  case CTUI_KEY_DOWN:
    find_run(pane, 1);
    return 1;
  case CTUI_KEY_UP:
    find_run(pane, -1);
    return 1;
  case CTUI_KEY_CHAR:
    if (data->ch == 0x7f || data->ch == 0x08) {
      while (len > 0 && (pane->needle[len - 1] & 0xc0) == 0x80) {
        len--;
      }

      pane->needle[len ? len - 1 : 0] = '\0';
    }

    else if (data->ch >= 0x20 && len + 5 < sizeof pane->needle) {
      len += (size_t)ctui_utf8_encode(data->ch, pane->needle + len);
      pane->needle[len] = '\0';
    }

    else {
      return 0;
    }

    find_run(pane, 0);
    return 1;
  default:
    return 0;
  }
}

static void tab_step(TERM_UI *ui, int by) {
  int count = ui->mux.tab_count;
  if (count) {
    ctui_wm_term_mux_focus_tab(
        &ui->mux, ui->mux.tabs[(ui->mux.active + by + count) % count]->id);
  }
}

/* a digit key, shifted or not (the US layout's place): 1-9, else 0 */
static int digit_of(const CTUI_KEYPRESS_EVENT_DATA *data) {
  static const char SHIFTED[] = "!@#$%^&*(";
  uint32_t byte = data->base ? data->base : data->ch;

  if (byte >= '1' && byte <= '9') {
    return (int)(byte - '0');
  }

  const char *text = byte < 0x80 && byte ? strchr(SHIFTED, (int)byte) : NULL;
  return text ? (int)(text - SHIFTED) + 1 : 0;
}

/* the multiplexer's chords: 1 when one was (the mux changed) */
static int mux_key(TERM_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *data) {
  static const char *const PRESETS[] = {"halves", "stack", "55/27.5", "quad"};
  int shift = (data->mods & CTUI_MOD_SHIFT) != 0;
  int alt = (data->mods & CTUI_MOD_ALT) != 0;
  int ctrl = (data->mods & CTUI_MOD_CTRL) != 0;
  CTUI_WM_TERM_PANE *term_pane = ctui_wm_term_mux_focused(&ui->mux);

  if (ctrl && alt && !shift) {
    static const CTUI_WM_TERM_DIR DIRS[] = {
        [CTUI_KEY_LEFT] = CTUI_WM_TERM_LEFT,
        [CTUI_KEY_RIGHT] = CTUI_WM_TERM_RIGHT,
        [CTUI_KEY_UP] = CTUI_WM_TERM_UP,
        [CTUI_KEY_DOWN] = CTUI_WM_TERM_DOWN};
    if (data->type == CTUI_KEY_LEFT || data->type == CTUI_KEY_RIGHT ||
        data->type == CTUI_KEY_UP || data->type == CTUI_KEY_DOWN) {
      ctui_wm_term_mux_focus_dir(&ui->mux, area_of(ui), DIRS[data->type]);
      return 1;
    }
  }

  /* ctrl+shift+alt+digit: the digit's shifted character, its shift
   * dropped (the character says it); 2's '@' comes as its control byte,
   * NUL, the ctrl in it (its base says 2) */
  int ctl = ctrl || (data->type == CTUI_KEY_CHAR && data->ch == 0);
  int step = ctl && alt && data->type == CTUI_KEY_CHAR ? digit_of(data) : 0;

  if (step >= 1 && step <= 4 && term_pane) {
    term_ui_cwd_refresh(ui, term_pane);
    CTUI_WM_TERM_PANE *made[3];
    int made_ok = ctui_wm_term_mux_preset(&ui->mux, PRESETS[step - 1], made);

    for (int i = 0; i < made_ok; i++) {
      term_ui_spawn(ui, made[i]);
    }

    return 1;
  }

  if (!shift || alt || (!ctrl && data->type != CTUI_KEY_CHAR)) {
    return 0;
  }

  switch (data->type) {
  case CTUI_KEY_ENTER:
    if (ctrl && term_pane) {
      term_ui_cwd_refresh(ui, term_pane);
      CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_split(&ui->mux, term_pane->id,
                                                       CTUI_WM_TERM_SIDE, 0.5);

      if (term_ui_spawn(ui, pane) == 0) {
        ctui_wm_term_mux_focus(&ui->mux, pane->id);
      }

      return 1;
    }

    return 0;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT:
    tab_step(ui, data->type == CTUI_KEY_LEFT ? -1 : 1);
    return 1;
  case CTUI_KEY_CHAR:
    break;
  default:
    return 0;
  }

  /* ctrl+shift+letter: its control byte with shift (ctui's way) */
  switch (data->ch) {
  case 0x14: /* t */
    term_ui_new_tab(ui);
    return 1;
  case 0x17: /* w */
    if (term_pane) {
      ctui_wm_term_mux_close(&ui->mux, term_pane->id);
    }

    return 1;
  default:
    return 0;
  }
}

/* the pane's own keys (copy, paste, find, the history): 1 when one was */
static int pane_key(TERM_PANE *pane, const CTUI_KEYPRESS_EVENT_DATA *data) {
  int shift = (data->mods & CTUI_MOD_SHIFT) != 0;
  if (data->type == CTUI_KEY_CHAR && shift && !(data->mods & CTUI_MOD_ALT)) {
    switch (data->ch) {
    case 0x03:
      copy(pane);
      return 1;
    case 0x16:
      paste(pane);
      return 1;
    case 0x06:
      pane->finding = 1;
      find_run(pane, 0);
      return 1;
    default:
      break;
    }
  }

  if (shift && !(data->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    int page = pane->rows > 2 ? pane->rows - 1 : 1;
    switch (data->type) {
    case CTUI_KEY_PGUP:
      ctui_wm_term_vt_scroll(pane->vt, -page);
      return 1;
    case CTUI_KEY_PGDN:
      ctui_wm_term_vt_scroll(pane->vt, page);
      return 1;
    case CTUI_KEY_HOME:
      ctui_wm_term_vt_scroll(pane->vt, -0x7fffffff);
      return 1;
    case CTUI_KEY_END:
      ctui_wm_term_vt_scroll(pane->vt, 0x7fffffff);
      return 1;
    default:
      break;
    }
  }

  return pane->finding && find_key(pane, data);
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TERM_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *data = event->event_data;
  int release = event->type == CTUI_KEYRELEASE_EVENT;
  int lit = release ? 0 : blink_restart(ui);
  const char *bound = release || term_strip_modal(ui)
                          ? NULL
                          : ctui_wm_term_keys_find(&ui->keys, data);

  if (bound) {
    term_ctl_run(ui, bound);
    return 1;
  }

  if (!release && term_strip_key(ui, data)) {
    return 1;
  }

  if (release && term_strip_modal(ui)) {
    return 0;
  }

  if (!release && mux_key(ui, data)) {
    term_ui_changed(ui);
    return 1;
  }

  TERM_PANE *pane = focused_pane(ui);
  if (!pane) {
    return 0;
  }

  if (term_link_event(pane, event)) {
    return 1; /* a ctui app's, as it is */
  }

  if (!release && pane_key(pane, data)) {
    return 1;
  }

  char out[128];
  size_t len = ctui_wm_term_vt_key(pane->vt, data, release, out, sizeof out);

  send(pane, out, len);
  return len > 0 || lit;
}

/* --- the mouse --- */

/* the glide's steps: about the display's rate while a view moves */
#define GLIDE_MS 7

/* every gliding pane a step on: its whole rows to the terminal's view,
 * the rest its layer's pixels; the timer gone once none moves */
static int on_glide(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TERM_UI *ui = self->widget_data;
  (void)event;
  int cell_w = 0;
  int cell_h = 0;
  int moving = 0;
  int moved = 0;

  ctui_cell_px(&cell_w, &cell_h);
  cell_h = cell_h > 0 ? cell_h : 16;
  uint64_t now = now_ns();

  for (int tab_at = 0; tab_at < ui->mux.tab_count; tab_at++) {
    CTUI_WM_TERM_PANE *panes[TERM_MAX_PLACES];
    int count =
        ctui_wm_term_mux_panes(ui->mux.tabs[tab_at], panes, TERM_MAX_PLACES);

    for (int i = 0; i < count && i < TERM_MAX_PLACES; i++) {
      TERM_PANE *pane = panes[i]->data;
      if (!pane || !ctui_wm_term_glide_moving(&pane->glide)) {
        continue;
      }

      int was = ctui_wm_term_vt_back(pane->vt, NULL);
      int back;
      int dy;
      moving |= ctui_wm_term_glide_step(&pane->glide, now, cell_h, &back, &dy);

      if (back != was) {
        ctui_wm_term_vt_scroll(pane->vt, was - back);
      }

      pane->glide_dy = dy;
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
static void glide_wheel(TERM_UI *ui, TERM_PANE *pane, int amount) {
  int cell_w = 0;
  int cell_h = 0;
  int most = 0;

  ctui_cell_px(&cell_w, &cell_h);
  cell_h = cell_h > 0 ? cell_h : 16;
  int back = ctui_wm_term_vt_back(pane->vt, &most);

  if (back != pane->glide.back) {
    ctui_wm_term_glide_sync(&pane->glide, back, cell_h);
    pane->glide_dy = 0;
  }

  ctui_wm_term_glide_wheel(&pane->glide, amount, cell_h, most, now_ns());
  if (!ui->glide_timer && ctui_wm_term_glide_moving(&pane->glide)) {
    ui->glide_timer = ctui_timer_register(GLIDE_MS, &ui->grid_w, on_glide);
  }
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TERM_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  int cell_w = 0;
  int cell_h = 0;
  int scrolled = 0;
  int redraw = 0;

  if (term_strip_modal(ui) ||
      (!ui->grab && !ctui_widget_contains(self, mouse->row, mouse->col))) {
    return 0;
  }

  ctui_cell_px(&cell_w, &cell_h);
  int left = mouse->button == 0;
  /* a selection's drag and release stay with the pane it began in */
  TERM_PANE *pane = ui->grab ? pane_data(ui, ui->grab) : NULL;
  CTUI_WM_TERM_RECT rect = {0, 0, 0, 0};
  CTUI_WM_TERM_PLACE placed[TERM_MAX_PLACES];
  int count = places(ui, placed);

  for (int i = 0; i < count; i++) {
    const CTUI_WM_TERM_RECT *term_rect = &placed[i].r;
    int inside = mouse->col - self->x >= term_rect->x &&
                 mouse->col - self->x < term_rect->x + term_rect->w &&
                 mouse->row - self->y >= term_rect->y &&
                 mouse->row - self->y < term_rect->y + term_rect->h;

    if (placed[i].pane && (pane ? placed[i].pane->data == pane : inside)) {
      pane = placed[i].pane->data;
      rect = *term_rect;
    }
  }

  if (!pane) {
    return 0;
  }

  if (mouse->action == CTUI_MOUSE_PRESS && pane != focused_pane(ui)) {
    ctui_wm_term_mux_focus(&ui->mux, pane->id);
    term_ui_changed(ui);
    redraw = 1;
  }

  int row = mouse->row - self->y - rect.y;
  int col = mouse->col - self->x - rect.x;
  /* the window's pixels from the pane's corner: the grid's own place
   * (under the strip) too, as row and col take it */
  int px = mouse->px >= 0 ? mouse->px - (self->x + rect.x) * cell_w : -1;
  int py = mouse->py >= 0 ? mouse->py - (self->y + rect.y) * cell_h : -1;

  if (left && ui->dnd) {
    /* a drag's gesture over a program that offers drags (kitty's t=o);
     * its mouse reports go on as they would */
    CTUI_WM_TERM_DND_AT at = {pane->id, row, col, px, py};
    ctui_wm_term_dnd_mouse(ui->dnd, (int)mouse->action, &at, mouse->px,
                           mouse->py);
  }

  if (term_link_shown(pane)) {
    /* a ctui app's: at its own cells and pixels */
    CTUI_MOUSE_EVENT_DATA local_mouse = *mouse;
    local_mouse.row = row;
    local_mouse.col = col;
    local_mouse.px = px;
    local_mouse.py = py;
    CTUI_EVENT lev = *event;

    lev.event_data = &local_mouse;
    term_link_event(pane, &lev);
    return redraw;
  }

  int wheel = mouse->action == CTUI_MOUSE_SCROLL_UP     ? -CTUI_SCROLL_CLICK
              : mouse->action == CTUI_MOUSE_SCROLL_DOWN ? CTUI_SCROLL_CLICK
              : mouse->action == CTUI_MOUSE_SCROLL      ? mouse->scroll_y
                                                        : 0;
  if (wheel && !ui->grab && !ctui_wm_term_vt_tracking(pane->vt)) {
    glide_wheel(ui, pane, wheel); /* the history, by pixels */
    return redraw;
  }

  if (!ui->grab && !(left && mouse->action == CTUI_MOUSE_PRESS &&
                     (mouse->mods & CTUI_MOD_SHIFT))) {
    /* the program's, while it tracks the mouse (shift takes the button
     * back for a selection); else the wheel scrolls the history */
    char out[256];
    size_t sent =
        ctui_wm_term_vt_mouse(pane->vt, mouse, row, col, px, py, cell_w, cell_h,
                              &scrolled, out, sizeof out);

    if (sent || scrolled) {
      send(pane, out, sent);
      return scrolled || redraw;
    }

    if (!left || mouse->action != CTUI_MOUSE_PRESS) {
      return redraw;
    }
  }

  if (mouse->action == CTUI_MOUSE_PRESS && left) {
    ui->grab = pane->id;
    ctui_wm_term_vt_select(pane->vt, CTUI_WM_TERM_SEL_PRESS, row, col, px, py,
                           cell_w, cell_h, now_ns());
  }

  else if (mouse->action == CTUI_MOUSE_MOTION && ui->grab) {
    ctui_wm_term_vt_select(pane->vt, CTUI_WM_TERM_SEL_DRAG, row, col, px, py,
                           cell_w, cell_h, now_ns());
  }

  else if (mouse->action == CTUI_MOUSE_RELEASE && ui->grab) {
    ui->grab = 0;
    ctui_wm_term_vt_select(pane->vt, CTUI_WM_TERM_SEL_RELEASE, row, col, px, py,
                           cell_w, cell_h, now_ns());
  }

  else {
    return redraw;
  }

  return 1;
}

static int on_focus(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TERM_UI *ui = self->widget_data;
  const CTUI_FOCUS_EVENT_DATA *data = event->event_data;
  ui->focused = data->focused;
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

static int on_quit(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  (void)event;
  ctui_app_quit();

  return 0;
}

static void quit_on_signals(TERM_UI *ui) {
  if (pipe2(term_quit_pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
    return;
  }

  struct sigaction action = {.sa_handler = on_quit_signal};
  sigemptyset(&action.sa_mask);
  sigaction(SIGTERM, &action, NULL);
  sigaction(SIGHUP, &action, NULL);
  ctui_io_watch(term_quit_pipe[0], CTUI_IO_READ, &ui->grid_w, on_quit);
}

/* ctui-wm's "look" (its config's), the strip's tabs drawn in it -- as
 * the kitty zone's strip is -- where pictures reach the screen: the
 * host's (a zone, a window), or a kitty's */
static void look_load(const char *path, int hosted) {
  char err[512] = "";
  CTUI_WM_CONFIG *config = ctui_wm_config_load(
      path ? path : ctui_wm_config_default_path(), err, sizeof err);
  CTUI_LOOK look;
  char lerr[160];
  int has =
      config && ctui_look_parse(config->look, &look, lerr, sizeof lerr) == 1;

  if (ctui_look_remote_peer()) {
    look = ctui_look_remote_peer()->look;
    has = 1;
  }

  ctui_icon_enable(has &&
                   (hosted || (ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0));
  ctui_drawn_set_dir(ctui_wm_runtime_dir());
  ctui_drawn_set_look(has ? &look : NULL);
  ctui_logf(E_INF, "[CTUI_WM:TERM] - the look: %s @ tick %d\n",
            ctui_drawn_on() ? "drawn"
            : has           ? "text (no pictures here)"
                            : "none",
            ctui_tick_advance());
  ctui_wm_config_free(config);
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
  int window = 0;
  int link_fd = -1;
  int verbose = 0;
  const char *listen_at = NULL;
  const char *config = NULL;

  ui->listen_fd = -1;
  ui->shell[0] = getenv("SHELL") ? getenv("SHELL") : "/bin/sh";
  ui->prog = ui->shell;

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-w") == 0) {
      window = 1;
    }

    else if (strcmp(argv[i], "-v") == 0) {
      verbose = 1;
    }

    else if (strncmp(argv[i], "--link=", 7) == 0 && argv[i][7]) {
      link_fd = atoi(argv[i] + 7);
    }

    else if (strncmp(argv[i], "--zone=", 7) == 0 && argv[i][7]) {
      ui->zone = argv[i] + 7;
    }

    else if (strncmp(argv[i], "--config=", 9) == 0 && argv[i][9]) {
      config = argv[i] + 9;
    }

    else if (strncmp(argv[i], "--listen=", 9) == 0 && argv[i][9]) {
      listen_at = argv[i] + 9;
    }

    else if (strncmp(argv[i], "--key=", 6) == 0) {
      if (ctui_wm_term_keys_add(&ui->keys, argv[i] + 6) != 0) {
        fprintf(stderr, "ctui-term: no such key in \"%s\"\n", argv[i] + 6);
        return 2;
      }
    }

    else if (strncmp(argv[i], "--blank=", 8) == 0 && argv[i][8]) {
      ui->blank[0] = argv[i] + 8;
    }

    else if (strcmp(argv[i], "--on-exit=blank") == 0) {
      ui->on_exit_blank = 1;
    }

    else if (strcmp(argv[i], "-e") == 0 && i + 1 < argc) {
      ui->prog = argv + i + 1;
      break;
    }

    else {
      usage();
      return 2;
    }
  }

  if ((link_fd >= 0) != (ui->zone != NULL) || (window && link_fd >= 0)) {
    usage();
    return 2;
  }

  int rows = 24;
  int cols = 80;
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
  }

  else if (window) {
    ctui_log_init(levels);
    ui->hostwin = ctui_hostwin_open("Terminal", "ctui-term", 1200, 760, &rows,
                                    &cols, why, sizeof why);

    if (!ui->hostwin) {
      fprintf(stderr, "ctui-term: no window: %s\n", why);
      return 1;
    }
  }

  else {
    CTUI_GFX_MODE mode = CTUI_GFX_TRUECOLOR;
    CTUI_LOOK remote; /* the terminal's (look_load() takes it) */
    ctui_look_remote_ask(&remote);

    if (ctui_init(levels, &mode) != 0) {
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
  TERM_PANE *pane = first->data;

  pane->watch = ctui_io_watch(pane->fd, CTUI_IO_READ, &ui->grid_w, on_pty);
  ctui_timer_register(TERM_TICK_MS, &ui->grid_w, on_tick);
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  /* a hi-res wheel's or a touchpad's amounts where the host has them: the
   * history by lines, pane apps that ask by theirs (the pane link) */
  ctui_mouse_scroll_fine();
  ctui_mouse_pixels_enable();
  ctui_focus_enable();

  if (!ui->hostwin) {
    ctui_kitty_keys_enable();
  }

  else {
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
  int piece_count = 0;

  for (int i = 0; i < ui->mux.tab_count; i++) {
    CTUI_WM_TERM_PANE *panes[TERM_MAX_PLACES];
    int count = ctui_wm_term_mux_panes(ui->mux.tabs[i], panes, TERM_MAX_PLACES);

    for (int j = 0;
         j < count && j < TERM_MAX_PLACES && piece_count < TERM_MAX_PLACES;
         j++) {
      pids[piece_count++] = ((TERM_PANE *)panes[j]->data)->pid;
    }
  }

  ctui_wm_term_mux_free(&ui->mux);
  ctui_wm_mux_free(&ui->strip.mux);
  term_drop_free(ui);

  for (int i = 0; i < piece_count; i++) {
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
