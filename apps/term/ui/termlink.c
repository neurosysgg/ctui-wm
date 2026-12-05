/* ctui apps in ctui-term's panes over ctui's link (notes/terminal.md t4):
 * a socket of ours ($CTUI_TERM_LINK) an app on a pane's pty connects to
 * (appshell's ctui_wm_appshell_start()); the pane its controlling
 * terminal is, if it's that terminal's foreground job. The pane then
 * shows the app's cells instead of its terminal's, its input goes to the
 * app as events, its pictures go on to the host (ids of ours, the pane's
 * place added), its OSCs (drag and drop, the clipboard) are taken as
 * they would be from the pty. The pty only carries the app's stdio. An app
 * stepping aside (an editor run on the pty) shows the terminal again;
 * one started while another's aside goes on top of it. Sockets,
 * SO_PEERCRED, /proc: Linux. */
#define _GNU_SOURCE

#include "term_ui.h"

#include "link/hostwin.h"
#include "link/link.h"
#include "termdnd.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/un.h>
#include <termios.h>
#include <unistd.h>

/* our ids for the apps' pictures: 24 bits (a placeholder cell's fg) from
 * here, clear of ctui-term's own (the look's slots count from 1) */
#define LINK_ID_FIRST 0x400000u
#define LINK_ID_LAST 0xFFFFFFu

typedef struct {
  unsigned app, ours;
  CTUI_GFX_KITTY_IMAGE *img; /* image_begin()'s, while it paints */
} IDMAP;

struct TERM_LINKED {
  TERM_PANE *tp;
  struct TERM_LINKED *below; /* the one it started over (aside), NULL */
  CTUI_LINK_HOST *h;
  CTUI_IO_WATCH *watch;
  CTUI_CELL *cells; /* its last frame, its layers' spills after its grid */
  int rows, cols;
  CTUI_LAYER layer[CTUI_LAYERS];
  int aside; /* stepped aside: the pane shows its terminal */
  /* its pictures on the host: placed (shown), at that cell of the window
   * (0-based), the frame it was last drawn in */
  int shown, row0, col0;
  unsigned frame;
  int dirty;   /* a frame or a step since the pane was drawn */
  char *title; /* the pane's before it (given back when it goes) */
  IDMAP *ids;
  int nids, capids;
  char pointer[32]; /* the link's CTUI_LINK_POINTER_MAX */
};

static unsigned g_next_id = LINK_ID_FIRST;

/* --- ids --- */

static IDMAP *id_find(TERM_LINKED *tl, unsigned app) {
  for (int i = 0; i < tl->nids; i++) {
    if (tl->ids[i].app == app) {
      return &tl->ids[i];
    }
  }
  return NULL;
}

static unsigned id_of(TERM_LINKED *tl, unsigned app) {
  if (!app) {
    return 0;
  }
  IDMAP *m = id_find(tl, app);
  if (m) {
    return m->ours;
  }
  if (tl->nids == tl->capids) {
    int cap = tl->capids ? tl->capids * 2 : 32;
    IDMAP *n = realloc(tl->ids, (size_t)cap * sizeof *n);
    if (!n) {
      return 0;
    }
    tl->ids = n;
    tl->capids = cap;
  }
  unsigned ours = g_next_id++;
  if (g_next_id > LINK_ID_LAST) {
    g_next_id = LINK_ID_FIRST;
  }
  tl->ids[tl->nids++] = (IDMAP){.app = app, .ours = ours};
  return ours;
}

/* the app's pictures off the host (their ids kept: a reset sends them
 * again) */
static void pics_hide(TERM_LINKED *tl) {
  for (int i = 0; i < tl->nids; i++) {
    ctui_gfx_kitty_image_free(tl->ids[i].img);
    tl->ids[i].img = NULL;
    ctui_gfx_kitty_delete(tl->ids[i].ours);
  }
  tl->shown = 0;
}

/* --- the app's calls --- */

static int t_frame(void *ctx, const CTUI_SCREEN *s) {
  TERM_LINKED *tl = ctx;
  size_t n = ctui_screen_ncells(s);
  if (s->rows != tl->rows || s->cols != tl->cols || !tl->cells) {
    CTUI_CELL *c = realloc(tl->cells, (n ? n : 1) * sizeof *c);
    if (!c) {
      return -1;
    }
    tl->cells = c;
    tl->rows = s->rows;
    tl->cols = s->cols;
  }
  memcpy(tl->cells, s->cells, n * sizeof *tl->cells);
  memcpy(tl->layer, s->layer, sizeof tl->layer);
  tl->dirty = 1;
  return 0;
}

