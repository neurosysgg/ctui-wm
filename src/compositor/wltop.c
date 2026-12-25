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

static TOP *top_by_id(WLTOP *toplevel, const char *id) {
  for (TOP *top = toplevel->tops; top; top = top->next) {
    if (strcmp(top->id, id) == 0) {
      return top;
    }
  }

  return NULL;
}

static const char *output_name(const WLTOP *toplevel,
                               const struct wl_output *output) {
  for (const OUT *out = toplevel->outputs; out; out = out->next) {
    if (out->output == output) {
      return out->name;
    }
  }

  return "";
}

static void top_title(void *data, struct zwlr_foreign_toplevel_handle_v1 *h,
                      const char *title) {
  (void)h;
  TOP *top = data;

  free(top->title);
  top->title = strdup(title);
}

static void top_app_id(void *data, struct zwlr_foreign_toplevel_handle_v1 *h,
                       const char *app_id) {
  (void)h;
  TOP *top = data;

  free(top->app_id);
  top->app_id = strdup(app_id);
}

static void top_output_enter(void *data,
                             struct zwlr_foreign_toplevel_handle_v1 *h,
                             struct wl_output *output) {
  (void)h;
  TOP *top = data;

  if (top->output_count < CTUI_WM_WLTOP_OUTPUTS) {
    top->outputs[top->output_count++] = output;
  }
}

static void top_output_leave(void *data,
                             struct zwlr_foreign_toplevel_handle_v1 *h,
                             struct wl_output *output) {
  (void)h;
  TOP *top = data;

  for (int i = 0; i < top->output_count; i++) {
    if (top->outputs[i] == output) {
      memmove(&top->outputs[i], &top->outputs[i + 1],
              (size_t)(top->output_count - i - 1) * sizeof *top->outputs);
      top->output_count--;
      return;
    }
  }
}

static void top_state(void *data, struct zwlr_foreign_toplevel_handle_v1 *h,
                      struct wl_array *state) {
  (void)h;
  TOP *top = data;
  top->minimized = top->activated = 0;
  uint32_t *state_at;

  wl_array_for_each(state_at, state) {
    top->minimized |=
        *state_at == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED;
    top->activated |=
        *state_at == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED;
  }
}

/* the handle's state is complete: into the store */
static void top_done(void *data, struct zwlr_foreign_toplevel_handle_v1 *h) {
  (void)h;
  TOP *top = data;
  WLTOP *toplevel = top->t;

  if (top->child) {
    if (top->listed) {
      ctui_wm_windows_remove(toplevel->ws, top->id);
      top->listed = 0;
    }

    return;
  }

  const char *app = top->app_id ? top->app_id : "";
  CTUI_WM_WINDOW w = {.id = top->id,
                      .caption = top->title,
                      .cls = (char *)app,
                      .app = (char *)app,
                      .output =
                          (char *)(top->output_count
                                       ? output_name(toplevel, top->outputs[0])
                                       : ""),
                      .minimized = top->minimized};

  ctui_wm_windows_set(toplevel->ws, &w);
  top->listed = 1;

  if (top->activated) {
    ctui_wm_windows_set_active(toplevel->ws, top->id);
  }
}

static void top_free(WLTOP *toplevel, TOP *top) {
  for (TOP **link = &toplevel->tops; *link; link = &(*link)->next) {
    if (*link == top) {
      *link = top->next;
      break;
    }
  }

  zwlr_foreign_toplevel_handle_v1_destroy(top->handle);
  free(top->title);
  free(top->app_id);
  free(top);
}

static void top_closed(void *data, struct zwlr_foreign_toplevel_handle_v1 *h) {
  (void)h;
  TOP *top = data;
  WLTOP *toplevel = top->t;

  if (top->listed) {
    ctui_wm_windows_remove(toplevel->ws, top->id);
  }

  top_free(toplevel, top);
}

static void top_parent(void *data, struct zwlr_foreign_toplevel_handle_v1 *h,
                       struct zwlr_foreign_toplevel_handle_v1 *parent) {
  (void)h;
  TOP *top = data;

  top->child = parent != NULL;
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
                             struct zwlr_foreign_toplevel_manager_v1 *manager,
                             struct zwlr_foreign_toplevel_handle_v1 *handle) {
  (void)manager;
  WLTOP *toplevel = data;
  TOP *top = calloc(1, sizeof *top);

  top->t = toplevel;
  top->handle = handle;
  snprintf(top->id, sizeof top->id, "wlr-%u", ++toplevel->next_id);
  top->next = toplevel->tops;
  toplevel->tops = top;
  zwlr_foreign_toplevel_handle_v1_add_listener(handle, &TOP_LISTENER, top);
}

static void manager_finished(
    void *data,
    struct zwlr_foreign_toplevel_manager_v1 *foreign_toplevel_manager) {
  WLTOP *toplevel = data;
  zwlr_foreign_toplevel_manager_v1_destroy(foreign_toplevel_manager);
  toplevel->manager = NULL;
  ctui_log(E_WRN, "[CTUI_WM:WLTOP] - the compositor stopped the window "
                  "list\n");
}

