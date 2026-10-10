/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/bluetooth.h"

#include "json/json.h"

#include "ctui.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CTUI_WM_BZ_NAME "org.bluez"
#define CTUI_WM_BZ_ADAPTER CTUI_WM_BZ_NAME ".Adapter1"
#define CTUI_WM_BZ_DEVICE CTUI_WM_BZ_NAME ".Device1"
#define CTUI_WM_BZ_BATTERY CTUI_WM_BZ_NAME ".Battery1"
#define CTUI_WM_BZ_PROPS "org.freedesktop.DBus.Properties"

/* --- the store --- */

void ctui_wm_bluetooth_init(CTUI_WM_BLUETOOTH *bt) {
  *bt = (CTUI_WM_BLUETOOTH){0};
}

static void changed(CTUI_WM_BLUETOOTH *bt) {
  if (bt->changed) {
    bt->changed(bt, bt->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static const char *str(const char *s) { return s ? s : ""; }

static void adapter_free(CTUI_WM_BT_ADAPTER *a) {
  free(a->path);
  free(a->name);
  free(a->power_state);
}

static void device_free(CTUI_WM_BT_DEVICE *d) {
  free(d->path);
  free(d->name);
  free(d->address);
  free(d->icon);
  free(d->adapter);
}

CTUI_WM_BT_ADAPTER *ctui_wm_bluetooth_adapter(CTUI_WM_BLUETOOTH *bt,
                                              const char *path) {
  for (int i = 0; i < bt->adapter_count; i++) {
    if (strcmp(bt->adapters[i].path, path) == 0) {
      return &bt->adapters[i];
    }
  }
  bt->adapters = realloc(bt->adapters, (size_t)(bt->adapter_count + 1) *
                                           sizeof *bt->adapters);
  CTUI_WM_BT_ADAPTER *a = &bt->adapters[bt->adapter_count++];
  *a = (CTUI_WM_BT_ADAPTER){.path = strdup(path)};
  return a;
}

CTUI_WM_BT_DEVICE *ctui_wm_bluetooth_device(CTUI_WM_BLUETOOTH *bt,
                                            const char *path) {
  for (int i = 0; i < bt->device_count; i++) {
    if (strcmp(bt->devices[i].path, path) == 0) {
      return &bt->devices[i];
    }
  }
  bt->devices = realloc(bt->devices,
                        (size_t)(bt->device_count + 1) * sizeof *bt->devices);
  CTUI_WM_BT_DEVICE *d = &bt->devices[bt->device_count++];
  *d = (CTUI_WM_BT_DEVICE){.path = strdup(path), .battery = -1};
  return d;
}

static CTUI_WM_BT_DEVICE *find_device(CTUI_WM_BLUETOOTH *bt, const char *path) {
  for (int i = 0; path && i < bt->device_count; i++) {
    if (strcmp(bt->devices[i].path, path) == 0) {
      return &bt->devices[i];
    }
  }
  return NULL;
}

static CTUI_WM_BT_ADAPTER *find_adapter(CTUI_WM_BLUETOOTH *bt,
                                        const char *path) {
  for (int i = 0; path && i < bt->adapter_count; i++) {
    if (strcmp(bt->adapters[i].path, path) == 0) {
      return &bt->adapters[i];
    }
  }
  return NULL;
}

static void clear(CTUI_WM_BLUETOOTH *bt) {
  for (int i = 0; i < bt->adapter_count; i++) {
    adapter_free(&bt->adapters[i]);
  }
  for (int i = 0; i < bt->device_count; i++) {
    device_free(&bt->devices[i]);
  }
  free(bt->adapters);
  free(bt->devices);
  bt->adapters = NULL;
  bt->devices = NULL;
  bt->adapter_count = bt->device_count = 0;
  bt->loaded = 0;
  bt->scan_until = 0;
}

const CTUI_WM_BT_ADAPTER *ctui_wm_bluetooth_main(const CTUI_WM_BLUETOOTH *bt) {
  const CTUI_WM_BT_ADAPTER *best = NULL;
  for (int i = 0; i < bt->adapter_count; i++) {
    if (!best || strcmp(bt->adapters[i].path, best->path) < 0) {
      best = &bt->adapters[i];
    }
  }
  return best;
}

/* --- the JSON --- */

/* bluez's icon name -> a short kind */
static const char *kind_of(const char *icon) {
  static const struct {
    const char *prefix, *kind;
  } kinds[] = {
      {"audio-", "audio"},
      {"input-mouse", "mouse"},
      {"input-keyboard", "keyboard"},
      {"input-gaming", "gaming"},
      {"input-tablet", "tablet"},
      {"phone", "phone"},
      {"computer", "computer"},
      {"camera", "camera"},
      {"printer", "printer"},
      {"network", "network"},
  };
  for (size_t i = 0; icon && i < sizeof kinds / sizeof *kinds; i++) {
    if (strncmp(icon, kinds[i].prefix, strlen(kinds[i].prefix)) == 0) {
      return kinds[i].kind;
    }
  }
  return "";
}

static const char *state_of(const CTUI_WM_BT_DEVICE *d) {
  return d->connected    ? "connected"
         : d->connecting ? "connecting"
         : d->paired     ? "paired"
                         : "new";
}

static int rank(const CTUI_WM_BT_DEVICE *d) {
  return d->connected ? 0 : d->connecting ? 1 : d->paired ? 2 : 3;
}

static int device_cmp(const void *pa, const void *pb) {
  const CTUI_WM_BT_DEVICE *a = *(CTUI_WM_BT_DEVICE *const *)pa;
  const CTUI_WM_BT_DEVICE *b = *(CTUI_WM_BT_DEVICE *const *)pb;
  if (rank(a) != rank(b)) {
    return rank(a) - rank(b);
  }
  /* unpaired ones by signal: closest first */
  if (rank(a) == 3 && a->rssi != b->rssi) {
    return (b->rssi ? b->rssi : -1000) - (a->rssi ? a->rssi : -1000);
  }
  int c = strcasecmp(str(a->name), str(b->name));
  return c ? c : strcmp(a->path, b->path);
}

void ctui_wm_bluetooth_json(const CTUI_WM_BLUETOOTH *bt, CTUI_BUF *out) {
  ctui_buf_printf(out, "{\"bluetooth\":{\"loaded\":%s,\"adapter\":",
                  bt->loaded ? "true" : "false");
  const CTUI_WM_BT_ADAPTER *a = ctui_wm_bluetooth_main(bt);
  if (!a) {
    ctui_buf_printf(out, "null,\"devices\":[]}}");
    return;
  }
  ctui_buf_add(out, "{\"name\":", 8);
  ctui_json_quote(out, str(a->name));
  ctui_buf_printf(out,
                  ",\"powered\":%s,\"blocked\":%s,\"discovering\":%s},"
                  "\"devices\":[",
                  a->powered ? "true" : "false",
                  strcmp(str(a->power_state), "off-blocked") == 0 ? "true"
                                                                  : "false",
                  a->discovering ? "true" : "false");
  const CTUI_WM_BT_DEVICE *order[bt->device_count + 1];
  memset(order, 0, sizeof order);
  int n = 0;
  for (int i = 0; i < bt->device_count; i++) {
    const CTUI_WM_BT_DEVICE *d = &bt->devices[i];
    if (strcmp(str(d->adapter), a->path) == 0 &&
        (d->paired || d->connected || (a->discovering && d->named))) {
      order[n++] = d;
    }
  }
  qsort(order, (size_t)n, sizeof *order, device_cmp);
  for (int i = 0; i < n; i++) {
    const CTUI_WM_BT_DEVICE *d = order[i];
    ctui_buf_add(out, i ? ",{\"address\":" : "{\"address\":", i ? 12 : 11);
    ctui_json_quote(out, str(d->address));
    ctui_buf_add(out, ",\"name\":", 8);
    ctui_json_quote(out, str(d->name));
    ctui_buf_printf(out, ",\"kind\":\"%s\",\"state\":\"%s\",\"battery\":%d}",
                    kind_of(d->icon), state_of(d), d->battery);
  }
  ctui_buf_add(out, "]}}", 3);
}

/* --- reading properties --- */

static int read_typed(sd_bus_message *msg, const char *type, const char *want,
                      void *out) {
  if (strcmp(type, want) != 0) {
    return 0;
  }
  int r = sd_bus_message_read(msg, "v", want, out);
  return r < 0 ? r : 1;
}

static int read_string(sd_bus_message *msg, const char *type, char **field) {
  const char *s;
  int r = strcmp(type, "o") == 0 ? read_typed(msg, type, "o", &s)
                                 : read_typed(msg, type, "s", &s);
  if (r > 0) {
    set_str(field, s);
  }
  return r;
}

typedef enum { KIND_ADAPTER, KIND_DEVICE, KIND_BATTERY } KIND;

/* one property: 1 read, 0 not ours (the caller skips it), < 0 malformed */
static int read_prop(KIND kind, void *obj, const char *key, const char *type,
                     sd_bus_message *msg) {
  if (kind == KIND_ADAPTER) {
    CTUI_WM_BT_ADAPTER *a = obj;
    if (strcmp(key, "Alias") == 0) {
      return read_string(msg, type, &a->name);
    }
    if (strcmp(key, "PowerState") == 0) {
      return read_string(msg, type, &a->power_state);
    }
    if (strcmp(key, "Powered") == 0) {
      return read_typed(msg, type, "b", &a->powered);
    }
    if (strcmp(key, "Discovering") == 0) {
      return read_typed(msg, type, "b", &a->discovering);
    }
    return 0;
  }
  CTUI_WM_BT_DEVICE *d = obj;
  if (kind == KIND_BATTERY) {
    uint8_t pct;
    int r =
        strcmp(key, "Percentage") == 0 ? read_typed(msg, type, "y", &pct) : 0;
    if (r > 0) {
      d->battery = pct;
    }
    return r;
  }
  if (strcmp(key, "Alias") == 0) {
    return read_string(msg, type, &d->name);
  }
  if (strcmp(key, "Name") == 0) {
    d->named = 1;
    return 0; /* Alias has it (or the user's rename) */
  }
  if (strcmp(key, "Address") == 0) {
    return read_string(msg, type, &d->address);
  }
  if (strcmp(key, "Icon") == 0) {
    return read_string(msg, type, &d->icon);
  }
  if (strcmp(key, "Adapter") == 0) {
    return read_string(msg, type, &d->adapter);
  }
  if (strcmp(key, "Paired") == 0) {
    return read_typed(msg, type, "b", &d->paired);
  }
  if (strcmp(key, "Connected") == 0) {
    int r = read_typed(msg, type, "b", &d->connected);
    if (r > 0 && d->connected) {
      d->connecting = 0;
    }
    return r;
  }
  if (strcmp(key, "Trusted") == 0) {
    return read_typed(msg, type, "b", &d->trusted);
  }
  if (strcmp(key, "RSSI") == 0) {
    int16_t rssi;
    int r = read_typed(msg, type, "n", &rssi);
    if (r > 0) {
      d->rssi = rssi;
    }
    return r;
  }
  return 0;
}

static int read_props(KIND kind, void *obj, sd_bus_message *msg) {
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
    r = read_prop(kind, obj, key, type, msg);
    if (r == 0) {
      r = sd_bus_message_skip(msg, "v");
    }
    if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
      return r;
    }
  }
  return r < 0 ? r : sd_bus_message_exit_container(msg);
}

/* an interface's a{sv} for the object at path; added: it's new (creates
 * the object). 1 if it's one we follow. */
static int read_iface(CTUI_WM_BLUETOOTH *bt, const char *path,
                      const char *iface, int added, sd_bus_message *msg) {
  KIND kind;
  void *obj;
  if (strcmp(iface, CTUI_WM_BZ_ADAPTER) == 0) {
    kind = KIND_ADAPTER;
    obj = added ? ctui_wm_bluetooth_adapter(bt, path) : find_adapter(bt, path);
  } else if (strcmp(iface, CTUI_WM_BZ_DEVICE) == 0 ||
             strcmp(iface, CTUI_WM_BZ_BATTERY) == 0) {
    kind =
        iface[strlen(CTUI_WM_BZ_NAME) + 1] == 'D' ? KIND_DEVICE : KIND_BATTERY;
    obj = added ? ctui_wm_bluetooth_device(bt, path) : find_device(bt, path);
  } else {
    obj = NULL;
  }
  if (!obj) {
    sd_bus_message_skip(msg, "a{sv}");
    return 0;
  }
  if (read_props(kind, obj, msg) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:BLUETOOTH] - malformed %s on %s\n", iface, path);
  }
  return 1;
}

