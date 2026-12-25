/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/battery.h"

#include "json/json.h"

#include "ctui.h"

#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define CTUI_WM_UP_NAME "org.freedesktop.UPower"
#define CTUI_WM_UP_PATH "/org/freedesktop/UPower"
#define CTUI_WM_UP_DEVICE CTUI_WM_UP_NAME ".Device"
#define CTUI_WM_PP_NAME CTUI_WM_UP_NAME ".PowerProfiles"
#define CTUI_WM_PP_PATH CTUI_WM_UP_PATH "/PowerProfiles"
#define CTUI_WM_PA_NAME "org.kde.Solid.PowerManagement.PolicyAgent"
#define CTUI_WM_PA_PATH "/org/kde/Solid/PowerManagement/PolicyAgent"
/* our block, as powerdevil lists it */
#define CTUI_WM_PA_APP "ctui-wm"
#define CTUI_WM_PA_REASON                                                      \
  "The battery widget has enabled suppressing sleep and screen locking"
/* PolicyAgent's InterruptSession (sleep) | ChangeScreenSettings (idle:
 * dimming, locking) */
#define CTUI_WM_PA_POLICIES (1u | 4u)
#define CTUI_WM_LOGIND_NAME "org.freedesktop.login1"
#define CTUI_WM_LOGIND_PATH "/org/freedesktop/login1"
#define CTUI_WM_LOGIND_MANAGER CTUI_WM_LOGIND_NAME ".Manager"
/* how often logind's inhibitors are re-read without powerdevil */
#define CTUI_WM_LOGIND_POLL_MS 10000

/* --- the store --- */

void ctui_wm_battery_init(CTUI_WM_BATTERY *battery) {
  *battery = (CTUI_WM_BATTERY){.inhibit_fd = -1};
}

