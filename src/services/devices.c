/* strdup() is POSIX, qsort_r() GNU / POSIX 2024 */
#define _GNU_SOURCE

#include "services/devices.h"

#include "json/json.h"

#include "ctui.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CTUI_WM_UD_NAME "org.freedesktop.UDisks2"
#define CTUI_WM_UD_PATH "/org/freedesktop/UDisks2"
#define CTUI_WM_UD_DRIVE CTUI_WM_UD_NAME ".Drive"
#define CTUI_WM_UD_BLOCK CTUI_WM_UD_NAME ".Block"
#define CTUI_WM_UD_FS CTUI_WM_UD_NAME ".Filesystem"

/* --- the store --- */

void ctui_wm_devices_init(CTUI_WM_DEVICES *devices) {
  *devices = (CTUI_WM_DEVICES){0};
}

static void changed(CTUI_WM_DEVICES *devices) {
  if (devices->changed) {
    devices->changed(devices, devices->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static const char *str(const char *text) { return text ? text : ""; }

static void drive_free(CTUI_WM_DEV_DRIVE *drive) {
  free(drive->path);
  free(drive->bus);
}

static void volume_free(CTUI_WM_DEV_VOLUME *volume) {
  free(volume->path);
  free(volume->drive);
  free(volume->device);
  free(volume->label);
  free(volume->hint_name);
  free(volume->usage);
  free(volume->mount);
  free(volume->error);
}

CTUI_WM_DEV_DRIVE *ctui_wm_devices_drive(CTUI_WM_DEVICES *devices,
                                         const char *path) {
  for (int i = 0; i < devices->drive_count; i++) {
    if (strcmp(devices->drives[i].path, path) == 0) {
      return &devices->drives[i];
    }
  }

  devices->drives =
      realloc(devices->drives,
              (size_t)(devices->drive_count + 1) * sizeof *devices->drives);
  CTUI_WM_DEV_DRIVE *drive = &devices->drives[devices->drive_count++];

  *drive = (CTUI_WM_DEV_DRIVE){.path = strdup(path)};
  return drive;
}

CTUI_WM_DEV_VOLUME *ctui_wm_devices_volume(CTUI_WM_DEVICES *devices,
                                           const char *path) {
  for (int i = 0; i < devices->volume_count; i++) {
    if (strcmp(devices->volumes[i].path, path) == 0) {
      return &devices->volumes[i];
    }
  }

  devices->volumes =
      realloc(devices->volumes,
              (size_t)(devices->volume_count + 1) * sizeof *devices->volumes);
  CTUI_WM_DEV_VOLUME *volume = &devices->volumes[devices->volume_count++];

  *volume =
      (CTUI_WM_DEV_VOLUME){.path = strdup(path), .fresh = devices->loaded};
  return volume;
}

static CTUI_WM_DEV_DRIVE *find_drive(const CTUI_WM_DEVICES *devices,
                                     const char *path) {
  for (int i = 0; path && i < devices->drive_count; i++) {
    if (strcmp(devices->drives[i].path, path) == 0) {
      return &devices->drives[i];
    }
  }

  return NULL;
}

static CTUI_WM_DEV_VOLUME *find_volume(const CTUI_WM_DEVICES *devices,
                                       const char *path) {
  for (int i = 0; path && i < devices->volume_count; i++) {
    if (strcmp(devices->volumes[i].path, path) == 0) {
      return &devices->volumes[i];
    }
  }

  return NULL;
}

static void clear(CTUI_WM_DEVICES *devices) {
  for (int i = 0; i < devices->drive_count; i++) {
    drive_free(&devices->drives[i]);
  }

  for (int i = 0; i < devices->volume_count; i++) {
    volume_free(&devices->volumes[i]);
  }

  free(devices->drives);
  free(devices->volumes);
  devices->drives = NULL;
  devices->volumes = NULL;
  devices->drive_count = devices->volume_count = 0;
  devices->loaded = 0;
}

static int removable(const CTUI_WM_DEV_DRIVE *drive) {
  return drive && (drive->removable || strcmp(str(drive->bus), "usb") == 0 ||
                   strcmp(str(drive->bus), "sdio") == 0 ||
                   strcmp(str(drive->bus), "ieee1394") == 0);
}

/* mounted by the user (udisks, the automounter), not by fstab/the system */
static int user_mount(const char *mount) {
  return !mount || strncmp(mount, "/run/media/", 11) == 0 ||
         strncmp(mount, "/media/", 7) == 0;
}

int ctui_wm_devices_shown(const CTUI_WM_DEVICES *devices,
                          const CTUI_WM_DEV_VOLUME *volume) {
  if (!volume->filesystem || volume->ignore ||
      strcmp(str(volume->usage), "filesystem") != 0 ||
      !user_mount(volume->mount)) {
    return 0;
  }

  const CTUI_WM_DEV_DRIVE *dev_drive = find_drive(devices, volume->drive);
  return removable(dev_drive) || (devices->show_all && dev_drive);
}

void ctui_wm_devices_size(uint64_t bytes, char *out, size_t cap) {
  static const char *units[] = {"B", "kB", "MB", "GB", "TB", "PB"};
  double shown = (double)bytes;
  int unit = 0;

  /* by what's printed: 999.7 GB is "1.0 TB", not "1000 GB" */
  while (shown >= 999.5 && unit < 5) {
    shown /= 1000;
    unit++;
  }

  if (unit == 0 || shown >= 9.95) {
    snprintf(out, cap, "%.0f %s", shown, units[unit]);
  }

  else {
    snprintf(out, cap, "%.1f %s", shown, units[unit]);
  }
}

/* --- the JSON --- */

static const char *state_of(const CTUI_WM_DEV_VOLUME *volume) {
  return volume->busy ? volume->busy : volume->mount ? "mounted" : "unmounted";
}

/* the label, else udisks' name hint, else "<size> volume" in fallback */
static const char *volume_name(const CTUI_WM_DEV_VOLUME *volume, char *fallback,
                               size_t cap) {
  if (volume->label && volume->label[0]) {
    return volume->label;
  }

  if (volume->hint_name && volume->hint_name[0]) {
    return volume->hint_name;
  }

  char size[32];
  ctui_wm_devices_size(volume->size, size, sizeof size);
  snprintf(fallback, cap, "%s volume", size);

  return fallback;
}

/* qsort_r's: ctx the devices the volumes are of */
static int volume_cmp(const void *pa, const void *pb, void *ctx) {
  const CTUI_WM_DEVICES *devices = ctx;
  const CTUI_WM_DEV_VOLUME *a = *(CTUI_WM_DEV_VOLUME *const *)pa;
  const CTUI_WM_DEV_VOLUME *b = *(CTUI_WM_DEV_VOLUME *const *)pb;
  int a_removable = removable(find_drive(devices, a->drive));
  int b_removable = removable(find_drive(devices, b->drive));

  if (a_removable != b_removable) {
    return b_removable - a_removable;
  }

  int order = strcmp(str(a->drive), str(b->drive));
  if (order) {
    return order;
  }

  order = strcmp(str(a->device), str(b->device));
  return order ? order : strcmp(a->path, b->path);
}

void ctui_wm_devices_json(const CTUI_WM_DEVICES *devices, CTUI_BUF *out) {
  ctui_buf_printf(out, "{\"devices\":{\"loaded\":%s,\"volumes\":[",
                  devices->loaded ? "true" : "false");
  const CTUI_WM_DEV_VOLUME *order[devices->volume_count + 1];
  int count = 0;

  for (int i = 0; i < devices->volume_count; i++) {
    if (ctui_wm_devices_shown(devices, &devices->volumes[i])) {
      order[count++] = &devices->volumes[i];
    }
  }

  qsort_r(order, (size_t)count, sizeof *order, volume_cmp, (void *)devices);
  for (int i = 0; i < count; i++) {
    const CTUI_WM_DEV_VOLUME *volume = order[i];
    const CTUI_WM_DEV_DRIVE *dev_drive = find_drive(devices, volume->drive);
    char size[32];
    char fallback[48];
    ctui_wm_devices_size(volume->size, size, sizeof size);
    const char *name = volume_name(volume, fallback, sizeof fallback);

    ctui_buf_add(out, i ? ",{\"id\":" : "{\"id\":", i ? 7 : 6);
    ctui_json_quote(out, volume->path);
    ctui_buf_add(out, ",\"name\":", 8);
    ctui_json_quote(out, name);
    ctui_buf_add(out, ",\"size\":", 8);
    ctui_json_quote(out, size);
    ctui_buf_add(out, ",\"device\":", 10);
    ctui_json_quote(out, str(volume->device));
    ctui_buf_add(out, ",\"mount\":", 9);
    ctui_json_quote(out, str(volume->mount));
    ctui_buf_printf(out,
                    ",\"removable\":%s,\"optical\":%s,\"state\":\"%s\","
                    "\"error\":",
                    removable(dev_drive) ? "true" : "false",
                    dev_drive && dev_drive->optical ? "true" : "false",
                    state_of(volume));
    ctui_json_quote(out, str(volume->error));
    ctui_buf_add(out, "}", 1);
  }

  ctui_buf_add(out, "]}}", 3);
}

/* --- plug-in notes --- */

int ctui_wm_devices_take_plugged(CTUI_WM_DEVICES *devices, const char **drives,
                                 int cap) {
  int count = 0;
  for (int i = 0; i < devices->volume_count; i++) {
    CTUI_WM_DEV_VOLUME *volume = &devices->volumes[i];
    if (!volume->fresh || !ctui_wm_devices_shown(devices, volume)) {
      continue;
    }

    volume->fresh = 0;
    int seen = 0;

    for (int k = 0; k < count; k++) {
      seen |= strcmp(drives[k], volume->drive) == 0;
    }

    if (!seen && count < cap) {
      drives[count++] = volume->drive;
    }
  }

  return count;
}

int ctui_wm_devices_note(const CTUI_WM_DEVICES *devices, const char *drive,
                         CTUI_WM_DEV_NOTE *out) {
  *out = (CTUI_WM_DEV_NOTE){0};
  const CTUI_WM_DEV_VOLUME *order[devices->volume_count + 1];
  int count = 0;

  for (int i = 0; i < devices->volume_count; i++) {
    const CTUI_WM_DEV_VOLUME *volume = &devices->volumes[i];
    if (strcmp(str(volume->drive), drive) == 0 &&
        ctui_wm_devices_shown(devices, volume)) {
      order[count++] = volume;
    }
  }

  if (!count) {
    return -1;
  }

  qsort_r(order, (size_t)count, sizeof *order, volume_cmp, (void *)devices);
  size_t slen = 0;
  size_t blen = 0;

  for (int i = 0; i < count; i++) {
    char size[32];
    char fallback[48];
    ctui_wm_devices_size(order[i]->size, size, sizeof size);
    const char *name = volume_name(order[i], fallback, sizeof fallback);

    if (slen < sizeof out->summary) {
      slen += (size_t)snprintf(out->summary + slen, sizeof out->summary - slen,
                               "%s%s", i ? ", " : "", name);
    }

    if (blen < sizeof out->body) {
      blen += (size_t)snprintf(out->body + blen, sizeof out->body - blen,
                               "%s%s  %s", i ? "\n" : "", name, size);
    }

    if (i < CTUI_WM_DEV_NOTE_OPENS) {
      int action_at = out->action_count++;
      snprintf(out->keys[action_at], sizeof out->keys[action_at], "open:%s",
               order[i]->path);

      if (count == 1) {
        snprintf(out->labels[action_at], sizeof out->labels[action_at], "Open");
      }

      else {
        snprintf(out->labels[action_at], sizeof out->labels[action_at],
                 "Open %s", name);
      }
    }
  }

  int action_at = out->action_count++;
  snprintf(out->keys[action_at], sizeof out->keys[action_at], "remove:%s",
           order[0]->path);
  snprintf(out->labels[action_at], sizeof out->labels[action_at],
           "Safely remove");

  return 0;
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

/* an "ay" holding a C string (udisks' paths): *field = it, NULL if empty */
static int read_bytestring(sd_bus_message *msg, const char *type,
                           char **field) {
  if (strcmp(type, "ay") != 0) {
    return 0;
  }

  const void *ptr;
  size_t len;
  int rc = sd_bus_message_enter_container(msg, 'v', "ay");

  if (rc >= 0) {
    rc = sd_bus_message_read_array(msg, 'y', &ptr, &len);
  }

  if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
    return rc;
  }

  free(*field);
  *field = NULL;

  while (len > 0 && ((const char *)ptr)[len - 1] == '\0') {
    len--;
  }

  if (len > 0) {
    *field = strndup(ptr, len);
  }

  return 1;
}

/* MountPoints (aay): the first one, NULL if none */
static int read_mounts(sd_bus_message *msg, const char *type, char **field) {
  if (strcmp(type, "aay") != 0) {
    return 0;
  }

  char *first = NULL;
  int rc = sd_bus_message_enter_container(msg, 'v', "aay");

  if (rc >= 0) {
    rc = sd_bus_message_enter_container(msg, 'a', "ay");
  }

  while (rc >= 0) {
    const void *ptr;
    size_t len;
    rc = sd_bus_message_read_array(msg, 'y', &ptr, &len);

    if (rc <= 0) {
      break;
    }

    while (len > 0 && ((const char *)ptr)[len - 1] == '\0') {
      len--;
    }

    if (!first && len > 0) {
      first = strndup(ptr, len);
    }
  }

  if (rc >= 0 && (rc = sd_bus_message_exit_container(msg)) >= 0) {
    rc = sd_bus_message_exit_container(msg);
  }

  if (rc < 0) {
    free(first);
    return rc;
  }

  free(*field);
  *field = first;
  return 1;
}

typedef enum { KIND_DRIVE, KIND_BLOCK, KIND_FS } KIND;

/* one property: 1 read, 0 not ours (the caller skips it), < 0 malformed */
static int read_prop(KIND kind, void *obj, const char *key, const char *type,
                     sd_bus_message *msg) {
  if (kind == KIND_DRIVE) {
    CTUI_WM_DEV_DRIVE *dev_drive = obj;
    if (strcmp(key, "ConnectionBus") == 0) {
      return read_string(msg, type, &dev_drive->bus);
    }

    if (strcmp(key, "Removable") == 0 || strcmp(key, "MediaRemovable") == 0) {
      /* either says so (both arrive, in any order) */
      int bool_value;
      int rc = read_typed(msg, type, "b", &bool_value);

      if (rc > 0) {
        int other = key[0] == 'R' ? 2 : 1;
        dev_drive->removable = (dev_drive->removable & other) |
                               (bool_value ? (key[0] == 'R' ? 1 : 2) : 0);
      }

      return rc;
    }

    if (strcmp(key, "Ejectable") == 0) {
      return read_typed(msg, type, "b", &dev_drive->ejectable);
    }

    if (strcmp(key, "CanPowerOff") == 0) {
      return read_typed(msg, type, "b", &dev_drive->can_power_off);
    }

    if (strcmp(key, "Optical") == 0) {
      return read_typed(msg, type, "b", &dev_drive->optical);
    }

    return 0;
  }

  CTUI_WM_DEV_VOLUME *volume = obj;
  if (kind == KIND_FS) {
    if (strcmp(key, "MountPoints") != 0) {
      return 0;
    }

    int was = volume->mount != NULL;
    int result = read_mounts(msg, type, &volume->mount);

    if (result > 0 && was != (volume->mount != NULL)) {
      free(volume->error);
      volume->error = NULL;
    }

    return result;
  }

  if (strcmp(key, "Drive") == 0) {
    return read_string(msg, type, &volume->drive);
  }

  if (strcmp(key, "PreferredDevice") == 0) {
    return read_bytestring(msg, type, &volume->device);
  }

  if (strcmp(key, "IdLabel") == 0) {
    return read_string(msg, type, &volume->label);
  }

  if (strcmp(key, "HintName") == 0) {
    return read_string(msg, type, &volume->hint_name);
  }

  if (strcmp(key, "IdUsage") == 0) {
    return read_string(msg, type, &volume->usage);
  }

  if (strcmp(key, "HintIgnore") == 0) {
    return read_typed(msg, type, "b", &volume->ignore);
  }

  if (strcmp(key, "Size") == 0) {
    return read_typed(msg, type, "t", &volume->size);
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
static int read_iface(CTUI_WM_DEVICES *devices, const char *path,
                      const char *iface, int added, sd_bus_message *msg) {
  KIND kind;
  void *obj;

  if (strcmp(iface, CTUI_WM_UD_DRIVE) == 0) {
    kind = KIND_DRIVE;
    obj = added ? ctui_wm_devices_drive(devices, path)
                : find_drive(devices, path);
  }

  else if (strcmp(iface, CTUI_WM_UD_BLOCK) == 0 ||
           strcmp(iface, CTUI_WM_UD_FS) == 0) {
    kind = strcmp(iface, CTUI_WM_UD_FS) == 0 ? KIND_FS : KIND_BLOCK;
    CTUI_WM_DEV_VOLUME *volume = added ? ctui_wm_devices_volume(devices, path)
                                       : find_volume(devices, path);

    if (volume && added && kind == KIND_FS) {
      volume->filesystem = 1;
    }

    obj = volume;
  }

  else {
    obj = NULL;
  }

  if (!obj) {
    sd_bus_message_skip(msg, "a{sv}");
    return 0;
  }

  if (read_props(kind, obj, msg) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:DEVICES] - malformed %s on %s\n", iface, path);
  }

  return 1;
}

static int read_ifaces(CTUI_WM_DEVICES *devices, const char *path,
                       sd_bus_message *msg) {
  int any = 0;
  int rc = sd_bus_message_enter_container(msg, 'a', "{sa{sv}}");

  while (rc >= 0 &&
         (rc = sd_bus_message_enter_container(msg, 'e', "sa{sv}")) > 0) {
    const char *iface;
    if ((rc = sd_bus_message_read(msg, "s", &iface)) < 0) {
      break;
    }

    any |= read_iface(devices, path, iface, 1, msg);
    rc = sd_bus_message_exit_container(msg);
  }

  if (rc >= 0) {
    sd_bus_message_exit_container(msg);
  }

  return any;
}

/* --- the bus side --- */

/* a "remove": the unmounts still out, then the drive's power-off/eject */
typedef struct {
  char *drive;
  int pending, failed;
} JOB;

/* an async call's context: dropped if the store has been freed/re-joined
 * since. what: the volume's path (the drive's for a power-off/eject) */
typedef struct {
  CTUI_WM_DEVICES *dv;
  unsigned generation;
  JOB *job; /* part of a "remove", or NULL */
  char what[];
} CALL;

/* bumped when the calls in flight go stale (the service gone, the state
 * freed); process-wide on purpose: the async calls are floating and point
 * at the state, which a reload frees and inits again in place -- a count
 * kept in it would start over and match a late reply from before */
static unsigned g_generation;

static CALL *call_new(CTUI_WM_DEVICES *devices, const char *what) {
  size_t len = strlen(what);
  CALL *call = malloc(sizeof(*call) + len + 1);

  call->dv = devices;
  call->generation = g_generation;
  call->job = NULL;
  memcpy(call->what, what, len + 1);

  return call;
}

static int call_live(const CALL *call) {
  return call->dv->bus && call->generation == g_generation;
}

static int from_udisks(const CTUI_WM_DEVICES *devices, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return devices->owner && sender && strcmp(sender, devices->owner) == 0;
}

static int objects_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_DEVICES *devices = call->dv;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (call_live(call) && bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:DEVICES] - can't list udisks' objects: %s\n",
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

      read_ifaces(devices, path, msg);
      rc = sd_bus_message_exit_container(msg);
    }

    devices->loaded = 1;
    ctui_logf(E_INF,
              "[CTUI_WM:DEVICES] - udisks: %d drives, %d block devices @ "
              "tick %d\n",
              devices->drive_count, devices->volume_count, ctui_tick_advance());
    changed(devices);
  }

  free(call);
  return 0;
}

static void udisks_appeared(CTUI_WM_DEVICES *devices, const char *owner) {
  clear(devices);
  set_str(&devices->owner, owner);
  g_generation++;
  CALL *call = call_new(devices, "");

  if (sd_bus_call_method_async(devices->bus, NULL, owner, CTUI_WM_UD_PATH,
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
    /* udisksd is bus-activated: a call to its name starts it, and
     * NameOwnerChanged follows */
    ctui_logf(E_INF, "[CTUI_WM:DEVICES] - no udisksd yet (%s), starting it\n",
              bus_err->message);
    sd_bus_call_method_async(call->dv->bus, NULL, CTUI_WM_UD_NAME,
                             CTUI_WM_UD_PATH, "org.freedesktop.DBus.Peer",
                             "Ping", NULL, NULL, "");
    changed(call->dv);
  }

  else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    udisks_appeared(call->dv, owner);
  }

  free(call);
  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_DEVICES *devices = userdata;
  const char *name;
  const char *old;
  const char *owner;

  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strcmp(name, CTUI_WM_UD_NAME) != 0) {
    return 0;
  }

  ctui_logf(E_INF, "[CTUI_WM:DEVICES] - udisksd %s @ tick %d\n",
            owner[0] ? "is there" : "gone", ctui_tick_advance());
  if (owner[0]) {
    udisks_appeared(devices, owner);
  }

  else {
    clear(devices);
    free(devices->owner);
    devices->owner = NULL;
    changed(devices);
  }

  return 0;
}

