/* Monitors through wlr-output-management: see outman.h */
#define _POSIX_C_SOURCE 200809L

#include "compositor/outman.h"

#include "ctui.h"
#include "wlr-output-management-unstable-v1-client-protocol.h"

#include <errno.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wayland-client.h>

#define WAIT_MS 3000

/* a mode as the compositor tells it, with its object */
typedef struct MODE {
  struct zwlr_output_mode_v1 *obj;
  CTUI_WM_OUTMODE m;
  struct HEAD *head;
  struct MODE *next;
} MODE;

typedef struct HEAD {
  struct zwlr_output_head_v1 *obj;
  CTUI_WM_OUTHEAD h; /* modes filled in at "done" */
  MODE *modes;       /* newest first */
  MODE *current;
  CTUI_WM_OUTMAN *m;
  struct HEAD *next;
} HEAD;

struct CTUI_WM_OUTMAN {
  struct wl_display *display;
  struct wl_registry *registry;
  struct zwlr_output_manager_v1 *manager;
  uint32_t version;
  HEAD *heads;
  uint32_t serial;
  int done;     /* a "done" arrived since this was last cleared */
  int finished; /* the manager's gone */
  /* the public view, rebuilt at each "done" */
  CTUI_WM_OUTHEAD *view;
  CTUI_WM_OUTMODE *view_modes;
  int view_count;
  /* the pending configuration's answer: 0 none yet, 1 succeeded, -1
   * failed, -2 cancelled */
  int result;
};

/* --- modes --- */

static void mode_size(void *data, struct zwlr_output_mode_v1 *wlr_mode,
                      int32_t w, int32_t h) {
  (void)wlr_mode;
  MODE *mode = data;

  mode->m.width = w;
  mode->m.height = h;
}

static void mode_refresh(void *data, struct zwlr_output_mode_v1 *wlr_mode,
                         int32_t refresh) {
  (void)wlr_mode;
  ((MODE *)data)->m.refresh = refresh;
}

static void mode_preferred(void *data, struct zwlr_output_mode_v1 *wlr_mode) {
  (void)wlr_mode;
  ((MODE *)data)->m.preferred = 1;
}

static void mode_finished(void *data, struct zwlr_output_mode_v1 *wlr_mode) {
  MODE *mode = data;
  HEAD *head = mode->head;

  for (MODE **link = &head->modes; *link; link = &(*link)->next) {
    if (*link == mode) {
      *link = mode->next;
      break;
    }
  }

  if (head->current == mode) {
    head->current = NULL;
  }

  if (head->m->version >= 3) {
    zwlr_output_mode_v1_release(wlr_mode);
  }

  else {
    zwlr_output_mode_v1_destroy(wlr_mode);
  }

  free(mode);
}

static const struct zwlr_output_mode_v1_listener MODE_LISTENER = {
    .size = mode_size,
    .refresh = mode_refresh,
    .preferred = mode_preferred,
    .finished = mode_finished,
};

/* --- heads --- */

static void head_name(void *data, struct zwlr_output_head_v1 *wlr_head,
                      const char *name) {
  (void)wlr_head;
  HEAD *head = data;

  snprintf(head->h.name, sizeof head->h.name, "%s", name);
}

static void head_description(void *data, struct zwlr_output_head_v1 *wlr_head,
                             const char *desc) {
  (void)wlr_head;
  HEAD *head = data;

  snprintf(head->h.description, sizeof head->h.description, "%s", desc);
}

static void head_physical_size(void *data, struct zwlr_output_head_v1 *wlr_head,
                               int32_t w, int32_t h) {
  (void)wlr_head;
  HEAD *head = data;

  head->h.phys_w = w;
  head->h.phys_h = h;
}

static void head_mode(void *data, struct zwlr_output_head_v1 *wlr_head,
                      struct zwlr_output_mode_v1 *mode) {
  (void)wlr_head;
  HEAD *head = data;
  MODE *mode_at = calloc(1, sizeof *mode_at);

  if (!mode_at) {
    zwlr_output_mode_v1_destroy(mode);
    return;
  }

  mode_at->obj = mode;
  mode_at->head = head;
  mode_at->next = head->modes;
  head->modes = mode_at;
  zwlr_output_mode_v1_add_listener(mode, &MODE_LISTENER, mode_at);
}

