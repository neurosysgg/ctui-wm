#ifndef CTUI_WM_NETWORK_H
#define CTUI_WM_NETWORK_H

#include "base/bus.h"
#include "json/buf.h"

/* The network, followed by the supervisor through NetworkManager on the
 * system bus: its overall state, the Wi-Fi switch, wired devices, the
 * access points the Wi-Fi devices see and which of them have a saved
 * connection. Zones get it as JSON from the hub (one client for every
 * "network" widget) and send connect/disconnect/scan/Wi-Fi on-off back.
 *
 * NM exports an ObjectManager at /org/freedesktop: GetManagedObjects once
 * (and after NM restarts), then InterfacesAdded/InterfacesRemoved and every
 * object's PropertiesChanged, which carry the new values. Saved connections
 * have no properties worth reading; their settings (id, type, SSID) come
 * from GetSettings, again on their Updated signal.
 *
 * Like media.h, the store is plain data (the tests fill it directly);
 * ctui_wm_network_bus() follows NetworkManager on a bus. Secrets never
 * pass through here: connecting to a new secured network leaves NM to ask
 * a secret agent for the password (plasma-nm's, in kded6, or ours:
 * nmagent.h). */

/* NM's enums, the values this reads */
enum {
  CTUI_WM_NM_DEVICE_ETHERNET = 1,
  CTUI_WM_NM_DEVICE_WIFI = 2,
  CTUI_WM_NM_DEVICE_UNAVAILABLE = 20,
  CTUI_WM_NM_DEVICE_DISCONNECTED = 30,
  CTUI_WM_NM_DEVICE_PREPARE = 40,
  CTUI_WM_NM_DEVICE_ACTIVATED = 100,
  CTUI_WM_NM_DEVICE_DEACTIVATING = 110,
};

typedef struct {
  char *path;
  char *iface;
  unsigned type, state;
  int managed;
  char *active; /* its Connection.Active ("/" = none) */
  char *ap;     /* Wi-Fi: ActiveAccessPoint */
  char **aps;   /* Wi-Fi: AccessPoints */
  int ap_count;
} CTUI_WM_NET_DEVICE;

typedef struct {
  char *path;
  char *ssid;   /* "" for a hidden network */
  int strength; /* 0-100 */
  int secure;
} CTUI_WM_NET_AP;

typedef struct {
  char *path;
  char *id, *type; /* "802-11-wireless", "802-3-ethernet", "vpn", ... */
  char *settings;  /* the saved connection it runs */
  unsigned state;  /* 1 activating, 2 activated, 3 deactivating */
} CTUI_WM_NET_ACTIVE;

typedef struct {
  char *path;
  char *id, *type, *ssid; /* ssid: Wi-Fi only */
  char *uuid;
  /* WireGuard only (network_wg.c): the first peer's endpoint, the first
   * address, a peer taking all of a family (the tunnel the default route) */
  char *endpoint, *address;
  int full;
  /* Settings.Connection.Flags: 0x2 generated, 0x8 external -- NM's own
   * wrapper of a device someone else set up (Mullvad's wg0-mullvad) */
  unsigned flags;
  int loaded; /* GetSettings has answered */
} CTUI_WM_NET_SAVED;

typedef struct CTUI_WM_NETWORK CTUI_WM_NETWORK;
struct CTUI_WM_NETWORK {
  int loaded; /* NM is there and GetManagedObjects has answered */
  unsigned state, connectivity;
  int wifi_enabled, wifi_hardware, networking;
  char *primary; /* PrimaryConnection, a Connection.Active */
  CTUI_WM_NET_DEVICE *devices;
  CTUI_WM_NET_AP *aps;
  CTUI_WM_NET_ACTIVE *actives;
  CTUI_WM_NET_SAVED *saved;
  int device_count, ap_count, active_count, saved_count;
  char *wg_message; /* the last WireGuard command that failed, and why */
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_NETWORK *network, void *userdata);
  void *userdata;
  /* set by ctui_wm_network_bus() */
  sd_bus *bus;
  char *owner; /* NM's unique name: what its signals come from */
  sd_bus_slot *slots[4];
};