static void changed(CTUI_WM_BATTERY *battery) {
  if (battery->changed) {
    battery->changed(battery, battery->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static const char *str(const char *text) { return text ? text : ""; }

static void device_free(CTUI_WM_BATTERY_DEV *device) {
  free(device->path);
  free(device->name);
  free(device->native);
  free(device->serial);
}

CTUI_WM_BATTERY_DEV *ctui_wm_battery_device(CTUI_WM_BATTERY *battery,
                                            const char *path) {
  for (int i = 0; i < battery->count; i++) {
    if (strcmp(battery->devices[i].path, path) == 0) {
      return &battery->devices[i];
    }
  }

  battery->devices = realloc(battery->devices, (size_t)(battery->count + 1) *
                                                   sizeof *battery->devices);
  CTUI_WM_BATTERY_DEV *device = &battery->devices[battery->count++];

  *device = (CTUI_WM_BATTERY_DEV){.path = strdup(path), .level = 1};
  return device;
}

int ctui_wm_battery_remove(CTUI_WM_BATTERY *battery, const char *path) {
  for (int i = 0; i < battery->count; i++) {
    if (strcmp(battery->devices[i].path, path) == 0) {
      device_free(&battery->devices[i]);
      memmove(&battery->devices[i], &battery->devices[i + 1],
              (size_t)(battery->count - i - 1) * sizeof *battery->devices);
      battery->count--;

      return 0;
    }
  }

  return -1;
}

static void clear_devices(CTUI_WM_BATTERY *battery) {
  for (int i = 0; i < battery->count; i++) {
    device_free(&battery->devices[i]);
  }

  free(battery->devices);
  battery->devices = NULL;
  battery->count = 0;
  battery->loaded = 0;
  battery->on_battery = 0;
}

void ctui_wm_battery_set_profiles(CTUI_WM_BATTERY *battery,
                                  const char *const *profiles) {
  for (int i = 0; i < battery->profile_count; i++) {
    free(battery->profiles[i]);
  }

  free(battery->profiles);
  battery->profiles = NULL;
  battery->profile_count = 0;

  for (int i = 0; profiles && profiles[i]; i++) {
    battery->profiles =
        realloc(battery->profiles, (size_t)(battery->profile_count + 1) *
                                       sizeof *battery->profiles);
    battery->profiles[battery->profile_count++] = strdup(profiles[i]);
  }
}

static void clear_blockers(CTUI_WM_BATTERY *battery) {
  for (int i = 0; i < battery->blocker_count; i++) {
    free(battery->blockers[i].app);
    free(battery->blockers[i].reason);
  }

  free(battery->blockers);
  battery->blockers = NULL;
  battery->blocker_count = 0;
}

void ctui_wm_battery_add_blocker(CTUI_WM_BATTERY *battery, const char *app,
                                 const char *reason) {
  for (int i = 0; i < battery->blocker_count; i++) {
    if (strcmp(battery->blockers[i].app, app) == 0 &&
        strcmp(battery->blockers[i].reason, reason) == 0) {
      return;
    }
  }

  battery->blockers =
      realloc(battery->blockers,
              (size_t)(battery->blocker_count + 1) * sizeof *battery->blockers);
  battery->blockers[battery->blocker_count++] =
      (CTUI_WM_BATTERY_BLOCKER){.app = strdup(app), .reason = strdup(reason)};
}

static void clear_profiles(CTUI_WM_BATTERY *battery) {
  ctui_wm_battery_set_profiles(battery, NULL);
  free(battery->profile);
  free(battery->degraded);
  battery->profile = battery->degraded = NULL;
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

static const char *display_name(const CTUI_WM_BATTERY_DEV *device) {
  return device->name && device->name[0] ? device->name : str(device->native);
}

static int shown(const CTUI_WM_BATTERY_DEV *device) {
  return device->loaded && device->present &&
         device->type != CTUI_WM_UP_LINE_POWER;
}

static int device_cmp(const void *pa, const void *pb) {
  const CTUI_WM_BATTERY_DEV *a = *(CTUI_WM_BATTERY_DEV *const *)pa;
  const CTUI_WM_BATTERY_DEV *b = *(CTUI_WM_BATTERY_DEV *const *)pb;

  if (a->power_supply != b->power_supply) {
    return b->power_supply - a->power_supply;
  }

  int order = strcasecmp(display_name(a), display_name(b));
  return order ? order : strcmp(a->path, b->path);
}

void ctui_wm_battery_json(const CTUI_WM_BATTERY *battery, CTUI_BUF *out) {
  ctui_buf_printf(out,
                  "{\"battery\":{\"loaded\":%s,\"on_battery\":%s,"
                  "\"devices\":[",
                  battery->loaded ? "true" : "false",
                  battery->on_battery ? "true" : "false");
  const CTUI_WM_BATTERY_DEV *order[battery->count + 1];
  memset(order, 0, sizeof order);
  int total = 0;

  for (int i = 0; i < battery->count; i++) {
    if (shown(&battery->devices[i])) {
      order[total++] = &battery->devices[i];
    }
  }

  qsort(order, (size_t)total, sizeof *order, device_cmp);
  for (int i = 0; i < total; i++) {
    const CTUI_WM_BATTERY_DEV *device = order[i];
    long long time = device->state == 1   ? device->to_full
                     : device->state == 2 ? device->to_empty
                                          : 0;

    ctui_buf_printf(out, "%s{\"kind\":\"%s\",\"name\":", i ? "," : "",
                    kind_name(device->type));
    ctui_json_quote(out, display_name(device));
    ctui_buf_add(out, ",\"serial\":", 10);
    ctui_json_quote(out, str(device->serial));
    ctui_buf_printf(out,
                    ",\"percent\":%d,\"level\":\"%s\",\"state\":\"%s\","
                    "\"time\":%lld,\"supply\":%s,\"warning\":\"%s\"}",
                    (int)(device->percent + 0.5), level_name(device->level),
                    state_name(device->state), time > 0 ? time : 0,
                    device->power_supply ? "true" : "false",
                    warning_name(device->warning));
  }

  ctui_buf_add(out, "],\"profile\":", 12);
  ctui_json_quote(out, str(battery->profile));
  ctui_buf_add(out, ",\"profiles\":[", 13);

  for (int i = 0; i < battery->profile_count; i++) {
    if (i) {
      ctui_buf_add(out, ",", 1);
    }

    ctui_json_quote(out, battery->profiles[i]);
  }

  ctui_buf_add(out, "],\"degraded\":", 13);
  ctui_json_quote(out, str(battery->degraded));
  ctui_buf_printf(out, ",\"block\":{\"available\":%s,\"on\":%s,\"others\":[",
                  battery->agent_loaded || battery->logind ? "true" : "false",
                  battery->block ? "true" : "false");

  for (int i = 0; i < battery->blocker_count; i++) {
    ctui_buf_printf(out, "%s{\"app\":", i ? "," : "");
    ctui_json_quote(out, battery->blockers[i].app);
    ctui_buf_printf(out, ",\"reason\":");
    ctui_json_quote(out, battery->blockers[i].reason);
    ctui_buf_printf(out, "}");
  }

  ctui_buf_printf(out, "]},\"extras\":[");
  int n_extras = 0;

  if (battery->extras) {
    battery->extras(out, &n_extras, battery->extras_data);
  }

  ctui_buf_add(out, "]", 1);
  ctui_wm_brightness_json(&battery->brightness, out);
  ctui_buf_printf(out, "}}");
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
  int rc = read_typed(msg, type, "s", &text);

  if (rc > 0) {
    set_str(field, text);
  }

  return rc;
}

/* Profiles: aa{sv}, each with a "Profile" name */
static int read_profiles(sd_bus_message *msg, CTUI_WM_BATTERY *battery) {
  const char *names[16];
  char *owned[16];
  int count = 0;
  int rc = sd_bus_message_enter_container(msg, 'v', "aa{sv}");

  if (rc >= 0) {
    rc = sd_bus_message_enter_container(msg, 'a', "a{sv}");
  }

  while (rc >= 0 &&
         (rc = sd_bus_message_enter_container(msg, 'a', "{sv}")) > 0) {
    while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
      const char *key;
      const char *name;

      if ((rc = sd_bus_message_read(msg, "s", &key)) < 0) {
        break;
      }

      if (strcmp(key, "Profile") == 0 && count < 15 &&
          sd_bus_message_read(msg, "v", "s", &name) >= 0) {
        owned[count] = strdup(name);
        names[count] = owned[count];
        count++;
      }

      else if ((rc = sd_bus_message_skip(msg, "v")) < 0) {
        break;
      }

      if ((rc = sd_bus_message_exit_container(msg)) < 0) {
        break;
      }
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
      break;
    }
  }

  if (rc >= 0 && (rc = sd_bus_message_exit_container(msg)) >= 0) {
    rc = sd_bus_message_exit_container(msg);
  }

  names[count] = NULL;
  if (rc >= 0) {
    ctui_wm_battery_set_profiles(battery, names);
  }

  for (int i = 0; i < count; i++) {
    free(owned[i]);
  }

  return rc < 0 ? rc : 1;
}

typedef enum { KIND_MANAGER, KIND_DEVICE, KIND_PROFILES } KIND;

/* one property: 1 read, 0 not ours (the caller skips it), < 0 malformed */
static int read_prop(CTUI_WM_BATTERY *battery, KIND kind,
                     CTUI_WM_BATTERY_DEV *device, const char *key,
                     const char *type, sd_bus_message *msg) {
  if (kind == KIND_MANAGER) {
    return strcmp(key, "OnBattery") == 0
               ? read_typed(msg, type, "b", &battery->on_battery)
               : 0;
  }

  if (kind == KIND_PROFILES) {
    if (strcmp(key, "ActiveProfile") == 0) {
      return read_string(msg, type, &battery->profile);
    }

    if (strcmp(key, "PerformanceDegraded") == 0) {
      return read_string(msg, type, &battery->degraded);
    }

    if (strcmp(key, "Profiles") == 0 && strcmp(type, "aa{sv}") == 0) {
      return read_profiles(msg, battery);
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
    return read_string(msg, type, &device->name);
  }

  if (strcmp(key, "NativePath") == 0) {
    return read_string(msg, type, &device->native);
  }

  if (strcmp(key, "Serial") == 0) {
    return read_string(msg, type, &device->serial);
  }

  for (size_t i = 0; i < sizeof fields / sizeof *fields; i++) {
    if (strcmp(key, fields[i].key) == 0) {
      return read_typed(msg, type, fields[i].type,
                        (char *)device + fields[i].offset);
    }
  }

  return 0;
}

static int read_props(CTUI_WM_BATTERY *battery, KIND kind,
                      CTUI_WM_BATTERY_DEV *device, sd_bus_message *msg) {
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

    rc = read_prop(battery, kind, device, key, type, msg);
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

/* an async call's context: dropped if the service it asked has restarted
 * or the store has been freed since (each service has its generation) */
typedef struct {
  CTUI_WM_BATTERY *b;
  unsigned generation;
  int pp; /* power-profiles-daemon's, else UPower's */
  char what[];
} CALL;

/* bumped when the calls in flight go stale (the service gone, the state
 * freed); process-wide on purpose: the async calls are floating and point
 * at the state, which a reload frees and inits again in place -- a count
 * kept in it would start over and match a late reply from before */
static unsigned g_up_generation, g_pp_generation;

static CALL *call_new(CTUI_WM_BATTERY *battery, int per_page,
                      const char *what) {
  size_t len = strlen(what);
  CALL *call = malloc(sizeof(*call) + len + 1);

  call->b = battery;
  call->pp = per_page;
  call->generation = per_page ? g_pp_generation : g_up_generation;
  memcpy(call->what, what, len + 1);

  return call;
}

static int call_live(const CALL *call) {
  return call->b->bus &&
         call->generation == (call->pp ? g_pp_generation : g_up_generation);
}

static void call_async(CTUI_WM_BATTERY *battery, int per_page, const char *dest,
                       const char *path, const char *iface, const char *member,
                       sd_bus_message_handler_t reply, const char *what,
                       const char *types, const char *arg) {
  CALL *call = call_new(battery, per_page, what);
  int rc = arg ? sd_bus_call_method_async(battery->bus, NULL, dest, path, iface,
                                          member, reply, call, types, arg)
               : sd_bus_call_method_async(battery->bus, NULL, dest, path, iface,
                                          member, reply, call, "");

  if (rc < 0) {
    free(call);
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - can't call %s: %s\n", member,
              strerror(-rc));
  }
}

static int device_reply(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_BATTERY *battery = call->b;
  CTUI_WM_BATTERY_DEV *device = NULL;

  for (int i = 0; call_live(call) && i < battery->count; i++) {
    if (strcmp(battery->devices[i].path, call->what) == 0) {
      device = &battery->devices[i];
    }
  }

  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  if (device && bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - can't read %s: %s\n", call->what,
              bus_err->message);
  }

  else if (device && read_props(battery, KIND_DEVICE, device, msg) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - %s sent malformed properties\n",
              call->what);
  }

  else if (device) {
    if (!device->loaded) {
      ctui_logf(E_INF, "[CTUI_WM:BATTERY] - device %s (%s, %.0f%%) @ tick %d\n",
                display_name(device), kind_name(device->type), device->percent,
                ctui_tick_advance());
    }

    device->loaded = 1;
    changed(battery);
  }

  free(call);
  return 0;
}

static void device_added(CTUI_WM_BATTERY *battery, const char *path) {
  ctui_wm_battery_device(battery, path);
  call_async(battery, 0, battery->owner, path,
             "org.freedesktop.DBus.Properties", "GetAll", device_reply, path,
             "s", CTUI_WM_UP_DEVICE);
}

static int devices_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_BATTERY *battery = call->b;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (call_live(call) && bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - can't list UPower's devices: %s\n",
              bus_err->message);
  }

  else if (call_live(call) &&
           sd_bus_message_enter_container(msg, 'a', "o") >= 0) {
    const char *path;
    while (sd_bus_message_read(msg, "o", &path) > 0) {
      device_added(battery, path);
    }

    battery->loaded = 1;
    changed(battery);
  }

  free(call);
  return 0;
}

