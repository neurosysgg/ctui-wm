/* wg-quick's .conf (services/wgconf.c): what a VPN provider or a
 * workplace hands out, read into the vpn widget's WireGuard tunnels. The
 * input is the file. */
#include "fuzz.h"

#include "services/wgconf.h"

#include <arpa/inet.h>
#include <string.h>
#include <sys/socket.h>

static void check_addr(const CTUI_WM_WG_ADDR *a) {
  FUZZ_CHECK(a->family == AF_INET || a->family == AF_INET6,
             "an address of a family");
  FUZZ_CHECK(a->prefix >= 0 && a->prefix <= (a->family == AF_INET ? 32 : 128),
             "a prefix in range: %d", a->prefix);
  char s[64], back[64];
  ctui_wm_wgconf_addr_str(a, 1, s, sizeof s);
  /* printed and read again: the same text */
  CTUI_WM_WG_CONF c = {0};
  char text[160], err[200];
  snprintf(
      text, sizeof text,
      "[Interface]\nPrivateKey=yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk="
      "\nAddress=%s\n[Peer]\nPublicKey="
      "xTIBA5rboUvnH4htodjb6e697QjLERt1NAB4mZqp8Dg=\n",
      s);
  int r = ctui_wm_wgconf_parse(text, strlen(text), &c, err, sizeof err);
  FUZZ_CHECK(r == 0 && c.naddrs == 1, "%s reads back (%s)", s, err);
  if (r == 0 && c.naddrs == 1) {
    ctui_wm_wgconf_addr_str(&c.addrs[0], 1, back, sizeof back);
    FUZZ_CHECK(strcmp(s, back) == 0, "%s -> %s", s, back);
  }
  ctui_wm_wgconf_free(&c);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  CTUI_WM_WG_CONF c = {0};
  char err[200];
  int r = ctui_wm_wgconf_parse((const char *)data, size, &c, err, sizeof err);
  FUZZ_CHECK(r == 0 || err[0], "a refusal says why");
  if (r == 0) {
    FUZZ_CHECK(strlen(c.private_key) == CTUI_WM_WG_KEY_LEN && c.npeers > 0,
               "a tunnel has its key and a peer");
    for (int i = 0; i < c.naddrs; i++) {
      check_addr(&c.addrs[i]);
    }
    for (int i = 0; i < c.npeers; i++) {
      FUZZ_CHECK(strlen(c.peers[i].public_key) == CTUI_WM_WG_KEY_LEN,
                 "a peer has its key");
      for (int k = 0; k < c.peers[i].nallowed; k++) {
        check_addr(&c.peers[i].allowed[k]);
      }
    }
    ctui_wm_wgconf_full(&c);
  }
  ctui_wm_wgconf_free(&c);
  return 0;
}
