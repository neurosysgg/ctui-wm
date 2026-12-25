/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/volview.h"

#include "base/winsize.h"

#include "look/drawn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define GLYPH_SINK "🔊"
#define GLYPH_SINK_MUTED "🔇"
#define GLYPH_SOURCE "🎤"
#define GLYPH_STREAM "♪"

enum { LIST_SINKS, LIST_SOURCES, LIST_STREAMS };

static const char *const g_kind[] = {"sink", "source", "stream"};

CTUI_WM_VOLVIEW ctui_wm_volview_make(void) {
  return (CTUI_WM_VOLVIEW){.fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .bar_fg = CTUI_COLOR_CYAN,
                           .mute_fg = CTUI_COLOR_RED,
                           .empty = "no audio",
                           .show = {"output", "input", "streams"},
                           .show_count = 3,
                           .step = 5,
                           .max = 100,
                           .conn = {.fd = -1}};
}

void ctui_wm_volview_clear(CTUI_WM_VOLVIEW *view) {
  for (int list_at = 0; list_at < 3; list_at++) {
    CTUI_WM_VOLVIEW_LIST *list = &view->lists[list_at];
    for (int i = 0; i < list->count; i++) {
      free(list->items[i].key);
      free(list->items[i].label);
      free(list->items[i].detail);
    }

    free(list->items);
    *list = (CTUI_WM_VOLVIEW_LIST){0};
  }

  view->loaded = 0;
}

static void load_list(CTUI_WM_VOLVIEW_LIST *list, const CTUI_JSON *arr,
                      int streams) {
  if (!arr || arr->type != CTUI_JSON_ARRAY || !arr->count) {
    return;
  }

  list->items = calloc((size_t)arr->count, sizeof *list->items);
  for (int i = 0; i < arr->count; i++) {
    const CTUI_JSON *json = &arr->items[i];
    char key[32];

    if (streams) {
      snprintf(key, sizeof key, "%u",
               ctui_json_uint(ctui_json_get(json, "index"), 0));
    }

    CTUI_WM_VOLVIEW_ITEM *item = &list->items[list->count++];
    item->key =
        strdup(streams ? key : ctui_json_str(ctui_json_get(json, "name"), ""));
    item->label = strdup(ctui_json_str(ctui_json_get(json, "label"), ""));
    item->detail = strdup(ctui_json_str(ctui_json_get(json, "detail"), ""));
    item->percent = ctui_json_int(ctui_json_get(json, "percent"), 0);
    item->mute = ctui_json_bool(ctui_json_get(json, "mute"), 0);
    item->is_default = ctui_json_bool(ctui_json_get(json, "default"), 0);
  }
}