static int manager_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;

  if (call_live(call) && !sd_bus_message_is_method_error(msg, NULL) &&
      read_props(call->b, call->pp ? KIND_PROFILES : KIND_MANAGER, NULL, msg) >=
          0) {
    if (call->pp) {
      ctui_logf(E_INF, "[CTUI_WM:BATTERY] - power profile %s @ tick %d\n",
                str(call->b->profile), ctui_tick_advance());
      /* an empty profile would read as "no daemon" */
      if (!call->b->profile) {
        set_str(&call->b->profile, "");
      }
    }

    changed(call->b);
  }

  free(call);
  return 0;
}

/* a service (UPower or power-profiles-daemon) is (now) owner: start over */
static void appeared(CTUI_WM_BATTERY *battery, int per_page,
                     const char *owner) {
  if (per_page) {
    g_pp_generation++;
    clear_profiles(battery);
    set_str(&battery->pp_owner, owner);
    call_async(battery, 1, owner, CTUI_WM_PP_PATH,
               "org.freedesktop.DBus.Properties", "GetAll", manager_reply, "",
               "s", CTUI_WM_PP_NAME);

    return;
  }

  g_up_generation++;
  clear_devices(battery);
  set_str(&battery->owner, owner);
  call_async(battery, 0, owner, CTUI_WM_UP_PATH,
             "org.freedesktop.DBus.Properties", "GetAll", manager_reply, "",
             "s", CTUI_WM_UP_NAME);
  call_async(battery, 0, owner, CTUI_WM_UP_PATH, CTUI_WM_UP_NAME,
             "EnumerateDevices", devices_reply, "", NULL, NULL);
}

