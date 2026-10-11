/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/volview.h"

#include "look/drawn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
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

void ctui_wm_volview_clear(CTUI_WM_VOLVIEW *vv) {
  for (int l = 0; l < 3; l++) {
    CTUI_WM_VOLVIEW_LIST *list = &vv->lists[l];
    for (int i = 0; i < list->count; i++) {
      free(list->items[i].key);
      free(list->items[i].label);
      free(list->items[i].detail);
    }
    free(list->items);
    *list = (CTUI_WM_VOLVIEW_LIST){0};
  }
  vv->loaded = 0;
}

static void load_list(CTUI_WM_VOLVIEW_LIST *list, const CTUI_JSON *arr,
                      int streams) {
  if (!arr || arr->type != CTUI_JSON_ARRAY || !arr->count) {
    return;
  }
  list->items = calloc((size_t)arr->count, sizeof *list->items);
  for (int i = 0; i < arr->count; i++) {
    const CTUI_JSON *j = &arr->items[i];
    char key[32];
    if (streams) {
      snprintf(key, sizeof key, "%u",
               ctui_json_uint(ctui_json_get(j, "index"), 0));
    }
    CTUI_WM_VOLVIEW_ITEM *it = &list->items[list->count++];
    it->key =
        strdup(streams ? key : ctui_json_str(ctui_json_get(j, "name"), ""));
    it->label = strdup(ctui_json_str(ctui_json_get(j, "label"), ""));
    it->detail = strdup(ctui_json_str(ctui_json_get(j, "detail"), ""));
    it->percent = ctui_json_int(ctui_json_get(j, "percent"), 0);
    it->mute = ctui_json_bool(ctui_json_get(j, "mute"), 0);
    it->is_default = ctui_json_bool(ctui_json_get(j, "default"), 0);
  }
}