static int read_ifaces(CTUI_WM_BLUETOOTH *bt, const char *path,
                       sd_bus_message *msg) {
  int any = 0, r = sd_bus_message_enter_container(msg, 'a', "{sa{sv}}");
  while (r >= 0 &&
         (r = sd_bus_message_enter_container(msg, 'e', "sa{sv}")) > 0) {
    const char *iface;
    if ((r = sd_bus_message_read(msg, "s", &iface)) < 0) {
      break;
    }
    any |= read_iface(bt, path, iface, 1, msg);
    r = sd_bus_message_exit_container(msg);
  }
  if (r >= 0) {
    sd_bus_message_exit_container(msg);
  }
  return any;
}

/* --- the bus side --- */

/* an async call's context: dropped if the store has been freed/re-joined
 * since. what: the device's path, or "" for the adapter */
typedef enum {
  STEP_PLAIN,   /* nothing follows */
  STEP_PAIR,    /* Pair: trust it next */
  STEP_TRUST,   /* Trusted: connect it next */
  STEP_CONNECT, /* Connect: Connected=true clears "connecting" */
} STEP;

typedef struct {
  CTUI_WM_BLUETOOTH *bt;
  unsigned generation;
  STEP step;
  int value; /* for a property Set */
  char what[];
} CALL;

