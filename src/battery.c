/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "battery.h"

#include "ctui.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CTUI_WM_UP_NAME "org.freedesktop.UPower"
#define CTUI_WM_UP_PATH "/org/freedesktop/UPower"
#define CTUI_WM_UP_DEVICE CTUI_WM_UP_NAME ".Device"
#define CTUI_WM_PP_NAME CTUI_WM_UP_NAME ".PowerProfiles"
#define CTUI_WM_PP_PATH CTUI_WM_UP_PATH "/PowerProfiles"

/* --- the store --- */

void ctui_wm_battery_init(CTUI_WM_BATTERY *b) { *b = (CTUI_WM_BATTERY){0}; }

static void changed(CTUI_WM_BATTERY *b) {
  if (b->changed) {
    b->changed(b, b->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static const char *str(const char *s) { return s ? s : ""; }

static void device_free(CTUI_WM_BATTERY_DEV *d) {
  free(d->path);
  free(d->name);
  free(d->native);
}

CTUI_WM_BATTERY_DEV *ctui_wm_battery_device(CTUI_WM_BATTERY *b,
                                            const char *path) {
  for (int i = 0; i < b->count; i++) {
    if (strcmp(b->devices[i].path, path) == 0) {
      return &b->devices[i];
    }
  }
  b->devices = realloc(b->devices, (size_t)(b->count + 1) * sizeof *b->devices);
  CTUI_WM_BATTERY_DEV *d = &b->devices[b->count++];
  *d = (CTUI_WM_BATTERY_DEV){.path = strdup(path), .level = 1};
  return d;
}

int ctui_wm_battery_remove(CTUI_WM_BATTERY *b, const char *path) {
  for (int i = 0; i < b->count; i++) {
    if (strcmp(b->devices[i].path, path) == 0) {
      device_free(&b->devices[i]);
      memmove(&b->devices[i], &b->devices[i + 1],
              (size_t)(b->count - i - 1) * sizeof *b->devices);
      b->count--;
      return 0;
    }
  }
  return -1;
}

static void clear_devices(CTUI_WM_BATTERY *b) {
  for (int i = 0; i < b->count; i++) {
    device_free(&b->devices[i]);
  }
  free(b->devices);
  b->devices = NULL;
  b->count = 0;
  b->loaded = 0;
  b->on_battery = 0;
}

void ctui_wm_battery_set_profiles(CTUI_WM_BATTERY *b,
                                  const char *const *profiles) {
  for (int i = 0; i < b->profile_count; i++) {
    free(b->profiles[i]);
  }
  free(b->profiles);
  b->profiles = NULL;
  b->profile_count = 0;
  for (int i = 0; profiles && profiles[i]; i++) {
    b->profiles = realloc(b->profiles,
                          (size_t)(b->profile_count + 1) * sizeof *b->profiles);
    b->profiles[b->profile_count++] = strdup(profiles[i]);
  }
}

static void clear_profiles(CTUI_WM_BATTERY *b) {
  ctui_wm_battery_set_profiles(b, NULL);
  free(b->profile);
  free(b->degraded);
  b->profile = b->degraded = NULL;
}

/* --- the JSON --- */

static const char *kind_name(unsigned type) {
  static const char *const names[] = {
      "other",  "line-power",  "battery",      "ups",      "monitor",
      "mouse",  "keyboard",    "pda",          "phone",    "media-player",
      "tablet", "computer",    "gaming-input", "pen",      "touchpad",
      "modem",  "network",     "headset",      "speakers", "headphones",
      "video",  "other-audio", "remote",       "printer",  "scanner",
      "camera", "wearable",    "toy",          "bluetooth"};
  return type < sizeof names / sizeof *names ? names[type] : "other";
}

static const char *state_name(unsigned state) {
  static const char *const names[] = {
      "unknown", "charging",       "discharging",      "empty",
      "full",    "pending-charge", "pending-discharge"};
  return state < sizeof names / sizeof *names ? names[state] : "unknown";
}

/* BatteryLevel: "" when the percentage is exact */
static const char *level_name(unsigned level) {
  switch (level) {
  case 3:
    return "low";
  case 4:
    return "critical";
  case 6:
    return "normal";
  case 7:
    return "high";
  case 8:
    return "full";
  case 2:
    return "unknown";
  default:
    return "";
  }
}

static const char *warning_name(unsigned warning) {
  return warning == 3   ? "low"
         : warning == 4 ? "critical"
         : warning == 5 ? "action"
                        : "";
}

static const char *display_name(const CTUI_WM_BATTERY_DEV *d) {
  return d->name && d->name[0] ? d->name : str(d->native);
}

static int shown(const CTUI_WM_BATTERY_DEV *d) {
  return d->loaded && d->present && d->type != CTUI_WM_UP_LINE_POWER;
}

static int device_cmp(const void *pa, const void *pb) {
  const CTUI_WM_BATTERY_DEV *a = *(CTUI_WM_BATTERY_DEV *const *)pa;
  const CTUI_WM_BATTERY_DEV *b = *(CTUI_WM_BATTERY_DEV *const *)pb;
  if (a->power_supply != b->power_supply) {
    return b->power_supply - a->power_supply;
  }
  int c = strcasecmp(display_name(a), display_name(b));
  return c ? c : strcmp(a->path, b->path);
}

void ctui_wm_battery_json(const CTUI_WM_BATTERY *b, CTUI_WM_BUF *out) {
  ctui_wm_buf_printf(out,
                     "{\"battery\":{\"loaded\":%s,\"on_battery\":%s,"
                     "\"devices\":[",
                     b->loaded ? "true" : "false",
                     b->on_battery ? "true" : "false");
  const CTUI_WM_BATTERY_DEV *order[b->count + 1];
  int n = 0;
  for (int i = 0; i < b->count; i++) {
    if (shown(&b->devices[i])) {
      order[n++] = &b->devices[i];
    }
  }
  qsort(order, (size_t)n, sizeof *order, device_cmp);
  for (int i = 0; i < n; i++) {
    const CTUI_WM_BATTERY_DEV *d = order[i];
    long long time = d->state == 1   ? d->to_full
                     : d->state == 2 ? d->to_empty
                                     : 0;
    ctui_wm_buf_printf(out, "%s{\"kind\":\"%s\",\"name\":", i ? "," : "",
                       kind_name(d->type));
    ctui_wm_json_quote(out, display_name(d));
    ctui_wm_buf_printf(out,
                       ",\"percent\":%d,\"level\":\"%s\",\"state\":\"%s\","
                       "\"time\":%lld,\"supply\":%s,\"warning\":\"%s\"}",
                       (int)(d->percent + 0.5), level_name(d->level),
                       state_name(d->state), time > 0 ? time : 0,
                       d->power_supply ? "true" : "false",
                       warning_name(d->warning));
  }
  ctui_wm_buf_add(out, "],\"profile\":", 12);
  ctui_wm_json_quote(out, str(b->profile));
  ctui_wm_buf_add(out, ",\"profiles\":[", 13);
  for (int i = 0; i < b->profile_count; i++) {
    if (i) {
      ctui_wm_buf_add(out, ",", 1);
    }
    ctui_wm_json_quote(out, b->profiles[i]);
  }
  ctui_wm_buf_add(out, "],\"degraded\":", 13);
  ctui_wm_json_quote(out, str(b->degraded));
  ctui_wm_buf_add(out, "}}", 2);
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
  int r = read_typed(msg, type, "s", &s);
  if (r > 0) {
    set_str(field, s);
  }
  return r;
}

/* Profiles: aa{sv}, each with a "Profile" name */
static int read_profiles(sd_bus_message *msg, CTUI_WM_BATTERY *b) {
  const char *names[16];
  char *owned[16];
  int n = 0;
  int r = sd_bus_message_enter_container(msg, 'v', "aa{sv}");
  if (r >= 0) {
    r = sd_bus_message_enter_container(msg, 'a', "a{sv}");
  }
  while (r >= 0 && (r = sd_bus_message_enter_container(msg, 'a', "{sv}")) > 0) {
    while ((r = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
      const char *key, *name;
      if ((r = sd_bus_message_read(msg, "s", &key)) < 0) {
        break;
      }
      if (strcmp(key, "Profile") == 0 && n < 15 &&
          sd_bus_message_read(msg, "v", "s", &name) >= 0) {
        owned[n] = strdup(name);
        names[n] = owned[n];
        n++;
      } else if ((r = sd_bus_message_skip(msg, "v")) < 0) {
        break;
      }
      if ((r = sd_bus_message_exit_container(msg)) < 0) {
        break;
      }
    }
    if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
      break;
    }
  }
  if (r >= 0 && (r = sd_bus_message_exit_container(msg)) >= 0) {
    r = sd_bus_message_exit_container(msg);
  }
  names[n] = NULL;
  if (r >= 0) {
    ctui_wm_battery_set_profiles(b, names);
  }
  for (int i = 0; i < n; i++) {
    free(owned[i]);
  }
  return r < 0 ? r : 1;
}

typedef enum { KIND_MANAGER, KIND_DEVICE, KIND_PROFILES } KIND;

/* one property: 1 read, 0 not ours (the caller skips it), < 0 malformed */
static int read_prop(CTUI_WM_BATTERY *b, KIND kind, CTUI_WM_BATTERY_DEV *d,
                     const char *key, const char *type, sd_bus_message *msg) {
  if (kind == KIND_MANAGER) {
    return strcmp(key, "OnBattery") == 0
               ? read_typed(msg, type, "b", &b->on_battery)
               : 0;
  }
  if (kind == KIND_PROFILES) {
    if (strcmp(key, "ActiveProfile") == 0) {
      return read_string(msg, type, &b->profile);
    }
    if (strcmp(key, "PerformanceDegraded") == 0) {
      return read_string(msg, type, &b->degraded);
    }
    if (strcmp(key, "Profiles") == 0 && strcmp(type, "aa{sv}") == 0) {
      return read_profiles(msg, b);
    }
    return 0;
  }
  static const struct {
    const char *key, *type;
    size_t offset;
  } fields[] = {
      {"Type", "u", offsetof(CTUI_WM_BATTERY_DEV, type)},
      {"State", "u", offsetof(CTUI_WM_BATTERY_DEV, state)},
      {"BatteryLevel", "u", offsetof(CTUI_WM_BATTERY_DEV, level)},
      {"WarningLevel", "u", offsetof(CTUI_WM_BATTERY_DEV, warning)},
      {"Percentage", "d", offsetof(CTUI_WM_BATTERY_DEV, percent)},
      {"TimeToEmpty", "x", offsetof(CTUI_WM_BATTERY_DEV, to_empty)},
      {"TimeToFull", "x", offsetof(CTUI_WM_BATTERY_DEV, to_full)},
      {"PowerSupply", "b", offsetof(CTUI_WM_BATTERY_DEV, power_supply)},
      {"IsPresent", "b", offsetof(CTUI_WM_BATTERY_DEV, present)},
  };
  if (strcmp(key, "Model") == 0) {
    return read_string(msg, type, &d->name);
  }
  if (strcmp(key, "NativePath") == 0) {
    return read_string(msg, type, &d->native);
  }
  for (size_t i = 0; i < sizeof fields / sizeof *fields; i++) {
    if (strcmp(key, fields[i].key) == 0) {
      return read_typed(msg, type, fields[i].type,
                        (char *)d + fields[i].offset);
    }
  }
  return 0;
}

static int read_props(CTUI_WM_BATTERY *b, KIND kind, CTUI_WM_BATTERY_DEV *d,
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
    r = read_prop(b, kind, d, key, type, msg);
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

/* an async call's context: dropped if the service it asked has restarted
 * or the store has been freed since (each service has its generation) */
typedef struct {
  CTUI_WM_BATTERY *b;
  unsigned generation;
  int pp; /* power-profiles-daemon's, else UPower's */
  char what[];
} CALL;

static unsigned g_up_generation, g_pp_generation;

static CALL *call_new(CTUI_WM_BATTERY *b, int pp, const char *what) {
  size_t len = strlen(what);
  CALL *c = malloc(sizeof(*c) + len + 1);
  c->b = b;
  c->pp = pp;
  c->generation = pp ? g_pp_generation : g_up_generation;
  memcpy(c->what, what, len + 1);
  return c;
}

static int call_live(const CALL *c) {
  return c->b->bus &&
         c->generation == (c->pp ? g_pp_generation : g_up_generation);
}

static void call_async(CTUI_WM_BATTERY *b, int pp, const char *dest,
                       const char *path, const char *iface, const char *member,
                       sd_bus_message_handler_t reply, const char *what,
                       const char *types, const char *arg) {
  CALL *c = call_new(b, pp, what);
  int r = arg ? sd_bus_call_method_async(b->bus, NULL, dest, path, iface,
                                         member, reply, c, types, arg)
              : sd_bus_call_method_async(b->bus, NULL, dest, path, iface,
                                         member, reply, c, "");
  if (r < 0) {
    free(c);
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - can't call %s: %s\n", member,
              strerror(-r));
  }
}

static int device_reply(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_BATTERY *b = c->b;
  CTUI_WM_BATTERY_DEV *d = NULL;
  for (int i = 0; call_live(c) && i < b->count; i++) {
    if (strcmp(b->devices[i].path, c->what) == 0) {
      d = &b->devices[i];
    }
  }
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (d && e) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - can't read %s: %s\n", c->what,
              e->message);
  } else if (d && read_props(b, KIND_DEVICE, d, msg) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - %s sent malformed properties\n",
              c->what);
  } else if (d) {
    if (!d->loaded) {
      ctui_logf(E_INF, "[CTUI_WM:BATTERY] - device %s (%s, %.0f%%) @ tick %d\n",
                display_name(d), kind_name(d->type), d->percent,
                ctui_tick_advance());
    }
    d->loaded = 1;
    changed(b);
  }
  free(c);
  return 0;
}

