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

void ctui_wm_bluetooth_init(CTUI_WM_BLUETOOTH *bluetooth) {
  *bluetooth = (CTUI_WM_BLUETOOTH){0};
}

static void changed(CTUI_WM_BLUETOOTH *bluetooth) {
  if (bluetooth->changed) {
    bluetooth->changed(bluetooth, bluetooth->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static const char *str(const char *text) { return text ? text : ""; }

static void adapter_free(CTUI_WM_BT_ADAPTER *adapter) {
  free(adapter->path);
  free(adapter->name);
  free(adapter->power_state);
}

static void device_free(CTUI_WM_BT_DEVICE *device) {
  free(device->path);
  free(device->name);
  free(device->address);
  free(device->icon);
  free(device->adapter);
}

CTUI_WM_BT_ADAPTER *ctui_wm_bluetooth_adapter(CTUI_WM_BLUETOOTH *bluetooth,
                                              const char *path) {
  for (int i = 0; i < bluetooth->adapter_count; i++) {
    if (strcmp(bluetooth->adapters[i].path, path) == 0) {
      return &bluetooth->adapters[i];
    }
  }

  bluetooth->adapters =
      realloc(bluetooth->adapters, (size_t)(bluetooth->adapter_count + 1) *
                                       sizeof *bluetooth->adapters);
  CTUI_WM_BT_ADAPTER *adapter =
      &bluetooth->adapters[bluetooth->adapter_count++];

  *adapter = (CTUI_WM_BT_ADAPTER){.path = strdup(path)};
  return adapter;
}

CTUI_WM_BT_DEVICE *ctui_wm_bluetooth_device(CTUI_WM_BLUETOOTH *bluetooth,
                                            const char *path) {
  for (int i = 0; i < bluetooth->device_count; i++) {
    if (strcmp(bluetooth->devices[i].path, path) == 0) {
      return &bluetooth->devices[i];
    }
  }

  bluetooth->devices =
      realloc(bluetooth->devices, (size_t)(bluetooth->device_count + 1) *
                                      sizeof *bluetooth->devices);
  CTUI_WM_BT_DEVICE *device = &bluetooth->devices[bluetooth->device_count++];

  *device = (CTUI_WM_BT_DEVICE){.path = strdup(path), .battery = -1};
  return device;
}

static CTUI_WM_BT_DEVICE *find_device(CTUI_WM_BLUETOOTH *bluetooth,
                                      const char *path) {
  for (int i = 0; path && i < bluetooth->device_count; i++) {
    if (strcmp(bluetooth->devices[i].path, path) == 0) {
      return &bluetooth->devices[i];
    }
  }

  return NULL;
}

static CTUI_WM_BT_ADAPTER *find_adapter(CTUI_WM_BLUETOOTH *bluetooth,
                                        const char *path) {
  for (int i = 0; path && i < bluetooth->adapter_count; i++) {
    if (strcmp(bluetooth->adapters[i].path, path) == 0) {
      return &bluetooth->adapters[i];
    }
  }

  return NULL;
}

static void clear(CTUI_WM_BLUETOOTH *bluetooth) {
  for (int i = 0; i < bluetooth->adapter_count; i++) {
    adapter_free(&bluetooth->adapters[i]);
  }

  for (int i = 0; i < bluetooth->device_count; i++) {
    device_free(&bluetooth->devices[i]);
  }

  free(bluetooth->adapters);
  free(bluetooth->devices);
  bluetooth->adapters = NULL;
  bluetooth->devices = NULL;
  bluetooth->adapter_count = bluetooth->device_count = 0;
  bluetooth->loaded = 0;
  bluetooth->scan_until = 0;
}

const CTUI_WM_BT_ADAPTER *
ctui_wm_bluetooth_main(const CTUI_WM_BLUETOOTH *bluetooth) {
  const CTUI_WM_BT_ADAPTER *best = NULL;
  for (int i = 0; i < bluetooth->adapter_count; i++) {
    if (!best || strcmp(bluetooth->adapters[i].path, best->path) < 0) {
      best = &bluetooth->adapters[i];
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

static const char *state_of(const CTUI_WM_BT_DEVICE *device) {
  return device->connected    ? "connected"
         : device->connecting ? "connecting"
         : device->paired     ? "paired"
                              : "new";
}

static int rank(const CTUI_WM_BT_DEVICE *device) {
  return device->connected    ? 0
         : device->connecting ? 1
         : device->paired     ? 2
                              : 3;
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

  int order = strcasecmp(str(a->name), str(b->name));
  return order ? order : strcmp(a->path, b->path);
}

void ctui_wm_bluetooth_json(const CTUI_WM_BLUETOOTH *bluetooth, CTUI_BUF *out) {
  ctui_buf_printf(out, "{\"bluetooth\":{\"loaded\":%s,\"adapter\":",
                  bluetooth->loaded ? "true" : "false");
  const CTUI_WM_BT_ADAPTER *bt_adapter = ctui_wm_bluetooth_main(bluetooth);

  if (!bt_adapter) {
    ctui_buf_printf(out, "null,\"devices\":[]}}");
    return;
  }

  ctui_buf_add(out, "{\"name\":", 8);
  ctui_json_quote(out, str(bt_adapter->name));
  ctui_buf_printf(out,
                  ",\"powered\":%s,\"blocked\":%s,\"discovering\":%s},"
                  "\"devices\":[",
                  bt_adapter->powered ? "true" : "false",
                  strcmp(str(bt_adapter->power_state), "off-blocked") == 0
                      ? "true"
                      : "false",
                  bt_adapter->discovering ? "true" : "false");
  const CTUI_WM_BT_DEVICE *order[bluetooth->device_count + 1];
  memset(order, 0, sizeof order);
  int count = 0;

  for (int i = 0; i < bluetooth->device_count; i++) {
    const CTUI_WM_BT_DEVICE *device = &bluetooth->devices[i];
    if (strcmp(str(device->adapter), bt_adapter->path) == 0 &&
        (device->paired || device->connected ||
         (bt_adapter->discovering && device->named))) {
      order[count++] = device;
    }
  }

  qsort(order, (size_t)count, sizeof *order, device_cmp);
  for (int i = 0; i < count; i++) {
    const CTUI_WM_BT_DEVICE *bt_device = order[i];
    ctui_buf_add(out, i ? ",{\"address\":" : "{\"address\":", i ? 12 : 11);
    ctui_json_quote(out, str(bt_device->address));
    ctui_buf_add(out, ",\"name\":", 8);
    ctui_json_quote(out, str(bt_device->name));
    ctui_buf_printf(out, ",\"kind\":\"%s\",\"state\":\"%s\",\"battery\":%d}",
                    kind_of(bt_device->icon), state_of(bt_device),
                    bt_device->battery);
  }

  ctui_buf_add(out, "]}}", 3);
}

/* --- reading properties --- */

static int read_typed(sd_bus_message *msg, const char *type, const char *want,
                      void *out) {
  if (strcmp(type, want) != 0) {
    return 0;
  }

  int rc = sd_bus_message_read(msg, "v", want, out);
  return rc < 0 ? rc : 1;
}

static int read_string(sd_bus_message *msg, const char *type, char **field) {
  const char *text;
  int rc = strcmp(type, "o") == 0 ? read_typed(msg, type, "o", &text)
                                  : read_typed(msg, type, "s", &text);

  if (rc > 0) {
    set_str(field, text);
  }

  return rc;
}

typedef enum { KIND_ADAPTER, KIND_DEVICE, KIND_BATTERY } KIND;

/* one property: 1 read, 0 not ours (the caller skips it), < 0 malformed */
static int read_prop(KIND kind, void *obj, const char *key, const char *type,
                     sd_bus_message *msg) {
  if (kind == KIND_ADAPTER) {
    CTUI_WM_BT_ADAPTER *bt_adapter = obj;
    if (strcmp(key, "Alias") == 0) {
      return read_string(msg, type, &bt_adapter->name);
    }

    if (strcmp(key, "PowerState") == 0) {
      return read_string(msg, type, &bt_adapter->power_state);
    }

    if (strcmp(key, "Powered") == 0) {
      return read_typed(msg, type, "b", &bt_adapter->powered);
    }

    if (strcmp(key, "Discovering") == 0) {
      return read_typed(msg, type, "b", &bt_adapter->discovering);
    }

    return 0;
  }

  CTUI_WM_BT_DEVICE *device = obj;
  if (kind == KIND_BATTERY) {
    uint8_t pct;
    int rc =
        strcmp(key, "Percentage") == 0 ? read_typed(msg, type, "y", &pct) : 0;

    if (rc > 0) {
      device->battery = pct;
    }

    return rc;
  }

  if (strcmp(key, "Alias") == 0) {
    return read_string(msg, type, &device->name);
  }

  if (strcmp(key, "Name") == 0) {
    device->named = 1;
    return 0; /* Alias has it (or the user's rename) */
  }

  if (strcmp(key, "Address") == 0) {
    return read_string(msg, type, &device->address);
  }

  if (strcmp(key, "Icon") == 0) {
    return read_string(msg, type, &device->icon);
  }

  if (strcmp(key, "Adapter") == 0) {
    return read_string(msg, type, &device->adapter);
  }

  if (strcmp(key, "Paired") == 0) {
    return read_typed(msg, type, "b", &device->paired);
  }

  if (strcmp(key, "Connected") == 0) {
    int result = read_typed(msg, type, "b", &device->connected);
    if (result > 0 && device->connected) {
      device->connecting = 0;
    }

    return result;
  }

  if (strcmp(key, "Trusted") == 0) {
    return read_typed(msg, type, "b", &device->trusted);
  }

  if (strcmp(key, "RSSI") == 0) {
    int16_t rssi;
    int read_ok = read_typed(msg, type, "n", &rssi);

    if (read_ok > 0) {
      device->rssi = rssi;
    }

    return read_ok;
  }

  return 0;
}

static int read_props(KIND kind, void *obj, sd_bus_message *msg) {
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

    rc = read_prop(kind, obj, key, type, msg);
    if (rc == 0) {
      rc = sd_bus_message_skip(msg, "v");
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }
  }

  return rc < 0 ? rc : sd_bus_message_exit_container(msg);
}

/* an interface's a{sv} for the object at path; added: it's new (creates
 * the object). 1 if it's one we follow. */
static int read_iface(CTUI_WM_BLUETOOTH *bluetooth, const char *path,
                      const char *iface, int added, sd_bus_message *msg) {
  KIND kind;
  void *obj;

  if (strcmp(iface, CTUI_WM_BZ_ADAPTER) == 0) {
    kind = KIND_ADAPTER;
    obj = added ? ctui_wm_bluetooth_adapter(bluetooth, path)
                : find_adapter(bluetooth, path);
  }

  else if (strcmp(iface, CTUI_WM_BZ_DEVICE) == 0 ||
           strcmp(iface, CTUI_WM_BZ_BATTERY) == 0) {
    kind =
        iface[strlen(CTUI_WM_BZ_NAME) + 1] == 'D' ? KIND_DEVICE : KIND_BATTERY;
    obj = added ? ctui_wm_bluetooth_device(bluetooth, path)
                : find_device(bluetooth, path);
  }

  else {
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

static int read_ifaces(CTUI_WM_BLUETOOTH *bluetooth, const char *path,
                       sd_bus_message *msg) {
  int any = 0;
  int rc = sd_bus_message_enter_container(msg, 'a', "{sa{sv}}");

  while (rc >= 0 &&
         (rc = sd_bus_message_enter_container(msg, 'e', "sa{sv}")) > 0) {
    const char *iface;
    if ((rc = sd_bus_message_read(msg, "s", &iface)) < 0) {
      break;
    }

    any |= read_iface(bluetooth, path, iface, 1, msg);
    rc = sd_bus_message_exit_container(msg);
  }

  if (rc >= 0) {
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

static CALL *call_new(CTUI_WM_BLUETOOTH *bluetooth, const char *what) {
  size_t len = strlen(what);
  CALL *call = malloc(sizeof(*call) + len + 1);

  call->bt = bluetooth;
  call->generation = g_generation;
  call->step = STEP_PLAIN;
  call->value = 0;
  memcpy(call->what, what, len + 1);

  return call;
}

static int call_live(const CALL *call) {
  return call->bt->bus && call->generation == g_generation;
}

static int from_bluez(const CTUI_WM_BLUETOOTH *bluetooth, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return bluetooth->owner && sender && strcmp(sender, bluetooth->owner) == 0;
}

static int objects_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_BLUETOOTH *bluetooth = call->bt;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (call_live(call) && bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BLUETOOTH] - can't list bluez's objects: %s\n",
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

      read_ifaces(bluetooth, path, msg);
      rc = sd_bus_message_exit_container(msg);
    }

    bluetooth->loaded = 1;
    ctui_logf(E_INF,
              "[CTUI_WM:BLUETOOTH] - bluez: %d adapters, %d devices @ tick "
              "%d\n",
              bluetooth->adapter_count, bluetooth->device_count,
              ctui_tick_advance());
    changed(bluetooth);
  }

  free(call);
  return 0;
}

static void bluez_appeared(CTUI_WM_BLUETOOTH *bluetooth, const char *owner) {
  clear(bluetooth);
  set_str(&bluetooth->owner, owner);
  g_generation++;
  CALL *call = call_new(bluetooth, "");

  if (sd_bus_call_method_async(bluetooth->bus, NULL, owner, "/",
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
    ctui_logf(E_WRN, "[CTUI_WM:BLUETOOTH] - no bluetoothd: %s\n",
              bus_err->message);
    changed(call->bt);
  }

  else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    bluez_appeared(call->bt, owner);
  }

  free(call);
  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_BLUETOOTH *bluetooth = userdata;
  const char *name;
  const char *old;
  const char *owner;

  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strcmp(name, CTUI_WM_BZ_NAME) != 0) {
    return 0;
  }

  ctui_logf(E_INF, "[CTUI_WM:BLUETOOTH] - bluetoothd %s @ tick %d\n",
            owner[0] ? "is back" : "gone", ctui_tick_advance());
  if (owner[0]) {
    bluez_appeared(bluetooth, owner);
  }

  else {
    clear(bluetooth);
    free(bluetooth->owner);
    bluetooth->owner = NULL;
    changed(bluetooth);
  }

  return 0;
}

static void remove_iface(CTUI_WM_BLUETOOTH *bluetooth, const char *path,
                         const char *iface) {
  if (strcmp(iface, CTUI_WM_BZ_DEVICE) == 0) {
    CTUI_WM_BT_DEVICE *device = find_device(bluetooth, path);
    if (device) {
      device_free(device);
      int i = (int)(device - bluetooth->devices);

      memmove(device, device + 1,
              (size_t)(bluetooth->device_count - i - 1) * sizeof *device);
      bluetooth->device_count--;
    }
  }

  else if (strcmp(iface, CTUI_WM_BZ_BATTERY) == 0) {
    CTUI_WM_BT_DEVICE *bt_device = find_device(bluetooth, path);
    if (bt_device) {
      bt_device->battery = -1;
    }
  }

  else if (strcmp(iface, CTUI_WM_BZ_ADAPTER) == 0) {
    CTUI_WM_BT_ADAPTER *adapter = find_adapter(bluetooth, path);
    if (adapter) {
      adapter_free(adapter);
      int i = (int)(adapter - bluetooth->adapters);

      memmove(adapter, adapter + 1,
              (size_t)(bluetooth->adapter_count - i - 1) * sizeof *adapter);
      bluetooth->adapter_count--;
    }
  }
}

/* InterfacesAdded/InterfacesRemoved */
static int on_objects(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BLUETOOTH *bluetooth = userdata;
  const char *path;

  if (!bluetooth->loaded || !from_bluez(bluetooth, msg) ||
      sd_bus_message_read(msg, "o", &path) < 0) {
    return 0;
  }

  if (sd_bus_message_is_signal(msg, NULL, "InterfacesAdded")) {
    if (read_ifaces(bluetooth, path, msg)) {
      changed(bluetooth);
    }

    return 0;
  }

  if (!sd_bus_message_is_signal(msg, NULL, "InterfacesRemoved") ||
      sd_bus_message_enter_container(msg, 'a', "s") < 0) {
    return 0;
  }

  const char *iface;
  while (sd_bus_message_read(msg, "s", &iface) > 0) {
    remove_iface(bluetooth, path, iface);
  }

  changed(bluetooth);
  return 0;
}

static int on_props_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_BLUETOOTH *bluetooth = userdata;
  const char *path = sd_bus_message_get_path(msg);
  const char *iface;

  if (!bluetooth->loaded || !path || !from_bluez(bluetooth, msg) ||
      sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }

  if (read_iface(bluetooth, path, iface, 0, msg)) {
    changed(bluetooth);
  }

  return 0;
}

int ctui_wm_bluetooth_bus(CTUI_WM_BLUETOOTH *bluetooth, sd_bus *bus) {
  bluetooth->bus = bus;
  g_generation++;
  int rc = sd_bus_add_match(bus, &bluetooth->slots[0],
                            "type='signal',sender='org.freedesktop.DBus',"
                            "interface='org.freedesktop.DBus',"
                            "member='NameOwnerChanged',"
                            "arg0='" CTUI_WM_BZ_NAME "'",
                            on_owner_changed, bluetooth);

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &bluetooth->slots[1],
                          "type='signal',"
                          "interface='org.freedesktop.DBus.ObjectManager',"
                          "path='/'",
                          on_objects, bluetooth);
  }

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &bluetooth->slots[2],
                          "type='signal',"
                          "interface='" CTUI_WM_BZ_PROPS "',"
                          "member='PropertiesChanged',"
                          "path_namespace='/org/bluez'",
                          on_props_changed, bluetooth);
  }

  CALL *call = call_new(bluetooth, "");
  if (rc >= 0) {
    rc = sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                                  "/org/freedesktop/DBus",
                                  "org.freedesktop.DBus", "GetNameOwner",
                                  owner_reply, call, "s", CTUI_WM_BZ_NAME);
  }

  if (rc < 0) {
    free(call);
    ctui_logf(E_ERR, "[CTUI_WM:BLUETOOTH] - can't join the bus: %s\n",
              strerror(-rc));
    ctui_wm_bluetooth_free(bluetooth);

    return -1;
  }

  return 0;
}

