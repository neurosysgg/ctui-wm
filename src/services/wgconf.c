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

void ctui_wm_wgconf_free(CTUI_WM_WG_CONF *conf) {
  for (int i = 0; i < conf->npeers; i++) {
    free(conf->peers[i].endpoint);
    free(conf->peers[i].allowed);
  }

  for (int i = 0; i < conf->nsearch; i++) {
    free(conf->search[i]);
  }

  free(conf->peers);
  free(conf->addrs);
  free(conf->dns);
  free(conf->search);
  *conf = (CTUI_WM_WG_CONF){0};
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
  }

  else {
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
static int key_ok(const char *text) {
  if (strlen(text) != CTUI_WM_WG_KEY_LEN || text[43] != '=') {
    return 0;
  }

  for (int i = 0; i < 43; i++) {
    if (b64_value((unsigned char)text[i]) < 0) {
      return 0;
    }
  }

  return (b64_value((unsigned char)text[42]) & 3) == 0;
}

/* "10.0.0.2/24", "fd00::2", ...; no prefix = the whole address */
static int parse_addr(const char *text, CTUI_WM_WG_ADDR *wg_addr) {
  char host[INET6_ADDRSTRLEN + 8];
  const char *slash = strchr(text, '/');
  size_t len = slash ? (size_t)(slash - text) : strlen(text);

  if (len == 0 || len >= sizeof host) {
    return -1;
  }

  memcpy(host, text, len);
  host[len] = '\0';
  *wg_addr = (CTUI_WM_WG_ADDR){0};

  if (inet_pton(AF_INET, host, wg_addr->addr) == 1) {
    wg_addr->family = AF_INET;
  }

  else if (inet_pton(AF_INET6, host, wg_addr->addr) == 1) {
    wg_addr->family = AF_INET6;
  }

  else {
    return -1;
  }

  int max = wg_addr->family == AF_INET ? 32 : 128;
  wg_addr->prefix = max;

  if (slash) {
    char *end;
    if (!isdigit((unsigned char)slash[1])) {
      return -1;
    }

    errno = 0;
    long prefix = strtol(slash + 1, &end, 10);

    if (*end || errno || prefix < 0 || prefix > max) {
      return -1;
    }

    wg_addr->prefix = (int)prefix;
  }

  return 0;
}

void ctui_wm_wgconf_addr_str(const CTUI_WM_WG_ADDR *wg_addr, int with_prefix,
                             char *out, size_t cap) {
  char host[INET6_ADDRSTRLEN] = "";
  inet_ntop(wg_addr->family, wg_addr->addr, host, sizeof host);

  if (with_prefix) {
    snprintf(out, cap, "%s/%d", host, wg_addr->prefix);
  }

  else {
    snprintf(out, cap, "%s", host);
  }
}

/* "host:port", "1.2.3.4:51820", "[fd00::1]:51820" */
static int endpoint_ok(const char *text) {
  const char *colon;
  if (text[0] == '[') {
    const char *close = strchr(text, ']');
    if (!close || close == text + 1 || close[1] != ':') {
      return 0;
    }

    colon = close + 1;
  }

  else {
    colon = strrchr(text, ':');
    if (!colon || colon == text || memchr(text, ':', (size_t)(colon - text))) {
      return 0;
    }
  }

  for (const char *cur = text; cur < colon; cur++) {
    if ((unsigned char)*cur <= ' ' || *cur == '/' || *cur == '#') {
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
static int number(const char *text, long lo, long hi, int hex, long *out) {
  char *end;
  errno = 0;

  if (!isdigit((unsigned char)text[0])) {
    return -1;
  }

  long value = strtol(text, &end, hex ? 0 : 10);
  if (*end || errno || value < lo || value > hi) {
    return -1;
  }

  *out = value;
  return 0;
}

static int grow(void **arr, int count, size_t size) {
  void *ptr = realloc(*arr, (size_t)(count + 1) * size);
  if (!ptr) {
    return -1;
  }

  *arr = ptr;
  return 0;
}

/* a domain for DNS's search list: letters, digits, '-', '.', '_' */
static int domain_ok(const char *text) {
  if (!text[0] || strlen(text) > 253) {
    return 0;
  }

  for (const char *cur = text; *cur; cur++) {
    if (!isalnum((unsigned char)*cur) && *cur != '-' && *cur != '.' &&
        *cur != '_') {
      return 0;
    }
  }

  return 1;
}

/* the next comma-separated item of *text_at, trimmed, into item; 0 at the
 * end */
static int next_item(const char **text_at, char *item, size_t cap) {
  const char *cur = *text_at;
  while (*cur == ' ' || *cur == '\t' || *cur == ',') {
    cur++;
  }

  if (!*cur) {
    return 0;
  }

  const char *end = strchr(cur, ',');
  size_t len = end ? (size_t)(end - cur) : strlen(cur);

  *text_at = cur + len;
  while (len && (cur[len - 1] == ' ' || cur[len - 1] == '\t')) {
    len--;
  }

  if (len >= cap) {
    len = cap - 1; /* too long for anything valid: it fails its check */
  }

  memcpy(item, cur, len);
  item[len] = '\0';
  return 1;
}

static void note_skipped(CTUI_WM_WG_CONF *conf, const char *key) {
  if (strstr(conf->skipped, key)) {
    return;
  }

  size_t len = strlen(conf->skipped);
  snprintf(conf->skipped + len, sizeof conf->skipped - len, "%s%s",
           len ? ", " : "", key);
}

typedef enum { SEC_NONE, SEC_INTERFACE, SEC_PEER } SECTION;

static int interface_key(CTUI_WM_WG_CONF *conf, const char *key,
                         const char *val, int line, char *err, size_t cap) {
  char item[300];
  long value;

  if (strcasecmp(key, "PrivateKey") == 0) {
    if (!key_ok(val)) {
      return fail(err, cap, line, "PrivateKey isn't a WireGuard key");
    }

    snprintf(conf->private_key, sizeof conf->private_key, "%s", val);
  }

  else if (strcasecmp(key, "Address") == 0) {
    while (next_item(&val, item, sizeof item)) {
      if (grow((void **)&conf->addrs, conf->naddrs, sizeof *conf->addrs) < 0 ||
          parse_addr(item, &conf->addrs[conf->naddrs]) < 0) {
        return fail(err, cap, line, "not an address: %.60s", item);
      }

      conf->naddrs++;
    }
  }

  else if (strcasecmp(key, "DNS") == 0) {
    while (next_item(&val, item, sizeof item)) {
      CTUI_WM_WG_ADDR addr;
      if (!strchr(item, '/') && parse_addr(item, &addr) == 0) {
        if (grow((void **)&conf->dns, conf->ndns, sizeof *conf->dns) < 0) {
          return fail(err, cap, line, "out of memory");
        }

        conf->dns[conf->ndns++] = addr;
      }

      else if (domain_ok(item)) {
        char *copy = strdup(item);
        if (!copy || grow((void **)&conf->search, conf->nsearch,
                          sizeof *conf->search) < 0) {
          free(copy);
          return fail(err, cap, line, "out of memory");
        }

        conf->search[conf->nsearch++] = copy;
      }

      else {
        return fail(err, cap, line, "DNS: not an address or a domain: %.60s",
                    item);
      }
    }
  }

  else if (strcasecmp(key, "MTU") == 0) {
    if (number(val, 576, 65535, 0, &value) < 0) {
      return fail(err, cap, line, "MTU: %.40s", val);
    }

    conf->mtu = (int)value;
  }

  else if (strcasecmp(key, "ListenPort") == 0) {
    if (number(val, 0, 65535, 0, &value) < 0) {
      return fail(err, cap, line, "ListenPort: %.40s", val);
    }

    conf->listen_port = (int)value;
  }

  else if (strcasecmp(key, "FwMark") == 0) {
    if (strcasecmp(val, "off") == 0) {
      conf->fwmark = 0;
    }

    else if (number(val, 0, 0xffffffffL, 1, &value) < 0) {
      return fail(err, cap, line, "FwMark: %.40s", val);
    }

    else {
      conf->fwmark = (unsigned)value;
    }
  }

  else if (strcasecmp(key, "Table") == 0) {
    if (strcasecmp(val, "off") == 0) {
      conf->table = -1;
    }

    else if (strcasecmp(val, "auto") == 0) {
      conf->table = 0;
    }

    else if (number(val, 1, 0x7fffffffL, 0, &value) < 0) {
      return fail(err, cap, line, "Table: %.40s (a number, auto or off)", val);
    }

    else {
      conf->table = (int)value;
    }
  }

  else if (strcasecmp(key, "PreUp") == 0 || strcasecmp(key, "PostUp") == 0 ||
           strcasecmp(key, "PreDown") == 0 ||
           strcasecmp(key, "PostDown") == 0 ||
           strcasecmp(key, "SaveConfig") == 0) {
    note_skipped(conf, key);
  }

  else {
    return fail(err, cap, line, "unknown key in [Interface]: %.40s", key);
  }

  return 0;
}

static int peer_key(CTUI_WM_WG_PEER *peer, const char *key, const char *val,
                    int line, char *err, size_t cap) {
  char item[300];
  long value;

  if (strcasecmp(key, "PublicKey") == 0) {
    if (!key_ok(val)) {
      return fail(err, cap, line, "PublicKey isn't a WireGuard key");
    }

    snprintf(peer->public_key, sizeof peer->public_key, "%s", val);
  }

  else if (strcasecmp(key, "PresharedKey") == 0) {
    if (!key_ok(val)) {
      return fail(err, cap, line, "PresharedKey isn't a WireGuard key");
    }

    snprintf(peer->preshared_key, sizeof peer->preshared_key, "%s", val);
  }

  else if (strcasecmp(key, "AllowedIPs") == 0) {
    while (next_item(&val, item, sizeof item)) {
      if (grow((void **)&peer->allowed, peer->nallowed, sizeof *peer->allowed) <
              0 ||
          parse_addr(item, &peer->allowed[peer->nallowed]) < 0) {
        return fail(err, cap, line, "AllowedIPs: not a network: %.60s", item);
      }

      peer->nallowed++;
    }
  }

  else if (strcasecmp(key, "Endpoint") == 0) {
    if (!endpoint_ok(val) || strlen(val) > 260) {
      return fail(err, cap, line, "Endpoint: not host:port: %.60s", val);
    }

    free(peer->endpoint);
    peer->endpoint = strdup(val);
  }

  else if (strcasecmp(key, "PersistentKeepalive") == 0) {
    if (strcasecmp(val, "off") == 0) {
      peer->keepalive = 0;
    }

    else if (number(val, 0, 65535, 0, &value) < 0) {
      return fail(err, cap, line, "PersistentKeepalive: %.40s", val);
    }

    else {
      peer->keepalive = (int)value;
    }
  }

  else {
    return fail(err, cap, line, "unknown key in [Peer]: %.40s", key);
  }

  return 0;
}

/* one line, trimmed and its comment cut, into buf; the next line's start */
static const char *read_line(const char *text, const char *end, char *buf,
                             size_t cap, int *too_long) {
  const char *newline = memchr(text, '\n', (size_t)(end - text));
  const char *stop = newline ? newline : end;
  const char *hash = memchr(text, '#', (size_t)(stop - text));
  const char *line_end = hash ? hash : stop;

  while (text < line_end && (*text == ' ' || *text == '\t')) {
    text++;
  }

  while (line_end > text && (line_end[-1] == ' ' || line_end[-1] == '\t' ||
                             line_end[-1] == '\r')) {
    line_end--;
  }

  size_t len = (size_t)(line_end - text);
  /* 1: too long (cut), 2: a NUL in it (nothing copied) */
  *too_long = len >= cap ? 1 : memchr(text, '\0', len) ? 2 : 0;
  len = *too_long == 1 ? cap - 1 : *too_long ? 0 : len;
  memcpy(buf, text, len);
  buf[len] = '\0';

  return newline ? newline + 1 : end;
}

int ctui_wm_wgconf_parse(const char *text, size_t len, CTUI_WM_WG_CONF *conf,
                         char *err, size_t cap) {
  ctui_wm_wgconf_free(conf);
  err[0] = '\0';
  const char *cur = text;
  const char *end = text + len;
  SECTION sec = SEC_NONE;
  int line = 0;
  int interfaces = 0;
  char buf[4096];

  while (cur < end) {
    int too_long;
    cur = read_line(cur, end, buf, sizeof buf, &too_long);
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
      }

      else if (strcasecmp(buf, "[Peer]") == 0) {
        if (grow((void **)&conf->peers, conf->npeers, sizeof *conf->peers) <
            0) {
          return fail(err, cap, line, "out of memory");
        }

        conf->peers[conf->npeers++] = (CTUI_WM_WG_PEER){0};
        sec = SEC_PEER;
      }

      else {
        return fail(err, cap, line, "unknown section %.40s", buf);
      }

      continue;
    }

    char *equals = strchr(buf, '=');
    if (!equals) {
      return fail(err, cap, line, "not \"Key = Value\"");
    }

    char *key = buf;
    char *val = equals + 1;
    char *key_end = equals;

    while (key_end > key && (key_end[-1] == ' ' || key_end[-1] == '\t')) {
      key_end--;
    }

    *key_end = '\0';
    while (*val == ' ' || *val == '\t') {
      val++;
    }

    if (!key[0]) {
      return fail(err, cap, line, "a value without a key");
    }

    for (const char *query = val; *query; query++) {
      if ((unsigned char)*query < 0x20 && *query != '\t') {
        return fail(err, cap, line, "a control character in %.40s", key);
      }
    }

    int rc =
        sec == SEC_INTERFACE ? interface_key(conf, key, val, line, err, cap)
        : sec == SEC_PEER
            ? peer_key(&conf->peers[conf->npeers - 1], key, val, line, err, cap)
            : fail(err, cap, line, "%.40s outside a section", key);
    if (rc < 0) {
      return -1;
    }
  }

  if (!interfaces) {
    return fail(err, cap, 0, "no [Interface]");
  }

  if (!conf->private_key[0]) {
    return fail(err, cap, 0, "no PrivateKey");
  }

  if (!conf->npeers) {
    return fail(err, cap, 0, "no [Peer]");
  }

  for (int i = 0; i < conf->npeers; i++) {
    if (!conf->peers[i].public_key[0]) {
      return fail(err, cap, 0, "peer %d has no PublicKey", i + 1);
    }

    for (int j = 0; j < i; j++) {
      if (strcmp(conf->peers[i].public_key, conf->peers[j].public_key) == 0) {
        return fail(err, cap, 0, "peers %d and %d share a PublicKey", j + 1,
                    i + 1);
      }
    }
  }

  return 0;
}

int ctui_wm_wgconf_full(const CTUI_WM_WG_CONF *conf) {
  for (int i = 0; i < conf->npeers; i++) {
    for (int k = 0; k < conf->peers[i].nallowed; k++) {
      if (conf->peers[i].allowed[k].prefix == 0) {
        return 1;
      }
    }
  }

  return 0;
}

void ctui_wm_wgconf_ifname(const char *name, char out[16]) {
  int count = 0;
  for (const char *cur = name; *cur && count < 15; cur++) {
    if (isalnum((unsigned char)*cur) || strchr("_-.=+", *cur)) {
      out[count++] = *cur;
    }
  }

  out[count] = '\0';
  if (!count || strcmp(out, ".") == 0 || strcmp(out, "..") == 0) {
    snprintf(out, 16, "wg0");
  }
}

void ctui_wm_wgconf_uuid(char out[37]) {
  unsigned char bytes[16] = {0};
  if (getrandom(bytes, sizeof bytes, 0) != (ssize_t)sizeof bytes) {
    /* never short for 16 bytes once the pool is up; still unique-ish */
    for (size_t i = 0; i < sizeof bytes; i++) {
      bytes[i] ^= (unsigned char)rand();
    }
  }

  bytes[6] = (unsigned char)((bytes[6] & 0x0f) | 0x40);
  bytes[8] = (unsigned char)((bytes[8] & 0x3f) | 0x80);
  snprintf(out, 37,
           "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x"
           "%02x",
           bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6],
           bytes[7], bytes[8], bytes[9], bytes[10], bytes[11], bytes[12],
           bytes[13], bytes[14], bytes[15]);
}

/* --- NM's settings --- */

static int open_group(sd_bus_message *msg, const char *name) {
  int rc = sd_bus_message_open_container(msg, 'e', "sa{sv}");
  if (rc >= 0) {
    rc = sd_bus_message_append(msg, "s", name);
  }

  return rc < 0 ? rc : sd_bus_message_open_container(msg, 'a', "{sv}");
}

static int close_group(sd_bus_message *msg) {
  int rc = sd_bus_message_close_container(msg);
  return rc < 0 ? rc : sd_bus_message_close_container(msg);
}

/* {key: <type value>}, value as sd_bus_message_append() takes it */
static int kv(sd_bus_message *msg, const char *key, const char *type, ...) {
  int rc = sd_bus_message_open_container(msg, 'e', "sv");
  if (rc >= 0) {
    rc = sd_bus_message_append(msg, "s", key);
  }

  if (rc >= 0) {
    rc = sd_bus_message_open_container(msg, 'v', type);
  }

  if (rc >= 0) {
    va_list ap;
    va_start(ap, type);
    rc = sd_bus_message_appendv(msg, type, ap);
    va_end(ap);
  }

  if (rc >= 0) {
    rc = sd_bus_message_close_container(msg);
  }

  return rc < 0 ? rc : sd_bus_message_close_container(msg);
}

/* opens {key: <type>}: the caller appends the value and closes twice */
static int kv_open(sd_bus_message *msg, const char *key, const char *type) {
  int rc = sd_bus_message_open_container(msg, 'e', "sv");
  if (rc >= 0) {
    rc = sd_bus_message_append(msg, "s", key);
  }

  return rc < 0 ? rc : sd_bus_message_open_container(msg, 'v', type);
}

static int kv_close(sd_bus_message *msg) {
  int rc = sd_bus_message_close_container(msg);
  return rc < 0 ? rc : sd_bus_message_close_container(msg);
}

/* the addresses of family as "address-data": aa{sv} {address, prefix} */
static int address_data(sd_bus_message *msg, const CTUI_WM_WG_CONF *conf,
                        int family) {
  int rc = kv_open(msg, "address-data", "aa{sv}");
  if (rc >= 0) {
    rc = sd_bus_message_open_container(msg, 'a', "a{sv}");
  }

  for (int i = 0; rc >= 0 && i < conf->naddrs; i++) {
    if (conf->addrs[i].family != family) {
      continue;
    }

    char host[INET6_ADDRSTRLEN + 8];
    ctui_wm_wgconf_addr_str(&conf->addrs[i], 0, host, sizeof host);
    rc = sd_bus_message_open_container(msg, 'a', "{sv}");

    if (rc >= 0) {
      rc = kv(msg, "address", "s", host);
    }

    if (rc >= 0) {
      rc = kv(msg, "prefix", "u", (uint32_t)conf->addrs[i].prefix);
    }

    if (rc >= 0) {
      rc = sd_bus_message_close_container(msg);
    }
  }

  if (rc >= 0) {
    rc = sd_bus_message_close_container(msg);
  }

  return rc < 0 ? rc : kv_close(msg);
}

static int has_family(const CTUI_WM_WG_ADDR *addr, int count, int family) {
  for (int i = 0; i < count; i++) {
    if (addr[i].family == family) {
      return 1;
    }
  }

  return 0;
}

/* a peer takes all of family */
static int full_family(const CTUI_WM_WG_CONF *conf, int family) {
  for (int i = 0; i < conf->npeers; i++) {
    for (int k = 0; k < conf->peers[i].nallowed; k++) {
      const CTUI_WM_WG_ADDR *addr = &conf->peers[i].allowed[k];
      if (addr->family == family && addr->prefix == 0) {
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
static int ip_group(sd_bus_message *msg, const CTUI_WM_WG_CONF *conf,
                    int family) {
  int is_v4 = family == AF_INET;
  int rc = open_group(msg, is_v4 ? "ipv4" : "ipv6");
  int any = has_family(conf->addrs, conf->naddrs, family);

  if (rc >= 0) {
    rc = kv(msg, "method", "s", any ? "manual" : "disabled");
  }

  if (rc >= 0 && any) {
    rc = address_data(msg, conf, family);
  }

  int dns = any && has_family(conf->dns, conf->ndns, family);
  if (rc >= 0 && dns) {
    /* ipv4.dns: au, each in network order; ipv6.dns: aay */
    rc = kv_open(msg, "dns", is_v4 ? "au" : "aay");
    if (rc >= 0) {
      rc = sd_bus_message_open_container(msg, 'a', is_v4 ? "u" : "ay");
    }

    for (int i = 0; rc >= 0 && i < conf->ndns; i++) {
      if (conf->dns[i].family != family) {
        continue;
      }

      if (is_v4) {
        uint32_t addr_bits;
        memcpy(&addr_bits, conf->dns[i].addr, 4);
        rc = sd_bus_message_append(msg, "u", addr_bits);
      }

      else {
        rc = sd_bus_message_append_array(msg, 'y', conf->dns[i].addr, 16);
      }
    }

    if (rc >= 0) {
      rc = sd_bus_message_close_container(msg);
    }

    if (rc >= 0) {
      rc = kv_close(msg);
    }
  }

  int all = dns && full_family(conf, family);
  if (rc >= 0 && any && (conf->nsearch || all)) {
    rc = kv_open(msg, "dns-search", "as");
    if (rc >= 0) {
      rc = sd_bus_message_open_container(msg, 'a', "s");
    }

    for (int i = 0; rc >= 0 && i < conf->nsearch; i++) {
      rc = sd_bus_message_append(msg, "s", conf->search[i]);
    }

    if (rc >= 0 && all) {
      rc = sd_bus_message_append(msg, "s", "~");
    }

    if (rc >= 0) {
      rc = sd_bus_message_close_container(msg);
    }

    if (rc >= 0) {
      rc = kv_close(msg);
    }
  }

  if (rc >= 0 && all) {
    rc = kv(msg, "dns-priority", "i", (int32_t)-50);
  }

  if (rc >= 0 && any && conf->table > 0) {
    rc = kv(msg, "route-table", "u", (uint32_t)conf->table);
  }

  return rc < 0 ? rc : close_group(msg);
}

static int peers(sd_bus_message *msg, const CTUI_WM_WG_CONF *conf) {
  int rc = kv_open(msg, "peers", "aa{sv}");
  if (rc >= 0) {
    rc = sd_bus_message_open_container(msg, 'a', "a{sv}");
  }

  for (int i = 0; rc >= 0 && i < conf->npeers; i++) {
    const CTUI_WM_WG_PEER *peer = &conf->peers[i];
    rc = sd_bus_message_open_container(msg, 'a', "{sv}");

    if (rc >= 0) {
      rc = kv(msg, "public-key", "s", peer->public_key);
    }

    if (rc >= 0 && peer->endpoint) {
      rc = kv(msg, "endpoint", "s", peer->endpoint);
    }

    if (rc >= 0 && peer->preshared_key[0]) {
      rc = kv(msg, "preshared-key", "s", peer->preshared_key);
      if (rc >= 0) {
        rc = kv(msg, "preshared-key-flags", "u", (uint32_t)0);
      }
    }

    if (rc >= 0 && peer->keepalive) {
      rc = kv(msg, "persistent-keepalive", "u", (uint32_t)peer->keepalive);
    }

    if (rc >= 0) {
      rc = kv_open(msg, "allowed-ips", "as");
    }

    if (rc >= 0) {
      rc = sd_bus_message_open_container(msg, 'a', "s");
    }

    for (int k = 0; rc >= 0 && k < peer->nallowed; k++) {
      char net[INET6_ADDRSTRLEN + 8];
      ctui_wm_wgconf_addr_str(&peer->allowed[k], 1, net, sizeof net);
      rc = sd_bus_message_append(msg, "s", net);
    }

    if (rc >= 0) {
      rc = sd_bus_message_close_container(msg);
    }

    if (rc >= 0) {
      rc = kv_close(msg);
    }

    if (rc >= 0) {
      rc = sd_bus_message_close_container(msg);
    }
  }

  if (rc >= 0) {
    rc = sd_bus_message_close_container(msg);
  }

  return rc < 0 ? rc : kv_close(msg);
}

int ctui_wm_wgconf_append(sd_bus_message *msg, const CTUI_WM_WG_CONF *conf,
                          const char *id, const char *uuid, const char *user) {
  char ifname[16];
  char owner[160];

  ctui_wm_wgconf_ifname(id, ifname);
  snprintf(owner, sizeof owner, "user:%s:", user ? user : "");
  int rc = sd_bus_message_open_container(msg, 'a', "{sa{sv}}");

  if (rc >= 0) {
    rc = open_group(msg, "connection");
  }

  if (rc >= 0) {
    rc = kv(msg, "id", "s", id);
  }

  if (rc >= 0) {
    rc = kv(msg, "uuid", "s", uuid);
  }

  if (rc >= 0) {
    rc = kv(msg, "type", "s", "wireguard");
  }

  if (rc >= 0) {
    rc = kv(msg, "interface-name", "s", ifname);
  }

  if (rc >= 0) {
    rc = kv(msg, "autoconnect", "b", 0);
  }

  if (rc >= 0 && user && user[0]) {
    rc = kv(msg, "permissions", "as", 1, owner);
  }

  if (rc >= 0) {
    rc = close_group(msg);
  }

  if (rc >= 0) {
    rc = open_group(msg, "wireguard");
  }

  if (rc >= 0) {
    rc = kv(msg, "private-key", "s", conf->private_key);
  }

  if (rc >= 0) {
    rc = kv(msg, "private-key-flags", "u", (uint32_t)0);
  }

  if (rc >= 0 && conf->listen_port) {
    rc = kv(msg, "listen-port", "u", (uint32_t)conf->listen_port);
  }

  if (rc >= 0 && conf->fwmark) {
    rc = kv(msg, "fwmark", "u", (uint32_t)conf->fwmark);
  }

  if (rc >= 0 && conf->mtu) {
    rc = kv(msg, "mtu", "u", (uint32_t)conf->mtu);
  }

  if (rc >= 0 && conf->table < 0) {
    rc = kv(msg, "peer-routes", "b", 0);
  }

  if (rc >= 0) {
    rc = peers(msg, conf);
  }

  if (rc >= 0) {
    rc = close_group(msg);
  }

  if (rc >= 0) {
    rc = ip_group(msg, conf, AF_INET);
  }

  if (rc >= 0) {
    rc = ip_group(msg, conf, AF_INET6);
  }

  return rc < 0 ? rc : sd_bus_message_close_container(msg);
}