int ctui_wm_volview_load(CTUI_WM_VOLVIEW *vv, const CTUI_JSON *msg) {
  const CTUI_JSON *v = ctui_json_get(msg, "volume");
  if (!v || v->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  ctui_wm_volview_clear(vv);
  vv->loaded = ctui_json_bool(ctui_json_get(v, "loaded"), 0);
  load_list(&vv->lists[LIST_SINKS], ctui_json_get(v, "sinks"), 0);
  load_list(&vv->lists[LIST_SOURCES], ctui_json_get(v, "sources"), 0);
  load_list(&vv->lists[LIST_STREAMS], ctui_json_get(v, "streams"), 1);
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

static void add_hit(CTUI_WM_VOLVIEW *vv, int row, int col0, int col1,
                    CTUI_WM_VOLVIEW_WHAT what, int list, int item) {
  if (vv->hit_count < CTUI_WM_VOLVIEW_MAX_HITS && col1 > col0) {
    vv->hits[vv->hit_count++] = (CTUI_WM_VOLVIEW_HIT){.row = row,
                                                      .col0 = col0,
                                                      .col1 = col1,
                                                      .what = what,
                                                      .list = list,
                                                      .item = item};
  }
}

static const char *glyph(int list, const CTUI_WM_VOLVIEW_ITEM *it) {
  if (list == LIST_SINKS) {
    return it->mute ? GLYPH_SINK_MUTED : GLYPH_SINK;
  }
  return list == LIST_SOURCES ? GLYPH_SOURCE : GLYPH_STREAM;
}

/* "45%" or "mute", into out */
static void level(const CTUI_WM_VOLVIEW_ITEM *it, char *out, size_t cap) {
  if (it->mute) {
    snprintf(out, cap, "mute");
  } else {
    snprintf(out, cap, "%d%%", it->percent);
  }
}

/* 🔊 ━━━━━━──── 45%: the glyph in a 2-column cell, the level
 * right-aligned in a field as wide as "max%", the bar in between */
static void put_bar_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        CTUI_WM_VOLVIEW *vv, int row, int list, int item) {
  const CTUI_WM_VOLVIEW_ITEM *it = &vv->lists[list].items[item];
  unsigned char tone = it->mute ? vv->mute_fg : vv->fg;
  static const CTUI_LOOK_PICTO pictos[] = {
      CTUI_LOOK_PICTO_SPEAKER, CTUI_LOOK_PICTO_MIC, CTUI_LOOK_PICTO_NOTE};
  ctui_drawn_picto(self, comp, row, 0, pictos[list], it->percent, vv->max,
                   it->mute, glyph(list, it), 2, tone, vv->bg);
  add_hit(vv, row, 0, 2, CTUI_WM_VOLVIEW_MUTE, list, item);
  char lv[16], widest[16];
  level(it, lv, sizeof lv);
  snprintf(widest, sizeof widest, "%d%%", vv->max);
  int fw = (int)strlen(widest) > 4 ? (int)strlen(widest) : 4;
  int lw = (int)strlen(lv);
  if (self->w >= 3 + fw) {
    ctui_widget_puts_cut(self, comp, row, self->w - lw, lv, lw,
                         it->mute ? vv->mute_fg : vv->dim_fg, vv->bg);
  }
  int bar0 = 3, bar = self->w - bar0 - fw - 1;
  if (bar >= 3) {
    int pct = it->percent < vv->max ? it->percent : vv->max;
    int filled = (int)((double)bar * pct / vv->max + 0.5);
    CTUI_LOOK_CONTROL slider = {.kind = CTUI_LOOK_CTL_SLIDER,
                                .value = pct,
                                .max = vv->max,
                                .flags = it->mute ? CTUI_LOOK_CTL_OFF : 0};
    int drawn = ctui_drawn_or_text(self, comp, row, bar0, &slider, bar, NULL,
                                   bar, vv->fg, vv->bg);
    for (int i = 0; i < bar && !drawn; i++) {
      ctui_widget_puts(self, comp, row, bar0 + i, i < filled ? "━" : "─",
                       i < filled && !it->mute ? vv->bar_fg : vv->dim_fg,
                       vv->bg);
    }
    add_hit(vv, row, bar0, bar0 + bar, CTUI_WM_VOLVIEW_BAR, list, item);
  }
  add_hit(vv, row, 0, self->w, CTUI_WM_VOLVIEW_ENTRY, list, item);
}

/* the name row: a device's name (clickable when there's another device
 * to switch to), or "application · media" */
static void put_label_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_VOLVIEW *vv, int row, int list, int item) {
  const CTUI_WM_VOLVIEW_ITEM *it = &vv->lists[list].items[item];
  int w = ctui_widget_puts_cut(self, comp, row, 0, it->label, self->w, vv->fg,
                               vv->bg);
  if (list != LIST_STREAMS && vv->lists[list].count > 1) {
    add_hit(vv, row, 0, w, CTUI_WM_VOLVIEW_CYCLE, list, item);
  }
  if (it->detail[0] && w + 3 < self->w) {
    w += ctui_widget_puts_cut(self, comp, row, w, " · ", 3, vv->dim_fg, vv->bg);
    ctui_widget_puts_cut(self, comp, row, w, it->detail, self->w - w,
                         vv->dim_fg, vv->bg);
  }
  add_hit(vv, row, 0, self->w, CTUI_WM_VOLVIEW_ENTRY, list, item);
}

/* what "show" entry i covers: a list and its items [*from, *to) */
static int entry_items(const CTUI_WM_VOLVIEW *vv, const char *what, int *from,
                       int *to) {
  if (strcmp(what, "streams") == 0) {
    *from = 0;
    *to = vv->lists[LIST_STREAMS].count;
    return LIST_STREAMS;
  }
  int list = strcmp(what, "input") == 0 ? LIST_SOURCES : LIST_SINKS;
  int d = default_of(&vv->lists[list]);
  *from = d;
  *to = d < 0 ? d : d + 1;
  return list;
}

