/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/traybar.h"

#include "look/icon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

CTUI_WM_TRAYBAR ctui_wm_traybar_make(void) {
  return (CTUI_WM_TRAYBAR){.max_width = 12,
                           .fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .attention_fg = CTUI_COLOR_RED,
                           .icons = 1,
                           .well = 1,
                           .conn = {.fd = -1}};
}

void ctui_wm_traybar_clear(CTUI_WM_TRAYBAR *tb) {
  for (int i = 0; i < tb->count; i++) {
    free(tb->items[i].key);
    free(tb->items[i].label);
    free(tb->items[i].icon);
  }
  free(tb->items);
  tb->items = NULL;
  tb->count = 0;
}

int ctui_wm_traybar_load(CTUI_WM_TRAYBAR *tb, const CTUI_JSON *msg) {
  const CTUI_JSON *list = ctui_json_get(msg, "tray");
  if (!list || list->type != CTUI_JSON_ARRAY) {
    return 0;
  }
  ctui_wm_traybar_clear(tb);
  tb->items =
      calloc((size_t)(list->count ? list->count : 1), sizeof *tb->items);
  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *j = &list->items[i];
    const char *key = ctui_json_str(ctui_json_get(j, "key"), NULL);
    if (!key) {
      continue;
    }
    const char *id = ctui_json_str(ctui_json_get(j, "id"), "");
    const char *label = ctui_json_str(ctui_json_get(j, "title"), "");
    if (!*label) {
      label = *id ? id : key;
    }
    const CTUI_JSON *named = *id ? ctui_json_get(tb->labels, id) : NULL;
    if (named) {
      label = ctui_json_str(named, label);
      if (!*label) {
        continue;
      }
    }
    const char *status = ctui_json_str(ctui_json_get(j, "status"), "");
    CTUI_WM_TRAYBAR_ITEM *item = &tb->items[tb->count++];
    item->key = strdup(key);
    item->label = strdup(label);
    item->icon = strdup(ctui_json_str(ctui_json_get(j, "icon_path"), ""));
    item->attention = strcmp(status, "NeedsAttention") == 0;
    item->passive = strcmp(status, "Passive") == 0;
  }
  return 1;
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_TRAYBAR *tb);

void ctui_wm_traybar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_TRAYBAR *tb = self->widget_data;
  tb->hit_count = 0;
  tb->x = self->x;
  ctui_drawn_under_begin(&tb->under);
  if (self->w > 0 && self->h > 0) {
    render(self, comp, tb);
  }
  ctui_drawn_under_end(&tb->under);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_TRAYBAR *tb) {
  /* in a look, a column of the well's room each side */
  int pad = tb->well && ctui_drawn_on() ? 1 : 0;
  /* lay out first (widths), then place: right alignment needs the total */
  int widths[CTUI_WM_TRAYBAR_MAX_HITS];
  int shown[CTUI_WM_TRAYBAR_MAX_HITS];
  unsigned int ids[CTUI_WM_TRAYBAR_MAX_HITS];
  int n = 0, total = 0;
  for (int i = 0; i < tb->count && n < CTUI_WM_TRAYBAR_MAX_HITS; i++) {
    const CTUI_WM_TRAYBAR_ITEM *item = &tb->items[i];
    if (item->passive && !tb->show_passive) {
      continue;
    }
    int w;
    unsigned int id = tb->icons ? ctui_icon_id(item->icon) : 0;
    if (id) {
      w = CTUI_ICON_COLS;
    } else {
      w = ctui_utf8_width(item->label);
      w = w < tb->max_width ? w : tb->max_width;
    }
    if (total + (n ? 1 : 0) + w + 2 * pad > self->w) {
      break; /* whatever doesn't fit is left out whole */
    }
    total += (n ? 1 : 0) + w;
    widths[n] = w;
    ids[n] = id;
    shown[n++] = i;
  }
  int row = (self->h - 1) / 2;
  int col = tb->align_right ? self->w - total - pad : pad;
  if (pad && n) {
    CTUI_LOOK_CONTROL well = {.kind = CTUI_LOOK_CTL_PANEL};
    ctui_drawn_under(&tb->under, self, row, col - 1, &well, total + 2);
  }
  for (int k = 0; k < n; k++) {
    const CTUI_WM_TRAYBAR_ITEM *item = &tb->items[shown[k]];
    if (ids[k]) {
      ctui_icon_put(self, comp, row, col, ids[k], tb->bg);
    } else {
      ctui_widget_puts_cut(self, comp, row, col, item->label, widths[k],
                           item->attention ? tb->attention_fg : tb->fg, tb->bg);
    }
    tb->hits[tb->hit_count++] = (CTUI_WM_TRAYBAR_HIT){
        .col0 = col, .col1 = col + widths[k], .item = shown[k]};
    col += widths[k] + 1;
  }
}