int ctui_wm_volview_load(CTUI_WM_VOLVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *value = ctui_json_get(msg, "volume");
  if (!value || value->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  ctui_wm_volview_clear(view);
  view->loaded = ctui_json_bool(ctui_json_get(value, "loaded"), 0);
  load_list(&view->lists[LIST_SINKS], ctui_json_get(value, "sinks"), 0);
  load_list(&view->lists[LIST_SOURCES], ctui_json_get(value, "sources"), 0);
  load_list(&view->lists[LIST_STREAMS], ctui_json_get(value, "streams"), 1);

  return 1;
}

/* the default device of a list (-1: none) */
static int default_of(const CTUI_WM_VOLVIEW_LIST *list) {
  for (int i = 0; i < list->count; i++) {
    if (list->items[i].is_default) {
      return i;
    }
  }

  return -1;
}

static void add_hit(CTUI_WM_VOLVIEW *view, int row, int col0, int col1,
                    CTUI_WM_VOLVIEW_WHAT what, int list, int item) {
  if (view->hit_count < CTUI_WM_VOLVIEW_MAX_HITS && col1 > col0) {
    view->hits[view->hit_count++] = (CTUI_WM_VOLVIEW_HIT){.row = row,
                                                          .col0 = col0,
                                                          .col1 = col1,
                                                          .what = what,
                                                          .list = list,
                                                          .item = item};
  }
}

static const char *glyph(int list, const CTUI_WM_VOLVIEW_ITEM *item) {
  if (list == LIST_SINKS) {
    return item->mute ? GLYPH_SINK_MUTED : GLYPH_SINK;
  }

  return list == LIST_SOURCES ? GLYPH_SOURCE : GLYPH_STREAM;
}

/* "45%" or "mute", into out */
static void level(const CTUI_WM_VOLVIEW_ITEM *item, char *out, size_t cap) {
  if (item->mute) {
    snprintf(out, cap, "mute");
  }

  else {
    snprintf(out, cap, "%d%%", item->percent);
  }
}

/* 🔊 ━━━━━━──── 45%: the glyph in a 2-column cell, the level
 * right-aligned in a field as wide as "max%", the bar in between */
static void put_bar_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        CTUI_WM_VOLVIEW *view, int row, int list, int item) {
  const CTUI_WM_VOLVIEW_ITEM *volview_item = &view->lists[list].items[item];
  unsigned char tone = volview_item->mute ? view->mute_fg : view->fg;
  static const CTUI_LOOK_PICTO pictos[] = {
      CTUI_LOOK_PICTO_SPEAKER, CTUI_LOOK_PICTO_MIC, CTUI_LOOK_PICTO_NOTE};

  ctui_drawn_picto(self, comp, row, 0, pictos[list], volview_item->percent,
                   view->max, volview_item->mute, glyph(list, volview_item), 2,
                   tone, view->bg);
  add_hit(view, row, 0, 2, CTUI_WM_VOLVIEW_MUTE, list, item);
  char level_text[16];
  char widest[16];

  level(volview_item, level_text, sizeof level_text);
  snprintf(widest, sizeof widest, "%d%%", view->max);
  int len = (int)strlen(widest) > 4 ? (int)strlen(widest) : 4;
  int text_len = (int)strlen(level_text);

  if (self->w >= 3 + len) {
    ctui_widget_puts_cut(
        self, comp, row, self->w - text_len, level_text, text_len,
        volview_item->mute ? view->mute_fg : view->dim_fg, view->bg);
  }

  int bar0 = 3;
  int bar = self->w - bar0 - len - 1;

  if (bar >= 3) {
    int pct =
        volview_item->percent < view->max ? volview_item->percent : view->max;
    int filled = (int)((double)bar * pct / view->max + 0.5);
    CTUI_LOOK_CONTROL slider = {.kind = CTUI_LOOK_CTL_SLIDER,
                                .value = pct,
                                .max = view->max,
                                .flags =
                                    volview_item->mute ? CTUI_LOOK_CTL_OFF : 0};
    int drawn = ctui_drawn_or_text(self, comp, row, bar0, &slider, bar, NULL,
                                   bar, view->fg, view->bg);

    for (int i = 0; i < bar && !drawn; i++) {
      ctui_widget_puts(self, comp, row, bar0 + i, i < filled ? "━" : "─",
                       i < filled && !volview_item->mute ? view->bar_fg
                                                         : view->dim_fg,
                       view->bg);
    }

    add_hit(view, row, bar0, bar0 + bar, CTUI_WM_VOLVIEW_BAR, list, item);
  }

  add_hit(view, row, 0, self->w, CTUI_WM_VOLVIEW_ENTRY, list, item);
}

/* the name row: a device's name (clickable when there's another device
 * to switch to), or "application · media" */
static void put_label_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_VOLVIEW *view, int row, int list, int item) {
  const CTUI_WM_VOLVIEW_ITEM *volview_item = &view->lists[list].items[item];
  int w = ctui_widget_puts_cut(self, comp, row, 0, volview_item->label, self->w,
                               view->fg, view->bg);

  if (list != LIST_STREAMS && view->lists[list].count > 1) {
    add_hit(view, row, 0, w, CTUI_WM_VOLVIEW_CYCLE, list, item);
  }

  if (volview_item->detail[0] && w + 3 < self->w) {
    w += ctui_widget_puts_cut(self, comp, row, w, " · ", 3, view->dim_fg,
                              view->bg);
    ctui_widget_puts_cut(self, comp, row, w, volview_item->detail, self->w - w,
                         view->dim_fg, view->bg);
  }

  add_hit(view, row, 0, self->w, CTUI_WM_VOLVIEW_ENTRY, list, item);
}

/* what "show" entry i covers: a list and its items [*from, *to) */
static int entry_items(const CTUI_WM_VOLVIEW *view, const char *what, int *from,
                       int *to) {
  if (strcmp(what, "streams") == 0) {
    *from = 0;
    *to = view->lists[LIST_STREAMS].count;
    return LIST_STREAMS;
  }

  int list = strcmp(what, "input") == 0 ? LIST_SOURCES : LIST_SINKS;
  int default_at = default_of(&view->lists[list]);

  *from = default_at;
  *to = default_at < 0 ? default_at : default_at + 1;
  return list;
}