void ctui_wm_bluetooth_free(CTUI_WM_BLUETOOTH *bluetooth) {
  for (int i = 0; i < 3; i++) {
    bluetooth->slots[i] = sd_bus_slot_unref(bluetooth->slots[i]);
  }

  clear(bluetooth);
  free(bluetooth->owner);
  *bluetooth = (CTUI_WM_BLUETOOTH){0};
  g_generation++;
}

/* --- commands --- */

static int command_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err);

/* calls member on path (a device or adapter) with `call` (owned) as the
 * reply's context; "Trusted"/"Powered" set that property to call->value */
static int send_call(CTUI_WM_BLUETOOTH *bluetooth, CALL *call, const char *path,
                     const char *iface, const char *member) {
  sd_bus_message *msg = NULL;
  int is_set = strcmp(member, "Trusted") == 0 || strcmp(member, "Powered") == 0;
  int rc = sd_bus_message_new_method_call(
      bluetooth->bus, &msg, bluetooth->owner, path,
      is_set ? CTUI_WM_BZ_PROPS : iface, is_set ? "Set" : member);

  if (rc >= 0) {
    sd_bus_message_set_allow_interactive_authorization(msg, 1);
    if (is_set) {
      rc = sd_bus_message_append(msg, "ssv", iface, member, "b", call->value);
    }

    else if (strcmp(member, "RemoveDevice") == 0) {
      rc = sd_bus_message_append(msg, "o", call->what); /* the device's path */
    }
  }

  if (rc >= 0) {
    /* Pair waits for the user to confirm a code on both ends */
    rc = sd_bus_call_async(bluetooth->bus, NULL, msg, command_reply, call,
                           120 * 1000000ULL);
  }

  sd_bus_message_unref(msg);
  if (rc < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:BLUETOOTH] - can't send %s: %s\n", member,
              strerror(-rc));
    free(call);
  }

  return rc < 0 ? -1 : 0;
}

