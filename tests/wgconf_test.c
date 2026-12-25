/* wg-quick's .conf (wgconf.c): what a workplace hands out read into the
 * tunnel, what's refused and why, the interface name and the uuid. NM's
 * settings built from it are checked against tools/nm_fake.py in
 * network_test.c. */
#include "services/wgconf.h"

#include "ctui.h"
#include "ctui_test.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

/* keys from WireGuard's own documentation: well-formed, nobody's */
#define PRIV "yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk="
#define PUB "xTIBA5rboUvnH4htodjb6e697QjLERt1NAB4mZqp8Dg="
#define PUB2 "TrMvSoP4jYQlY6RIzBgbssQqY3vxI2Pi+y71lOWWXX0="

static int parse(const char *text, CTUI_WM_WG_CONF *conf, char *err) {
  return ctui_wm_wgconf_parse(text, strlen(text), conf, err, 200);
}

/* text fails, its message holding want */
static int refused(const char *text, const char *want) {
  CTUI_WM_WG_CONF conf = {0};
  char err[200];
  int rc = parse(text, &conf, err);

  ctui_wm_wgconf_free(&conf);
  if (rc == 0 || !strstr(err, want)) {
    fprintf(stderr, "  expected \"%s\", got %d \"%s\"\n", want, rc, err);
    return 0;
  }

  return 1;
}

static void addr(const CTUI_WM_WG_ADDR *wg_addr, char *out) {
  ctui_wm_wgconf_addr_str(wg_addr, 1, out, 64);
}

