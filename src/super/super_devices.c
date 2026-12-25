/* disks and devices (UDisks2) and their plug-in notes */
#define _GNU_SOURCE

#include "super/super_internal.h"

/* --- disks and devices (UDisks2) --- */

static void devices_open(SUPER *super, const char *id);

void ctui_wm_super_devices_send(SUPER *super, int client) {
  CTUI_BUF buf = {0};
  ctui_wm_devices_json(&super->devices, &buf);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "devices", buf.s);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

static void dev_note_forget(SUPER *super, int i) {
  free(super->dev_notes[i].drive);
  memmove(&super->dev_notes[i], &super->dev_notes[i + 1],
          (size_t)(super->dev_note_count - i - 1) * sizeof super->dev_notes[0]);
  super->dev_note_count--;
}

void ctui_wm_super_dev_notes_clear(SUPER *super) {
  while (super->dev_note_count) {
    dev_note_forget(super, 0);
  }

  free(super->dev_open);
  super->dev_open = NULL;
}

/* posts (or, while it's still around, updates) a drive's plug-in note into
 * our own notification store: no bus round trip, and its actions come
 * back through the hub's "invoke" (dev_note_action) */
static void dev_note_post(SUPER *super, const char *drive) {
  CTUI_WM_DEV_NOTE note;
  if (ctui_wm_devices_note(&super->devices, drive, &note) < 0) {
    return;
  }

  const char *actions[2 * (CTUI_WM_DEV_NOTE_OPENS + 1) + 1];
  for (int action_at = 0; action_at < note.action_count; action_at++) {
    actions[action_at * 2] = note.keys[action_at];
    actions[action_at * 2 + 1] = note.labels[action_at];
  }

  actions[note.action_count * 2] = NULL;
  int slot = 0;

  while (slot < super->dev_note_count &&
         strcmp(super->dev_notes[slot].drive, drive)) {
    slot++;
  }

  CTUI_WM_NOTE_SPEC spec = {.app = "Devices",
                            .icon = "drive-removable-media",
                            .summary = note.summary,
                            .body = note.body,
                            .actions = actions,
                            .replaces_id = slot < super->dev_note_count
                                               ? super->dev_notes[slot].id
                                               : 0,
                            .urgency = 1,
                            .timeout_ms = -1};
  unsigned id =
      ctui_wm_notify_add(&super->notify, &spec, ctui_wm_super_now_ms());

  if (slot == super->dev_note_count) {
    if (slot == (int)(sizeof super->dev_notes / sizeof super->dev_notes[0])) {
      dev_note_forget(super, 0);
      slot--;
    }

    super->dev_notes[slot].drive = strdup(drive);
    super->dev_note_count++;
  }

  super->dev_notes[slot].id = id;
}

/* "automount": mounts the unmounted filesystems of the drives just
 * plugged in (their paths collected first: a mount call changes the
 * store, which runs dev_notes_update() again) */
static void automount(SUPER *super, const char *const *drives, int total) {
  char *paths[32];
  int count = 0;

  for (int i = 0; i < super->devices.volume_count && count < 32; i++) {
    const CTUI_WM_DEV_VOLUME *volume = &super->devices.volumes[i];
    for (int device_at = 0; device_at < total; device_at++) {
      if (strcmp(volume->drive, drives[device_at]) == 0 && volume->filesystem &&
          !volume->mount && !volume->busy &&
          ctui_wm_devices_shown(&super->devices, volume)) {
        paths[count++] = strdup(volume->path);
        break;
      }
    }
  }

  for (int i = 0; i < count; i++) {
    ctui_logf(E_INF, "[CTUI_WM:DEVICES] - automounting %s\n", paths[i]);
    ctui_wm_devices_command(&super->devices, "mount", paths[i]);
    free(paths[i]);
  }
}

/* after a udisks change: notes for what was plugged in (mounted first
 * with "automount"), notes of drives that are gone closed, and a pending
 * "Open" carried out */
