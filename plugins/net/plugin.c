/* The net plugin's vtable (plugin.h): HTTP(S) with c-serve's small client
 * (c-serve/src/net.h), so mbedtls is only mapped by what talks to the net
 * -- the weather widget's fetch child, not its zone. All of the plugin
 * but this is c-serve's, so the tests link that without it. */

#include "http.h"
#include "net.h"

#include "base/plugin.h"

static int net_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static const CTUI_WM_NET_OPS OPS = {
    .http = cserve_net_http,
    .header = cserve_http_reply_header,
    .http_stream = cserve_net_http_stream,
};

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("net"),
    .init = net_init,
    .net = &OPS,
};
