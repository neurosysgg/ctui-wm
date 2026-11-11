/* strdup(), strncasecmp() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/wgconf.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/random.h>
#include <sys/socket.h>

void ctui_wm_wgconf_free(CTUI_WM_WG_CONF *c) {
  for (int i = 0; i < c->npeers; i++) {
    free(c->peers[i].endpoint);
    free(c->peers[i].allowed);
  }
  for (int i = 0; i < c->nsearch; i++) {
    free(c->search[i]);
  }
  free(c->peers);
  free(c->addrs);
  free(c->dns);
  free(c->search);
  *c = (CTUI_WM_WG_CONF){0};
}

/* --- reading --- */

static int fail(char *err, size_t cap, int line, const char *fmt, ...) {
  char what[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(what, sizeof what, fmt, ap);
  va_end(ap);
  if (line > 0) {
    snprintf(err, cap, "line %d: %s", line, what);
  } else {
    snprintf(err, cap, "%s", what);
  }
  return -1;
}

static int b64_value(int ch) {
  if (ch >= 'A' && ch <= 'Z') {
    return ch - 'A';
  }
  if (ch >= 'a' && ch <= 'z') {
    return ch - 'a' + 26;
  }
  if (ch >= '0' && ch <= '9') {
    return ch - '0' + 52;
  }
  return ch == '+' ? 62 : ch == '/' ? 63 : -1;
}

/* a 32-byte key in base64: 43 characters and '=', the last one's two low
 * bits zero (what wg's own check takes) */
static int key_ok(const char *s) {
  if (strlen(s) != CTUI_WM_WG_KEY_LEN || s[43] != '=') {
    return 0;
  }
  for (int i = 0; i < 43; i++) {
    if (b64_value((unsigned char)s[i]) < 0) {
      return 0;
    }
  }
  return (b64_value((unsigned char)s[42]) & 3) == 0;
}

/* "10.0.0.2/24", "fd00::2", ...; no prefix = the whole address */
static int parse_addr(const char *s, CTUI_WM_WG_ADDR *a) {
  char host[INET6_ADDRSTRLEN + 8];
  const char *slash = strchr(s, '/');
  size_t n = slash ? (size_t)(slash - s) : strlen(s);
  if (n == 0 || n >= sizeof host) {
    return -1;
  }
  memcpy(host, s, n);
  host[n] = '\0';
  *a = (CTUI_WM_WG_ADDR){0};
  if (inet_pton(AF_INET, host, a->addr) == 1) {
    a->family = AF_INET;
  } else if (inet_pton(AF_INET6, host, a->addr) == 1) {
    a->family = AF_INET6;
  } else {
    return -1;
  }
  int max = a->family == AF_INET ? 32 : 128;
  a->prefix = max;
  if (slash) {
    char *end;
    if (!isdigit((unsigned char)slash[1])) {
      return -1;
    }
    errno = 0;
    long p = strtol(slash + 1, &end, 10);
    if (*end || errno || p < 0 || p > max) {
      return -1;
    }
    a->prefix = (int)p;
  }
  return 0;
}

void ctui_wm_wgconf_addr_str(const CTUI_WM_WG_ADDR *a, int with_prefix,
                             char *out, size_t cap) {
  char host[INET6_ADDRSTRLEN] = "";
  inet_ntop(a->family, a->addr, host, sizeof host);
  if (with_prefix) {
    snprintf(out, cap, "%s/%d", host, a->prefix);
  } else {
    snprintf(out, cap, "%s", host);
  }
}

/* "host:port", "1.2.3.4:51820", "[fd00::1]:51820" */
static int endpoint_ok(const char *s) {
  const char *colon;
  if (s[0] == '[') {
    const char *close = strchr(s, ']');
    if (!close || close == s + 1 || close[1] != ':') {
      return 0;
    }
    colon = close + 1;
  } else {
    colon = strrchr(s, ':');
    if (!colon || colon == s || memchr(s, ':', (size_t)(colon - s))) {
      return 0;
    }
  }
  for (const char *p = s; p < colon; p++) {
    if ((unsigned char)*p <= ' ' || *p == '/' || *p == '#') {
      return 0;
    }
  }
  char *end;
  errno = 0;
  long port = strtol(colon + 1, &end, 10);
  return isdigit((unsigned char)colon[1]) && !*end && !errno && port > 0 &&
         port <= 65535;
}

/* a whole number in [lo, hi]; hex with 0x where hex is set */
static int number(const char *s, long lo, long hi, int hex, long *out) {
  char *end;
  errno = 0;
  if (!isdigit((unsigned char)s[0])) {
    return -1;
  }
  long v = strtol(s, &end, hex ? 0 : 10);
  if (*end || errno || v < lo || v > hi) {
    return -1;
  }
  *out = v;
  return 0;
}

static int grow(void **arr, int count, size_t size) {
  void *p = realloc(*arr, (size_t)(count + 1) * size);
  if (!p) {
    return -1;
  }
  *arr = p;
  return 0;
}

/* a domain for DNS's search list: letters, digits, '-', '.', '_' */
static int domain_ok(const char *s) {
  if (!s[0] || strlen(s) > 253) {
    return 0;
  }
  for (const char *p = s; *p; p++) {
    if (!isalnum((unsigned char)*p) && *p != '-' && *p != '.' && *p != '_') {
      return 0;
    }
  }
  return 1;
}

/* the next comma-separated item of *s, trimmed, into item; 0 at the end */
static int next_item(const char **s, char *item, size_t cap) {
  const char *p = *s;
  while (*p == ' ' || *p == '\t' || *p == ',') {
    p++;
  }
  if (!*p) {
    return 0;
  }
  const char *e = strchr(p, ',');
  size_t n = e ? (size_t)(e - p) : strlen(p);
  *s = p + n;
  while (n && (p[n - 1] == ' ' || p[n - 1] == '\t')) {
    n--;
  }
  if (n >= cap) {
    n = cap - 1; /* too long for anything valid: it fails its check */
  }
  memcpy(item, p, n);
  item[n] = '\0';
  return 1;
}

static void note_skipped(CTUI_WM_WG_CONF *c, const char *key) {
  if (strstr(c->skipped, key)) {
    return;
  }
  size_t len = strlen(c->skipped);
  snprintf(c->skipped + len, sizeof c->skipped - len, "%s%s", len ? ", " : "",
           key);
}

typedef enum { SEC_NONE, SEC_INTERFACE, SEC_PEER } SECTION;

static int interface_key(CTUI_WM_WG_CONF *c, const char *key, const char *val,
                         int line, char *err, size_t cap) {
  char item[300];
  long v;
  if (strcasecmp(key, "PrivateKey") == 0) {
    if (!key_ok(val)) {
      return fail(err, cap, line, "PrivateKey isn't a WireGuard key");
    }
    snprintf(c->private_key, sizeof c->private_key, "%s", val);
  } else if (strcasecmp(key, "Address") == 0) {
    while (next_item(&val, item, sizeof item)) {
      if (grow((void **)&c->addrs, c->naddrs, sizeof *c->addrs) < 0 ||
          parse_addr(item, &c->addrs[c->naddrs]) < 0) {
        return fail(err, cap, line, "not an address: %.60s", item);
      }
      c->naddrs++;
    }
  } else if (strcasecmp(key, "DNS") == 0) {
    while (next_item(&val, item, sizeof item)) {
      CTUI_WM_WG_ADDR a;
      if (!strchr(item, '/') && parse_addr(item, &a) == 0) {
        if (grow((void **)&c->dns, c->ndns, sizeof *c->dns) < 0) {
          return fail(err, cap, line, "out of memory");
        }
        c->dns[c->ndns++] = a;
      } else if (domain_ok(item)) {
        char *d = strdup(item);
        if (!d ||
            grow((void **)&c->search, c->nsearch, sizeof *c->search) < 0) {
          free(d);
          return fail(err, cap, line, "out of memory");
        }
        c->search[c->nsearch++] = d;
      } else {
        return fail(err, cap, line, "DNS: not an address or a domain: %.60s",
                    item);
      }
    }
  } else if (strcasecmp(key, "MTU") == 0) {
    if (number(val, 576, 65535, 0, &v) < 0) {
      return fail(err, cap, line, "MTU: %.40s", val);
    }
    c->mtu = (int)v;
  } else if (strcasecmp(key, "ListenPort") == 0) {
    if (number(val, 0, 65535, 0, &v) < 0) {
      return fail(err, cap, line, "ListenPort: %.40s", val);
    }
    c->listen_port = (int)v;
  } else if (strcasecmp(key, "FwMark") == 0) {
    if (strcasecmp(val, "off") == 0) {
      c->fwmark = 0;
    } else if (number(val, 0, 0xffffffffL, 1, &v) < 0) {
      return fail(err, cap, line, "FwMark: %.40s", val);
    } else {
      c->fwmark = (unsigned)v;
    }
  } else if (strcasecmp(key, "Table") == 0) {
    if (strcasecmp(val, "off") == 0) {
      c->table = -1;
    } else if (strcasecmp(val, "auto") == 0) {
      c->table = 0;
    } else if (number(val, 1, 0x7fffffffL, 0, &v) < 0) {
      return fail(err, cap, line, "Table: %.40s (a number, auto or off)", val);
    } else {
      c->table = (int)v;
    }
  } else if (strcasecmp(key, "PreUp") == 0 || strcasecmp(key, "PostUp") == 0 ||
             strcasecmp(key, "PreDown") == 0 ||
             strcasecmp(key, "PostDown") == 0 ||
             strcasecmp(key, "SaveConfig") == 0) {
    note_skipped(c, key);
  } else {
    return fail(err, cap, line, "unknown key in [Interface]: %.40s", key);
  }
  return 0;
}

static int peer_key(CTUI_WM_WG_PEER *p, const char *key, const char *val,
                    int line, char *err, size_t cap) {
  char item[300];
  long v;
  if (strcasecmp(key, "PublicKey") == 0) {
    if (!key_ok(val)) {
      return fail(err, cap, line, "PublicKey isn't a WireGuard key");
    }
    snprintf(p->public_key, sizeof p->public_key, "%s", val);
  } else if (strcasecmp(key, "PresharedKey") == 0) {
    if (!key_ok(val)) {
      return fail(err, cap, line, "PresharedKey isn't a WireGuard key");
    }
    snprintf(p->preshared_key, sizeof p->preshared_key, "%s", val);
  } else if (strcasecmp(key, "AllowedIPs") == 0) {
    while (next_item(&val, item, sizeof item)) {
      if (grow((void **)&p->allowed, p->nallowed, sizeof *p->allowed) < 0 ||
          parse_addr(item, &p->allowed[p->nallowed]) < 0) {
        return fail(err, cap, line, "AllowedIPs: not a network: %.60s", item);
      }
      p->nallowed++;
    }
  } else if (strcasecmp(key, "Endpoint") == 0) {
    if (!endpoint_ok(val) || strlen(val) > 260) {
      return fail(err, cap, line, "Endpoint: not host:port: %.60s", val);
    }
    free(p->endpoint);
    p->endpoint = strdup(val);
  } else if (strcasecmp(key, "PersistentKeepalive") == 0) {
    if (strcasecmp(val, "off") == 0) {
      p->keepalive = 0;
    } else if (number(val, 0, 65535, 0, &v) < 0) {
      return fail(err, cap, line, "PersistentKeepalive: %.40s", val);
    } else {
      p->keepalive = (int)v;
    }
  } else {
    return fail(err, cap, line, "unknown key in [Peer]: %.40s", key);
  }
  return 0;
}

/* one line, trimmed and its comment cut, into buf; the next line's start */
static const char *read_line(const char *s, const char *end, char *buf,
                             size_t cap, int *too_long) {
  const char *nl = memchr(s, '\n', (size_t)(end - s));
  const char *stop = nl ? nl : end;
  const char *hash = memchr(s, '#', (size_t)(stop - s));
  const char *e = hash ? hash : stop;
  while (s < e && (*s == ' ' || *s == '\t')) {
    s++;
  }
  while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) {
    e--;
  }
  size_t n = (size_t)(e - s);
  /* 1: too long (cut), 2: a NUL in it (nothing copied) */
  *too_long = n >= cap ? 1 : memchr(s, '\0', n) ? 2 : 0;
  n = *too_long == 1 ? cap - 1 : *too_long ? 0 : n;
  memcpy(buf, s, n);
  buf[n] = '\0';
  return nl ? nl + 1 : end;
}

