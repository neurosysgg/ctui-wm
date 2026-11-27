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

void ctui_wm_network_init(CTUI_WM_NETWORK *n) { *n = (CTUI_WM_NETWORK){0}; }

void ctui_wm_network_set(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static const char *str(const char *s) { return s ? s : ""; }

char *ctui_wm_network_ssid(const unsigned char *bytes, size_t len) {
  /* NUL-terminated, so decoding a sequence cut off at the end stops */
  char *raw = malloc(len + 1);
  memcpy(raw, bytes, len);
  raw[len] = '\0';
  char *s = malloc(4 * len + 1), *o = s;
  for (size_t i = 0; i < len;) {
    uint32_t cp;
    int n = ctui_utf8_decode(raw + i, &cp);
    int bad = n == 1 && (unsigned char)raw[i] >= 0x80;
    if (cp == '\\') {
      o += sprintf(o, "\\\\");
    } else if (bad || cp < 0x20 || (cp >= 0x7f && cp < 0xa0)) {
      o += sprintf(o, "\\x%02x", (unsigned char)raw[i]);
      n = 1;
    } else {
      memcpy(o, raw + i, (size_t)n);
      o += n;
    }
    i += (size_t)n;
  }
  *o = '\0';
  free(raw);
  return s;
}

static void changed(CTUI_WM_NETWORK *n) {
  if (n->changed) {
    n->changed(n, n->userdata);
  }
}

void ctui_wm_network_changed(CTUI_WM_NETWORK *n) { changed(n); }

/* every store struct starts with its path: one find/add/remove for all */
static void *find(void *arr, int count, size_t size, const char *path) {
  for (int i = 0; path && i < count; i++) {
    char **e = (char **)((char *)arr + (size_t)i * size);
    if (strcmp(*e, path) == 0) {
      return e;
    }
  }
  return NULL;
}

static void *find_or_add(void **arr, int *count, size_t size,
                         const char *path) {
  void *e = find(*arr, *count, size, path);
  if (e) {
    return e;
  }
  *arr = realloc(*arr, (size_t)(*count + 1) * size);
  e = (char *)*arr + (size_t)*count * size;
  memset(e, 0, size);
  *(char **)e = strdup(path);
  (*count)++;
  return e;
}

static void remove_at(void *arr, int *count, size_t size, void *e) {
  size_t at = (size_t)((char *)e - (char *)arr) / size;
  memmove(e, (char *)e + size, ((size_t)*count - at - 1) * size);
  (*count)--;
}

static void free_aps_list(CTUI_WM_NET_DEVICE *d) {
  for (int i = 0; i < d->ap_count; i++) {
    free(d->aps[i]);
  }
  free(d->aps);
  d->aps = NULL;
  d->ap_count = 0;
}

static void device_free(CTUI_WM_NET_DEVICE *d) {
  free(d->path);
  free(d->iface);
  free(d->active);
  free(d->ap);
  free_aps_list(d);
}

static void ap_free(CTUI_WM_NET_AP *a) {
  free(a->path);
  free(a->ssid);
}

static void active_free(CTUI_WM_NET_ACTIVE *a) {
  free(a->path);
  free(a->id);
  free(a->type);
  free(a->settings);
}

static void saved_free(CTUI_WM_NET_SAVED *s) {
  free(s->path);
  free(s->id);
  free(s->type);
  free(s->ssid);
  free(s->uuid);
  free(s->endpoint);
  free(s->address);
}

CTUI_WM_NET_DEVICE *ctui_wm_network_device(CTUI_WM_NETWORK *n,
                                           const char *path) {
  return find_or_add((void **)&n->devices, &n->device_count, sizeof *n->devices,
                     path);
}

CTUI_WM_NET_AP *ctui_wm_network_ap(CTUI_WM_NETWORK *n, const char *path) {
  return find_or_add((void **)&n->aps, &n->ap_count, sizeof *n->aps, path);
}

CTUI_WM_NET_ACTIVE *ctui_wm_network_active(CTUI_WM_NETWORK *n,
                                           const char *path) {
  return find_or_add((void **)&n->actives, &n->active_count, sizeof *n->actives,
                     path);
}

CTUI_WM_NET_SAVED *ctui_wm_network_saved(CTUI_WM_NETWORK *n, const char *path) {
  return find_or_add((void **)&n->saved, &n->saved_count, sizeof *n->saved,
                     path);
}

void ctui_wm_network_clear(CTUI_WM_NETWORK *n) {
  for (int i = 0; i < n->device_count; i++) {
    device_free(&n->devices[i]);
  }
  for (int i = 0; i < n->ap_count; i++) {
    ap_free(&n->aps[i]);
  }
  for (int i = 0; i < n->active_count; i++) {
    active_free(&n->actives[i]);
  }
  for (int i = 0; i < n->saved_count; i++) {
    saved_free(&n->saved[i]);
  }
  free(n->devices);
  free(n->aps);
  free(n->actives);
  free(n->saved);
  free(n->primary);
  n->devices = NULL;
  n->aps = NULL;
  n->actives = NULL;
  n->saved = NULL;
  n->primary = NULL;
  n->device_count = n->ap_count = n->active_count = n->saved_count = 0;
  n->loaded = 0;
  n->state = n->connectivity = 0;
  n->wifi_enabled = n->wifi_hardware = n->networking = 0;
}

/* --- the JSON --- */

static const CTUI_WM_NET_SAVED *saved_of(const CTUI_WM_NETWORK *n,
                                         const char *path) {
  return find(n->saved, n->saved_count, sizeof *n->saved, path);
}

static const CTUI_WM_NET_ACTIVE *active_of(const CTUI_WM_NETWORK *n,
                                           const char *path) {
  return find(n->actives, n->active_count, sizeof *n->actives, path);
}

static const CTUI_WM_NET_AP *ap_of(const CTUI_WM_NETWORK *n, const char *path) {
  return find(n->aps, n->ap_count, sizeof *n->aps, path);
}

static const char *state_name(unsigned s) {
  if (s >= 50) {
    return "connected";
  }
  if (s >= 40) {
    return "connecting";
  }
  if (s >= 20) {
    return "disconnected";
  }
  return s == 10 ? "asleep" : "unknown";
}

static const char *connectivity_name(unsigned c) {
  static const char *const names[] = {"unknown", "none", "portal", "limited",
                                      "full"};
  return c < 5 ? names[c] : "unknown";
}

static const char *device_state_name(unsigned s) {
  if (s == CTUI_WM_NM_DEVICE_ACTIVATED) {
    return "connected";
  }
  if (s >= CTUI_WM_NM_DEVICE_PREPARE && s < CTUI_WM_NM_DEVICE_ACTIVATED) {
    return "connecting";
  }
  if (s == CTUI_WM_NM_DEVICE_DEACTIVATING) {
    return "deactivating";
  }
  return s <= CTUI_WM_NM_DEVICE_UNAVAILABLE ? "unavailable" : "disconnected";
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

static int is_wifi(const CTUI_WM_NET_DEVICE *d) {
  return d->managed && d->type == CTUI_WM_NM_DEVICE_WIFI;
}

/* the SSID a Wi-Fi device is on or connecting to (NULL: none): its saved
 * connection's, else its access point's */
static const char *device_ssid(const CTUI_WM_NETWORK *n,
                               const CTUI_WM_NET_DEVICE *d) {
  if (d->state < CTUI_WM_NM_DEVICE_PREPARE ||
      d->state > CTUI_WM_NM_DEVICE_ACTIVATED) {
    return NULL;
  }
  const CTUI_WM_NET_ACTIVE *a = active_of(n, d->active);
  const CTUI_WM_NET_SAVED *s = a ? saved_of(n, a->settings) : NULL;
  if (s && s->ssid && s->ssid[0]) {
    return s->ssid;
  }
  const CTUI_WM_NET_AP *ap = ap_of(n, d->ap);
  return ap && ap->ssid[0] ? ap->ssid : NULL;
}

typedef struct {
  const char *ssid;
  int strength, secure, known;
  const char *state;
} NETWORK;

static int known_ssid(const CTUI_WM_NETWORK *n, const char *ssid) {
  for (int i = 0; i < n->saved_count; i++) {
    const CTUI_WM_NET_SAVED *s = &n->saved[i];
    if (s->ssid && strcmp(str(s->type), CTUI_WM_NM_WIFI_TYPE) == 0 &&
        strcmp(s->ssid, ssid) == 0) {
      return 1;
    }
  }
  return 0;
}

static int state_rank(const char *state) { return state[0] ? 1 : 0; }

static int network_cmp(const void *pa, const void *pb) {
  const NETWORK *a = pa, *b = pb;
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
static int collect(const CTUI_WM_NETWORK *n, NETWORK *out, int cap) {
  int count = 0;
  for (int i = 0; i < n->device_count; i++) {
    const CTUI_WM_NET_DEVICE *d = &n->devices[i];
    if (!is_wifi(d)) {
      continue;
    }
    for (int k = 0; k < d->ap_count; k++) {
      const CTUI_WM_NET_AP *ap = ap_of(n, d->aps[k]);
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
                                 .known = known_ssid(n, ap->ssid),
                                 .state = ""};
      }
      if (ap->strength > out[j].strength) {
        out[j].strength = ap->strength;
      }
      out[j].secure |= ap->secure;
    }
  }
  /* the ones being used; a hidden network's isn't in the scan */
  for (int i = 0; i < n->device_count; i++) {
    const CTUI_WM_NET_DEVICE *d = &n->devices[i];
    const char *ssid = is_wifi(d) ? device_ssid(n, d) : NULL;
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
      const CTUI_WM_NET_AP *ap = ap_of(n, d->ap);
      out[count++] = (NETWORK){.ssid = ssid,
                               .strength = ap ? ap->strength : 0,
                               .secure = ap && ap->secure,
                               .known = known_ssid(n, ssid)};
    }
    out[j].state =
        d->state == CTUI_WM_NM_DEVICE_ACTIVATED ? "active" : "connecting";
    /* the access point in use, not the SSID's strongest */
    const CTUI_WM_NET_AP *ap = ap_of(n, d->ap);
    if (ap && strcmp(ap->ssid, ssid) == 0) {
      out[j].strength = ap->strength;
    }
  }
  qsort(out, (size_t)count, sizeof *out, network_cmp);
  return count;
}

