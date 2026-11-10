/* ioctl(TIOCGWINSZ) isn't C11 */
#define _DEFAULT_SOURCE

#include "widgets/layoutview.h"

#include "base/winsize.h"

#include "widgets/runtime.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* moves pause this long before they go to the supervisor (arrow keys) */
#define SEND_DELAY_MS 300

/* the lines: every handle, the picked one brighter and wider */
static const unsigned char LINE_RGB[3] = {0x88, 0xc0, 0xd0};
static const unsigned char PICK_RGB[3] = {0xeb, 0xcb, 0x8b};

/* --- the model --- */

int ctui_wm_layoutview_handle_of(const CTUI_WM_LAYOUTVIEW *lv, int zone,
                                 CTUI_WM_LSIDE side) {
  for (int i = 0; i < lv->handle_count; i++) {
    for (int m = 0; m < lv->handles[i].count; m++) {
      if (lv->handles[i].m[m].zone == zone &&
          lv->handles[i].m[m].side == side) {
        return i;
      }
    }
  }
  return -1;
}

static int picked(const CTUI_WM_LAYOUTVIEW *lv) {
  return lv->sel_zone < 0
             ? -1
             : ctui_wm_layoutview_handle_of(lv, lv->sel_zone, lv->sel_side);
}

static void pick(CTUI_WM_LAYOUTVIEW *lv, int handle) {
  if (handle < 0 || handle >= lv->handle_count) {
    lv->sel_zone = -1;
    return;
  }
  lv->sel_zone = lv->handles[handle].m[0].zone;
  lv->sel_side = lv->handles[handle].m[0].side;
}

int ctui_wm_layoutview_hit(const CTUI_WM_LAYOUTVIEW *lv, double x, double y,
                           double tol) {
  int best = -1;
  double best_d = tol;
  for (int i = 0; i < lv->handle_count; i++) {
    const CTUI_WM_LHANDLE *h = &lv->handles[i];
    double along = h->vertical ? y : x, across = h->vertical ? x : y;
    if (along < h->lo - tol || along > h->hi + tol) {
      continue;
    }
    double d = fabs(across - h->pos);
    if (d <= best_d) {
      best = i;
      best_d = d;
    }
  }
  return best;
}

void ctui_wm_layoutview_update(CTUI_WM_LAYOUTVIEW *lv) {
  lv->handle_count =
      ctui_wm_layout_handles(lv->zones, lv->count, lv->gap, lv->handles,
                             CTUI_WM_LAYOUTVIEW_MAX_HANDLES);
  int sel = picked(lv);
  CTUI_WM_BD_LINE lines[CTUI_WM_BD_MAX_LINES];
  int n = 0;
  for (int i = 0; i < lv->handle_count && n < CTUI_WM_BD_MAX_LINES; i++) {
    const CTUI_WM_LHANDLE *h = &lv->handles[i];
    lines[n++] =
        h->vertical ? (CTUI_WM_BD_LINE){h->pos, h->lo, h->pos, h->hi, i == sel}
                    : (CTUI_WM_BD_LINE){h->lo, h->pos, h->hi, h->pos, i == sel};
  }
  int same = n == lv->lines.line_count;
  for (int i = 0; same && i < n; i++) {
    const CTUI_WM_BD_LINE *a = &lines[i], *b = &lv->lines.lines[i];
    same = a->x0 == b->x0 && a->y0 == b->y0 && a->x1 == b->x1 &&
           a->y1 == b->y1 && a->hl == b->hl;
  }
  if (!same) {
    memcpy(lv->lines.lines, lines, (size_t)n * sizeof *lines);
    lv->lines.line_count = n;
    ctui_wm_backdrop_invalidate(&lv->lines);
  }
}

/* a cell's size in logical px */
static void cell_size(const CTUI_WM_LAYOUTVIEW *lv, const CTUI_WIDGET *self,
                      double *cw, double *ch) {
  struct winsize ws;
  double scale = lv->st.scale > 0 ? lv->st.scale : 1;
  if (ctui_wm_winsize(&ws) == 0 && ws.ws_col && ws.ws_row && ws.ws_xpixel &&
      ws.ws_ypixel) {
    *cw = ws.ws_xpixel / (double)ws.ws_col / scale;
    *ch = ws.ws_ypixel / (double)ws.ws_row / scale;
  } else {
    *cw = self->w > 0 && lv->st.w ? lv->st.w / (double)self->w : 10;
    *ch = self->h > 0 && lv->st.h ? lv->st.h / (double)self->h : 20;
  }
}

/* --- talking to the supervisor --- */

static void cancel_send(CTUI_WM_LAYOUTVIEW *lv) {
  if (lv->send) {
    ctui_timer_cancel(lv->send);
    lv->send = NULL;
  }
}

