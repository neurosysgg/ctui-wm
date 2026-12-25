/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/network.h"
#include "services/network_internal.h"

#include "json/json.h"

#include "ctui.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CTUI_WM_NM_ROOT "/org/freedesktop" /* its ObjectManager */
#define CTUI_WM_NM_DEVICE CTUI_WM_NM_NAME ".Device"
#define CTUI_WM_NM_WIRELESS CTUI_WM_NM_NAME ".Device.Wireless"
#define CTUI_WM_NM_AP CTUI_WM_NM_NAME ".AccessPoint"
#define CTUI_WM_NM_ACTIVE CTUI_WM_NM_NAME ".Connection.Active"
#define CTUI_WM_NM_WIFI_TYPE "802-11-wireless"

/* the most networks the JSON lists */
#define CTUI_WM_NET_MAX_NETWORKS 48

/* --- the store --- */

void ctui_wm_network_init(CTUI_WM_NETWORK *network) {
  *network = (CTUI_WM_NETWORK){0};
}

void ctui_wm_network_set(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static const char *str(const char *text) { return text ? text : ""; }

char *ctui_wm_network_ssid(const unsigned char *bytes, size_t len) {
  /* NUL-terminated, so decoding a sequence cut off at the end stops */
  char *raw = malloc(len + 1);
  memcpy(raw, bytes, len);
  raw[len] = '\0';
  char *text = malloc(4 * len + 1);
  char *out = text;

  for (size_t i = 0; i < len;) {
    uint32_t codepoint;
    int count = ctui_utf8_decode(raw + i, &codepoint);
    int bad = count == 1 && (unsigned char)raw[i] >= 0x80;

    if (codepoint == '\\') {
      out += sprintf(out, "\\\\");
    }

    else if (bad || codepoint < 0x20 ||
             (codepoint >= 0x7f && codepoint < 0xa0)) {
      out += sprintf(out, "\\x%02x", (unsigned char)raw[i]);
      count = 1;
    }

    else {
      memcpy(out, raw + i, (size_t)count);
      out += count;
    }

    i += (size_t)count;
  }

  *out = '\0';
  free(raw);
  return text;
}

static void changed(CTUI_WM_NETWORK *network) {
  if (network->changed) {
    network->changed(network, network->userdata);
  }
}

void ctui_wm_network_changed(CTUI_WM_NETWORK *network) { changed(network); }

/* every store struct starts with its path: one find/add/remove for all */
static void *find(void *arr, int count, size_t size, const char *path) {
  for (int i = 0; path && i < count; i++) {
    char **item_at = (char **)((char *)arr + (size_t)i * size);
    if (strcmp(*item_at, path) == 0) {
      return item_at;
    }
  }

  return NULL;
}

static void *find_or_add(void **arr, int *count, size_t size,
                         const char *path) {
  void *item_at = find(*arr, *count, size, path);
  if (item_at) {
    return item_at;
  }

  *arr = realloc(*arr, (size_t)(*count + 1) * size);
  item_at = (char *)*arr + (size_t)*count * size;
  memset(item_at, 0, size);
  *(char **)item_at = strdup(path);
  (*count)++;

  return item_at;
}

static void remove_at(void *arr, int *count, size_t size, void *item_at) {
  size_t at = (size_t)((char *)item_at - (char *)arr) / size;
  memmove(item_at, (char *)item_at + size, ((size_t)*count - at - 1) * size);
  (*count)--;
}

static void free_aps_list(CTUI_WM_NET_DEVICE *device) {
  for (int i = 0; i < device->ap_count; i++) {
    free(device->aps[i]);
  }

  free(device->aps);
  device->aps = NULL;
  device->ap_count = 0;
}

static void device_free(CTUI_WM_NET_DEVICE *device) {
  free(device->path);
  free(device->iface);
  free(device->active);
  free(device->ap);
  free_aps_list(device);
}

static void ap_free(CTUI_WM_NET_AP *ap) {
  free(ap->path);
  free(ap->ssid);
}

static void active_free(CTUI_WM_NET_ACTIVE *active) {
  free(active->path);
  free(active->id);
  free(active->type);
  free(active->settings);
}

static void saved_free(CTUI_WM_NET_SAVED *saved) {
  free(saved->path);
  free(saved->id);
  free(saved->type);
  free(saved->ssid);
  free(saved->uuid);
  free(saved->endpoint);
  free(saved->address);
}

CTUI_WM_NET_DEVICE *ctui_wm_network_device(CTUI_WM_NETWORK *network,
                                           const char *path) {
  return find_or_add((void **)&network->devices, &network->device_count,
                     sizeof *network->devices, path);
}

CTUI_WM_NET_AP *ctui_wm_network_ap(CTUI_WM_NETWORK *network, const char *path) {
  return find_or_add((void **)&network->aps, &network->ap_count,
                     sizeof *network->aps, path);
}

CTUI_WM_NET_ACTIVE *ctui_wm_network_active(CTUI_WM_NETWORK *network,
                                           const char *path) {
  return find_or_add((void **)&network->actives, &network->active_count,
                     sizeof *network->actives, path);
}

CTUI_WM_NET_SAVED *ctui_wm_network_saved(CTUI_WM_NETWORK *network,
                                         const char *path) {
  return find_or_add((void **)&network->saved, &network->saved_count,
                     sizeof *network->saved, path);
}

void ctui_wm_network_clear(CTUI_WM_NETWORK *network) {
  for (int i = 0; i < network->device_count; i++) {
    device_free(&network->devices[i]);
  }

  for (int i = 0; i < network->ap_count; i++) {
    ap_free(&network->aps[i]);
  }

  for (int i = 0; i < network->active_count; i++) {
    active_free(&network->actives[i]);
  }

  for (int i = 0; i < network->saved_count; i++) {
    saved_free(&network->saved[i]);
  }

  free(network->devices);
  free(network->aps);
  free(network->actives);
  free(network->saved);
  free(network->primary);
  network->devices = NULL;
  network->aps = NULL;
  network->actives = NULL;
  network->saved = NULL;
  network->primary = NULL;
  network->device_count = network->ap_count = network->active_count =
      network->saved_count = 0;
  network->loaded = 0;
  network->state = network->connectivity = 0;
  network->wifi_enabled = network->wifi_hardware = network->networking = 0;
}

/* --- the JSON --- */

static const CTUI_WM_NET_SAVED *saved_of(const CTUI_WM_NETWORK *network,
                                         const char *path) {
  return find(network->saved, network->saved_count, sizeof *network->saved,
              path);
}

static const CTUI_WM_NET_ACTIVE *active_of(const CTUI_WM_NETWORK *network,
                                           const char *path) {
  return find(network->actives, network->active_count, sizeof *network->actives,
              path);
}

static const CTUI_WM_NET_AP *ap_of(const CTUI_WM_NETWORK *network,
                                   const char *path) {
  return find(network->aps, network->ap_count, sizeof *network->aps, path);
}

static const char *state_name(unsigned state) {
  if (state >= 50) {
    return "connected";
  }

  if (state >= 40) {
    return "connecting";
  }

  if (state >= 20) {
    return "disconnected";
  }

  return state == 10 ? "asleep" : "unknown";
}

static const char *connectivity_name(unsigned connectivity) {
  static const char *const names[] = {"unknown", "none", "portal", "limited",
                                      "full"};
  return connectivity < 5 ? names[connectivity] : "unknown";
}

static const char *device_state_name(unsigned state) {
  if (state == CTUI_WM_NM_DEVICE_ACTIVATED) {
    return "connected";
  }

  if (state >= CTUI_WM_NM_DEVICE_PREPARE &&
      state < CTUI_WM_NM_DEVICE_ACTIVATED) {
    return "connecting";
  }

  if (state == CTUI_WM_NM_DEVICE_DEACTIVATING) {
    return "deactivating";
  }

  return state <= CTUI_WM_NM_DEVICE_UNAVAILABLE ? "unavailable"
                                                : "disconnected";
}

/* "wifi", "ethernet", "vpn", ... for a connection type */
static const char *type_name(const char *type) {
  if (strcmp(type, CTUI_WM_NM_WIFI_TYPE) == 0) {
    return "wifi";
  }

  if (strcmp(type, "802-3-ethernet") == 0) {
    return "ethernet";
  }

  if (strcmp(type, "wireguard") == 0) {
    return "vpn";
  }

  return type;
}

static int is_wifi(const CTUI_WM_NET_DEVICE *device) {
  return device->managed && device->type == CTUI_WM_NM_DEVICE_WIFI;
}

/* the SSID a Wi-Fi device is on or connecting to (NULL: none): its saved
 * connection's, else its access point's */
static const char *device_ssid(const CTUI_WM_NETWORK *network,
                               const CTUI_WM_NET_DEVICE *device) {
  if (device->state < CTUI_WM_NM_DEVICE_PREPARE ||
      device->state > CTUI_WM_NM_DEVICE_ACTIVATED) {
    return NULL;
  }

  const CTUI_WM_NET_ACTIVE *net_active = active_of(network, device->active);
  const CTUI_WM_NET_SAVED *saved =
      net_active ? saved_of(network, net_active->settings) : NULL;

  if (saved && saved->ssid && saved->ssid[0]) {
    return saved->ssid;
  }

  const CTUI_WM_NET_AP *ap = ap_of(network, device->ap);
  return ap && ap->ssid[0] ? ap->ssid : NULL;
}

typedef struct {
  const char *ssid;
  int strength, secure, known;
  const char *state;
} NETWORK;

static int known_ssid(const CTUI_WM_NETWORK *network, const char *ssid) {
  for (int i = 0; i < network->saved_count; i++) {
    const CTUI_WM_NET_SAVED *net_saved = &network->saved[i];
    if (net_saved->ssid &&
        strcmp(str(net_saved->type), CTUI_WM_NM_WIFI_TYPE) == 0 &&
        strcmp(net_saved->ssid, ssid) == 0) {
      return 1;
    }
  }

  return 0;
}

static int state_rank(const char *state) { return state[0] ? 1 : 0; }

static int network_cmp(const void *pa, const void *pb) {
  const NETWORK *a = pa;
  const NETWORK *b = pb;

  if (state_rank(a->state) != state_rank(b->state)) {
    return state_rank(b->state) - state_rank(a->state);
  }

  if (a->known != b->known) {
    return b->known - a->known;
  }

  if (a->strength != b->strength) {
    return b->strength - a->strength;
  }

  return strcmp(a->ssid, b->ssid);
}

/* one entry per SSID the Wi-Fi devices see, sorted; returns the count */
static int collect(const CTUI_WM_NETWORK *network, NETWORK *out, int cap) {
  int count = 0;
  for (int i = 0; i < network->device_count; i++) {
    const CTUI_WM_NET_DEVICE *device = &network->devices[i];
    if (!is_wifi(device)) {
      continue;
    }

    for (int k = 0; k < device->ap_count; k++) {
      const CTUI_WM_NET_AP *ap = ap_of(network, device->aps[k]);
      if (!ap || !ap->ssid || !ap->ssid[0]) {
        continue;
      }

      int j = 0;
      while (j < count && strcmp(out[j].ssid, ap->ssid) != 0) {
        j++;
      }

      if (j == count) {
        if (count == cap) {
          continue;
        }

        out[count++] = (NETWORK){.ssid = ap->ssid,
                                 .strength = -1,
                                 .known = known_ssid(network, ap->ssid),
                                 .state = ""};
      }

      if (ap->strength > out[j].strength) {
        out[j].strength = ap->strength;
      }

      out[j].secure |= ap->secure;
    }
  }

  /* the ones being used; a hidden network's isn't in the scan */
  for (int i = 0; i < network->device_count; i++) {
    const CTUI_WM_NET_DEVICE *net_device = &network->devices[i];
    const char *ssid =
        is_wifi(net_device) ? device_ssid(network, net_device) : NULL;

    if (!ssid) {
      continue;
    }

    int j = 0;
    while (j < count && strcmp(out[j].ssid, ssid) != 0) {
      j++;
    }

    if (j == count) {
      if (count == cap) {
        continue;
      }

      const CTUI_WM_NET_AP *ap = ap_of(network, net_device->ap);
      out[count++] = (NETWORK){.ssid = ssid,
                               .strength = ap ? ap->strength : 0,
                               .secure = ap && ap->secure,
                               .known = known_ssid(network, ssid)};
    }

    out[j].state = net_device->state == CTUI_WM_NM_DEVICE_ACTIVATED
                       ? "active"
                       : "connecting";
    /* the access point in use, not the SSID's strongest */
    const CTUI_WM_NET_AP *ap = ap_of(network, net_device->ap);

    if (ap && strcmp(ap->ssid, ssid) == 0) {
      out[j].strength = ap->strength;
    }
  }

  qsort(out, (size_t)count, sizeof *out, network_cmp);
  return count;
}

void ctui_wm_network_json(const CTUI_WM_NETWORK *network, CTUI_BUF *out) {
  int wifi_device = 0;
  for (int i = 0; i < network->device_count; i++) {
    wifi_device |= is_wifi(&network->devices[i]);
  }

  ctui_buf_printf(out,
                  "{\"network\":{\"loaded\":%s,\"state\":\"%s\","
                  "\"connectivity\":\"%s\",\"wifi\":{\"enabled\":%s,"
                  "\"hardware\":%s,\"device\":%s},\"primary\":",
                  network->loaded ? "true" : "false",
                  state_name(network->state),
                  connectivity_name(network->connectivity),
                  network->wifi_enabled ? "true" : "false",
                  network->wifi_hardware ? "true" : "false",
                  wifi_device ? "true" : "false");

  const CTUI_WM_NET_ACTIVE *primary = active_of(network, network->primary);
  if (primary) {
    int strength = -1;
    for (int i = 0; i < network->device_count; i++) {
      const CTUI_WM_NET_DEVICE *device = &network->devices[i];
      const CTUI_WM_NET_AP *ap = ap_of(network, device->ap);

      if (ap && device->type == CTUI_WM_NM_DEVICE_WIFI &&
          strcmp(str(device->active), primary->path) == 0) {
        strength = ap->strength;
      }
    }

    ctui_buf_add(out, "{\"name\":", 8);
    ctui_json_quote(out, str(primary->id));
    ctui_buf_add(out, ",\"type\":", 8);
    ctui_json_quote(out, type_name(str(primary->type)));
    ctui_buf_printf(out, ",\"strength\":%d}", strength);
  }

  else {
    ctui_buf_add(out, "null", 4);
  }

  ctui_buf_add(out, ",\"wired\":[", 10);
  int first = 1;

  for (int i = 0; i < network->device_count; i++) {
    const CTUI_WM_NET_DEVICE *net_device = &network->devices[i];
    if (!net_device->managed ||
        net_device->type != CTUI_WM_NM_DEVICE_ETHERNET) {
      continue;
    }

    const CTUI_WM_NET_ACTIVE *net_active =
        active_of(network, net_device->active);
    ctui_buf_add(out,
                 first ? "{\"device\":" : ",{\"device\":", first ? 10 : 11);
    first = 0;
    ctui_json_quote(out, str(net_device->iface));
    ctui_buf_printf(out, ",\"state\":\"%s\",\"connection\":",
                    device_state_name(net_device->state));
    ctui_json_quote(out, net_active ? str(net_active->id) : "");
    ctui_buf_add(out, "}", 1);
  }

  ctui_buf_add(out, "],\"networks\":[", 14);
  NETWORK nets[CTUI_WM_NET_MAX_NETWORKS] = {0};
  int count = collect(network, nets, CTUI_WM_NET_MAX_NETWORKS);

  for (int i = 0; i < count; i++) {
    ctui_buf_add(out, i ? ",{\"ssid\":" : "{\"ssid\":", i ? 9 : 8);
    ctui_json_quote(out, nets[i].ssid);
    ctui_buf_printf(out,
                    ",\"strength\":%d,\"secure\":%s,\"known\":%s,"
                    "\"state\":\"%s\"}",
                    nets[i].strength, nets[i].secure ? "true" : "false",
                    nets[i].known ? "true" : "false", nets[i].state);
  }

  ctui_buf_add(out, "]}}", 3);
}

/* --- reading properties --- */

/* reads a variant of the given type into a string field; 1 if it was */
static int read_string(sd_bus_message *msg, const char *type, char **field) {
  const char *text;
  if (strcmp(type, "s") != 0 && strcmp(type, "o") != 0) {
    return 0;
  }

  int rc = sd_bus_message_read(msg, "v", type, &text);
  if (rc >= 0) {
    ctui_wm_network_set(field, text);
  }

  return rc < 0 ? rc : 1;
}

static int read_uint(sd_bus_message *msg, const char *type, unsigned *out) {
  if (strcmp(type, "u") == 0) {
    uint32_t number;
    int rc = sd_bus_message_read(msg, "v", "u", &number);

    *out = rc >= 0 ? number : *out;
    return rc < 0 ? rc : 1;
  }

  if (strcmp(type, "y") == 0) {
    uint8_t y;
    int result = sd_bus_message_read(msg, "v", "y", &y);

    *out = result >= 0 ? y : *out;
    return result < 0 ? result : 1;
  }

  return 0;
}

static int read_bool(sd_bus_message *msg, const char *type, int *out) {
  if (strcmp(type, "b") != 0) {
    return 0;
  }

  int rc = sd_bus_message_read(msg, "v", "b", out);
  return rc < 0 ? rc : 1;
}

/* an "ay" SSID, inside a variant (in_variant) or bare */
static int read_ssid(sd_bus_message *msg, int in_variant, char **field) {
  int rc = in_variant ? sd_bus_message_enter_container(msg, 'v', "ay") : 0;
  const void *bytes;
  size_t len;

  if (rc >= 0 &&
      (rc = sd_bus_message_read_array(msg, 'y', &bytes, &len)) >= 0) {
    free(*field);
    *field = ctui_wm_network_ssid(bytes, len);
  }

  if (rc >= 0 && in_variant) {
    rc = sd_bus_message_exit_container(msg);
  }

  return rc < 0 ? rc : 1;
}

static int read_paths(sd_bus_message *msg, CTUI_WM_NET_DEVICE *device) {
  free_aps_list(device);
  int rc = sd_bus_message_enter_container(msg, 'v', "ao");

  if (rc >= 0) {
    rc = sd_bus_message_enter_container(msg, 'a', "o");
  }

  const char *path;
  while (rc >= 0 && (rc = sd_bus_message_read(msg, "o", &path)) > 0) {
    device->aps = realloc(device->aps,
                          (size_t)(device->ap_count + 1) * sizeof *device->aps);
    device->aps[device->ap_count++] = strdup(path);
  }

  if (rc >= 0 && (rc = sd_bus_message_exit_container(msg)) >= 0) {
    rc = sd_bus_message_exit_container(msg);
  }

  return rc < 0 ? rc : 1;
}

/* one property of the interface `kind` of obj: 1 read, 0 not ours (the
 * caller skips it), < 0 malformed */
typedef enum {
  KIND_MANAGER,
  KIND_DEVICE,
  KIND_WIRELESS,
  KIND_AP,
  KIND_ACTIVE,
  KIND_SAVED
} KIND;

static int read_prop(CTUI_WM_NETWORK *network, KIND kind, void *obj,
                     const char *key, const char *type, sd_bus_message *msg) {
  if (kind == KIND_MANAGER) {
    if (strcmp(key, "State") == 0) {
      return read_uint(msg, type, &network->state);
    }

    if (strcmp(key, "Connectivity") == 0) {
      return read_uint(msg, type, &network->connectivity);
    }

    if (strcmp(key, "WirelessEnabled") == 0) {
      return read_bool(msg, type, &network->wifi_enabled);
    }

    if (strcmp(key, "WirelessHardwareEnabled") == 0) {
      return read_bool(msg, type, &network->wifi_hardware);
    }

    if (strcmp(key, "NetworkingEnabled") == 0) {
      return read_bool(msg, type, &network->networking);
    }

    if (strcmp(key, "PrimaryConnection") == 0) {
      return read_string(msg, type, &network->primary);
    }
  }

  else if (kind == KIND_DEVICE) {
    CTUI_WM_NET_DEVICE *device = obj;
    if (strcmp(key, "Interface") == 0) {
      return read_string(msg, type, &device->iface);
    }

    if (strcmp(key, "DeviceType") == 0) {
      return read_uint(msg, type, &device->type);
    }

    if (strcmp(key, "State") == 0) {
      return read_uint(msg, type, &device->state);
    }

    if (strcmp(key, "Managed") == 0) {
      return read_bool(msg, type, &device->managed);
    }

    if (strcmp(key, "ActiveConnection") == 0) {
      return read_string(msg, type, &device->active);
    }
  }

  else if (kind == KIND_WIRELESS) {
    CTUI_WM_NET_DEVICE *net_device = obj;
    if (strcmp(key, "ActiveAccessPoint") == 0) {
      return read_string(msg, type, &net_device->ap);
    }

    if (strcmp(key, "AccessPoints") == 0 && strcmp(type, "ao") == 0) {
      return read_paths(msg, net_device);
    }
  }

  else if (kind == KIND_AP) {
    CTUI_WM_NET_AP *net_ap = obj;
    unsigned number = 0;
    int read_ok;

    if (strcmp(key, "Ssid") == 0 && strcmp(type, "ay") == 0) {
      return read_ssid(msg, 1, &net_ap->ssid);
    }

    if (strcmp(key, "Strength") == 0) {
      read_ok = read_uint(msg, type, &number);
      net_ap->strength = read_ok > 0 ? (int)number : net_ap->strength;
      return read_ok;
    }

    /* Flags: 0x1 privacy (WEP); WpaFlags/RsnFlags: any key management */
    if (strcmp(key, "Flags") == 0 || strcmp(key, "WpaFlags") == 0 ||
        strcmp(key, "RsnFlags") == 0) {
      read_ok = read_uint(msg, type, &number);
      if (read_ok > 0 && key[0] == 'F') {
        net_ap->secure = (net_ap->secure & ~1) | (int)(number & 1);
      }

      else if (read_ok > 0) {
        int bit = key[0] == 'W' ? 2 : 4;
        net_ap->secure = number ? net_ap->secure | bit : net_ap->secure & ~bit;
      }

      return read_ok;
    }
  }

  else if (kind == KIND_ACTIVE) {
    CTUI_WM_NET_ACTIVE *net_active = obj;
    if (strcmp(key, "Id") == 0) {
      return read_string(msg, type, &net_active->id);
    }

    if (strcmp(key, "Type") == 0) {
      return read_string(msg, type, &net_active->type);
    }

    if (strcmp(key, "Connection") == 0) {
      return read_string(msg, type, &net_active->settings);
    }

    if (strcmp(key, "State") == 0) {
      return read_uint(msg, type, &net_active->state);
    }
  }

  else if (kind == KIND_SAVED) {
    if (strcmp(key, "Flags") == 0) {
      return read_uint(msg, type, &((CTUI_WM_NET_SAVED *)obj)->flags);
    }
  }

  return 0;
}

/* an a{sv} of the interface `kind` into obj */
static int read_props(CTUI_WM_NETWORK *network, KIND kind, void *obj,
                      sd_bus_message *msg) {
  int rc = sd_bus_message_enter_container(msg, 'a', "{sv}");
  if (rc < 0) {
    return rc;
  }

  while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key;
    const char *type;
    char type_at;

    if ((rc = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (rc = sd_bus_message_peek_type(msg, &type_at, &type)) < 0) {
      return rc;
    }

    rc = read_prop(network, kind, obj, key, type, msg);
    if (rc == 0) {
      rc = sd_bus_message_skip(msg, "v");
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }
  }

  return rc < 0 ? rc : sd_bus_message_exit_container(msg);
}

/* --- the bus side --- */

/* an async call's context: dropped if the store has been freed/re-joined
 * since. what: a path (GetSettings) or what the user asked (logging). */
typedef CTUI_WM_NET_CALL CALL;

/* bumped when the calls in flight go stale (the service gone, the state
 * freed); process-wide on purpose: the async calls are floating and point
 * at the state, which a reload frees and inits again in place -- a count
 * kept in it would start over and match a late reply from before */
static unsigned g_generation;

static CALL *call_new(CTUI_WM_NETWORK *network, const char *what) {
  size_t len = strlen(what);
  CALL *call = malloc(sizeof(*call) + len + 1);

  call->n = network;
  call->generation = g_generation;
  call->wg = 0;
  memcpy(call->what, what, len + 1);

  return call;
}

static int call_live(const CALL *call) {
  return call->n->bus && call->generation == g_generation;
}

static int from_nm(const CTUI_WM_NETWORK *network, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return network->owner && sender && strcmp(sender, network->owner) == 0;
}

/* GetSettings: connection.id/.type, 802-11-wireless.ssid */
static int settings_reply(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_NET_SAVED *net_saved =
      call_live(call) ? find(call->n->saved, call->n->saved_count,
                             sizeof *call->n->saved, call->what)
                      : NULL;
  int result = -1;

  if (net_saved && !sd_bus_message_is_method_error(msg, NULL)) {
    ctui_wm_network_wg_reset(net_saved);
    result = sd_bus_message_enter_container(msg, 'a', "{sa{sv}}");

    while (result >= 0 &&
           (result = sd_bus_message_enter_container(msg, 'e', "sa{sv}")) > 0) {
      const char *group;
      if ((result = sd_bus_message_read(msg, "s", &group)) < 0 ||
          (result = sd_bus_message_enter_container(msg, 'a', "{sv}")) < 0) {
        break;
      }

      while ((result = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
        const char *key;
        const char *type;
        char type_at;

        if ((result = sd_bus_message_read(msg, "s", &key)) < 0 ||
            (result = sd_bus_message_peek_type(msg, &type_at, &type)) < 0) {
          break;
        }

        if (strcmp(group, "connection") == 0 && strcmp(key, "id") == 0) {
          result = read_string(msg, type, &net_saved->id);
        }

        else if (strcmp(group, "connection") == 0 && strcmp(key, "type") == 0) {
          result = read_string(msg, type, &net_saved->type);
        }

        else if (strcmp(group, "connection") == 0 && strcmp(key, "uuid") == 0) {
          result = read_string(msg, type, &net_saved->uuid);
        }

        else if (strcmp(group, CTUI_WM_NM_WIFI_TYPE) == 0 &&
                 strcmp(key, "ssid") == 0 && strcmp(type, "ay") == 0) {
          result = read_ssid(msg, 1, &net_saved->ssid);
        }

        else {
          result = ctui_wm_network_wg_setting(net_saved, group, key, type, msg);
        }

        if (result == 0) {
          result = sd_bus_message_skip(msg, "v");
        }

        if (result < 0 || (result = sd_bus_message_exit_container(msg)) < 0) {
          break;
        }
      }

      if (result < 0 || (result = sd_bus_message_exit_container(msg)) < 0 ||
          (result = sd_bus_message_exit_container(msg)) < 0) {
        break;
      }
    }
  }

  if (net_saved && result < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - can't read settings %s\n",
              call->what);
  }

  else if (net_saved) {
    net_saved->loaded = 1;
    if (call->n->loaded) {
      changed(call->n);
    }
  }

  free(call);
  return 0;
}

static void get_settings(CTUI_WM_NETWORK *network, const char *path) {
  CALL *call = call_new(network, path);
  if (sd_bus_call_method_async(network->bus, NULL, network->owner, path,
                               CTUI_WM_NM_SAVED, "GetSettings", settings_reply,
                               call, "") < 0) {
    free(call);
  }
}

/* an interface's properties (a{sv}) for the object at path, from
 * GetManagedObjects, InterfacesAdded or PropertiesChanged. added: the
 * interface is new (InterfacesAdded/GetManagedObjects). 1 if it's one we
 * follow. */
static int read_iface(CTUI_WM_NETWORK *network, const char *path,
                      const char *iface, int added, sd_bus_message *msg) {
  KIND kind;
  void *obj;

  if (strcmp(iface, CTUI_WM_NM_NAME) == 0 &&
      strcmp(path, CTUI_WM_NM_PATH) == 0) {
    kind = KIND_MANAGER;
    obj = network;
  }

  else if (strcmp(iface, CTUI_WM_NM_DEVICE) == 0 ||
           strcmp(iface, CTUI_WM_NM_WIRELESS) == 0) {
    kind = iface[strlen(CTUI_WM_NM_DEVICE)] ? KIND_WIRELESS : KIND_DEVICE;
    obj = ctui_wm_network_device(network, path);
  }

  else if (strcmp(iface, CTUI_WM_NM_AP) == 0) {
    kind = KIND_AP;
    CTUI_WM_NET_AP *ap = ctui_wm_network_ap(network, path);

    if (!ap->ssid) {
      ctui_wm_network_set(&ap->ssid, "");
    }

    obj = ap;
  }

  else if (strcmp(iface, CTUI_WM_NM_ACTIVE) == 0) {
    kind = KIND_ACTIVE;
    obj = ctui_wm_network_active(network, path);
  }

  else if (strcmp(iface, CTUI_WM_NM_SAVED) == 0) {
    /* its Flags (NM's own external / generated ones); the settings come
     * from GetSettings */
    kind = KIND_SAVED;
    obj = added ? ctui_wm_network_saved(network, path)
                : find(network->saved, network->saved_count,
                       sizeof *network->saved, path);

    if (added) {
      get_settings(network, path);
    }

    if (!obj) {
      sd_bus_message_skip(msg, "a{sv}");
      return 0;
    }
  }

  else {
    sd_bus_message_skip(msg, "a{sv}");
    return 0;
  }

  if (read_props(network, kind, obj, msg) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - malformed %s on %s\n", iface, path);
  }

  return 1;
}

/* a{sa{sv}}: an object's interfaces; 1 if one is followed */
static int read_ifaces(CTUI_WM_NETWORK *network, const char *path,
                       sd_bus_message *msg) {
  int any = 0;
  int rc = sd_bus_message_enter_container(msg, 'a', "{sa{sv}}");

  while (rc >= 0 &&
         (rc = sd_bus_message_enter_container(msg, 'e', "sa{sv}")) > 0) {
    const char *iface;
    if ((rc = sd_bus_message_read(msg, "s", &iface)) < 0) {
      break;
    }

    any |= read_iface(network, path, iface, 1, msg);
    rc = sd_bus_message_exit_container(msg);
  }

  if (rc >= 0) {
    sd_bus_message_exit_container(msg);
  }

  return any;
}

static int objects_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_NETWORK *network = call->n;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (call_live(call) && bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - can't list NM's objects: %s\n",
              bus_err->message);
  }

  else if (call_live(call)) {
    int rc = sd_bus_message_enter_container(msg, 'a', "{oa{sa{sv}}}");
    while (rc >= 0 &&
           sd_bus_message_enter_container(msg, 'e', "oa{sa{sv}}") > 0) {
      const char *path;
      if (sd_bus_message_read(msg, "o", &path) < 0) {
        break;
      }

      read_ifaces(network, path, msg);
      rc = sd_bus_message_exit_container(msg);
    }

    network->loaded = 1;
    ctui_logf(E_INF,
              "[CTUI_WM:NETWORK] - NM: %d devices, %d access points, %d "
              "saved @ tick %d\n",
              network->device_count, network->ap_count, network->saved_count,
              ctui_tick_advance());
    changed(network);
  }

  free(call);
  return 0;
}

