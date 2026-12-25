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

static IDMAP *id_find(TERM_LINKED *linked, unsigned app) {
  for (int i = 0; i < linked->nids; i++) {
    if (linked->ids[i].app == app) {
      return &linked->ids[i];
    }
  }

  return NULL;
}

static unsigned id_of(TERM_LINKED *linked, unsigned app) {
  if (!app) {
    return 0;
  }

  IDMAP *idmap = id_find(linked, app);
  if (idmap) {
    return idmap->ours;
  }

  if (linked->nids == linked->capids) {
    int cap = linked->capids ? linked->capids * 2 : 32;
    IDMAP *grown = realloc(linked->ids, (size_t)cap * sizeof *grown);

    if (!grown) {
      return 0;
    }

    linked->ids = grown;
    linked->capids = cap;
  }

  unsigned ours = g_next_id++;
  if (g_next_id > LINK_ID_LAST) {
    g_next_id = LINK_ID_FIRST;
  }

  linked->ids[linked->nids++] = (IDMAP){.app = app, .ours = ours};
  return ours;
}

/* the app's pictures off the host (their ids kept: a reset sends them
 * again) */
static void pics_hide(TERM_LINKED *linked) {
  for (int i = 0; i < linked->nids; i++) {
    ctui_gfx_kitty_image_free(linked->ids[i].img);
    linked->ids[i].img = NULL;
    ctui_gfx_kitty_delete(linked->ids[i].ours);
  }

  linked->shown = 0;
}

/* --- the app's calls --- */

static int t_frame(void *ctx, const CTUI_SCREEN *screen) {
  TERM_LINKED *linked = ctx;
  size_t len = ctui_screen_ncells(screen);

  if (screen->rows != linked->rows || screen->cols != linked->cols ||
      !linked->cells) {
    CTUI_CELL *cell = realloc(linked->cells, (len ? len : 1) * sizeof *cell);
    if (!cell) {
      return -1;
    }

    linked->cells = cell;
    linked->rows = screen->rows;
    linked->cols = screen->cols;
  }

  memcpy(linked->cells, screen->cells, len * sizeof *linked->cells);
  memcpy(linked->layer, screen->layer, sizeof linked->layer);
  linked->dirty = 1;

  return 0;
}

static const CTUI_SCREEN_SINK T_SINK = {.frame = t_frame};

/* a placement's cell: the app's (1-based, its grid's) at the pane's place;
 * -1 while it isn't shown (dropped: a reset brings it back) */
static int at(const TERM_LINKED *linked, int *row, int *col) {
  if (!linked->shown || linked->aside) {
    return -1;
  }

  *row += linked->row0;
  *col += linked->col0;
  return 0;
}

static void g_display(void *ctx, int row, int col, int cc, int corner,
                      const unsigned char *rgba, int w, int h, unsigned id,
                      int z) {
  TERM_LINKED *linked = ctx;
  if (at(linked, &row, &col) == 0) {
    ctui_gfx_kitty_display(row, col, cc, corner, rgba, w, h, id_of(linked, id),
                           z);
  }
}

static unsigned char *g_begin(void *ctx, unsigned id, int w, int h, int keep) {
  TERM_LINKED *linked = ctx;
  unsigned ours = id_of(linked, id);
  IDMAP *idmap = id_find(linked, id);

  if (!ours || !idmap) {
    return NULL;
  }

  if (!idmap->img) {
    idmap->img = ctui_gfx_kitty_image_new(ours);
  }

  return idmap->img ? ctui_gfx_kitty_image_begin(idmap->img, w, h, keep) : NULL;
}

static void g_commit(void *ctx, unsigned id, int row, int col, int cc,
                     int corner, int z) {
  TERM_LINKED *linked = ctx;
  IDMAP *idmap = id_find(linked, id);

  /* no cells: held, nowhere on the screen (its puts place it) */
  if (idmap && idmap->img &&
      ((cc == 0 && corner == 0) || at(linked, &row, &col) == 0)) {
    ctui_gfx_kitty_image_commit(idmap->img, row, col, cc, corner, z);
  }
}

static void g_free(void *ctx, unsigned id) {
  TERM_LINKED *linked = ctx;
  IDMAP *idmap = id_find(linked, id);

  if (idmap) {
    ctui_gfx_kitty_image_free(idmap->img);
    idmap->img = NULL;
  }
}

