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

int ctui_wm_layoutview_handle_of(const CTUI_WM_LAYOUTVIEW *view, int zone,
                                 CTUI_WM_LSIDE side) {
  for (int i = 0; i < view->handle_count; i++) {
    for (int member_at = 0; member_at < view->handles[i].count; member_at++) {
      if (view->handles[i].m[member_at].zone == zone &&
          view->handles[i].m[member_at].side == side) {
        return i;
      }
    }
  }

  return -1;
}

static int picked(const CTUI_WM_LAYOUTVIEW *view) {
  return view->sel_zone < 0 ? -1
                            : ctui_wm_layoutview_handle_of(view, view->sel_zone,
                                                           view->sel_side);
}

static void pick(CTUI_WM_LAYOUTVIEW *view, int handle) {
  if (handle < 0 || handle >= view->handle_count) {
    view->sel_zone = -1;
    return;
  }

  view->sel_zone = view->handles[handle].m[0].zone;
  view->sel_side = view->handles[handle].m[0].side;
}

int ctui_wm_layoutview_hit(const CTUI_WM_LAYOUTVIEW *view, double x, double y,
                           double tol) {
  int best = -1;
  double best_d = tol;

  for (int i = 0; i < view->handle_count; i++) {
    const CTUI_WM_LHANDLE *h = &view->handles[i];
    double along = h->vertical ? y : x;
    double across = h->vertical ? x : y;

    if (along < h->lo - tol || along > h->hi + tol) {
      continue;
    }

    double distance = fabs(across - h->pos);
    if (distance <= best_d) {
      best = i;
      best_d = distance;
    }
  }

  return best;
}

void ctui_wm_layoutview_update(CTUI_WM_LAYOUTVIEW *view) {
  view->handle_count =
      ctui_wm_layout_handles(view->zones, view->count, view->gap, view->handles,
                             CTUI_WM_LAYOUTVIEW_MAX_HANDLES);
  int sel = picked(view);
  CTUI_WM_BD_LINE lines[CTUI_WM_BD_MAX_LINES];
  int total = 0;

  for (int i = 0; i < view->handle_count && total < CTUI_WM_BD_MAX_LINES; i++) {
    const CTUI_WM_LHANDLE *h = &view->handles[i];
    lines[total++] =
        h->vertical ? (CTUI_WM_BD_LINE){h->pos, h->lo, h->pos, h->hi, i == sel}
                    : (CTUI_WM_BD_LINE){h->lo, h->pos, h->hi, h->pos, i == sel};
  }

  int same = total == view->lines.line_count;
  for (int i = 0; same && i < total; i++) {
    const CTUI_WM_BD_LINE *a = &lines[i];
    const CTUI_WM_BD_LINE *b = &view->lines.lines[i];

    same = a->x0 == b->x0 && a->y0 == b->y0 && a->x1 == b->x1 &&
           a->y1 == b->y1 && a->hl == b->hl;
  }

  if (!same) {
    memcpy(view->lines.lines, lines, (size_t)total * sizeof *lines);
    view->lines.line_count = total;
    ctui_wm_backdrop_invalidate(&view->lines);
  }
}

/* a cell's size in logical px */
static void cell_size(const CTUI_WM_LAYOUTVIEW *view, const CTUI_WIDGET *self,
                      double *cell_w, double *cell_h) {
  struct winsize size;
  double scale = view->st.scale > 0 ? view->st.scale : 1;

  if (ctui_wm_winsize(&size) == 0 && size.ws_col && size.ws_row &&
      size.ws_xpixel && size.ws_ypixel) {
    *cell_w = size.ws_xpixel / (double)size.ws_col / scale;
    *cell_h = size.ws_ypixel / (double)size.ws_row / scale;
  }

  else {
    *cell_w = self->w > 0 && view->st.w ? view->st.w / (double)self->w : 10;
    *cell_h = self->h > 0 && view->st.h ? view->st.h / (double)self->h : 20;
  }
}

/* --- talking to the supervisor --- */

static void cancel_send(CTUI_WM_LAYOUTVIEW *view) {
  if (view->send) {
    ctui_timer_cancel(view->send);
    view->send = NULL;
  }
}

static void send_zones(CTUI_WM_LAYOUTVIEW *view) {
  cancel_send(view);
  if (!view->changed) {
    return;
  }

  view->changed = 0;
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":");
  ctui_json_quote(&buf, view->screen);
  ctui_buf_printf(&buf, ",\"zones\":[");

  for (int i = 0; i < view->count; i++) {
    const CTUI_WM_LZONE *z = &view->zones[i];
    ctui_buf_printf(&buf, "%s{\"name\":", i ? "," : "");
    ctui_json_quote(&buf, z->name);
    ctui_buf_printf(&buf, ",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}", z->x, z->y,
                    z->w, z->h);
  }

  ctui_buf_add(&buf, "]}", 2);
  ctui_wm_hubconn_send(&view->conn, buf.s);
  free(buf.s);
}

