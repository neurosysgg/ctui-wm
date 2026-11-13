/* ctui-term's drag and drop (termdnd.h) on its window: the panes' OSC 72
 * codes in, the host's link out, the pipes watched in ctui's loop, the
 * left button's gesture. */
#include "term_ui.h"

#include "link/link.h"
#include "pty.h"
#include "termdnd.h"

#include <string.h>
#include <unistd.h>

static long to_pane(void *ctx, int pane, const char *b, size_t n) {
  TERM_UI *ui = ctx;
  TERM_PANE *tp = term_ui_pane(ui, pane);
  if (tp && term_link_osc(tp, b, n)) {
    return (long)n; /* its ctui app's, over the link */
  }
  return tp && tp->fd >= 0 ? ctui_wm_term_pty_write(tp->fd, b, n) : -1;
}

static void pane_writable(void *ctx, int pane, int on) {
  TERM_PANE *tp = term_ui_pane(ctx, pane);
  if (tp && tp->watch) {
    ctui_io_set_events(tp->watch, CTUI_IO_READ | (on ? CTUI_IO_WRITE : 0u));
  }
}

static int to_host(void *ctx, const CTUI_LINK_DND *m, const char *mimes) {
  TERM_UI *ui = ctx;
  return ctui_link_dnd(ui->link, m, mimes);
}

/* the window's cell (and pixel from the cells' origin) to a pane's */
static int locate(void *ctx, int row, int col, int px, int py,
                  CTUI_WM_TERM_DND_AT *at) {
  TERM_UI *ui = ctx;
  CTUI_WM_TERM_RECT r;
  TERM_PANE *tp = term_ui_pane_at(ui, row, col, &r);
  if (!tp) {
    return -1;
  }
  int cw = 0, ch = 0;
  ctui_cell_px(&cw, &ch);
  int x0 = ui->grid_w.x + r.x, y0 = ui->grid_w.y + r.y;
  *at = (CTUI_WM_TERM_DND_AT){.pane = tp->id,
                              .row = row - y0,
                              .col = col - x0,
                              .px = px - x0 * cw,
                              .py = py - y0 * ch};
  return 0;
}

static int on_io(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_IO_EVENT_DATA *io = ev->event_data;
  if (ui->dnd) {
    ctui_wm_term_dnd_ready(ui->dnd, io->fd);
  }
  return 0;
}

static void watch(void *ctx, int fd, unsigned events) {
  TERM_UI *ui = ctx;
  for (int i = 0; i < ui->dnd_nw; i++) {
    if (ui->dnd_w[i].fd != fd) {
      continue;
    }
    if (events) {
      ctui_io_set_events(ui->dnd_w[i].w, events);
    } else {
      ctui_io_unwatch(ui->dnd_w[i].w);
      ui->dnd_w[i] = ui->dnd_w[--ui->dnd_nw];
    }
    return;
  }
  if (!events) {
    return;
  }
  CTUI_IO_WATCH *w = ui->dnd_nw < TERM_DND_WATCHES
                         ? ctui_io_watch(fd, events, &ui->grid_w, on_io)
                         : NULL;
  if (!w) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - a drag and drop pipe not watched\n");
    return;
  }
  ui->dnd_w[ui->dnd_nw].fd = fd;
  ui->dnd_w[ui->dnd_nw++].w = w;
}

static void grab_lost(void *ctx) {
  TERM_UI *ui = ctx;
  ui->grab = 0;
}

static void on_link_dnd(void *ctx, const CTUI_LINK_DND *m, const char *mimes,
                        int fd) {
  TERM_UI *ui = ctx;
  if (ui->dnd) {
    ctui_wm_term_dnd_host(ui->dnd, m, mimes, fd);
  } else if (fd >= 0) {
    close(fd);
  }
}

void term_drop_init(TERM_UI *ui, CTUI_LINK *link) {
  if (!link) {
    return;
  }
  CTUI_WM_TERM_DND_OPS ops = {.to_pane = to_pane,
                              .pane_writable = pane_writable,
                              .host = to_host,
                              .locate = locate,
                              .watch = watch,
                              .grab_lost = grab_lost,
                              .ctx = ui};
  ui->link = link;
  ui->dnd = ctui_wm_term_dnd_new(&ops);
  ctui_link_on_dnd(link, on_link_dnd, ui);
  if (ui->dnd && ctui_link_dnd_can(link)) {
    /* said while the link started, before anyone listened */
    CTUI_LINK_DND can = {.kind = CTUI_LINK_DND_CAN};
    ctui_wm_term_dnd_host(ui->dnd, &can, "", -1);
  }
}

void term_drop_free(TERM_UI *ui) {
  if (ui->link) {
    ctui_link_on_dnd(ui->link, NULL, NULL);
  }
  ctui_wm_term_dnd_free(ui->dnd);
  ui->dnd = NULL;
  for (int i = 0; i < ui->dnd_nw; i++) {
    ctui_io_unwatch(ui->dnd_w[i].w);
  }
  ui->dnd_nw = 0;
}