static void device_added(CTUI_WM_BATTERY *b, const char *path) {
  ctui_wm_battery_device(b, path);
  call_async(b, 0, b->owner, path, "org.freedesktop.DBus.Properties", "GetAll",
             device_reply, path, "s", CTUI_WM_UP_DEVICE);
}

static int devices_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_BATTERY *b = c->b;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (call_live(c) && e) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - can't list UPower's devices: %s\n",
              e->message);
  } else if (call_live(c) &&
             sd_bus_message_enter_container(msg, 'a', "o") >= 0) {
    const char *path;
    while (sd_bus_message_read(msg, "o", &path) > 0) {
      device_added(b, path);
    }
    b->loaded = 1;
    changed(b);
  }
  free(c);
  return 0;
}

static int manager_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  if (call_live(c) && !sd_bus_message_is_method_error(msg, NULL) &&
      read_props(c->b, c->pp ? KIND_PROFILES : KIND_MANAGER, NULL, msg) >= 0) {
    if (c->pp) {
      ctui_logf(E_INF, "[CTUI_WM:BATTERY] - power profile %s @ tick %d\n",
                str(c->b->profile), ctui_tick_advance());
      /* an empty profile would read as "no daemon" */
      if (!c->b->profile) {
        set_str(&c->b->profile, "");
      }
    }
    changed(c->b);
  }
  free(c);
  return 0;
}

