/* popen() is POSIX, not C11 -- see ctui/src/core/term.c */
#define _POSIX_C_SOURCE 200809L

#include "compositor/outputs.h"

#include "ctui.h"
#include "xdg-output-unstable-v1-client-protocol.h"
#include "json/json.h"

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>

#define CTUI_WM_MAX_WL_OUTPUTS 16

/* one wl_output global and what it told us so far */
typedef struct {
  uint32_t global;
  struct wl_output *output;
  struct zxdg_output_v1 *xdg;
  char name[64];
  int mode_w, mode_h;       /* the current mode, device px, before transform */
  int transform;            /* wl_output_transform */
  int int_scale;            /* wl_output.scale: only used without xdg-output */
  int logical_w, logical_h; /* from xdg-output, 0 until known */
  int logical_x, logical_y;
  int done; /* a wl_output.done arrived */
} OUT;

struct CTUI_WM_OUTPUTS_WATCH {
  struct wl_display *display;
  struct wl_registry *registry;
  struct zxdg_output_manager_v1 *manager;
  OUT outs[CTUI_WM_MAX_WL_OUTPUTS];
  int count;
  int reading;         /* between prepare_read and read/cancel */
  int lost;            /* the connection broke: nothing more to read */
  char reported[2048]; /* the outputs as last reported, as text */
};

/* --- wl_output / xdg-output events --- */

static void on_geometry(void *data, struct wl_output *output, int32_t x,
                        int32_t y, int32_t phys_w, int32_t phys_h,
                        int32_t subpixel, const char *make, const char *model,
                        int32_t transform) {
  (void)output, (void)x, (void)y, (void)phys_w, (void)phys_h, (void)subpixel,
      (void)make, (void)model;
  ((OUT *)data)->transform = transform;
}

static void on_mode(void *data, struct wl_output *output, uint32_t flags,
                    int32_t w, int32_t h, int32_t refresh) {
  (void)output, (void)refresh;
  OUT *out = data;

  if (flags & WL_OUTPUT_MODE_CURRENT) {
    out->mode_w = w;
    out->mode_h = h;
  }
}

static void on_done(void *data, struct wl_output *output) {
  (void)output;
  ((OUT *)data)->done = 1;
}

static void on_scale(void *data, struct wl_output *output, int32_t factor) {
  (void)output;
  ((OUT *)data)->int_scale = factor;
}

static void on_name(void *data, struct wl_output *output, const char *name) {
  (void)output;
  OUT *out = data;

  snprintf(out->name, sizeof out->name, "%s", name);
}

static void on_description(void *data, struct wl_output *output,
                           const char *desc) {
  (void)data, (void)output, (void)desc;
}

static const struct wl_output_listener OUTPUT_LISTENER = {
    .geometry = on_geometry,
    .mode = on_mode,
    .done = on_done,
    .scale = on_scale,
    .name = on_name,
    .description = on_description};

static void on_xdg_position(void *data, struct zxdg_output_v1 *x, int32_t px,
                            int32_t py) {
  (void)x;
  OUT *out = data;

  out->logical_x = px;
  out->logical_y = py;
}

static void on_xdg_size(void *data, struct zxdg_output_v1 *x, int32_t w,
                        int32_t h) {
  (void)x;
  OUT *out = data;

  out->logical_w = w;
  out->logical_h = h;
}

static void on_xdg_done(void *data, struct zxdg_output_v1 *x) {
  (void)data, (void)x;
}

/* before wl_output v4 the connector name came from here */
static void on_xdg_name(void *data, struct zxdg_output_v1 *x,
                        const char *name) {
  (void)x;
  OUT *out = data;

  if (!out->name[0]) {
    snprintf(out->name, sizeof out->name, "%s", name);
  }
}

static void on_xdg_description(void *data, struct zxdg_output_v1 *x,
                               const char *desc) {
  (void)data, (void)x, (void)desc;
}

static const struct zxdg_output_v1_listener XDG_LISTENER = {
    .logical_position = on_xdg_position,
    .logical_size = on_xdg_size,
    .done = on_xdg_done,
    .name = on_xdg_name,
    .description = on_xdg_description};

/* --- the registry --- */

static void want_xdg(CTUI_WM_OUTPUTS_WATCH *w, OUT *out) {
  if (w->manager && !out->xdg) {
    out->xdg = zxdg_output_manager_v1_get_xdg_output(w->manager, out->output);
    zxdg_output_v1_add_listener(out->xdg, &XDG_LISTENER, out);
  }
}