/* bumped when the calls in flight go stale (the service gone, the state
 * freed); process-wide on purpose: the async calls are floating and point
 * at the state, which a reload frees and inits again in place -- a count
 * kept in it would start over and match a late reply from before */
static unsigned g_generation;

static CALL *call_new(CTUI_WM_BLUETOOTH *bt, const char *what) {
  size_t len = strlen(what);
  CALL *c = malloc(sizeof(*c) + len + 1);
  c->bt = bt;
  c->generation = g_generation;
  c->step = STEP_PLAIN;
  c->value = 0;
  memcpy(c->what, what, len + 1);
  return c;
}

static int call_live(const CALL *c) {
  return c->bt->bus && c->generation == g_generation;
}

static int from_bluez(const CTUI_WM_BLUETOOTH *bt, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return bt->owner && sender && strcmp(sender, bt->owner) == 0;
}

static int objects_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_BLUETOOTH *bt = c->bt;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (call_live(c) && e) {
    ctui_logf(E_WRN, "[CTUI_WM:BLUETOOTH] - can't list bluez's objects: %s\n",
              e->message);
  } else if (call_live(c)) {
    int r = sd_bus_message_enter_container(msg, 'a', "{oa{sa{sv}}}");
    while (r >= 0 &&
           sd_bus_message_enter_container(msg, 'e', "oa{sa{sv}}") > 0) {
      const char *path;
      if (sd_bus_message_read(msg, "o", &path) < 0) {
        break;
      }
      read_ifaces(bt, path, msg);
      r = sd_bus_message_exit_container(msg);
    }
    bt->loaded = 1;
    ctui_logf(E_INF,
              "[CTUI_WM:BLUETOOTH] - bluez: %d adapters, %d devices @ tick "
              "%d\n",
              bt->adapter_count, bt->device_count, ctui_tick_advance());
    changed(bt);
  }
  free(c);
  return 0;
}

