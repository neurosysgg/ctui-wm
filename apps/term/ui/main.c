/* ctui-term: a terminal of our own (notes/terminal.md t1) -- one pane, a
 * program on a pty, emulated by libghostty-vt (apps/term/vt.h), drawn as
 * ctui cells: `-w` a window on the desktop's ctui-host (app/hostwin.h:
 * its Vulkan, no device of ours), else inside the terminal it's started
 * from (the harness's, a check against kitty).
 *
 * Its own keys, ahead of the program's: ctrl+shift+c copies the
 * selection, ctrl+shift+v pastes, ctrl+shift+f finds (Enter / Down the
 * next match, shift+Enter / Up the one before, Esc closes), shift+PgUp /
 * PgDn / Home / End scroll the history. The left button selects (shift
 * with it while the program takes the mouse). */
#define _GNU_SOURCE

#include "app/hostwin.h"
#include "base/kittyconf.h"
#include "compositor/wlsel.h"
#include "ctui.h"
#include "pty.h"
#include "vt.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define TERM_SCROLLBACK 10000
#define TERM_PASTE_MS 500
#define TERM_TICK_MS 100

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
  int selecting;       /* the left button down on the text */
  const char *pointer; /* the shape last asked for */
  /* the find bar: open, its needle, where it is */
  int finding;
  char needle[256];
  int found; /* the search's answer: -1 none */
  size_t index, total;
} TERM_UI;

static TERM_UI term_ui; /* the app's one state object: the hooks' context */

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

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

static void find_bar(TERM_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_CELL st;
  memset(&st, 0, sizeof st);
  paint(&st, 0xd0d0d0);
  int y = self->h - 1;
  for (int x = 0; x < self->w; x++) {
    ctui_widget_putc_cell(self, comp, y, x, ' ', &st);
  }
  char line[400];
  if (ui->found < 0) {
    snprintf(line, sizeof line, " Find: %s\xe2\x96\x8f  %s", ui->needle,
             ui->needle[0] ? "no matches" : "");
  } else {
    snprintf(line, sizeof line, " Find: %s\xe2\x96\x8f  %zu of %zu", ui->needle,
             ui->index + 1, ui->total);
  }
  ctui_widget_puts_cut_cell(self, comp, y, 0, line, self->w, &st);
}