/* a service (UPower or power-profiles-daemon) is (now) owner: start over */
static void appeared(CTUI_WM_BATTERY *b, int pp, const char *owner) {
  if (pp) {
    g_pp_generation++;
    clear_profiles(b);
    set_str(&b->pp_owner, owner);
    call_async(b, 1, owner, CTUI_WM_PP_PATH, "org.freedesktop.DBus.Properties",
               "GetAll", manager_reply, "", "s", CTUI_WM_PP_NAME);
    return;
  }
  g_up_generation++;
  clear_devices(b);
  set_str(&b->owner, owner);
  call_async(b, 0, owner, CTUI_WM_UP_PATH, "org.freedesktop.DBus.Properties",
             "GetAll", manager_reply, "", "s", CTUI_WM_UP_NAME);
  call_async(b, 0, owner, CTUI_WM_UP_PATH, CTUI_WM_UP_NAME, "EnumerateDevices",
             devices_reply, "", NULL, NULL);
}

static void gone(CTUI_WM_BATTERY *b, int pp) {
  if (pp) {
    g_pp_generation++;
    clear_profiles(b);
    free(b->pp_owner);
    b->pp_owner = NULL;
  } else {
    g_up_generation++;
    clear_devices(b);
    free(b->owner);
    b->owner = NULL;
  }
  changed(b);
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const char *owner;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (!call_live(c)) {
  } else if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - no %s: %s\n",
              c->pp ? CTUI_WM_PP_NAME : CTUI_WM_UP_NAME, e->message);
    changed(c->b);
  } else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    appeared(c->b, c->pp, owner);
  }
  free(c);
  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_BATTERY *b = userdata;
  const char *name, *old, *owner;
  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0) {
    return 0;
  }
  int pp = strcmp(name, CTUI_WM_PP_NAME) == 0;
  if (!pp && strcmp(name, CTUI_WM_UP_NAME) != 0) {
    return 0;
  }
  ctui_logf(E_INF, "[CTUI_WM:BATTERY] - %s %s @ tick %d\n", name,
            owner[0] ? "is back" : "gone", ctui_tick_advance());
  if (owner[0]) {
    appeared(b, pp, owner);
  } else {
    gone(b, pp);
  }
  return 0;
}

