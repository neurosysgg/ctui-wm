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

void ctui_wm_devices_init(CTUI_WM_DEVICES *dv) { *dv = (CTUI_WM_DEVICES){0}; }

static void changed(CTUI_WM_DEVICES *dv) {
  if (dv->changed) {
    dv->changed(dv, dv->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static const char *str(const char *s) { return s ? s : ""; }

static void drive_free(CTUI_WM_DEV_DRIVE *d) {
  free(d->path);
  free(d->bus);
}

static void volume_free(CTUI_WM_DEV_VOLUME *v) {
  free(v->path);
  free(v->drive);
  free(v->device);
  free(v->label);
  free(v->hint_name);
  free(v->usage);
  free(v->mount);
  free(v->error);
}

CTUI_WM_DEV_DRIVE *ctui_wm_devices_drive(CTUI_WM_DEVICES *dv,
                                         const char *path) {
  for (int i = 0; i < dv->drive_count; i++) {
    if (strcmp(dv->drives[i].path, path) == 0) {
      return &dv->drives[i];
    }
  }
  dv->drives =
      realloc(dv->drives, (size_t)(dv->drive_count + 1) * sizeof *dv->drives);
  CTUI_WM_DEV_DRIVE *d = &dv->drives[dv->drive_count++];
  *d = (CTUI_WM_DEV_DRIVE){.path = strdup(path)};
  return d;
}

CTUI_WM_DEV_VOLUME *ctui_wm_devices_volume(CTUI_WM_DEVICES *dv,
                                           const char *path) {
  for (int i = 0; i < dv->volume_count; i++) {
    if (strcmp(dv->volumes[i].path, path) == 0) {
      return &dv->volumes[i];
    }
  }
  dv->volumes = realloc(dv->volumes,
                        (size_t)(dv->volume_count + 1) * sizeof *dv->volumes);
  CTUI_WM_DEV_VOLUME *v = &dv->volumes[dv->volume_count++];
  *v = (CTUI_WM_DEV_VOLUME){.path = strdup(path), .fresh = dv->loaded};
  return v;
}

static CTUI_WM_DEV_DRIVE *find_drive(const CTUI_WM_DEVICES *dv,
                                     const char *path) {
  for (int i = 0; path && i < dv->drive_count; i++) {
    if (strcmp(dv->drives[i].path, path) == 0) {
      return &dv->drives[i];
    }
  }
  return NULL;
}

static CTUI_WM_DEV_VOLUME *find_volume(const CTUI_WM_DEVICES *dv,
                                       const char *path) {
  for (int i = 0; path && i < dv->volume_count; i++) {
    if (strcmp(dv->volumes[i].path, path) == 0) {
      return &dv->volumes[i];
    }
  }
  return NULL;
}

static void clear(CTUI_WM_DEVICES *dv) {
  for (int i = 0; i < dv->drive_count; i++) {
    drive_free(&dv->drives[i]);
  }
  for (int i = 0; i < dv->volume_count; i++) {
    volume_free(&dv->volumes[i]);
  }
  free(dv->drives);
  free(dv->volumes);
  dv->drives = NULL;
  dv->volumes = NULL;
  dv->drive_count = dv->volume_count = 0;
  dv->loaded = 0;
}

static int removable(const CTUI_WM_DEV_DRIVE *d) {
  return d && (d->removable || strcmp(str(d->bus), "usb") == 0 ||
               strcmp(str(d->bus), "sdio") == 0 ||
               strcmp(str(d->bus), "ieee1394") == 0);
}

/* mounted by the user (udisks, the automounter), not by fstab/the system */
static int user_mount(const char *mount) {
  return !mount || strncmp(mount, "/run/media/", 11) == 0 ||
         strncmp(mount, "/media/", 7) == 0;
}

int ctui_wm_devices_shown(const CTUI_WM_DEVICES *dv,
                          const CTUI_WM_DEV_VOLUME *v) {
  if (!v->filesystem || v->ignore || strcmp(str(v->usage), "filesystem") != 0 ||
      !user_mount(v->mount)) {
    return 0;
  }
  const CTUI_WM_DEV_DRIVE *d = find_drive(dv, v->drive);
  return removable(d) || (dv->show_all && d);
}

void ctui_wm_devices_size(uint64_t bytes, char *out, size_t cap) {
  static const char *units[] = {"B", "kB", "MB", "GB", "TB", "PB"};
  double n = (double)bytes;
  int u = 0;
  /* by what's printed: 999.7 GB is "1.0 TB", not "1000 GB" */
  while (n >= 999.5 && u < 5) {
    n /= 1000;
    u++;
  }
  if (u == 0 || n >= 9.95) {
    snprintf(out, cap, "%.0f %s", n, units[u]);
  } else {
    snprintf(out, cap, "%.1f %s", n, units[u]);
  }
}

/* --- the JSON --- */

static const char *state_of(const CTUI_WM_DEV_VOLUME *v) {
  return v->busy ? v->busy : v->mount ? "mounted" : "unmounted";
}

/* the label, else udisks' name hint, else "<size> volume" in fallback */
static const char *volume_name(const CTUI_WM_DEV_VOLUME *v, char *fallback,
                               size_t cap) {
  if (v->label && v->label[0]) {
    return v->label;
  }
  if (v->hint_name && v->hint_name[0]) {
    return v->hint_name;
  }
  char size[32];
  ctui_wm_devices_size(v->size, size, sizeof size);
  snprintf(fallback, cap, "%s volume", size);
  return fallback;
}

/* qsort_r's: ctx the devices the volumes are of */
static int volume_cmp(const void *pa, const void *pb, void *ctx) {
  const CTUI_WM_DEVICES *dv = ctx;
  const CTUI_WM_DEV_VOLUME *a = *(CTUI_WM_DEV_VOLUME *const *)pa;
  const CTUI_WM_DEV_VOLUME *b = *(CTUI_WM_DEV_VOLUME *const *)pb;
  int ra = removable(find_drive(dv, a->drive));
  int rb = removable(find_drive(dv, b->drive));
  if (ra != rb) {
    return rb - ra;
  }
  int c = strcmp(str(a->drive), str(b->drive));
  if (c) {
    return c;
  }
  c = strcmp(str(a->device), str(b->device));
  return c ? c : strcmp(a->path, b->path);
}

void ctui_wm_devices_json(const CTUI_WM_DEVICES *dv, CTUI_BUF *out) {
  ctui_buf_printf(out, "{\"devices\":{\"loaded\":%s,\"volumes\":[",
                  dv->loaded ? "true" : "false");
  const CTUI_WM_DEV_VOLUME *order[dv->volume_count + 1];
  int n = 0;
  for (int i = 0; i < dv->volume_count; i++) {
    if (ctui_wm_devices_shown(dv, &dv->volumes[i])) {
      order[n++] = &dv->volumes[i];
    }
  }
  qsort_r(order, (size_t)n, sizeof *order, volume_cmp, (void *)dv);
  for (int i = 0; i < n; i++) {
    const CTUI_WM_DEV_VOLUME *v = order[i];
    const CTUI_WM_DEV_DRIVE *d = find_drive(dv, v->drive);
    char size[32], fallback[48];
    ctui_wm_devices_size(v->size, size, sizeof size);
    const char *name = volume_name(v, fallback, sizeof fallback);
    ctui_buf_add(out, i ? ",{\"id\":" : "{\"id\":", i ? 7 : 6);
    ctui_json_quote(out, v->path);
    ctui_buf_add(out, ",\"name\":", 8);
    ctui_json_quote(out, name);
    ctui_buf_add(out, ",\"size\":", 8);
    ctui_json_quote(out, size);
    ctui_buf_add(out, ",\"device\":", 10);
    ctui_json_quote(out, str(v->device));
    ctui_buf_add(out, ",\"mount\":", 9);
    ctui_json_quote(out, str(v->mount));
    ctui_buf_printf(out,
                    ",\"removable\":%s,\"optical\":%s,\"state\":\"%s\","
                    "\"error\":",
                    removable(d) ? "true" : "false",
                    d && d->optical ? "true" : "false", state_of(v));
    ctui_json_quote(out, str(v->error));
    ctui_buf_add(out, "}", 1);
  }
  ctui_buf_add(out, "]}}", 3);
}

/* --- plug-in notes --- */

int ctui_wm_devices_take_plugged(CTUI_WM_DEVICES *dv, const char **drives,
                                 int cap) {
  int n = 0;
  for (int i = 0; i < dv->volume_count; i++) {
    CTUI_WM_DEV_VOLUME *v = &dv->volumes[i];
    if (!v->fresh || !ctui_wm_devices_shown(dv, v)) {
      continue;
    }
    v->fresh = 0;
    int seen = 0;
    for (int k = 0; k < n; k++) {
      seen |= strcmp(drives[k], v->drive) == 0;
    }
    if (!seen && n < cap) {
      drives[n++] = v->drive;
    }
  }
  return n;
}

int ctui_wm_devices_note(const CTUI_WM_DEVICES *dv, const char *drive,
                         CTUI_WM_DEV_NOTE *out) {
  *out = (CTUI_WM_DEV_NOTE){0};
  const CTUI_WM_DEV_VOLUME *order[dv->volume_count + 1];
  int n = 0;
  for (int i = 0; i < dv->volume_count; i++) {
    const CTUI_WM_DEV_VOLUME *v = &dv->volumes[i];
    if (strcmp(str(v->drive), drive) == 0 && ctui_wm_devices_shown(dv, v)) {
      order[n++] = v;
    }
  }
  if (!n) {
    return -1;
  }
  qsort_r(order, (size_t)n, sizeof *order, volume_cmp, (void *)dv);
  size_t slen = 0, blen = 0;
  for (int i = 0; i < n; i++) {
    char size[32], fallback[48];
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
      int a = out->action_count++;
      snprintf(out->keys[a], sizeof out->keys[a], "open:%s", order[i]->path);
      if (n == 1) {
        snprintf(out->labels[a], sizeof out->labels[a], "Open");
      } else {
        snprintf(out->labels[a], sizeof out->labels[a], "Open %s", name);
      }
    }
  }
  int a = out->action_count++;
  snprintf(out->keys[a], sizeof out->keys[a], "remove:%s", order[0]->path);
  snprintf(out->labels[a], sizeof out->labels[a], "Safely remove");
  return 0;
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

/* an "ay" holding a C string (udisks' paths): *field = it, NULL if empty */
static int read_bytestring(sd_bus_message *msg, const char *type,
                           char **field) {
  if (strcmp(type, "ay") != 0) {
    return 0;
  }
  const void *p;
  size_t n;
  int r = sd_bus_message_enter_container(msg, 'v', "ay");
  if (r >= 0) {
    r = sd_bus_message_read_array(msg, 'y', &p, &n);
  }
  if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
    return r;
  }
  free(*field);
  *field = NULL;
  while (n > 0 && ((const char *)p)[n - 1] == '\0') {
    n--;
  }
  if (n > 0) {
    *field = strndup(p, n);
  }
  return 1;
}

/* MountPoints (aay): the first one, NULL if none */
static int read_mounts(sd_bus_message *msg, const char *type, char **field) {
  if (strcmp(type, "aay") != 0) {
    return 0;
  }
  char *first = NULL;
  int r = sd_bus_message_enter_container(msg, 'v', "aay");
  if (r >= 0) {
    r = sd_bus_message_enter_container(msg, 'a', "ay");
  }
  while (r >= 0) {
    const void *p;
    size_t n;
    r = sd_bus_message_read_array(msg, 'y', &p, &n);
    if (r <= 0) {
      break;
    }
    while (n > 0 && ((const char *)p)[n - 1] == '\0') {
      n--;
    }
    if (!first && n > 0) {
      first = strndup(p, n);
    }
  }
  if (r >= 0 && (r = sd_bus_message_exit_container(msg)) >= 0) {
    r = sd_bus_message_exit_container(msg);
  }
  if (r < 0) {
    free(first);
    return r;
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
    CTUI_WM_DEV_DRIVE *d = obj;
    if (strcmp(key, "ConnectionBus") == 0) {
      return read_string(msg, type, &d->bus);
    }
    if (strcmp(key, "Removable") == 0 || strcmp(key, "MediaRemovable") == 0) {
      /* either says so (both arrive, in any order) */
      int b, r = read_typed(msg, type, "b", &b);
      if (r > 0) {
        int other = key[0] == 'R' ? 2 : 1;
        d->removable =
            (d->removable & other) | (b ? (key[0] == 'R' ? 1 : 2) : 0);
      }
      return r;
    }
    if (strcmp(key, "Ejectable") == 0) {
      return read_typed(msg, type, "b", &d->ejectable);
    }
    if (strcmp(key, "CanPowerOff") == 0) {
      return read_typed(msg, type, "b", &d->can_power_off);
    }
    if (strcmp(key, "Optical") == 0) {
      return read_typed(msg, type, "b", &d->optical);
    }
    return 0;
  }
  CTUI_WM_DEV_VOLUME *v = obj;
  if (kind == KIND_FS) {
    if (strcmp(key, "MountPoints") != 0) {
      return 0;
    }
    int was = v->mount != NULL;
    int r = read_mounts(msg, type, &v->mount);
    if (r > 0 && was != (v->mount != NULL)) {
      free(v->error);
      v->error = NULL;
    }
    return r;
  }
  if (strcmp(key, "Drive") == 0) {
    return read_string(msg, type, &v->drive);
  }
  if (strcmp(key, "PreferredDevice") == 0) {
    return read_bytestring(msg, type, &v->device);
  }
  if (strcmp(key, "IdLabel") == 0) {
    return read_string(msg, type, &v->label);
  }
  if (strcmp(key, "HintName") == 0) {
    return read_string(msg, type, &v->hint_name);
  }
  if (strcmp(key, "IdUsage") == 0) {
    return read_string(msg, type, &v->usage);
  }
  if (strcmp(key, "HintIgnore") == 0) {
    return read_typed(msg, type, "b", &v->ignore);
  }
  if (strcmp(key, "Size") == 0) {
    return read_typed(msg, type, "t", &v->size);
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
static int read_iface(CTUI_WM_DEVICES *dv, const char *path, const char *iface,
                      int added, sd_bus_message *msg) {
  KIND kind;
  void *obj;
  if (strcmp(iface, CTUI_WM_UD_DRIVE) == 0) {
    kind = KIND_DRIVE;
    obj = added ? ctui_wm_devices_drive(dv, path) : find_drive(dv, path);
  } else if (strcmp(iface, CTUI_WM_UD_BLOCK) == 0 ||
             strcmp(iface, CTUI_WM_UD_FS) == 0) {
    kind = strcmp(iface, CTUI_WM_UD_FS) == 0 ? KIND_FS : KIND_BLOCK;
    CTUI_WM_DEV_VOLUME *v =
        added ? ctui_wm_devices_volume(dv, path) : find_volume(dv, path);
    if (v && added && kind == KIND_FS) {
      v->filesystem = 1;
    }
    obj = v;
  } else {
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

static int read_ifaces(CTUI_WM_DEVICES *dv, const char *path,
                       sd_bus_message *msg) {
  int any = 0, r = sd_bus_message_enter_container(msg, 'a', "{sa{sv}}");
  while (r >= 0 &&
         (r = sd_bus_message_enter_container(msg, 'e', "sa{sv}")) > 0) {
    const char *iface;
    if ((r = sd_bus_message_read(msg, "s", &iface)) < 0) {
      break;
    }
    any |= read_iface(dv, path, iface, 1, msg);
    r = sd_bus_message_exit_container(msg);
  }
  if (r >= 0) {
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

static CALL *call_new(CTUI_WM_DEVICES *dv, const char *what) {
  size_t len = strlen(what);
  CALL *c = malloc(sizeof(*c) + len + 1);
  c->dv = dv;
  c->generation = g_generation;
  c->job = NULL;
  memcpy(c->what, what, len + 1);
  return c;
}

static int call_live(const CALL *c) {
  return c->dv->bus && c->generation == g_generation;
}

static int from_udisks(const CTUI_WM_DEVICES *dv, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return dv->owner && sender && strcmp(sender, dv->owner) == 0;
}

static int objects_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_DEVICES *dv = c->dv;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (call_live(c) && e) {
    ctui_logf(E_WRN, "[CTUI_WM:DEVICES] - can't list udisks' objects: %s\n",
              e->message);
  } else if (call_live(c)) {
    int r = sd_bus_message_enter_container(msg, 'a', "{oa{sa{sv}}}");
    while (r >= 0 &&
           sd_bus_message_enter_container(msg, 'e', "oa{sa{sv}}") > 0) {
      const char *path;
      if (sd_bus_message_read(msg, "o", &path) < 0) {
        break;
      }
      read_ifaces(dv, path, msg);
      r = sd_bus_message_exit_container(msg);
    }
    dv->loaded = 1;
    ctui_logf(E_INF,
              "[CTUI_WM:DEVICES] - udisks: %d drives, %d block devices @ "
              "tick %d\n",
              dv->drive_count, dv->volume_count, ctui_tick_advance());
    changed(dv);
  }
  free(c);
  return 0;
}

static void udisks_appeared(CTUI_WM_DEVICES *dv, const char *owner) {
  clear(dv);
  set_str(&dv->owner, owner);
  g_generation++;
  CALL *c = call_new(dv, "");
  if (sd_bus_call_method_async(dv->bus, NULL, owner, CTUI_WM_UD_PATH,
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
    /* udisksd is bus-activated: a call to its name starts it, and
     * NameOwnerChanged follows */
    ctui_logf(E_INF, "[CTUI_WM:DEVICES] - no udisksd yet (%s), starting it\n",
              e->message);
    sd_bus_call_method_async(c->dv->bus, NULL, CTUI_WM_UD_NAME, CTUI_WM_UD_PATH,
                             "org.freedesktop.DBus.Peer", "Ping", NULL, NULL,
                             "");
    changed(c->dv);
  } else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    udisks_appeared(c->dv, owner);
  }
  free(c);
  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_DEVICES *dv = userdata;
  const char *name, *old, *owner;
  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strcmp(name, CTUI_WM_UD_NAME) != 0) {
    return 0;
  }
  ctui_logf(E_INF, "[CTUI_WM:DEVICES] - udisksd %s @ tick %d\n",
            owner[0] ? "is there" : "gone", ctui_tick_advance());
  if (owner[0]) {
    udisks_appeared(dv, owner);
  } else {
    clear(dv);
    free(dv->owner);
    dv->owner = NULL;
    changed(dv);
  }
  return 0;
}

static void remove_iface(CTUI_WM_DEVICES *dv, const char *path,
                         const char *iface) {
  if (strcmp(iface, CTUI_WM_UD_BLOCK) == 0) {
    CTUI_WM_DEV_VOLUME *v = find_volume(dv, path);
    if (v) {
      volume_free(v);
      int i = (int)(v - dv->volumes);
      memmove(v, v + 1, (size_t)(dv->volume_count - i - 1) * sizeof *v);
      dv->volume_count--;
    }
  } else if (strcmp(iface, CTUI_WM_UD_FS) == 0) {
    CTUI_WM_DEV_VOLUME *v = find_volume(dv, path);
    if (v) {
      v->filesystem = 0;
      free(v->mount);
      v->mount = NULL;
    }
  } else if (strcmp(iface, CTUI_WM_UD_DRIVE) == 0) {
    CTUI_WM_DEV_DRIVE *d = find_drive(dv, path);
    if (d) {
      drive_free(d);
      int i = (int)(d - dv->drives);
      memmove(d, d + 1, (size_t)(dv->drive_count - i - 1) * sizeof *d);
      dv->drive_count--;
    }
  }
}

/* InterfacesAdded/InterfacesRemoved */
static int on_objects(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_DEVICES *dv = userdata;
  const char *path;
  if (!dv->loaded || !from_udisks(dv, msg) ||
      sd_bus_message_read(msg, "o", &path) < 0) {
    return 0;
  }
  if (sd_bus_message_is_signal(msg, NULL, "InterfacesAdded")) {
    if (read_ifaces(dv, path, msg)) {
      changed(dv);
    }
    return 0;
  }
  if (!sd_bus_message_is_signal(msg, NULL, "InterfacesRemoved") ||
      sd_bus_message_enter_container(msg, 'a', "s") < 0) {
    return 0;
  }
  const char *iface;
  while (sd_bus_message_read(msg, "s", &iface) > 0) {
    remove_iface(dv, path, iface);
  }
  changed(dv);
  return 0;
}

static int on_props_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_DEVICES *dv = userdata;
  const char *path = sd_bus_message_get_path(msg), *iface;
  if (!dv->loaded || !path || !from_udisks(dv, msg) ||
      sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }
  if (read_iface(dv, path, iface, 0, msg)) {
    changed(dv);
  }
  return 0;
}

int ctui_wm_devices_bus(CTUI_WM_DEVICES *dv, sd_bus *bus) {
  dv->bus = bus;
  g_generation++;
  int r = sd_bus_add_match(bus, &dv->slots[0],
                           "type='signal',sender='org.freedesktop.DBus',"
                           "interface='org.freedesktop.DBus',"
                           "member='NameOwnerChanged',"
                           "arg0='" CTUI_WM_UD_NAME "'",
                           on_owner_changed, dv);
  if (r >= 0) {
    r = sd_bus_add_match(bus, &dv->slots[1],
                         "type='signal',"
                         "interface='org.freedesktop.DBus.ObjectManager',"
                         "path='" CTUI_WM_UD_PATH "'",
                         on_objects, dv);
  }
  if (r >= 0) {
    r = sd_bus_add_match(bus, &dv->slots[2],
                         "type='signal',"
                         "interface='org.freedesktop.DBus.Properties',"
                         "member='PropertiesChanged',"
                         "path_namespace='" CTUI_WM_UD_PATH "'",
                         on_props_changed, dv);
  }
  CALL *c = call_new(dv, "");
  if (r >= 0) {
    r = sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                                 "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "GetNameOwner",
                                 owner_reply, c, "s", CTUI_WM_UD_NAME);
  }
  if (r < 0) {
    free(c);
    ctui_logf(E_ERR, "[CTUI_WM:DEVICES] - can't join the bus: %s\n",
              strerror(-r));
    ctui_wm_devices_free(dv);
    return -1;
  }
  return 0;
}

void ctui_wm_devices_free(CTUI_WM_DEVICES *dv) {
  for (int i = 0; i < 3; i++) {
    dv->slots[i] = sd_bus_slot_unref(dv->slots[i]);
  }
  clear(dv);
  free(dv->owner);
  *dv = (CTUI_WM_DEVICES){0};
  g_generation++;
}

/* --- commands --- */

const char *ctui_wm_devices_mount_of(const CTUI_WM_DEVICES *dv,
                                     const char *id) {
  const CTUI_WM_DEV_VOLUME *v = find_volume(dv, id);
  return v ? v->mount : NULL;
}

/* udisks' error -> a few words for the widget */
static const char *short_error(const sd_bus_error *e) {
  const char *name = str(e->name);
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
static void drive_busy(CTUI_WM_DEVICES *dv, const char *drive,
                       const char *busy) {
  for (int i = 0; i < dv->volume_count; i++) {
    if (strcmp(str(dv->volumes[i].drive), drive) == 0) {
      dv->volumes[i].busy = busy;
    }
  }
}

/* a mount of ours on drive still on its way */
static int mounting(const CTUI_WM_DEVICES *dv, const char *drive) {
  for (int i = 0; i < dv->volume_count; i++) {
    const CTUI_WM_DEV_VOLUME *o = &dv->volumes[i];
    if (strcmp(str(o->drive), drive) == 0 && o->busy &&
        strcmp(o->busy, "mounting") == 0) {
      return 1;
    }
  }
  return 0;
}

static int command_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err);
static int remove_drive(CTUI_WM_DEVICES *dv, CTUI_WM_DEV_VOLUME *v);

/* calls member on path with c (owned) as the reply's context, with an
 * empty options a{sv} */
static int send_call(CTUI_WM_DEVICES *dv, CALL *c, const char *path,
                     const char *iface, const char *member) {
  sd_bus_message *m = NULL;
  int r = sd_bus_message_new_method_call(dv->bus, &m, dv->owner, path, iface,
                                         member);
  if (r >= 0) {
    /* polkit may ask (mounting a fixed disk does) */
    sd_bus_message_set_allow_interactive_authorization(m, 1);
    r = sd_bus_message_append(m, "a{sv}", 0);
  }
  if (r >= 0) {
    /* an unmount flushes what's still unwritten: a slow stick takes a
     * while */
    r = sd_bus_call_async(dv->bus, NULL, m, command_reply, c, 120 * 1000000ULL);
  }
  sd_bus_message_unref(m);
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:DEVICES] - can't send %s: %s\n", member,
              strerror(-r));
    free(c);
  }
  return r < 0 ? -1 : 0;
}

/* the last step of a "remove": power the drive off, or eject it */
static void drive_off(CTUI_WM_DEVICES *dv, const char *drive) {
  CTUI_WM_DEV_DRIVE *d = find_drive(dv, drive);
  if (!d || (!d->can_power_off && !d->ejectable)) {
    /* nothing more to do: the filesystems are unmounted */
    drive_busy(dv, drive, NULL);
    changed(dv);
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:DEVICES] - %s %s @ tick %d\n",
            d->can_power_off ? "PowerOff" : "Eject", drive,
            ctui_tick_advance());
  send_call(dv, call_new(dv, drive), drive, CTUI_WM_UD_DRIVE,
            d->can_power_off ? "PowerOff" : "Eject");
}