int ctui_wm_traybar_click(const CTUI_WM_TRAYBAR *tb, int col,
                          CTUI_MOUSE_ACTION action, int button, char *out,
                          size_t cap) {
  static const char *const buttons[] = {"activate", "secondary", "context"};
  const char *what;
  int delta = 0;
  if (action == CTUI_MOUSE_SCROLL_UP || action == CTUI_MOUSE_SCROLL_DOWN) {
    what = "scroll";
    delta = action == CTUI_MOUSE_SCROLL_UP ? 120 : -120;
  } else if (action == CTUI_MOUSE_PRESS && button >= 0 && button <= 2) {
    what = buttons[button];
  } else {
    return 0;
  }
  for (int h = 0; h < tb->hit_count; h++) {
    const CTUI_WM_TRAYBAR_HIT *hit = &tb->hits[h];
    if (col < hit->col0 || col >= hit->col1) {
      continue;
    }
    CTUI_BUF b = {0};
    ctui_buf_add(&b, "{\"cmd\":\"tray\",\"key\":", 20);
    ctui_json_quote(&b, tb->items[hit->item].key);
    ctui_buf_printf(&b, ",\"action\":\"%s\",\"delta\":%d", what, delta);
    if (tb->zone) {
      ctui_buf_add(&b, ",\"zone\":", 8);
      ctui_json_quote(&b, tb->zone);
      ctui_buf_printf(&b,
                      ",\"col\":%d,\"cols\":%d,\"rows\":%d,\"xpixel\":%d,"
                      "\"ypixel\":%d",
                      tb->x + hit->col0, tb->cols, tb->rows, tb->xpixel,
                      tb->ypixel);
    }
    ctui_buf_add(&b, "}", 1);
    return ctui_buf_move(&b, out, cap);
  }
  return 0;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_TRAYBAR *tb = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (m->action == CTUI_MOUSE_MOTION) { /* an item under it: the hand */
    if (m->button < 0 &&
        ctui_wm_traybar_click(tb, m->col - self->x, CTUI_MOUSE_PRESS, 0, cmd,
                              sizeof cmd)) {
      ctui_pointer_shape("pointer");
    }
    return 0;
  }
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
    tb->cols = ws.ws_col;
    tb->rows = ws.ws_row;
    tb->xpixel = ws.ws_xpixel;
    tb->ypixel = ws.ws_ypixel;
  }
  if (ctui_wm_traybar_click(tb, m->col - self->x, m->action, m->button, cmd,
                            sizeof cmd)) {
    ctui_wm_hubconn_send(&tb->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_TRAYBAR *tb = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_traybar_clear(tb);
    return 1;
  }
  return ctui_wm_traybar_load(tb, msg);
}

void ctui_wm_traybar_setup(CTUI_WIDGET *self) {
  CTUI_WM_TRAYBAR *tb = self->widget_data;
  tb->conn = (CTUI_WM_HUBCONN){
      .role = "tray", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand over an item */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&tb->conn);
}
