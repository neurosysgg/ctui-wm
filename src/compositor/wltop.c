/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "compositor/wltop.h"

#include "compositor/sway.h"
#include "wlr-foreign-toplevel-management-unstable-v1-client-protocol.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>

#define CTUI_WM_WLTOP_OUTPUTS 4

typedef struct OUT {
  struct wl_output *output;
  uint32_t global;
  char name[64];
  struct OUT *next;
} OUT;

typedef struct WLTOP WLTOP;

typedef struct TOP {
  WLTOP *t;
  struct zwlr_foreign_toplevel_handle_v1 *handle;
  char id[24];
  char *title, *app_id;
  struct wl_output *outputs[CTUI_WM_WLTOP_OUTPUTS];
  int output_count;
  int minimized, activated;
  int child; /* has a parent: a dialog, not listed */
  int listed;
  struct TOP *next;
} TOP;

struct WLTOP {
  CTUI_WM_WINDOWS *ws;
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_seat *seat;
  struct zwlr_foreign_toplevel_manager_v1 *manager;
  OUT *outputs;
  TOP *tops;
  unsigned next_id;
  int reading; /* between prepare_read and read/cancel */
};

/* --- toplevels --- */

static TOP *top_by_id(WLTOP *t, const char *id) {
  for (TOP *p = t->tops; p; p = p->next) {
    if (strcmp(p->id, id) == 0) {
      return p;
    }
  }
  return NULL;
}

static const char *output_name(const WLTOP *t, const struct wl_output *o) {
  for (const OUT *p = t->outputs; p; p = p->next) {
    if (p->output == o) {
      return p->name;
    }
  }
  return "";
}

static void top_title(void *data, struct zwlr_foreign_toplevel_handle_v1 *h,
                      const char *title) {
  (void)h;
  TOP *p = data;
  free(p->title);
  p->title = strdup(title);
}

static void top_app_id(void *data, struct zwlr_foreign_toplevel_handle_v1 *h,
                       const char *app_id) {
  (void)h;
  TOP *p = data;
  free(p->app_id);
  p->app_id = strdup(app_id);
}

static void top_output_enter(void *data,
                             struct zwlr_foreign_toplevel_handle_v1 *h,
                             struct wl_output *output) {
  (void)h;
  TOP *p = data;
  if (p->output_count < CTUI_WM_WLTOP_OUTPUTS) {
    p->outputs[p->output_count++] = output;
  }
}

static void top_output_leave(void *data,
                             struct zwlr_foreign_toplevel_handle_v1 *h,
                             struct wl_output *output) {
  (void)h;
  TOP *p = data;
  for (int i = 0; i < p->output_count; i++) {
    if (p->outputs[i] == output) {
      memmove(&p->outputs[i], &p->outputs[i + 1],
              (size_t)(p->output_count - i - 1) * sizeof *p->outputs);
      p->output_count--;
      return;
    }
  }
}

static void top_state(void *data, struct zwlr_foreign_toplevel_handle_v1 *h,
                      struct wl_array *state) {
  (void)h;
  TOP *p = data;
  p->minimized = p->activated = 0;
  uint32_t *s;
  wl_array_for_each(s, state) {
    p->minimized |= *s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED;
    p->activated |= *s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED;
  }
}

/* the handle's state is complete: into the store */
static void top_done(void *data, struct zwlr_foreign_toplevel_handle_v1 *h) {
  (void)h;
  TOP *p = data;
  WLTOP *t = p->t;
  if (p->child) {
    if (p->listed) {
      ctui_wm_windows_remove(t->ws, p->id);
      p->listed = 0;
    }
    return;
  }
  const char *app = p->app_id ? p->app_id : "";
  CTUI_WM_WINDOW w = {
      .id = p->id,
      .caption = p->title,
      .cls = (char *)app,
      .app = (char *)app,
      .output = (char *)(p->output_count ? output_name(t, p->outputs[0]) : ""),
      .minimized = p->minimized};
  ctui_wm_windows_set(t->ws, &w);
  p->listed = 1;
  if (p->activated) {
    ctui_wm_windows_set_active(t->ws, p->id);
  }
}