int ctui_wm_wgconf_parse(const char *text, size_t len, CTUI_WM_WG_CONF *c,
                         char *err, size_t cap) {
  ctui_wm_wgconf_free(c);
  err[0] = '\0';
  const char *p = text, *end = text + len;
  SECTION sec = SEC_NONE;
  int line = 0, interfaces = 0;
  char buf[4096];
  while (p < end) {
    int too_long;
    p = read_line(p, end, buf, sizeof buf, &too_long);
    line++;
    if (too_long) {
      return fail(err, cap, line, too_long == 2 ? "a NUL byte" : "too long");
    }
    if (!buf[0]) {
      continue;
    }
    if (buf[0] == '[') {
      if (strcasecmp(buf, "[Interface]") == 0) {
        if (interfaces++) {
          return fail(err, cap, line, "a second [Interface]");
        }
        sec = SEC_INTERFACE;
      } else if (strcasecmp(buf, "[Peer]") == 0) {
        if (grow((void **)&c->peers, c->npeers, sizeof *c->peers) < 0) {
          return fail(err, cap, line, "out of memory");
        }
        c->peers[c->npeers++] = (CTUI_WM_WG_PEER){0};
        sec = SEC_PEER;
      } else {
        return fail(err, cap, line, "unknown section %.40s", buf);
      }
      continue;
    }
    char *eq = strchr(buf, '=');
    if (!eq) {
      return fail(err, cap, line, "not \"Key = Value\"");
    }
    char *key = buf, *val = eq + 1;
    char *k = eq;
    while (k > key && (k[-1] == ' ' || k[-1] == '\t')) {
      k--;
    }
    *k = '\0';
    while (*val == ' ' || *val == '\t') {
      val++;
    }
    if (!key[0]) {
      return fail(err, cap, line, "a value without a key");
    }
    for (const char *q = val; *q; q++) {
      if ((unsigned char)*q < 0x20 && *q != '\t') {
        return fail(err, cap, line, "a control character in %.40s", key);
      }
    }
    int r = sec == SEC_INTERFACE ? interface_key(c, key, val, line, err, cap)
            : sec == SEC_PEER
                ? peer_key(&c->peers[c->npeers - 1], key, val, line, err, cap)
                : fail(err, cap, line, "%.40s outside a section", key);
    if (r < 0) {
      return -1;
    }
  }
  if (!interfaces) {
    return fail(err, cap, 0, "no [Interface]");
  }
  if (!c->private_key[0]) {
    return fail(err, cap, 0, "no PrivateKey");
  }
  if (!c->npeers) {
    return fail(err, cap, 0, "no [Peer]");
  }
  for (int i = 0; i < c->npeers; i++) {
    if (!c->peers[i].public_key[0]) {
      return fail(err, cap, 0, "peer %d has no PublicKey", i + 1);
    }
    for (int j = 0; j < i; j++) {
      if (strcmp(c->peers[i].public_key, c->peers[j].public_key) == 0) {
        return fail(err, cap, 0, "peers %d and %d share a PublicKey", j + 1,
                    i + 1);
      }
    }
  }
  return 0;
}