static void gone(CTUI_WM_BATTERY *battery, int per_page) {
  if (per_page) {
    g_pp_generation++;
    clear_profiles(battery);
    free(battery->pp_owner);
    battery->pp_owner = NULL;
  }

  else {
    g_up_generation++;
    clear_devices(battery);
    free(battery->owner);
    battery->owner = NULL;
  }

  changed(battery);
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  const char *owner;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (!call_live(call)) {
  }

  else if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - no %s: %s\n",
              call->pp ? CTUI_WM_PP_NAME : CTUI_WM_UP_NAME, bus_err->message);
    changed(call->b);
  }

  else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    appeared(call->b, call->pp, owner);
  }

  free(call);
  return 0;
}

static void ask_owner(CTUI_WM_BATTERY *battery, int per_page) {
  call_async(battery, per_page, "org.freedesktop.DBus", "/org/freedesktop/DBus",
             "org.freedesktop.DBus", "GetNameOwner", owner_reply, "", "s",
             per_page ? CTUI_WM_PP_NAME : CTUI_WM_UP_NAME);
}

/* UPower is bus-activated and nothing else in the session may ask for it
 * (Plasma's powerdevil did): start it, then ask its owner either way */
static int started_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (call_live(call)) {
    if (bus_err) {
      ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - can't start %s: %s\n",
                CTUI_WM_UP_NAME, bus_err->message);
    }

    ask_owner(call->b, 0);
  }

  free(call);
  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_BATTERY *battery = userdata;
  const char *name;
  const char *old;
  const char *owner;

  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0) {
    return 0;
  }

  int per_page = strcmp(name, CTUI_WM_PP_NAME) == 0;
  if (!per_page && strcmp(name, CTUI_WM_UP_NAME) != 0) {
    return 0;
  }

  ctui_logf(E_INF, "[CTUI_WM:BATTERY] - %s %s @ tick %d\n", name,
            owner[0] ? "is back" : "gone", ctui_tick_advance());
  if (owner[0]) {
    appeared(battery, per_page, owner);
  }

  else {
    gone(battery, per_page);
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
  CTUI_WM_BATTERY *battery = userdata;
  const char *path = sd_bus_message_get_path(msg);
  const char *iface;

  if (!path || sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }

  int result = -1;
  if (from(battery->pp_owner, msg) && strcmp(iface, CTUI_WM_PP_NAME) == 0) {
    result = read_props(battery, KIND_PROFILES, NULL, msg);
  }

  else if (!from(battery->owner, msg)) {
  }

  else if (strcmp(iface, CTUI_WM_UP_NAME) == 0) {
    result = read_props(battery, KIND_MANAGER, NULL, msg);
  }

  else if (strcmp(iface, CTUI_WM_UP_DEVICE) == 0) {
    /* only devices the store has: a signal can't bring one back */
    for (int i = 0; i < battery->count; i++) {
      if (strcmp(battery->devices[i].path, path) == 0) {
        result = read_props(battery, KIND_DEVICE, &battery->devices[i], msg);
      }
    }
  }

  if (result >= 0) {
    changed(battery);
  }

  return 0;
}