static const CTUI_SCREEN_SINK T_SINK = {.frame = t_frame};

/* a placement's cell: the app's (1-based, its grid's) at the pane's place;
 * -1 while it isn't shown (dropped: a reset brings it back) */
static int at(const TERM_LINKED *tl, int *row, int *col) {
  if (!tl->shown || tl->aside) {
    return -1;
  }
  *row += tl->row0;
  *col += tl->col0;
  return 0;
}

static void g_display(void *ctx, int row, int col, int cc, int cr,
                      const unsigned char *rgba, int w, int h, unsigned id,
                      int z) {
  TERM_LINKED *tl = ctx;
  if (at(tl, &row, &col) == 0) {
    ctui_gfx_kitty_display(row, col, cc, cr, rgba, w, h, id_of(tl, id), z);
  }
}

static unsigned char *g_begin(void *ctx, unsigned id, int w, int h, int keep) {
  TERM_LINKED *tl = ctx;
  unsigned ours = id_of(tl, id);
  IDMAP *m = id_find(tl, id);
  if (!ours || !m) {
    return NULL;
  }
  if (!m->img) {
    m->img = ctui_gfx_kitty_image_new(ours);
  }
  return m->img ? ctui_gfx_kitty_image_begin(m->img, w, h, keep) : NULL;
}

static void g_commit(void *ctx, unsigned id, int row, int col, int cc, int cr,
                     int z) {
  TERM_LINKED *tl = ctx;
  IDMAP *m = id_find(tl, id);
  /* no cells: held, nowhere on the screen (its puts place it) */
  if (m && m->img && ((cc == 0 && cr == 0) || at(tl, &row, &col) == 0)) {
    ctui_gfx_kitty_image_commit(m->img, row, col, cc, cr, z);
  }
}

static void g_free(void *ctx, unsigned id) {
  TERM_LINKED *tl = ctx;
  IDMAP *m = id_find(tl, id);
  if (m) {
    ctui_gfx_kitty_image_free(m->img);
    m->img = NULL;
  }
}

static void g_delete(void *ctx, unsigned id) {
  TERM_LINKED *tl = ctx;
  IDMAP *m = id_find(tl, id);
  if (m) {
    ctui_gfx_kitty_image_free(m->img);
    ctui_gfx_kitty_delete(m->ours);
    *m = tl->ids[--tl->nids];
  }
}

static void g_file(void *ctx, unsigned id, const char *path, int cols,
                   int rows) {
  ctui_gfx_kitty_place_file(id_of(ctx, id), path, cols, rows);
}

static void g_rgba(void *ctx, unsigned id, const unsigned char *rgba, int w,
                   int h, int cols, int rows) {
  ctui_gfx_place_rgba(id_of(ctx, id), rgba, w, h, cols, rows);
}

static void g_px(void *ctx, int row, int col, int cc, int cr, int x, int y,
                 int w, int h, const unsigned char *rgba, int width, int height,
                 unsigned id, int z) {
  TERM_LINKED *tl = ctx;
  if (at(tl, &row, &col) == 0) {
    ctui_gfx_display_px(row, col, cc, cr, x, y, w, h, rgba, width, height,
                        id_of(tl, id), z);
  }
}

static void g_wipe(void *ctx, unsigned id, unsigned left, unsigned marker,
                   double x, double px_per_s, double x_end) {
  TERM_LINKED *tl = ctx;
  ctui_gfx_wipe(id_of(tl, id), left ? id_of(tl, left) : 0,
                marker ? id_of(tl, marker) : 0, x, px_per_s, x_end);
}

static void g_put(void *ctx, unsigned id, unsigned pid, int row, int col,
                  int cols, int rows, int z) {
  TERM_LINKED *tl = ctx;
  if (at(tl, &row, &col) == 0) {
    ctui_gfx_kitty_put(id_of(tl, id), pid, row, col, cols, rows, z);
  }
}

/* a pane's cropped put, on to ours (offered the pane while ours crops:
 * CROP_CAN goes out at its HELLO and every reset); ours stopped since: the
 * whole image, squeezed, rather than nothing */