int ctui_wm_wgconf_full(const CTUI_WM_WG_CONF *c) {
  for (int i = 0; i < c->npeers; i++) {
    for (int k = 0; k < c->peers[i].nallowed; k++) {
      if (c->peers[i].allowed[k].prefix == 0) {
        return 1;
      }
    }
  }
  return 0;
}

void ctui_wm_wgconf_ifname(const char *name, char out[16]) {
  int n = 0;
  for (const char *p = name; *p && n < 15; p++) {
    if (isalnum((unsigned char)*p) || strchr("_-.=+", *p)) {
      out[n++] = *p;
    }
  }
  out[n] = '\0';
  if (!n || strcmp(out, ".") == 0 || strcmp(out, "..") == 0) {
    snprintf(out, 16, "wg0");
  }
}

void ctui_wm_wgconf_uuid(char out[37]) {
  unsigned char b[16] = {0};
  if (getrandom(b, sizeof b, 0) != (ssize_t)sizeof b) {
    /* never short for 16 bytes once the pool is up; still unique-ish */
    for (size_t i = 0; i < sizeof b; i++) {
      b[i] ^= (unsigned char)rand();
    }
  }
  b[6] = (unsigned char)((b[6] & 0x0f) | 0x40);
  b[8] = (unsigned char)((b[8] & 0x3f) | 0x80);
  snprintf(out, 37,
           "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x"
           "%02x",
           b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10],
           b[11], b[12], b[13], b[14], b[15]);
}