void ctui_wm_network_init(CTUI_WM_NETWORK *network);
/* drops the matches (if any) and every object, silently */
void ctui_wm_network_free(CTUI_WM_NETWORK *network);
/* forgets every object and the manager's state (NM went away) */
void ctui_wm_network_clear(CTUI_WM_NETWORK *network);

/* the store's objects by path, created empty if missing */
CTUI_WM_NET_DEVICE *ctui_wm_network_device(CTUI_WM_NETWORK *network,
                                           const char *path);
CTUI_WM_NET_AP *ctui_wm_network_ap(CTUI_WM_NETWORK *network, const char *path);
CTUI_WM_NET_ACTIVE *ctui_wm_network_active(CTUI_WM_NETWORK *network,
                                           const char *path);
CTUI_WM_NET_SAVED *ctui_wm_network_saved(CTUI_WM_NETWORK *network,
                                         const char *path);
/* sets a string field to value (NULL = "") */
void ctui_wm_network_set(char **field, const char *value);
/* an SSID's bytes as a string, losslessly: valid printable UTF-8 as is,
 * a backslash as "\\", any other byte (NUL, control, C1, not UTF-8) as
 * "\xHH". Two networks never share a name, and the name the widget sends
 * back matches the one it was shown. */
char *ctui_wm_network_ssid(const unsigned char *bytes, size_t len);

/* the state as one JSON object for the hub:
 * {"network":{"loaded","state","connectivity","wifi":{"enabled",
 *  "hardware","device"},"primary":{"name","type","strength"}|null,
 *  "wired":[{"device","state","connection"}],
 *  "networks":[{"ssid","strength","secure","known","state"}]}}
 * state: "connected", "connecting", "disconnected", "asleep", "unknown";
 * connectivity: "full", "limited", "portal", "none", "unknown"; a
 * network's state: "active", "connecting" or "". Networks are the visible
 * SSIDs (one entry per SSID: its strongest access point, or the one in use),
 * the one in use first, then the saved ones, then by strength. */
void ctui_wm_network_json(const CTUI_WM_NETWORK *network, CTUI_BUF *out);

/* follows NetworkManager on bus. 0 on success. */
int ctui_wm_network_bus(CTUI_WM_NETWORK *network, sd_bus *bus);

/* the user asked: "wifi" (value 0/1: the Wi-Fi switch), "scan", "connect"
 * or "disconnect" a Wi-Fi network (ssid) or a wired device (device, its
 * interface name), "forget" a Wi-Fi network (ssid: its saved connections
 * deleted, passwords too). Async; -1 if there's nothing to do it to or no bus.
 */
int ctui_wm_network_command(CTUI_WM_NETWORK *network, const char *action,
                            const char *ssid, const char *device, int value);

/* --- WireGuard tunnels (network_wg.c): NM's "wireguard" connections, the
 * vpn widget's own (notes/vpn.md "WireGuard") --- */

/* {"loaded","tunnels":[{"name","uuid","state","endpoint","address",
 *  "full"}],"message"}: the saved connections of type wireguard, by name;
 * state "connected", "connecting", "disconnecting" or "" */
void ctui_wm_network_wireguard_json(const CTUI_WM_NETWORK *network,
                                    CTUI_BUF *out);

/* "wg-up" / "wg-down" / "wg-delete" the tunnel key names (its uuid or
 * name), or "wg-import" a wg-quick .conf (conf, len bytes) as name: a new
 * connection owned by user, or the tunnel of that name updated (its
 * secrets too). Async; -1 if there's nothing to do it to (or the .conf
 * doesn't parse), the reason in wg_message. */
int ctui_wm_network_wireguard(CTUI_WM_NETWORK *network, const char *action,
                              const char *key, const char *conf, size_t len,
                              const char *user);

#endif