/* DeviceAdded/DeviceRemoved */
static int on_device(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BATTERY *battery = userdata;
  const char *path;

  if (!battery->loaded || !from(battery->owner, msg) ||
      sd_bus_message_read(msg, "o", &path) < 0) {
    return 0;
  }

  if (sd_bus_message_is_signal(msg, NULL, "DeviceAdded")) {
    device_added(battery, path);
  }

  else if (sd_bus_message_is_signal(msg, NULL, "DeviceRemoved") &&
           ctui_wm_battery_remove(battery, path) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:BATTERY] - device %s gone @ tick %d\n", path,
              ctui_tick_advance());
    changed(battery);
  }

  return 0;
}

int ctui_wm_battery_bus(CTUI_WM_BATTERY *battery, sd_bus *bus) {
  battery->bus = bus;
  g_up_generation++;
  g_pp_generation++;
  /* arg0namespace covers both names: PowerProfiles is under UPower's */
  int rc = sd_bus_add_match(bus, &battery->slots[0],
                            "type='signal',sender='org.freedesktop.DBus',"
                            "interface='org.freedesktop.DBus',"
                            "member='NameOwnerChanged',"
                            "arg0namespace='" CTUI_WM_UP_NAME "'",
                            on_owner_changed, battery);

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &battery->slots[1],
                          "type='signal',"
                          "interface='org.freedesktop.DBus.Properties',"
                          "member='PropertiesChanged',"
                          "path_namespace='" CTUI_WM_UP_PATH "'",
                          on_props_changed, battery);
  }

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &battery->slots[2],
                          "type='signal',interface='" CTUI_WM_UP_NAME "',"
                          "path='" CTUI_WM_UP_PATH "'",
                          on_device, battery);
  }

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:BATTERY] - can't join the bus: %s\n",
              strerror(-rc));
    ctui_wm_battery_free(battery);
    return -1;
  }

  CALL *call = call_new(battery, 0, "");
  if (sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                               "/org/freedesktop/DBus", "org.freedesktop.DBus",
                               "StartServiceByName", started_reply, call, "su",
                               CTUI_WM_UP_NAME, 0u) < 0) {
    free(call);
    ask_owner(battery, 0);
  }

  ask_owner(battery, 1);
  return 0;
}

void ctui_wm_battery_free(CTUI_WM_BATTERY *battery) {
  for (int i = 0; i < 3; i++) {
    battery->slots[i] = sd_bus_slot_unref(battery->slots[i]);
  }

  for (int i = 0; i < 2; i++) {
    battery->session_slots[i] = sd_bus_slot_unref(battery->session_slots[i]);
  }

  /* the block would end with the connection anyway, but the connection
   * outlives a config without "battery" */
  if (battery->cookie && battery->session && battery->agent_owner) {
    sd_bus_call_method_async(
        battery->session, NULL, battery->agent_owner, CTUI_WM_PA_PATH,
        CTUI_WM_PA_NAME, "ReleaseInhibition", NULL, NULL, "u", battery->cookie);
  }

  if (battery->inhibit_fd >= 0) {
    close(battery->inhibit_fd);
  }

  clear_blockers(battery);
  free(battery->agent_owner);
  ctui_wm_brightness_free(&battery->brightness);
  clear_devices(battery);
  clear_profiles(battery);
  free(battery->owner);
  free(battery->pp_owner);
  *battery = (CTUI_WM_BATTERY){.inhibit_fd = -1};
  g_up_generation++;
  g_pp_generation++;
}

static int set_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - profile %s refused: %s\n", call->what,
              bus_err->message);
  }

  free(call);
  return 0;
}

int ctui_wm_battery_set_profile(CTUI_WM_BATTERY *battery, const char *profile) {
  int known = 0;
  for (int i = 0; i < battery->profile_count; i++) {
    known |= strcmp(battery->profiles[i], profile) == 0;
  }

  sd_bus_message *msg = NULL;
  if (!battery->bus || !battery->pp_owner || !known ||
      sd_bus_message_new_method_call(
          battery->bus, &msg, battery->pp_owner, CTUI_WM_PP_PATH,
          "org.freedesktop.DBus.Properties", "Set") < 0) {
    return -1;
  }

  /* polkit may want to ask */
  sd_bus_message_set_allow_interactive_authorization(msg, 1);
  CALL *call = call_new(battery, 1, profile);
  int rc = sd_bus_message_append(msg, "ssv", CTUI_WM_PP_NAME, "ActiveProfile",
                                 "s", profile);

  if (rc >= 0) {
    rc = sd_bus_call_async(battery->bus, NULL, msg, set_reply, call,
                           120 * 1000000ULL);
  }

  sd_bus_message_unref(msg);
  if (rc < 0) {
    free(call);
    return -1;
  }

  ctui_logf(E_INF, "[CTUI_WM:BATTERY] - profile %s @ tick %d\n", profile,
            ctui_tick_advance());
  return 0;
}