static void g_put_src(void *ctx, unsigned id, unsigned pid, int row, int col,
                      int cols, int rows, int z, int sx, int sy, int sw,
                      int sh) {
  TERM_LINKED *tl = ctx;
  if (at(tl, &row, &col) == 0 &&
      ctui_gfx_kitty_put_src(id_of(tl, id), pid, row, col, cols, rows, z, sx,
                             sy, sw, sh) != 0) {
    ctui_gfx_kitty_put(id_of(tl, id), pid, row, col, cols, rows, z);
  }
}

static int g_put_src_ok(void *ctx) {
  (void)ctx;
  return ctui_gfx_kitty_put_src_ok();
}

static void g_unput(void *ctx, unsigned id, unsigned pid) {
  TERM_LINKED *tl = ctx;
  IDMAP *m = id_find(tl, id);
  if (m) {
    ctui_gfx_kitty_unput(m->ours, pid);
  }
}

static void g_flush(void *ctx) { (void)ctx; }

static const CTUI_GFX_SINK T_GFX = {.display = g_display,
                                    .image_begin = g_begin,
                                    .image_commit = g_commit,
                                    .image_free = g_free,
                                    .delete = g_delete,
                                    .place_file = g_file,
                                    .place_rgba = g_rgba,
                                    .display_px = g_px,
                                    .wipe = g_wipe,
                                    .put = g_put,
                                    .unput = g_unput,
                                    .flush = g_flush,
                                    .put_src = g_put_src,
                                    .put_src_ok = g_put_src_ok};

static void t_pointer(void *ctx, const char *name) {
  TERM_LINKED *tl = ctx;
  snprintf(tl->pointer, sizeof tl->pointer, "%s", name);
  tl->dirty = 1;
}

/* the app's own: its title, stepping aside and back */
static void t_app(void *ctx, const void *msg, size_t n) {
  TERM_LINKED *tl = ctx;
  char line[300];
  snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line ? n : 0),
           (const char *)msg);
  if (strncmp(line, "title=", 6) == 0) {
    term_ui_pane_title(tl->tp, line + 6);
  } else if (strcmp(line, "term=aside") == 0 && !tl->aside) {
    pics_hide(tl);
    tl->aside = 1;
  } else if (strcmp(line, "term=back") == 0 && tl->aside) {
    tl->aside = 0; /* drawn next: a reset brings its pictures */
  }
  tl->dirty = 1;
}

static int b64_value(char c) {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  return c == '+' ? 62 : c == '/' ? 63 : -1;
}

/* its OSCs, as the pty's would be taken: kitty's drag and drop, OSC 52's
 * copy (a read refused, as the terminal's) */
static void t_osc(void *ctx, int code, const char *text, size_t n) {
  TERM_LINKED *tl = ctx;
  TERM_UI *ui = tl->tp->ui;
  if (code == 72 && ui->dnd) {
    ctui_wm_term_dnd_code(ui->dnd, tl->tp->id, text, n);
    return;
  }
  const char *semi = code == 52 ? memchr(text, ';', n) : NULL;
  if (!semi || (semi[1] == '?' && semi + 2 == text + n)) {
    return;
  }
  const char *b = semi + 1;
  size_t bn = n - (size_t)(b - text);
  char *out = malloc(bn / 4 * 3 + 4);
  size_t o = 0;
  unsigned acc = 0;
  int bits = 0;
  for (size_t i = 0; out && i < bn; i++) {
    int v = b64_value(b[i]);
    if (v < 0) {
      continue;
    }
    acc = acc << 6 | (unsigned)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out[o++] = (char)(acc >> bits & 0xff);
    }
  }
  if (out) {
    term_ui_clip_text(ui, out, o);
  }
  free(out);
}

/* --- the link's life --- */

static void linked_free(TERM_LINKED *tl) {
  if (tl->title) {
    term_ui_pane_title(tl->tp, tl->title);
    free(tl->title);
  }
  pics_hide(tl);
  if (tl->watch) {
    ctui_io_unwatch(tl->watch);
  }
  ctui_link_host_free(tl->h);
  free(tl->cells);
  free(tl->ids);
  free(tl);
}

/* the top one gone: the one below it on top again */
static void linked_pop(TERM_PANE *tp) {
  TERM_LINKED *tl = tp->linked;
  if (!tl) {
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:TERM] - pane %d's linked app gone\n", tp->id);
  tp->linked = tl->below;
  linked_free(tl);
}

