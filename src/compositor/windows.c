/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "compositor/windows.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_windows_init(CTUI_WM_WINDOWS *windows) {
  *windows = (CTUI_WM_WINDOWS){0};
}

static void window_free(CTUI_WM_WINDOW *w) {
  free(w->id);
  free(w->caption);
  free(w->cls);
  free(w->app);
  free(w->output);
  free(w->icon_path);
  free(w->wm_icon);

  for (int i = 0; i < w->desktop_count; i++) {
    free(w->desktops[i]);
  }

  free(w->desktops);
}

static void clear(CTUI_WM_WINDOWS *windows) {
  for (int i = 0; i < windows->count; i++) {
    window_free(&windows->windows[i]);
  }

  windows->count = 0;
  free(windows->active);
  windows->active = NULL;
}

void ctui_wm_windows_free(CTUI_WM_WINDOWS *windows) {
  if (windows->backend) {
    windows->backend->close(windows->impl);
  }

  clear(windows);
  free(windows->windows);
  free(windows->desktop);
  free(windows->term_zone);
  free(windows->term_title);
  free(windows->term_tabs);
  free(windows->term_icon);
  *windows = (CTUI_WM_WINDOWS){0};
}

static int changed(CTUI_WM_WINDOWS *windows, int is_changed) {
  if (is_changed && windows->changed) {
    windows->changed(windows, windows->userdata);
  }

  return is_changed;
}