/* NM is (now) owner: start over from its objects */
static void nm_appeared(CTUI_WM_NETWORK *network, const char *owner) {
  ctui_wm_network_clear(network);
  ctui_wm_network_set(&network->owner, owner);
  g_generation++;
  CALL *call = call_new(network, "");

  if (sd_bus_call_method_async(network->bus, NULL, owner, CTUI_WM_NM_ROOT,
                               "org.freedesktop.DBus.ObjectManager",
                               "GetManagedObjects", objects_reply, call,
                               "") < 0) {
    free(call);
  }
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  const char *owner;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (!call_live(call)) {
  }

  else if (bus_err) {
    /* NameHasNoOwner: not running (yet; NameOwnerChanged says when) */
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - no NetworkManager: %s\n",
              bus_err->message);
    changed(call->n);
  }

  else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    nm_appeared(call->n, owner);
  }

  free(call);
  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_NETWORK *network = userdata;
  const char *name;
  const char *old;
  const char *owner;

  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strcmp(name, CTUI_WM_NM_NAME) != 0) {
    return 0;
  }

  if (owner[0]) {
    ctui_logf(E_INF, "[CTUI_WM:NETWORK] - NM is %s @ tick %d\n", owner,
              ctui_tick_advance());
    nm_appeared(network, owner);
  }

  else {
    ctui_logf(E_INF, "[CTUI_WM:NETWORK] - NM gone @ tick %d\n",
              ctui_tick_advance());
    ctui_wm_network_clear(network);
    free(network->owner);
    network->owner = NULL;
    changed(network);
  }

  return 0;
}