void ctui_wm_network_json(const CTUI_WM_NETWORK *n, CTUI_BUF *out) {
  int wifi_device = 0;
  for (int i = 0; i < n->device_count; i++) {
    wifi_device |= is_wifi(&n->devices[i]);
  }
  ctui_buf_printf(
      out,
      "{\"network\":{\"loaded\":%s,\"state\":\"%s\","
      "\"connectivity\":\"%s\",\"wifi\":{\"enabled\":%s,"
      "\"hardware\":%s,\"device\":%s},\"primary\":",
      n->loaded ? "true" : "false", state_name(n->state),
      connectivity_name(n->connectivity), n->wifi_enabled ? "true" : "false",
      n->wifi_hardware ? "true" : "false", wifi_device ? "true" : "false");

  const CTUI_WM_NET_ACTIVE *primary = active_of(n, n->primary);
  if (primary) {
    int strength = -1;
    for (int i = 0; i < n->device_count; i++) {
      const CTUI_WM_NET_DEVICE *d = &n->devices[i];
      const CTUI_WM_NET_AP *ap = ap_of(n, d->ap);
      if (ap && d->type == CTUI_WM_NM_DEVICE_WIFI &&
          strcmp(str(d->active), primary->path) == 0) {
        strength = ap->strength;
      }
    }
    ctui_buf_add(out, "{\"name\":", 8);
    ctui_json_quote(out, str(primary->id));
    ctui_buf_add(out, ",\"type\":", 8);
    ctui_json_quote(out, type_name(str(primary->type)));
    ctui_buf_printf(out, ",\"strength\":%d}", strength);
  } else {
    ctui_buf_add(out, "null", 4);
  }

  ctui_buf_add(out, ",\"wired\":[", 10);
  int first = 1;
  for (int i = 0; i < n->device_count; i++) {
    const CTUI_WM_NET_DEVICE *d = &n->devices[i];
    if (!d->managed || d->type != CTUI_WM_NM_DEVICE_ETHERNET) {
      continue;
    }
    const CTUI_WM_NET_ACTIVE *a = active_of(n, d->active);
    ctui_buf_add(out,
                 first ? "{\"device\":" : ",{\"device\":", first ? 10 : 11);
    first = 0;
    ctui_json_quote(out, str(d->iface));
    ctui_buf_printf(
        out, ",\"state\":\"%s\",\"connection\":", device_state_name(d->state));
    ctui_json_quote(out, a ? str(a->id) : "");
    ctui_buf_add(out, "}", 1);
  }

  ctui_buf_add(out, "],\"networks\":[", 14);
  NETWORK nets[CTUI_WM_NET_MAX_NETWORKS] = {0};
  int count = collect(n, nets, CTUI_WM_NET_MAX_NETWORKS);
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
  const char *s;
  if (strcmp(type, "s") != 0 && strcmp(type, "o") != 0) {
    return 0;
  }
  int r = sd_bus_message_read(msg, "v", type, &s);
  if (r >= 0) {
    ctui_wm_network_set(field, s);
  }
  return r < 0 ? r : 1;
}

