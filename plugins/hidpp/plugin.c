/* The hidpp plugin's vtable (plugin.h): the supervisor's "mouse" service
 * (hidpp.h: Logitech mice over HID++, as the battery widget's extras) and
 * `"widget": "hidpp"`, a mouse's settings (hidppview.h). Kept apart from
 * the rest of plugins/hidpp/ so the tests can link those sources without
 * it. */

/* clock_gettime() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "hidpp.h"
#include "hidppview.h"

#include "base/plugin.h"

#include <stdlib.h>
#include <time.h>

/* the supervisor's clock (ctui_wm_super_now_ms()): the slots that get no
 * time (command) read it themselves */
static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int hidpp_init(const CTUI_WM_CONFIG *cfg) {
  (void)cfg;
  return 0;
}

static void on_changed(CTUI_WM_HIDPP *h, void *userdata) {
  (void)h;
  CTUI_WM_SERVICE *s = userdata;
  if (s->changed) {
    s->changed(s, s->userdata);
  }
}

static void svc_extras(CTUI_WM_SERVICE *s, CTUI_WM_BUF *out, int *n) {
  ctui_wm_hidpp_extras(s->impl, out, n);
}
static int svc_command(CTUI_WM_SERVICE *s, const CTUI_WM_JSON *msg) {
  int shown = ctui_wm_hidpp_command(s->impl, msg, now_ms());
  if (shown) {
    on_changed(s->impl, s);
  }
  return shown;
}
static int svc_prepare(CTUI_WM_SERVICE *s, struct pollfd *pfd) {
  return ctui_wm_hidpp_prepare(s->impl, pfd);
}
static void svc_dispatch(CTUI_WM_SERVICE *s, const struct pollfd *pfd,
                         long now) {
  ctui_wm_hidpp_dispatch(s->impl, pfd, now);
}
static long svc_next_ms(CTUI_WM_SERVICE *s, long now) {
  return ctui_wm_hidpp_next_ms(s->impl, now);
}
static void svc_tick(CTUI_WM_SERVICE *s, long now) {
  ctui_wm_hidpp_tick(s->impl, now);
}
static void svc_free(CTUI_WM_SERVICE *s) {
  ctui_wm_hidpp_free(s->impl);
  free(s->impl);
  free(s);
}

static CTUI_WM_SERVICE *hidpp_service(const CTUI_WM_CONFIG *cfg, long now,
                                      char *err, size_t cap) {
  CTUI_WM_HIDPP *h = malloc(sizeof *h);
  if (ctui_wm_hidpp_init(h, cfg->mouse, err, cap) != 0) {
    free(h);
    return NULL;
  }
  CTUI_WM_SERVICE *s = malloc(sizeof *s);
  *s = (CTUI_WM_SERVICE){.impl = h,
                         .command = svc_command,
                         .prepare = svc_prepare,
                         .dispatch = svc_dispatch,
                         .next_ms = svc_next_ms,
                         .tick = svc_tick,
                         .free = svc_free,
                         .extras = svc_extras};
  h->changed = on_changed;
  h->userdata = s;
  ctui_wm_hidpp_open(h, now);
  return s;
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("hidpp"),
    .init = hidpp_init,
    .widget = ctui_wm_hidppview_build,
    .service = hidpp_service,
};