static int command_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_BLUETOOTH *bluetooth = call->bt;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  CTUI_WM_BT_DEVICE *device =
      call_live(call) ? find_device(bluetooth, call->what) : NULL;

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BLUETOOTH] - %s refused: %s\n",
              call->what[0] ? call->what : "adapter", bus_err->message);
    if (device && device->connecting) {
      device->connecting = 0;
      changed(bluetooth);
    }
  }

  else if (device && (call->step == STEP_PAIR || call->step == STEP_TRUST)) {
    /* paired: trust it (so it may reconnect by itself), then connect */
    CALL *next = call_new(bluetooth, call->what);
    next->step = call->step == STEP_PAIR ? STEP_TRUST : STEP_CONNECT;
    next->value = 1;
    send_call(bluetooth, next, device->path, CTUI_WM_BZ_DEVICE,
              call->step == STEP_PAIR ? "Trusted" : "Connect");
  }

  free(call);
  return 0;
}

static CTUI_WM_BT_DEVICE *device_by_address(CTUI_WM_BLUETOOTH *bluetooth,
                                            const char *address) {
  const CTUI_WM_BT_ADAPTER *bt_adapter = ctui_wm_bluetooth_main(bluetooth);
  for (int i = 0; bt_adapter && address && i < bluetooth->device_count; i++) {
    CTUI_WM_BT_DEVICE *device = &bluetooth->devices[i];
    if (strcmp(str(device->address), address) == 0 &&
        strcmp(str(device->adapter), bt_adapter->path) == 0) {
      return device;
    }
  }

  return NULL;
}

