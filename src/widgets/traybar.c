/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/traybar.h"

#include "base/winsize.h"

#include "look/icon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

void ctui_wm_traybar_clear(CTUI_WM_TRAYBAR *traybar) {
  for (int i = 0; i < traybar->count; i++) {
    free(traybar->items[i].key);
    free(traybar->items[i].label);
    free(traybar->items[i].icon);
  }

  free(traybar->items);
  traybar->items = NULL;
  traybar->count = 0;
}

int ctui_wm_traybar_load(CTUI_WM_TRAYBAR *traybar, const CTUI_JSON *msg) {
  const CTUI_JSON *list = ctui_json_get(msg, "tray");
  if (!list || list->type != CTUI_JSON_ARRAY) {
    return 0;
  }

  ctui_wm_traybar_clear(traybar);
  traybar->items =
      calloc((size_t)(list->count ? list->count : 1), sizeof *traybar->items);

  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *json = &list->items[i];
    const char *key = ctui_json_str(ctui_json_get(json, "key"), NULL);

    if (!key) {
      continue;
    }

    const char *id = ctui_json_str(ctui_json_get(json, "id"), "");
    const char *label = ctui_json_str(ctui_json_get(json, "title"), "");

    if (!*label) {
      label = *id ? id : key;
    }

    const CTUI_JSON *named = *id ? ctui_json_get(traybar->labels, id) : NULL;
    if (named) {
      label = ctui_json_str(named, label);
      if (!*label) {
        continue;
      }
    }

    const char *status = ctui_json_str(ctui_json_get(json, "status"), "");
    CTUI_WM_TRAYBAR_ITEM *item = &traybar->items[traybar->count++];

    item->key = strdup(key);
    item->label = strdup(label);
    item->icon = strdup(ctui_json_str(ctui_json_get(json, "icon_path"), ""));
    item->attention = strcmp(status, "NeedsAttention") == 0;
    item->passive = strcmp(status, "Passive") == 0;
  }

  return 1;
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_TRAYBAR *traybar);

void ctui_wm_traybar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_TRAYBAR *traybar = self->widget_data;
  traybar->hit_count = 0;
  traybar->x = self->x;
  ctui_drawn_under_begin(&traybar->under);

  if (self->w > 0 && self->h > 0) {
    render(self, comp, traybar);
  }

  ctui_drawn_under_end(&traybar->under);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_TRAYBAR *traybar) {
  /* in a look, a column of the well's room each side */
  int pad = traybar->well && ctui_drawn_on() ? 1 : 0;
  /* lay out first (widths), then place: right alignment needs the total */
  int widths[CTUI_WM_TRAYBAR_MAX_HITS];
  int shown[CTUI_WM_TRAYBAR_MAX_HITS];
  unsigned int ids[CTUI_WM_TRAYBAR_MAX_HITS];
  int number = 0;
  int total = 0;

  for (int i = 0; i < traybar->count && number < CTUI_WM_TRAYBAR_MAX_HITS;
       i++) {
    const CTUI_WM_TRAYBAR_ITEM *item = &traybar->items[i];
    if (item->passive && !traybar->show_passive) {
      continue;
    }

    int w;
    unsigned int id = traybar->icons ? ctui_icon_id(item->icon) : 0;

    if (id) {
      w = CTUI_ICON_COLS;
    }

    else {
      w = ctui_utf8_width(item->label);
      w = w < traybar->max_width ? w : traybar->max_width;
    }

    if (total + (number ? 1 : 0) + w + 2 * pad > self->w) {
      break; /* whatever doesn't fit is left out whole */
    }

    total += (number ? 1 : 0) + w;
    widths[number] = w;
    ids[number] = id;
    shown[number++] = i;
  }

  int row = (self->h - 1) / 2;
  int col = traybar->align_right ? self->w - total - pad : pad;

  if (pad && number) {
    CTUI_LOOK_CONTROL well = {.kind = CTUI_LOOK_CTL_PANEL};
    ctui_drawn_under(&traybar->under, self, row, col - 1, &well, total + 2);
  }

  for (int k = 0; k < number; k++) {
    const CTUI_WM_TRAYBAR_ITEM *item = &traybar->items[shown[k]];
    if (ids[k]) {
      ctui_icon_put(self, comp, row, col, ids[k], traybar->bg);
    }

    else {
      ctui_widget_puts_cut(
          self, comp, row, col, item->label, widths[k],
          item->attention ? traybar->attention_fg : traybar->fg, traybar->bg);
    }

    traybar->hits[traybar->hit_count++] = (CTUI_WM_TRAYBAR_HIT){
        .col0 = col, .col1 = col + widths[k], .item = shown[k]};
    col += widths[k] + 1;
  }
}