static int read_uint(sd_bus_message *msg, const char *type, unsigned *out) {
  if (strcmp(type, "u") == 0) {
    uint32_t u;
    int r = sd_bus_message_read(msg, "v", "u", &u);
    *out = r >= 0 ? u : *out;
    return r < 0 ? r : 1;
  }
  if (strcmp(type, "y") == 0) {
    uint8_t y;
    int r = sd_bus_message_read(msg, "v", "y", &y);
    *out = r >= 0 ? y : *out;
    return r < 0 ? r : 1;
  }
  return 0;
}

static int read_bool(sd_bus_message *msg, const char *type, int *out) {
  if (strcmp(type, "b") != 0) {
    return 0;
  }
  int r = sd_bus_message_read(msg, "v", "b", out);
  return r < 0 ? r : 1;
}

/* an "ay" SSID, inside a variant (in_variant) or bare */
static int read_ssid(sd_bus_message *msg, int in_variant, char **field) {
  int r = in_variant ? sd_bus_message_enter_container(msg, 'v', "ay") : 0;
  const void *bytes;
  size_t len;
  if (r >= 0 && (r = sd_bus_message_read_array(msg, 'y', &bytes, &len)) >= 0) {
    free(*field);
    *field = ctui_wm_network_ssid(bytes, len);
  }
  if (r >= 0 && in_variant) {
    r = sd_bus_message_exit_container(msg);
  }
  return r < 0 ? r : 1;
}