/* --- NM's settings --- */

static int open_group(sd_bus_message *m, const char *name) {
  int r = sd_bus_message_open_container(m, 'e', "sa{sv}");
  if (r >= 0) {
    r = sd_bus_message_append(m, "s", name);
  }
  return r < 0 ? r : sd_bus_message_open_container(m, 'a', "{sv}");
}

static int close_group(sd_bus_message *m) {
  int r = sd_bus_message_close_container(m);
  return r < 0 ? r : sd_bus_message_close_container(m);
}

/* {key: <type value>}, value as sd_bus_message_append() takes it */
static int kv(sd_bus_message *m, const char *key, const char *type, ...) {
  int r = sd_bus_message_open_container(m, 'e', "sv");
  if (r >= 0) {
    r = sd_bus_message_append(m, "s", key);
  }
  if (r >= 0) {
    r = sd_bus_message_open_container(m, 'v', type);
  }
  if (r >= 0) {
    va_list ap;
    va_start(ap, type);
    r = sd_bus_message_appendv(m, type, ap);
    va_end(ap);
  }
  if (r >= 0) {
    r = sd_bus_message_close_container(m);
  }
  return r < 0 ? r : sd_bus_message_close_container(m);
}

/* opens {key: <type>}: the caller appends the value and closes twice */
static int kv_open(sd_bus_message *m, const char *key, const char *type) {
  int r = sd_bus_message_open_container(m, 'e', "sv");
  if (r >= 0) {
    r = sd_bus_message_append(m, "s", key);
  }
  return r < 0 ? r : sd_bus_message_open_container(m, 'v', type);
}