static void out_destroy(OUT *out) {
  if (out->xdg) {
    zxdg_output_v1_destroy(out->xdg);
  }

  if (wl_output_get_version(out->output) >= WL_OUTPUT_RELEASE_SINCE_VERSION) {
    wl_output_release(out->output);
  }

  else {
    wl_output_destroy(out->output);
  }
}

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *iface,
                            uint32_t version) {
  CTUI_WM_OUTPUTS_WATCH *w = data;
  if (strcmp(iface, wl_output_interface.name) == 0) {
    if (w->count >= CTUI_WM_MAX_WL_OUTPUTS) {
      return;
    }

    /* OUT listeners point into outs[]: it never moves (removal shifts the
     * tail, re-pointing it below) */
    OUT *out = &w->outs[w->count++];
    *out = (OUT){.global = name, .int_scale = 1};
    out->output = wl_registry_bind(registry, name, &wl_output_interface,
                                   version < 4 ? version : 4);
    wl_output_add_listener(out->output, &OUTPUT_LISTENER, out);
    want_xdg(w, out);
  }

  else if (strcmp(iface, zxdg_output_manager_v1_interface.name) == 0 &&
           !w->manager) {
    w->manager =
        wl_registry_bind(registry, name, &zxdg_output_manager_v1_interface,
                         version < 3 ? version : 3);
    for (int i = 0; i < w->count; i++) {
      want_xdg(w, &w->outs[i]);
    }
  }
}

static void registry_remove(void *data, struct wl_registry *registry,
                            uint32_t name) {
  (void)registry;
  CTUI_WM_OUTPUTS_WATCH *w = data;

  for (int i = 0; i < w->count; i++) {
    if (w->outs[i].global != name) {
      continue;
    }

    out_destroy(&w->outs[i]);
    w->count--;

    for (int k = i; k < w->count; k++) {
      w->outs[k] = w->outs[k + 1];
      wl_output_set_user_data(w->outs[k].output, &w->outs[k]);

      if (w->outs[k].xdg) {
        zxdg_output_v1_set_user_data(w->outs[k].xdg, &w->outs[k]);
      }
    }

    return;
  }
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = registry_global, .global_remove = registry_remove};

/* connects and waits until every output has described itself */
static CTUI_WM_OUTPUTS_WATCH *connect_outputs(void) {
  struct wl_display *display = wl_display_connect(NULL);
  if (!display) {
    return NULL;
  }

  CTUI_WM_OUTPUTS_WATCH *w = calloc(1, sizeof(*w));
  w->display = display;
  w->registry = wl_display_get_registry(display);
  wl_registry_add_listener(w->registry, &REGISTRY_LISTENER, w);
  /* 1: the globals (outputs bound, xdg-outputs asked for); 2: their
   * events */
  wl_display_roundtrip(display);
  wl_display_roundtrip(display);

  return w;
}

int ctui_wm_outputs_watch_list(const CTUI_WM_OUTPUTS_WATCH *w,
                               CTUI_WM_OUTPUT *out, int max) {
  int total = 0;
  for (int i = 0; i < w->count && total < max; i++) {
    const OUT *output = &w->outs[i];
    if (!output->done || !output->name[0] || !output->mode_w ||
        !output->mode_h) {
      continue;
    }

    int dw = output->mode_w;
    int dh = output->mode_h;

    if (output->transform & 1) {
      /* 90 or 270, flipped or not */
      dw = output->mode_h;
      dh = output->mode_w;
    }

    CTUI_WM_OUTPUT *dst = &out[total++];
    snprintf(dst->name, sizeof dst->name, "%s", output->name);
    dst->x = output->logical_x;
    dst->y = output->logical_y;

    if (output->logical_w > 0 && output->logical_h > 0) {
      dst->width = output->logical_w;
      dst->height = output->logical_h;
      /* the logical size is rounded (3840 px at 1.45 is 2648, not
       * 2648.28), but a fractional scale is always n/120
       * (wp-fractional-scale), and that's what kitty draws with */
      dst->scale = round((double)dw / output->logical_w * 120) / 120;
    }

    else {
      dst->scale = output->int_scale > 0 ? output->int_scale : 1;
      dst->width = (int)lround(dw / dst->scale);
      dst->height = (int)lround(dh / dst->scale);
    }
  }

  return total;
}