/* the grid at the pane's size, its pictures asked for again; the host
 * said it does drag and drop (so its OSCs may come) */
static void tell_grid(TERM_LINKED *tl, int reset) {
  int cw = 0, ch = 0;
  ctui_cell_px(&cw, &ch);
  if (reset) {
    ctui_link_host_reset(tl->h);
  }
  /* before the grid: an app starting takes it while it waits for that */
  CTUI_LINK_DND can = {.kind = CTUI_LINK_DND_CAN};
  ctui_link_host_dnd(tl->h, &can, NULL, -1);
  ctui_link_host_grid(tl->h, tl->tp->rows, tl->tp->cols, cw, ch);
}

static int on_link(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_IO_EVENT_DATA *io = ev->event_data;
  /* which one: a pane's top, or one below it (still drawing while aside) */
  for (int t = 0; t < ui->mux.tab_count; t++) {
    CTUI_WM_TERM_PANE *ps[TERM_MAX_PLACES];
    int n = ctui_wm_term_mux_panes(ui->mux.tabs[t], ps, TERM_MAX_PLACES);
    for (int i = 0; i < n && i < TERM_MAX_PLACES; i++) {
      TERM_PANE *tp = ps[i]->data;
      for (TERM_LINKED **pl = tp ? &tp->linked : NULL; pl && *pl;
           pl = &(*pl)->below) {
        TERM_LINKED *tl = *pl;
        if (ctui_link_host_fd(tl->h) != io->fd) {
          continue;
        }
        if (ctui_link_host_read(tl->h) != 0) {
          *pl = tl->below;
          ctui_logf(E_INF, "[CTUI_WM:TERM] - pane %d's linked app gone\n",
                    tp->id);
          linked_free(tl);
          return 1;
        }
        int d = tl->dirty;
        tl->dirty = 0;
        return d && tp->linked == tl;
      }
    }
  }
  return 0;
}

/* the pane whose terminal pid's controlling one is, pid its foreground
 * job's: NULL for none */
static TERM_PANE *pane_of_pid(TERM_UI *ui, pid_t pid) {
  char path[64], buf[1024];
  snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
  FILE *f = fopen(path, "re");
  size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
  if (f) {
    fclose(f);
  }
  buf[n] = '\0';
  /* past the comm's closing paren: state ppid pgrp session tty_nr */
  const char *p = strrchr(buf, ')');
  char state;
  int ppid, pgrp, session, tty;
  if (!p || sscanf(p + 1, " %c %d %d %d %d", &state, &ppid, &pgrp, &session,
                   &tty) != 5) {
    return NULL;
  }
  dev_t dev =
      makedev(((unsigned)tty >> 8) & 0xfff,
              ((unsigned)tty & 0xff) | (((unsigned)tty >> 12) & 0xfff00));
  for (int t = 0; t < ui->mux.tab_count; t++) {
    CTUI_WM_TERM_PANE *ps[TERM_MAX_PLACES];
    int np = ctui_wm_term_mux_panes(ui->mux.tabs[t], ps, TERM_MAX_PLACES);
    for (int i = 0; i < np && i < TERM_MAX_PLACES; i++) {
      TERM_PANE *tp = ps[i]->data;
      char slave[64];
      struct stat st;
      if (tp && tp->fd >= 0 && ptsname_r(tp->fd, slave, sizeof slave) == 0 &&
          stat(slave, &st) == 0 && st.st_rdev == dev &&
          tcgetpgrp(tp->fd) == pgrp) {
        return tp;
      }
    }
  }
  return NULL;
}

