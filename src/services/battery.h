#ifndef CTUI_WM_BATTERY_H
#define CTUI_WM_BATTERY_H

#include "services/brightness.h"
#include "json/buf.h"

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
 * The "block sleep and screen locking" switch (Plasma's battery applet has
 * the same) is powerdevil's, on the session bus: PolicyAgent.AddInhibition
 * holds a block for as long as our connection lives (so it ends with the
 * supervisor) and ReleaseInhibition drops it; ActiveInhibitions says what
 * else is blocking (a video playing, ...). It's re-asked for if powerdevil
 * restarts. Without powerdevil (not KDE), logind's Inhibit("sleep:idle",
 * block) holds it instead, for as long as we keep the fd it returns, and
 * ListInhibitors (polled: logind doesn't signal changes) names the
 * others. The monitors' brightness (brightness.h) comes from powerdevil
 * too and rides along in the same snapshot.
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
  char *serial;     /* Serial ("" = none): plugins' extras go by it */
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

/* someone else blocking sleep/locking (ActiveInhibitions) */
typedef struct {
  char *app, *reason;
} CTUI_WM_BATTERY_BLOCKER;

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
  /* the sleep/lock block: wanted by the user, and powerdevil's cookie for
   * ours (0 = not held). logind: powerdevil is known to be missing, so the
   * block is logind's inhibitor fd (-1 = not held); others polled at
   * logind_poll_at (monotonic ms) */
  int block, agent_loaded;
  unsigned cookie;
  int logind, inhibit_fd;
  long logind_poll_at;
  CTUI_WM_BATTERY_BLOCKER *blockers; /* the others, one per app+reason */
  int blocker_count;
  CTUI_WM_BRIGHTNESS brightness; /* the monitors, on the session bus */
  /* the "extras" array (plugin services': plugin.h), each after a ','
   * when *count_out is non-zero (counted up); NULL = none */
  void (*extras)(CTUI_BUF *out, int *count_out, void *userdata);
  void *extras_data;
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_BATTERY *battery, void *userdata);
  void *userdata;
  /* set by ctui_wm_battery_bus() */
  sd_bus *bus;
  char *owner, *pp_owner; /* UPower's and power-profiles-daemon's */
  sd_bus_slot *slots[3];
  /* set by ctui_wm_battery_session() */
  sd_bus *session;
  char *agent_owner; /* powerdevil's PolicyAgent */
  sd_bus_slot *session_slots[2];
};

void ctui_wm_battery_init(CTUI_WM_BATTERY *battery);
/* drops the matches (if any) and all state, silently */
void ctui_wm_battery_free(CTUI_WM_BATTERY *battery);

/* the device at path, created empty if missing */
CTUI_WM_BATTERY_DEV *ctui_wm_battery_device(CTUI_WM_BATTERY *battery,
                                            const char *path);
/* -1 if there's no such device */
int ctui_wm_battery_remove(CTUI_WM_BATTERY *battery, const char *path);
/* adds someone else's block (deduplicated by app and reason) */
void ctui_wm_battery_add_blocker(CTUI_WM_BATTERY *battery, const char *app,
                                 const char *reason);
/* replaces the power profile choices (NULL-terminated) */
void ctui_wm_battery_set_profiles(CTUI_WM_BATTERY *battery,
                                  const char *const *profiles);

/* the state as one JSON object for the hub:
 * {"battery":{"loaded","on_battery","devices":[{"kind","name","serial",
 *  "percent","level","state","time","supply","warning"}],"profile",
 *  "profiles":[...],"degraded","block":{"available","on","others":[{"app",
 *  "reason"}]},"extras":[{"serial",...plugin.h}],"displays":[...
 *  brightness.h]}}
 * Devices: loaded, present, not line power; the computer's own batteries
 * first, then by name. kind: "battery", "ups", "mouse", "keyboard",
 * "headset", "phone", "gaming-input", ... (UPower's names); level: "" when
 * percent is exact, else "low", "normal", "high", "full", ...; state:
 * "charging", "discharging", "full", "empty", "pending-charge",
 * "pending-discharge", "unknown"; time: seconds to full while charging, to
 * empty while discharging, else 0; warning: "", "low", "critical",
 * "action". profile: "" without power-profiles-daemon. block.available:
 * powerdevil's PolicyAgent is there, or known missing (logind then); on:
 * the user wants ours. */
void ctui_wm_battery_json(const CTUI_WM_BATTERY *battery, CTUI_BUF *out);

/* follows UPower and power-profiles-daemon on bus. 0 on success. */
int ctui_wm_battery_bus(CTUI_WM_BATTERY *battery, sd_bus *bus);

/* follows powerdevil on the session bus: its PolicyAgent for the
 * sleep/lock block, its ScreenBrightness for the monitors. 0 on success. */
int ctui_wm_battery_session(CTUI_WM_BATTERY *battery, sd_bus *bus);

/* the user switched the sleep/lock block on (1) or off (0). Async; -1
 * while it's not known yet whether powerdevil is there. */
int ctui_wm_battery_set_block(CTUI_WM_BATTERY *battery, int on);

/* the block, wanted before it's known where it's held (a restart taking
 * it back): taken as soon as powerdevil or logind turns out to be there,
 * right away if that's known already */
void ctui_wm_battery_want_block(CTUI_WM_BATTERY *battery);

/* the block across supervisor restarts: a state file saying it's on
 * during boot (the kernel's boot_id), so a restart or re-exec takes it
 * back but a reboot starts without it. save: 0, or -1 (logged); load: 1
 * if it's on for this boot, else 0 (no file, off, another boot). */
int ctui_wm_battery_block_save(const char *path, int on, const char *boot);
int ctui_wm_battery_block_load(const char *path, const char *boot);

/* without powerdevil, the other blockers come from polling logind, and the
 * displays' brightness is driven locally (brightness.h): ms until one of
 * them is due (-1: never), and doing it */
long ctui_wm_battery_next_ms(const CTUI_WM_BATTERY *battery, long now_ms);
void ctui_wm_battery_tick(CTUI_WM_BATTERY *battery, long now_ms);

/* the user picked a power profile. Async; -1 if it isn't one of the
 * choices or there's no daemon. */
int ctui_wm_battery_set_profile(CTUI_WM_BATTERY *battery, const char *profile);

#endif