static void remove_iface(CTUI_WM_NETWORK *network, const char *path,
                         const char *iface) {
  void *item_at;
  if (strcmp(iface, CTUI_WM_NM_DEVICE) == 0 &&
      (item_at = find(network->devices, network->device_count,
                      sizeof *network->devices, path))) {
    device_free(item_at);
    remove_at(network->devices, &network->device_count,
              sizeof *network->devices, item_at);
  }

  else if (strcmp(iface, CTUI_WM_NM_AP) == 0 &&
           (item_at = find(network->aps, network->ap_count,
                           sizeof *network->aps, path))) {
    ap_free(item_at);
    remove_at(network->aps, &network->ap_count, sizeof *network->aps, item_at);
  }

  else if (strcmp(iface, CTUI_WM_NM_ACTIVE) == 0 &&
           (item_at = find(network->actives, network->active_count,
                           sizeof *network->actives, path))) {
    active_free(item_at);
    remove_at(network->actives, &network->active_count,
              sizeof *network->actives, item_at);
  }

  else if (strcmp(iface, CTUI_WM_NM_SAVED) == 0 &&
           (item_at = find(network->saved, network->saved_count,
                           sizeof *network->saved, path))) {
    saved_free(item_at);
    remove_at(network->saved, &network->saved_count, sizeof *network->saved,
              item_at);
  }
}