static void remove_iface(CTUI_WM_DEVICES *devices, const char *path,
                         const char *iface) {
  if (strcmp(iface, CTUI_WM_UD_BLOCK) == 0) {
    CTUI_WM_DEV_VOLUME *volume = find_volume(devices, path);
    if (volume) {
      volume_free(volume);
      int i = (int)(volume - devices->volumes);

      memmove(volume, volume + 1,
              (size_t)(devices->volume_count - i - 1) * sizeof *volume);
      devices->volume_count--;
    }
  }

  else if (strcmp(iface, CTUI_WM_UD_FS) == 0) {
    CTUI_WM_DEV_VOLUME *dev_volume = find_volume(devices, path);
    if (dev_volume) {
      dev_volume->filesystem = 0;
      free(dev_volume->mount);
      dev_volume->mount = NULL;
    }
  }

  else if (strcmp(iface, CTUI_WM_UD_DRIVE) == 0) {
    CTUI_WM_DEV_DRIVE *drive = find_drive(devices, path);
    if (drive) {
      drive_free(drive);
      int i = (int)(drive - devices->drives);

      memmove(drive, drive + 1,
              (size_t)(devices->drive_count - i - 1) * sizeof *drive);
      devices->drive_count--;
    }
  }
}

/* InterfacesAdded/InterfacesRemoved */
static int on_objects(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_DEVICES *devices = userdata;
  const char *path;

  if (!devices->loaded || !from_udisks(devices, msg) ||
      sd_bus_message_read(msg, "o", &path) < 0) {
    return 0;
  }

  if (sd_bus_message_is_signal(msg, NULL, "InterfacesAdded")) {
    if (read_ifaces(devices, path, msg)) {
      changed(devices);
    }

    return 0;
  }

  if (!sd_bus_message_is_signal(msg, NULL, "InterfacesRemoved") ||
      sd_bus_message_enter_container(msg, 'a', "s") < 0) {
    return 0;
  }

  const char *iface;
  while (sd_bus_message_read(msg, "s", &iface) > 0) {
    remove_iface(devices, path, iface);
  }

  changed(devices);
  return 0;
}