int main(void) {
  ctui_log_init(E_ALL);
  CTUI_WM_WG_CONF conf = {0};
  char err[200];
  char text[64];

  /* --- a full one, as a provider writes it --- */
  static const char WORK[] =
      "# work, from IT\r\n"
      "[Interface]\r\n"
      "PrivateKey = " PRIV "\r\n"
      "address = 10.8.0.2/24,fd00:8::2/64   # both families\r\n"
      "DNS = 10.8.0.1, fd00:8::1, corp.example,  lab.corp.example\r\n"
      "MTU = 1380\r\n"
      "ListenPort=51000\r\n"
      "FwMark = 0x1234\r\n"
      "PostUp = iptables -A FORWARD -i %i -j ACCEPT\r\n"
      "PostDown = iptables -D FORWARD -i %i -j ACCEPT\r\n"
      "\r\n"
      "[Peer]\r\n"
      "PublicKey = " PUB "\r\n"
      "PresharedKey = " PUB2 "\r\n"
      "AllowedIPs = 10.8.0.0/24\r\n"
      "AllowedIPs = 192.168.50.0/24, fd00:8::/64\r\n"
      "Endpoint = vpn.example.com:51820\r\n"
      "PersistentKeepalive = 25\r\n"
      "[peer]\n"
      "PublicKey = " PUB2 "\n"
      "Endpoint = [2001:db8::1]:443\n"
      "AllowedIPs = 172.16.0.1\n";
  CTUI_TEST_ASSERT(parse(WORK, &conf, err) == 0, "a full .conf reads (%s)",
                   err);
  CTUI_TEST_ASSERT(strcmp(conf.private_key, PRIV) == 0 && conf.naddrs == 2 &&
                       conf.addrs[0].family == AF_INET &&
                       conf.addrs[1].family == AF_INET6 && conf.mtu == 1380 &&
                       conf.listen_port == 51000 && conf.fwmark == 0x1234 &&
                       conf.table == 0,
                   "the interface: key, both addresses, MTU, port, mark "
                   "(CRLF, comments, case-blind keys)");
  addr(&conf.addrs[1], text);
  CTUI_TEST_ASSERT(strcmp(text, "fd00:8::2/64") == 0, "an IPv6 address (%s)",
                   text);
  CTUI_TEST_ASSERT(conf.ndns == 2 && conf.nsearch == 2 &&
                       strcmp(conf.search[0], "corp.example") == 0 &&
                       strcmp(conf.search[1], "lab.corp.example") == 0,
                   "DNS: addresses apart from search domains");
  CTUI_TEST_ASSERT(strcmp(conf.skipped, "PostUp, PostDown") == 0,
                   "wg-quick's scripts skipped, named (%s)", conf.skipped);
  CTUI_TEST_ASSERT(
      conf.npeers == 2 && conf.peers[0].nallowed == 3 &&
          strcmp(conf.peers[0].preshared_key, PUB2) == 0 &&
          conf.peers[0].keepalive == 25 &&
          strcmp(conf.peers[0].endpoint, "vpn.example.com:51820") == 0 &&
          strcmp(conf.peers[1].endpoint, "[2001:db8::1]:443") == 0,
      "two peers ([peer] too), AllowedIPs over two lines, an "
      "IPv6 endpoint");
  addr(&conf.peers[1].allowed[0], text);
  CTUI_TEST_ASSERT(strcmp(text, "172.16.0.1/32") == 0,
                   "no prefix: the whole address (%s)", text);
  CTUI_TEST_ASSERT(!ctui_wm_wgconf_full(&conf), "not the default route");

  static const char FULL[] =
      "[Interface]\nPrivateKey=" PRIV "\nTable = off\n[Peer]\nPublicKey=" PUB
      "\nAllowedIPs = 0.0.0.0/0, ::/0\n";
  CTUI_TEST_ASSERT(parse(FULL, &conf, err) == 0 && ctui_wm_wgconf_full(&conf) &&
                       conf.table == -1 && conf.naddrs == 0 &&
                       !conf.peers[0].endpoint,
                   "0.0.0.0/0: the default route; Table off; no endpoint "
                   "(it's the one dialled)");
  ctui_wm_wgconf_free(&conf);

  /* --- what's refused, said where --- */
  CTUI_TEST_ASSERT(
      refused("", "no [Interface]") &&
          refused("[Interface]\n", "no PrivateKey") &&
          refused("[Interface]\nPrivateKey=" PRIV "\n", "no [Peer]") &&
          refused("[Interface]\nPrivateKey=" PRIV "\n[Peer]\n",
                  "peer 1 has no PublicKey"),
      "what a tunnel can't do without");
  CTUI_TEST_ASSERT(
      refused("[Interface]\nPrivateKey = abc\n", "line 2: PrivateKey isn't") &&
          refused("[Interface]\nPrivateKey=" PRIV "x\n", "PrivateKey isn't") &&
          refused("[Interface]\nPrivateKey="
                  "yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmn=\n",
                  "PrivateKey isn't"),
      "keys: too short, too long, bits past the 32 bytes");
  CTUI_TEST_ASSERT(
      refused("[Interface]\nAddress = 10.0.0.300/24\n", "not an address") &&
          refused("[Interface]\nAddress = 10.0.0.1/33\n", "not an address") &&
          refused("[Interface]\nAddress = 10.0.0.1/\n", "not an address") &&
          refused("[Interface]\nDNS = 10.0.0.1/24\n", "DNS") &&
          refused("[Interface]\nDNS = bad domain!\n", "DNS") &&
          refused("[Interface]\nMTU = 70000\n", "MTU") &&
          refused("[Interface]\nTable = main\n", "Table"),
      "addresses, DNS, MTU and Table checked");
  CTUI_TEST_ASSERT(
      refused("[Peer]\nEndpoint = host\n", "Endpoint") &&
          refused("[Peer]\nEndpoint = host:0\n", "Endpoint") &&
          refused("[Peer]\nEndpoint = a:b:51820\n", "Endpoint") &&
          refused("[Peer]\nEndpoint = []:1\n", "Endpoint") &&
          refused("[Peer]\nAllowedIPs = everything\n", "AllowedIPs") &&
          refused("[Peer]\nPersistentKeepalive = -1\n", "PersistentKeepalive"),
      "a peer's endpoint, networks, keepalive");
  CTUI_TEST_ASSERT(
      refused("PrivateKey = " PRIV "\n", "line 1: PrivateKey outside") &&
          refused("[Interface]\nPrivatKey = x\n",
                  "unknown key in [Interface]") &&
          refused("[Peer]\nAddress = 10.0.0.1\n", "unknown key in [Peer]") &&
          refused("[Interfaces]\n", "unknown section") &&
          refused("[Interface]\n[Interface]\n", "a second [Interface]") &&
          refused("[Interface]\njust words\n", "not \"Key = Value\"") &&
          refused("[Interface]\n= x\n", "a value without a key"),
      "the file's shape: typos are errors, not silently dropped");
  CTUI_TEST_ASSERT(refused("[Interface]\nPrivateKey=" PRIV
                           "\n[Peer]\nPublicKey=" PUB "\n[Peer]\nPublicKey=" PUB
                           "\n",
                           "peers 1 and 2 share a PublicKey"),
                   "one peer twice");

  {
    static const char nul[] = "[Interface]\nPrivate\0Key = x\n";
    CTUI_WM_WG_CONF wg_conf = {0};

    CTUI_TEST_ASSERT(ctui_wm_wgconf_parse(nul, sizeof nul - 1, &wg_conf, err,
                                          sizeof err) == -1 &&
                         strstr(err, "line 2: a NUL byte"),
                     "a NUL byte in a line (%s)", err);
    ctui_wm_wgconf_free(&wg_conf);
  }

  /* --- names and ids --- */
  char ifname[16];
  ctui_wm_wgconf_ifname("Work VPN (Berlin) über alles", ifname);
  CTUI_TEST_ASSERT(strcmp(ifname, "WorkVPNBerlinbe") == 0,
                   "an interface name: what's allowed, 15 bytes (%s)", ifname);
  ctui_wm_wgconf_ifname("öäü", ifname);
  CTUI_TEST_ASSERT(strcmp(ifname, "wg0") == 0, "nothing left: wg0");
  char a[37];
  char b[37];

  ctui_wm_wgconf_uuid(a);
  ctui_wm_wgconf_uuid(b);
  CTUI_TEST_ASSERT(strlen(a) == 36 && a[8] == '-' && a[14] == '4' &&
                       strchr("89ab", a[19]) && strcmp(a, b) != 0,
                   "a v4 uuid, a new one each time (%s)", a);

  return ctui_test_summary();
}