static void bluez_appeared(CTUI_WM_BLUETOOTH *bt, const char *owner) {
  clear(bt);
  set_str(&bt->owner, owner);
  g_generation++;
  CALL *c = call_new(bt, "");
  if (sd_bus_call_method_async(bt->bus, NULL, owner, "/",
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
    ctui_logf(E_WRN, "[CTUI_WM:BLUETOOTH] - no bluetoothd: %s\n", e->message);
    changed(c->bt);
  } else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    bluez_appeared(c->bt, owner);
  }
  free(c);
  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_BLUETOOTH *bt = userdata;
  const char *name, *old, *owner;
  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strcmp(name, CTUI_WM_BZ_NAME) != 0) {
    return 0;
  }
  ctui_logf(E_INF, "[CTUI_WM:BLUETOOTH] - bluetoothd %s @ tick %d\n",
            owner[0] ? "is back" : "gone", ctui_tick_advance());
  if (owner[0]) {
    bluez_appeared(bt, owner);
  } else {
    clear(bt);
    free(bt->owner);
    bt->owner = NULL;
    changed(bt);
  }
  return 0;
}

static void remove_iface(CTUI_WM_BLUETOOTH *bt, const char *path,
                         const char *iface) {
  if (strcmp(iface, CTUI_WM_BZ_DEVICE) == 0) {
    CTUI_WM_BT_DEVICE *d = find_device(bt, path);
    if (d) {
      device_free(d);
      int i = (int)(d - bt->devices);
      memmove(d, d + 1, (size_t)(bt->device_count - i - 1) * sizeof *d);
      bt->device_count--;
    }
  } else if (strcmp(iface, CTUI_WM_BZ_BATTERY) == 0) {
    CTUI_WM_BT_DEVICE *d = find_device(bt, path);
    if (d) {
      d->battery = -1;
    }
  } else if (strcmp(iface, CTUI_WM_BZ_ADAPTER) == 0) {
    CTUI_WM_BT_ADAPTER *a = find_adapter(bt, path);
    if (a) {
      adapter_free(a);
      int i = (int)(a - bt->adapters);
      memmove(a, a + 1, (size_t)(bt->adapter_count - i - 1) * sizeof *a);
      bt->adapter_count--;
    }
  }
}