static const struct zwlr_foreign_toplevel_manager_v1_listener MANAGER_LISTENER =
    {.toplevel = manager_toplevel, .finished = manager_finished};

/* --- outputs (for their connector names) --- */

static void out_geometry(void *data, struct wl_output *output, int32_t x,
                         int32_t y, int32_t phys_w, int32_t phys_h, int32_t sub,
                         const char *make, const char *model,
                         int32_t transform) {
  (void)data, (void)output, (void)x, (void)y, (void)phys_w, (void)phys_h,
      (void)sub;
  (void)make, (void)model, (void)transform;
}
static void out_mode(void *data, struct wl_output *output, uint32_t flags,
                     int32_t w, int32_t h, int32_t refresh) {
  (void)data, (void)output, (void)flags, (void)w, (void)h, (void)refresh;
}
static void out_done(void *data, struct wl_output *output) {
  (void)data, (void)output;
}
static void out_scale(void *data, struct wl_output *output, int32_t factor) {
  (void)data, (void)output, (void)factor;
}
static void out_name(void *data, struct wl_output *output, const char *name) {
  (void)output;
  OUT *out = data;

  snprintf(out->name, sizeof out->name, "%s", name);
}
static void out_description(void *data, struct wl_output *output,
                            const char *desc) {
  (void)data, (void)output, (void)desc;
}

static const struct wl_output_listener OUTPUT_LISTENER = {
    .geometry = out_geometry,
    .mode = out_mode,
    .done = out_done,
    .scale = out_scale,
    .name = out_name,
    .description = out_description};