static void tell(CTUI_WM_LAYOUTVIEW *view, const char *action) {
  char line[96];
  snprintf(line, sizeof line, "{\"cmd\":\"layout\",\"action\":\"%s\"}", action);
  ctui_wm_hubconn_send(&view->conn, line);
}

static int on_send_timer(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  send_zones(self->widget_data);
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_LAYOUTVIEW *view = conn->userdata;
  if (!msg || ctui_json_get(msg, "layout_close")) {
    ctui_app_quit(); /* done, or the supervisor is gone */
    return 0;
  }

  CTUI_WM_LAYOUT_STATE *st = &view->incoming;
  if (ctui_wm_layout_state_read(msg, st) != 0 ||
      strcmp(st->screen, view->screen) != 0) {
    return 0;
  }

  view->st = *st;
  view->have_state = 1;
  view->lines.scale = st->scale > 0 ? st->scale : 1;

  /* a move in progress stays; the supervisor's answer to it comes later */
  if (!view->dragging && !view->changed) {
    memcpy(view->zones, st->zones, sizeof view->zones);
    view->count = st->count;
    ctui_wm_layoutview_update(view);
  }

  return 1;
}

/* --- input --- */

static void move_picked(CTUI_WM_LAYOUTVIEW *view, int delta) {
  int h = picked(view);
  if (h < 0) {
    return;
  }

  CTUI_WM_LHANDLE handle = view->handles[h];
  if (ctui_wm_layout_move(view->zones, view->count, &handle, delta, view->st.w,
                          view->st.h, 16) != 0) {
    view->changed = 1;
    ctui_wm_layoutview_update(view);
  }
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_LAYOUTVIEW *view = self->widget_data;
  CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;
  int step = keypress->mods & CTUI_MOD_SHIFT ? 10 : 1;
  int h = picked(view);
  int vertical = h >= 0 && view->handles[h].vertical;

  switch (keypress->type) {
  case CTUI_KEY_TAB:
  case CTUI_KEY_BACKTAB:
    if (view->handle_count) {
      int dir = keypress->type == CTUI_KEY_TAB ? 1 : -1;
      int next = h < 0 ? (dir > 0 ? 0 : view->handle_count - 1)
                       : (h + dir + view->handle_count) % view->handle_count;

      pick(view, next);
      ctui_wm_layoutview_update(view);
    }

    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT:
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN: {
    int horiz_key =
        keypress->type == CTUI_KEY_LEFT || keypress->type == CTUI_KEY_RIGHT;
    if (h < 0 || horiz_key != vertical) {
      return 0;
    }

    int back = keypress->type == CTUI_KEY_LEFT || keypress->type == CTUI_KEY_UP;
    move_picked(view, back ? -step : step);
    cancel_send(view);
    view->send = ctui_timer_register(SEND_DELAY_MS, self, on_send_timer);

    return 1;
  }

  case CTUI_KEY_ENTER:
    send_zones(view);
    tell(view, "save");
    return 1;
  case CTUI_KEY_ESC:
    /* a move still waiting to go out would undo the revert */
    cancel_send(view);
    view->changed = 0;
    tell(view, "revert");
    return 1;
  case CTUI_KEY_CHAR:
    if (keypress->ch == 'q' || keypress->ch == 0x03) {
      send_zones(view);
      tell(view, "close");
      return 1;
    }

    return 0;
  default:
    return 0;
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_LAYOUTVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  double cell_w;
  double cell_h;
  cell_size(view, self, &cell_w, &cell_h);

  int in = ctui_widget_contains(self, mouse->row, mouse->col);
  int h = in ? ctui_wm_layoutview_hit(view, (mouse->col + 0.5) * cell_w,
                                      (mouse->row + 0.5) * cell_h,
                                      cell_w > cell_h ? cell_w : cell_h)
             : -1;
  /* the pointer's shape: a handle's way to move (the dragged one's) */
  const CTUI_WM_LHANDLE *under = view->dragging ? &view->drag_handle
                                 : h >= 0       ? &view->handles[h]
                                                : NULL;

  if (under) {
    ctui_pointer_shape(under->vertical ? "ew-resize" : "ns-resize");
  }

  if (mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0 && in) {
    pick(view, h);
    if (h >= 0) {
      view->dragging = 1;
      view->drag_col = mouse->col;
      view->drag_row = mouse->row;
      view->drag_handle = view->handles[h];
      memcpy(view->drag_base, view->zones, sizeof view->drag_base);
    }

    ctui_wm_layoutview_update(view);
    return 1;
  }

  if (!view->dragging) {
    return 0;
  }

  if (mouse->action == CTUI_MOUSE_MOTION ||
      mouse->action == CTUI_MOUSE_RELEASE) {
    double delta = view->drag_handle.vertical
                       ? (mouse->col - view->drag_col) * cell_w
                       : (mouse->row - view->drag_row) * cell_h;
    memcpy(view->zones, view->drag_base, sizeof view->zones);
    CTUI_WM_LHANDLE handle = view->drag_handle;

    if (ctui_wm_layout_move(view->zones, view->count, &handle,
                            (int)lround(delta), view->st.w, view->st.h,
                            16) != 0) {
      view->changed = 1;
    }

    ctui_wm_layoutview_update(view);
  }

  if (mouse->action == CTUI_MOUSE_RELEASE) {
    view->dragging = 0;
    send_zones(view);
  }

  return 1;
}

/* --- drawing --- */

static void put_centered(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         int col, const char *text, unsigned char fg) {
  int w = ctui_utf8_width(text);
  int col_at = col - w / 2;

  col_at = col_at < 0 ? 0 : col_at + w > self->w ? self->w - w : col_at;
  if (row >= 0 && row < self->h && col_at >= 0) {
    ctui_widget_puts(self, comp, row, col_at, text, fg, CTUI_COLOR_DEFAULT);
  }
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_LAYOUTVIEW *view = self->widget_data;
  if (!view->have_state) {
    put_centered(self, comp, self->h / 2, self->w / 2,
                 "layout: waiting for the supervisor...", CTUI_COLOR_WHITE);
    return;
  }

  ctui_wm_backdrop_draw(&view->lines, self, comp);
  double cell_w;
  double cell_h;
  cell_size(view, self, &cell_w, &cell_h);

  int sel = picked(view);
  for (int i = 0; i < view->count; i++) {
    const CTUI_WM_LZONE *z = &view->zones[i];
    int moving = 0;

    for (int member_at = 0; sel >= 0 && member_at < view->handles[sel].count;
         member_at++) {
      moving |= view->handles[sel].m[member_at].zone == i;
    }

    int row = (int)((z->y + z->h / 2.0) / cell_h);
    int col = (int)((z->x + z->w / 2.0) / cell_w);
    char size[64];
    snprintf(size, sizeof size, "%d x %d @ %d,%d", z->w, z->h, z->x, z->y);
    unsigned char fg = moving ? CTUI_COLOR_YELLOW : CTUI_COLOR_WHITE;

    /* a strip one row high gets its name and size on one line */
    if (z->h < 2 * cell_h) {
      char both[160];
      snprintf(both, sizeof both, "%s  %s", z->name, size);
      put_centered(self, comp, row, col, both, fg);
    }

    else {
      put_centered(self, comp, row, col, z->name, fg);
      put_centered(self, comp, row + 1, col, size, fg);
    }
  }

  char help[256];
  snprintf(help, sizeof help,
           " layout%s: drag a line | Tab: next | arrows: 1 px, shift: 10 | "
           "Enter: save | Esc: discard | q: leave ",
           view->st.unsaved || view->changed ? " (unsaved)" : "");
  put_centered(self, comp, self->h / 2 + 3, self->w / 2, help, CTUI_COLOR_CYAN);
}

static void setup(CTUI_WIDGET *self) {
  CTUI_WM_LAYOUTVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){.role = view->role,
                                 .widget = self,
                                 .on_message = on_message,
                                 .userdata = view};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* drags, the handles' shapes */
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&view->conn);

  if (!ctui_wm_hubconn_connected(&view->conn)) {
    ctui_app_quit();
  }
}

