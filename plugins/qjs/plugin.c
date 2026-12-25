/* The script plugin's vtable (plugin.h): ctui-web runs a page's frames'
 * scripts through it (jsdom.h), so quickjs-ng is only loaded once a frame
 * is let run its scripts. */

#include "jsdom.h"

#include "base/plugin.h"

static int qjs_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static const CTUI_WM_SCRIPT_OPS OPS = {
    .open = ctui_wm_qjs_open,
    .run = ctui_wm_qjs_run,
    .hear = ctui_wm_qjs_hear,
    .timer = ctui_wm_qjs_timer,
    .close = ctui_wm_qjs_close,
    .memory = ctui_wm_qjs_memory,
    .answer = ctui_wm_qjs_answer,
    .hear_ev = ctui_wm_qjs_hear_ev,
    .reply = ctui_wm_qjs_reply,
};

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("qjs"),
    .init = qjs_init,
    .script = &OPS,
};