static void top_free(WLTOP *t, TOP *p) {
  for (TOP **pp = &t->tops; *pp; pp = &(*pp)->next) {
    if (*pp == p) {
      *pp = p->next;
      break;
    }
  }
  zwlr_foreign_toplevel_handle_v1_destroy(p->handle);
  free(p->title);
  free(p->app_id);
  free(p);
}

static void top_closed(void *data, struct zwlr_foreign_toplevel_handle_v1 *h) {
  (void)h;
  TOP *p = data;
  WLTOP *t = p->t;
  if (p->listed) {
    ctui_wm_windows_remove(t->ws, p->id);
  }
  top_free(t, p);
}

static void top_parent(void *data, struct zwlr_foreign_toplevel_handle_v1 *h,
                       struct zwlr_foreign_toplevel_handle_v1 *parent) {
  (void)h;
  TOP *p = data;
  p->child = parent != NULL;
}

static const struct zwlr_foreign_toplevel_handle_v1_listener TOP_LISTENER = {
    .title = top_title,
    .app_id = top_app_id,
    .output_enter = top_output_enter,
    .output_leave = top_output_leave,
    .state = top_state,
    .done = top_done,
    .closed = top_closed,
    .parent = top_parent};

static void manager_toplevel(void *data,
                             struct zwlr_foreign_toplevel_manager_v1 *m,
                             struct zwlr_foreign_toplevel_handle_v1 *handle) {
  (void)m;
  WLTOP *t = data;
  TOP *p = calloc(1, sizeof *p);
  p->t = t;
  p->handle = handle;
  snprintf(p->id, sizeof p->id, "wlr-%u", ++t->next_id);
  p->next = t->tops;
  t->tops = p;
  zwlr_foreign_toplevel_handle_v1_add_listener(handle, &TOP_LISTENER, p);
}

static void manager_finished(void *data,
                             struct zwlr_foreign_toplevel_manager_v1 *m) {
  WLTOP *t = data;
  zwlr_foreign_toplevel_manager_v1_destroy(m);
  t->manager = NULL;
  ctui_log(E_WRN, "[CTUI_WM:WLTOP] - the compositor stopped the window "
                  "list\n");
}

static const struct zwlr_foreign_toplevel_manager_v1_listener MANAGER_LISTENER =
    {.toplevel = manager_toplevel, .finished = manager_finished};

/* --- outputs (for their connector names) --- */

static void out_geometry(void *data, struct wl_output *o, int32_t x, int32_t y,
                         int32_t pw, int32_t ph, int32_t sub, const char *make,
                         const char *model, int32_t tr) {
  (void)data, (void)o, (void)x, (void)y, (void)pw, (void)ph, (void)sub;
  (void)make, (void)model, (void)tr;
}
static void out_mode(void *data, struct wl_output *o, uint32_t flags, int32_t w,
                     int32_t h, int32_t refresh) {
  (void)data, (void)o, (void)flags, (void)w, (void)h, (void)refresh;
}
static void out_done(void *data, struct wl_output *o) { (void)data, (void)o; }
static void out_scale(void *data, struct wl_output *o, int32_t f) {
  (void)data, (void)o, (void)f;
}
static void out_name(void *data, struct wl_output *o, const char *name) {
  (void)o;
  OUT *p = data;
  snprintf(p->name, sizeof p->name, "%s", name);
}
static void out_description(void *data, struct wl_output *o, const char *d) {
  (void)data, (void)o, (void)d;
}

static const struct wl_output_listener OUTPUT_LISTENER = {
    .geometry = out_geometry,
    .mode = out_mode,
    .done = out_done,
    .scale = out_scale,
    .name = out_name,
    .description = out_description};