/* InterfacesAdded/InterfacesRemoved */
static int on_objects(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BLUETOOTH *bt = userdata;
  const char *path;
  if (!bt->loaded || !from_bluez(bt, msg) ||
      sd_bus_message_read(msg, "o", &path) < 0) {
    return 0;
  }
  if (sd_bus_message_is_signal(msg, NULL, "InterfacesAdded")) {
    if (read_ifaces(bt, path, msg)) {
      changed(bt);
    }
    return 0;
  }
  if (!sd_bus_message_is_signal(msg, NULL, "InterfacesRemoved") ||
      sd_bus_message_enter_container(msg, 'a', "s") < 0) {
    return 0;
  }
  const char *iface;
  while (sd_bus_message_read(msg, "s", &iface) > 0) {
    remove_iface(bt, path, iface);
  }
  changed(bt);
  return 0;
}

static int on_props_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_BLUETOOTH *bt = userdata;
  const char *path = sd_bus_message_get_path(msg), *iface;
  if (!bt->loaded || !path || !from_bluez(bt, msg) ||
      sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }
  if (read_iface(bt, path, iface, 0, msg)) {
    changed(bt);
  }
  return 0;
}

int ctui_wm_bluetooth_bus(CTUI_WM_BLUETOOTH *bt, sd_bus *bus) {
  bt->bus = bus;
  g_generation++;
  int r = sd_bus_add_match(bus, &bt->slots[0],
                           "type='signal',sender='org.freedesktop.DBus',"
                           "interface='org.freedesktop.DBus',"
                           "member='NameOwnerChanged',"
                           "arg0='" CTUI_WM_BZ_NAME "'",
                           on_owner_changed, bt);
  if (r >= 0) {
    r = sd_bus_add_match(bus, &bt->slots[1],
                         "type='signal',"
                         "interface='org.freedesktop.DBus.ObjectManager',"
                         "path='/'",
                         on_objects, bt);
  }
  if (r >= 0) {
    r = sd_bus_add_match(bus, &bt->slots[2],
                         "type='signal',"
                         "interface='" CTUI_WM_BZ_PROPS "',"
                         "member='PropertiesChanged',"
                         "path_namespace='/org/bluez'",
                         on_props_changed, bt);
  }
  CALL *c = call_new(bt, "");
  if (r >= 0) {
    r = sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                                 "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "GetNameOwner",
                                 owner_reply, c, "s", CTUI_WM_BZ_NAME);
  }
  if (r < 0) {
    free(c);
    ctui_logf(E_ERR, "[CTUI_WM:BLUETOOTH] - can't join the bus: %s\n",
              strerror(-r));
    ctui_wm_bluetooth_free(bt);
    return -1;
  }
  return 0;
}