static void dev_notes_update(SUPER *super) {
  const char *plugged[8];
  int count = ctui_wm_devices_take_plugged(&super->devices, plugged, 8);

  for (int i = 0; super->notify_on && i < count; i++) {
    dev_note_post(super, plugged[i]);
  }

  if (count && super->cfg->devices_automount) {
    automount(super, plugged, count);
  }

  for (int i = 0; i < super->dev_note_count;) {
    CTUI_WM_DEV_NOTE note;
    unsigned id = super->dev_notes[i].id;

    if (!super->notify_on || !ctui_wm_notify_get(&super->notify, id)) {
      dev_note_forget(super, i);
    }

    else if (ctui_wm_devices_note(&super->devices, super->dev_notes[i].drive,
                                  &note) < 0) {
      dev_note_forget(super, i);
      ctui_wm_notify_close(&super->notify, id, CTUI_WM_CLOSED_BY_CALL);
    }

    else {
      i++;
    }
  }

  const CTUI_WM_DEV_VOLUME *volume = NULL;
  for (int i = 0; super->dev_open && i < super->devices.volume_count; i++) {
    if (strcmp(super->devices.volumes[i].path, super->dev_open) == 0) {
      volume = &super->devices.volumes[i];
    }
  }

  if (super->dev_open && (!volume || volume->error || volume->mount)) {
    char *id = super->dev_open;
    super->dev_open = NULL;

    if (volume && volume->mount && !volume->error) {
      devices_open(super, id);
    }

    free(id);
  }
}

static void devices_changed(CTUI_WM_DEVICES *devices, void *userdata) {
  (void)devices;
  ctui_wm_super_devices_send(userdata, -1);
  dev_notes_update(userdata);
}

/* starts/stops following udisks to match the config */
void ctui_wm_super_devices_apply(SUPER *super) {
  if (super->cfg->devices && !super->devices_on) {
    if (!super->sysbus) {
      super->sysbus = ctui_wm_bus_open_system();
    }

    ctui_wm_devices_init(&super->devices);
    super->devices.changed = devices_changed;
    super->devices.userdata = super;
    super->devices_on =
        super->sysbus &&
        ctui_wm_devices_bus(&super->devices, super->sysbus) == 0;
  }

  else if (!super->cfg->devices && super->devices_on) {
    ctui_wm_devices_free(&super->devices);
    ctui_wm_super_dev_notes_clear(super);
    super->devices_on = 0;
    ctui_wm_super_devices_send(super, -1);
  }

  if (super->devices_on && super->devices.show_all != super->cfg->devices_all) {
    super->devices.show_all = super->cfg->devices_all;
    ctui_wm_super_devices_send(super, -1);
  }
}

/* opens a mounted volume in the file manager (inode/directory's default
 * app, mime.h), detached */
static void devices_open(SUPER *super, const char *id) {
  const char *mount = ctui_wm_devices_mount_of(&super->devices, id);
  if (!mount) {
    return;
  }

  ctui_wm_apps_scan(&super->launcher.apps, NULL);
  const CTUI_WM_APP *app = NULL;
  char **argv = ctui_wm_mime_open_argv(&super->launcher.apps, mount, &app);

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
void ctui_wm_super_dev_note_action(SUPER *super, unsigned note,
                                   const char *key) {
  int ours = 0;
  for (int i = 0; i < super->dev_note_count; i++) {
    ours |= super->dev_notes[i].id == note;
  }

  if (!ours || !super->devices_on) {
    return;
  }

  if (strncmp(key, "remove:", 7) == 0) {
    ctui_wm_devices_command(&super->devices, "remove", key + 7);
  }

  else if (strncmp(key, "open:", 5) == 0) {
    const char *id = key + 5;
    free(super->dev_open);
    super->dev_open = NULL;

    if (ctui_wm_devices_mount_of(&super->devices, id)) {
      devices_open(super, id);
    }

    else if (ctui_wm_devices_command(&super->devices, "mount", id) == 0) {
      super->dev_open = strdup(id);
    }
  }
}

/* {"cmd":"devices","action","id"}: "open" is ours, the rest udisks' */
void ctui_wm_super_devices_command(SUPER *super, int client,
                                   const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  const char *id = ctui_json_str(ctui_json_get(msg, "id"), "");

  if (super->devices_on && strcmp(action, "open") == 0) {
    devices_open(super, id);
  }

  else if (super->devices_on) {
    ctui_wm_devices_command(&super->devices, action, id);
  }
}
