/* wg-quick's .conf (services/wgconf.c): what a VPN provider or a
 * workplace hands out, read into the vpn widget's WireGuard tunnels. The
 * input is the file. */
#include "fuzz.h"

#include "services/wgconf.h"

#include <arpa/inet.h>
#include <string.h>
#include <sys/socket.h>

static void check_addr(const CTUI_WM_WG_ADDR *addr) {
  FUZZ_CHECK(addr->family == AF_INET || addr->family == AF_INET6,
             "an address of a family");
  FUZZ_CHECK(addr->prefix >= 0 &&
                 addr->prefix <= (addr->family == AF_INET ? 32 : 128),
             "a prefix in range: %d", addr->prefix);
  char str[64];
  char back[64];
  ctui_wm_wgconf_addr_str(addr, 1, str, sizeof str);
  /* printed and read again: the same text */
  CTUI_WM_WG_CONF conf = {0};
  char text[160];
  char err[200];
  snprintf(
      text, sizeof text,
      "[Interface]\nPrivateKey=yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk="
      "\nAddress=%s\n[Peer]\nPublicKey="
      "xTIBA5rboUvnH4htodjb6e697QjLERt1NAB4mZqp8Dg=\n",
      str);
  int rc = ctui_wm_wgconf_parse(text, strlen(text), &conf, err, sizeof err);

  FUZZ_CHECK(rc == 0 && conf.naddrs == 1, "%s reads back (%s)", str, err);
  if (rc == 0 && conf.naddrs == 1) {
    ctui_wm_wgconf_addr_str(&conf.addrs[0], 1, back, sizeof back);
    FUZZ_CHECK(strcmp(str, back) == 0, "%s -> %s", str, back);
  }

  ctui_wm_wgconf_free(&conf);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  CTUI_WM_WG_CONF conf = {0};
  char err[200];
  int rc =
      ctui_wm_wgconf_parse((const char *)data, size, &conf, err, sizeof err);

  FUZZ_CHECK(rc == 0 || err[0], "a refusal says why");
  if (rc == 0) {
    FUZZ_CHECK(strlen(conf.private_key) == CTUI_WM_WG_KEY_LEN &&
                   conf.npeers > 0,
               "a tunnel has its key and a peer");
    for (int i = 0; i < conf.naddrs; i++) {
      check_addr(&conf.addrs[i]);
    }

    for (int i = 0; i < conf.npeers; i++) {
      FUZZ_CHECK(strlen(conf.peers[i].public_key) == CTUI_WM_WG_KEY_LEN,
                 "a peer has its key");
      for (int k = 0; k < conf.peers[i].nallowed; k++) {
        check_addr(&conf.peers[i].allowed[k]);
      }
    }

    ctui_wm_wgconf_full(&conf);
  }

  ctui_wm_wgconf_free(&conf);
  return 0;
}