static int from(const char *owner, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return owner && sender && strcmp(sender, owner) == 0;
}

static int on_props_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_BATTERY *b = userdata;
  const char *path = sd_bus_message_get_path(msg), *iface;
  if (!path || sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }
  int r = -1;
  if (from(b->pp_owner, msg) && strcmp(iface, CTUI_WM_PP_NAME) == 0) {
    r = read_props(b, KIND_PROFILES, NULL, msg);
  } else if (!from(b->owner, msg)) {
  } else if (strcmp(iface, CTUI_WM_UP_NAME) == 0) {
    r = read_props(b, KIND_MANAGER, NULL, msg);
  } else if (strcmp(iface, CTUI_WM_UP_DEVICE) == 0) {
    /* only devices the store has: a signal can't bring one back */
    for (int i = 0; i < b->count; i++) {
      if (strcmp(b->devices[i].path, path) == 0) {
        r = read_props(b, KIND_DEVICE, &b->devices[i], msg);
      }
    }
  }
  if (r >= 0) {
    changed(b);
  }
  return 0;
}

/* DeviceAdded/DeviceRemoved */
static int on_device(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BATTERY *b = userdata;
  const char *path;
  if (!b->loaded || !from(b->owner, msg) ||
      sd_bus_message_read(msg, "o", &path) < 0) {
    return 0;
  }
  if (sd_bus_message_is_signal(msg, NULL, "DeviceAdded")) {
    device_added(b, path);
  } else if (sd_bus_message_is_signal(msg, NULL, "DeviceRemoved") &&
             ctui_wm_battery_remove(b, path) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:BATTERY] - device %s gone @ tick %d\n", path,
              ctui_tick_advance());
    changed(b);
  }
  return 0;
}

