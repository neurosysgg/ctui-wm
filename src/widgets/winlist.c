/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/winlist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

CTUI_WM_WINLIST ctui_wm_winlist_make(void) {
  return (CTUI_WM_WINLIST){.title = "windows",
                           .fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .active_fg = CTUI_COLOR_BLACK,
                           .active_bg = CTUI_COLOR_CYAN,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .title_fg = CTUI_COLOR_BLUE,
                           .conn = {.fd = -1}};
}

void ctui_wm_winlist_clear(CTUI_WM_WINLIST *wl) {
  for (int i = 0; i < wl->count; i++) {
    free(wl->items[i].id);
    free(wl->items[i].caption);
  }
  free(wl->items);
  wl->items = NULL;
  wl->count = 0;
  free(wl->active);
  wl->active = NULL;
}

/* on the current desktop: listed on it, or on all of them (no list) */
static int on_desktop(const CTUI_WM_JSON *w, const char *desktop) {
  const CTUI_WM_JSON *list = ctui_wm_json_get(w, "desktops");
  if (!list || list->type != CTUI_WM_JSON_ARRAY || list->count == 0) {
    return 1;
  }
  for (int i = 0; i < list->count; i++) {
    if (strcmp(ctui_wm_json_str(&list->items[i], ""), desktop) == 0) {
      return 1;
    }
  }
  return 0;
}

int ctui_wm_winlist_load(CTUI_WM_WINLIST *wl, const CTUI_WM_JSON *msg) {
  const CTUI_WM_JSON *list = ctui_wm_json_get(msg, "windows");
  if (!list || list->type != CTUI_WM_JSON_ARRAY) {
    return 0;
  }
  ctui_wm_winlist_clear(wl);
  const char *desktop =
      ctui_wm_json_str(ctui_wm_json_get(msg, "desktop"), "");
  wl->active =
      strdup(ctui_wm_json_str(ctui_wm_json_get(msg, "active"), ""));
  wl->items = calloc((size_t)(list->count ? list->count : 1),
                     sizeof *wl->items);
  for (int i = 0; i < list->count; i++) {
    const CTUI_WM_JSON *w = &list->items[i];
    const char *id = ctui_wm_json_str(ctui_wm_json_get(w, "id"), NULL);
    const char *output =
        ctui_wm_json_str(ctui_wm_json_get(w, "output"), "");
    if (!id || (wl->screen && strcmp(output, wl->screen) != 0) ||
        (!wl->all_desktops && !on_desktop(w, desktop))) {
      continue;
    }
    const char *caption =
        ctui_wm_json_str(ctui_wm_json_get(w, "caption"), "");
    if (!*caption) {
      caption = ctui_wm_json_str(ctui_wm_json_get(w, "class"), "?");
    }
    CTUI_WM_WINLIST_ITEM *item = &wl->items[wl->count++];
    item->id = strdup(id);
    item->caption = strdup(caption);
    item->minimized =
        ctui_wm_json_bool(ctui_wm_json_get(w, "minimized"), 0);
  }
  if (wl->first >= wl->count) {
    wl->first = wl->count ? wl->count - 1 : 0;
  }
  return 1;
}

void ctui_wm_winlist_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WINLIST *wl = self->widget_data;
  wl->top = 0;
  wl->rows = 0;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (wl->title && *wl->title) {
    char head[256];
    snprintf(head, sizeof head, "%s  %d", wl->title, wl->count);
    ctui_widget_puts(self, comp, 0, 0, head, wl->title_fg, wl->bg);
    wl->top = 1;
  }
  wl->rows = self->h - wl->top;
  for (int r = 0; r < wl->rows && wl->first + r < wl->count; r++) {
    const CTUI_WM_WINLIST_ITEM *item = &wl->items[wl->first + r];
    int active = wl->active && strcmp(item->id, wl->active) == 0;
    unsigned char fg = active ? wl->active_fg
                       : item->minimized ? wl->dim_fg
                                         : wl->fg;
    unsigned char bg = active ? wl->active_bg : wl->bg;
    int width;
    size_t bytes = ctui_utf8_prefix(item->caption, self->w, &width);
    char line[bytes + 1];
    memcpy(line, item->caption, bytes);
    line[bytes] = '\0';
    int row = wl->top + r;
    ctui_widget_puts(self, comp, row, 0, line, fg, bg);
    /* the highlight spans the whole row */
    for (int col = width; active && col < self->w; col++) {
      ctui_widget_putc(self, comp, row, col, ' ', fg, bg);
    }
  }
}

int ctui_wm_winlist_click(const CTUI_WM_WINLIST *wl, int row, int button,
                          char *out, size_t cap) {
  static const char *const actions[] = {"toggle", "close", "minimize"};
  int i = wl->first + row - wl->top;
  if (row < wl->top || row - wl->top >= wl->rows || i >= wl->count ||
      button < 0 || button > 2) {
    return 0;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"cmd\":\"window\",\"action\":\"%s\",\"id\":",
                     actions[button]);
  ctui_wm_json_quote(&b, wl->items[i].id);
  ctui_wm_buf_add(&b, "}", 1);
  snprintf(out, cap, "%s", b.s);
  free(b.s);
  return 1;
}

int ctui_wm_winlist_scroll(CTUI_WM_WINLIST *wl, int delta) {
  int first = wl->first + delta;
  /* no scrolling past the point where the last item is at the bottom */
  int max = wl->count - wl->rows;
  if (first > max) {
    first = max;
  }
  if (first < 0) {
    first = 0;
  }
  if (first == wl->first) {
    return 0;
  }
  wl->first = first;
  return 1;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_WINLIST *wl = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP || m->action == CTUI_MOUSE_SCROLL_DOWN) {
    return ctui_wm_winlist_scroll(
        wl, m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
  }
  if (m->action != CTUI_MOUSE_PRESS) {
    return 0;
  }
  char cmd[512];
  if (ctui_wm_winlist_click(wl, m->row - self->y, m->button, cmd,
                            sizeof cmd)) {
    ctui_wm_hubconn_send(&wl->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
  CTUI_WM_WINLIST *wl = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_winlist_clear(wl);
    return 1;
  }
  return ctui_wm_winlist_load(wl, msg);
}

void ctui_wm_winlist_setup(CTUI_WIDGET *self) {
  CTUI_WM_WINLIST *wl = self->widget_data;
  wl->conn = (CTUI_WM_HUBCONN){
      .role = "windows", .widget = self, .on_message = on_message};
  ctui_mouse_enable(0);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&wl->conn);
}
