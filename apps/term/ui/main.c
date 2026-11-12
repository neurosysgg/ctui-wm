/* ctui-term: a terminal of our own (notes/terminal.md t1) -- one pane, a
 * program on a pty, emulated by libghostty-vt (apps/term/vt.h), drawn as
 * ctui cells: `-w` a window on the desktop's ctui-host (app/hostwin.h:
 * its Vulkan, no device of ours), else inside the terminal it's started
 * from (the harness's, a check against kitty). */

#define _GNU_SOURCE

#include "app/hostwin.h"
#include "base/kittyconf.h"
#include "ctui.h"
#include "pty.h"
#include "vt.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define TERM_SCROLLBACK 10000

typedef struct {
  CTUI_APP app;
  CTUI_SCREEN *screen;
  CTUI_WIDGET pane_w;
  CTUI_WM_TERM_VT *vt;
  CTUI_IO_WATCH *watch;
  CTUI_WM_HOSTWIN *hostwin;
  int fd;
  pid_t pid;
  int rows, cols;
  int status;
} TERM_UI;

static TERM_UI term_ui; /* the app's one state object: the hooks' context */

static void pane_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TERM_UI *ui = self->widget_data;
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
  if (ui->vt && (comp->rows != ui->rows || comp->cols != ui->cols)) {
    int cw = 0, ch = 0;
    ctui_cell_px(&cw, &ch);
    ui->rows = comp->rows;
    ui->cols = comp->cols;
    ctui_wm_term_vt_resize(ui->vt, ui->rows, ui->cols, cw, ch);
    ctui_wm_term_pty_resize(ui->fd, ui->rows, ui->cols, cw, ch);
  }
}

static void pane_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TERM_UI *ui = self->widget_data;
  int changed, crow, ccol;
  const CTUI_CELL *g = ctui_wm_term_vt_cells(ui->vt, &changed, &crow, &ccol);
  int rows = ui->rows < self->h ? ui->rows : self->h;
  int cols = ui->cols < self->w ? ui->cols : self->w;
  for (int y = 0; y < rows; y++) {
    const CTUI_CELL *row = g + (size_t)y * (size_t)ui->cols;
    for (int x = 0; x < cols; x++) {
      if (row[x].ch == CTUI_CELL_CONT) {
        continue;
      }
      CTUI_CELL c = row[x];
      if (y == crow && x == ccol) {
        /* the cursor: a block in the cell's colours swapped */
        CTUI_CELL inv = c;
        inv.color_mode = CTUI_COLOR_MODE_BASIC;
        inv.fg = CTUI_COLOR_BLACK;
        inv.bg = CTUI_COLOR_WHITE;
        if (c.color_mode == CTUI_COLOR_MODE_RGB) {
          inv.color_mode = CTUI_COLOR_MODE_RGB;
          inv.fg_r = c.bg_r, inv.fg_g = c.bg_g, inv.fg_b = c.bg_b;
          inv.bg_r = c.fg_r, inv.bg_g = c.fg_g, inv.bg_b = c.fg_b;
        }
        c = inv;
      }
      ctui_widget_putc_cell(self, comp, y, x, c.ch, &c);
    }
  }
}

static void send(TERM_UI *ui, const char *b, size_t n) {
  if (n && ctui_wm_term_pty_write(ui->fd, b, n) < (long)n) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - the pty took %zu bytes short\n", n);
  }
}

static void on_reply(void *ctx, const void *data, size_t n) {
  send(ctx, data, n);
}

static void on_title(void *ctx, const char *title) {
  TERM_UI *ui = ctx;
  if (ui->hostwin) {
    ctui_wm_hostwin_title(ui->hostwin, title);
  }
}

static int on_pty(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  (void)ev;
  char buf[65536];
  int got = 0;
  for (int i = 0; i < 16; i++) {
    ssize_t n = read(ui->fd, buf, sizeof buf);
    if (n > 0) {
      ctui_wm_term_vt_feed(ui->vt, buf, (size_t)n);
      got = 1;
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
      break;
    }
    /* EOF / EIO: the program and everything on its pty are gone */
    ctui_logf(E_INF, "[CTUI_WM:TERM] - the program ended\n");
    ctui_io_unwatch(ui->watch);
    ui->watch = NULL;
    ctui_app_quit();
    break;
  }
  return got;
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  char out[128];
  size_t n =
      ctui_wm_term_vt_key(ui->vt, ev->event_data,
                          ev->type == CTUI_KEYRELEASE_EVENT, out, sizeof out);
  send(ui, out, n);
  return n > 0;
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int cw = 0, ch = 0, scrolled = 0;
  ctui_cell_px(&cw, &ch);
  char out[64];
  size_t n =
      ctui_wm_term_vt_mouse(ui->vt, m, m->row - self->y, m->col - self->x,
                            m->px, m->py, cw, ch, &scrolled, out, sizeof out);
  send(ui, out, n);
  return scrolled;
}