/* InterfacesAdded/InterfacesRemoved */
static int on_objects(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_NETWORK *network = userdata;
  const char *path;

  if (!network->loaded || !from_nm(network, msg) ||
      sd_bus_message_read(msg, "o", &path) < 0) {
    return 0;
  }

  if (sd_bus_message_is_signal(msg, NULL, "InterfacesAdded")) {
    if (read_ifaces(network, path, msg)) {
      changed(network);
    }

    return 0;
  }

  if (!sd_bus_message_is_signal(msg, NULL, "InterfacesRemoved") ||
      sd_bus_message_enter_container(msg, 'a', "s") < 0) {
    return 0;
  }

  const char *iface;
  while (sd_bus_message_read(msg, "s", &iface) > 0) {
    remove_iface(network, path, iface);
  }

  changed(network);
  return 0;
}

static int on_props_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_NETWORK *network = userdata;
  const char *path = sd_bus_message_get_path(msg);
  const char *iface;

  if (!network->loaded || !path || !from_nm(network, msg) ||
      sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }

  /* only objects the store has: a signal can't bring one back */
  if (strcmp(iface, CTUI_WM_NM_NAME) != 0 &&
      !find(network->devices, network->device_count, sizeof *network->devices,
            path) &&
      !find(network->aps, network->ap_count, sizeof *network->aps, path) &&
      !find(network->actives, network->active_count, sizeof *network->actives,
            path) &&
      !find(network->saved, network->saved_count, sizeof *network->saved,
            path)) {
    return 0;
  }

  if (read_iface(network, path, iface, 0, msg)) {
    changed(network);
  }

  return 0;
}