/* --- the registry --- */

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *iface,
                            uint32_t version) {
  WLTOP *toplevel = data;
  if (strcmp(iface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0 &&
      !toplevel->manager) {
    toplevel->manager = wl_registry_bind(
        registry, name, &zwlr_foreign_toplevel_manager_v1_interface,
        version < 3 ? version : 3);
    zwlr_foreign_toplevel_manager_v1_add_listener(toplevel->manager,
                                                  &MANAGER_LISTENER, toplevel);
  }

  else if (strcmp(iface, wl_seat_interface.name) == 0 && !toplevel->seat) {
    toplevel->seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
  }

  else if (strcmp(iface, wl_output_interface.name) == 0) {
    OUT *out = calloc(1, sizeof *out);
    out->global = name;
    out->output = wl_registry_bind(registry, name, &wl_output_interface,
                                   version < 4 ? version : 4);
    wl_output_add_listener(out->output, &OUTPUT_LISTENER, out);
    out->next = toplevel->outputs;
    toplevel->outputs = out;
  }
}

static void registry_remove(void *data, struct wl_registry *registry,
                            uint32_t name) {
  (void)registry;
  WLTOP *toplevel = data;

  for (OUT **link = &toplevel->outputs; *link; link = &(*link)->next) {
    OUT *out = *link;
    if (out->global == name) {
      *link = out->next;
      for (TOP *top = toplevel->tops; top; top = top->next) {
        top_output_leave(top, NULL, out->output);
      }

      wl_output_destroy(out->output);
      free(out);
      return;
    }
  }
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = registry_global, .global_remove = registry_remove};

/* --- the connection --- */

/* drops the connection and everything on it; `toplevel` itself stays ws's
 * backend, inert (the store keeps no windows) */
static void disconnect(WLTOP *toplevel) {
  if (!toplevel->display) {
    return;
  }

  if (toplevel->reading) {
    wl_display_cancel_read(toplevel->display);
    toplevel->reading = 0;
  }

  while (toplevel->tops) {
    top_free(toplevel, toplevel->tops);
  }

  while (toplevel->outputs) {
    OUT *out = toplevel->outputs;
    toplevel->outputs = out->next;
    wl_output_destroy(out->output);
    free(out);
  }

  if (toplevel->manager) {
    zwlr_foreign_toplevel_manager_v1_destroy(toplevel->manager);
  }

  if (toplevel->seat) {
    wl_seat_destroy(toplevel->seat);
  }

  wl_registry_destroy(toplevel->registry);
  wl_display_disconnect(toplevel->display);
  toplevel->display = NULL;
  toplevel->manager = NULL;
  toplevel->seat = NULL;
}

static void lost(WLTOP *toplevel) {
  ctui_logf(E_ERR, "[CTUI_WM:WLTOP] - lost the compositor @ tick %d\n",
            ctui_tick_advance());
  disconnect(toplevel);
  ctui_wm_windows_reset(toplevel->ws);
}

/* --- the backend --- */

static int wltop_command(void *impl, const char *action, const char *id) {
  WLTOP *toplevel = impl;
  TOP *top = toplevel->display ? top_by_id(toplevel, id) : NULL;

  if (!top) {
    return -1;
  }

  const char *active = toplevel->ws->active;
  int is_active = active && strcmp(active, id) == 0;

  if (strcmp(action, "toggle") == 0 && is_active && !top->minimized) {
    zwlr_foreign_toplevel_handle_v1_set_minimized(top->handle);
  }

  else if (strcmp(action, "toggle") == 0 || strcmp(action, "activate") == 0) {
    if (top->minimized) {
      zwlr_foreign_toplevel_handle_v1_unset_minimized(top->handle);
    }

    if (toplevel->seat) {
      zwlr_foreign_toplevel_handle_v1_activate(top->handle, toplevel->seat);
    }
  }

  else if (strcmp(action, "minimize") == 0) {
    zwlr_foreign_toplevel_handle_v1_set_minimized(top->handle);
  }

  else if (strcmp(action, "close") == 0) {
    zwlr_foreign_toplevel_handle_v1_close(top->handle);
  }

  else {
    return -1;
  }

  wl_display_flush(toplevel->display);
  ctui_logf(E_INF, "[CTUI_WM:WLTOP] - %s %s @ tick %d\n", action, id,
            ctui_tick_advance());
  return 0;
}

static int wltop_place(void *impl, const char *id, const char *output, int x,
                       int y, int w, int h) {
  WLTOP *toplevel = impl;
  TOP *top = toplevel->display ? top_by_id(toplevel, id) : NULL;

  if (!top) {
    return -1;
  }

  const char *sock = getenv("SWAYSOCK");
  if (!sock || !*sock) {
    ctui_log(E_WRN, "[CTUI_WM:WLTOP] - placing windows needs the "
                    "compositor's IPC, and only sway's ($SWAYSOCK) is "
                    "known\n");
    return -1;
  }

  if (top->minimized) {
    zwlr_foreign_toplevel_handle_v1_unset_minimized(top->handle);
    wl_display_flush(toplevel->display);
  }

  return ctui_wm_sway_place(sock, top->app_id ? top->app_id : "",
                            top->title ? top->title : "", output, x, y, w, h);
}

static int wltop_prepare(void *impl, struct pollfd *poll_fds) {
  WLTOP *toplevel = impl;
  if (!toplevel->display) {
    return 0;
  }

  if (toplevel->reading) {
    /* a round that skipped dispatching (a failed re-exec) */
    wl_display_cancel_read(toplevel->display);
  }

  while (wl_display_prepare_read(toplevel->display) != 0) {
    if (wl_display_dispatch_pending(toplevel->display) < 0) {
      lost(toplevel);
      return 0;
    }
  }

  toplevel->reading = 1;
  wl_display_flush(toplevel->display);
  *poll_fds = (struct pollfd){.fd = wl_display_get_fd(toplevel->display),
                              .events = POLLIN};

  return 1;
}

static void wltop_dispatch(void *impl, const struct pollfd *poll_fds) {
  WLTOP *toplevel = impl;
  if (!toplevel->display || !toplevel->reading) {
    return;
  }

  toplevel->reading = 0;
  int ok = poll_fds->revents ? wl_display_read_events(toplevel->display) == 0
                             : (wl_display_cancel_read(toplevel->display), 1);

  if (!ok || wl_display_dispatch_pending(toplevel->display) < 0) {
    lost(toplevel);
  }
}

static void wltop_close(void *impl) {
  WLTOP *toplevel = impl;
  disconnect(toplevel);
  free(toplevel);
}

static const CTUI_WM_WINDOWS_BACKEND WLTOP_BACKEND = {.name = "wlr",
                                                      .command = wltop_command,
                                                      .place = wltop_place,
                                                      .prepare = wltop_prepare,
                                                      .dispatch =
                                                          wltop_dispatch,
                                                      .close = wltop_close};

int ctui_wm_wltop_open(CTUI_WM_WINDOWS *windows) {
  WLTOP *toplevel = calloc(1, sizeof *toplevel);
  toplevel->ws = windows;
  toplevel->display = wl_display_connect(NULL);

  if (!toplevel->display) {
    ctui_log(E_WRN, "[CTUI_WM:WLTOP] - no Wayland compositor to talk to\n");
    free(toplevel);
    return -1;
  }

  toplevel->registry = wl_display_get_registry(toplevel->display);
  wl_registry_add_listener(toplevel->registry, &REGISTRY_LISTENER, toplevel);
  wl_display_roundtrip(toplevel->display);

  if (!toplevel->manager) {
    ctui_log(E_INF, "[CTUI_WM:WLTOP] - the compositor has no "
                    "wlr-foreign-toplevel-management\n");
    wltop_close(toplevel);
    return -1;
  }

  windows->backend = &WLTOP_BACKEND;
  windows->impl = toplevel;
  /* the output names, then the toplevels (which name their outputs) */
  wl_display_roundtrip(toplevel->display);
  ctui_logf(E_INF,
            "[CTUI_WM:WLTOP] - following the compositor's windows "
            "@ tick %d\n",
            ctui_tick_advance());

  return 0;
}