CTUI_WM_WINDOW *ctui_wm_windows_find(CTUI_WM_WINDOWS *windows, const char *id) {
  for (int i = 0; id && i < windows->count; i++) {
    if (strcmp(windows->windows[i].id, id) == 0) {
      return &windows->windows[i];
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

static int set_desktops(CTUI_WM_WINDOW *w, char *const *list, int count) {
  int same = count == w->desktop_count;
  for (int i = 0; same && i < count; i++) {
    same = strcmp(w->desktops[i], list[i]) == 0;
  }

  if (same) {
    return 0;
  }

  for (int i = 0; i < w->desktop_count; i++) {
    free(w->desktops[i]);
  }

  free(w->desktops);
  w->desktops = count ? calloc((size_t)count, sizeof *w->desktops) : NULL;

  for (int i = 0; i < count; i++) {
    w->desktops[i] = strdup(list[i]);
  }

  w->desktop_count = count;
  return 1;
}

int ctui_wm_windows_reset(CTUI_WM_WINDOWS *windows) {
  int is_changed = windows->count > 0 || windows->active;
  clear(windows);
  return changed(windows, is_changed);
}

int ctui_wm_windows_set(CTUI_WM_WINDOWS *windows, const CTUI_WM_WINDOW *src) {
  CTUI_WM_WINDOW *w = ctui_wm_windows_find(windows, src->id);
  int is_changed = 0;

  if (!w) {
    if (windows->count == windows->cap) {
      windows->cap = windows->cap ? windows->cap * 2 : 16;
      windows->windows = realloc(
          windows->windows, (size_t)windows->cap * sizeof *windows->windows);
    }

    w = &windows->windows[windows->count++];
    *w = (CTUI_WM_WINDOW){.id = strdup(src->id), .seq = windows->next_seq++};
    is_changed = 1;
  }

  is_changed |= set_str(&w->caption, src->caption);
  is_changed |= set_str(&w->cls, src->cls);
  is_changed |= set_str(&w->app, src->app);
  is_changed |= set_str(&w->output, src->output);
  is_changed |= set_desktops(w, src->desktops, src->desktop_count);
  is_changed |= src->minimized != w->minimized || src->pid != w->pid;
  w->minimized = src->minimized;
  w->pid = src->pid;

  return changed(windows, is_changed);
}

int ctui_wm_windows_remove(CTUI_WM_WINDOWS *windows, const char *id) {
  CTUI_WM_WINDOW *w = ctui_wm_windows_find(windows, id);
  if (!w) {
    return 0;
  }

  window_free(w);
  int i = (int)(w - windows->windows);

  memmove(w, w + 1, (size_t)(windows->count - i - 1) * sizeof *w);
  windows->count--;
  /* "active" stays: the id just matches nothing until the backend names
   * the next one */
  return changed(windows, 1);
}

int ctui_wm_windows_set_active(CTUI_WM_WINDOWS *windows, const char *id) {
  /* the same window again still counts: the keyboard came back to it */
  int is_changed = windows->term_focused;
  windows->term_focused = 0;
  return changed(windows, set_str(&windows->active, id) | is_changed);
}

int ctui_wm_windows_set_terminal(CTUI_WM_WINDOWS *windows, const char *zone,
                                 const char *title, const char *tabs,
                                 int focused) {
  if (!zone) {
    int is_changed = windows->term_zone != NULL;
    free(windows->term_zone);
    free(windows->term_title);
    free(windows->term_tabs);
    windows->term_zone = windows->term_title = windows->term_tabs = NULL;
    windows->term_focused = 0;

    return changed(windows, is_changed);
  }

  int is_moved = set_str(&windows->term_zone, zone);
  is_moved |= set_str(&windows->term_title, title);
  is_moved |= set_str(&windows->term_tabs, tabs && *tabs ? tabs : "[]");

  if (focused != windows->term_focused && (focused || !windows->layer_focus)) {
    windows->term_focused = focused;
    is_moved = 1;
  }

  return changed(windows, is_moved);
}

int ctui_wm_windows_set_desktop(CTUI_WM_WINDOWS *windows, const char *id) {
  return changed(windows, set_str(&windows->desktop, id));
}

static int event_window(CTUI_WM_WINDOWS *windows, const char *id,
                        const CTUI_JSON *event) {
  const CTUI_JSON *list = ctui_json_get(event, "desktops");
  int total = list && list->type == CTUI_JSON_ARRAY ? list->count : 0;
  char **desktops = total ? calloc((size_t)total, sizeof *desktops) : NULL;

  for (int i = 0; i < total; i++) {
    desktops[i] = (char *)ctui_json_str(&list->items[i], "");
  }

  CTUI_WM_WINDOW w = {
      .id = (char *)id,
      .caption = (char *)ctui_json_str(ctui_json_get(event, "caption"), ""),
      .cls = (char *)ctui_json_str(ctui_json_get(event, "class"), ""),
      .app = (char *)ctui_json_str(ctui_json_get(event, "app"), ""),
      .output = (char *)ctui_json_str(ctui_json_get(event, "output"), ""),
      .desktops = desktops,
      .desktop_count = total,
      .minimized = ctui_json_bool(ctui_json_get(event, "minimized"), 0),
      .pid = ctui_json_int(ctui_json_get(event, "pid"), 0)};
  int is_changed = ctui_wm_windows_set(windows, &w);

  free(desktops);
  return is_changed;
}

int ctui_wm_windows_event(CTUI_WM_WINDOWS *windows, const CTUI_JSON *event) {
  const char *what = ctui_json_str(ctui_json_get(event, "ev"), "");
  const char *id = ctui_json_str(ctui_json_get(event, "id"), NULL);

  if (strcmp(what, "reset") == 0) {
    return ctui_wm_windows_reset(windows);
  }

  if (!id) {
    return 0;
  }

  if (strcmp(what, "window") == 0) {
    return event_window(windows, id, event);
  }

  if (strcmp(what, "remove") == 0) {
    return ctui_wm_windows_remove(windows, id);
  }

  if (strcmp(what, "active") == 0) {
    return ctui_wm_windows_set_active(windows, id);
  }

  if (strcmp(what, "desktop") == 0) {
    return ctui_wm_windows_set_desktop(windows, id);
  }

  if (strcmp(what, "keyboard") == 0) {
    /* no snapshot of its own: it only decides what the strip's next
     * report does */
    windows->layer_focus = strcmp(id, "layer") == 0;
    return 0;
  }

  return 0;
}

static void window_json(const CTUI_WM_WINDOW *w, CTUI_BUF *out) {
  ctui_buf_add(out, "{\"id\":", 6);
  ctui_json_quote(out, w->id);
  ctui_buf_add(out, ",\"caption\":", 11);
  ctui_json_quote(out, w->caption);
  ctui_buf_add(out, ",\"class\":", 9);
  ctui_json_quote(out, w->cls);
  ctui_buf_add(out, ",\"app\":", 7);
  ctui_json_quote(out, w->app);
  ctui_buf_add(out, ",\"output\":", 10);
  ctui_json_quote(out, w->output);
  ctui_buf_printf(out, ",\"icon_path\":");
  ctui_json_quote(out, w->icon_path ? w->icon_path : "");
  ctui_buf_add(out, ",\"desktops\":[", 13);

  for (int depth = 0; depth < w->desktop_count; depth++) {
    if (depth) {
      ctui_buf_add(out, ",", 1);
    }

    ctui_json_quote(out, w->desktops[depth]);
  }

  ctui_buf_printf(out, "],\"minimized\":%s}", w->minimized ? "true" : "false");
}

static void json_tail(const CTUI_WM_WINDOWS *windows, const char *active,
                      CTUI_BUF *out) {
  ctui_buf_add(out, "],\"active\":", 11);
  ctui_json_quote(out, active ? active : "");
  ctui_buf_add(out, ",\"desktop\":", 11);
  ctui_json_quote(out, windows->desktop ? windows->desktop : "");

  if (windows->term_zone) {
    ctui_buf_printf(out, ",\"terminal\":{\"zone\":");
    ctui_json_quote(out, windows->term_zone);
    ctui_buf_printf(out, ",\"focused\":%s,\"title\":",
                    windows->term_focused ? "true" : "false");
    ctui_json_quote(out, windows->term_title);
    ctui_buf_printf(out, ",\"icon_path\":");
    ctui_json_quote(out, windows->term_icon ? windows->term_icon : "");
    ctui_buf_printf(out, ",\"tabs\":%s}", windows->term_tabs);
  }

  ctui_buf_add(out, "}", 1);
}

/* the terminal zone as a window, for the switcher */
static void terminal_json(const CTUI_WM_WINDOWS *windows, CTUI_BUF *out) {
  char screen[64] = "";
  sscanf(windows->term_zone, "%63[^/]", screen);
  CTUI_WM_WINDOW w = {.id = CTUI_WM_WINDOWS_TERMINAL,
                      .caption = *windows->term_title ? windows->term_title
                                                      : "terminal",
                      .cls = "kitty",
                      .app = "kitty",
                      .output = screen,
                      .icon_path = windows->term_icon};

  window_json(&w, out);
}

void ctui_wm_windows_json(const CTUI_WM_WINDOWS *windows, CTUI_BUF *out) {
  ctui_buf_add(out, "{\"windows\":[", 12);
  for (int i = 0; i < windows->count; i++) {
    if (i) {
      ctui_buf_add(out, ",", 1);
    }

    window_json(&windows->windows[i], out);
  }

  json_tail(windows, windows->term_focused ? "" : windows->active, out);
}

void ctui_wm_windows_json_pick(const CTUI_WM_WINDOWS *windows, char *const *ids,
                               int total, const char *active, CTUI_BUF *out) {
  ctui_buf_add(out, "{\"windows\":[", 12);
  int sent = 0;

  for (int k = 0; k < total; k++) {
    if (windows->term_zone && strcmp(ids[k], CTUI_WM_WINDOWS_TERMINAL) == 0) {
      if (sent++) {
        ctui_buf_add(out, ",", 1);
      }

      terminal_json(windows, out);
      continue;
    }

    for (int i = 0; i < windows->count; i++) {
      if (strcmp(windows->windows[i].id, ids[k]) == 0) {
        if (sent++) {
          ctui_buf_add(out, ",", 1);
        }

        window_json(&windows->windows[i], out);
        break;
      }
    }
  }

  json_tail(windows, active, out);
}

/* --- the backend's side --- */

int ctui_wm_windows_command(CTUI_WM_WINDOWS *windows, const char *action,
                            const char *id) {
  if (!windows->backend || !windows->backend->command) {
    ctui_logf(E_WRN, "[CTUI_WM:WINDOWS] - no backend for %s %s\n", action, id);
    return -1;
  }

  return windows->backend->command(windows->impl, action, id);
}

int ctui_wm_windows_place(CTUI_WM_WINDOWS *windows, const char *id,
                          const char *output, int x, int y, int w, int h) {
  if (!windows->backend || !windows->backend->place) {
    ctui_logf(E_WRN, "[CTUI_WM:WINDOWS] - the %s backend can't place windows\n",
              windows->backend ? windows->backend->name : "(no)");
    return -1;
  }

  return windows->backend->place(windows->impl, id, output, x, y, w, h);
}

long ctui_wm_windows_next_ms(const CTUI_WM_WINDOWS *windows, long now_ms) {
  return windows->backend && windows->backend->next_ms
             ? windows->backend->next_ms(windows->impl, now_ms)
             : -1;
}

void ctui_wm_windows_tick(CTUI_WM_WINDOWS *windows, long now_ms) {
  if (windows->backend && windows->backend->tick) {
    windows->backend->tick(windows->impl, now_ms);
  }
}

int ctui_wm_windows_prepare(CTUI_WM_WINDOWS *windows, struct pollfd *poll_fds) {
  return windows->backend && windows->backend->prepare
             ? windows->backend->prepare(windows->impl, poll_fds)
             : 0;
}

void ctui_wm_windows_dispatch(CTUI_WM_WINDOWS *windows,
                              const struct pollfd *poll_fds) {
  if (windows->backend && windows->backend->dispatch) {
    windows->backend->dispatch(windows->impl, poll_fds);
  }
}
