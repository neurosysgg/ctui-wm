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

static const char *str(const char *text) { return text ? text : ""; }

static void set_message(CTUI_WM_NETWORK *network, const char *fmt,
                        const char *a, const char *b) {
  char text[320];
  snprintf(text, sizeof text, fmt, a, b);
  ctui_wm_network_set(&network->wg_message, text);
}

void ctui_wm_network_wg_reset(CTUI_WM_NET_SAVED *saved) {
  free(saved->endpoint);
  free(saved->address);
  saved->endpoint = saved->address = NULL;
  saved->full = 0;
}

/* --- reading GetSettings --- */

/* wireguard.peers (aa{sv}): the first endpoint; a /0 among allowed-ips */
static int read_peers(CTUI_WM_NET_SAVED *saved, sd_bus_message *msg) {
  int rc = sd_bus_message_enter_container(msg, 'v', "aa{sv}");
  if (rc >= 0) {
    rc = sd_bus_message_enter_container(msg, 'a', "a{sv}");
  }

  while (rc >= 0 &&
         (rc = sd_bus_message_enter_container(msg, 'a', "{sv}")) > 0) {
    while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
      const char *key;
      const char *type;
      const char *value;
      char type_at;

      if ((rc = sd_bus_message_read(msg, "s", &key)) < 0 ||
          (rc = sd_bus_message_peek_type(msg, &type_at, &type)) < 0) {
        return rc;
      }

      if (strcmp(key, "endpoint") == 0 && strcmp(type, "s") == 0) {
        rc = sd_bus_message_read(msg, "v", "s", &value);
        if (rc >= 0 && !saved->endpoint) {
          ctui_wm_network_set(&saved->endpoint, value);
        }
      }

      else if (strcmp(key, "allowed-ips") == 0 && strcmp(type, "as") == 0) {
        rc = sd_bus_message_enter_container(msg, 'v', "as");
        if (rc >= 0) {
          rc = sd_bus_message_enter_container(msg, 'a', "s");
        }

        while (rc >= 0 && (rc = sd_bus_message_read(msg, "s", &value)) > 0) {
          size_t len = strlen(value);
          saved->full |= len > 2 && strcmp(value + len - 2, "/0") == 0;
        }

        if (rc >= 0 && (rc = sd_bus_message_exit_container(msg)) >= 0) {
          rc = sd_bus_message_exit_container(msg);
        }
      }

      else {
        rc = sd_bus_message_skip(msg, "v");
      }

      if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
        return rc;
      }
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }
  }

  if (rc >= 0 && (rc = sd_bus_message_exit_container(msg)) >= 0) {
    rc = sd_bus_message_exit_container(msg);
  }

  return rc < 0 ? rc : 1;
}

/* ipv4/ipv6.address-data (aa{sv}): the first address, "addr/prefix"; an
 * IPv4 one wins over IPv6 */
static int read_addresses(CTUI_WM_NET_SAVED *saved, int is_v4,
                          sd_bus_message *msg) {
  int rc = sd_bus_message_enter_container(msg, 'v', "aa{sv}");
  if (rc >= 0) {
    rc = sd_bus_message_enter_container(msg, 'a', "a{sv}");
  }

  int first = 1;
  while (rc >= 0 &&
         (rc = sd_bus_message_enter_container(msg, 'a', "{sv}")) > 0) {
    char addr[64] = "";
    unsigned prefix = 0;

    while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
      const char *key;
      const char *type;
      const char *value;
      char type_at;
      uint32_t addr_bits;

      if ((rc = sd_bus_message_read(msg, "s", &key)) < 0 ||
          (rc = sd_bus_message_peek_type(msg, &type_at, &type)) < 0) {
        return rc;
      }

      if (strcmp(key, "address") == 0 && strcmp(type, "s") == 0) {
        rc = sd_bus_message_read(msg, "v", "s", &value);
        if (rc >= 0) {
          snprintf(addr, sizeof addr, "%s", value);
        }
      }

      else if (strcmp(key, "prefix") == 0 && strcmp(type, "u") == 0) {
        rc = sd_bus_message_read(msg, "v", "u", &addr_bits);
        prefix = rc >= 0 ? addr_bits : prefix;
      }

      else {
        rc = sd_bus_message_skip(msg, "v");
      }

      if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
        return rc;
      }
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }

    if (first && addr[0] && (is_v4 || !saved->address)) {
      char text[80];
      snprintf(text, sizeof text, "%s/%u", addr, prefix);
      ctui_wm_network_set(&saved->address, text);
      first = 0;
    }
  }

  if (rc >= 0 && (rc = sd_bus_message_exit_container(msg)) >= 0) {
    rc = sd_bus_message_exit_container(msg);
  }

  return rc < 0 ? rc : 1;
}