static int kv_close(sd_bus_message *m) {
  int r = sd_bus_message_close_container(m);
  return r < 0 ? r : sd_bus_message_close_container(m);
}

/* the addresses of family as "address-data": aa{sv} {address, prefix} */
static int address_data(sd_bus_message *m, const CTUI_WM_WG_CONF *c,
                        int family) {
  int r = kv_open(m, "address-data", "aa{sv}");
  if (r >= 0) {
    r = sd_bus_message_open_container(m, 'a', "a{sv}");
  }
  for (int i = 0; r >= 0 && i < c->naddrs; i++) {
    if (c->addrs[i].family != family) {
      continue;
    }
    char host[INET6_ADDRSTRLEN + 8];
    ctui_wm_wgconf_addr_str(&c->addrs[i], 0, host, sizeof host);
    r = sd_bus_message_open_container(m, 'a', "{sv}");
    if (r >= 0) {
      r = kv(m, "address", "s", host);
    }
    if (r >= 0) {
      r = kv(m, "prefix", "u", (uint32_t)c->addrs[i].prefix);
    }
    if (r >= 0) {
      r = sd_bus_message_close_container(m);
    }
  }
  if (r >= 0) {
    r = sd_bus_message_close_container(m);
  }
  return r < 0 ? r : kv_close(m);
}