static int on_settings_updated(sd_bus_message *msg, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  CTUI_WM_NETWORK *network = userdata;
  const char *path = sd_bus_message_get_path(msg);

  if (network->loaded && path && from_nm(network, msg) &&
      find(network->saved, network->saved_count, sizeof *network->saved,
           path)) {
    get_settings(network, path);
  }

  return 0;
}

int ctui_wm_network_bus(CTUI_WM_NETWORK *network, sd_bus *bus) {
  network->bus = bus;
  g_generation++;
  int rc = sd_bus_add_match(bus, &network->slots[0],
                            "type='signal',sender='org.freedesktop.DBus',"
                            "interface='org.freedesktop.DBus',"
                            "member='NameOwnerChanged',"
                            "arg0='" CTUI_WM_NM_NAME "'",
                            on_owner_changed, network);

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &network->slots[1],
                          "type='signal',"
                          "interface='org.freedesktop.DBus.ObjectManager',"
                          "path='" CTUI_WM_NM_ROOT "'",
                          on_objects, network);
  }

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &network->slots[2],
                          "type='signal',"
                          "interface='org.freedesktop.DBus.Properties',"
                          "member='PropertiesChanged',"
                          "path_namespace='" CTUI_WM_NM_PATH "'",
                          on_props_changed, network);
  }

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &network->slots[3],
                          "type='signal',interface='" CTUI_WM_NM_SAVED "',"
                          "member='Updated'",
                          on_settings_updated, network);
  }

  CALL *call = call_new(network, "");
  if (rc >= 0) {
    rc = sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                                  "/org/freedesktop/DBus",
                                  "org.freedesktop.DBus", "GetNameOwner",
                                  owner_reply, call, "s", CTUI_WM_NM_NAME);
  }

  if (rc < 0) {
    free(call);
    ctui_logf(E_ERR, "[CTUI_WM:NETWORK] - can't join the bus: %s\n",
              strerror(-rc));
    ctui_wm_network_free(network);

    return -1;
  }

  return 0;
}