static void usage(void) {
  fputs("usage: ctui-term [-w] [-e PROGRAM [ARGS...]]\n"
        "  -w  a window on the desktop's ctui-host, else in this terminal\n"
        "  -e  the program to run (default: $SHELL)\n",
        stderr);
}

int main(int argc, char **argv) {
  TERM_UI *ui = &term_ui;
  int window = 0;
  char *shell[] = {getenv("SHELL") ? getenv("SHELL") : "/bin/sh", NULL};
  char **prog = shell;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-w") == 0) {
      window = 1;
    } else if (strcmp(argv[i], "-e") == 0 && i + 1 < argc) {
      prog = argv + i + 1;
      break;
    } else {
      usage();
      return 2;
    }
  }

  int rows = 24, cols = 80;
  char why[256] = "";
  if (window) {
    ctui_log_init(E_WRN | E_ERR);
    ui->hostwin = ctui_wm_hostwin_open("Terminal", "ctui-term", 1200, 760,
                                       &rows, &cols, why, sizeof why);
    if (!ui->hostwin) {
      fprintf(stderr, "ctui-term: no window: %s\n", why);
      return 1;
    }
  } else {
    CTUI_GFX_MODE gfx = CTUI_GFX_TRUECOLOR;
    if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
      fprintf(stderr, "ctui-term: can't set up the terminal\n");
      return 1;
    }
    ctui_get_termsize(&rows, &cols);
  }

  uint32_t pal[CTUI_WM_KITTY_COLOURS];
  int have_pal = ctui_wm_kitty_palette(pal) == 0;
  CTUI_WM_TERM_VT_HOOKS hooks = {on_reply, on_title, ui};
  int cw = 0, ch = 0;
  ctui_cell_px(&cw, &ch);
  ui->vt = ctui_wm_term_vt_new(rows, cols, TERM_SCROLLBACK,
                               have_pal ? pal : NULL, &hooks);
  ui->rows = rows;
  ui->cols = cols;
  ui->fd = ui->vt ? ctui_wm_term_pty_spawn(prog, NULL, NULL, rows, cols, cw, ch,
                                           &ui->pid)
                  : -1;
  if (ui->fd < 0) {
    ctui_wm_hostwin_close(ui->hostwin);
    ctui_shutdown();
    ctui_wm_term_vt_free(ui->vt);
    fprintf(stderr, "ctui-term: can't start %s\n", prog[0]);
    return 1;
  }
  ctui_wm_term_vt_resize(ui->vt, rows, cols, cw, ch);

  ui->screen = ctui_screen_create(rows, cols);
  ui->pane_w = ctui_widget_make(0, 0, 0, 0, ui, pane_render, pane_layout);
  CTUI_WIDGET *widgets[] = {&ui->pane_w};
  if (ctui_app_init(&ui->app, widgets, 1, rows, cols) != 0) {
    fprintf(stderr, "ctui-term: can't set up the app\n");
    return 1;
  }
  ui->app.quit_on_esc = 0;
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->pane_w, on_key);
  ctui_event_register("input", CTUI_KEYRELEASE_EVENT, &ui->pane_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->pane_w, on_mouse);
  ui->watch = ctui_io_watch(ui->fd, CTUI_IO_READ, &ui->pane_w, on_pty);
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  if (!ui->hostwin) {
    ctui_kitty_keys_enable();
  } else {
    ctui_wm_hostwin_attach(ui->hostwin, ui->screen);
  }
  ctui_app_run(&ui->app, ui->screen, 0);

  if (ui->watch) {
    ctui_io_unwatch(ui->watch);
  }
  close(ui->fd);
  kill(ui->pid, SIGHUP);
  waitpid(ui->pid, &ui->status, 0);
  ctui_app_free(&ui->app);
  ctui_wm_hostwin_close(ui->hostwin);
  ctui_screen_free(ui->screen);
  ctui_shutdown();
  ctui_wm_term_vt_free(ui->vt);
  return WIFEXITED(ui->status) ? WEXITSTATUS(ui->status) : 0;
}
