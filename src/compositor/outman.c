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

static void mode_size(void *data, struct zwlr_output_mode_v1 *o, int32_t w,
                      int32_t h) {
  (void)o;
  MODE *md = data;
  md->m.width = w;
  md->m.height = h;
}

static void mode_refresh(void *data, struct zwlr_output_mode_v1 *o,
                         int32_t refresh) {
  (void)o;
  ((MODE *)data)->m.refresh = refresh;
}

static void mode_preferred(void *data, struct zwlr_output_mode_v1 *o) {
  (void)o;
  ((MODE *)data)->m.preferred = 1;
}

static void mode_finished(void *data, struct zwlr_output_mode_v1 *o) {
  MODE *md = data;
  HEAD *hd = md->head;
  for (MODE **p = &hd->modes; *p; p = &(*p)->next) {
    if (*p == md) {
      *p = md->next;
      break;
    }
  }
  if (hd->current == md) {
    hd->current = NULL;
  }
  if (hd->m->version >= 3) {
    zwlr_output_mode_v1_release(o);
  } else {
    zwlr_output_mode_v1_destroy(o);
  }
  free(md);
}

static const struct zwlr_output_mode_v1_listener MODE_LISTENER = {
    .size = mode_size,
    .refresh = mode_refresh,
    .preferred = mode_preferred,
    .finished = mode_finished,
};

/* --- heads --- */

static void head_name(void *data, struct zwlr_output_head_v1 *o,
                      const char *name) {
  (void)o;
  HEAD *hd = data;
  snprintf(hd->h.name, sizeof hd->h.name, "%s", name);
}

static void head_description(void *data, struct zwlr_output_head_v1 *o,
                             const char *d) {
  (void)o;
  HEAD *hd = data;
  snprintf(hd->h.description, sizeof hd->h.description, "%s", d);
}

static void head_physical_size(void *data, struct zwlr_output_head_v1 *o,
                               int32_t w, int32_t h) {
  (void)o;
  HEAD *hd = data;
  hd->h.phys_w = w;
  hd->h.phys_h = h;
}

static void head_mode(void *data, struct zwlr_output_head_v1 *o,
                      struct zwlr_output_mode_v1 *mode) {
  (void)o;
  HEAD *hd = data;
  MODE *md = calloc(1, sizeof *md);
  if (!md) {
    zwlr_output_mode_v1_destroy(mode);
    return;
  }
  md->obj = mode;
  md->head = hd;
  md->next = hd->modes;
  hd->modes = md;
  zwlr_output_mode_v1_add_listener(mode, &MODE_LISTENER, md);
}

static void head_enabled(void *data, struct zwlr_output_head_v1 *o,
                         int32_t enabled) {
  (void)o;
  HEAD *hd = data;
  hd->h.enabled = enabled != 0;
  if (!enabled) {
    hd->current = NULL;
  }
}

static void head_current_mode(void *data, struct zwlr_output_head_v1 *o,
                              struct zwlr_output_mode_v1 *mode) {
  (void)o;
  HEAD *hd = data;
  hd->current = NULL;
  for (MODE *md = hd->modes; md; md = md->next) {
    if (md->obj == mode) {
      hd->current = md;
    }
  }
}

static void head_position(void *data, struct zwlr_output_head_v1 *o, int32_t x,
                          int32_t y) {
  (void)o;
  HEAD *hd = data;
  hd->h.x = x;
  hd->h.y = y;
}

static void head_transform(void *data, struct zwlr_output_head_v1 *o,
                           int32_t t) {
  (void)o;
  ((HEAD *)data)->h.transform = t;
}

static void head_scale(void *data, struct zwlr_output_head_v1 *o,
                       wl_fixed_t scale) {
  (void)o;
  ((HEAD *)data)->h.scale = wl_fixed_to_double(scale);
}