static void describe(const CTUI_WM_OUTPUTS_WATCH *w, char *out, size_t cap) {
  CTUI_WM_OUTPUT list[CTUI_WM_MAX_WL_OUTPUTS];
  int count = ctui_wm_outputs_watch_list(w, list, CTUI_WM_MAX_WL_OUTPUTS);
  size_t len = 0;

  out[0] = '\0';
  for (int i = 0; i < count && len < cap; i++) {
    int written =
        snprintf(out + len, cap - len, "%s%s %dx%d@%g", i ? ", " : "",
                 list[i].name, list[i].width, list[i].height, list[i].scale);
    len += written > 0 ? (size_t)written : 0;
  }
}

void ctui_wm_outputs_watch_close(CTUI_WM_OUTPUTS_WATCH *w) {
  if (!w) {
    return;
  }

  if (w->reading) {
    wl_display_cancel_read(w->display);
  }

  for (int i = 0; i < w->count; i++) {
    out_destroy(&w->outs[i]);
  }

  if (w->manager) {
    zxdg_output_manager_v1_destroy(w->manager);
  }

  wl_registry_destroy(w->registry);
  wl_display_disconnect(w->display);
  free(w);
}

static char *slurp_command(const char *cmd) {
  FILE *file = popen(cmd, "r");
  if (!file) {
    return NULL;
  }

  size_t len = 0;
  size_t cap = 8192;
  char *buf = malloc(cap);
  size_t size;

  while ((size = fread(buf + len, 1, cap - len - 1, file)) > 0) {
    len += size;
    if (cap - len < 2) {
      cap *= 2;
      buf = realloc(buf, cap);
    }
  }

  buf[len] = '\0';
  if (pclose(file) != 0) {
    free(buf);
    return NULL;
  }

  return buf;
}

/* the old way, KDE only: `kscreen-doctor -j`. Bounded: without a KScreen
 * backend (river, a VT switched away) it never exits, and the supervisor
 * runs this in its main loop. SIGKILL, since popen's child keeps the
 * supervisor's signal mask, SIGTERM blocked */
static int kscreen_query(CTUI_WM_OUTPUT *out, int max) {
  char *text = slurp_command("timeout -s KILL 3 kscreen-doctor -j 2>/dev/null");
  if (!text) {
    ctui_log(E_ERR, "[CTUI_WM:OUTPUTS] - kscreen-doctor -j failed; set "
                    "\"size\" on each screen in the config instead\n");
    return -1;
  }

  char err[256];
  CTUI_JSON *doc = ctui_json_parse(text, err, sizeof err);
  free(text);
  const CTUI_JSON *outputs = ctui_json_get(doc, "outputs");

  if (!outputs || outputs->type != CTUI_JSON_ARRAY) {
    ctui_logf(E_ERR,
              "[CTUI_WM:OUTPUTS] - unexpected kscreen-doctor output (%s)\n",
              doc ? "no outputs array" : err);
    ctui_json_free(doc);
    return -1;
  }

  int count = 0;
  for (int i = 0; i < outputs->count && count < max; i++) {
    const CTUI_JSON *object = &outputs->items[i];
    if (!ctui_json_bool(ctui_json_get(object, "enabled"), 0)) {
      continue;
    }

    const char *mode_id =
        ctui_json_str(ctui_json_get(object, "currentModeId"), "");
    const CTUI_JSON *modes = ctui_json_get(object, "modes");
    const CTUI_JSON *size = NULL;

    for (int mode_at = 0; modes && mode_at < modes->count; mode_at++) {
      const char *id =
          ctui_json_str(ctui_json_get(&modes->items[mode_at], "id"), "");
      if (strcmp(id, mode_id) == 0) {
        size = ctui_json_get(&modes->items[mode_at], "size");
      }
    }

    if (!size) {
      continue;
    }

    double scale = ctui_json_num(ctui_json_get(object, "scale"), 1.0);
    double w = ctui_json_num(ctui_json_get(size, "width"), 0) / scale;
    double h = ctui_json_num(ctui_json_get(size, "height"), 0) / scale;
    /* kscreen rotation: 1 none, 2 left, 4 inverted, 8 right */
    int rot = ctui_json_int(ctui_json_get(object, "rotation"), 1);

    if (rot == 2 || rot == 8) {
      double frac = w;
      w = h;
      h = frac;
    }

    CTUI_WM_OUTPUT *dst = &out[count++];
    snprintf(dst->name, sizeof dst->name, "%s",
             ctui_json_str(ctui_json_get(object, "name"), "?"));
    dst->width = (int)lround(w);
    dst->height = (int)lround(h);
    dst->scale = scale > 0 ? scale : 1.0;
    const CTUI_JSON *pos = ctui_json_get(object, "pos");

    dst->x = ctui_json_int(ctui_json_get(pos, "x"), 0);
    dst->y = ctui_json_int(ctui_json_get(pos, "y"), 0);
    ctui_logf(E_INF, "[CTUI_WM:OUTPUTS] - %s is %dx%d logical @ tick %d\n",
              dst->name, dst->width, dst->height, ctui_tick_advance());
  }

  ctui_json_free(doc);
  return count;
}

