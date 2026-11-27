/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/network_internal.h"
#include "services/wgconf.h"

#include "json/json.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CTUI_WM_WG_TYPE "wireguard"
/* the most tunnels the JSON lists */
#define CTUI_WM_WG_MAX 32
/* a tunnel's name: what NM's id and the popup take */
#define CTUI_WM_WG_NAME_MAX 64

static const char *str(const char *s) { return s ? s : ""; }

static void set_message(CTUI_WM_NETWORK *n, const char *fmt, const char *a,
                        const char *b) {
  char text[320];
  snprintf(text, sizeof text, fmt, a, b);
  ctui_wm_network_set(&n->wg_message, text);
}

void ctui_wm_network_wg_reset(CTUI_WM_NET_SAVED *s) {
  free(s->endpoint);
  free(s->address);
  s->endpoint = s->address = NULL;
  s->full = 0;
}

/* --- reading GetSettings --- */

/* wireguard.peers (aa{sv}): the first endpoint; a /0 among allowed-ips */
static int read_peers(CTUI_WM_NET_SAVED *s, sd_bus_message *msg) {
  int r = sd_bus_message_enter_container(msg, 'v', "aa{sv}");
  if (r >= 0) {
    r = sd_bus_message_enter_container(msg, 'a', "a{sv}");
  }
  while (r >= 0 && (r = sd_bus_message_enter_container(msg, 'a', "{sv}")) > 0) {
    while ((r = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
      const char *key, *type, *v;
      char t;
      if ((r = sd_bus_message_read(msg, "s", &key)) < 0 ||
          (r = sd_bus_message_peek_type(msg, &t, &type)) < 0) {
        return r;
      }
      if (strcmp(key, "endpoint") == 0 && strcmp(type, "s") == 0) {
        r = sd_bus_message_read(msg, "v", "s", &v);
        if (r >= 0 && !s->endpoint) {
          ctui_wm_network_set(&s->endpoint, v);
        }
      } else if (strcmp(key, "allowed-ips") == 0 && strcmp(type, "as") == 0) {
        r = sd_bus_message_enter_container(msg, 'v', "as");
        if (r >= 0) {
          r = sd_bus_message_enter_container(msg, 'a', "s");
        }
        while (r >= 0 && (r = sd_bus_message_read(msg, "s", &v)) > 0) {
          size_t len = strlen(v);
          s->full |= len > 2 && strcmp(v + len - 2, "/0") == 0;
        }
        if (r >= 0 && (r = sd_bus_message_exit_container(msg)) >= 0) {
          r = sd_bus_message_exit_container(msg);
        }
      } else {
        r = sd_bus_message_skip(msg, "v");
      }
      if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
        return r;
      }
    }
    if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
      return r;
    }
  }
  if (r >= 0 && (r = sd_bus_message_exit_container(msg)) >= 0) {
    r = sd_bus_message_exit_container(msg);
  }
  return r < 0 ? r : 1;
}

/* ipv4/ipv6.address-data (aa{sv}): the first address, "addr/prefix"; an
 * IPv4 one wins over IPv6 */
static int read_addresses(CTUI_WM_NET_SAVED *s, int v4, sd_bus_message *msg) {
  int r = sd_bus_message_enter_container(msg, 'v', "aa{sv}");
  if (r >= 0) {
    r = sd_bus_message_enter_container(msg, 'a', "a{sv}");
  }
  int first = 1;
  while (r >= 0 && (r = sd_bus_message_enter_container(msg, 'a', "{sv}")) > 0) {
    char addr[64] = "";
    unsigned prefix = 0;
    while ((r = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
      const char *key, *type, *v;
      char t;
      uint32_t u;
      if ((r = sd_bus_message_read(msg, "s", &key)) < 0 ||
          (r = sd_bus_message_peek_type(msg, &t, &type)) < 0) {
        return r;
      }
      if (strcmp(key, "address") == 0 && strcmp(type, "s") == 0) {
        r = sd_bus_message_read(msg, "v", "s", &v);
        if (r >= 0) {
          snprintf(addr, sizeof addr, "%s", v);
        }
      } else if (strcmp(key, "prefix") == 0 && strcmp(type, "u") == 0) {
        r = sd_bus_message_read(msg, "v", "u", &u);
        prefix = r >= 0 ? u : prefix;
      } else {
        r = sd_bus_message_skip(msg, "v");
      }
      if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
        return r;
      }
    }
    if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
      return r;
    }
    if (first && addr[0] && (v4 || !s->address)) {
      char text[80];
      snprintf(text, sizeof text, "%s/%u", addr, prefix);
      ctui_wm_network_set(&s->address, text);
      first = 0;
    }
  }
  if (r >= 0 && (r = sd_bus_message_exit_container(msg)) >= 0) {
    r = sd_bus_message_exit_container(msg);
  }
  return r < 0 ? r : 1;
}

