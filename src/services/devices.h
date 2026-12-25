#ifndef CTUI_WM_DEVICES_H
#define CTUI_WM_DEVICES_H

#include "base/bus.h"
#include "json/buf.h"

#include <stdint.h>

/* Disks and devices (Plasma's device notifier), followed by the supervisor
 * through UDisks2 on the system bus: the filesystems on removable drives
 * (USB sticks, SD cards, discs), mounted or not. Zones get them as JSON
 * from the hub (one client for every "devices" widget) and send
 * mount/unmount/remove/open back.
 *
 * UDisks2 exports an ObjectManager at /org/freedesktop/UDisks2:
 * GetManagedObjects once (and after udisksd restarts), then
 * InterfacesAdded/InterfacesRemoved and every object's PropertiesChanged.
 * Mounting on plug-in isn't done here: kded6's device automounter does it
 * (without plasmashell too). "remove" is Plasma's "safely remove":
 * unmount every filesystem on the drive, then power it off (or eject it).
 * Encrypted (LUKS) volumes aren't handled.
 *
 * Like bluetooth.h, the store is plain data (the tests fill it directly);
 * ctui_wm_devices_bus() follows udisks on a bus. */

typedef struct {
  char *path;
  char *bus;     /* ConnectionBus: "usb", "sdio", "ieee1394", "" */
  int removable; /* Removable or MediaRemovable */
  int ejectable, can_power_off, optical;
  /* a "remove" asked for while a mount on it was still on its way: done
   * once the last such mount has answered */
  int remove_wanted;
} CTUI_WM_DEV_DRIVE;

typedef struct {
  char *path;
  char *drive;  /* the Drive's path, "/" for none */
  char *device; /* PreferredDevice: "/dev/sdc1" */
  char *label, *hint_name, *usage;
  uint64_t size;
  int ignore;     /* HintIgnore */
  int filesystem; /* has the Filesystem interface */
  char *mount;    /* the first mount point, NULL if not mounted */
  /* ours: NULL, "mounting", "unmounting" or "removing" while a call of
   * ours is in flight; the last refusal ("in use", ...) until the next
   * action or mount change */
  const char *busy;
  char *error;
  /* appeared after the initial load (plugged in) and not yet reported by
   * ctui_wm_devices_take_plugged() */
  int fresh;
} CTUI_WM_DEV_VOLUME;

typedef struct CTUI_WM_DEVICES CTUI_WM_DEVICES;
struct CTUI_WM_DEVICES {
  int loaded;   /* udisksd is there and GetManagedObjects has answered */
  int show_all; /* also filesystems on fixed drives (config "all") */
  CTUI_WM_DEV_DRIVE *drives;
  CTUI_WM_DEV_VOLUME *volumes;
  int drive_count, volume_count;
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_DEVICES *devices, void *userdata);
  void *userdata;
  /* set by ctui_wm_devices_bus() */
  sd_bus *bus;
  char *owner; /* udisksd's unique name */
  sd_bus_slot *slots[3];
};

void ctui_wm_devices_init(CTUI_WM_DEVICES *devices);
/* drops the matches (if any) and all state, silently */
void ctui_wm_devices_free(CTUI_WM_DEVICES *devices);

/* the store's objects by path, created empty if missing */
CTUI_WM_DEV_DRIVE *ctui_wm_devices_drive(CTUI_WM_DEVICES *devices,
                                         const char *path);
CTUI_WM_DEV_VOLUME *ctui_wm_devices_volume(CTUI_WM_DEVICES *devices,
                                           const char *path);

/* whether a volume is listed: a filesystem udisks doesn't hide, on a
 * removable drive (any drive with show_all), and not mounted by the system
 * (anywhere but under /run/media or /media) */
int ctui_wm_devices_shown(const CTUI_WM_DEVICES *devices,
                          const CTUI_WM_DEV_VOLUME *volume);

/* "32 GB": bytes in SI units, like Plasma */
void ctui_wm_devices_size(uint64_t bytes, char *out, size_t cap);

/* the state as one JSON object for the hub:
 * {"devices":{"loaded","volumes":[{"id","name","size","device","mount",
 *  "removable","optical","state","error"}]}}
 * Volumes: the shown ones, removable drives first, then by drive and
 * device. name: the label, else udisks' name hint, else "<size> volume";
 * mount: "" if not mounted; state: "mounted", "unmounted", "mounting",
 * "unmounting", "removing"; error: "" or a short reason. */
void ctui_wm_devices_json(const CTUI_WM_DEVICES *devices, CTUI_BUF *out);

/* the drives that got a shown volume plugged in (see "fresh") since the
 * last call, each once, into drives (paths into the store: valid until
 * the next change); returns how many. Volumes there at the initial load or
 * after udisksd restarts never count. */
int ctui_wm_devices_take_plugged(CTUI_WM_DEVICES *devices, const char **drives,
                                 int cap);

/* the plug-in notification for a drive: its shown volumes' names as the
 * summary, one "name  size" line each as the body, and actions (key,
 * label): "open:<id>" per volume (up to CTUI_WM_DEV_NOTE_OPENS; label
 * "Open", or "Open <name>" with several), then "remove:<id of the first>"
 * "Safely remove". */
#define CTUI_WM_DEV_NOTE_OPENS 3
typedef struct {
  char summary[160], body[320];
  char keys[CTUI_WM_DEV_NOTE_OPENS + 1][96];
  char labels[CTUI_WM_DEV_NOTE_OPENS + 1][96];
  int action_count;
} CTUI_WM_DEV_NOTE;
/* 0, or -1 if the drive has no shown volume (it's gone) */
int ctui_wm_devices_note(const CTUI_WM_DEVICES *devices, const char *drive,
                         CTUI_WM_DEV_NOTE *out);

/* follows udisks on bus. 0 on success. */
int ctui_wm_devices_bus(CTUI_WM_DEVICES *devices, sd_bus *bus);

/* the mount point of the volume with that id (path), NULL if none */
const char *ctui_wm_devices_mount_of(const CTUI_WM_DEVICES *devices,
                                     const char *id);

/* the user asked: "mount" or "unmount" the volume with that id, or
 * "remove" its drive (unmount everything on it, then power it off or
 * eject it). Async; -1 if there's nothing to do it to or no bus. */
int ctui_wm_devices_command(CTUI_WM_DEVICES *devices, const char *action,
                            const char *id);

#endif