static void pane_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TERM_UI *ui = self->widget_data;
  int changed, crow, ccol;
  const CTUI_CELL *g = ctui_wm_term_vt_cells(ui->vt, &changed, &crow, &ccol);
  const unsigned char *marks = ctui_wm_term_vt_marks(ui->vt);
  int rows = ui->rows < self->h ? ui->rows : self->h;
  int cols = ui->cols < self->w ? ui->cols : self->w;
  for (int y = 0; y < rows; y++) {
    size_t at = (size_t)y * (size_t)ui->cols;
    for (int x = 0; x < cols; x++) {
      if (g[at + (size_t)x].ch == CTUI_CELL_CONT) {
        continue;
      }
      CTUI_CELL c = g[at + (size_t)x];
      switch (marks[at + (size_t)x]) {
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
      if (y == crow && x == ccol) {
        swap_colours(&c); /* the cursor: a block */
      }
      ctui_widget_putc_cell(self, comp, y, x, c.ch, &c);
    }
  }
  if (ui->finding) {
    find_bar(ui, self, comp);
  }
  const char *p = ctui_wm_term_vt_pointer(ui->vt);
  if (p != ui->pointer) {
    ui->pointer = p;
    ctui_pointer_shape(p);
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

/* a held frame's time up with nothing more coming: draw it anyway */
static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  (void)ev;
  int changed, crow, ccol;
  ctui_wm_term_vt_cells(ui->vt, &changed, &crow, &ccol);
  return changed;
}

/* --- the clipboard --- */

static void copy(TERM_UI *ui) {
  size_t n = 0;
  char *text = ctui_wm_term_vt_selection(ui->vt, &n);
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

static void paste(TERM_UI *ui) {
  static const char *const want[] = {"text/plain;charset=utf-8", "text/plain",
                                     "UTF8_STRING", "TEXT"};
  char *data = NULL, *out = NULL;
  size_t len = 0;
  int which = 0;
  if (ctui_wm_wlsel_get(want, 4, TERM_PASTE_MS, &data, &len, &which) != 0) {
    return;
  }
  size_t n = ctui_wm_term_vt_paste(ui->vt, data, len, &out);
  send(ui, out, n);
  free(out);
  free(data);
}

/* --- keys --- */

static void find_run(TERM_UI *ui, int dir) {
  ui->found =
      ctui_wm_term_vt_search(ui->vt, ui->needle, dir, &ui->index, &ui->total);
}

static int find_key(TERM_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *k) {
  size_t n = strlen(ui->needle);
  switch (k->type) {
  case CTUI_KEY_ESC:
    ui->finding = 0;
    ctui_wm_term_vt_search_end(ui->vt);
    return 1;
  case CTUI_KEY_ENTER:
    find_run(ui, (k->mods & CTUI_MOD_SHIFT) ? -1 : 1);
    return 1;
  case CTUI_KEY_DOWN:
    find_run(ui, 1);
    return 1;
  case CTUI_KEY_UP:
    find_run(ui, -1);
    return 1;
  case CTUI_KEY_CHAR:
    if (k->ch == 0x7f || k->ch == 0x08) {
      while (n > 0 && (ui->needle[n - 1] & 0xc0) == 0x80) {
        n--;
      }
      ui->needle[n ? n - 1 : 0] = '\0';
    } else if (k->ch >= 0x20 && n + 5 < sizeof ui->needle) {
      n += (size_t)ctui_utf8_encode(k->ch, ui->needle + n);
      ui->needle[n] = '\0';
    } else {
      return 0;
    }
    find_run(ui, 0);
    return 1;
  default:
    return 0;
  }
}

/* ctui-term's own keys: 1 when one was */
static int own_key(TERM_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *k) {
  int shift = (k->mods & CTUI_MOD_SHIFT) != 0;
  if (k->type == CTUI_KEY_CHAR && shift && !(k->mods & CTUI_MOD_ALT)) {
    /* ctrl+shift+letter: its control byte with shift (ctui's way) */
    switch (k->ch) {
    case 0x03:
      copy(ui);
      return 1;
    case 0x16:
      paste(ui);
      return 1;
    case 0x06:
      ui->finding = 1;
      find_run(ui, 0);
      return 1;
    default:
      break;
    }
  }
  if (shift && !(k->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    int page = ui->rows > 2 ? ui->rows - 1 : 1;
    switch (k->type) {
    case CTUI_KEY_PGUP:
      ctui_wm_term_vt_scroll(ui->vt, -page);
      return 1;
    case CTUI_KEY_PGDN:
      ctui_wm_term_vt_scroll(ui->vt, page);
      return 1;
    case CTUI_KEY_HOME:
      ctui_wm_term_vt_scroll(ui->vt, -0x7fffffff);
      return 1;
    case CTUI_KEY_END:
      ctui_wm_term_vt_scroll(ui->vt, 0x7fffffff);
      return 1;
    default:
      break;
    }
  }
  return ui->finding && find_key(ui, k);
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *k = ev->event_data;
  int release = ev->type == CTUI_KEYRELEASE_EVENT;
  if (!release && own_key(ui, k)) {
    return 1;
  }
  char out[128];
  size_t n = ctui_wm_term_vt_key(ui->vt, k, release, out, sizeof out);
  send(ui, out, n);
  return n > 0;
}

/* --- the mouse --- */

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int cw = 0, ch = 0, scrolled = 0;
  ctui_cell_px(&cw, &ch);
  int row = m->row - self->y, col = m->col - self->x;
  int left = m->button == 0;
  if (!ui->selecting &&
      !(left && m->action == CTUI_MOUSE_PRESS && (m->mods & CTUI_MOD_SHIFT))) {
    /* the program's, while it tracks the mouse (shift takes the button
     * back for a selection); else the wheel scrolls the history */
    char out[64];
    size_t n = ctui_wm_term_vt_mouse(ui->vt, m, row, col, m->px, m->py, cw, ch,
                                     &scrolled, out, sizeof out);
    if (n || scrolled) {
      send(ui, out, n);
      return scrolled;
    }
    if (!left || m->action != CTUI_MOUSE_PRESS) {
      return 0;
    }
  }
  if (m->action == CTUI_MOUSE_PRESS && left) {
    ui->selecting = 1;
    ctui_wm_term_vt_select(ui->vt, CTUI_WM_TERM_SEL_PRESS, row, col, m->px,
                           m->py, cw, ch, now_ns());
  } else if (m->action == CTUI_MOUSE_MOTION && ui->selecting) {
    ctui_wm_term_vt_select(ui->vt, CTUI_WM_TERM_SEL_DRAG, row, col, m->px,
                           m->py, cw, ch, now_ns());
  } else if (m->action == CTUI_MOUSE_RELEASE && ui->selecting) {
    ui->selecting = 0;
    ctui_wm_term_vt_select(ui->vt, CTUI_WM_TERM_SEL_RELEASE, row, col, m->px,
                           m->py, cw, ch, now_ns());
  } else {
    return 0;
  }
  return 1;
}

static int on_focus(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_FOCUS_EVENT_DATA *f = ev->event_data;
  char out[8];
  size_t n = ctui_wm_term_vt_focus(ui->vt, f->focused, out, sizeof out);
  send(ui, out, n);
  return 0;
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
  ui->found = -1;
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
  ctui_event_register("input", CTUI_FOCUS_EVENT, &ui->pane_w, on_focus);
  ui->watch = ctui_io_watch(ui->fd, CTUI_IO_READ, &ui->pane_w, on_pty);
  ctui_timer_register(TERM_TICK_MS, &ui->pane_w, on_tick);
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  ctui_mouse_pixels_enable();
  ctui_focus_enable();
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