int ctui_wm_network_wg_setting(CTUI_WM_NET_SAVED *s, const char *group,
                               const char *key, const char *type,
                               sd_bus_message *msg) {
  if (strcmp(group, CTUI_WM_WG_TYPE) == 0 && strcmp(key, "peers") == 0 &&
      strcmp(type, "aa{sv}") == 0) {
    return read_peers(s, msg);
  }
  int v4 = strcmp(group, "ipv4") == 0;
  if ((v4 || strcmp(group, "ipv6") == 0) && strcmp(key, "address-data") == 0 &&
      strcmp(type, "aa{sv}") == 0) {
    return read_addresses(s, v4, msg);
  }
  return 0;
}

void ctui_wm_network_wg_refused(CTUI_WM_NETWORK *n, const char *what,
                                const sd_bus_error *e) {
  set_message(n, "%s: %s", what, e->message ? e->message : e->name);
  ctui_wm_network_changed(n);
}

/* --- the tunnels --- */

/* NM_SETTINGS_CONNECTION_FLAG_NM_GENERATED | _EXTERNAL */
#define CTUI_WM_WG_NOT_OURS (0x2u | 0x8u)

/* one of the user's tunnels: a WireGuard connection that isn't NM's
 * wrapper of a device another program runs -- Mullvad's wg0-mullvad shows
 * up as one, and taking it down through NM breaks Mullvad's tunnel */
static int is_tunnel(const CTUI_WM_NET_SAVED *s) {
  return s->loaded && !(s->flags & CTUI_WM_WG_NOT_OURS) &&
         strcmp(str(s->type), CTUI_WM_WG_TYPE) == 0;
}

/* the tunnel key names: its uuid, else its name */
static CTUI_WM_NET_SAVED *tunnel(CTUI_WM_NETWORK *n, const char *key) {
  for (int pass = 0; key && key[0] && pass < 2; pass++) {
    for (int i = 0; i < n->saved_count; i++) {
      CTUI_WM_NET_SAVED *s = &n->saved[i];
      if (is_tunnel(s) && strcmp(str(pass ? s->id : s->uuid), key) == 0) {
        return s;
      }
    }
  }
  return NULL;
}

/* the active connection running s that isn't gone yet, or NULL */
static const CTUI_WM_NET_ACTIVE *running(const CTUI_WM_NETWORK *n,
                                         const CTUI_WM_NET_SAVED *s) {
  for (int i = 0; i < n->active_count; i++) {
    const CTUI_WM_NET_ACTIVE *a = &n->actives[i];
    if (a->settings && strcmp(a->settings, s->path) == 0 && a->state >= 1 &&
        a->state <= 3) {
      return a;
    }
  }
  return NULL;
}

static int by_name(const void *pa, const void *pb) {
  const CTUI_WM_NET_SAVED *a = *(const CTUI_WM_NET_SAVED *const *)pa;
  const CTUI_WM_NET_SAVED *b = *(const CTUI_WM_NET_SAVED *const *)pb;
  int c = strcmp(str(a->id), str(b->id));
  return c ? c : strcmp(str(a->uuid), str(b->uuid));
}

void ctui_wm_network_wireguard_json(const CTUI_WM_NETWORK *n, CTUI_BUF *out) {
  const CTUI_WM_NET_SAVED *t[CTUI_WM_WG_MAX] = {0};
  int count = 0;
  for (int i = 0; i < n->saved_count && count < CTUI_WM_WG_MAX; i++) {
    if (is_tunnel(&n->saved[i])) {
      t[count++] = &n->saved[i];
    }
  }
  qsort(t, (size_t)count, sizeof *t, by_name);
  ctui_buf_printf(out, "{\"loaded\":%s,\"tunnels\":[",
                  n->loaded ? "true" : "false");
  for (int i = 0; i < count; i++) {
    const CTUI_WM_NET_ACTIVE *a = running(n, t[i]);
    static const char *const states[] = {"", "connecting", "connected",
                                         "disconnecting"};
    ctui_buf_add(out, i ? ",{\"name\":" : "{\"name\":", i ? 9 : 8);
    ctui_json_quote(out, str(t[i]->id));
    ctui_buf_add(out, ",\"uuid\":", 8);
    ctui_json_quote(out, str(t[i]->uuid));
    ctui_buf_printf(
        out, ",\"state\":\"%s\",\"endpoint\":", states[a ? a->state : 0]);
    ctui_json_quote(out, str(t[i]->endpoint));
    ctui_buf_add(out, ",\"address\":", 11);
    ctui_json_quote(out, str(t[i]->address));
    ctui_buf_printf(out, ",\"full\":%s}", t[i]->full ? "true" : "false");
  }
  ctui_buf_add(out, "],\"message\":", 12);
  ctui_json_quote(out, str(n->wg_message));
  ctui_buf_add(out, "}", 1);
}