static int on_accept(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  (void)ev;
  int fd = accept4(ui->link_fd, NULL, NULL, SOCK_CLOEXEC);
  if (fd < 0) {
    return 0;
  }
  struct ucred cr;
  socklen_t len = sizeof cr;
  TERM_PANE *tp = getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cr, &len) == 0
                      ? pane_of_pid(ui, cr.pid)
                      : NULL;
  if (!tp) {
    ctui_logf(E_INF,
              "[CTUI_WM:TERM] - a link from %d: not a pane's "
              "foreground program, refused\n",
              (int)cr.pid);
    close(fd);
    return 0;
  }
  TERM_LINKED *tl = calloc(1, sizeof *tl);
  if (!tl) {
    close(fd);
    return 0;
  }
  tl->tp = tp;
  const char *was = term_ui_pane_title_of(tp);
  tl->title = was ? strdup(was) : NULL;
  CTUI_LINK_HOST_SINKS k = {.screen = &T_SINK,
                            .screen_ctx = tl,
                            .gfx = &T_GFX,
                            .gfx_ctx = tl,
                            .app = t_app,
                            .ctx = tl,
                            .pointer = t_pointer,
                            .osc = t_osc};
  tl->h = ctui_link_host_new(fd, &k);
  if (!tl->h) {
    free(tl);
    return 0;
  }
  tl->watch = ctui_io_watch(ctui_link_host_fd(tl->h), CTUI_IO_READ, &ui->grid_w,
                            on_link);
  tl->below = tp->linked;
  if (tl->below && !tl->below->aside) {
    pics_hide(tl->below); /* covered */
  }
  tp->linked = tl;
  tell_grid(tl, 0);
  ctui_logf(E_INF,
            "[CTUI_WM:TERM] - pane %d: an app (%d) over the link, "
            "%dx%d\n",
            tp->id, (int)cr.pid, tp->cols, tp->rows);
  return 1;
}

/* --- the screen's side --- */

/* an app's cell as ours: a picture's id (a placeholder's fg) ours for it */
static CTUI_CELL ours(TERM_LINKED *tl, CTUI_CELL c) {
  if (c.ch == CTUI_GFX_KITTY_PLACEHOLDER) {
    unsigned app = (unsigned)c.fg_r << 16 | (unsigned)c.fg_g << 8 | c.fg_b;
    IDMAP *m = id_find(tl, app);
    if (m) {
      c.fg_r = (unsigned char)(m->ours >> 16);
      c.fg_g = (unsigned char)(m->ours >> 8);
      c.fg_b = (unsigned char)m->ours;
    }
  }
  return c;
}

/* the app's scroll layers onto the window's screen at the pane's place
 * (row0, col0), the next free slots; one not all in the rows x cols shown
 * isn't (its rows whole, as in a terminal) */
static void layers_draw(TERM_LINKED *tl, CTUI_COMPOSITOR *comp, int row0,
                        int col0, int rows, int cols) {
  size_t spill0 = (size_t)tl->rows * (size_t)tl->cols;
  for (int i = 0; i < CTUI_LAYERS; i++) {
    const CTUI_LAYER *l = &tl->layer[i];
    if (!l->rows || l->row + l->rows > rows || l->col + l->cols > cols) {
      continue;
    }
    int slot = ctui_compositor_layer(comp, row0 + l->row, col0 + l->col,
                                     l->rows, l->cols);
    if (slot < 0) {
      continue;
    }
    const CTUI_CELL *sp =
        tl->cells + spill0 + (size_t)i * CTUI_SPILL(tl->rows, tl->cols);
    for (int j = 0; j <= l->cols; j++) {
      *ctui_compositor_layer_cell(comp, slot, l->rows, j) = ours(tl, sp[j]);
    }
    for (int j = 0; j < l->rows; j++) {
      *ctui_compositor_layer_cell(comp, slot, j, l->cols) =
          ours(tl, sp[l->cols + 1 + j]);
    }
    ctui_compositor_layer_offset(comp, slot, l->dx, l->dy);
  }
}

TERM_LINKED *term_link_shown(const TERM_PANE *tp) {
  return tp->linked && !tp->linked->aside ? tp->linked : NULL;
}

void term_link_draw(TERM_PANE *tp, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    CTUI_WM_TERM_RECT r) {
  TERM_LINKED *tl = tp->linked;
  int row0 = self->y + r.y, col0 = self->x + r.x;
  tl->frame = tp->ui->frame;
  if (!tl->shown || row0 != tl->row0 || col0 != tl->col0) {
    /* shown again, or moved: its pictures at the new place */
    if (tl->shown) {
      pics_hide(tl);
    }
    tl->row0 = row0;
    tl->col0 = col0;
    tl->shown = 1;
    tell_grid(tl, 1);
  }
  int rows = tl->rows < r.h ? tl->rows : r.h;
  int cols = tl->cols < r.w ? tl->cols : r.w;
  for (int y = 0; y < rows; y++) {
    for (int x = 0; x < cols; x++) {
      CTUI_CELL c =
          ours(tl, tl->cells[(size_t)y * (size_t)tl->cols + (size_t)x]);
      if (c.ch == CTUI_CELL_CONT) {
        continue;
      }
      ctui_widget_putc_cell(self, comp, r.y + y, r.x + x, c.ch, &c);
    }
  }
  layers_draw(tl, comp, row0, col0, rows, cols);
}

