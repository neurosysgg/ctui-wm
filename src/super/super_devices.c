/* disks and devices (UDisks2) and their plug-in notes */
#define _GNU_SOURCE

#include "super/super_internal.h"

/* --- disks and devices (UDisks2) --- */

static void devices_open(SUPER *sv, const char *id);

void ctui_wm_super_devices_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_devices_json(&sv->devices, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "devices", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void dev_note_forget(SUPER *sv, int i) {
  free(sv->dev_notes[i].drive);
  memmove(&sv->dev_notes[i], &sv->dev_notes[i + 1],
          (size_t)(sv->dev_note_count - i - 1) * sizeof sv->dev_notes[0]);
  sv->dev_note_count--;
}

void ctui_wm_super_dev_notes_clear(SUPER *sv) {
  while (sv->dev_note_count) {
    dev_note_forget(sv, 0);
  }
  free(sv->dev_open);
  sv->dev_open = NULL;
}

/* posts (or, while it's still around, updates) a drive's plug-in note into
 * our own notification store: no bus round trip, and its actions come
 * back through the hub's "invoke" (dev_note_action) */
static void dev_note_post(SUPER *sv, const char *drive) {
  CTUI_WM_DEV_NOTE dn;
  if (ctui_wm_devices_note(&sv->devices, drive, &dn) < 0) {
    return;
  }
  const char *actions[2 * (CTUI_WM_DEV_NOTE_OPENS + 1) + 1];
  for (int a = 0; a < dn.action_count; a++) {
    actions[a * 2] = dn.keys[a];
    actions[a * 2 + 1] = dn.labels[a];
  }
  actions[dn.action_count * 2] = NULL;
  int k = 0;
  while (k < sv->dev_note_count && strcmp(sv->dev_notes[k].drive, drive)) {
    k++;
  }
  CTUI_WM_NOTE_SPEC spec = {
      .app = "Devices",
      .icon = "drive-removable-media",
      .summary = dn.summary,
      .body = dn.body,
      .actions = actions,
      .replaces_id = k < sv->dev_note_count ? sv->dev_notes[k].id : 0,
      .urgency = 1,
      .timeout_ms = -1};
  unsigned id = ctui_wm_notify_add(&sv->notify, &spec, ctui_wm_super_now_ms());
  if (k == sv->dev_note_count) {
    if (k == (int)(sizeof sv->dev_notes / sizeof sv->dev_notes[0])) {
      dev_note_forget(sv, 0);
      k--;
    }
    sv->dev_notes[k].drive = strdup(drive);
    sv->dev_note_count++;
  }
  sv->dev_notes[k].id = id;
}

/* "automount": mounts the unmounted filesystems of the drives just
 * plugged in (their paths collected first: a mount call changes the
 * store, which runs dev_notes_update() again) */
static void automount(SUPER *sv, const char *const *drives, int n) {
  char *paths[32];
  int count = 0;
  for (int i = 0; i < sv->devices.volume_count && count < 32; i++) {
    const CTUI_WM_DEV_VOLUME *v = &sv->devices.volumes[i];
    for (int d = 0; d < n; d++) {
      if (strcmp(v->drive, drives[d]) == 0 && v->filesystem && !v->mount &&
          !v->busy && ctui_wm_devices_shown(&sv->devices, v)) {
        paths[count++] = strdup(v->path);
        break;
      }
    }
  }
  for (int i = 0; i < count; i++) {
    ctui_logf(E_INF, "[CTUI_WM:DEVICES] - automounting %s\n", paths[i]);
    ctui_wm_devices_command(&sv->devices, "mount", paths[i]);
    free(paths[i]);
  }
}

/* after a udisks change: notes for what was plugged in (mounted first
 * with "automount"), notes of drives that are gone closed, and a pending
 * "Open" carried out */
static void dev_notes_update(SUPER *sv) {
  const char *plugged[8];
  int n = ctui_wm_devices_take_plugged(&sv->devices, plugged, 8);
  for (int i = 0; sv->notify_on && i < n; i++) {
    dev_note_post(sv, plugged[i]);
  }
  if (n && sv->cfg->devices_automount) {
    automount(sv, plugged, n);
  }
  for (int i = 0; i < sv->dev_note_count;) {
    CTUI_WM_DEV_NOTE dn;
    unsigned id = sv->dev_notes[i].id;
    if (!sv->notify_on || !ctui_wm_notify_get(&sv->notify, id)) {
      dev_note_forget(sv, i);
    } else if (ctui_wm_devices_note(&sv->devices, sv->dev_notes[i].drive, &dn) <
               0) {
      dev_note_forget(sv, i);
      ctui_wm_notify_close(&sv->notify, id, CTUI_WM_CLOSED_BY_CALL);
    } else {
      i++;
    }
  }
  const CTUI_WM_DEV_VOLUME *v = NULL;
  for (int i = 0; sv->dev_open && i < sv->devices.volume_count; i++) {
    if (strcmp(sv->devices.volumes[i].path, sv->dev_open) == 0) {
      v = &sv->devices.volumes[i];
    }
  }
  if (sv->dev_open && (!v || v->error || v->mount)) {
    char *id = sv->dev_open;
    sv->dev_open = NULL;
    if (v && v->mount && !v->error) {
      devices_open(sv, id);
    }
    free(id);
  }
}

static void devices_changed(CTUI_WM_DEVICES *dv, void *userdata) {
  (void)dv;
  ctui_wm_super_devices_send(userdata, -1);
  dev_notes_update(userdata);
}

/* starts/stops following udisks to match the config */
void ctui_wm_super_devices_apply(SUPER *sv) {
  if (sv->cfg->devices && !sv->devices_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    ctui_wm_devices_init(&sv->devices);
    sv->devices.changed = devices_changed;
    sv->devices.userdata = sv;
    sv->devices_on =
        sv->sysbus && ctui_wm_devices_bus(&sv->devices, sv->sysbus) == 0;
  } else if (!sv->cfg->devices && sv->devices_on) {
    ctui_wm_devices_free(&sv->devices);
    ctui_wm_super_dev_notes_clear(sv);
    sv->devices_on = 0;
    ctui_wm_super_devices_send(sv, -1);
  }
  if (sv->devices_on && sv->devices.show_all != sv->cfg->devices_all) {
    sv->devices.show_all = sv->cfg->devices_all;
    ctui_wm_super_devices_send(sv, -1);
  }
}

/* opens a mounted volume in the file manager (inode/directory's default
 * app, mime.h), detached */
static void devices_open(SUPER *sv, const char *id) {
  const char *mount = ctui_wm_devices_mount_of(&sv->devices, id);
  if (!mount) {
    return;
  }
  ctui_wm_apps_scan(&sv->launcher.apps, NULL);
  const CTUI_WM_APP *app = NULL;
  char **argv = ctui_wm_mime_open_argv(&sv->launcher.apps, mount, &app);
  if (!argv) {
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:DEVICES] - %s %s @ tick %d\n", argv[0], mount,
            ctui_tick_advance());
  ctui_wm_super_spawn_detached((const char *const *)argv);
  ctui_wm_apps_argv_free(argv);
}