void ctui_wm_volview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_VOLVIEW *view = self->widget_data;
  view->hit_count = 0;
  view->x = self->x;
  view->y = self->y;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  if (!view->loaded) {
    ctui_widget_puts_cut(self, comp, (self->h - 1) / 2 * (self->h < 3), 0,
                         view->empty, self->w, view->dim_fg, view->bg);
    return;
  }

  if (self->h < 2) {
    /* 🔊 45%  🎤 30% */
    int col = 0;
    for (int section_at = 0; section_at < view->show_count; section_at++) {
      int from;
      int to;
      int list = entry_items(view, view->show[section_at], &from, &to);

      for (int i = from; list != LIST_STREAMS && i < to; i++) {
        const CTUI_WM_VOLVIEW_ITEM *item = &view->lists[list].items[i];
        int first_col = col;

        col += col ? 2 : 0;
        col += ctui_drawn_picto(
            self, comp, 0, col,
            list == LIST_SINKS ? CTUI_LOOK_PICTO_SPEAKER : CTUI_LOOK_PICTO_MIC,
            item->percent, 100, item->mute, glyph(list, item), self->w - col,
            item->mute ? view->mute_fg : view->fg, view->bg);
        char level_text[16];

        level(item, level_text, sizeof level_text);
        col += 1;
        col += ctui_widget_puts_cut(
            self, comp, 0, col, level_text, self->w - col,
            item->mute ? view->mute_fg : view->dim_fg, view->bg);
        add_hit(view, 0, first_col, col, CTUI_WM_VOLVIEW_MUTE, list, i);
      }
    }

    return;
  }

  int row = 0;
  for (int section_at = 0; section_at < view->show_count; section_at++) {
    int from;
    int to;
    int list = entry_items(view, view->show[section_at], &from, &to);

    for (int i = from; i < to && row + 2 <= self->h; i++) {
      put_label_row(self, comp, view, row++, list, i);
      put_bar_row(self, comp, view, row++, list, i);
    }
  }
}

/* the level at col on a bar spanning hit's columns, clamped */
static int bar_value(const CTUI_WM_VOLVIEW *view,
                     const CTUI_WM_VOLVIEW_HIT *hit, int col) {
  int count = hit->col1 - hit->col0;
  col = col < hit->col0 ? hit->col0 : col >= hit->col1 ? hit->col1 - 1 : col;
  return count > 1
             ? (int)((double)(col - hit->col0) * view->max / (count - 1) + 0.5)
             : view->max;
}

static void command(const CTUI_WM_VOLVIEW *view, const char *action, int list,
                    const char *key, int value, char *out, size_t cap) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf,
                  "{\"cmd\":\"volume\",\"action\":\"%s\",\"kind\":\"%s\","
                  "\"value\":%d,\"max\":%d,\"key\":",
                  action, g_kind[list], value, view->max);
  ctui_json_quote(&buf, key);
  ctui_buf_add(&buf, "}", 1);
  ctui_buf_move(&buf, out, cap);
}

int ctui_wm_volview_drag(CTUI_WM_VOLVIEW *view, int action, int row, int col,
                         char *out, size_t cap) {
  if (action == CTUI_MOUSE_PRESS) {
    free(view->drag_key);
    view->drag_key = NULL;

    for (int h = 0; h < view->hit_count; h++) {
      const CTUI_WM_VOLVIEW_HIT *hit = &view->hits[h];
      if (hit->what == CTUI_WM_VOLVIEW_BAR && row == hit->row &&
          col >= hit->col0 && col < hit->col1) {
        view->drag = *hit;
        view->drag_key = strdup(view->lists[hit->list].items[hit->item].key);
        view->drag_value = bar_value(view, hit, col);
      }
    }

    return 0;
  }

  if (action == CTUI_MOUSE_RELEASE) {
    free(view->drag_key);
    view->drag_key = NULL;
    return 0;
  }

  if (action != CTUI_MOUSE_MOTION || !view->drag_key) {
    return 0;
  }

  int value = bar_value(view, &view->drag, col);
  if (value == view->drag_value) {
    return 0;
  }

  view->drag_value = value;
  command(view, "set", view->drag.list, view->drag_key, value, out, cap);
  return 1;
}