static void job_done(CTUI_WM_DEVICES *dv, JOB *job) {
  if (!job->failed) {
    drive_off(dv, job->drive);
  } else {
    drive_busy(dv, job->drive, NULL);
    changed(dv);
  }
  free(job->drive);
  free(job);
}

static int command_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_DEVICES *dv = c->dv;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  int live = call_live(c);
  CTUI_WM_DEV_VOLUME *v = live ? find_volume(dv, c->what) : NULL;
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:DEVICES] - %s refused: %s\n", c->what,
              e->message);
  }
  if (c->job) {
    c->job->failed |= e != NULL;
    if (v && e) {
      set_str(&v->error, short_error(e));
    }
    if (--c->job->pending == 0) {
      if (live) {
        job_done(dv, c->job);
      } else {
        free(c->job->drive);
        free(c->job);
      }
    }
  } else if (live && find_drive(dv, c->what)) {
    /* the power-off/eject: on success the volumes go away by themselves */
    drive_busy(dv, c->what, NULL);
    for (int i = 0; e && i < dv->volume_count; i++) {
      if (strcmp(str(dv->volumes[i].drive), c->what) == 0) {
        set_str(&dv->volumes[i].error, short_error(e));
      }
    }
    changed(dv);
  } else if (v) {
    v->busy = NULL;
    if (e) {
      set_str(&v->error, short_error(e));
    }
    CTUI_WM_DEV_DRIVE *d = find_drive(dv, str(v->drive));
    if (d && d->remove_wanted && !mounting(dv, d->path)) {
      remove_drive(dv, v); /* the remove that waited for this mount */
    }
    changed(dv);
  }
  free(c);
  return 0;
}