void ctui_wm_volview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_VOLVIEW *vv = self->widget_data;
  vv->hit_count = 0;
  vv->x = self->x;
  vv->y = self->y;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (!vv->loaded) {
    ctui_widget_puts_cut(self, comp, (self->h - 1) / 2 * (self->h < 3), 0,
                         vv->empty, self->w, vv->dim_fg, vv->bg);
    return;
  }
  if (self->h < 2) {
    /* 🔊 45%  🎤 30% */
    int col = 0;
    for (int s = 0; s < vv->show_count; s++) {
      int from, to;
      int list = entry_items(vv, vv->show[s], &from, &to);
      for (int i = from; list != LIST_STREAMS && i < to; i++) {
        const CTUI_WM_VOLVIEW_ITEM *it = &vv->lists[list].items[i];
        int c0 = col;
        col += col ? 2 : 0;
        col += ctui_drawn_picto(
            self, comp, 0, col,
            list == LIST_SINKS ? CTUI_LOOK_PICTO_SPEAKER : CTUI_LOOK_PICTO_MIC,
            it->percent, 100, it->mute, glyph(list, it), self->w - col,
            it->mute ? vv->mute_fg : vv->fg, vv->bg);
        char lv[16];
        level(it, lv, sizeof lv);
        col += 1;
        col +=
            ctui_widget_puts_cut(self, comp, 0, col, lv, self->w - col,
                                 it->mute ? vv->mute_fg : vv->dim_fg, vv->bg);
        add_hit(vv, 0, c0, col, CTUI_WM_VOLVIEW_MUTE, list, i);
      }
    }
    return;
  }
  int row = 0;
  for (int s = 0; s < vv->show_count; s++) {
    int from, to;
    int list = entry_items(vv, vv->show[s], &from, &to);
    for (int i = from; i < to && row + 2 <= self->h; i++) {
      put_label_row(self, comp, vv, row++, list, i);
      put_bar_row(self, comp, vv, row++, list, i);
    }
  }
}

/* the level at col on a bar spanning hit's columns, clamped */
static int bar_value(const CTUI_WM_VOLVIEW *vv, const CTUI_WM_VOLVIEW_HIT *hit,
                     int col) {
  int n = hit->col1 - hit->col0;
  col = col < hit->col0 ? hit->col0 : col >= hit->col1 ? hit->col1 - 1 : col;
  return n > 1 ? (int)((double)(col - hit->col0) * vv->max / (n - 1) + 0.5)
               : vv->max;
}

static void command(const CTUI_WM_VOLVIEW *vv, const char *action, int list,
                    const char *key, int value, char *out, size_t cap) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b,
                  "{\"cmd\":\"volume\",\"action\":\"%s\",\"kind\":\"%s\","
                  "\"value\":%d,\"max\":%d,\"key\":",
                  action, g_kind[list], value, vv->max);
  ctui_json_quote(&b, key);
  ctui_buf_add(&b, "}", 1);
  ctui_buf_move(&b, out, cap);
}

int ctui_wm_volview_drag(CTUI_WM_VOLVIEW *vv, int action, int row, int col,
                         char *out, size_t cap) {
  if (action == CTUI_MOUSE_PRESS) {
    free(vv->drag_key);
    vv->drag_key = NULL;
    for (int h = 0; h < vv->hit_count; h++) {
      const CTUI_WM_VOLVIEW_HIT *hit = &vv->hits[h];
      if (hit->what == CTUI_WM_VOLVIEW_BAR && row == hit->row &&
          col >= hit->col0 && col < hit->col1) {
        vv->drag = *hit;
        vv->drag_key = strdup(vv->lists[hit->list].items[hit->item].key);
        vv->drag_value = bar_value(vv, hit, col);
      }
    }
    return 0;
  }
  if (action == CTUI_MOUSE_RELEASE) {
    free(vv->drag_key);
    vv->drag_key = NULL;
    return 0;
  }
  if (action != CTUI_MOUSE_MOTION || !vv->drag_key) {
    return 0;
  }
  int value = bar_value(vv, &vv->drag, col);
  if (value == vv->drag_value) {
    return 0;
  }
  vv->drag_value = value;
  command(vv, "set", vv->drag.list, vv->drag_key, value, out, cap);
  return 1;
}

