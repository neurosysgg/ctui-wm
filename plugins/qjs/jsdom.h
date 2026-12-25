#ifndef CTUI_WM_QJS_JSDOM_H
#define CTUI_WM_QJS_JSDOM_H

#include "base/plugin.h"

/* A page's scripts on quickjs-ng (plugin.h's script slot): the engine, a
 * few native functions onto the host's table (__host.*), and the page as
 * JavaScript sees it -- document, elements, events, timers, storage,
 * dialogs -- written in JavaScript on top of them (prelude.js, built in).
 * Kept apart from plugin.c so the tests link it without dlopen. */

CTUI_WM_SCRIPT *ctui_wm_qjs_open(const CTUI_WM_SCRIPT_HOST *host,
                                 int budget_ms);
int ctui_wm_qjs_run(CTUI_WM_SCRIPT *script, const char *src, size_t len,
                    const char *name);
int ctui_wm_qjs_hear(CTUI_WM_SCRIPT *script, int cookie, const char *type,
                     CTUI_WM_SCRIPT_NODE target, CTUI_WM_SCRIPT_NODE current,
                     const char *key);
int ctui_wm_qjs_hear_ev(CTUI_WM_SCRIPT *script, int cookie,
                        const CTUI_WM_SCRIPT_EVENT *event);
void ctui_wm_qjs_timer(CTUI_WM_SCRIPT *script, int cookie);
void ctui_wm_qjs_answer(CTUI_WM_SCRIPT *script, int cookie, int status,
                        const char *type, const char *body, size_t len,
                        const char *url, const char *err);
void ctui_wm_qjs_reply(CTUI_WM_SCRIPT *script, int cookie,
                       const CTUI_WM_SCRIPT_REPLY *reply);
void ctui_wm_qjs_close(CTUI_WM_SCRIPT *script);
size_t ctui_wm_qjs_memory(CTUI_WM_SCRIPT *script);

#endif