/* --- the registry --- */

static void registry_global(void *data, struct wl_registry *reg, uint32_t name,
                            const char *iface, uint32_t version) {
  WLTOP *t = data;
  if (strcmp(iface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0 &&
      !t->manager) {
    t->manager =
        wl_registry_bind(reg, name, &zwlr_foreign_toplevel_manager_v1_interface,
                         version < 3 ? version : 3);
    zwlr_foreign_toplevel_manager_v1_add_listener(t->manager, &MANAGER_LISTENER,
                                                  t);
  } else if (strcmp(iface, wl_seat_interface.name) == 0 && !t->seat) {
    t->seat = wl_registry_bind(reg, name, &wl_seat_interface, 1);
  } else if (strcmp(iface, wl_output_interface.name) == 0) {
    OUT *p = calloc(1, sizeof *p);
    p->global = name;
    p->output = wl_registry_bind(reg, name, &wl_output_interface,
                                 version < 4 ? version : 4);
    wl_output_add_listener(p->output, &OUTPUT_LISTENER, p);
    p->next = t->outputs;
    t->outputs = p;
  }
}

static void registry_remove(void *data, struct wl_registry *reg,
                            uint32_t name) {
  (void)reg;
  WLTOP *t = data;
  for (OUT **pp = &t->outputs; *pp; pp = &(*pp)->next) {
    OUT *p = *pp;
    if (p->global == name) {
      *pp = p->next;
      for (TOP *top = t->tops; top; top = top->next) {
        top_output_leave(top, NULL, p->output);
      }
      wl_output_destroy(p->output);
      free(p);
      return;
    }
  }
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = registry_global, .global_remove = registry_remove};

/* --- the connection --- */

/* drops the connection and everything on it; t itself stays ws's backend,
 * inert (the store keeps no windows) */
static void disconnect(WLTOP *t) {
  if (!t->display) {
    return;
  }
  if (t->reading) {
    wl_display_cancel_read(t->display);
    t->reading = 0;
  }
  while (t->tops) {
    top_free(t, t->tops);
  }
  while (t->outputs) {
    OUT *p = t->outputs;
    t->outputs = p->next;
    wl_output_destroy(p->output);
    free(p);
  }
  if (t->manager) {
    zwlr_foreign_toplevel_manager_v1_destroy(t->manager);
  }
  if (t->seat) {
    wl_seat_destroy(t->seat);
  }
  wl_registry_destroy(t->registry);
  wl_display_disconnect(t->display);
  t->display = NULL;
  t->manager = NULL;
  t->seat = NULL;
}

static void lost(WLTOP *t) {
  ctui_logf(E_ERR, "[CTUI_WM:WLTOP] - lost the compositor @ tick %d\n",
            ctui_tick_advance());
  disconnect(t);
  ctui_wm_windows_reset(t->ws);
}

/* --- the backend --- */

static int wltop_command(void *impl, const char *action, const char *id) {
  WLTOP *t = impl;
  TOP *p = t->display ? top_by_id(t, id) : NULL;
  if (!p) {
    return -1;
  }
  const char *active = t->ws->active;
  int is_active = active && strcmp(active, id) == 0;
  if (strcmp(action, "toggle") == 0 && is_active && !p->minimized) {
    zwlr_foreign_toplevel_handle_v1_set_minimized(p->handle);
  } else if (strcmp(action, "toggle") == 0 || strcmp(action, "activate") == 0) {
    if (p->minimized) {
      zwlr_foreign_toplevel_handle_v1_unset_minimized(p->handle);
    }
    if (t->seat) {
      zwlr_foreign_toplevel_handle_v1_activate(p->handle, t->seat);
    }
  } else if (strcmp(action, "minimize") == 0) {
    zwlr_foreign_toplevel_handle_v1_set_minimized(p->handle);
  } else if (strcmp(action, "close") == 0) {
    zwlr_foreign_toplevel_handle_v1_close(p->handle);
  } else {
    return -1;
  }
  wl_display_flush(t->display);
  ctui_logf(E_INF, "[CTUI_WM:WLTOP] - %s %s @ tick %d\n", action, id,
            ctui_tick_advance());
  return 0;
}

static int wltop_place(void *impl, const char *id, const char *output, int x,
                       int y, int w, int h) {
  WLTOP *t = impl;
  TOP *p = t->display ? top_by_id(t, id) : NULL;
  if (!p) {
    return -1;
  }
  const char *sock = getenv("SWAYSOCK");
  if (!sock || !*sock) {
    ctui_log(E_WRN, "[CTUI_WM:WLTOP] - placing windows needs the "
                    "compositor's IPC, and only sway's ($SWAYSOCK) is "
                    "known\n");
    return -1;
  }
  if (p->minimized) {
    zwlr_foreign_toplevel_handle_v1_unset_minimized(p->handle);
    wl_display_flush(t->display);
  }
  return ctui_wm_sway_place(sock, p->app_id ? p->app_id : "",
                            p->title ? p->title : "", output, x, y, w, h);
}

static int wltop_prepare(void *impl, struct pollfd *pfd) {
  WLTOP *t = impl;
  if (!t->display) {
    return 0;
  }
  if (t->reading) {
    /* a round that skipped dispatching (a failed re-exec) */
    wl_display_cancel_read(t->display);
  }
  while (wl_display_prepare_read(t->display) != 0) {
    if (wl_display_dispatch_pending(t->display) < 0) {
      lost(t);
      return 0;
    }
  }
  t->reading = 1;
  wl_display_flush(t->display);
  *pfd = (struct pollfd){.fd = wl_display_get_fd(t->display), .events = POLLIN};
  return 1;
}

static void wltop_dispatch(void *impl, const struct pollfd *pfd) {
  WLTOP *t = impl;
  if (!t->display || !t->reading) {
    return;
  }
  t->reading = 0;
  int ok = pfd->revents ? wl_display_read_events(t->display) == 0
                        : (wl_display_cancel_read(t->display), 1);
  if (!ok || wl_display_dispatch_pending(t->display) < 0) {
    lost(t);
  }
}

static void wltop_close(void *impl) {
  WLTOP *t = impl;
  disconnect(t);
  free(t);
}

static const CTUI_WM_WINDOWS_BACKEND WLTOP_BACKEND = {.name = "wlr",
                                                      .command = wltop_command,
                                                      .place = wltop_place,
                                                      .prepare = wltop_prepare,
                                                      .dispatch =
                                                          wltop_dispatch,
                                                      .close = wltop_close};

int ctui_wm_wltop_open(CTUI_WM_WINDOWS *ws) {
  WLTOP *t = calloc(1, sizeof *t);
  t->ws = ws;
  t->display = wl_display_connect(NULL);
  if (!t->display) {
    ctui_log(E_WRN, "[CTUI_WM:WLTOP] - no Wayland compositor to talk to\n");
    free(t);
    return -1;
  }
  t->registry = wl_display_get_registry(t->display);
  wl_registry_add_listener(t->registry, &REGISTRY_LISTENER, t);
  wl_display_roundtrip(t->display);
  if (!t->manager) {
    ctui_log(E_INF, "[CTUI_WM:WLTOP] - the compositor has no "
                    "wlr-foreign-toplevel-management\n");
    wltop_close(t);
    return -1;
  }
  ws->backend = &WLTOP_BACKEND;
  ws->impl = t;
  /* the output names, then the toplevels (which name their outputs) */
  wl_display_roundtrip(t->display);
  ctui_logf(E_INF,
            "[CTUI_WM:WLTOP] - following the compositor's windows "
            "@ tick %d\n",
            ctui_tick_advance());
  return 0;
}