int ctui_wm_battery_bus(CTUI_WM_BATTERY *b, sd_bus *bus) {
  b->bus = bus;
  g_up_generation++;
  g_pp_generation++;
  /* arg0namespace covers both names: PowerProfiles is under UPower's */
  int r = sd_bus_add_match(bus, &b->slots[0],
                           "type='signal',sender='org.freedesktop.DBus',"
                           "interface='org.freedesktop.DBus',"
                           "member='NameOwnerChanged',"
                           "arg0namespace='" CTUI_WM_UP_NAME "'",
                           on_owner_changed, b);
  if (r >= 0) {
    r = sd_bus_add_match(bus, &b->slots[1],
                         "type='signal',"
                         "interface='org.freedesktop.DBus.Properties',"
                         "member='PropertiesChanged',"
                         "path_namespace='" CTUI_WM_UP_PATH "'",
                         on_props_changed, b);
  }
  if (r >= 0) {
    r = sd_bus_add_match(bus, &b->slots[2],
                         "type='signal',interface='" CTUI_WM_UP_NAME "',"
                         "path='" CTUI_WM_UP_PATH "'",
                         on_device, b);
  }
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:BATTERY] - can't join the bus: %s\n",
              strerror(-r));
    ctui_wm_battery_free(b);
    return -1;
  }
  call_async(b, 0, "org.freedesktop.DBus", "/org/freedesktop/DBus",
             "org.freedesktop.DBus", "GetNameOwner", owner_reply, "", "s",
             CTUI_WM_UP_NAME);
  call_async(b, 1, "org.freedesktop.DBus", "/org/freedesktop/DBus",
             "org.freedesktop.DBus", "GetNameOwner", owner_reply, "", "s",
             CTUI_WM_PP_NAME);
  return 0;
}

void ctui_wm_battery_free(CTUI_WM_BATTERY *b) {
  for (int i = 0; i < 3; i++) {
    b->slots[i] = sd_bus_slot_unref(b->slots[i]);
  }
  clear_devices(b);
  clear_profiles(b);
  free(b->owner);
  free(b->pp_owner);
  *b = (CTUI_WM_BATTERY){0};
  g_up_generation++;
  g_pp_generation++;
}

static int set_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - profile %s refused: %s\n", c->what,
              e->message);
  }
  free(c);
  return 0;
}

int ctui_wm_battery_set_profile(CTUI_WM_BATTERY *b, const char *profile) {
  int known = 0;
  for (int i = 0; i < b->profile_count; i++) {
    known |= strcmp(b->profiles[i], profile) == 0;
  }
  sd_bus_message *m = NULL;
  if (!b->bus || !b->pp_owner || !known ||
      sd_bus_message_new_method_call(b->bus, &m, b->pp_owner, CTUI_WM_PP_PATH,
                                     "org.freedesktop.DBus.Properties",
                                     "Set") < 0) {
    return -1;
  }
  /* polkit may want to ask */
  sd_bus_message_set_allow_interactive_authorization(m, 1);
  CALL *c = call_new(b, 1, profile);
  int r = sd_bus_message_append(m, "ssv", CTUI_WM_PP_NAME, "ActiveProfile", "s",
                                profile);
  if (r >= 0) {
    r = sd_bus_call_async(b->bus, NULL, m, set_reply, c, 120 * 1000000ULL);
  }
  sd_bus_message_unref(m);
  if (r < 0) {
    free(c);
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:BATTERY] - profile %s @ tick %d\n", profile,
            ctui_tick_advance());
  return 0;
}