/* a plug-in note's action: "open:<id>" (mounting it first if needed) or
 * "remove:<id>"; anything else isn't ours */
void ctui_wm_super_dev_note_action(SUPER *sv, unsigned note, const char *key) {
  int ours = 0;
  for (int i = 0; i < sv->dev_note_count; i++) {
    ours |= sv->dev_notes[i].id == note;
  }
  if (!ours || !sv->devices_on) {
    return;
  }
  if (strncmp(key, "remove:", 7) == 0) {
    ctui_wm_devices_command(&sv->devices, "remove", key + 7);
  } else if (strncmp(key, "open:", 5) == 0) {
    const char *id = key + 5;
    free(sv->dev_open);
    sv->dev_open = NULL;
    if (ctui_wm_devices_mount_of(&sv->devices, id)) {
      devices_open(sv, id);
    } else if (ctui_wm_devices_command(&sv->devices, "mount", id) == 0) {
      sv->dev_open = strdup(id);
    }
  }
}

/* {"cmd":"devices","action","id"}: "open" is ours, the rest udisks' */
void ctui_wm_super_devices_command(SUPER *sv, int client,
                                   const CTUI_WM_JSON *msg) {
  (void)client;
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  const char *id = ctui_wm_json_str(ctui_wm_json_get(msg, "id"), "");
  if (sv->devices_on && strcmp(action, "open") == 0) {
    devices_open(sv, id);
  } else if (sv->devices_on) {
    ctui_wm_devices_command(&sv->devices, action, id);
  }
}