int ctui_wm_network_wg_setting(CTUI_WM_NET_SAVED *saved, const char *group,
                               const char *key, const char *type,
                               sd_bus_message *msg) {
  if (strcmp(group, CTUI_WM_WG_TYPE) == 0 && strcmp(key, "peers") == 0 &&
      strcmp(type, "aa{sv}") == 0) {
    return read_peers(saved, msg);
  }

  int is_v4 = strcmp(group, "ipv4") == 0;
  if ((is_v4 || strcmp(group, "ipv6") == 0) &&
      strcmp(key, "address-data") == 0 && strcmp(type, "aa{sv}") == 0) {
    return read_addresses(saved, is_v4, msg);
  }

  return 0;
}

void ctui_wm_network_wg_refused(CTUI_WM_NETWORK *network, const char *what,
                                const sd_bus_error *err) {
  set_message(network, "%s: %s", what, err->message ? err->message : err->name);
  ctui_wm_network_changed(network);
}

/* --- the tunnels --- */

/* NM_SETTINGS_CONNECTION_FLAG_NM_GENERATED | _EXTERNAL */
#define CTUI_WM_WG_NOT_OURS (0x2u | 0x8u)

/* one of the user's tunnels: a WireGuard connection that isn't NM's
 * wrapper of a device another program runs -- Mullvad's wg0-mullvad shows
 * up as one, and taking it down through NM breaks Mullvad's tunnel */
static int is_tunnel(const CTUI_WM_NET_SAVED *saved) {
  return saved->loaded && !(saved->flags & CTUI_WM_WG_NOT_OURS) &&
         strcmp(str(saved->type), CTUI_WM_WG_TYPE) == 0;
}

/* the tunnel key names: its uuid, else its name */
static CTUI_WM_NET_SAVED *tunnel(CTUI_WM_NETWORK *network, const char *key) {
  for (int pass = 0; key && key[0] && pass < 2; pass++) {
    for (int i = 0; i < network->saved_count; i++) {
      CTUI_WM_NET_SAVED *net_saved = &network->saved[i];
      if (is_tunnel(net_saved) &&
          strcmp(str(pass ? net_saved->id : net_saved->uuid), key) == 0) {
        return net_saved;
      }
    }
  }

  return NULL;
}

/* the active connection running `saved` that isn't gone yet, or NULL */
static const CTUI_WM_NET_ACTIVE *running(const CTUI_WM_NETWORK *network,
                                         const CTUI_WM_NET_SAVED *saved) {
  for (int i = 0; i < network->active_count; i++) {
    const CTUI_WM_NET_ACTIVE *active = &network->actives[i];
    if (active->settings && strcmp(active->settings, saved->path) == 0 &&
        active->state >= 1 && active->state <= 3) {
      return active;
    }
  }

  return NULL;
}

static int by_name(const void *pa, const void *pb) {
  const CTUI_WM_NET_SAVED *a = *(const CTUI_WM_NET_SAVED *const *)pa;
  const CTUI_WM_NET_SAVED *b = *(const CTUI_WM_NET_SAVED *const *)pb;
  int order = strcmp(str(a->id), str(b->id));

  return order ? order : strcmp(str(a->uuid), str(b->uuid));
}

void ctui_wm_network_wireguard_json(const CTUI_WM_NETWORK *network,
                                    CTUI_BUF *out) {
  const CTUI_WM_NET_SAVED *tunnels[CTUI_WM_WG_MAX] = {0};
  int count = 0;

  for (int i = 0; i < network->saved_count && count < CTUI_WM_WG_MAX; i++) {
    if (is_tunnel(&network->saved[i])) {
      tunnels[count++] = &network->saved[i];
    }
  }

  qsort(tunnels, (size_t)count, sizeof *tunnels, by_name);
  ctui_buf_printf(out, "{\"loaded\":%s,\"tunnels\":[",
                  network->loaded ? "true" : "false");

  for (int i = 0; i < count; i++) {
    const CTUI_WM_NET_ACTIVE *active = running(network, tunnels[i]);
    static const char *const states[] = {"", "connecting", "connected",
                                         "disconnecting"};

    ctui_buf_add(out, i ? ",{\"name\":" : "{\"name\":", i ? 9 : 8);
    ctui_json_quote(out, str(tunnels[i]->id));
    ctui_buf_add(out, ",\"uuid\":", 8);
    ctui_json_quote(out, str(tunnels[i]->uuid));
    ctui_buf_printf(out, ",\"state\":\"%s\",\"endpoint\":",
                    states[active ? active->state : 0]);
    ctui_json_quote(out, str(tunnels[i]->endpoint));
    ctui_buf_add(out, ",\"address\":", 11);
    ctui_json_quote(out, str(tunnels[i]->address));
    ctui_buf_printf(out, ",\"full\":%s}", tunnels[i]->full ? "true" : "false");
  }

  ctui_buf_add(out, "],\"message\":", 12);
  ctui_json_quote(out, str(network->wg_message));
  ctui_buf_add(out, "}", 1);
}