static int on_props_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_DEVICES *devices = userdata;
  const char *path = sd_bus_message_get_path(msg);
  const char *iface;

  if (!devices->loaded || !path || !from_udisks(devices, msg) ||
      sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }

  if (read_iface(devices, path, iface, 0, msg)) {
    changed(devices);
  }

  return 0;
}

int ctui_wm_devices_bus(CTUI_WM_DEVICES *devices, sd_bus *bus) {
  devices->bus = bus;
  g_generation++;
  int rc = sd_bus_add_match(bus, &devices->slots[0],
                            "type='signal',sender='org.freedesktop.DBus',"
                            "interface='org.freedesktop.DBus',"
                            "member='NameOwnerChanged',"
                            "arg0='" CTUI_WM_UD_NAME "'",
                            on_owner_changed, devices);

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &devices->slots[1],
                          "type='signal',"
                          "interface='org.freedesktop.DBus.ObjectManager',"
                          "path='" CTUI_WM_UD_PATH "'",
                          on_objects, devices);
  }

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &devices->slots[2],
                          "type='signal',"
                          "interface='org.freedesktop.DBus.Properties',"
                          "member='PropertiesChanged',"
                          "path_namespace='" CTUI_WM_UD_PATH "'",
                          on_props_changed, devices);
  }

  CALL *call = call_new(devices, "");
  if (rc >= 0) {
    rc = sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                                  "/org/freedesktop/DBus",
                                  "org.freedesktop.DBus", "GetNameOwner",
                                  owner_reply, call, "s", CTUI_WM_UD_NAME);
  }

  if (rc < 0) {
    free(call);
    ctui_logf(E_ERR, "[CTUI_WM:DEVICES] - can't join the bus: %s\n",
              strerror(-rc));
    ctui_wm_devices_free(devices);

    return -1;
  }

  return 0;
}

