#ifndef CTUI_WM_WEB_DUMP_SCRIPTS_H
#define CTUI_WM_WEB_DUMP_SCRIPTS_H

#include "base/plugin.h"

/* `ctui-web dump --scripts URL` (js-subset j1): the page as it is once
 * its scripts have run -- let run as if its site were allowed (nothing
 * kept), its linked scripts and requests fetched over net, its timers
 * fired for up to wait_ms after it settles -- laid out width wide, then
 * its console (F12's), the requests its scripts made and what they
 * asked of the user (alert, a page they opened). 0, or 1 (said on stderr) */
int ctui_wm_web_dump_scripts(const CTUI_WM_NET_OPS *net, const char *url,
                             int width, int wait_ms);

#endif
