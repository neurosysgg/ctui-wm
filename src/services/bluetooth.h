#ifndef CTUI_WM_BLUETOOTH_H
#define CTUI_WM_BLUETOOTH_H

#include "base/bus.h"
#include "json/buf.h"

/* Bluetooth, followed by the supervisor through bluez on the system bus:
 * the adapter (on/off, discovering), the paired devices (connected or not,
 * battery) and, while discovering, the unpaired ones in range. Zones get it
 * as JSON from the hub (one client for every "bluetooth" widget) and send
 * power/scan/connect/disconnect/pair back.
 *
 * bluez exports an ObjectManager at "/": GetManagedObjects once (and after
 * bluetoothd restarts), then InterfacesAdded/InterfacesRemoved and every
 * object's PropertiesChanged. Pairing codes aren't handled here: bluez
 * asks the default agent (bluedevil's, in kded6, or ours: btagent.h). A scan
 * runs for CTUI_WM_BT_SCAN_MS and is then stopped (ctui_wm_bluetooth_tick()).
 *
 * Like network.h, the store is plain data (the tests fill it directly);
 * ctui_wm_bluetooth_bus() follows bluez on a bus. */

#define CTUI_WM_BT_SCAN_MS 30000

typedef struct {
  char *path;
  char *name; /* Alias (bluez falls back to the address itself) */
  char *address;
  char *icon;    /* bluez's Icon: "audio-headset", "input-mouse", ... */
  char *adapter; /* the adapter's path */
  int named;     /* has a Name (unpaired ones without one aren't shown) */
  int paired, connected, trusted;
  int battery;    /* Battery1 Percentage, -1 = none */
  int rssi;       /* while discovered, 0 = unknown */
  int connecting; /* a Connect/Pair of ours is in flight */
} CTUI_WM_BT_DEVICE;

typedef struct {
  char *path;
  char *name;
  char *power_state; /* "on", "off", "off-blocked", ... */
  int powered, discovering;
} CTUI_WM_BT_ADAPTER;

typedef struct CTUI_WM_BLUETOOTH CTUI_WM_BLUETOOTH;
struct CTUI_WM_BLUETOOTH {
  int loaded; /* bluetoothd is there and GetManagedObjects has answered */
  CTUI_WM_BT_ADAPTER *adapters;
  CTUI_WM_BT_DEVICE *devices;
  int adapter_count, device_count;
  long scan_until; /* monotonic ms our scan stops at, 0 = none running */
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_BLUETOOTH *bluetooth, void *userdata);
  void *userdata;
  /* set by ctui_wm_bluetooth_bus() */
  sd_bus *bus;
  char *owner; /* bluetoothd's unique name */
  sd_bus_slot *slots[3];
};

void ctui_wm_bluetooth_init(CTUI_WM_BLUETOOTH *bluetooth);
/* drops the matches (if any) and all state, silently */
void ctui_wm_bluetooth_free(CTUI_WM_BLUETOOTH *bluetooth);

/* the store's objects by path, created empty if missing */
CTUI_WM_BT_ADAPTER *ctui_wm_bluetooth_adapter(CTUI_WM_BLUETOOTH *bluetooth,
                                              const char *path);
CTUI_WM_BT_DEVICE *ctui_wm_bluetooth_device(CTUI_WM_BLUETOOTH *bluetooth,
                                            const char *path);

/* the adapter shown and switched: the first by path; NULL if none */
const CTUI_WM_BT_ADAPTER *
ctui_wm_bluetooth_main(const CTUI_WM_BLUETOOTH *bluetooth);

/* the state as one JSON object for the hub:
 * {"bluetooth":{"loaded","adapter":{"name","powered","blocked",
 *  "discovering"}|null,"devices":[{"address","name","kind","state",
 *  "battery"}]}}
 * Devices: the main adapter's paired ones, plus unpaired ones with a real
 * name while discovering; connected first, then paired, then unpaired by
 * signal. kind: "audio", "mouse", "keyboard", "phone", "gaming",
 * "computer", ... (from bluez's icon), "" if unknown; state: "connected",
 * "connecting", "paired", "new"; battery -1 when not known. */
void ctui_wm_bluetooth_json(const CTUI_WM_BLUETOOTH *bluetooth, CTUI_BUF *out);

/* follows bluez on bus. 0 on success. */
int ctui_wm_bluetooth_bus(CTUI_WM_BLUETOOTH *bluetooth, sd_bus *bus);

/* ms until ctui_wm_bluetooth_tick() has something to do (-1: nothing) */
long ctui_wm_bluetooth_next_ms(const CTUI_WM_BLUETOOTH *bluetooth, long now_ms);
/* stops a scan that's run its time */
void ctui_wm_bluetooth_tick(CTUI_WM_BLUETOOTH *bluetooth, long now_ms);

/* the user asked: "power" (value 0/1), "scan" (value 1 starts one for
 * CTUI_WM_BT_SCAN_MS, 0 stops it), "connect", "disconnect", "pair" or
 * "remove" the device with that address (pair also trusts and connects;
 * remove unpairs and forgets it). Async; -1 if
 * there's nothing to do it to or no bus. */
int ctui_wm_bluetooth_command(CTUI_WM_BLUETOOTH *bluetooth, const char *action,
                              const char *address, int value, long now_ms);

#endif