static void send_zones(CTUI_WM_LAYOUTVIEW *lv) {
  cancel_send(lv);
  if (!lv->changed) {
    return;
  }
  lv->changed = 0;
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":");
  ctui_json_quote(&b, lv->screen);
  ctui_buf_printf(&b, ",\"zones\":[");
  for (int i = 0; i < lv->count; i++) {
    const CTUI_WM_LZONE *z = &lv->zones[i];
    ctui_buf_printf(&b, "%s{\"name\":", i ? "," : "");
    ctui_json_quote(&b, z->name);
    ctui_buf_printf(&b, ",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}", z->x, z->y,
                    z->w, z->h);
  }
  ctui_buf_add(&b, "]}", 2);
  ctui_wm_hubconn_send(&lv->conn, b.s);
  free(b.s);
}

static void tell(CTUI_WM_LAYOUTVIEW *lv, const char *action) {
  char line[96];
  snprintf(line, sizeof line, "{\"cmd\":\"layout\",\"action\":\"%s\"}", action);
  ctui_wm_hubconn_send(&lv->conn, line);
}

static int on_send_timer(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  send_zones(self->widget_data);
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_LAYOUTVIEW *lv = conn->userdata;
  if (!msg || ctui_json_get(msg, "layout_close")) {
    ctui_app_quit(); /* done, or the supervisor is gone */
    return 0;
  }
  CTUI_WM_LAYOUT_STATE *st = &lv->incoming;
  if (ctui_wm_layout_state_read(msg, st) != 0 ||
      strcmp(st->screen, lv->screen) != 0) {
    return 0;
  }
  lv->st = *st;
  lv->have_state = 1;
  lv->lines.scale = st->scale > 0 ? st->scale : 1;
  /* a move in progress stays; the supervisor's answer to it comes later */
  if (!lv->dragging && !lv->changed) {
    memcpy(lv->zones, st->zones, sizeof lv->zones);
    lv->count = st->count;
    ctui_wm_layoutview_update(lv);
  }
  return 1;
}

/* --- input --- */

static void move_picked(CTUI_WM_LAYOUTVIEW *lv, int delta) {
  int h = picked(lv);
  if (h < 0) {
    return;
  }
  CTUI_WM_LHANDLE handle = lv->handles[h];
  if (ctui_wm_layout_move(lv->zones, lv->count, &handle, delta, lv->st.w,
                          lv->st.h, 16) != 0) {
    lv->changed = 1;
    ctui_wm_layoutview_update(lv);
  }
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_LAYOUTVIEW *lv = self->widget_data;
  CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  int step = kp->mods & CTUI_MOD_SHIFT ? 10 : 1;
  int h = picked(lv);
  int vertical = h >= 0 && lv->handles[h].vertical;
  switch (kp->type) {
  case CTUI_KEY_TAB:
  case CTUI_KEY_BACKTAB:
    if (lv->handle_count) {
      int dir = kp->type == CTUI_KEY_TAB ? 1 : -1;
      int next = h < 0 ? (dir > 0 ? 0 : lv->handle_count - 1)
                       : (h + dir + lv->handle_count) % lv->handle_count;
      pick(lv, next);
      ctui_wm_layoutview_update(lv);
    }
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT:
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN: {
    int horiz_key = kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_RIGHT;
    if (h < 0 || horiz_key != vertical) {
      return 0;
    }
    int back = kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_UP;
    move_picked(lv, back ? -step : step);
    cancel_send(lv);
    lv->send = ctui_timer_register(SEND_DELAY_MS, self, on_send_timer);
    return 1;
  }
  case CTUI_KEY_ENTER:
    send_zones(lv);
    tell(lv, "save");
    return 1;
  case CTUI_KEY_ESC:
    /* a move still waiting to go out would undo the revert */
    cancel_send(lv);
    lv->changed = 0;
    tell(lv, "revert");
    return 1;
  case CTUI_KEY_CHAR:
    if (kp->ch == 'q' || kp->ch == 0x03) {
      send_zones(lv);
      tell(lv, "close");
      return 1;
    }
    return 0;
  default:
    return 0;
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_LAYOUTVIEW *lv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  double cw, ch;
  cell_size(lv, self, &cw, &ch);
  int in = ctui_widget_contains(self, m->row, m->col);
  int h = in ? ctui_wm_layoutview_hit(lv, (m->col + 0.5) * cw,
                                      (m->row + 0.5) * ch, cw > ch ? cw : ch)
             : -1;
  /* the pointer's shape: a handle's way to move (the dragged one's) */
  const CTUI_WM_LHANDLE *under = lv->dragging ? &lv->drag_handle
                                 : h >= 0     ? &lv->handles[h]
                                              : NULL;
  if (under) {
    ctui_pointer_shape(under->vertical ? "ew-resize" : "ns-resize");
  }
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0 && in) {
    pick(lv, h);
    if (h >= 0) {
      lv->dragging = 1;
      lv->drag_col = m->col;
      lv->drag_row = m->row;
      lv->drag_handle = lv->handles[h];
      memcpy(lv->drag_base, lv->zones, sizeof lv->drag_base);
    }
    ctui_wm_layoutview_update(lv);
    return 1;
  }
  if (!lv->dragging) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_MOTION || m->action == CTUI_MOUSE_RELEASE) {
    double d = lv->drag_handle.vertical ? (m->col - lv->drag_col) * cw
                                        : (m->row - lv->drag_row) * ch;
    memcpy(lv->zones, lv->drag_base, sizeof lv->zones);
    CTUI_WM_LHANDLE handle = lv->drag_handle;
    if (ctui_wm_layout_move(lv->zones, lv->count, &handle, (int)lround(d),
                            lv->st.w, lv->st.h, 16) != 0) {
      lv->changed = 1;
    }
    ctui_wm_layoutview_update(lv);
  }
  if (m->action == CTUI_MOUSE_RELEASE) {
    lv->dragging = 0;
    send_zones(lv);
  }
  return 1;
}