void ctui_wm_devices_free(CTUI_WM_DEVICES *devices) {
  for (int i = 0; i < 3; i++) {
    devices->slots[i] = sd_bus_slot_unref(devices->slots[i]);
  }

  clear(devices);
  free(devices->owner);
  *devices = (CTUI_WM_DEVICES){0};
  g_generation++;
}

/* --- commands --- */

const char *ctui_wm_devices_mount_of(const CTUI_WM_DEVICES *devices,
                                     const char *id) {
  const CTUI_WM_DEV_VOLUME *volume = find_volume(devices, id);
  return volume ? volume->mount : NULL;
}

/* udisks' error -> a few words for the widget */
static const char *short_error(const sd_bus_error *err) {
  const char *name = str(err->name);
  if (strstr(name, "NotAuthorizedDismissed") || strstr(name, "Cancelled")) {
    return "cancelled";
  }

  if (strstr(name, "NotAuthorized")) {
    return "not allowed";
  }

  if (strstr(name, "DeviceBusy")) {
    return "in use";
  }

  return "failed";
}

/* every volume on the drive: busy (NULL = idle again) */
static void drive_busy(CTUI_WM_DEVICES *devices, const char *drive,
                       const char *busy) {
  for (int i = 0; i < devices->volume_count; i++) {
    if (strcmp(str(devices->volumes[i].drive), drive) == 0) {
      devices->volumes[i].busy = busy;
    }
  }
}