static void head_enabled(void *data, struct zwlr_output_head_v1 *wlr_head,
                         int32_t enabled) {
  (void)wlr_head;
  HEAD *head = data;

  head->h.enabled = enabled != 0;
  if (!enabled) {
    head->current = NULL;
  }
}

static void head_current_mode(void *data, struct zwlr_output_head_v1 *wlr_head,
                              struct zwlr_output_mode_v1 *mode) {
  (void)wlr_head;
  HEAD *head = data;

  head->current = NULL;
  for (MODE *mode_at = head->modes; mode_at; mode_at = mode_at->next) {
    if (mode_at->obj == mode) {
      head->current = mode_at;
    }
  }
}

static void head_position(void *data, struct zwlr_output_head_v1 *wlr_head,
                          int32_t x, int32_t y) {
  (void)wlr_head;
  HEAD *head = data;

  head->h.x = x;
  head->h.y = y;
}

static void head_transform(void *data, struct zwlr_output_head_v1 *wlr_head,
                           int32_t transform) {
  (void)wlr_head;
  ((HEAD *)data)->h.transform = transform;
}

static void head_scale(void *data, struct zwlr_output_head_v1 *wlr_head,
                       wl_fixed_t scale) {
  (void)wlr_head;
  ((HEAD *)data)->h.scale = wl_fixed_to_double(scale);
}

static void head_finished(void *data, struct zwlr_output_head_v1 *wlr_head) {
  HEAD *head = data;
  CTUI_WM_OUTMAN *outman = head->m;

  for (HEAD **link = &outman->heads; *link; link = &(*link)->next) {
    if (*link == head) {
      *link = head->next;
      break;
    }
  }

  while (head->modes) {
    MODE *mode = head->modes;
    head->modes = mode->next;

    if (outman->version >= 3) {
      zwlr_output_mode_v1_release(mode->obj);
    }

    else {
      zwlr_output_mode_v1_destroy(mode->obj);
    }

    free(mode);
  }

  if (outman->version >= 3) {
    zwlr_output_head_v1_release(wlr_head);
  }

  else {
    zwlr_output_head_v1_destroy(wlr_head);
  }

  free(head);
}

static void head_make(void *data, struct zwlr_output_head_v1 *wlr_head,
                      const char *text) {
  (void)wlr_head;
  HEAD *head = data;

  snprintf(head->h.make, sizeof head->h.make, "%s", text);
}

static void head_model(void *data, struct zwlr_output_head_v1 *wlr_head,
                       const char *text) {
  (void)wlr_head;
  HEAD *head = data;

  snprintf(head->h.model, sizeof head->h.model, "%s", text);
}

static void head_serial(void *data, struct zwlr_output_head_v1 *wlr_head,
                        const char *text) {
  (void)wlr_head;
  HEAD *head = data;

  snprintf(head->h.serial, sizeof head->h.serial, "%s", text);
}

static void head_adaptive_sync(void *data, struct zwlr_output_head_v1 *wlr_head,
                               uint32_t state) {
  (void)wlr_head;
  ((HEAD *)data)->h.adaptive_sync =
      state == ZWLR_OUTPUT_HEAD_V1_ADAPTIVE_SYNC_STATE_ENABLED;
}

static const struct zwlr_output_head_v1_listener HEAD_LISTENER = {
    .name = head_name,
    .description = head_description,
    .physical_size = head_physical_size,
    .mode = head_mode,
    .enabled = head_enabled,
    .current_mode = head_current_mode,
    .position = head_position,
    .transform = head_transform,
    .scale = head_scale,
    .finished = head_finished,
    .make = head_make,
    .model = head_model,
    .serial_number = head_serial,
    .adaptive_sync = head_adaptive_sync,
};

/* --- the manager --- */

/* the public view from the heads, in the compositor's order (oldest
 * first) with each head's modes in theirs */
