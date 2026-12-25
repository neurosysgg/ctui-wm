#ifndef CTUI_WM_WEB_BROWSER_H
#define CTUI_WM_WEB_BROWSER_H

#include "app/appshell.h"
#include "base/plugin.h"

/* the page view on screen (`ctui-web [URL]`), fetching through net: start
 * (a URL, or what the address bar takes: words to search) shown first,
 * none = the address bar waiting. Its exit status. */
int ctui_wm_web_browser(CTUI_WM_APPSHELL *shell, const CTUI_WM_NET_OPS *net,
                        const char *start);

#endif