/* --- the sleep/lock block (powerdevil, session bus) --- */

/* the same for powerdevil's calls (process-wide: as above) */
static unsigned g_pa_generation;

typedef struct {
  CTUI_WM_BATTERY *b;
  unsigned generation;
} PA_CALL;

static PA_CALL *pa_call(CTUI_WM_BATTERY *battery) {
  PA_CALL *call = malloc(sizeof *call);
  *call = (PA_CALL){.b = battery, .generation = g_pa_generation};
  return call;
}

static int pa_live(const PA_CALL *call) {
  return call->b->session && call->generation == g_pa_generation;
}

/* ActiveInhibitions: a(ssssu) -- what, app, reason, mode, flags */
static int read_blockers(CTUI_WM_BATTERY *battery, sd_bus_message *msg) {
  clear_blockers(battery);
  int rc = sd_bus_message_enter_container(msg, 'a', "(ssssu)");
  const char *what;
  const char *app;
  const char *reason;
  const char *mode;
  uint32_t flags;

  while (rc >= 0 && (rc = sd_bus_message_read(msg, "(ssssu)", &what, &app,
                                              &reason, &mode, &flags)) > 0) {
    if (strcmp(app, CTUI_WM_PA_APP) != 0 && strcmp(mode, "block") == 0) {
      ctui_wm_battery_add_blocker(battery, app, reason);
    }
  }

  return rc < 0 ? rc : sd_bus_message_exit_container(msg);
}

static int blockers_reply(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  PA_CALL *call = userdata;

  if (pa_live(call) && !sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_enter_container(msg, 'v', "a(ssssu)") >= 0 &&
      read_blockers(call->b, msg) >= 0) {
    changed(call->b);
  }

  free(call);
  return 0;
}

static int on_agent_props(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_BATTERY *battery = userdata;
  const char *iface;

  if (!from(battery->agent_owner, msg) ||
      sd_bus_message_read(msg, "s", &iface) < 0 ||
      strcmp(iface, CTUI_WM_PA_NAME) != 0 ||
      sd_bus_message_enter_container(msg, 'a', "{sv}") < 0) {
    return 0;
  }

  int seen = 0;
  while (sd_bus_message_enter_container(msg, 'e', "sv") > 0) {
    const char *key;
    if (sd_bus_message_read(msg, "s", &key) < 0) {
      break;
    }

    if (strcmp(key, "ActiveInhibitions") == 0 &&
        sd_bus_message_enter_container(msg, 'v', "a(ssssu)") >= 0) {
      seen = read_blockers(battery, msg) >= 0;
      sd_bus_message_exit_container(msg);
    }

    else {
      sd_bus_message_skip(msg, "v");
    }

    sd_bus_message_exit_container(msg);
  }

  if (seen) {
    changed(battery);
  }

  return 0;
}

static void release(CTUI_WM_BATTERY *battery, unsigned cookie) {
  sd_bus_call_method_async(battery->session, NULL, battery->agent_owner,
                           CTUI_WM_PA_PATH, CTUI_WM_PA_NAME,
                           "ReleaseInhibition", NULL, NULL, "u", cookie);
}

static int add_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  PA_CALL *call = userdata;
  CTUI_WM_BATTERY *battery = call->b;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  uint32_t cookie;

  if (!pa_live(call)) {
  }

  else if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - can't block sleep: %s\n",
              bus_err->message);
    battery->block = 0;
    changed(battery);
  }

  else if (sd_bus_message_read(msg, "u", &cookie) >= 0) {
    if (battery->block && !battery->cookie) {
      battery->cookie = cookie;
    }

    else {
      /* switched off (or asked twice) while this was in flight */
      release(battery, cookie);
    }
  }

  free(call);
  return 0;
}

static void add_inhibition(CTUI_WM_BATTERY *battery) {
  PA_CALL *call = pa_call(battery);
  if (sd_bus_call_method_async(
          battery->session, NULL, battery->agent_owner, CTUI_WM_PA_PATH,
          CTUI_WM_PA_NAME, "AddInhibition", add_reply, call, "uss",
          CTUI_WM_PA_POLICIES, CTUI_WM_PA_APP, CTUI_WM_PA_REASON) < 0) {
    free(call);
  }
}

/* --- the same without powerdevil: logind (system bus) --- */

static void logind_release(CTUI_WM_BATTERY *battery) {
  if (battery->inhibit_fd >= 0) {
    close(battery->inhibit_fd);
    battery->inhibit_fd = -1;
  }
}

