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
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int apex_init(const CTUI_WM_CONFIG *cfg) {
  (void)cfg;
  return 0;
}

static int svc_command(CTUI_WM_SERVICE *s, const CTUI_WM_JSON *msg) {
  return ctui_wm_apex_command(s->impl, msg, now_ms());
}
static int svc_prepare(CTUI_WM_SERVICE *s, struct pollfd *pfd) {
  return ctui_wm_apex_prepare(s->impl, pfd);
}
static void svc_dispatch(CTUI_WM_SERVICE *s, const struct pollfd *pfd,
                         long now) {
  ctui_wm_apex_dispatch(s->impl, pfd, now);
}
static long svc_next_ms(CTUI_WM_SERVICE *s, long now) {
  return ctui_wm_apex_next_ms(s->impl, now);
}
static void svc_tick(CTUI_WM_SERVICE *s, long now) {
  ctui_wm_apex_tick(s->impl, now);
}
static void svc_free(CTUI_WM_SERVICE *s) {
  ctui_wm_apex_free(s->impl);
  free(s->impl);
  free(s);
}

static CTUI_WM_SERVICE *apex_service(const CTUI_WM_CONFIG *cfg, long now,
                                     char *err, size_t cap) {
  CTUI_WM_APEX *k = malloc(sizeof *k);
  if (ctui_wm_apex_init(k, cfg->keyboard, err, cap) != 0) {
    free(k);
    return NULL;
  }
  CTUI_WM_SERVICE *s = malloc(sizeof *s);
  *s = (CTUI_WM_SERVICE){.impl = k,
                         .command = svc_command,
                         .prepare = svc_prepare,
                         .dispatch = svc_dispatch,
                         .next_ms = svc_next_ms,
                         .tick = svc_tick,
                         .free = svc_free};
  ctui_wm_apex_open(k, now);
  return s;
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("apex"),
    .init = apex_init,
    .service = apex_service,
};