static int read_paths(sd_bus_message *msg, CTUI_WM_NET_DEVICE *d) {
  free_aps_list(d);
  int r = sd_bus_message_enter_container(msg, 'v', "ao");
  if (r >= 0) {
    r = sd_bus_message_enter_container(msg, 'a', "o");
  }
  const char *path;
  while (r >= 0 && (r = sd_bus_message_read(msg, "o", &path)) > 0) {
    d->aps = realloc(d->aps, (size_t)(d->ap_count + 1) * sizeof *d->aps);
    d->aps[d->ap_count++] = strdup(path);
  }
  if (r >= 0 && (r = sd_bus_message_exit_container(msg)) >= 0) {
    r = sd_bus_message_exit_container(msg);
  }
  return r < 0 ? r : 1;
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

static int read_prop(CTUI_WM_NETWORK *n, KIND kind, void *obj, const char *key,
                     const char *type, sd_bus_message *msg) {
  if (kind == KIND_MANAGER) {
    if (strcmp(key, "State") == 0) {
      return read_uint(msg, type, &n->state);
    }
    if (strcmp(key, "Connectivity") == 0) {
      return read_uint(msg, type, &n->connectivity);
    }
    if (strcmp(key, "WirelessEnabled") == 0) {
      return read_bool(msg, type, &n->wifi_enabled);
    }
    if (strcmp(key, "WirelessHardwareEnabled") == 0) {
      return read_bool(msg, type, &n->wifi_hardware);
    }
    if (strcmp(key, "NetworkingEnabled") == 0) {
      return read_bool(msg, type, &n->networking);
    }
    if (strcmp(key, "PrimaryConnection") == 0) {
      return read_string(msg, type, &n->primary);
    }
  } else if (kind == KIND_DEVICE) {
    CTUI_WM_NET_DEVICE *d = obj;
    if (strcmp(key, "Interface") == 0) {
      return read_string(msg, type, &d->iface);
    }
    if (strcmp(key, "DeviceType") == 0) {
      return read_uint(msg, type, &d->type);
    }
    if (strcmp(key, "State") == 0) {
      return read_uint(msg, type, &d->state);
    }
    if (strcmp(key, "Managed") == 0) {
      return read_bool(msg, type, &d->managed);
    }
    if (strcmp(key, "ActiveConnection") == 0) {
      return read_string(msg, type, &d->active);
    }
  } else if (kind == KIND_WIRELESS) {
    CTUI_WM_NET_DEVICE *d = obj;
    if (strcmp(key, "ActiveAccessPoint") == 0) {
      return read_string(msg, type, &d->ap);
    }
    if (strcmp(key, "AccessPoints") == 0 && strcmp(type, "ao") == 0) {
      return read_paths(msg, d);
    }
  } else if (kind == KIND_AP) {
    CTUI_WM_NET_AP *a = obj;
    unsigned u = 0;
    int r;
    if (strcmp(key, "Ssid") == 0 && strcmp(type, "ay") == 0) {
      return read_ssid(msg, 1, &a->ssid);
    }
    if (strcmp(key, "Strength") == 0) {
      r = read_uint(msg, type, &u);
      a->strength = r > 0 ? (int)u : a->strength;
      return r;
    }
    /* Flags: 0x1 privacy (WEP); WpaFlags/RsnFlags: any key management */
    if (strcmp(key, "Flags") == 0 || strcmp(key, "WpaFlags") == 0 ||
        strcmp(key, "RsnFlags") == 0) {
      r = read_uint(msg, type, &u);
      if (r > 0 && key[0] == 'F') {
        a->secure = (a->secure & ~1) | (int)(u & 1);
      } else if (r > 0) {
        int bit = key[0] == 'W' ? 2 : 4;
        a->secure = u ? a->secure | bit : a->secure & ~bit;
      }
      return r;
    }
  } else if (kind == KIND_ACTIVE) {
    CTUI_WM_NET_ACTIVE *a = obj;
    if (strcmp(key, "Id") == 0) {
      return read_string(msg, type, &a->id);
    }
    if (strcmp(key, "Type") == 0) {
      return read_string(msg, type, &a->type);
    }
    if (strcmp(key, "Connection") == 0) {
      return read_string(msg, type, &a->settings);
    }
    if (strcmp(key, "State") == 0) {
      return read_uint(msg, type, &a->state);
    }
  } else if (kind == KIND_SAVED) {
    if (strcmp(key, "Flags") == 0) {
      return read_uint(msg, type, &((CTUI_WM_NET_SAVED *)obj)->flags);
    }
  }
  return 0;
}

/* an a{sv} of the interface `kind` into obj */
static int read_props(CTUI_WM_NETWORK *n, KIND kind, void *obj,
                      sd_bus_message *msg) {
  int r = sd_bus_message_enter_container(msg, 'a', "{sv}");
  if (r < 0) {
    return r;
  }
  while ((r = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key, *type;
    char t;
    if ((r = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (r = sd_bus_message_peek_type(msg, &t, &type)) < 0) {
      return r;
    }
    r = read_prop(n, kind, obj, key, type, msg);
    if (r == 0) {
      r = sd_bus_message_skip(msg, "v");
    }
    if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
      return r;
    }
  }
  return r < 0 ? r : sd_bus_message_exit_container(msg);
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

static CALL *call_new(CTUI_WM_NETWORK *n, const char *what) {
  size_t len = strlen(what);
  CALL *c = malloc(sizeof(*c) + len + 1);
  c->n = n;
  c->generation = g_generation;
  c->wg = 0;
  memcpy(c->what, what, len + 1);
  return c;
}

static int call_live(const CALL *c) {
  return c->n->bus && c->generation == g_generation;
}

static int from_nm(const CTUI_WM_NETWORK *n, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return n->owner && sender && strcmp(sender, n->owner) == 0;
}

/* GetSettings: connection.id/.type, 802-11-wireless.ssid */
static int settings_reply(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_NET_SAVED *s = call_live(c) ? find(c->n->saved, c->n->saved_count,
                                             sizeof *c->n->saved, c->what)
                                      : NULL;
  int r = -1;
  if (s && !sd_bus_message_is_method_error(msg, NULL)) {
    ctui_wm_network_wg_reset(s);
    r = sd_bus_message_enter_container(msg, 'a', "{sa{sv}}");
    while (r >= 0 &&
           (r = sd_bus_message_enter_container(msg, 'e', "sa{sv}")) > 0) {
      const char *group;
      if ((r = sd_bus_message_read(msg, "s", &group)) < 0 ||
          (r = sd_bus_message_enter_container(msg, 'a', "{sv}")) < 0) {
        break;
      }
      while ((r = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
        const char *key, *type;
        char t;
        if ((r = sd_bus_message_read(msg, "s", &key)) < 0 ||
            (r = sd_bus_message_peek_type(msg, &t, &type)) < 0) {
          break;
        }
        if (strcmp(group, "connection") == 0 && strcmp(key, "id") == 0) {
          r = read_string(msg, type, &s->id);
        } else if (strcmp(group, "connection") == 0 &&
                   strcmp(key, "type") == 0) {
          r = read_string(msg, type, &s->type);
        } else if (strcmp(group, "connection") == 0 &&
                   strcmp(key, "uuid") == 0) {
          r = read_string(msg, type, &s->uuid);
        } else if (strcmp(group, CTUI_WM_NM_WIFI_TYPE) == 0 &&
                   strcmp(key, "ssid") == 0 && strcmp(type, "ay") == 0) {
          r = read_ssid(msg, 1, &s->ssid);
        } else {
          r = ctui_wm_network_wg_setting(s, group, key, type, msg);
        }
        if (r == 0) {
          r = sd_bus_message_skip(msg, "v");
        }
        if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
          break;
        }
      }
      if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0 ||
          (r = sd_bus_message_exit_container(msg)) < 0) {
        break;
      }
    }
  }
  if (s && r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - can't read settings %s\n", c->what);
  } else if (s) {
    s->loaded = 1;
    if (c->n->loaded) {
      changed(c->n);
    }
  }
  free(c);
  return 0;
}

static void get_settings(CTUI_WM_NETWORK *n, const char *path) {
  CALL *c = call_new(n, path);
  if (sd_bus_call_method_async(n->bus, NULL, n->owner, path, CTUI_WM_NM_SAVED,
                               "GetSettings", settings_reply, c, "") < 0) {
    free(c);
  }
}

/* an interface's properties (a{sv}) for the object at path, from
 * GetManagedObjects, InterfacesAdded or PropertiesChanged. added: the
 * interface is new (InterfacesAdded/GetManagedObjects). 1 if it's one we
 * follow. */
static int read_iface(CTUI_WM_NETWORK *n, const char *path, const char *iface,
                      int added, sd_bus_message *msg) {
  KIND kind;
  void *obj;
  if (strcmp(iface, CTUI_WM_NM_NAME) == 0 &&
      strcmp(path, CTUI_WM_NM_PATH) == 0) {
    kind = KIND_MANAGER;
    obj = n;
  } else if (strcmp(iface, CTUI_WM_NM_DEVICE) == 0 ||
             strcmp(iface, CTUI_WM_NM_WIRELESS) == 0) {
    kind = iface[strlen(CTUI_WM_NM_DEVICE)] ? KIND_WIRELESS : KIND_DEVICE;
    obj = ctui_wm_network_device(n, path);
  } else if (strcmp(iface, CTUI_WM_NM_AP) == 0) {
    kind = KIND_AP;
    CTUI_WM_NET_AP *a = ctui_wm_network_ap(n, path);
    if (!a->ssid) {
      ctui_wm_network_set(&a->ssid, "");
    }
    obj = a;
  } else if (strcmp(iface, CTUI_WM_NM_ACTIVE) == 0) {
    kind = KIND_ACTIVE;
    obj = ctui_wm_network_active(n, path);
  } else if (strcmp(iface, CTUI_WM_NM_SAVED) == 0) {
    /* its Flags (NM's own external / generated ones); the settings come
     * from GetSettings */
    kind = KIND_SAVED;
    obj = added ? ctui_wm_network_saved(n, path)
                : find(n->saved, n->saved_count, sizeof *n->saved, path);
    if (added) {
      get_settings(n, path);
    }
    if (!obj) {
      sd_bus_message_skip(msg, "a{sv}");
      return 0;
    }
  } else {
    sd_bus_message_skip(msg, "a{sv}");
    return 0;
  }
  if (read_props(n, kind, obj, msg) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - malformed %s on %s\n", iface, path);
  }
  return 1;
}

/* a{sa{sv}}: an object's interfaces; 1 if one is followed */
static int read_ifaces(CTUI_WM_NETWORK *n, const char *path,
                       sd_bus_message *msg) {
  int any = 0, r = sd_bus_message_enter_container(msg, 'a', "{sa{sv}}");
  while (r >= 0 &&
         (r = sd_bus_message_enter_container(msg, 'e', "sa{sv}")) > 0) {
    const char *iface;
    if ((r = sd_bus_message_read(msg, "s", &iface)) < 0) {
      break;
    }
    any |= read_iface(n, path, iface, 1, msg);
    r = sd_bus_message_exit_container(msg);
  }
  if (r >= 0) {
    sd_bus_message_exit_container(msg);
  }
  return any;
}

static int objects_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_NETWORK *n = c->n;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (call_live(c) && e) {
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - can't list NM's objects: %s\n",
              e->message);
  } else if (call_live(c)) {
    int r = sd_bus_message_enter_container(msg, 'a', "{oa{sa{sv}}}");
    while (r >= 0 &&
           sd_bus_message_enter_container(msg, 'e', "oa{sa{sv}}") > 0) {
      const char *path;
      if (sd_bus_message_read(msg, "o", &path) < 0) {
        break;
      }
      read_ifaces(n, path, msg);
      r = sd_bus_message_exit_container(msg);
    }
    n->loaded = 1;
    ctui_logf(E_INF,
              "[CTUI_WM:NETWORK] - NM: %d devices, %d access points, %d "
              "saved @ tick %d\n",
              n->device_count, n->ap_count, n->saved_count,
              ctui_tick_advance());
    changed(n);
  }
  free(c);
  return 0;
}