static int inhibit_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  PA_CALL *call = userdata;
  CTUI_WM_BATTERY *battery = call->b;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  int fd;

  if (!pa_live(call) || !battery->logind) {
  }

  else if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - logind won't block sleep: %s\n",
              bus_err->message);
    battery->block = 0;
    changed(battery);
  }

  else if (sd_bus_message_read(msg, "h", &fd) >= 0 && battery->block &&
           battery->inhibit_fd < 0) {
    /* the message owns fd: keep a copy, held until switched off */
    battery->inhibit_fd = fcntl(fd, F_DUPFD_CLOEXEC, 3);
  }

  free(call);
  return 0;
}

static void logind_inhibit(CTUI_WM_BATTERY *battery) {
  PA_CALL *call = pa_call(battery);
  if (!battery->bus ||
      sd_bus_call_method_async(
          battery->bus, NULL, CTUI_WM_LOGIND_NAME, CTUI_WM_LOGIND_PATH,
          CTUI_WM_LOGIND_MANAGER, "Inhibit", inhibit_reply, call, "ssss",
          "sleep:idle", CTUI_WM_PA_APP, CTUI_WM_PA_REASON, "block") < 0) {
    free(call);
  }
}

/* ListInhibitors: a(ssssuu) -- what, who, why, mode, uid, pid. The
 * blocking ones about sleep or idle, but ours */
static int inhibitors_reply(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  PA_CALL *call = userdata;
  CTUI_WM_BATTERY *battery = call->b;
  int result = -1;

  if (pa_live(call) && battery->logind &&
      !sd_bus_message_is_method_error(msg, NULL)) {
    clear_blockers(battery);
    result = sd_bus_message_enter_container(msg, 'a', "(ssssuu)");
    const char *what;
    const char *who;
    const char *why;
    const char *mode;
    uint32_t uid;
    uint32_t pid;

    while (result >= 0 &&
           (result = sd_bus_message_read(msg, "(ssssuu)", &what, &who, &why,
                                         &mode, &uid, &pid)) > 0) {
      if (strcmp(mode, "block") == 0 &&
          (strstr(what, "sleep") || strstr(what, "idle")) &&
          !((int)pid == (int)getpid() && strcmp(who, CTUI_WM_PA_APP) == 0)) {
        ctui_wm_battery_add_blocker(battery, who, why);
      }
    }

    changed(battery);
  }

  free(call);
  return 0;
}

static void logind_poll(CTUI_WM_BATTERY *battery, long now_ms) {
  battery->logind_poll_at = now_ms + CTUI_WM_LOGIND_POLL_MS;
  PA_CALL *call = pa_call(battery);

  if (!battery->bus || sd_bus_call_method_async(
                           battery->bus, NULL, CTUI_WM_LOGIND_NAME,
                           CTUI_WM_LOGIND_PATH, CTUI_WM_LOGIND_MANAGER,
                           "ListInhibitors", inhibitors_reply, call, "") < 0) {
    free(call);
  }
}

/* powerdevil is (known to be) missing: logind takes over the block */
static void logind_start(CTUI_WM_BATTERY *battery) {
  ctui_log(E_INF, "[CTUI_WM:BATTERY] - no powerdevil: blocking sleep "
                  "through logind\n");
  battery->logind = 1;
  battery->logind_poll_at = 0; /* the next tick reads the others */
  clear_blockers(battery);

  if (battery->block) {
    logind_inhibit(battery);
  }

  changed(battery);
}

static void logind_stop(CTUI_WM_BATTERY *battery) {
  battery->logind = 0;
  battery->logind_poll_at = 0;
  logind_release(battery);
}

long ctui_wm_battery_next_ms(const CTUI_WM_BATTERY *battery, long now_ms) {
  long next = ctui_wm_brightness_next_ms(&battery->brightness, now_ms);
  if (!battery->logind) {
    return next;
  }

  long poll =
      battery->logind_poll_at > now_ms ? battery->logind_poll_at - now_ms : 0;
  return next < 0 || poll < next ? poll : next;
}

void ctui_wm_battery_tick(CTUI_WM_BATTERY *battery, long now_ms) {
  if (battery->logind && now_ms >= battery->logind_poll_at) {
    logind_poll(battery, now_ms);
  }

  ctui_wm_brightness_tick(&battery->brightness, now_ms);
}

static void agent_appeared(CTUI_WM_BATTERY *battery, const char *owner) {
  g_pa_generation++;
  logind_stop(battery);
  set_str(&battery->agent_owner, owner);
  battery->agent_loaded = 1;
  battery->cookie = 0;
  clear_blockers(battery);
  PA_CALL *call = pa_call(battery);

  if (sd_bus_call_method_async(battery->session, NULL, owner, CTUI_WM_PA_PATH,
                               "org.freedesktop.DBus.Properties", "Get",
                               blockers_reply, call, "ss", CTUI_WM_PA_NAME,
                               "ActiveInhibitions") < 0) {
    free(call);
  }

  if (battery->block) {
    /* powerdevil restarted: ours went with it */
    add_inhibition(battery);
  }

  changed(battery);
}

