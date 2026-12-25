/* The WiZ lights plugin's vtable (plugin.h): the supervisor's "lights"
 * service (wiz.h) and `"widget": "wiz"`, the lights' full controls
 * (wizview.h). Kept apart from the rest of plugins/wiz/ so the tests can
 * link those sources without it. */

#include "wiz.h"
#include "wizview.h"

#include "base/plugin.h"

#include <stdlib.h>

static int wiz_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static void on_changed(CTUI_WM_WIZ *wiz, void *userdata) {
  (void)wiz;
  CTUI_WM_SERVICE *service = userdata;

  if (service->changed) {
    service->changed(service, service->userdata);
  }
}

static void svc_displays(CTUI_WM_SERVICE *service, CTUI_BUF *out, int *count) {
  ctui_wm_wiz_displays(service->impl, out, count);
}
static int svc_command(CTUI_WM_SERVICE *service, const CTUI_JSON *msg) {
  return ctui_wm_wiz_send_command(service->impl, msg);
}
static int svc_prepare(CTUI_WM_SERVICE *service, struct pollfd *poll_fds) {
  return ctui_wm_wiz_prepare(service->impl, poll_fds);
}
static void svc_dispatch(CTUI_WM_SERVICE *service,
                         const struct pollfd *poll_fds, long now_ms) {
  ctui_wm_wiz_dispatch(service->impl, poll_fds, now_ms);
}
static long svc_next_ms(CTUI_WM_SERVICE *service, long now_ms) {
  return ctui_wm_wiz_next_ms(service->impl, now_ms);
}
static void svc_tick(CTUI_WM_SERVICE *service, long now_ms) {
  ctui_wm_wiz_tick(service->impl, now_ms);
}
static void svc_free(CTUI_WM_SERVICE *service) {
  ctui_wm_wiz_free(service->impl);
  free(service->impl);
  free(service);
}

static CTUI_WM_SERVICE *wiz_service(const CTUI_WM_CONFIG *config, long now_ms,
                                    char *err, size_t cap) {
  CTUI_WM_WIZ *wiz = malloc(sizeof *wiz);
  if (ctui_wm_wiz_init(wiz, config->lights, err, cap) != 0) {
    free(wiz);
    return NULL;
  }

  CTUI_WM_SERVICE *service = malloc(sizeof *service);
  *service = (CTUI_WM_SERVICE){.impl = wiz,
                               .displays = svc_displays,
                               .command = svc_command,
                               .prepare = svc_prepare,
                               .dispatch = svc_dispatch,
                               .next_ms = svc_next_ms,
                               .tick = svc_tick,
                               .free = svc_free};
  wiz->changed = on_changed;
  wiz->userdata = service;
  ctui_wm_wiz_open(wiz, now_ms);

  return service;
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("wiz"),
    .init = wiz_init,
    .widget = ctui_wm_wizview_build,
    .service = wiz_service,
};
