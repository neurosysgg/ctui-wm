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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int hidpp_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static void on_changed(CTUI_WM_HIDPP *hidpp, void *userdata) {
  (void)hidpp;
  CTUI_WM_SERVICE *service = userdata;

  if (service->changed) {
    service->changed(service, service->userdata);
  }
}

static void svc_extras(CTUI_WM_SERVICE *service, CTUI_BUF *out, int *count) {
  ctui_wm_hidpp_extras(service->impl, out, count);
}
static int svc_command(CTUI_WM_SERVICE *service, const CTUI_JSON *msg) {
  int shown = ctui_wm_hidpp_command(service->impl, msg, now_ms());
  if (shown) {
    on_changed(service->impl, service);
  }

  return shown;
}
static int svc_prepare(CTUI_WM_SERVICE *service, struct pollfd *poll_fds) {
  return ctui_wm_hidpp_prepare(service->impl, poll_fds);
}
static void svc_dispatch(CTUI_WM_SERVICE *service,
                         const struct pollfd *poll_fds, long now) {
  ctui_wm_hidpp_dispatch(service->impl, poll_fds, now);
}
static long svc_next_ms(CTUI_WM_SERVICE *service, long now) {
  return ctui_wm_hidpp_next_ms(service->impl, now);
}
static void svc_tick(CTUI_WM_SERVICE *service, long now) {
  ctui_wm_hidpp_tick(service->impl, now);
}
static void svc_free(CTUI_WM_SERVICE *service) {
  ctui_wm_hidpp_free(service->impl);
  free(service->impl);
  free(service);
}

static CTUI_WM_SERVICE *hidpp_service(const CTUI_WM_CONFIG *config, long now,
                                      char *err, size_t cap) {
  CTUI_WM_HIDPP *hidpp = malloc(sizeof *hidpp);
  if (ctui_wm_hidpp_init(hidpp, config->mouse, err, cap) != 0) {
    free(hidpp);
    return NULL;
  }

  CTUI_WM_SERVICE *service = malloc(sizeof *service);
  *service = (CTUI_WM_SERVICE){.impl = hidpp,
                               .command = svc_command,
                               .prepare = svc_prepare,
                               .dispatch = svc_dispatch,
                               .next_ms = svc_next_ms,
                               .tick = svc_tick,
                               .free = svc_free,
                               .extras = svc_extras};
  hidpp->changed = on_changed;
  hidpp->userdata = service;
  ctui_wm_hidpp_open(hidpp, now);

  return service;
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("hidpp"),
    .init = hidpp_init,
    .widget = ctui_wm_hidppview_build,
    .service = hidpp_service,
};