const char *term_link_pointer(const TERM_PANE *tp) {
  const TERM_LINKED *tl = term_link_shown(tp);
  return tl && tl->pointer[0] ? tl->pointer : tl ? "default" : NULL;
}

void term_link_frame_done(TERM_UI *ui) {
  for (int t = 0; t < ui->mux.tab_count; t++) {
    CTUI_WM_TERM_PANE *ps[TERM_MAX_PLACES];
    int n = ctui_wm_term_mux_panes(ui->mux.tabs[t], ps, TERM_MAX_PLACES);
    for (int i = 0; i < n && i < TERM_MAX_PLACES; i++) {
      TERM_PANE *tp = ps[i]->data;
      TERM_LINKED *tl = tp ? tp->linked : NULL;
      if (tl && tl->shown && tl->frame != ui->frame) {
        pics_hide(tl); /* another tab's */
      }
    }
  }
}

void term_link_resized(TERM_PANE *tp) {
  TERM_LINKED *tl = tp->linked;
  if (!tl) {
    return;
  }
  if (tl->shown) {
    pics_hide(tl); /* the next draw: a reset and the new grid */
  } else {
    tell_grid(tl, 0);
  }
}

int term_link_event(TERM_PANE *tp, const CTUI_EVENT *ev) {
  TERM_LINKED *tl = term_link_shown(tp);
  if (!tl) {
    return 0;
  }
  ctui_link_host_event(tl->h, ev);
  return 1;
}

int term_link_osc(TERM_PANE *tp, const char *b, size_t n) {
  TERM_LINKED *tl = term_link_shown(tp);
  /* a whole ESC ] 72 ; ... ESC \ (termdnd.c writes them so) */
  if (!tl || n < 7 || memcmp(b, "\x1b]72;", 5) != 0 || b[n - 2] != 0x1b ||
      b[n - 1] != '\\') {
    return 0;
  }
  ctui_link_host_osc(tl->h, 72, b + 5, n - 7);
  return 1;
}

void term_link_pane_gone(TERM_PANE *tp) {
  for (TERM_LINKED *tl = tp->linked; tl; tl = tl->below) {
    free(tl->title); /* the pane's going (the mux with it): no title back */
    tl->title = NULL;
  }
  while (tp->linked) {
    linked_pop(tp);
  }
}

/* --- the socket --- */

int term_link_open(TERM_UI *ui) {
  ui->link_fd = -1;
  const char *rt = getenv("XDG_RUNTIME_DIR");
  char path[sizeof((struct sockaddr_un *)0)->sun_path];
  if (rt && *rt) {
    snprintf(path, sizeof path, "%s/ctui-wm", rt);
    mkdir(path, 0700);
  }
  if (!rt || !*rt ||
      snprintf(path, sizeof path, "%s/ctui-wm/term-%d.link", rt,
               (int)getpid()) >= (int)sizeof path) {
    return -1;
  }
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  memcpy(a.sun_path, path, strlen(path) + 1);
  int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  unlink(path);
  if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) != 0 ||
      listen(fd, 8) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - no link socket at %s: %s\n", path,
              strerror(errno));
    if (fd >= 0) {
      close(fd);
    }
    return -1;
  }
  chmod(path, 0600);
  ui->link_fd = fd;
  ui->link_path = strdup(path);
  return 0;
}

void term_link_watch(TERM_UI *ui) {
  if (ui->link_fd >= 0) {
    ui->link_watch =
        ctui_io_watch(ui->link_fd, CTUI_IO_READ, &ui->grid_w, on_accept);
  }
}

void term_link_close(TERM_UI *ui) {
  if (ui->link_watch) {
    ctui_io_unwatch(ui->link_watch);
    ui->link_watch = NULL;
  }
  if (ui->link_fd >= 0) {
    close(ui->link_fd);
    ui->link_fd = -1;
  }
  if (ui->link_path) {
    unlink(ui->link_path);
    free(ui->link_path);
    ui->link_path = NULL;
  }
}