static void rebuild(CTUI_WM_OUTMAN *outman) {
  free(outman->view);
  free(outman->view_modes);
  outman->view = NULL;
  outman->view_modes = NULL;
  int heads = 0;
  int modes = 0;

  for (HEAD *head = outman->heads; head; head = head->next) {
    heads++;
    for (MODE *mode = head->modes; mode; mode = mode->next) {
      modes++;
    }
  }

  outman->view = calloc((size_t)heads + 1, sizeof *outman->view);
  outman->view_modes = calloc((size_t)modes + 1, sizeof *outman->view_modes);

  if (!outman->view || !outman->view_modes) {
    outman->view_count = 0;
    return;
  }

  int at = heads;
  int mat = modes;

  for (HEAD *head = outman->heads; head; head = head->next) {
    /* newest first: fill back */
    CTUI_WM_OUTHEAD *outhead = &outman->view[--at];
    *outhead = head->h;
    int count = 0;

    for (MODE *mode = head->modes; mode; mode = mode->next) {
      count++;
    }

    mat -= count;
    outhead->modes = &outman->view_modes[mat];
    outhead->mode_count = count;
    outhead->current = -1;
    int mode_at = count;

    for (MODE *mode = head->modes; mode; mode = mode->next) {
      outhead->modes[--mode_at] = mode->m;
      if (mode == head->current) {
        outhead->current = mode_at;
        outhead->cur_w = mode->m.width;
        outhead->cur_h = mode->m.height;
        outhead->cur_refresh = mode->m.refresh;
      }
    }
  }

  outman->view_count = heads;
}

static void manager_head(void *data, struct zwlr_output_manager_v1 *manager,
                         struct zwlr_output_head_v1 *head) {
  (void)manager;
  CTUI_WM_OUTMAN *outman = data;
  HEAD *new_head = calloc(1, sizeof *new_head);

  if (!new_head) {
    zwlr_output_head_v1_destroy(head);
    return;
  }

  new_head->obj = head;
  new_head->m = outman;
  new_head->h.scale = 1;
  new_head->h.adaptive_sync = -1;
  new_head->next = outman->heads;
  outman->heads = new_head;
  zwlr_output_head_v1_add_listener(head, &HEAD_LISTENER, new_head);
}

static void manager_done(void *data, struct zwlr_output_manager_v1 *manager,
                         uint32_t serial) {
  (void)manager;
  CTUI_WM_OUTMAN *outman = data;

  outman->serial = serial;
  outman->done = 1;
  rebuild(outman);
}

static void manager_finished(void *data,
                             struct zwlr_output_manager_v1 *manager) {
  (void)manager;
  ((CTUI_WM_OUTMAN *)data)->finished = 1;
}

static const struct zwlr_output_manager_v1_listener MANAGER_LISTENER = {
    .head = manager_head,
    .done = manager_done,
    .finished = manager_finished,
};

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *iface,
                            uint32_t version) {
  CTUI_WM_OUTMAN *outman = data;
  if (strcmp(iface, zwlr_output_manager_v1_interface.name) == 0 &&
      !outman->manager) {
    outman->version = version < 4 ? version : 4;
    outman->manager = wl_registry_bind(
        registry, name, &zwlr_output_manager_v1_interface, outman->version);
    zwlr_output_manager_v1_add_listener(outman->manager, &MANAGER_LISTENER,
                                        outman);
  }
}

static void registry_remove(void *data, struct wl_registry *registry,
                            uint32_t name) {
  (void)data, (void)registry, (void)name;
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = registry_global,
    .global_remove = registry_remove,
};

/* --- waiting --- */

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