static void head_finished(void *data, struct zwlr_output_head_v1 *o) {
  HEAD *hd = data;
  CTUI_WM_OUTMAN *m = hd->m;
  for (HEAD **p = &m->heads; *p; p = &(*p)->next) {
    if (*p == hd) {
      *p = hd->next;
      break;
    }
  }
  while (hd->modes) {
    MODE *md = hd->modes;
    hd->modes = md->next;
    if (m->version >= 3) {
      zwlr_output_mode_v1_release(md->obj);
    } else {
      zwlr_output_mode_v1_destroy(md->obj);
    }
    free(md);
  }
  if (m->version >= 3) {
    zwlr_output_head_v1_release(o);
  } else {
    zwlr_output_head_v1_destroy(o);
  }
  free(hd);
}

static void head_make(void *data, struct zwlr_output_head_v1 *o,
                      const char *s) {
  (void)o;
  HEAD *hd = data;
  snprintf(hd->h.make, sizeof hd->h.make, "%s", s);
}

static void head_model(void *data, struct zwlr_output_head_v1 *o,
                       const char *s) {
  (void)o;
  HEAD *hd = data;
  snprintf(hd->h.model, sizeof hd->h.model, "%s", s);
}

static void head_serial(void *data, struct zwlr_output_head_v1 *o,
                        const char *s) {
  (void)o;
  HEAD *hd = data;
  snprintf(hd->h.serial, sizeof hd->h.serial, "%s", s);
}