/* a mount of ours on drive still on its way */
static int mounting(const CTUI_WM_DEVICES *devices, const char *drive) {
  for (int i = 0; i < devices->volume_count; i++) {
    const CTUI_WM_DEV_VOLUME *volume = &devices->volumes[i];
    if (strcmp(str(volume->drive), drive) == 0 && volume->busy &&
        strcmp(volume->busy, "mounting") == 0) {
      return 1;
    }
  }

  return 0;
}

static int command_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err);
static int remove_drive(CTUI_WM_DEVICES *devices, CTUI_WM_DEV_VOLUME *volume);

/* calls member on path with `call` (owned) as the reply's context, with an
 * empty options a{sv} */
static int send_call(CTUI_WM_DEVICES *devices, CALL *call, const char *path,
                     const char *iface, const char *member) {
  sd_bus_message *msg = NULL;
  int rc = sd_bus_message_new_method_call(devices->bus, &msg, devices->owner,
                                          path, iface, member);

  if (rc >= 0) {
    /* polkit may ask (mounting a fixed disk does) */
    sd_bus_message_set_allow_interactive_authorization(msg, 1);
    rc = sd_bus_message_append(msg, "a{sv}", 0);
  }

  if (rc >= 0) {
    /* an unmount flushes what's still unwritten: a slow stick takes a
     * while */
    rc = sd_bus_call_async(devices->bus, NULL, msg, command_reply, call,
                           120 * 1000000ULL);
  }

  sd_bus_message_unref(msg);
  if (rc < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:DEVICES] - can't send %s: %s\n", member,
              strerror(-rc));
    free(call);
  }

  return rc < 0 ? -1 : 0;
}

