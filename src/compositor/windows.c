/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "compositor/windows.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_windows_init(CTUI_WM_WINDOWS *ws) { *ws = (CTUI_WM_WINDOWS){0}; }

static void window_free(CTUI_WM_WINDOW *w) {
  free(w->id);
  free(w->caption);
  free(w->cls);
  free(w->app);
  free(w->output);
  free(w->icon_path);
  for (int i = 0; i < w->desktop_count; i++) {
    free(w->desktops[i]);
  }
  free(w->desktops);
}

static void clear(CTUI_WM_WINDOWS *ws) {
  for (int i = 0; i < ws->count; i++) {
    window_free(&ws->windows[i]);
  }
  ws->count = 0;
  free(ws->active);
  ws->active = NULL;
}

void ctui_wm_windows_free(CTUI_WM_WINDOWS *ws) {
  if (ws->backend) {
    ws->backend->close(ws->impl);
  }
  clear(ws);
  free(ws->windows);
  free(ws->desktop);
  free(ws->term_zone);
  free(ws->term_title);
  free(ws->term_tabs);
  free(ws->term_icon);
  *ws = (CTUI_WM_WINDOWS){0};
}

static int changed(CTUI_WM_WINDOWS *ws, int c) {
  if (c && ws->changed) {
    ws->changed(ws, ws->userdata);
  }
  return c;
}

CTUI_WM_WINDOW *ctui_wm_windows_find(CTUI_WM_WINDOWS *ws, const char *id) {
  for (int i = 0; id && i < ws->count; i++) {
    if (strcmp(ws->windows[i].id, id) == 0) {
      return &ws->windows[i];
    }
  }
  return NULL;
}

/* replaces *field with a copy of value; 1 if that changed it */
static int set_str(char **field, const char *value) {
  if (!value) {
    value = "";
  }
  if (*field && strcmp(*field, value) == 0) {
    return 0;
  }
  free(*field);
  *field = strdup(value);
  return 1;
}

static int set_desktops(CTUI_WM_WINDOW *w, char *const *list, int n) {
  int same = n == w->desktop_count;
  for (int i = 0; same && i < n; i++) {
    same = strcmp(w->desktops[i], list[i]) == 0;
  }
  if (same) {
    return 0;
  }
  for (int i = 0; i < w->desktop_count; i++) {
    free(w->desktops[i]);
  }
  free(w->desktops);
  w->desktops = n ? calloc((size_t)n, sizeof *w->desktops) : NULL;
  for (int i = 0; i < n; i++) {
    w->desktops[i] = strdup(list[i]);
  }
  w->desktop_count = n;
  return 1;
}

int ctui_wm_windows_reset(CTUI_WM_WINDOWS *ws) {
  int c = ws->count > 0 || ws->active;
  clear(ws);
  return changed(ws, c);
}

int ctui_wm_windows_set(CTUI_WM_WINDOWS *ws, const CTUI_WM_WINDOW *src) {
  CTUI_WM_WINDOW *w = ctui_wm_windows_find(ws, src->id);
  int c = 0;
  if (!w) {
    if (ws->count == ws->cap) {
      ws->cap = ws->cap ? ws->cap * 2 : 16;
      ws->windows = realloc(ws->windows, (size_t)ws->cap * sizeof *ws->windows);
    }
    w = &ws->windows[ws->count++];
    *w = (CTUI_WM_WINDOW){.id = strdup(src->id), .seq = ws->next_seq++};
    c = 1;
  }
  c |= set_str(&w->caption, src->caption);
  c |= set_str(&w->cls, src->cls);
  c |= set_str(&w->app, src->app);
  c |= set_str(&w->output, src->output);
  c |= set_desktops(w, src->desktops, src->desktop_count);
  c |= src->minimized != w->minimized || src->pid != w->pid;
  w->minimized = src->minimized;
  w->pid = src->pid;
  return changed(ws, c);
}

int ctui_wm_windows_remove(CTUI_WM_WINDOWS *ws, const char *id) {
  CTUI_WM_WINDOW *w = ctui_wm_windows_find(ws, id);
  if (!w) {
    return 0;
  }
  window_free(w);
  int i = (int)(w - ws->windows);
  memmove(w, w + 1, (size_t)(ws->count - i - 1) * sizeof *w);
  ws->count--;
  /* "active" stays: the id just matches nothing until the backend names
   * the next one */
  return changed(ws, 1);
}

int ctui_wm_windows_set_active(CTUI_WM_WINDOWS *ws, const char *id) {
  /* the same window again still counts: the keyboard came back to it */
  int c = ws->term_focused;
  ws->term_focused = 0;
  return changed(ws, set_str(&ws->active, id) | c);
}