static int agent_owner_reply(sd_bus_message *msg, void *userdata,
                             sd_bus_error *err) {
  (void)err;
  PA_CALL *call = userdata;
  const char *owner;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (!pa_live(call)) {
  }

  else if (bus_err) {
    ctui_logf(E_INF, "[CTUI_WM:BATTERY] - no powerdevil: %s\n",
              bus_err->message);
    logind_start(call->b);
  }

  else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    agent_appeared(call->b, owner);
  }

  free(call);
  return 0;
}

static int on_agent_owner(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_BATTERY *battery = userdata;
  const char *name;
  const char *old;
  const char *owner;

  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strcmp(name, CTUI_WM_PA_NAME) != 0) {
    return 0;
  }

  ctui_logf(E_INF, "[CTUI_WM:BATTERY] - powerdevil %s @ tick %d\n",
            owner[0] ? "is back" : "gone", ctui_tick_advance());
  if (owner[0]) {
    agent_appeared(battery, owner);
    return 0;
  }

  g_pa_generation++;
  free(battery->agent_owner);
  battery->agent_owner = NULL;
  battery->agent_loaded = 0;
  battery->cookie = 0;
  logind_start(battery);

  return 0;
}

static void brightness_changed(CTUI_WM_BRIGHTNESS *brightness, void *userdata) {
  (void)brightness;
  changed(userdata);
}

int ctui_wm_battery_session(CTUI_WM_BATTERY *battery, sd_bus *bus) {
  battery->session = bus;
  battery->brightness.changed = brightness_changed;
  battery->brightness.userdata = battery;
  /* without powerdevil, a backlight is set through logind */
  battery->brightness.system = battery->bus;
  ctui_wm_brightness_bus(&battery->brightness, bus);
  g_pa_generation++;
  int rc = sd_bus_add_match(bus, &battery->session_slots[0],
                            "type='signal',sender='org.freedesktop.DBus',"
                            "interface='org.freedesktop.DBus',"
                            "member='NameOwnerChanged',"
                            "arg0='" CTUI_WM_PA_NAME "'",
                            on_agent_owner, battery);

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &battery->session_slots[1],
                          "type='signal',"
                          "interface='org.freedesktop.DBus.Properties',"
                          "member='PropertiesChanged',"
                          "path='" CTUI_WM_PA_PATH "'",
                          on_agent_props, battery);
  }

  PA_CALL *call = pa_call(battery);
  if (rc >= 0) {
    rc = sd_bus_call_method_async(
        bus, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "GetNameOwner", agent_owner_reply, call, "s",
        CTUI_WM_PA_NAME);
  }

  if (rc < 0) {
    free(call);
    ctui_logf(E_ERR, "[CTUI_WM:BATTERY] - can't join the session bus: %s\n",
              strerror(-rc));
    return -1;
  }

  return 0;
}

void ctui_wm_battery_want_block(CTUI_WM_BATTERY *battery) {
  if ((battery->session && battery->agent_owner) || battery->logind) {
    ctui_wm_battery_set_block(battery, 1);
    return;
  }

  /* agent_appeared() / logind_start() take it */
  battery->block = 1;
  ctui_logf(E_INF,
            "[CTUI_WM:BATTERY] - sleep/lock block wanted back @ tick "
            "%d\n",
            ctui_tick_advance());
  changed(battery);
}

int ctui_wm_battery_block_save(const char *path, int on, const char *boot) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"block\":%s,\"boot\":", on ? "true" : "false");
  ctui_json_quote(&buf, boot);
  ctui_buf_add(&buf, "}\n", 2);
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *file = fopen(tmp, "w");
  int ok = file && fputs(buf.s, file) >= 0;

  ok = file && fclose(file) == 0 && ok && rename(tmp, path) == 0;
  free(buf.s);

  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:BATTERY] - can't save %s\n", path);
    return -1;
  }

  return 0;
}

int ctui_wm_battery_block_load(const char *path, const char *boot) {
  FILE *file = fopen(path, "r");
  if (!file) {
    return 0;
  }

  char buf[512];
  size_t got = fread(buf, 1, sizeof buf - 1, file);

  fclose(file);
  buf[got] = '\0';
  char err[64];
  CTUI_JSON *value = ctui_json_parse(buf, err, sizeof err);
  int on = value && ctui_json_bool(ctui_json_get(value, "block"), 0) &&
           strcmp(ctui_json_str(ctui_json_get(value, "boot"), ""), boot) == 0;

  ctui_json_free(value);
  return on;
}

int ctui_wm_battery_set_block(CTUI_WM_BATTERY *battery, int on) {
  if (!(battery->session && battery->agent_owner) && !battery->logind) {
    return -1;
  }

  on = !!on;
  if (on == battery->block) {
    return 0;
  }

  battery->block = on;
  ctui_logf(E_INF, "[CTUI_WM:BATTERY] - sleep/lock block %s @ tick %d\n",
            on ? "on" : "off", ctui_tick_advance());

  if (battery->logind) {
    if (on) {
      logind_inhibit(battery);
    }

    else {
      logind_release(battery);
    }
  }

  else if (on) {
    add_inhibition(battery);
  }

  else if (battery->cookie) {
    release(battery, battery->cookie);
    battery->cookie = 0;
  }

  changed(battery);
  return 0;
}