void ctui_wm_network_free(CTUI_WM_NETWORK *network) {
  for (int i = 0; i < 4; i++) {
    network->slots[i] = sd_bus_slot_unref(network->slots[i]);
  }

  ctui_wm_network_clear(network);
  free(network->owner);
  free(network->wg_message);
  *network = (CTUI_WM_NETWORK){0};
  g_generation++;
}

/* --- commands --- */

static int command_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - %s refused: %s\n", call->what,
              bus_err->message);
  }

  if (bus_err && call->wg && call_live(call)) {
    ctui_wm_network_wg_refused(call->n, call->what, bus_err);
  }

  free(call);
  return 0;
}

/* a method call on NM that may ask polkit (and its agent) for
 * permission; NULL on failure */
sd_bus_message *ctui_wm_network_method(CTUI_WM_NETWORK *network,
                                       const char *path, const char *iface,
                                       const char *member) {
  sd_bus_message *msg = NULL;
  if (sd_bus_message_new_method_call(network->bus, &msg, network->owner, path,
                                     iface, member) < 0) {
    return NULL;
  }

  sd_bus_message_set_allow_interactive_authorization(msg, 1);
  return msg;
}

/* sends `msg` (unref'd); what: for the log; `wg_kind`: a refusal is the
 * WireGuard message */