static int has_family(const CTUI_WM_WG_ADDR *a, int n, int family) {
  for (int i = 0; i < n; i++) {
    if (a[i].family == family) {
      return 1;
    }
  }
  return 0;
}

/* a peer takes all of family */
static int full_family(const CTUI_WM_WG_CONF *c, int family) {
  for (int i = 0; i < c->npeers; i++) {
    for (int k = 0; k < c->peers[i].nallowed; k++) {
      const CTUI_WM_WG_ADDR *a = &c->peers[i].allowed[k];
      if (a->family == family && a->prefix == 0) {
        return 1;
      }
    }
  }
  return 0;
}

/* "ipv4" / "ipv6": manual with the tunnel's addresses, else disabled; its
 * DNS servers, the search domains, and with the tunnel as the default
 * route, every lookup sent there (the routing domain "~" and a negative
 * priority), as wg-quick's resolvconf does */
static int ip_group(sd_bus_message *m, const CTUI_WM_WG_CONF *c, int family) {
  int v4 = family == AF_INET;
  int r = open_group(m, v4 ? "ipv4" : "ipv6");
  int any = has_family(c->addrs, c->naddrs, family);
  if (r >= 0) {
    r = kv(m, "method", "s", any ? "manual" : "disabled");
  }
  if (r >= 0 && any) {
    r = address_data(m, c, family);
  }
  int dns = any && has_family(c->dns, c->ndns, family);
  if (r >= 0 && dns) {
    /* ipv4.dns: au, each in network order; ipv6.dns: aay */
    r = kv_open(m, "dns", v4 ? "au" : "aay");
    if (r >= 0) {
      r = sd_bus_message_open_container(m, 'a', v4 ? "u" : "ay");
    }
    for (int i = 0; r >= 0 && i < c->ndns; i++) {
      if (c->dns[i].family != family) {
        continue;
      }
      if (v4) {
        uint32_t u;
        memcpy(&u, c->dns[i].addr, 4);
        r = sd_bus_message_append(m, "u", u);
      } else {
        r = sd_bus_message_append_array(m, 'y', c->dns[i].addr, 16);
      }
    }
    if (r >= 0) {
      r = sd_bus_message_close_container(m);
    }
    if (r >= 0) {
      r = kv_close(m);
    }
  }
  int all = dns && full_family(c, family);
  if (r >= 0 && any && (c->nsearch || all)) {
    r = kv_open(m, "dns-search", "as");
    if (r >= 0) {
      r = sd_bus_message_open_container(m, 'a', "s");
    }
    for (int i = 0; r >= 0 && i < c->nsearch; i++) {
      r = sd_bus_message_append(m, "s", c->search[i]);
    }
    if (r >= 0 && all) {
      r = sd_bus_message_append(m, "s", "~");
    }
    if (r >= 0) {
      r = sd_bus_message_close_container(m);
    }
    if (r >= 0) {
      r = kv_close(m);
    }
  }
  if (r >= 0 && all) {
    r = kv(m, "dns-priority", "i", (int32_t)-50);
  }
  if (r >= 0 && any && c->table > 0) {
    r = kv(m, "route-table", "u", (uint32_t)c->table);
  }
  return r < 0 ? r : close_group(m);
}