int ctui_wm_traybar_click(const CTUI_WM_TRAYBAR *traybar, int col,
                          CTUI_MOUSE_ACTION action, int button, char *out,
                          size_t cap) {
  static const char *const buttons[] = {"activate", "secondary", "context"};
  const char *what;
  int delta = 0;

  if (action == CTUI_MOUSE_SCROLL_UP || action == CTUI_MOUSE_SCROLL_DOWN) {
    what = "scroll";
    delta = action == CTUI_MOUSE_SCROLL_UP ? 120 : -120;
  }

  else if (action == CTUI_MOUSE_PRESS && button >= 0 && button <= 2) {
    what = buttons[button];
  }

  else {
    return 0;
  }

  for (int h = 0; h < traybar->hit_count; h++) {
    const CTUI_WM_TRAYBAR_HIT *hit = &traybar->hits[h];
    if (col < hit->col0 || col >= hit->col1) {
      continue;
    }

    CTUI_BUF buf = {0};
    ctui_buf_add(&buf, "{\"cmd\":\"tray\",\"key\":", 20);
    ctui_json_quote(&buf, traybar->items[hit->item].key);
    ctui_buf_printf(&buf, ",\"action\":\"%s\",\"delta\":%d", what, delta);

    if (traybar->zone) {
      ctui_buf_add(&buf, ",\"zone\":", 8);
      ctui_json_quote(&buf, traybar->zone);
      ctui_buf_printf(&buf,
                      ",\"col\":%d,\"cols\":%d,\"rows\":%d,\"xpixel\":%d,"
                      "\"ypixel\":%d",
                      traybar->x + hit->col0, traybar->cols, traybar->rows,
                      traybar->xpixel, traybar->ypixel);
    }

    ctui_buf_add(&buf, "}", 1);
    return ctui_buf_move(&buf, out, cap);
  }

  return 0;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_TRAYBAR *traybar = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (mouse->action == CTUI_MOUSE_MOTION) {
    /* an item under it: the hand */
    if (mouse->button < 0 &&
        ctui_wm_traybar_click(traybar, mouse->col - self->x, CTUI_MOUSE_PRESS,
                              0, cmd, sizeof cmd)) {
      ctui_pointer_shape("pointer");
    }

    return 0;
  }

  struct winsize size;
  if (ctui_wm_winsize(&size) == 0) {
    traybar->cols = size.ws_col;
    traybar->rows = size.ws_row;
    traybar->xpixel = size.ws_xpixel;
    traybar->ypixel = size.ws_ypixel;
  }

  if (ctui_wm_traybar_click(traybar, mouse->col - self->x, mouse->action,
                            mouse->button, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&traybar->conn, cmd);
  }

  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_TRAYBAR *traybar = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_traybar_clear(traybar);
    return 1;
  }

  return ctui_wm_traybar_load(traybar, msg);
}

void ctui_wm_traybar_setup(CTUI_WIDGET *self) {
  CTUI_WM_TRAYBAR *traybar = self->widget_data;
  traybar->conn = (CTUI_WM_HUBCONN){
      .role = "tray", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand over an item */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&traybar->conn);
}