static void g_delete(void *ctx, unsigned id) {
  TERM_LINKED *linked = ctx;
  IDMAP *idmap = id_find(linked, id);

  if (idmap) {
    ctui_gfx_kitty_image_free(idmap->img);
    ctui_gfx_kitty_delete(idmap->ours);
    *idmap = linked->ids[--linked->nids];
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

static void g_px(void *ctx, int row, int col, int cc, int corner, int x, int y,
                 int w, int h, const unsigned char *rgba, int width, int height,
                 unsigned id, int z) {
  TERM_LINKED *linked = ctx;
  if (at(linked, &row, &col) == 0) {
    ctui_gfx_display_px(row, col, cc, corner, x, y, w, h, rgba, width, height,
                        id_of(linked, id), z);
  }
}

static void g_wipe(void *ctx, unsigned id, unsigned left, unsigned marker,
                   double x, double px_per_s, double x_end) {
  TERM_LINKED *linked = ctx;
  ctui_gfx_wipe(id_of(linked, id), left ? id_of(linked, left) : 0,
                marker ? id_of(linked, marker) : 0, x, px_per_s, x_end);
}

static void g_put(void *ctx, unsigned id, unsigned pid, int row, int col,
                  int cols, int rows, int z) {
  TERM_LINKED *linked = ctx;
  if (at(linked, &row, &col) == 0) {
    ctui_gfx_kitty_put(id_of(linked, id), pid, row, col, cols, rows, z);
  }
}

/* a pane's cropped put, on to ours (offered the pane while ours crops:
 * CROP_CAN goes out at its HELLO and every reset); ours stopped since: the
 * whole image, squeezed, rather than nothing */
static void g_put_src(void *ctx, unsigned id, unsigned pid, int row, int col,
                      int cols, int rows, int z, int sx, int sy, int shown_w,
                      int shown_h) {
  TERM_LINKED *linked = ctx;
  if (at(linked, &row, &col) == 0 &&
      ctui_gfx_kitty_put_src(id_of(linked, id), pid, row, col, cols, rows, z,
                             sx, sy, shown_w, shown_h) != 0) {
    ctui_gfx_kitty_put(id_of(linked, id), pid, row, col, cols, rows, z);
  }
}

static int g_put_src_ok(void *ctx) {
  (void)ctx;
  return ctui_gfx_kitty_put_src_ok();
}

static void g_unput(void *ctx, unsigned id, unsigned pid) {
  TERM_LINKED *linked = ctx;
  IDMAP *idmap = id_find(linked, id);

  if (idmap) {
    ctui_gfx_kitty_unput(idmap->ours, pid);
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
  TERM_LINKED *linked = ctx;
  snprintf(linked->pointer, sizeof linked->pointer, "%s", name);
  linked->dirty = 1;
}

/* the app's own: its title, stepping aside and back */
static void t_app(void *ctx, const void *msg, size_t len) {
  TERM_LINKED *linked = ctx;
  char line[300];

  snprintf(line, sizeof line, "%.*s", (int)(len < sizeof line ? len : 0),
           (const char *)msg);
  if (strncmp(line, "title=", 6) == 0) {
    term_ui_pane_title(linked->tp, line + 6);
  }

  else if (strcmp(line, "term=aside") == 0 && !linked->aside) {
    pics_hide(linked);
    linked->aside = 1;
  }

  else if (strcmp(line, "term=back") == 0 && linked->aside) {
    linked->aside = 0; /* drawn next: a reset brings its pictures */
  }

  linked->dirty = 1;
}

static int b64_value(char ch) {
  if (ch >= 'A' && ch <= 'Z') {
    return ch - 'A';
  }

  if (ch >= 'a' && ch <= 'z') {
    return ch - 'a' + 26;
  }

  if (ch >= '0' && ch <= '9') {
    return ch - '0' + 52;
  }

  return ch == '+' ? 62 : ch == '/' ? 63 : -1;
}

/* its OSCs, as the pty's would be taken: kitty's drag and drop, OSC 52's
 * copy (a read refused, as the terminal's) */
static void t_osc(void *ctx, int code, const char *text, size_t len) {
  TERM_LINKED *linked = ctx;
  TERM_UI *ui = linked->tp->ui;

  if (code == 72 && ui->dnd) {
    ctui_wm_term_dnd_code(ui->dnd, linked->tp->id, text, len);
    return;
  }

  const char *semi = code == 52 ? memchr(text, ';', len) : NULL;
  if (!semi || (semi[1] == '?' && semi + 2 == text + len)) {
    return;
  }

  const char *buf = semi + 1;
  size_t body_len = len - (size_t)(buf - text);
  char *out = malloc(body_len / 4 * 3 + 4);
  size_t off = 0;
  unsigned acc = 0;
  int bits = 0;

  for (size_t i = 0; out && i < body_len; i++) {
    int value = b64_value(buf[i]);
    if (value < 0) {
      continue;
    }

    acc = acc << 6 | (unsigned)value;
    bits += 6;

    if (bits >= 8) {
      bits -= 8;
      out[off++] = (char)(acc >> bits & 0xff);
    }
  }

  if (out) {
    term_ui_clip_text(ui, out, off);
  }

  free(out);
}

/* --- the link's life --- */

static void linked_free(TERM_LINKED *linked) {
  if (linked->title) {
    term_ui_pane_title(linked->tp, linked->title);
    free(linked->title);
  }

  pics_hide(linked);
  if (linked->watch) {
    ctui_io_unwatch(linked->watch);
  }

  ctui_link_host_free(linked->h);
  free(linked->cells);
  free(linked->ids);
  free(linked);
}

/* the top one gone: the one below it on top again */
static void linked_pop(TERM_PANE *pane) {
  TERM_LINKED *linked = pane->linked;
  if (!linked) {
    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:TERM] - pane %d's linked app gone\n", pane->id);
  pane->linked = linked->below;
  linked_free(linked);
}

/* the grid at the pane's size, its pictures asked for again; the host
 * said it does drag and drop (so its OSCs may come) */
static void tell_grid(TERM_LINKED *linked, int reset) {
  int cell_w = 0;
  int cell_h = 0;

  ctui_cell_px(&cell_w, &cell_h);
  if (reset) {
    ctui_link_host_reset(linked->h);
  }

  /* before the grid: an app starting takes it while it waits for that */
  CTUI_LINK_DND cancel = {.kind = CTUI_LINK_DND_CAN};
  ctui_link_host_dnd(linked->h, &cancel, NULL, -1);
  ctui_link_host_grid(linked->h, linked->tp->rows, linked->tp->cols, cell_w,
                      cell_h);
}

static int on_link(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TERM_UI *ui = self->widget_data;
  const CTUI_IO_EVENT_DATA *io = event->event_data;

  /* which one: a pane's top, or one below it (still drawing while aside) */
  for (int tab_at = 0; tab_at < ui->mux.tab_count; tab_at++) {
    CTUI_WM_TERM_PANE *panes[TERM_MAX_PLACES];
    int count =
        ctui_wm_term_mux_panes(ui->mux.tabs[tab_at], panes, TERM_MAX_PLACES);

    for (int i = 0; i < count && i < TERM_MAX_PLACES; i++) {
      TERM_PANE *pane = panes[i]->data;
      for (TERM_LINKED **linked_at = pane ? &pane->linked : NULL;
           linked_at && *linked_at; linked_at = &(*linked_at)->below) {
        TERM_LINKED *linked = *linked_at;
        if (ctui_link_host_fd(linked->h) != io->fd) {
          continue;
        }

        if (ctui_link_host_read(linked->h) != 0) {
          *linked_at = linked->below;
          ctui_logf(E_INF, "[CTUI_WM:TERM] - pane %d's linked app gone\n",
                    pane->id);
          linked_free(linked);

          return 1;
        }

        int was_dirty = linked->dirty;
        linked->dirty = 0;
        return was_dirty && pane->linked == linked;
      }
    }
  }

  return 0;
}

/* the pane whose terminal pid's controlling one is, pid its foreground
 * job's: NULL for none */
static TERM_PANE *pane_of_pid(TERM_UI *ui, pid_t pid) {
  char path[64];
  char buf[1024];
  snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
  FILE *file = fopen(path, "re");
  size_t got = file ? fread(buf, 1, sizeof buf - 1, file) : 0;

  if (file) {
    fclose(file);
  }

  buf[got] = '\0';
  /* past the comm's closing paren: state ppid pgrp session tty_nr */
  const char *cur = strrchr(buf, ')');
  char state;
  int ppid;
  int pgrp;
  int session;
  int tty;

  if (!cur || sscanf(cur + 1, " %c %d %d %d %d", &state, &ppid, &pgrp, &session,
                     &tty) != 5) {
    return NULL;
  }

  dev_t dev =
      makedev(((unsigned)tty >> 8) & 0xfff,
              ((unsigned)tty & 0xff) | (((unsigned)tty >> 12) & 0xfff00));
  for (int tab_at = 0; tab_at < ui->mux.tab_count; tab_at++) {
    CTUI_WM_TERM_PANE *panes[TERM_MAX_PLACES];
    int count =
        ctui_wm_term_mux_panes(ui->mux.tabs[tab_at], panes, TERM_MAX_PLACES);

    for (int i = 0; i < count && i < TERM_MAX_PLACES; i++) {
      TERM_PANE *pane = panes[i]->data;
      char slave[64];
      struct stat file_info;

      if (pane && pane->fd >= 0 &&
          ptsname_r(pane->fd, slave, sizeof slave) == 0 &&
          stat(slave, &file_info) == 0 && file_info.st_rdev == dev &&
          tcgetpgrp(pane->fd) == pgrp) {
        return pane;
      }
    }
  }

  return NULL;
}

static int on_accept(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TERM_UI *ui = self->widget_data;
  (void)event;
  int fd = accept4(ui->link_fd, NULL, NULL, SOCK_CLOEXEC);

  if (fd < 0) {
    return 0;
  }

  struct ucred peer_cred;
  socklen_t len = sizeof peer_cred;
  TERM_PANE *pane =
      getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer_cred, &len) == 0
          ? pane_of_pid(ui, peer_cred.pid)
          : NULL;

  if (!pane) {
    ctui_logf(E_INF,
              "[CTUI_WM:TERM] - a link from %d: not a pane's "
              "foreground program, refused\n",
              (int)peer_cred.pid);
    close(fd);
    return 0;
  }

  TERM_LINKED *linked = calloc(1, sizeof *linked);
  if (!linked) {
    close(fd);
    return 0;
  }

  linked->tp = pane;
  const char *was = term_ui_pane_title_of(pane);
  linked->title = was ? strdup(was) : NULL;
  CTUI_LINK_HOST_SINKS sinks = {.screen = &T_SINK,
                                .screen_ctx = linked,
                                .gfx = &T_GFX,
                                .gfx_ctx = linked,
                                .app = t_app,
                                .ctx = linked,
                                .pointer = t_pointer,
                                .osc = t_osc};

  linked->h = ctui_link_host_new(fd, &sinks);
  if (!linked->h) {
    free(linked);
    return 0;
  }

  linked->watch = ctui_io_watch(ctui_link_host_fd(linked->h), CTUI_IO_READ,
                                &ui->grid_w, on_link);
  linked->below = pane->linked;

  if (linked->below && !linked->below->aside) {
    pics_hide(linked->below); /* covered */
  }

  pane->linked = linked;
  tell_grid(linked, 0);
  ctui_logf(E_INF,
            "[CTUI_WM:TERM] - pane %d: an app (%d) over the link, "
            "%dx%d\n",
            pane->id, (int)peer_cred.pid, pane->cols, pane->rows);

  return 1;
}

/* --- the screen's side --- */

/* an app's cell as ours: a picture's id (a placeholder's fg) ours for it */
static CTUI_CELL ours(TERM_LINKED *linked, CTUI_CELL cell) {
  if (cell.ch == CTUI_GFX_KITTY_PLACEHOLDER) {
    unsigned app =
        (unsigned)cell.fg_r << 16 | (unsigned)cell.fg_g << 8 | cell.fg_b;
    IDMAP *idmap = id_find(linked, app);

    if (idmap) {
      cell.fg_r = (unsigned char)(idmap->ours >> 16);
      cell.fg_g = (unsigned char)(idmap->ours >> 8);
      cell.fg_b = (unsigned char)idmap->ours;
    }
  }

  return cell;
}

/* the app's scroll layers onto the window's screen at the pane's place
 * (row0, col0), the next free slots; one not all in the rows x cols shown
 * isn't (its rows whole, as in a terminal) */
static void layers_draw(TERM_LINKED *linked, CTUI_COMPOSITOR *comp, int row0,
                        int col0, int rows, int cols) {
  size_t spill0 = (size_t)linked->rows * (size_t)linked->cols;
  for (int i = 0; i < CTUI_LAYERS; i++) {
    const CTUI_LAYER *layer = &linked->layer[i];
    if (!layer->rows || layer->row + layer->rows > rows ||
        layer->col + layer->cols > cols) {
      continue;
    }

    int slot = ctui_compositor_layer(comp, row0 + layer->row, col0 + layer->col,
                                     layer->rows, layer->cols);
    if (slot < 0) {
      continue;
    }

    const CTUI_CELL *spill = linked->cells + spill0 +
                             (size_t)i * CTUI_SPILL(linked->rows, linked->cols);
    for (int j = 0; j <= layer->cols; j++) {
      *ctui_compositor_layer_cell(comp, slot, layer->rows, j) =
          ours(linked, spill[j]);
    }

    for (int j = 0; j < layer->rows; j++) {
      *ctui_compositor_layer_cell(comp, slot, j, layer->cols) =
          ours(linked, spill[layer->cols + 1 + j]);
    }

    ctui_compositor_layer_offset(comp, slot, layer->dx, layer->dy);
  }
}

TERM_LINKED *term_link_shown(const TERM_PANE *pane) {
  return pane->linked && !pane->linked->aside ? pane->linked : NULL;
}

void term_link_draw(TERM_PANE *pane, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    CTUI_WM_TERM_RECT rect) {
  TERM_LINKED *linked = pane->linked;
  int row0 = self->y + rect.y;
  int col0 = self->x + rect.x;

  linked->frame = pane->ui->frame;
  if (!linked->shown || row0 != linked->row0 || col0 != linked->col0) {
    /* shown again, or moved: its pictures at the new place */
    if (linked->shown) {
      pics_hide(linked);
    }

    linked->row0 = row0;
    linked->col0 = col0;
    linked->shown = 1;
    tell_grid(linked, 1);
  }

  int rows = linked->rows < rect.h ? linked->rows : rect.h;
  int cols = linked->cols < rect.w ? linked->cols : rect.w;

  for (int y = 0; y < rows; y++) {
    for (int x = 0; x < cols; x++) {
      CTUI_CELL cell = ours(
          linked, linked->cells[(size_t)y * (size_t)linked->cols + (size_t)x]);
      if (cell.ch == CTUI_CELL_CONT) {
        continue;
      }

      ctui_widget_putc_cell(self, comp, rect.y + y, rect.x + x, cell.ch, &cell);
    }
  }

  layers_draw(linked, comp, row0, col0, rows, cols);
}

const char *term_link_pointer(const TERM_PANE *pane) {
  const TERM_LINKED *linked = term_link_shown(pane);
  return linked && linked->pointer[0] ? linked->pointer
         : linked                     ? "default"
                                      : NULL;
}

void term_link_frame_done(TERM_UI *ui) {
  for (int tab_at = 0; tab_at < ui->mux.tab_count; tab_at++) {
    CTUI_WM_TERM_PANE *panes[TERM_MAX_PLACES];
    int count =
        ctui_wm_term_mux_panes(ui->mux.tabs[tab_at], panes, TERM_MAX_PLACES);

    for (int i = 0; i < count && i < TERM_MAX_PLACES; i++) {
      TERM_PANE *pane = panes[i]->data;
      TERM_LINKED *linked = pane ? pane->linked : NULL;

      if (linked && linked->shown && linked->frame != ui->frame) {
        pics_hide(linked); /* another tab's */
      }
    }
  }
}

void term_link_resized(TERM_PANE *pane) {
  TERM_LINKED *linked = pane->linked;
  if (!linked) {
    return;
  }

  if (linked->shown) {
    pics_hide(linked); /* the next draw: a reset and the new grid */
  }

  else {
    tell_grid(linked, 0);
  }
}

int term_link_event(TERM_PANE *pane, const CTUI_EVENT *event) {
  TERM_LINKED *linked = term_link_shown(pane);
  if (!linked) {
    return 0;
  }

  ctui_link_host_event(linked->h, event);
  return 1;
}

int term_link_osc(TERM_PANE *pane, const char *buf, size_t len) {
  TERM_LINKED *linked = term_link_shown(pane);
  /* a whole ESC ] 72 ; ... ESC \ (termdnd.c writes them so) */
  if (!linked || len < 7 || memcmp(buf, "\x1b]72;", 5) != 0 ||
      buf[len - 2] != 0x1b || buf[len - 1] != '\\') {
    return 0;
  }

  ctui_link_host_osc(linked->h, 72, buf + 5, len - 7);
  return 1;
}

void term_link_pane_gone(TERM_PANE *pane) {
  for (TERM_LINKED *linked = pane->linked; linked; linked = linked->below) {
    free(linked->title); /* the pane's going (the mux with it): no title back */
    linked->title = NULL;
  }

  while (pane->linked) {
    linked_pop(pane);
  }
}

/* --- the socket --- */

int term_link_open(TERM_UI *ui) {
  ui->link_fd = -1;
  const char *value = getenv("XDG_RUNTIME_DIR");
  char path[sizeof((struct sockaddr_un *)0)->sun_path];

  if (value && *value) {
    snprintf(path, sizeof path, "%s/ctui-wm", value);
    mkdir(path, 0700);
  }

  if (!value || !*value ||
      snprintf(path, sizeof path, "%s/ctui-wm/term-%d.link", value,
               (int)getpid()) >= (int)sizeof path) {
    return -1;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  memcpy(addr.sun_path, path, strlen(path) + 1);
  int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

  unlink(path);
  if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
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