/* NM is (now) owner: start over from its objects */
static void nm_appeared(CTUI_WM_NETWORK *n, const char *owner) {
  ctui_wm_network_clear(n);
  ctui_wm_network_set(&n->owner, owner);
  g_generation++;
  CALL *c = call_new(n, "");
  if (sd_bus_call_method_async(n->bus, NULL, owner, CTUI_WM_NM_ROOT,
                               "org.freedesktop.DBus.ObjectManager",
                               "GetManagedObjects", objects_reply, c, "") < 0) {
    free(c);
  }
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const char *owner;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (!call_live(c)) {
  } else if (e) {
    /* NameHasNoOwner: not running (yet; NameOwnerChanged says when) */
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - no NetworkManager: %s\n", e->message);
    changed(c->n);
  } else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    nm_appeared(c->n, owner);
  }
  free(c);
  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_NETWORK *n = userdata;
  const char *name, *old, *owner;
  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strcmp(name, CTUI_WM_NM_NAME) != 0) {
    return 0;
  }
  if (owner[0]) {
    ctui_logf(E_INF, "[CTUI_WM:NETWORK] - NM is %s @ tick %d\n", owner,
              ctui_tick_advance());
    nm_appeared(n, owner);
  } else {
    ctui_logf(E_INF, "[CTUI_WM:NETWORK] - NM gone @ tick %d\n",
              ctui_tick_advance());
    ctui_wm_network_clear(n);
    free(n->owner);
    n->owner = NULL;
    changed(n);
  }
  return 0;
}