int ctui_wm_outputs_query(CTUI_WM_OUTPUT *out, int max) {
  CTUI_WM_OUTPUTS_WATCH *w = connect_outputs();
  if (!w) {
    ctui_logf(E_WRN, "[CTUI_WM:OUTPUTS] - no Wayland compositor; asking "
                     "kscreen-doctor\n");
    return kscreen_query(out, max);
  }

  /* none is an answer too: every monitor off, or the session's VT
   * switched away (river takes its outputs back then) */
  int count = ctui_wm_outputs_watch_list(w, out, max);
  ctui_wm_outputs_watch_close(w);

  for (int i = 0; i < count; i++) {
    ctui_logf(E_INF,
              "[CTUI_WM:OUTPUTS] - %s is %dx%d logical, scale %g @ "
              "tick %d\n",
              out[i].name, out[i].width, out[i].height, out[i].scale,
              ctui_tick_advance());
  }

  return count;
}

CTUI_WM_OUTPUTS_WATCH *ctui_wm_outputs_watch_open(void) {
  CTUI_WM_OUTPUTS_WATCH *w = connect_outputs();
  if (!w) {
    ctui_log(E_WRN, "[CTUI_WM:OUTPUTS] - no Wayland compositor to watch for "
                    "monitors\n");
    return NULL;
  }

  describe(w, w->reported, sizeof w->reported);
  ctui_logf(E_INF, "[CTUI_WM:OUTPUTS] - watching outputs: %s @ tick %d\n",
            w->reported, ctui_tick_advance());
  return w;
}

int ctui_wm_outputs_watch_prepare(CTUI_WM_OUTPUTS_WATCH *w,
                                  struct pollfd *poll_fds) {
  if (!w || !w->display || w->lost) {
    return 0;
  }

  while (wl_display_prepare_read(w->display) != 0) {
    if (wl_display_dispatch_pending(w->display) < 0) {
      return 0;
    }
  }

  w->reading = 1;
  wl_display_flush(w->display);
  *poll_fds =
      (struct pollfd){.fd = wl_display_get_fd(w->display), .events = POLLIN};

  return 1;
}

int ctui_wm_outputs_watch_dispatch(CTUI_WM_OUTPUTS_WATCH *w,
                                   const struct pollfd *poll_fds) {
  if (!w || !w->reading) {
    return 0;
  }

  w->reading = 0;
  int ok = poll_fds->revents ? wl_display_read_events(w->display) == 0
                             : (wl_display_cancel_read(w->display), 1);

  if (ok) {
    ok = wl_display_dispatch_pending(w->display) >= 0;
  }

  if (!ok) {
    /* the compositor is gone: so is the session, nothing to watch (and
     * its fd would stay readable, a busy loop) */
    ctui_logf(E_ERR, "[CTUI_WM:OUTPUTS] - lost the compositor: %s\n",
              strerror(wl_display_get_error(w->display)));
    w->lost = 1;
    return -1;
  }

  char now[sizeof w->reported];
  describe(w, now, sizeof now);

  if (strcmp(now, w->reported) == 0) {
    return 0;
  }

  ctui_logf(E_INF, "[CTUI_WM:OUTPUTS] - outputs changed: %s -> %s @ tick %d\n",
            w->reported, now, ctui_tick_advance());
  memcpy(w->reported, now, strlen(now) + 1); /* the string, not the rest */
  return 1;
}