int ctui_wm_network_send(CTUI_WM_NETWORK *network, sd_bus_message *msg,
                         int result, const char *what, int wg_kind) {
  CALL *call = call_new(network, what);
  call->wg = wg_kind;

  if (result >= 0) {
    /* polkit may wait for the user: give it time */
    result = sd_bus_call_async(network->bus, NULL, msg, command_reply, call,
                               120 * 1000000ULL);
  }

  sd_bus_message_unref(msg);
  if (result < 0) {
    free(call);
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - can't send %s: %s\n", what,
              strerror(-result));
    return -1;
  }

  ctui_logf(E_INF, "[CTUI_WM:NETWORK] - %s @ tick %d\n", what,
            ctui_tick_advance());
  return 0;
}

static int send_call(CTUI_WM_NETWORK *network, sd_bus_message *msg, int result,
                     const char *what) {
  return ctui_wm_network_send(network, msg, result, what, 0);
}

static CTUI_WM_NET_DEVICE *device_named(CTUI_WM_NETWORK *network,
                                        const char *iface) {
  for (int i = 0; i < network->device_count; i++) {
    CTUI_WM_NET_DEVICE *device = &network->devices[i];
    if (device->managed && strcmp(str(device->iface), iface) == 0) {
      return device;
    }
  }

  return NULL;
}

/* the Wi-Fi device that sees ssid best, and that access point */
static CTUI_WM_NET_DEVICE *best_ap(CTUI_WM_NETWORK *network, const char *ssid,
                                   const char **ap_path) {
  CTUI_WM_NET_DEVICE *best = NULL;
  int strength = -1;

  *ap_path = "/";
  for (int i = 0; i < network->device_count; i++) {
    CTUI_WM_NET_DEVICE *device = &network->devices[i];
    if (!is_wifi(device)) {
      continue;
    }

    if (!best) {
      best = device;
    }

    for (int k = 0; k < device->ap_count; k++) {
      const CTUI_WM_NET_AP *ap = ap_of(network, device->aps[k]);
      if (ap && strcmp(ap->ssid, ssid) == 0 && ap->strength > strength) {
        strength = ap->strength;
        best = device;
        *ap_path = ap->path;
      }
    }
  }

  return best;
}