int ctui_wm_volview_mouse(const CTUI_WM_VOLVIEW *view, int row, int col,
                          int button, int wheel, char *out, size_t cap) {
  for (int h = 0; h < view->hit_count; h++) {
    const CTUI_WM_VOLVIEW_HIT *hit = &view->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }

    const CTUI_WM_VOLVIEW_LIST *list = &view->lists[hit->list];
    const char *key = list->items[hit->item].key;
    const char *action = NULL;
    int value = 0;

    if (wheel) {
      action = "step";
      value = wheel * view->step;
    }

    else if (button == 1 ||
             (button == 0 && hit->what == CTUI_WM_VOLVIEW_MUTE)) {
      action = "mute";
    }

    else if (button == 0 && hit->what == CTUI_WM_VOLVIEW_BAR) {
      action = "set";
      value = bar_value(view, hit, col);
    }

    else if (button == 0 && hit->what == CTUI_WM_VOLVIEW_CYCLE && view->zone) {
      /* the device list, opened under the name */
      CTUI_BUF buf = {0};
      ctui_buf_printf(&buf,
                      "{\"cmd\":\"volume\",\"action\":\"menu\","
                      "\"kind\":\"%s\",\"zone\":",
                      g_kind[hit->list]);
      ctui_json_quote(&buf, view->zone);
      ctui_buf_printf(&buf,
                      ",\"col\":%d,\"row\":%d,\"cols\":%d,\"rows\":%d,"
                      "\"xpixel\":%d,\"ypixel\":%d}",
                      view->x + hit->col0, view->y + row, view->cols,
                      view->lines, view->xpixel, view->ypixel);
      ctui_buf_move(&buf, out, cap);

      return 1;
    }

    else if (button == 0 && hit->what == CTUI_WM_VOLVIEW_CYCLE) {
      action = "default";
      key = list->items[(hit->item + 1) % list->count].key;
    }

    else {
      /* a left click on the rest of the entry: try the next hit */
      continue;
    }

    command(view, action, hit->list, key, value, out, cap);
    return 1;
  }

  return 0;
}

/* the pointer's shape: a bar grabbed (held while dragged), a hand on
 * what a click works, the arrow on a name (its wheel) */
static void pointer(const CTUI_WM_VOLVIEW *view, const CTUI_WIDGET *self,
                    const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (view->drag_key) {
    ctui_pointer_shape("grabbing");
    return;
  }

  int row = mouse->row - self->y;
  int col = mouse->col - self->x;

  for (int h = 0; ctui_widget_contains(self, mouse->row, mouse->col) &&
                  h < view->hit_count;
       h++) {
    const CTUI_WM_VOLVIEW_HIT *hit = &view->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1 &&
        hit->what != CTUI_WM_VOLVIEW_ENTRY) {
      ctui_pointer_shape(hit->what == CTUI_WM_VOLVIEW_BAR ? "grab" : "pointer");
    }
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_VOLVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];

  if (mouse->action == CTUI_MOUSE_MOTION && mouse->button < 0) {
    pointer(view, self, mouse);
    return 0;
  }

  /* a drag follows the pointer outside the widget too */
  if ((mouse->button == 0 && (mouse->action == CTUI_MOUSE_PRESS ||
                              mouse->action == CTUI_MOUSE_MOTION)) ||
      mouse->action == CTUI_MOUSE_RELEASE) {
    if (ctui_wm_volview_drag(view, mouse->action, mouse->row - self->y,
                             mouse->col - self->x, cmd, sizeof cmd)) {
      ctui_wm_hubconn_send(&view->conn, cmd);
    }
  }

  pointer(view, self, mouse);
  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  struct winsize size;
  if (mouse->action == CTUI_MOUSE_PRESS && ctui_wm_winsize(&size) == 0) {
    view->cols = size.ws_col;
    view->lines = size.ws_row;
    view->xpixel = size.ws_xpixel;
    view->ypixel = size.ws_ypixel;
  }

  int wheel = mouse->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : mouse->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                        : 0;
  if (!wheel && mouse->action != CTUI_MOUSE_PRESS) {
    return 0;
  }

  if (ctui_wm_volview_mouse(view, mouse->row - self->y, mouse->col - self->x,
                            mouse->button, wheel, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_VOLVIEW *view = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_volview_clear(view);
    return 1;
  }

  return ctui_wm_volview_load(view, msg);
}

void ctui_wm_volview_setup(CTUI_WIDGET *self) {
  CTUI_WM_VOLVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "volume", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* drags, the pointer's shape */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&view->conn);
}