/* --- drawing --- */

static void put_centered(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         int col, const char *s, unsigned char fg) {
  int w = ctui_utf8_width(s);
  int c = col - w / 2;
  c = c < 0 ? 0 : c + w > self->w ? self->w - w : c;
  if (row >= 0 && row < self->h && c >= 0) {
    ctui_widget_puts(self, comp, row, c, s, fg, CTUI_COLOR_DEFAULT);
  }
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_LAYOUTVIEW *lv = self->widget_data;
  if (!lv->have_state) {
    put_centered(self, comp, self->h / 2, self->w / 2,
                 "layout: waiting for the supervisor...", CTUI_COLOR_WHITE);
    return;
  }
  ctui_wm_backdrop_draw(&lv->lines, self, comp);
  double cw, ch;
  cell_size(lv, self, &cw, &ch);
  int sel = picked(lv);
  for (int i = 0; i < lv->count; i++) {
    const CTUI_WM_LZONE *z = &lv->zones[i];
    int moving = 0;
    for (int m = 0; sel >= 0 && m < lv->handles[sel].count; m++) {
      moving |= lv->handles[sel].m[m].zone == i;
    }
    int row = (int)((z->y + z->h / 2.0) / ch);
    int col = (int)((z->x + z->w / 2.0) / cw);
    char size[64];
    snprintf(size, sizeof size, "%d x %d @ %d,%d", z->w, z->h, z->x, z->y);
    unsigned char fg = moving ? CTUI_COLOR_YELLOW : CTUI_COLOR_WHITE;
    /* a strip one row high gets its name and size on one line */
    if (z->h < 2 * ch) {
      char both[160];
      snprintf(both, sizeof both, "%s  %s", z->name, size);
      put_centered(self, comp, row, col, both, fg);
    } else {
      put_centered(self, comp, row, col, z->name, fg);
      put_centered(self, comp, row + 1, col, size, fg);
    }
  }
  char help[256];
  snprintf(help, sizeof help,
           " layout%s: drag a line | Tab: next | arrows: 1 px, shift: 10 | "
           "Enter: save | Esc: discard | q: leave ",
           lv->st.unsaved || lv->changed ? " (unsaved)" : "");
  put_centered(self, comp, self->h / 2 + 3, self->w / 2, help, CTUI_COLOR_CYAN);
}

static void setup(CTUI_WIDGET *self) {
  CTUI_WM_LAYOUTVIEW *lv = self->widget_data;
  lv->conn = (CTUI_WM_HUBCONN){.role = lv->role,
                               .widget = self,
                               .on_message = on_message,
                               .userdata = lv};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* drags, the handles' shapes */
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&lv->conn);
  if (!ctui_wm_hubconn_connected(&lv->conn)) {
    ctui_app_quit();
  }
}

CTUI_WIDGET *ctui_wm_layoutview_new(const CTUI_WM_CONFIG *cfg,
                                    const char *screen) {
  CTUI_WM_LAYOUTVIEW *lv = calloc(1, sizeof(*lv));
  snprintf(lv->screen, sizeof lv->screen, "%s", screen);
  snprintf(lv->role, sizeof lv->role, "layout:%s", screen);
  lv->sel_zone = -1;
  /* the backdrop's idea of facing zones, so its lines and the handles
   * agree */
  lv->gap = 64;
  const CTUI_WM_ZONE *bd = ctui_wm_config_find(cfg, screen, "backdrop");
  if (bd && bd->backdrop) {
    lv->gap = ctui_json_int(ctui_json_get(bd->content, "gap"), 64);
  }
  memcpy(lv->lines.rgb, LINE_RGB, 3);
  memcpy(lv->lines.hl_rgb, PICK_RGB, 3);
  lv->lines.width = 2;
  lv->lines.hl_width = 4;
  lv->lines.scale = 1;
  snprintf(lv->lines.dir, sizeof lv->lines.dir, "%s", ctui_wm_runtime_dir());
  snprintf(lv->lines.name, sizeof lv->lines.name, "layout-%s", screen);
  CTUI_WIDGET *w = malloc(sizeof(*w));
  *w = ctui_widget_make(0, 0, 0, 0, lv, render, NULL);
  ctui_wm_after_init(w, setup);
  return w;
}