static void remove_iface(CTUI_WM_NETWORK *n, const char *path,
                         const char *iface) {
  void *e;
  if (strcmp(iface, CTUI_WM_NM_DEVICE) == 0 &&
      (e = find(n->devices, n->device_count, sizeof *n->devices, path))) {
    device_free(e);
    remove_at(n->devices, &n->device_count, sizeof *n->devices, e);
  } else if (strcmp(iface, CTUI_WM_NM_AP) == 0 &&
             (e = find(n->aps, n->ap_count, sizeof *n->aps, path))) {
    ap_free(e);
    remove_at(n->aps, &n->ap_count, sizeof *n->aps, e);
  } else if (strcmp(iface, CTUI_WM_NM_ACTIVE) == 0 &&
             (e = find(n->actives, n->active_count, sizeof *n->actives,
                       path))) {
    active_free(e);
    remove_at(n->actives, &n->active_count, sizeof *n->actives, e);
  } else if (strcmp(iface, CTUI_WM_NM_SAVED) == 0 &&
             (e = find(n->saved, n->saved_count, sizeof *n->saved, path))) {
    saved_free(e);
    remove_at(n->saved, &n->saved_count, sizeof *n->saved, e);
  }
}

/* InterfacesAdded/InterfacesRemoved */
static int on_objects(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_NETWORK *n = userdata;
  const char *path;
  if (!n->loaded || !from_nm(n, msg) ||
      sd_bus_message_read(msg, "o", &path) < 0) {
    return 0;
  }
  if (sd_bus_message_is_signal(msg, NULL, "InterfacesAdded")) {
    if (read_ifaces(n, path, msg)) {
      changed(n);
    }
    return 0;
  }
  if (!sd_bus_message_is_signal(msg, NULL, "InterfacesRemoved") ||
      sd_bus_message_enter_container(msg, 'a', "s") < 0) {
    return 0;
  }
  const char *iface;
  while (sd_bus_message_read(msg, "s", &iface) > 0) {
    remove_iface(n, path, iface);
  }
  changed(n);
  return 0;
}

static int on_props_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_NETWORK *n = userdata;
  const char *path = sd_bus_message_get_path(msg), *iface;
  if (!n->loaded || !path || !from_nm(n, msg) ||
      sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }
  /* only objects the store has: a signal can't bring one back */
  if (strcmp(iface, CTUI_WM_NM_NAME) != 0 &&
      !find(n->devices, n->device_count, sizeof *n->devices, path) &&
      !find(n->aps, n->ap_count, sizeof *n->aps, path) &&
      !find(n->actives, n->active_count, sizeof *n->actives, path) &&
      !find(n->saved, n->saved_count, sizeof *n->saved, path)) {
    return 0;
  }
  if (read_iface(n, path, iface, 0, msg)) {
    changed(n);
  }
  return 0;
}

static int on_settings_updated(sd_bus_message *msg, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  CTUI_WM_NETWORK *n = userdata;
  const char *path = sd_bus_message_get_path(msg);
  if (n->loaded && path && from_nm(n, msg) &&
      find(n->saved, n->saved_count, sizeof *n->saved, path)) {
    get_settings(n, path);
  }
  return 0;
}