CTUI_WIDGET *ctui_wm_layoutview_new(const CTUI_WM_CONFIG *config,
                                    const char *screen) {
  CTUI_WM_LAYOUTVIEW *view = calloc(1, sizeof(*view));
  snprintf(view->screen, sizeof view->screen, "%s", screen);
  snprintf(view->role, sizeof view->role, "layout:%s", screen);
  view->sel_zone = -1;
  /* the backdrop's idea of facing zones, so its lines and the handles
   * agree */
  view->gap = 64;
  const CTUI_WM_ZONE *backdrop_zone =
      ctui_wm_config_find(config, screen, "backdrop");

  if (backdrop_zone && backdrop_zone->backdrop) {
    view->gap = ctui_json_int(ctui_json_get(backdrop_zone->content, "gap"), 64);
  }

  memcpy(view->lines.rgb, LINE_RGB, 3);
  memcpy(view->lines.hl_rgb, PICK_RGB, 3);
  view->lines.width = 2;
  view->lines.hl_width = 4;
  view->lines.scale = 1;
  snprintf(view->lines.dir, sizeof view->lines.dir, "%s",
           ctui_wm_runtime_dir());
  snprintf(view->lines.name, sizeof view->lines.name, "layout-%s", screen);
  CTUI_WIDGET *widget = malloc(sizeof(*widget));

  *widget = ctui_widget_make(0, 0, 0, 0, view, render, NULL);
  ctui_wm_after_init(widget, setup);
  return widget;
}
