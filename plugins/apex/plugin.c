/* The apex plugin's vtable (plugin.h): the supervisor's "keyboard"
 * service (apex.h: the SteelSeries Apex Pro's OLED and colours). Kept
 * apart from the rest of plugins/apex/ so the tests can link those
 * sources without it. */

/* clock_gettime() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "apex.h"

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

static int apex_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static int svc_command(CTUI_WM_SERVICE *service, const CTUI_JSON *msg) {
  return ctui_wm_apex_command(service->impl, msg, now_ms());
}
static int svc_prepare(CTUI_WM_SERVICE *service, struct pollfd *poll_fds) {
  return ctui_wm_apex_prepare(service->impl, poll_fds);
}
static void svc_dispatch(CTUI_WM_SERVICE *service,
                         const struct pollfd *poll_fds, long now) {
  ctui_wm_apex_dispatch(service->impl, poll_fds, now);
}
static long svc_next_ms(CTUI_WM_SERVICE *service, long now) {
  return ctui_wm_apex_next_ms(service->impl, now);
}
static void svc_tick(CTUI_WM_SERVICE *service, long now) {
  ctui_wm_apex_tick(service->impl, now);
}
static void svc_free(CTUI_WM_SERVICE *service) {
  ctui_wm_apex_free(service->impl);
  free(service->impl);
  free(service);
}

static CTUI_WM_SERVICE *apex_service(const CTUI_WM_CONFIG *config, long now,
                                     char *err, size_t cap) {
  CTUI_WM_APEX *apex = malloc(sizeof *apex);
  if (ctui_wm_apex_init(apex, config->keyboard, err, cap) != 0) {
    free(apex);
    return NULL;
  }

  CTUI_WM_SERVICE *service = malloc(sizeof *service);
  *service = (CTUI_WM_SERVICE){.impl = apex,
                               .command = svc_command,
                               .prepare = svc_prepare,
                               .dispatch = svc_dispatch,
                               .next_ms = svc_next_ms,
                               .tick = svc_tick,
                               .free = svc_free};
  ctui_wm_apex_open(apex, now);

  return service;
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("apex"),
    .init = apex_init,
    .service = apex_service,
};