long ctui_wm_bluetooth_next_ms(const CTUI_WM_BLUETOOTH *bluetooth,
                               long now_ms) {
  if (!bluetooth->scan_until) {
    return -1;
  }

  return bluetooth->scan_until > now_ms ? bluetooth->scan_until - now_ms : 0;
}

static int adapter_call(CTUI_WM_BLUETOOTH *bluetooth, const char *member,
                        int value) {
  const CTUI_WM_BT_ADAPTER *adapter = ctui_wm_bluetooth_main(bluetooth);
  if (!adapter) {
    return -1;
  }

  CALL *call = call_new(bluetooth, "");
  call->value = value;
  ctui_logf(E_INF, "[CTUI_WM:BLUETOOTH] - %s %d @ tick %d\n", member, value,
            ctui_tick_advance());

  return send_call(bluetooth, call, adapter->path, CTUI_WM_BZ_ADAPTER, member);
}

void ctui_wm_bluetooth_tick(CTUI_WM_BLUETOOTH *bluetooth, long now_ms) {
  if (!bluetooth->scan_until || now_ms < bluetooth->scan_until) {
    return;
  }

  bluetooth->scan_until = 0;
  const CTUI_WM_BT_ADAPTER *adapter = ctui_wm_bluetooth_main(bluetooth);

  if (bluetooth->bus && bluetooth->owner && adapter && adapter->discovering) {
    adapter_call(bluetooth, "StopDiscovery", 0);
  }
}