/* a name NM and the popup can carry: 1-64 bytes, no control characters */
static int name_ok(const char *name) {
  size_t len = strlen(name);
  if (!len || len > CTUI_WM_WG_NAME_MAX) {
    return 0;
  }

  for (const char *cur = name; *cur; cur++) {
    if ((unsigned char)*cur < 0x20 || *cur == 0x7f) {
      return 0;
    }
  }

  return 1;
}

static int import(CTUI_WM_NETWORK *network, const char *name, const char *conf,
                  size_t len, const char *user) {
  if (!name_ok(name)) {
    set_message(network, "%s%s", "a tunnel needs a name (up to 64 characters)",
                "");
    return -1;
  }

  CTUI_WM_WG_CONF wg_conf = {0};
  char err[200];

  if (!conf || ctui_wm_wgconf_parse(conf, len, &wg_conf, err, sizeof err) < 0) {
    set_message(network, "%s: %s", name, conf ? err : "no .conf");
    ctui_wm_wgconf_free(&wg_conf);
    return -1;
  }

  CTUI_WM_NET_SAVED *saved = tunnel(network, name);
  /* the same name again: that tunnel's settings replaced, its uuid kept */
  if (saved && strcmp(str(saved->id), name) != 0) {
    saved = NULL;
  }

  char uuid[37];
  if (saved && saved->uuid && strlen(saved->uuid) < sizeof uuid) {
    snprintf(uuid, sizeof uuid, "%s", saved->uuid);
  }

  else {
    ctui_wm_wgconf_uuid(uuid);
  }

  sd_bus_message *msg =
      saved ? ctui_wm_network_method(network, saved->path, CTUI_WM_NM_SAVED,
                                     "Update2")
            : ctui_wm_network_method(network, CTUI_WM_NM_SETTINGS,
                                     CTUI_WM_NM_NAME ".Settings",
                                     "AddConnection2");
  if (!msg) {
    ctui_wm_wgconf_free(&wg_conf);
    return -1;
  }

  int rc = ctui_wm_wgconf_append(msg, &wg_conf, name, uuid, user);
  /* flags: 0x1 to disk; no arguments */
  if (rc >= 0) {
    rc = sd_bus_message_append(msg, "ua{sv}", (uint32_t)1, 0);
  }

  if (wg_conf.skipped[0]) {
    set_message(network, "%s: not run (wg-quick only): %s", name,
                wg_conf.skipped);
  }

  ctui_wm_wgconf_free(&wg_conf);
  char what[160];

  snprintf(what, sizeof what, "%s %.100s", saved ? "update" : "import", name);
  return ctui_wm_network_send(network, msg, rc, what, 1);
}

int ctui_wm_network_wireguard(CTUI_WM_NETWORK *network, const char *action,
                              const char *key, const char *conf, size_t len,
                              const char *user) {
  if (!network->bus || !network->owner || !network->loaded) {
    return -1;
  }

  free(network->wg_message);
  network->wg_message = NULL;
  int result = -1;

  if (strcmp(action, "wg-import") == 0) {
    result = import(network, str(key), conf, len, str(user));
    ctui_wm_network_changed(network);
    return result;
  }

  CTUI_WM_NET_SAVED *saved = tunnel(network, key);
  const CTUI_WM_NET_ACTIVE *active = saved ? running(network, saved) : NULL;
  char what[160];
  snprintf(what, sizeof what, "%s %.100s", action + 3,
           saved ? str(saved->id) : "");
  sd_bus_message *msg = NULL;

  if (!saved) {
    set_message(network, "no tunnel %s%s", str(key), "");
  }

  else if (strcmp(action, "wg-up") == 0) {
    msg = ctui_wm_network_method(network, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                                 "ActivateConnection");
    result =
        msg ? sd_bus_message_append(msg, "ooo", saved->path, "/", "/") : -1;
  }

  else if (strcmp(action, "wg-down") == 0 && active) {
    msg = ctui_wm_network_method(network, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                                 "DeactivateConnection");
    result = msg ? sd_bus_message_append(msg, "o", active->path) : -1;
  }

  else if (strcmp(action, "wg-delete") == 0) {
    msg = ctui_wm_network_method(network, saved->path, CTUI_WM_NM_SAVED,
                                 "Delete");
    result = 0;
  }

  result = msg ? ctui_wm_network_send(network, msg, result, what, 1) : -1;
  ctui_wm_network_changed(network);
  return result;
}
