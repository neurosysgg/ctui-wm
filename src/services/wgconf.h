#ifndef CTUI_WM_WGCONF_H
#define CTUI_WM_WGCONF_H

#include "base/bus.h"

#include <stddef.h>

/* A WireGuard tunnel as wg-quick's .conf describes it (what a workplace or
 * a VPN provider hands out), and as NetworkManager's settings for a
 * "wireguard" connection: the vpn widget's own tunnels (notes/vpn.md
 * "WireGuard"). The file is outside input (a fuzz target).
 *
 *   [Interface]  PrivateKey, Address, DNS, MTU, ListenPort, FwMark, Table
 *   [Peer]       PublicKey, PresharedKey, AllowedIPs, Endpoint,
 *                PersistentKeepalive
 *
 * Keys are case-blind, '#' starts a comment, lists are comma-separated and
 * may repeat over lines (Address, DNS, AllowedIPs). DNS entries that aren't
 * addresses are search domains, as wg-quick takes them. wg-quick's scripts
 * (PreUp, PostUp, PreDown, PostDown) and SaveConfig are not run: skipped,
 * and named in `skipped` so the user hears of it. Anything else unknown is
 * an error -- a typo would otherwise leave a tunnel half set up. */

#define CTUI_WM_WG_KEY_LEN 44 /* a key in base64: 32 bytes */

typedef struct {
  int family;             /* AF_INET or AF_INET6 */
  unsigned char addr[16]; /* network order, 4 or 16 bytes used */
  int prefix;             /* 0-32 / 0-128 */
} CTUI_WM_WG_ADDR;

typedef struct {
  char public_key[CTUI_WM_WG_KEY_LEN + 1];
  char preshared_key[CTUI_WM_WG_KEY_LEN + 1]; /* "" none */
  char *endpoint;                             /* "host:port", NULL none */
  CTUI_WM_WG_ADDR *allowed;
  int nallowed;
  int keepalive; /* seconds, 0 off */
} CTUI_WM_WG_PEER;

typedef struct {
  char private_key[CTUI_WM_WG_KEY_LEN + 1];
  CTUI_WM_WG_ADDR *addrs;
  int naddrs;
  CTUI_WM_WG_ADDR *dns; /* prefix unused */
  int ndns;
  char **search; /* DNS entries that are domains */
  int nsearch;
  int listen_port, mtu; /* 0 = NM's default */
  unsigned fwmark;
  int table; /* -1 off (no routes), 0 auto, else that table */
  CTUI_WM_WG_PEER *peers;
  int npeers;
  char skipped[96]; /* "PostUp, SaveConfig": keys not applied */
} CTUI_WM_WG_CONF;

/* text (len bytes, NUL not needed) into `conf`; 0, or -1 with err saying what
 * and on which line. `conf` is freed and zeroed first; free it either way. */
int ctui_wm_wgconf_parse(const char *text, size_t len, CTUI_WM_WG_CONF *conf,
                         char *err, size_t cap);
void ctui_wm_wgconf_free(CTUI_WM_WG_CONF *conf);

/* a peer takes everything of a family (0.0.0.0/0 or ::/0): the tunnel is
 * the default route */
int ctui_wm_wgconf_full(const CTUI_WM_WG_CONF *conf);

/* a's text: "10.0.0.2/24" (with_prefix) or "10.0.0.2" */
void ctui_wm_wgconf_addr_str(const CTUI_WM_WG_ADDR *wg_addr, int with_prefix,
                             char *out, size_t cap);

/* an interface name for a connection called name: its letters, digits and
 * "_-.=+", at most 15 bytes; "wg0" if nothing's left */
void ctui_wm_wgconf_ifname(const char *name, char out[16]);

/* a random v4 UUID, for a new connection */
void ctui_wm_wgconf_uuid(char out[37]);

/* NM's settings for `conf` (a{sa{sv}}) appended to `msg`: connection id, uuid,
 * the interface name, autoconnect off, owned by user ("user:NAME:" --
 * polkit lets a session's user manage its own connections without a
 * password), the wireguard setting with its peers, ipv4/ipv6. */
int ctui_wm_wgconf_append(sd_bus_message *msg, const CTUI_WM_WG_CONF *conf,
                          const char *id, const char *uuid, const char *user);

#endif