int ctui_wm_network_bus(CTUI_WM_NETWORK *n, sd_bus *bus) {
  n->bus = bus;
  g_generation++;
  int r = sd_bus_add_match(bus, &n->slots[0],
                           "type='signal',sender='org.freedesktop.DBus',"
                           "interface='org.freedesktop.DBus',"
                           "member='NameOwnerChanged',"
                           "arg0='" CTUI_WM_NM_NAME "'",
                           on_owner_changed, n);
  if (r >= 0) {
    r = sd_bus_add_match(bus, &n->slots[1],
                         "type='signal',"
                         "interface='org.freedesktop.DBus.ObjectManager',"
                         "path='" CTUI_WM_NM_ROOT "'",
                         on_objects, n);
  }
  if (r >= 0) {
    r = sd_bus_add_match(bus, &n->slots[2],
                         "type='signal',"
                         "interface='org.freedesktop.DBus.Properties',"
                         "member='PropertiesChanged',"
                         "path_namespace='" CTUI_WM_NM_PATH "'",
                         on_props_changed, n);
  }
  if (r >= 0) {
    r = sd_bus_add_match(bus, &n->slots[3],
                         "type='signal',interface='" CTUI_WM_NM_SAVED "',"
                         "member='Updated'",
                         on_settings_updated, n);
  }
  CALL *c = call_new(n, "");
  if (r >= 0) {
    r = sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                                 "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "GetNameOwner",
                                 owner_reply, c, "s", CTUI_WM_NM_NAME);
  }
  if (r < 0) {
    free(c);
    ctui_logf(E_ERR, "[CTUI_WM:NETWORK] - can't join the bus: %s\n",
              strerror(-r));
    ctui_wm_network_free(n);
    return -1;
  }
  return 0;
}

void ctui_wm_network_free(CTUI_WM_NETWORK *n) {
  for (int i = 0; i < 4; i++) {
    n->slots[i] = sd_bus_slot_unref(n->slots[i]);
  }
  ctui_wm_network_clear(n);
  free(n->owner);
  free(n->wg_message);
  *n = (CTUI_WM_NETWORK){0};
  g_generation++;
}

/* --- commands --- */

static int command_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - %s refused: %s\n", c->what,
              e->message);
  }
  if (e && c->wg && call_live(c)) {
    ctui_wm_network_wg_refused(c->n, c->what, e);
  }
  free(c);
  return 0;
}

/* a method call on NM that may ask polkit (and its agent) for
 * permission; NULL on failure */
sd_bus_message *ctui_wm_network_method(CTUI_WM_NETWORK *n, const char *path,
                                       const char *iface, const char *member) {
  sd_bus_message *m = NULL;
  if (sd_bus_message_new_method_call(n->bus, &m, n->owner, path, iface,
                                     member) < 0) {
    return NULL;
  }
  sd_bus_message_set_allow_interactive_authorization(m, 1);
  return m;
}

/* sends m (unref'd); what: for the log; wg: a refusal is the WireGuard
 * message */
int ctui_wm_network_send(CTUI_WM_NETWORK *n, sd_bus_message *m, int r,
                         const char *what, int wg) {
  CALL *c = call_new(n, what);
  c->wg = wg;
  if (r >= 0) {
    /* polkit may wait for the user: give it time */
    r = sd_bus_call_async(n->bus, NULL, m, command_reply, c, 120 * 1000000ULL);
  }
  sd_bus_message_unref(m);
  if (r < 0) {
    free(c);
    ctui_logf(E_WRN, "[CTUI_WM:NETWORK] - can't send %s: %s\n", what,
              strerror(-r));
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:NETWORK] - %s @ tick %d\n", what,
            ctui_tick_advance());
  return 0;
}

static int send_call(CTUI_WM_NETWORK *n, sd_bus_message *m, int r,
                     const char *what) {
  return ctui_wm_network_send(n, m, r, what, 0);
}

static CTUI_WM_NET_DEVICE *device_named(CTUI_WM_NETWORK *n, const char *iface) {
  for (int i = 0; i < n->device_count; i++) {
    CTUI_WM_NET_DEVICE *d = &n->devices[i];
    if (d->managed && strcmp(str(d->iface), iface) == 0) {
      return d;
    }
  }
  return NULL;
}

/* the Wi-Fi device that sees ssid best, and that access point */
static CTUI_WM_NET_DEVICE *best_ap(CTUI_WM_NETWORK *n, const char *ssid,
                                   const char **ap_path) {
  CTUI_WM_NET_DEVICE *best = NULL;
  int strength = -1;
  *ap_path = "/";
  for (int i = 0; i < n->device_count; i++) {
    CTUI_WM_NET_DEVICE *d = &n->devices[i];
    if (!is_wifi(d)) {
      continue;
    }
    if (!best) {
      best = d;
    }
    for (int k = 0; k < d->ap_count; k++) {
      const CTUI_WM_NET_AP *ap = ap_of(n, d->aps[k]);
      if (ap && strcmp(ap->ssid, ssid) == 0 && ap->strength > strength) {
        strength = ap->strength;
        best = d;
        *ap_path = ap->path;
      }
    }
  }
  return best;
}