/* unmounts everything on v's drive, then powers it off/ejects it. A
 * mount still on its way (automount right after a plug-in) is waited
 * for: unmounted now it would be skipped, mounted a moment later, and
 * the power-off refused */
static int remove_drive(CTUI_WM_DEVICES *dv, CTUI_WM_DEV_VOLUME *v) {
  const char *drive = str(v->drive);
  CTUI_WM_DEV_DRIVE *d = find_drive(dv, drive);
  if (!d) {
    return -1;
  }
  if (mounting(dv, drive)) {
    d->remove_wanted = 1;
    for (int i = 0; i < dv->volume_count; i++) {
      CTUI_WM_DEV_VOLUME *o = &dv->volumes[i];
      if (strcmp(str(o->drive), drive) == 0 && !o->busy) {
        o->busy = "removing"; /* the mounting one says so after */
      }
    }
    changed(dv);
    ctui_logf(E_INF,
              "[CTUI_WM:DEVICES] - remove %s: after its mounts @ tick %d\n",
              drive, ctui_tick_advance());
    return 0;
  }
  d->remove_wanted = 0;
  JOB *job = calloc(1, sizeof *job);
  job->drive = strdup(drive);
  drive_busy(dv, drive, "removing");
  for (int i = 0; i < dv->volume_count; i++) {
    CTUI_WM_DEV_VOLUME *o = &dv->volumes[i];
    free(o->error);
    o->error = NULL;
    if (strcmp(str(o->drive), drive) != 0 || !o->mount) {
      continue;
    }
    CALL *c = call_new(dv, o->path);
    c->job = job;
    job->pending++;
    if (send_call(dv, c, o->path, CTUI_WM_UD_FS, "Unmount") < 0) {
      job->pending--;
      job->failed = 1;
    }
  }
  changed(dv);
  if (job->pending == 0) {
    job_done(dv, job);
  }
  return 0;
}

int ctui_wm_devices_command(CTUI_WM_DEVICES *dv, const char *action,
                            const char *id) {
  if (!dv->bus || !dv->owner || !dv->loaded) {
    return -1;
  }
  CTUI_WM_DEV_VOLUME *v = find_volume(dv, id);
  int remove = strcmp(action, "remove") == 0;
  /* busy: one thing at a time, but a remove may wait for a mount */
  if (!v || !ctui_wm_devices_shown(dv, v) ||
      (v->busy && !(remove && strcmp(v->busy, "mounting") == 0))) {
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:DEVICES] - %s %s @ tick %d\n", action, v->path,
            ctui_tick_advance());
  if (remove) {
    return remove_drive(dv, v);
  }
  int mount = strcmp(action, "mount") == 0;
  if ((!mount && strcmp(action, "unmount") != 0) ||
      mount == (v->mount != NULL)) {
    return -1;
  }
  free(v->error);
  v->error = NULL;
  v->busy = mount ? "mounting" : "unmounting";
  changed(dv);
  return send_call(dv, call_new(dv, v->path), v->path, CTUI_WM_UD_FS,
                   mount ? "Mount" : "Unmount");
}
