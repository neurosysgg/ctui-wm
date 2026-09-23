#ifndef CTUI_WM_BATTERY_H
#define CTUI_WM_BATTERY_H

#include "json.h"

#include <systemd/sd-bus.h>

/* Batteries and the power profile, followed by the supervisor on the
 * system bus: every device UPower reports a battery for (the laptop's own,
 * a UPS, a wireless mouse, keyboard, headset, ...) and power-profiles-
 * daemon's active profile, which zones can switch. Zones get it as JSON
 * from the hub (one client for every "battery" widget).
 *
 * UPower: EnumerateDevices and a GetAll per device, then DeviceAdded/
 * DeviceRemoved and the devices' PropertiesChanged (with the new values).
 * power-profiles-daemon (org.freedesktop.UPower.PowerProfiles): GetAll,
 * then PropertiesChanged. Either may be missing or restart; both are
 * followed by NameOwnerChanged. Low-battery warnings aren't done here:
 * powerdevil (outside plasmashell) sends those.
 *
 * Like network.h, the store is plain data (the tests fill it directly);
 * ctui_wm_battery_bus() follows the services on a bus. */

/* UPower's device kinds (Type), the ones named here */
enum {
  CTUI_WM_UP_LINE_POWER = 1,
  CTUI_WM_UP_BATTERY = 2,
};

typedef struct {
  char *path;
  char *name;       /* Model ("" = none, show native) */
  char *native;     /* NativePath */
  unsigned type;    /* UPower's kind */
  unsigned state;   /* 1 charging, 2 discharging, 4 full, ... */
  unsigned level;   /* BatteryLevel: 1 = none, use percent */
  unsigned warning; /* WarningLevel: 3 low, 4 critical, 5 action */
  double percent;
  long long to_empty, to_full; /* seconds, 0 = unknown */
  int power_supply;            /* powers the computer */
  int present;
  int loaded; /* its GetAll has answered */
} CTUI_WM_BATTERY_DEV;

typedef struct CTUI_WM_BATTERY CTUI_WM_BATTERY;
struct CTUI_WM_BATTERY {
  int loaded; /* UPower's EnumerateDevices has answered */
  int on_battery;
  CTUI_WM_BATTERY_DEV *devices;
  int count;
  /* power-profiles-daemon; profile NULL = not there */
  char *profile;
  char **profiles; /* the choices, in its order */
  int profile_count;
  char *degraded; /* PerformanceDegraded: why performance is held back */
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_BATTERY *b, void *userdata);
  void *userdata;
  /* set by ctui_wm_battery_bus() */
  sd_bus *bus;
  char *owner, *pp_owner; /* UPower's and power-profiles-daemon's */
  sd_bus_slot *slots[3];
};

void ctui_wm_battery_init(CTUI_WM_BATTERY *b);
/* drops the matches (if any) and all state, silently */
void ctui_wm_battery_free(CTUI_WM_BATTERY *b);

/* the device at path, created empty if missing */
CTUI_WM_BATTERY_DEV *ctui_wm_battery_device(CTUI_WM_BATTERY *b,
                                            const char *path);
/* -1 if there's no such device */
int ctui_wm_battery_remove(CTUI_WM_BATTERY *b, const char *path);
/* replaces the power profile choices (NULL-terminated) */
void ctui_wm_battery_set_profiles(CTUI_WM_BATTERY *b,
                                  const char *const *profiles);

/* the state as one JSON object for the hub:
 * {"battery":{"loaded","on_battery","devices":[{"kind","name","percent",
 *  "level","state","time","supply","warning"}],"profile","profiles":[...],
 *  "degraded"}}
 * Devices: loaded, present, not line power; the computer's own batteries
 * first, then by name. kind: "battery", "ups", "mouse", "keyboard",
 * "headset", "phone", "gaming-input", ... (UPower's names); level: "" when
 * percent is exact, else "low", "normal", "high", "full", ...; state:
 * "charging", "discharging", "full", "empty", "pending-charge",
 * "pending-discharge", "unknown"; time: seconds to full while charging, to
 * empty while discharging, else 0; warning: "", "low", "critical",
 * "action". profile: "" without power-profiles-daemon. */
void ctui_wm_battery_json(const CTUI_WM_BATTERY *b, CTUI_WM_BUF *out);

/* follows UPower and power-profiles-daemon on bus. 0 on success. */
int ctui_wm_battery_bus(CTUI_WM_BATTERY *b, sd_bus *bus);

/* the user picked a power profile. Async; -1 if it isn't one of the
 * choices or there's no daemon. */
int ctui_wm_battery_set_profile(CTUI_WM_BATTERY *b, const char *profile);

#endif