/* the last step of a "remove": power the drive off, or eject it */
static void drive_off(CTUI_WM_DEVICES *devices, const char *drive) {
  CTUI_WM_DEV_DRIVE *dev_drive = find_drive(devices, drive);
  if (!dev_drive || (!dev_drive->can_power_off && !dev_drive->ejectable)) {
    /* nothing more to do: the filesystems are unmounted */
    drive_busy(devices, drive, NULL);
    changed(devices);
    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:DEVICES] - %s %s @ tick %d\n",
            dev_drive->can_power_off ? "PowerOff" : "Eject", drive,
            ctui_tick_advance());
  send_call(devices, call_new(devices, drive), drive, CTUI_WM_UD_DRIVE,
            dev_drive->can_power_off ? "PowerOff" : "Eject");
}

static void job_done(CTUI_WM_DEVICES *devices, JOB *job) {
  if (!job->failed) {
    drive_off(devices, job->drive);
  }

  else {
    drive_busy(devices, job->drive, NULL);
    changed(devices);
  }

  free(job->drive);
  free(job);
}

static int command_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_DEVICES *devices = call->dv;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  int live = call_live(call);
  CTUI_WM_DEV_VOLUME *volume = live ? find_volume(devices, call->what) : NULL;

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:DEVICES] - %s refused: %s\n", call->what,
              bus_err->message);
  }

  if (call->job) {
    call->job->failed |= bus_err != NULL;
    if (volume && bus_err) {
      set_str(&volume->error, short_error(bus_err));
    }

    if (--call->job->pending == 0) {
      if (live) {
        job_done(devices, call->job);
      }

      else {
        free(call->job->drive);
        free(call->job);
      }
    }
  }

  else if (live && find_drive(devices, call->what)) {
    /* the power-off/eject: on success the volumes go away by themselves */
    drive_busy(devices, call->what, NULL);
    for (int i = 0; bus_err && i < devices->volume_count; i++) {
      if (strcmp(str(devices->volumes[i].drive), call->what) == 0) {
        set_str(&devices->volumes[i].error, short_error(bus_err));
      }
    }

    changed(devices);
  }

  else if (volume) {
    volume->busy = NULL;
    if (bus_err) {
      set_str(&volume->error, short_error(bus_err));
    }

    CTUI_WM_DEV_DRIVE *dev_drive = find_drive(devices, str(volume->drive));
    if (dev_drive && dev_drive->remove_wanted &&
        !mounting(devices, dev_drive->path)) {
      remove_drive(devices, volume); /* the remove that waited for this mount */
    }

    changed(devices);
  }

  free(call);
  return 0;
}