/* dispatches until *flag is set (or WAIT_MS): 0, or -1 */
static int wait_for(CTUI_WM_OUTMAN *outman, const int *flag) {
  long end = now_ms() + WAIT_MS;
  while (!*flag) {
    if (wl_display_dispatch_pending(outman->display) < 0) {
      return -1;
    }

    if (*flag) {
      break;
    }

    long left = end - now_ms();
    if (left <= 0) {
      return -1;
    }

    while (wl_display_prepare_read(outman->display) != 0) {
      if (wl_display_dispatch_pending(outman->display) < 0) {
        return -1;
      }
    }

    if (wl_display_flush(outman->display) < 0 && errno != EAGAIN) {
      wl_display_cancel_read(outman->display);
      return -1;
    }

    struct pollfd poll_fd = {.fd = wl_display_get_fd(outman->display),
                             .events = POLLIN};
    int rc = poll(&poll_fd, 1, (int)left);

    if (rc <= 0) {
      wl_display_cancel_read(outman->display);
      if (rc < 0 && errno != EINTR) {
        return -1;
      }

      continue;
    }

    if (wl_display_read_events(outman->display) < 0) {
      return -1;
    }
  }

  return 0;
}

CTUI_WM_OUTMAN *ctui_wm_outman_open(char *err, size_t err_cap) {
  CTUI_WM_OUTMAN *outman = calloc(1, sizeof *outman);
  if (!outman) {
    snprintf(err, err_cap, "out of memory");
    return NULL;
  }

  outman->display = wl_display_connect(NULL);
  if (!outman->display) {
    snprintf(err, err_cap, "no Wayland compositor to ask");
    free(outman);
    return NULL;
  }

  outman->registry = wl_display_get_registry(outman->display);
  wl_registry_add_listener(outman->registry, &REGISTRY_LISTENER, outman);

  if (wl_display_roundtrip(outman->display) < 0 || !outman->manager) {
    snprintf(err, err_cap,
             "the compositor has no wlr-output-management "
             "(KWin: its own display settings)");
    ctui_wm_outman_close(outman);
    return NULL;
  }

  if (wait_for(outman, &outman->done) != 0) {
    snprintf(err, err_cap, "the compositor didn't list its outputs");
    ctui_wm_outman_close(outman);
    return NULL;
  }

  return outman;
}

void ctui_wm_outman_close(CTUI_WM_OUTMAN *outman) {
  if (!outman) {
    return;
  }

  while (outman->heads) {
    HEAD *head = outman->heads;
    outman->heads = head->next;

    while (head->modes) {
      MODE *mode = head->modes;
      head->modes = mode->next;
      zwlr_output_mode_v1_destroy(mode->obj);
      free(mode);
    }

    zwlr_output_head_v1_destroy(head->obj);
    free(head);
  }

  if (outman->manager) {
    zwlr_output_manager_v1_destroy(outman->manager);
  }

  if (outman->registry) {
    wl_registry_destroy(outman->registry);
  }

  if (outman->display) {
    wl_display_disconnect(outman->display);
  }

  free(outman->view);
  free(outman->view_modes);
  free(outman);
}

int ctui_wm_outman_heads(CTUI_WM_OUTMAN *outman,
                         const CTUI_WM_OUTHEAD **heads) {
  *heads = outman->view;
  return outman->view_count;
}

int ctui_wm_outman_refresh(CTUI_WM_OUTMAN *outman) {
  /* whatever arrived meanwhile; a roundtrip makes sure it all did */
  if (wl_display_roundtrip(outman->display) < 0) {
    return -1;
  }

  return 0;
}

/* --- applying --- */

static void
config_succeeded(void *data,
                 struct zwlr_output_configuration_v1 *configuration) {
  (void)configuration;
  ((CTUI_WM_OUTMAN *)data)->result = 1;
}

static void config_failed(void *data,
                          struct zwlr_output_configuration_v1 *configuration) {
  (void)configuration;
  ((CTUI_WM_OUTMAN *)data)->result = -1;
}

static void
config_cancelled(void *data,
                 struct zwlr_output_configuration_v1 *configuration) {
  (void)configuration;
  ((CTUI_WM_OUTMAN *)data)->result = -2;
}

static const struct zwlr_output_configuration_v1_listener CONFIG_LISTENER = {
    .succeeded = config_succeeded,
    .failed = config_failed,
    .cancelled = config_cancelled,
};