int ctui_wm_bluetooth_command(CTUI_WM_BLUETOOTH *bluetooth, const char *action,
                              const char *address, int value, long now_ms) {
  if (!bluetooth->bus || !bluetooth->owner || !bluetooth->loaded) {
    return -1;
  }

  if (strcmp(action, "power") == 0) {
    return adapter_call(bluetooth, "Powered", value);
  }

  if (strcmp(action, "scan") == 0) {
    if (!value) {
      bluetooth->scan_until = now_ms; /* the next tick stops it */
      return 0;
    }

    bluetooth->scan_until = now_ms + CTUI_WM_BT_SCAN_MS;
    return adapter_call(bluetooth, "StartDiscovery", 1);
  }

  CTUI_WM_BT_DEVICE *device = device_by_address(bluetooth, address);
  if (!device) {
    return -1;
  }

  CALL *call = call_new(bluetooth, device->path);
  ctui_logf(E_INF, "[CTUI_WM:BLUETOOTH] - %s %s @ tick %d\n", action,
            str(device->name), ctui_tick_advance());

  if (strcmp(action, "disconnect") == 0) {
    return send_call(bluetooth, call, device->path, CTUI_WM_BZ_DEVICE,
                     "Disconnect");
  }

  if (strcmp(action, "remove") == 0) {
    /* unpaired and forgotten: bluez drops its keys and the device */
    return device->adapter ? send_call(bluetooth, call, device->adapter,
                                       CTUI_WM_BZ_ADAPTER, "RemoveDevice")
                           : (free(call), -1);
  }

  int pair = strcmp(action, "pair") == 0;
  if (!pair && strcmp(action, "connect") != 0) {
    free(call);
    return -1;
  }

  device->connecting = 1;
  changed(bluetooth);
  call->step = pair ? STEP_PAIR : STEP_CONNECT;

  return send_call(bluetooth, call, device->path, CTUI_WM_BZ_DEVICE,
                   pair ? "Pair" : "Connect");
}