int ctui_wm_windows_set_terminal(CTUI_WM_WINDOWS *ws, const char *zone,
                                 const char *title, const char *tabs,
                                 int focused) {
  if (!zone) {
    int c = ws->term_zone != NULL;
    free(ws->term_zone);
    free(ws->term_title);
    free(ws->term_tabs);
    ws->term_zone = ws->term_title = ws->term_tabs = NULL;
    ws->term_focused = 0;
    return changed(ws, c);
  }
  int c = set_str(&ws->term_zone, zone);
  c |= set_str(&ws->term_title, title);
  c |= set_str(&ws->term_tabs, tabs && *tabs ? tabs : "[]");
  if (focused != ws->term_focused && (focused || !ws->layer_focus)) {
    ws->term_focused = focused;
    c = 1;
  }
  return changed(ws, c);
}

int ctui_wm_windows_set_desktop(CTUI_WM_WINDOWS *ws, const char *id) {
  return changed(ws, set_str(&ws->desktop, id));
}

static int event_window(CTUI_WM_WINDOWS *ws, const char *id,
                        const CTUI_WM_JSON *ev) {
  const CTUI_WM_JSON *list = ctui_wm_json_get(ev, "desktops");
  int n = list && list->type == CTUI_WM_JSON_ARRAY ? list->count : 0;
  char **desktops = n ? calloc((size_t)n, sizeof *desktops) : NULL;
  for (int i = 0; i < n; i++) {
    desktops[i] = (char *)ctui_wm_json_str(&list->items[i], "");
  }
  CTUI_WM_WINDOW w = {
      .id = (char *)id,
      .caption = (char *)ctui_wm_json_str(ctui_wm_json_get(ev, "caption"), ""),
      .cls = (char *)ctui_wm_json_str(ctui_wm_json_get(ev, "class"), ""),
      .app = (char *)ctui_wm_json_str(ctui_wm_json_get(ev, "app"), ""),
      .output = (char *)ctui_wm_json_str(ctui_wm_json_get(ev, "output"), ""),
      .desktops = desktops,
      .desktop_count = n,
      .minimized = ctui_wm_json_bool(ctui_wm_json_get(ev, "minimized"), 0),
      .pid = ctui_wm_json_int(ctui_wm_json_get(ev, "pid"), 0)};
  int c = ctui_wm_windows_set(ws, &w);
  free(desktops);
  return c;
}

int ctui_wm_windows_event(CTUI_WM_WINDOWS *ws, const CTUI_WM_JSON *ev) {
  const char *what = ctui_wm_json_str(ctui_wm_json_get(ev, "ev"), "");
  const char *id = ctui_wm_json_str(ctui_wm_json_get(ev, "id"), NULL);
  if (strcmp(what, "reset") == 0) {
    return ctui_wm_windows_reset(ws);
  }
  if (!id) {
    return 0;
  }
  if (strcmp(what, "window") == 0) {
    return event_window(ws, id, ev);
  }
  if (strcmp(what, "remove") == 0) {
    return ctui_wm_windows_remove(ws, id);
  }
  if (strcmp(what, "active") == 0) {
    return ctui_wm_windows_set_active(ws, id);
  }
  if (strcmp(what, "desktop") == 0) {
    return ctui_wm_windows_set_desktop(ws, id);
  }
  if (strcmp(what, "keyboard") == 0) {
    /* no snapshot of its own: it only decides what the strip's next
     * report does */
    ws->layer_focus = strcmp(id, "layer") == 0;
    return 0;
  }
  return 0;
}

static void window_json(const CTUI_WM_WINDOW *w, CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "{\"id\":", 6);
  ctui_wm_json_quote(out, w->id);
  ctui_wm_buf_add(out, ",\"caption\":", 11);
  ctui_wm_json_quote(out, w->caption);
  ctui_wm_buf_add(out, ",\"class\":", 9);
  ctui_wm_json_quote(out, w->cls);
  ctui_wm_buf_add(out, ",\"app\":", 7);
  ctui_wm_json_quote(out, w->app);
  ctui_wm_buf_add(out, ",\"output\":", 10);
  ctui_wm_json_quote(out, w->output);
  ctui_wm_buf_printf(out, ",\"icon_path\":");
  ctui_wm_json_quote(out, w->icon_path ? w->icon_path : "");
  ctui_wm_buf_add(out, ",\"desktops\":[", 13);
  for (int d = 0; d < w->desktop_count; d++) {
    if (d) {
      ctui_wm_buf_add(out, ",", 1);
    }
    ctui_wm_json_quote(out, w->desktops[d]);
  }
  ctui_wm_buf_printf(out, "],\"minimized\":%s}",
                     w->minimized ? "true" : "false");
}