/* unmounts everything on `volume`'s drive, then powers it off/ejects it. A
 * mount still on its way (automount right after a plug-in) is waited
 * for: unmounted now it would be skipped, mounted a moment later, and
 * the power-off refused */
static int remove_drive(CTUI_WM_DEVICES *devices, CTUI_WM_DEV_VOLUME *volume) {
  const char *drive = str(volume->drive);
  CTUI_WM_DEV_DRIVE *dev_drive = find_drive(devices, drive);

  if (!dev_drive) {
    return -1;
  }

  if (mounting(devices, drive)) {
    dev_drive->remove_wanted = 1;
    for (int i = 0; i < devices->volume_count; i++) {
      CTUI_WM_DEV_VOLUME *dev_volume = &devices->volumes[i];
      if (strcmp(str(dev_volume->drive), drive) == 0 && !dev_volume->busy) {
        dev_volume->busy = "removing"; /* the mounting one says so after */
      }
    }

    changed(devices);
    ctui_logf(E_INF,
              "[CTUI_WM:DEVICES] - remove %s: after its mounts @ tick %d\n",
              drive, ctui_tick_advance());
    return 0;
  }

  dev_drive->remove_wanted = 0;
  JOB *job = calloc(1, sizeof *job);

  job->drive = strdup(drive);
  drive_busy(devices, drive, "removing");

  for (int i = 0; i < devices->volume_count; i++) {
    CTUI_WM_DEV_VOLUME *candidate = &devices->volumes[i];
    free(candidate->error);
    candidate->error = NULL;

    if (strcmp(str(candidate->drive), drive) != 0 || !candidate->mount) {
      continue;
    }

    CALL *call = call_new(devices, candidate->path);
    call->job = job;
    job->pending++;

    if (send_call(devices, call, candidate->path, CTUI_WM_UD_FS, "Unmount") <
        0) {
      job->pending--;
      job->failed = 1;
    }
  }

  changed(devices);
  if (job->pending == 0) {
    job_done(devices, job);
  }

  return 0;
}