static MODE *find_mode(HEAD *head, int index) {
  /* the view's index counts oldest first; the list is newest first */
  int count = 0;
  for (MODE *mode = head->modes; mode; mode = mode->next) {
    count++;
  }

  int mode_at = count - 1 - index;
  for (MODE *mode = head->modes; mode; mode = mode->next, mode_at--) {
    if (mode_at == 0) {
      return mode;
    }
  }

  return NULL;
}

int ctui_wm_outman_apply(CTUI_WM_OUTMAN *outman, const CTUI_WM_OUTPUT_CFG *sets,
                         int count, int test, char *err, size_t err_cap) {
  if (outman->finished) {
    snprintf(err, err_cap, "the compositor's output manager is gone");
    return -1;
  }

  struct zwlr_output_configuration_v1 *cfg =
      zwlr_output_manager_v1_create_configuration(outman->manager,
                                                  outman->serial);
  zwlr_output_configuration_v1_add_listener(cfg, &CONFIG_LISTENER, outman);
  /* the configuration's heads: the protocol has no request to destroy
   * them (they go with it), but their proxies are ours to free */
  struct zwlr_output_configuration_head_v1 **chs =
      calloc((size_t)outman->view_count + 1, sizeof *chs);
  int nch = 0;
  int view_at = outman->view_count;

  for (HEAD *head = outman->heads; head; head = head->next) {
    const CTUI_WM_OUTHEAD *view = &outman->view[--view_at];
    const CTUI_WM_OUTPUT_CFG *config = NULL;

    for (int i = 0; i < count; i++) {
      if (strcmp(sets[i].name, head->h.name) == 0) {
        config = &sets[i];
      }
    }

    int on = config ? config->enabled : head->h.enabled;
    if (!on) {
      zwlr_output_configuration_v1_disable_head(cfg, head->obj);
      continue;
    }

    struct zwlr_output_configuration_head_v1 *ch =
        zwlr_output_configuration_v1_enable_head(cfg, head->obj);
    chs[nch++] = ch;

    if (!config) {
      continue; /* as it is */
    }

    if (config->width > 0) {
      int found = ctui_wm_outman_match(view, config->width, config->height,
                                       config->refresh);
      MODE *mode = found >= 0 ? find_mode(head, found) : NULL;

      if (mode) {
        zwlr_output_configuration_head_v1_set_mode(ch, mode->obj);
      }

      else {
        zwlr_output_configuration_head_v1_set_custom_mode(
            ch, config->width, config->height, config->refresh);
      }
    }

    else if (!head->h.enabled && head->modes) {
      /* turned on without a mode: its preferred one */
      int found_at = ctui_wm_outman_match(view, 0, 0, 0);
      MODE *mode = found_at >= 0 ? find_mode(head, found_at) : NULL;

      if (mode) {
        zwlr_output_configuration_head_v1_set_mode(ch, mode->obj);
      }
    }

    if (config->has_pos) {
      zwlr_output_configuration_head_v1_set_position(ch, config->x, config->y);
    }

    if (config->transform >= 0) {
      zwlr_output_configuration_head_v1_set_transform(ch, config->transform);
    }

    if (config->scale > 0) {
      zwlr_output_configuration_head_v1_set_scale(
          ch, wl_fixed_from_double(config->scale));
    }

    if (config->adaptive_sync >= 0 && outman->version >= 4) {
      zwlr_output_configuration_head_v1_set_adaptive_sync(
          ch, config->adaptive_sync
                  ? ZWLR_OUTPUT_HEAD_V1_ADAPTIVE_SYNC_STATE_ENABLED
                  : ZWLR_OUTPUT_HEAD_V1_ADAPTIVE_SYNC_STATE_DISABLED);
    }
  }

  outman->result = 0;
  outman->done = 0; /* the new state's "done": before or after "succeeded" */

  if (test) {
    zwlr_output_configuration_v1_test(cfg);
  }

  else {
    zwlr_output_configuration_v1_apply(cfg);
  }

  int answered = wait_for(outman, &outman->result) == 0;
  zwlr_output_configuration_v1_destroy(cfg);

  for (int i = 0; i < nch; i++) {
    wl_proxy_destroy((struct wl_proxy *)chs[i]);
  }

  free(chs);
  if (!answered) {
    snprintf(err, err_cap, "the compositor didn't answer");
    return -1;
  }

  if (outman->result == -2) {
    snprintf(err, err_cap, "the monitors changed meanwhile: try again");
    ctui_wm_outman_refresh(outman);
    return -1;
  }

  if (outman->result < 0) {
    snprintf(err, err_cap, "the compositor refused it");
    return -1;
  }

  if (!test && !outman->done) {
    wait_for(outman,
             &outman->done); /* the new state, if it didn't come first */
  }

  return 0;
}