static void json_tail(const CTUI_WM_WINDOWS *ws, const char *active,
                      CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "],\"active\":", 11);
  ctui_wm_json_quote(out, active ? active : "");
  ctui_wm_buf_add(out, ",\"desktop\":", 11);
  ctui_wm_json_quote(out, ws->desktop ? ws->desktop : "");
  if (ws->term_zone) {
    ctui_wm_buf_printf(out, ",\"terminal\":{\"zone\":");
    ctui_wm_json_quote(out, ws->term_zone);
    ctui_wm_buf_printf(
        out, ",\"focused\":%s,\"title\":", ws->term_focused ? "true" : "false");
    ctui_wm_json_quote(out, ws->term_title);
    ctui_wm_buf_printf(out, ",\"icon_path\":");
    ctui_wm_json_quote(out, ws->term_icon ? ws->term_icon : "");
    ctui_wm_buf_printf(out, ",\"tabs\":%s}", ws->term_tabs);
  }
  ctui_wm_buf_add(out, "}", 1);
}

/* the terminal zone as a window, for the switcher */
static void terminal_json(const CTUI_WM_WINDOWS *ws, CTUI_WM_BUF *out) {
  char screen[64] = "";
  sscanf(ws->term_zone, "%63[^/]", screen);
  CTUI_WM_WINDOW w = {.id = CTUI_WM_WINDOWS_TERMINAL,
                      .caption = *ws->term_title ? ws->term_title : "terminal",
                      .cls = "kitty",
                      .app = "kitty",
                      .output = screen,
                      .icon_path = ws->term_icon};
  window_json(&w, out);
}

void ctui_wm_windows_json(const CTUI_WM_WINDOWS *ws, CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "{\"windows\":[", 12);
  for (int i = 0; i < ws->count; i++) {
    if (i) {
      ctui_wm_buf_add(out, ",", 1);
    }
    window_json(&ws->windows[i], out);
  }
  json_tail(ws, ws->term_focused ? "" : ws->active, out);
}

void ctui_wm_windows_json_pick(const CTUI_WM_WINDOWS *ws, char *const *ids,
                               int n, const char *active, CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "{\"windows\":[", 12);
  int sent = 0;
  for (int k = 0; k < n; k++) {
    if (ws->term_zone && strcmp(ids[k], CTUI_WM_WINDOWS_TERMINAL) == 0) {
      if (sent++) {
        ctui_wm_buf_add(out, ",", 1);
      }
      terminal_json(ws, out);
      continue;
    }
    for (int i = 0; i < ws->count; i++) {
      if (strcmp(ws->windows[i].id, ids[k]) == 0) {
        if (sent++) {
          ctui_wm_buf_add(out, ",", 1);
        }
        window_json(&ws->windows[i], out);
        break;
      }
    }
  }
  json_tail(ws, active, out);
}

/* --- the backend's side --- */

int ctui_wm_windows_command(CTUI_WM_WINDOWS *ws, const char *action,
                            const char *id) {
  if (!ws->backend || !ws->backend->command) {
    ctui_logf(E_WRN, "[CTUI_WM:WINDOWS] - no backend for %s %s\n", action, id);
    return -1;
  }
  return ws->backend->command(ws->impl, action, id);
}

int ctui_wm_windows_place(CTUI_WM_WINDOWS *ws, const char *id,
                          const char *output, int x, int y, int w, int h) {
  if (!ws->backend || !ws->backend->place) {
    ctui_logf(E_WRN, "[CTUI_WM:WINDOWS] - the %s backend can't place windows\n",
              ws->backend ? ws->backend->name : "(no)");
    return -1;
  }
  return ws->backend->place(ws->impl, id, output, x, y, w, h);
}

long ctui_wm_windows_next_ms(const CTUI_WM_WINDOWS *ws, long now_ms) {
  return ws->backend && ws->backend->next_ms
             ? ws->backend->next_ms(ws->impl, now_ms)
             : -1;
}

void ctui_wm_windows_tick(CTUI_WM_WINDOWS *ws, long now_ms) {
  if (ws->backend && ws->backend->tick) {
    ws->backend->tick(ws->impl, now_ms);
  }
}

int ctui_wm_windows_prepare(CTUI_WM_WINDOWS *ws, struct pollfd *pfd) {
  return ws->backend && ws->backend->prepare
             ? ws->backend->prepare(ws->impl, pfd)
             : 0;
}

void ctui_wm_windows_dispatch(CTUI_WM_WINDOWS *ws, const struct pollfd *pfd) {
  if (ws->backend && ws->backend->dispatch) {
    ws->backend->dispatch(ws->impl, pfd);
  }
}