static int peers(sd_bus_message *m, const CTUI_WM_WG_CONF *c) {
  int r = kv_open(m, "peers", "aa{sv}");
  if (r >= 0) {
    r = sd_bus_message_open_container(m, 'a', "a{sv}");
  }
  for (int i = 0; r >= 0 && i < c->npeers; i++) {
    const CTUI_WM_WG_PEER *p = &c->peers[i];
    r = sd_bus_message_open_container(m, 'a', "{sv}");
    if (r >= 0) {
      r = kv(m, "public-key", "s", p->public_key);
    }
    if (r >= 0 && p->endpoint) {
      r = kv(m, "endpoint", "s", p->endpoint);
    }
    if (r >= 0 && p->preshared_key[0]) {
      r = kv(m, "preshared-key", "s", p->preshared_key);
      if (r >= 0) {
        r = kv(m, "preshared-key-flags", "u", (uint32_t)0);
      }
    }
    if (r >= 0 && p->keepalive) {
      r = kv(m, "persistent-keepalive", "u", (uint32_t)p->keepalive);
    }
    if (r >= 0) {
      r = kv_open(m, "allowed-ips", "as");
    }
    if (r >= 0) {
      r = sd_bus_message_open_container(m, 'a', "s");
    }
    for (int k = 0; r >= 0 && k < p->nallowed; k++) {
      char net[INET6_ADDRSTRLEN + 8];
      ctui_wm_wgconf_addr_str(&p->allowed[k], 1, net, sizeof net);
      r = sd_bus_message_append(m, "s", net);
    }
    if (r >= 0) {
      r = sd_bus_message_close_container(m);
    }
    if (r >= 0) {
      r = kv_close(m);
    }
    if (r >= 0) {
      r = sd_bus_message_close_container(m);
    }
  }
  if (r >= 0) {
    r = sd_bus_message_close_container(m);
  }
  return r < 0 ? r : kv_close(m);
}

int ctui_wm_wgconf_append(sd_bus_message *m, const CTUI_WM_WG_CONF *c,
                          const char *id, const char *uuid, const char *user) {
  char ifname[16], owner[160];
  ctui_wm_wgconf_ifname(id, ifname);
  snprintf(owner, sizeof owner, "user:%s:", user ? user : "");
  int r = sd_bus_message_open_container(m, 'a', "{sa{sv}}");
  if (r >= 0) {
    r = open_group(m, "connection");
  }
  if (r >= 0) {
    r = kv(m, "id", "s", id);
  }
  if (r >= 0) {
    r = kv(m, "uuid", "s", uuid);
  }
  if (r >= 0) {
    r = kv(m, "type", "s", "wireguard");
  }
  if (r >= 0) {
    r = kv(m, "interface-name", "s", ifname);
  }
  if (r >= 0) {
    r = kv(m, "autoconnect", "b", 0);
  }
  if (r >= 0 && user && user[0]) {
    r = kv(m, "permissions", "as", 1, owner);
  }
  if (r >= 0) {
    r = close_group(m);
  }
  if (r >= 0) {
    r = open_group(m, "wireguard");
  }
  if (r >= 0) {
    r = kv(m, "private-key", "s", c->private_key);
  }
  if (r >= 0) {
    r = kv(m, "private-key-flags", "u", (uint32_t)0);
  }
  if (r >= 0 && c->listen_port) {
    r = kv(m, "listen-port", "u", (uint32_t)c->listen_port);
  }
  if (r >= 0 && c->fwmark) {
    r = kv(m, "fwmark", "u", (uint32_t)c->fwmark);
  }
  if (r >= 0 && c->mtu) {
    r = kv(m, "mtu", "u", (uint32_t)c->mtu);
  }
  if (r >= 0 && c->table < 0) {
    r = kv(m, "peer-routes", "b", 0);
  }
  if (r >= 0) {
    r = peers(m, c);
  }
  if (r >= 0) {
    r = close_group(m);
  }
  if (r >= 0) {
    r = ip_group(m, c, AF_INET);
  }
  if (r >= 0) {
    r = ip_group(m, c, AF_INET6);
  }
  return r < 0 ? r : sd_bus_message_close_container(m);
}