int ctui_wm_volview_mouse(const CTUI_WM_VOLVIEW *vv, int row, int col,
                          int button, int wheel, char *out, size_t cap) {
  for (int h = 0; h < vv->hit_count; h++) {
    const CTUI_WM_VOLVIEW_HIT *hit = &vv->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }
    const CTUI_WM_VOLVIEW_LIST *list = &vv->lists[hit->list];
    const char *key = list->items[hit->item].key;
    const char *action = NULL;
    int value = 0;
    if (wheel) {
      action = "step";
      value = wheel * vv->step;
    } else if (button == 1 ||
               (button == 0 && hit->what == CTUI_WM_VOLVIEW_MUTE)) {
      action = "mute";
    } else if (button == 0 && hit->what == CTUI_WM_VOLVIEW_BAR) {
      action = "set";
      value = bar_value(vv, hit, col);
    } else if (button == 0 && hit->what == CTUI_WM_VOLVIEW_CYCLE && vv->zone) {
      /* the device list, opened under the name */
      CTUI_BUF b = {0};
      ctui_buf_printf(&b,
                      "{\"cmd\":\"volume\",\"action\":\"menu\","
                      "\"kind\":\"%s\",\"zone\":",
                      g_kind[hit->list]);
      ctui_json_quote(&b, vv->zone);
      ctui_buf_printf(&b,
                      ",\"col\":%d,\"row\":%d,\"cols\":%d,\"rows\":%d,"
                      "\"xpixel\":%d,\"ypixel\":%d}",
                      vv->x + hit->col0, vv->y + row, vv->cols, vv->lines,
                      vv->xpixel, vv->ypixel);
      ctui_buf_move(&b, out, cap);
      return 1;
    } else if (button == 0 && hit->what == CTUI_WM_VOLVIEW_CYCLE) {
      action = "default";
      key = list->items[(hit->item + 1) % list->count].key;
    } else {
      /* a left click on the rest of the entry: try the next hit */
      continue;
    }
    command(vv, action, hit->list, key, value, out, cap);
    return 1;
  }
  return 0;
}

/* the pointer's shape: a bar grabbed (held while dragged), a hand on
 * what a click works, the arrow on a name (its wheel) */
static void pointer(const CTUI_WM_VOLVIEW *vv, const CTUI_WIDGET *self,
                    const CTUI_MOUSE_EVENT_DATA *m) {
  if (vv->drag_key) {
    ctui_pointer_shape("grabbing");
    return;
  }
  int row = m->row - self->y, col = m->col - self->x;
  for (int h = 0;
       ctui_widget_contains(self, m->row, m->col) && h < vv->hit_count; h++) {
    const CTUI_WM_VOLVIEW_HIT *hit = &vv->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1 &&
        hit->what != CTUI_WM_VOLVIEW_ENTRY) {
      ctui_pointer_shape(hit->what == CTUI_WM_VOLVIEW_BAR ? "grab" : "pointer");
    }
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_VOLVIEW *vv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (m->action == CTUI_MOUSE_MOTION && m->button < 0) {
    pointer(vv, self, m);
    return 0;
  }
  /* a drag follows the pointer outside the widget too */
  if ((m->button == 0 &&
       (m->action == CTUI_MOUSE_PRESS || m->action == CTUI_MOUSE_MOTION)) ||
      m->action == CTUI_MOUSE_RELEASE) {
    if (ctui_wm_volview_drag(vv, m->action, m->row - self->y, m->col - self->x,
                             cmd, sizeof cmd)) {
      ctui_wm_hubconn_send(&vv->conn, cmd);
    }
  }
  pointer(vv, self, m);
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  struct winsize ws;
  if (m->action == CTUI_MOUSE_PRESS &&
      ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
    vv->cols = ws.ws_col;
    vv->lines = ws.ws_row;
    vv->xpixel = ws.ws_xpixel;
    vv->ypixel = ws.ws_ypixel;
  }
  int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : m->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                    : 0;
  if (!wheel && m->action != CTUI_MOUSE_PRESS) {
    return 0;
  }
  if (ctui_wm_volview_mouse(vv, m->row - self->y, m->col - self->x, m->button,
                            wheel, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&vv->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_VOLVIEW *vv = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_volview_clear(vv);
    return 1;
  }
  return ctui_wm_volview_load(vv, msg);
}

void ctui_wm_volview_setup(CTUI_WIDGET *self) {
  CTUI_WM_VOLVIEW *vv = self->widget_data;
  vv->conn = (CTUI_WM_HUBCONN){
      .role = "volume", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* drags, the pointer's shape */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&vv->conn);
}