static int connect_wifi(CTUI_WM_NETWORK *n, const char *ssid) {
  const char *ap;
  CTUI_WM_NET_DEVICE *d = best_ap(n, ssid, &ap);
  if (!d) {
    return -1;
  }
  const CTUI_WM_NET_SAVED *saved = NULL;
  for (int i = 0; i < n->saved_count; i++) {
    const CTUI_WM_NET_SAVED *s = &n->saved[i];
    if (s->ssid && strcmp(str(s->type), CTUI_WM_NM_WIFI_TYPE) == 0 &&
        strcmp(s->ssid, ssid) == 0) {
      saved = s;
    }
  }
  char what[160];
  snprintf(what, sizeof what, "connect %.100s (%s)", ssid,
           saved ? "saved" : "new");
  sd_bus_message *m;
  int r;
  if (saved) {
    m = ctui_wm_network_method(n, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                               "ActivateConnection");
    r = m ? sd_bus_message_append(m, "ooo", saved->path, d->path, ap) : -1;
  } else {
    /* NM fills in the rest from the access point, and asks a secret
     * agent for the password */
    m = ctui_wm_network_method(n, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                               "AddAndActivateConnection");
    r = m ? sd_bus_message_append(m, "a{sa{sv}}oo", 0, d->path, ap) : -1;
  }
  return m ? send_call(n, m, r, what) : -1;
}

/* every saved Wi-Fi connection for ssid deleted (its password too) */
static int forget_wifi(CTUI_WM_NETWORK *n, const char *ssid) {
  int sent = 0;
  for (int i = 0; i < n->saved_count; i++) {
    const CTUI_WM_NET_SAVED *s = &n->saved[i];
    if (s->ssid && strcmp(str(s->type), CTUI_WM_NM_WIFI_TYPE) == 0 &&
        strcmp(s->ssid, ssid) == 0) {
      char what[160];
      snprintf(what, sizeof what, "forget %.100s", ssid);
      sd_bus_message *m =
          ctui_wm_network_method(n, s->path, CTUI_WM_NM_SAVED, "Delete");
      sent |= m && send_call(n, m, 0, what) == 0;
    }
  }
  return sent ? 0 : -1;
}

static int disconnect_wifi(CTUI_WM_NETWORK *n, const char *ssid) {
  for (int i = 0; i < n->device_count; i++) {
    CTUI_WM_NET_DEVICE *d = &n->devices[i];
    const char *on = is_wifi(d) ? device_ssid(n, d) : NULL;
    if (on && strcmp(on, ssid) == 0) {
      char what[160];
      snprintf(what, sizeof what, "disconnect %.100s", ssid);
      sd_bus_message *m = ctui_wm_network_method(
          n, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME, "DeactivateConnection");
      return m ? send_call(n, m, sd_bus_message_append(m, "o", d->active), what)
               : -1;
    }
  }
  return -1;
}

int ctui_wm_network_command(CTUI_WM_NETWORK *n, const char *action,
                            const char *ssid, const char *device, int value) {
  if (!n->bus || !n->owner || !n->loaded) {
    return -1;
  }
  sd_bus_message *m;
  if (strcmp(action, "wifi") == 0) {
    m = ctui_wm_network_method(n, CTUI_WM_NM_PATH,
                               "org.freedesktop.DBus.Properties", "Set");
    return m ? send_call(n, m,
                         sd_bus_message_append(m, "ssv", CTUI_WM_NM_NAME,
                                               "WirelessEnabled", "b", !!value),
                         value ? "wifi on" : "wifi off")
             : -1;
  }
  if (strcmp(action, "scan") == 0) {
    int sent = 0;
    for (int i = 0; i < n->device_count; i++) {
      CTUI_WM_NET_DEVICE *d = &n->devices[i];
      if (is_wifi(d) && d->state > CTUI_WM_NM_DEVICE_UNAVAILABLE &&
          (m = ctui_wm_network_method(n, d->path, CTUI_WM_NM_WIRELESS,
                                      "RequestScan"))) {
        sent |=
            send_call(n, m, sd_bus_message_append(m, "a{sv}", 0), "scan") == 0;
      }
    }
    return sent ? 0 : -1;
  }
  if (strcmp(action, "forget") == 0) {
    return ssid && ssid[0] ? forget_wifi(n, ssid) : -1;
  }
  int connect = strcmp(action, "connect") == 0;
  if (!connect && strcmp(action, "disconnect") != 0) {
    return -1;
  }
  if (ssid && ssid[0]) {
    return connect ? connect_wifi(n, ssid) : disconnect_wifi(n, ssid);
  }
  CTUI_WM_NET_DEVICE *d = device ? device_named(n, device) : NULL;
  if (!d) {
    return -1;
  }
  char what[160];
  snprintf(what, sizeof what, "%s %.100s", action, str(d->iface));
  if (connect) {
    /* "/": NM picks the best saved connection for the device */
    m = ctui_wm_network_method(n, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                               "ActivateConnection");
    return m ? send_call(n, m,
                         sd_bus_message_append(m, "ooo", "/", d->path, "/"),
                         what)
             : -1;
  }
  if (!d->active || strcmp(d->active, "/") == 0) {
    return -1;
  }
  m = ctui_wm_network_method(n, CTUI_WM_NM_PATH, CTUI_WM_NM_NAME,
                             "DeactivateConnection");
  return m ? send_call(n, m, sd_bus_message_append(m, "o", d->active), what)
           : -1;
}