/* a name NM and the popup can carry: 1-64 bytes, no control characters */
static int name_ok(const char *name) {
  size_t len = strlen(name);
  if (!len || len > CTUI_WM_WG_NAME_MAX) {
    return 0;
  }
  for (const char *p = name; *p; p++) {
    if ((unsigned char)*p < 0x20 || *p == 0x7f) {
      return 0;
    }
  }
  return 1;
}

static int import(CTUI_WM_NETWORK *n, const char *name, const char *conf,
                  size_t len, const char *user) {
  if (!name_ok(name)) {
    set_message(n, "%s%s", "a tunnel needs a name (up to 64 characters)", "");
    return -1;
  }
  CTUI_WM_WG_CONF c = {0};
  char err[200];
  if (!conf || ctui_wm_wgconf_parse(conf, len, &c, err, sizeof err) < 0) {
    set_message(n, "%s: %s", name, conf ? err : "no .conf");
    ctui_wm_wgconf_free(&c);
    return -1;
  }
  CTUI_WM_NET_SAVED *s = tunnel(n, name);
  /* the same name again: that tunnel's settings replaced, its uuid kept */
  if (s && strcmp(str(s->id), name) != 0) {
    s = NULL;
  }
  char uuid[37];
  if (s && s->uuid && strlen(s->uuid) < sizeof uuid) {
    snprintf(uuid, sizeof uuid, "%s", s->uuid);
  } else {
    ctui_wm_wgconf_uuid(uuid);
  }
  sd_bus_message *m =
      s ? ctui_wm_network_method(n, s->path, CTUI_WM_NM_SAVED, "Update2")
        : ctui_wm_network_method(n, CTUI_WM_NM_SETTINGS,
                                 CTUI_WM_NM_NAME ".Settings", "AddConnection2");
  if (!m) {
    ctui_wm_wgconf_free(&c);
    return -1;
  }
  int r = ctui_wm_wgconf_append(m, &c, name, uuid, user);
  /* flags: 0x1 to disk; no arguments */
  if (r >= 0) {
    r = sd_bus_message_append(m, "ua{sv}", (uint32_t)1, 0);
  }
  if (c.skipped[0]) {
    set_message(n, "%s: not run (wg-quick only): %s", name, c.skipped);
  }
  ctui_wm_wgconf_free(&c);
  char what[160];
  snprintf(what, sizeof what, "%s %.100s", s ? "update" : "import", name);
  return ctui_wm_network_send(n, m, r, what, 1);
}

int ctui_wm_network_wireguard(CTUI_WM_NETWORK *n, const char *action,
                              const char *key, const char *conf, size_t len,
                              const char *user) {
  if (!n->bus || !n->owner || !n->loaded) {
    return -1;
  }
  free(n->wg_message);
  n->wg_message = NULL;
  int r = -1;
  if (strcmp(action, "wg-import") == 0) {
    r = import(n, str(key), conf, len, str(user));
    ctui_wm_network_changed(n);
    return r;
  }
  CTUI_WM_NET_SAVED *s = tunnel(n, key);
  const CTUI_WM_NET_ACTIVE *a = s ? running(n, s) : NULL;
  char what[160];
  snprintf(what, sizeof what, "%s %.100s", action + 3, s ? str(s->id) : "");
  sd_bus_message *m = NULL;
  if (!s) {
    set_message(n, "no tunnel %s%s", str(key), "");
  } else if (strcmp(action, "wg-up") == 0) {
    m = ctui_wm_network_method(n, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                               "ActivateConnection");
    r = m ? sd_bus_message_append(m, "ooo", s->path, "/", "/") : -1;
  } else if (strcmp(action, "wg-down") == 0 && a) {
    m = ctui_wm_network_method(n, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                               "DeactivateConnection");
    r = m ? sd_bus_message_append(m, "o", a->path) : -1;
  } else if (strcmp(action, "wg-delete") == 0) {
    m = ctui_wm_network_method(n, s->path, CTUI_WM_NM_SAVED, "Delete");
    r = 0;
  }
  r = m ? ctui_wm_network_send(n, m, r, what, 1) : -1;
  ctui_wm_network_changed(n);
  return r;
}