/* --- without a connection --- */

int ctui_wm_outman_match(const CTUI_WM_OUTHEAD *h, int width, int height,
                         int refresh) {
  int best = -1;
  for (int i = 0; i < h->mode_count; i++) {
    const CTUI_WM_OUTMODE *mode = &h->modes[i];
    if (width == 0 && height == 0) {
      /* any size: the preferred one */
      if (mode->preferred) {
        return i;
      }

      if (best < 0) {
        best = i;
      }

      continue;
    }

    if (mode->width != width || mode->height != height) {
      continue;
    }

    if (refresh > 0) {
      int distance = abs(mode->refresh - refresh);
      if (distance <= 1000 &&
          (best < 0 || distance < abs(h->modes[best].refresh - refresh))) {
        best = i;
      }
    }

    else if (best < 0 || (mode->preferred && !h->modes[best].preferred) ||
             (mode->preferred == h->modes[best].preferred &&
              mode->refresh > h->modes[best].refresh)) {
      best = i;
    }
  }

  return best;
}

int ctui_wm_outman_differs(const CTUI_WM_OUTHEAD *h,
                           const CTUI_WM_OUTPUT_CFG *config) {
  if (config->enabled != h->enabled) {
    return 1;
  }

  if (!config->enabled) {
    return 0;
  }

  if (config->width > 0) {
    int found =
        ctui_wm_outman_match(h, config->width, config->height, config->refresh);
    if (found >= 0 ? found != h->current
                   : (h->cur_w != config->width || h->cur_h != config->height ||
                      (config->refresh &&
                       abs(h->cur_refresh - config->refresh) > 1000))) {
      return 1;
    }
  }

  return (config->has_pos && (config->x != h->x || config->y != h->y)) ||
         (config->scale > 0 && fabs(config->scale - h->scale) > 0.001) ||
         (config->transform >= 0 && config->transform != h->transform) ||
         (config->adaptive_sync >= 0 && h->adaptive_sync >= 0 &&
          config->adaptive_sync != h->adaptive_sync);
}

void ctui_wm_outman_state(const CTUI_WM_OUTHEAD *h, CTUI_WM_OUTPUT_CFG *out) {
  *out = (CTUI_WM_OUTPUT_CFG){.name = h->name,
                              .enabled = h->enabled,
                              .transform = h->transform,
                              .adaptive_sync = h->adaptive_sync};
  if (!h->enabled) {
    out->transform = -1;
    return;
  }

  out->width = h->current >= 0 ? h->modes[h->current].width : h->cur_w;
  out->height = h->current >= 0 ? h->modes[h->current].height : h->cur_h;
  out->refresh =
      h->current >= 0 ? h->modes[h->current].refresh : h->cur_refresh;
  out->has_pos = 1;
  out->x = h->x;
  out->y = h->y;
  out->scale = h->scale;
}

void ctui_wm_outman_mode_text(int width, int height, int refresh, char *out,
                              size_t cap) {
  if (refresh <= 0) {
    snprintf(out, cap, "%dx%d", width, height);
    return;
  }

  char hz[32];
  snprintf(hz, sizeof hz, "%.3f", refresh / 1000.0);
  char *end = hz + strlen(hz) - 1; /* 120.000 -> 120, 119.998 stays */

  while (*end == '0') {
    *end-- = '\0';
  }

  if (*end == '.') {
    *end = '\0';
  }

  snprintf(out, cap, "%dx%d@%s", width, height, hz);
}