void ctui_wm_bluetooth_free(CTUI_WM_BLUETOOTH *bt) {
  for (int i = 0; i < 3; i++) {
    bt->slots[i] = sd_bus_slot_unref(bt->slots[i]);
  }
  clear(bt);
  free(bt->owner);
  *bt = (CTUI_WM_BLUETOOTH){0};
  g_generation++;
}

/* --- commands --- */

static int command_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err);

/* calls member on path (a device or adapter) with c (owned) as the
 * reply's context; "Trusted"/"Powered" set that property to c->value */
static int send_call(CTUI_WM_BLUETOOTH *bt, CALL *c, const char *path,
                     const char *iface, const char *member) {
  sd_bus_message *m = NULL;
  int is_set = strcmp(member, "Trusted") == 0 || strcmp(member, "Powered") == 0;
  int r = sd_bus_message_new_method_call(bt->bus, &m, bt->owner, path,
                                         is_set ? CTUI_WM_BZ_PROPS : iface,
                                         is_set ? "Set" : member);
  if (r >= 0) {
    sd_bus_message_set_allow_interactive_authorization(m, 1);
    if (is_set) {
      r = sd_bus_message_append(m, "ssv", iface, member, "b", c->value);
    } else if (strcmp(member, "RemoveDevice") == 0) {
      r = sd_bus_message_append(m, "o", c->what); /* the device's path */
    }
  }
  if (r >= 0) {
    /* Pair waits for the user to confirm a code on both ends */
    r = sd_bus_call_async(bt->bus, NULL, m, command_reply, c, 120 * 1000000ULL);
  }
  sd_bus_message_unref(m);
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:BLUETOOTH] - can't send %s: %s\n", member,
              strerror(-r));
    free(c);
  }
  return r < 0 ? -1 : 0;
}

static int command_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_BLUETOOTH *bt = c->bt;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  CTUI_WM_BT_DEVICE *d = call_live(c) ? find_device(bt, c->what) : NULL;
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:BLUETOOTH] - %s refused: %s\n",
              c->what[0] ? c->what : "adapter", e->message);
    if (d && d->connecting) {
      d->connecting = 0;
      changed(bt);
    }
  } else if (d && (c->step == STEP_PAIR || c->step == STEP_TRUST)) {
    /* paired: trust it (so it may reconnect by itself), then connect */
    CALL *next = call_new(bt, c->what);
    next->step = c->step == STEP_PAIR ? STEP_TRUST : STEP_CONNECT;
    next->value = 1;
    send_call(bt, next, d->path, CTUI_WM_BZ_DEVICE,
              c->step == STEP_PAIR ? "Trusted" : "Connect");
  }
  free(c);
  return 0;
}