static void head_adaptive_sync(void *data, struct zwlr_output_head_v1 *o,
                               uint32_t state) {
  (void)o;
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
static void rebuild(CTUI_WM_OUTMAN *m) {
  free(m->view);
  free(m->view_modes);
  m->view = NULL;
  m->view_modes = NULL;
  int heads = 0, modes = 0;
  for (HEAD *hd = m->heads; hd; hd = hd->next) {
    heads++;
    for (MODE *md = hd->modes; md; md = md->next) {
      modes++;
    }
  }
  m->view = calloc((size_t)heads + 1, sizeof *m->view);
  m->view_modes = calloc((size_t)modes + 1, sizeof *m->view_modes);
  if (!m->view || !m->view_modes) {
    m->view_count = 0;
    return;
  }
  int at = heads, mat = modes;
  for (HEAD *hd = m->heads; hd; hd = hd->next) { /* newest first: fill back */
    CTUI_WM_OUTHEAD *v = &m->view[--at];
    *v = hd->h;
    int n = 0;
    for (MODE *md = hd->modes; md; md = md->next) {
      n++;
    }
    mat -= n;
    v->modes = &m->view_modes[mat];
    v->mode_count = n;
    v->current = -1;
    int k = n;
    for (MODE *md = hd->modes; md; md = md->next) {
      v->modes[--k] = md->m;
      if (md == hd->current) {
        v->current = k;
        v->cur_w = md->m.width;
        v->cur_h = md->m.height;
        v->cur_refresh = md->m.refresh;
      }
    }
  }
  m->view_count = heads;
}

static void manager_head(void *data, struct zwlr_output_manager_v1 *o,
                         struct zwlr_output_head_v1 *head) {
  (void)o;
  CTUI_WM_OUTMAN *m = data;
  HEAD *hd = calloc(1, sizeof *hd);
  if (!hd) {
    zwlr_output_head_v1_destroy(head);
    return;
  }
  hd->obj = head;
  hd->m = m;
  hd->h.scale = 1;
  hd->h.adaptive_sync = -1;
  hd->next = m->heads;
  m->heads = hd;
  zwlr_output_head_v1_add_listener(head, &HEAD_LISTENER, hd);
}

static void manager_done(void *data, struct zwlr_output_manager_v1 *o,
                         uint32_t serial) {
  (void)o;
  CTUI_WM_OUTMAN *m = data;
  m->serial = serial;
  m->done = 1;
  rebuild(m);
}

static void manager_finished(void *data, struct zwlr_output_manager_v1 *o) {
  (void)o;
  ((CTUI_WM_OUTMAN *)data)->finished = 1;
}

static const struct zwlr_output_manager_v1_listener MANAGER_LISTENER = {
    .head = manager_head,
    .done = manager_done,
    .finished = manager_finished,
};

static void registry_global(void *data, struct wl_registry *r, uint32_t name,
                            const char *iface, uint32_t version) {
  CTUI_WM_OUTMAN *m = data;
  if (strcmp(iface, zwlr_output_manager_v1_interface.name) == 0 &&
      !m->manager) {
    m->version = version < 4 ? version : 4;
    m->manager = wl_registry_bind(r, name, &zwlr_output_manager_v1_interface,
                                  m->version);
    zwlr_output_manager_v1_add_listener(m->manager, &MANAGER_LISTENER, m);
  }
}

static void registry_remove(void *data, struct wl_registry *r, uint32_t name) {
  (void)data, (void)r, (void)name;
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = registry_global,
    .global_remove = registry_remove,
};

/* --- waiting --- */

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* dispatches until *flag is set (or WAIT_MS): 0, or -1 */
static int wait_for(CTUI_WM_OUTMAN *m, const int *flag) {
  long end = now_ms() + WAIT_MS;
  while (!*flag) {
    if (wl_display_dispatch_pending(m->display) < 0) {
      return -1;
    }
    if (*flag) {
      break;
    }
    long left = end - now_ms();
    if (left <= 0) {
      return -1;
    }
    while (wl_display_prepare_read(m->display) != 0) {
      if (wl_display_dispatch_pending(m->display) < 0) {
        return -1;
      }
    }
    if (wl_display_flush(m->display) < 0 && errno != EAGAIN) {
      wl_display_cancel_read(m->display);
      return -1;
    }
    struct pollfd pfd = {.fd = wl_display_get_fd(m->display), .events = POLLIN};
    int rc = poll(&pfd, 1, (int)left);
    if (rc <= 0) {
      wl_display_cancel_read(m->display);
      if (rc < 0 && errno != EINTR) {
        return -1;
      }
      continue;
    }
    if (wl_display_read_events(m->display) < 0) {
      return -1;
    }
  }
  return 0;
}

CTUI_WM_OUTMAN *ctui_wm_outman_open(char *err, size_t err_cap) {
  CTUI_WM_OUTMAN *m = calloc(1, sizeof *m);
  if (!m) {
    snprintf(err, err_cap, "out of memory");
    return NULL;
  }
  m->display = wl_display_connect(NULL);
  if (!m->display) {
    snprintf(err, err_cap, "no Wayland compositor to ask");
    free(m);
    return NULL;
  }
  m->registry = wl_display_get_registry(m->display);
  wl_registry_add_listener(m->registry, &REGISTRY_LISTENER, m);
  if (wl_display_roundtrip(m->display) < 0 || !m->manager) {
    snprintf(err, err_cap,
             "the compositor has no wlr-output-management "
             "(KWin: its own display settings)");
    ctui_wm_outman_close(m);
    return NULL;
  }
  if (wait_for(m, &m->done) != 0) {
    snprintf(err, err_cap, "the compositor didn't list its outputs");
    ctui_wm_outman_close(m);
    return NULL;
  }
  return m;
}

void ctui_wm_outman_close(CTUI_WM_OUTMAN *m) {
  if (!m) {
    return;
  }
  while (m->heads) {
    HEAD *hd = m->heads;
    m->heads = hd->next;
    while (hd->modes) {
      MODE *md = hd->modes;
      hd->modes = md->next;
      zwlr_output_mode_v1_destroy(md->obj);
      free(md);
    }
    zwlr_output_head_v1_destroy(hd->obj);
    free(hd);
  }
  if (m->manager) {
    zwlr_output_manager_v1_destroy(m->manager);
  }
  if (m->registry) {
    wl_registry_destroy(m->registry);
  }
  if (m->display) {
    wl_display_disconnect(m->display);
  }
  free(m->view);
  free(m->view_modes);
  free(m);
}

int ctui_wm_outman_heads(CTUI_WM_OUTMAN *m, const CTUI_WM_OUTHEAD **heads) {
  *heads = m->view;
  return m->view_count;
}

int ctui_wm_outman_refresh(CTUI_WM_OUTMAN *m) {
  /* whatever arrived meanwhile; a roundtrip makes sure it all did */
  if (wl_display_roundtrip(m->display) < 0) {
    return -1;
  }
  return 0;
}

/* --- applying --- */

static void config_succeeded(void *data,
                             struct zwlr_output_configuration_v1 *o) {
  (void)o;
  ((CTUI_WM_OUTMAN *)data)->result = 1;
}

static void config_failed(void *data, struct zwlr_output_configuration_v1 *o) {
  (void)o;
  ((CTUI_WM_OUTMAN *)data)->result = -1;
}

static void config_cancelled(void *data,
                             struct zwlr_output_configuration_v1 *o) {
  (void)o;
  ((CTUI_WM_OUTMAN *)data)->result = -2;
}

static const struct zwlr_output_configuration_v1_listener CONFIG_LISTENER = {
    .succeeded = config_succeeded,
    .failed = config_failed,
    .cancelled = config_cancelled,
};

static MODE *find_mode(HEAD *hd, int index) {
  /* the view's index counts oldest first; the list is newest first */
  int n = 0;
  for (MODE *md = hd->modes; md; md = md->next) {
    n++;
  }
  int k = n - 1 - index;
  for (MODE *md = hd->modes; md; md = md->next, k--) {
    if (k == 0) {
      return md;
    }
  }
  return NULL;
}

int ctui_wm_outman_apply(CTUI_WM_OUTMAN *m, const CTUI_WM_OUTPUT_CFG *sets,
                         int n, int test, char *err, size_t err_cap) {
  if (m->finished) {
    snprintf(err, err_cap, "the compositor's output manager is gone");
    return -1;
  }
  struct zwlr_output_configuration_v1 *cfg =
      zwlr_output_manager_v1_create_configuration(m->manager, m->serial);
  zwlr_output_configuration_v1_add_listener(cfg, &CONFIG_LISTENER, m);
  /* the configuration's heads: the protocol has no request to destroy
   * them (they go with it), but their proxies are ours to free */
  struct zwlr_output_configuration_head_v1 **chs =
      calloc((size_t)m->view_count + 1, sizeof *chs);
  int nch = 0;
  int vi = m->view_count;
  for (HEAD *hd = m->heads; hd; hd = hd->next) {
    const CTUI_WM_OUTHEAD *view = &m->view[--vi];
    const CTUI_WM_OUTPUT_CFG *c = NULL;
    for (int i = 0; i < n; i++) {
      if (strcmp(sets[i].name, hd->h.name) == 0) {
        c = &sets[i];
      }
    }
    int on = c ? c->enabled : hd->h.enabled;
    if (!on) {
      zwlr_output_configuration_v1_disable_head(cfg, hd->obj);
      continue;
    }
    struct zwlr_output_configuration_head_v1 *ch =
        zwlr_output_configuration_v1_enable_head(cfg, hd->obj);
    chs[nch++] = ch;
    if (!c) {
      continue; /* as it is */
    }
    if (c->width > 0) {
      int k = ctui_wm_outman_match(view, c->width, c->height, c->refresh);
      MODE *md = k >= 0 ? find_mode(hd, k) : NULL;
      if (md) {
        zwlr_output_configuration_head_v1_set_mode(ch, md->obj);
      } else {
        zwlr_output_configuration_head_v1_set_custom_mode(
            ch, c->width, c->height, c->refresh);
      }
    } else if (!hd->h.enabled && hd->modes) {
      /* turned on without a mode: its preferred one */
      int k = ctui_wm_outman_match(view, 0, 0, 0);
      MODE *md = k >= 0 ? find_mode(hd, k) : NULL;
      if (md) {
        zwlr_output_configuration_head_v1_set_mode(ch, md->obj);
      }
    }
    if (c->has_pos) {
      zwlr_output_configuration_head_v1_set_position(ch, c->x, c->y);
    }
    if (c->transform >= 0) {
      zwlr_output_configuration_head_v1_set_transform(ch, c->transform);
    }
    if (c->scale > 0) {
      zwlr_output_configuration_head_v1_set_scale(
          ch, wl_fixed_from_double(c->scale));
    }
    if (c->adaptive_sync >= 0 && m->version >= 4) {
      zwlr_output_configuration_head_v1_set_adaptive_sync(
          ch, c->adaptive_sync
                  ? ZWLR_OUTPUT_HEAD_V1_ADAPTIVE_SYNC_STATE_ENABLED
                  : ZWLR_OUTPUT_HEAD_V1_ADAPTIVE_SYNC_STATE_DISABLED);
    }
  }
  m->result = 0;
  m->done = 0; /* the new state's "done": before or after "succeeded" */
  if (test) {
    zwlr_output_configuration_v1_test(cfg);
  } else {
    zwlr_output_configuration_v1_apply(cfg);
  }
  int answered = wait_for(m, &m->result) == 0;
  zwlr_output_configuration_v1_destroy(cfg);
  for (int i = 0; i < nch; i++) {
    wl_proxy_destroy((struct wl_proxy *)chs[i]);
  }
  free(chs);
  if (!answered) {
    snprintf(err, err_cap, "the compositor didn't answer");
    return -1;
  }
  if (m->result == -2) {
    snprintf(err, err_cap, "the monitors changed meanwhile: try again");
    ctui_wm_outman_refresh(m);
    return -1;
  }
  if (m->result < 0) {
    snprintf(err, err_cap, "the compositor refused it");
    return -1;
  }
  if (!test && !m->done) {
    wait_for(m, &m->done); /* the new state, if it didn't come first */
  }
  return 0;
}

/* --- without a connection --- */

int ctui_wm_outman_match(const CTUI_WM_OUTHEAD *h, int width, int height,
                         int refresh) {
  int best = -1;
  for (int i = 0; i < h->mode_count; i++) {
    const CTUI_WM_OUTMODE *md = &h->modes[i];
    if (width == 0 && height == 0) { /* any size: the preferred one */
      if (md->preferred) {
        return i;
      }
      if (best < 0) {
        best = i;
      }
      continue;
    }
    if (md->width != width || md->height != height) {
      continue;
    }
    if (refresh > 0) {
      int d = abs(md->refresh - refresh);
      if (d <= 1000 &&
          (best < 0 || d < abs(h->modes[best].refresh - refresh))) {
        best = i;
      }
    } else if (best < 0 || (md->preferred && !h->modes[best].preferred) ||
               (md->preferred == h->modes[best].preferred &&
                md->refresh > h->modes[best].refresh)) {
      best = i;
    }
  }
  return best;
}

int ctui_wm_outman_differs(const CTUI_WM_OUTHEAD *h,
                           const CTUI_WM_OUTPUT_CFG *c) {
  if (c->enabled != h->enabled) {
    return 1;
  }
  if (!c->enabled) {
    return 0;
  }
  if (c->width > 0) {
    int k = ctui_wm_outman_match(h, c->width, c->height, c->refresh);
    if (k >= 0 ? k != h->current
               : (h->cur_w != c->width || h->cur_h != c->height ||
                  (c->refresh && abs(h->cur_refresh - c->refresh) > 1000))) {
      return 1;
    }
  }
  return (c->has_pos && (c->x != h->x || c->y != h->y)) ||
         (c->scale > 0 && fabs(c->scale - h->scale) > 0.001) ||
         (c->transform >= 0 && c->transform != h->transform) ||
         (c->adaptive_sync >= 0 && h->adaptive_sync >= 0 &&
          c->adaptive_sync != h->adaptive_sync);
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
  char *e = hz + strlen(hz) - 1; /* 120.000 -> 120, 119.998 stays */
  while (*e == '0') {
    *e-- = '\0';
  }
  if (*e == '.') {
    *e = '\0';
  }
  snprintf(out, cap, "%dx%d@%s", width, height, hz);
}