static int connect_wifi(CTUI_WM_NETWORK *network, const char *ssid) {
  const char *ap;
  CTUI_WM_NET_DEVICE *device = best_ap(network, ssid, &ap);

  if (!device) {
    return -1;
  }

  const CTUI_WM_NET_SAVED *saved = NULL;
  for (int i = 0; i < network->saved_count; i++) {
    const CTUI_WM_NET_SAVED *net_saved = &network->saved[i];
    if (net_saved->ssid &&
        strcmp(str(net_saved->type), CTUI_WM_NM_WIFI_TYPE) == 0 &&
        strcmp(net_saved->ssid, ssid) == 0) {
      saved = net_saved;
    }
  }

  char what[160];
  snprintf(what, sizeof what, "connect %.100s (%s)", ssid,
           saved ? "saved" : "new");
  sd_bus_message *msg;
  int result;

  if (saved) {
    msg = ctui_wm_network_method(network, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                                 "ActivateConnection");
    result =
        msg ? sd_bus_message_append(msg, "ooo", saved->path, device->path, ap)
            : -1;
  }

  else {
    /* NM fills in the rest from the access point, and asks a secret
     * agent for the password */
    msg = ctui_wm_network_method(network, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                                 "AddAndActivateConnection");
    result =
        msg ? sd_bus_message_append(msg, "a{sa{sv}}oo", 0, device->path, ap)
            : -1;
  }

  return msg ? send_call(network, msg, result, what) : -1;
}

/* every saved Wi-Fi connection for ssid deleted (its password too) */
static int forget_wifi(CTUI_WM_NETWORK *network, const char *ssid) {
  int sent = 0;
  for (int i = 0; i < network->saved_count; i++) {
    const CTUI_WM_NET_SAVED *net_saved = &network->saved[i];
    if (net_saved->ssid &&
        strcmp(str(net_saved->type), CTUI_WM_NM_WIFI_TYPE) == 0 &&
        strcmp(net_saved->ssid, ssid) == 0) {
      char what[160];
      snprintf(what, sizeof what, "forget %.100s", ssid);
      sd_bus_message *msg = ctui_wm_network_method(network, net_saved->path,
                                                   CTUI_WM_NM_SAVED, "Delete");

      sent |= msg && send_call(network, msg, 0, what) == 0;
    }
  }

  return sent ? 0 : -1;
}

static int disconnect_wifi(CTUI_WM_NETWORK *network, const char *ssid) {
  for (int i = 0; i < network->device_count; i++) {
    CTUI_WM_NET_DEVICE *device = &network->devices[i];
    const char *on = is_wifi(device) ? device_ssid(network, device) : NULL;

    if (on && strcmp(on, ssid) == 0) {
      char what[160];
      snprintf(what, sizeof what, "disconnect %.100s", ssid);
      sd_bus_message *msg = ctui_wm_network_method(
          network, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME, "DeactivateConnection");

      return msg ? send_call(network, msg,
                             sd_bus_message_append(msg, "o", device->active),
                             what)
                 : -1;
    }
  }

  return -1;
}

int ctui_wm_network_command(CTUI_WM_NETWORK *network, const char *action,
                            const char *ssid, const char *device, int value) {
  if (!network->bus || !network->owner || !network->loaded) {
    return -1;
  }

  sd_bus_message *msg;
  if (strcmp(action, "wifi") == 0) {
    msg = ctui_wm_network_method(network, CTUI_WM_NM_PATH,
                                 "org.freedesktop.DBus.Properties", "Set");
    return msg ? send_call(network, msg,
                           sd_bus_message_append(msg, "ssv", CTUI_WM_NM_NAME,
                                                 "WirelessEnabled", "b",
                                                 !!value),
                           value ? "wifi on" : "wifi off")
               : -1;
  }

  if (strcmp(action, "scan") == 0) {
    int sent = 0;
    for (int i = 0; i < network->device_count; i++) {
      CTUI_WM_NET_DEVICE *net_device = &network->devices[i];
      if (is_wifi(net_device) &&
          net_device->state > CTUI_WM_NM_DEVICE_UNAVAILABLE &&
          (msg = ctui_wm_network_method(network, net_device->path,
                                        CTUI_WM_NM_WIRELESS, "RequestScan"))) {
        sent |= send_call(network, msg, sd_bus_message_append(msg, "a{sv}", 0),
                          "scan") == 0;
      }
    }

    return sent ? 0 : -1;
  }

  if (strcmp(action, "forget") == 0) {
    return ssid && ssid[0] ? forget_wifi(network, ssid) : -1;
  }

  int connect = strcmp(action, "connect") == 0;
  if (!connect && strcmp(action, "disconnect") != 0) {
    return -1;
  }

  if (ssid && ssid[0]) {
    return connect ? connect_wifi(network, ssid)
                   : disconnect_wifi(network, ssid);
  }

  CTUI_WM_NET_DEVICE *net_device =
      device ? device_named(network, device) : NULL;
  if (!net_device) {
    return -1;
  }

  char what[160];
  snprintf(what, sizeof what, "%s %.100s", action, str(net_device->iface));

  if (connect) {
    /* "/": NM picks the best saved connection for the device */
    msg = ctui_wm_network_method(network, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                                 "ActivateConnection");
    return msg ? send_call(network, msg,
                           sd_bus_message_append(msg, "ooo", "/",
                                                 net_device->path, "/"),
                           what)
               : -1;
  }

  if (!net_device->active || strcmp(net_device->active, "/") == 0) {
    return -1;
  }

  msg = ctui_wm_network_method(network, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                               "DeactivateConnection");
  return msg ? send_call(network, msg,
                         sd_bus_message_append(msg, "o", net_device->active),
                         what)
             : -1;
}