static CTUI_WM_BT_DEVICE *device_by_address(CTUI_WM_BLUETOOTH *bt,
                                            const char *address) {
  const CTUI_WM_BT_ADAPTER *a = ctui_wm_bluetooth_main(bt);
  for (int i = 0; a && address && i < bt->device_count; i++) {
    CTUI_WM_BT_DEVICE *d = &bt->devices[i];
    if (strcmp(str(d->address), address) == 0 &&
        strcmp(str(d->adapter), a->path) == 0) {
      return d;
    }
  }
  return NULL;
}

long ctui_wm_bluetooth_next_ms(const CTUI_WM_BLUETOOTH *bt, long now_ms) {
  if (!bt->scan_until) {
    return -1;
  }
  return bt->scan_until > now_ms ? bt->scan_until - now_ms : 0;
}

static int adapter_call(CTUI_WM_BLUETOOTH *bt, const char *member, int value) {
  const CTUI_WM_BT_ADAPTER *a = ctui_wm_bluetooth_main(bt);
  if (!a) {
    return -1;
  }
  CALL *c = call_new(bt, "");
  c->value = value;
  ctui_logf(E_INF, "[CTUI_WM:BLUETOOTH] - %s %d @ tick %d\n", member, value,
            ctui_tick_advance());
  return send_call(bt, c, a->path, CTUI_WM_BZ_ADAPTER, member);
}

void ctui_wm_bluetooth_tick(CTUI_WM_BLUETOOTH *bt, long now_ms) {
  if (!bt->scan_until || now_ms < bt->scan_until) {
    return;
  }
  bt->scan_until = 0;
  const CTUI_WM_BT_ADAPTER *a = ctui_wm_bluetooth_main(bt);
  if (bt->bus && bt->owner && a && a->discovering) {
    adapter_call(bt, "StopDiscovery", 0);
  }
}

int ctui_wm_bluetooth_command(CTUI_WM_BLUETOOTH *bt, const char *action,
                              const char *address, int value, long now_ms) {
  if (!bt->bus || !bt->owner || !bt->loaded) {
    return -1;
  }
  if (strcmp(action, "power") == 0) {
    return adapter_call(bt, "Powered", value);
  }
  if (strcmp(action, "scan") == 0) {
    if (!value) {
      bt->scan_until = now_ms; /* the next tick stops it */
      return 0;
    }
    bt->scan_until = now_ms + CTUI_WM_BT_SCAN_MS;
    return adapter_call(bt, "StartDiscovery", 1);
  }
  CTUI_WM_BT_DEVICE *d = device_by_address(bt, address);
  if (!d) {
    return -1;
  }
  CALL *c = call_new(bt, d->path);
  ctui_logf(E_INF, "[CTUI_WM:BLUETOOTH] - %s %s @ tick %d\n", action,
            str(d->name), ctui_tick_advance());
  if (strcmp(action, "disconnect") == 0) {
    return send_call(bt, c, d->path, CTUI_WM_BZ_DEVICE, "Disconnect");
  }
  if (strcmp(action, "remove") == 0) {
    /* unpaired and forgotten: bluez drops its keys and the device */
    return d->adapter ? send_call(bt, c, d->adapter, CTUI_WM_BZ_ADAPTER,
                                  "RemoveDevice")
                      : (free(c), -1);
  }
  int pair = strcmp(action, "pair") == 0;
  if (!pair && strcmp(action, "connect") != 0) {
    free(c);
    return -1;
  }
  d->connecting = 1;
  changed(bt);
  c->step = pair ? STEP_PAIR : STEP_CONNECT;
  return send_call(bt, c, d->path, CTUI_WM_BZ_DEVICE,
                   pair ? "Pair" : "Connect");
}
