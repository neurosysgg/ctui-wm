/* The WiZ lights plugin's vtable (plugin.h): the supervisor's "lights"
 * service (wiz.h) and `"widget": "wiz"`, the lights' full controls
 * (wizview.h). Kept apart from the rest of plugins/wiz/ so the tests can
 * link those sources without it. */

#include "wiz.h"
#include "wizview.h"

#include "base/plugin.h"

#include <stdlib.h>

static int wiz_init(const CTUI_WM_CONFIG *cfg) {
  (void)cfg;
  return 0;
}

static void on_changed(CTUI_WM_WIZ *w, void *userdata) {
  (void)w;
  CTUI_WM_SERVICE *s = userdata;
  if (s->changed) {
    s->changed(s, s->userdata);
  }
}

static void svc_displays(CTUI_WM_SERVICE *s, CTUI_WM_BUF *out, int *n) {
  ctui_wm_wiz_displays(s->impl, out, n);
}
static int svc_command(CTUI_WM_SERVICE *s, const CTUI_WM_JSON *msg) {
  return ctui_wm_wiz_send_command(s->impl, msg);
}
static int svc_prepare(CTUI_WM_SERVICE *s, struct pollfd *pfd) {
  return ctui_wm_wiz_prepare(s->impl, pfd);
}
static void svc_dispatch(CTUI_WM_SERVICE *s, const struct pollfd *pfd,
                         long now_ms) {
  ctui_wm_wiz_dispatch(s->impl, pfd, now_ms);
}
static long svc_next_ms(CTUI_WM_SERVICE *s, long now_ms) {
  return ctui_wm_wiz_next_ms(s->impl, now_ms);
}
static void svc_tick(CTUI_WM_SERVICE *s, long now_ms) {
  ctui_wm_wiz_tick(s->impl, now_ms);
}
static void svc_free(CTUI_WM_SERVICE *s) {
  ctui_wm_wiz_free(s->impl);
  free(s->impl);
  free(s);
}

static CTUI_WM_SERVICE *wiz_service(const CTUI_WM_CONFIG *cfg, long now_ms,
                                    char *err, size_t cap) {
  CTUI_WM_WIZ *w = malloc(sizeof *w);
  if (ctui_wm_wiz_init(w, cfg->lights, err, cap) != 0) {
    free(w);
    return NULL;
  }
  CTUI_WM_SERVICE *s = malloc(sizeof *s);
  *s = (CTUI_WM_SERVICE){.impl = w,
                         .displays = svc_displays,
                         .command = svc_command,
                         .prepare = svc_prepare,
                         .dispatch = svc_dispatch,
                         .next_ms = svc_next_ms,
                         .tick = svc_tick,
                         .free = svc_free};
  w->changed = on_changed;
  w->userdata = s;
  ctui_wm_wiz_open(w, now_ms);
  return s;
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("wiz"),
    .init = wiz_init,
    .widget = ctui_wm_wizview_build,
    .service = wiz_service,
};