int ctui_wm_devices_command(CTUI_WM_DEVICES *devices, const char *action,
                            const char *id) {
  if (!devices->bus || !devices->owner || !devices->loaded) {
    return -1;
  }

  CTUI_WM_DEV_VOLUME *volume = find_volume(devices, id);
  int remove = strcmp(action, "remove") == 0;

  /* busy: one thing at a time, but a remove may wait for a mount */
  if (!volume || !ctui_wm_devices_shown(devices, volume) ||
      (volume->busy && !(remove && strcmp(volume->busy, "mounting") == 0))) {
    return -1;
  }

  ctui_logf(E_INF, "[CTUI_WM:DEVICES] - %s %s @ tick %d\n", action,
            volume->path, ctui_tick_advance());
  if (remove) {
    return remove_drive(devices, volume);
  }

  int mount = strcmp(action, "mount") == 0;
  if ((!mount && strcmp(action, "unmount") != 0) ||
      mount == (volume->mount != NULL)) {
    return -1;
  }

  free(volume->error);
  volume->error = NULL;
  volume->busy = mount ? "mounting" : "unmounting";
  changed(devices);

  return send_call(devices, call_new(devices, volume->path), volume->path,
                   CTUI_WM_UD_FS, mount ? "Mount" : "Unmount");
}
