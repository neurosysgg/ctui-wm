/* the notification service and its popup; the on-screen display */
#define _GNU_SOURCE

#include "super/super_internal.h"

/* --- notifications: the service, its popup, and the hub --- */

/* each note's PNG: its pixels, else the image hint, else app_icon, else
 * its desktop entry's icon; one still being looked up comes with the next
 * send (icons_changed) */
static void notify_icons(SUPER *super) {
  for (int i = 0; i < super->notify.count; i++) {
    CTUI_WM_NOTE *note = &super->notify.notes[i];
    if (note->icon_path) {
      continue;
    }

    CTUI_WM_ICONS *icons = ctui_wm_super_icons(super);
    const char *path = NULL;

    if (note->pixels) {
      path = ctui_wm_icons_pixmap(icons, note->pixels, note->pixels_w,
                                  note->pixels_h);
    }

    if (!path && *note->image) {
      path = ctui_wm_icons_name(icons, note->image, NULL);
    }

    /* the app's icon through the look's filter; an image stays as sent */
    if (!path && *note->icon) {
      path = ctui_wm_icons_filtered(
          icons, ctui_wm_icons_name(icons, note->icon, NULL), note->icon);
    }

    if (!path && *note->desktop) {
      path = ctui_wm_icons_filtered(
          icons, ctui_wm_icons_app(icons, note->desktop, NULL), note->desktop);
    }

    if (path || ctui_wm_icons_idle(icons)) {
      note->icon_path = strdup(path ? path : ""); /* "": settled, none */
      free(note->pixels);                         /* the PNG has them now */
      note->pixels = NULL;
    }
  }
}

int ctui_wm_super_notify_icons_owed(const SUPER *super) {
  for (int i = 0; i < super->notify.count; i++) {
    const CTUI_WM_NOTE *note = &super->notify.notes[i];
    if (!note->icon_path &&
        (note->pixels || *note->image || *note->icon || *note->desktop)) {
      return 1;
    }
  }

  return 0;
}

/* to client, or (client < 0) every notification list and the popup */
void ctui_wm_super_notify_send(SUPER *super, int client) {
  notify_icons(super);
  CTUI_BUF buf = {0};

  ctui_wm_notify_json(&super->notify, &buf);
  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "notifications", buf.s);
    ctui_wm_hub_broadcast(super->hub, "popup", buf.s);
    ctui_wm_super_nodes_changed(super, CTUI_WM_SUPER_NODES_NOTIFY);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

/* the notification popup, top-right */
static void popup_launch(SUPER *super) {
  const CHILD *host =
      ctui_wm_super_overlay_host(super, super->cfg->notifications.screen);
  if (!host) {
    ctui_log(E_WRN, "[CTUI_WM:SUPER] - no running zone to show popups in\n");
    super->popup_not_before = ctui_wm_super_now_ms() + 2000;
    return;
  }

  const CTUI_WM_NOTIFY_CFG *config = &super->cfg->notifications;
  int width = ctui_wm_super_px(config->width, host->out_w);
  int margin = ctui_wm_super_px(config->margin, host->out_w);
  char output[80];
  char left[32];
  char top[32];
  char columns[32];
  char lines[32];

  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", host->out_w - width - margin);
  snprintf(top, sizeof top, "margin-top=%d", margin);
  snprintf(columns, sizeof columns, "columns=%dpx", width);
  /* the popup fits itself to its cards once it's up */
  snprintf(lines, sizeof lines, "lines=%d", 4 + super->cfg->popups.rows);
  /* "notification" is KWin's layer-shell namespace for that window type:
   * above everything, survives Show Desktop, not in Alt+Tab */
  const char *panel[] = {"edge=none",
                         "layer=overlay",
                         "focus-policy=not-allowed",
                         output,
                         left,
                         top,
                         columns,
                         lines,
                         NULL};

  /* a failure is usually a zone that's still starting up */
  super->popup_not_before = ctui_wm_super_now_ms() +
                            (ctui_wm_super_overlay_launch(
                                 super, host, "popup", "notification", panel, 1)
                                 ? 5000
                                 : 1000);
}

void ctui_wm_super_popup_check(SUPER *super) {
  if (super->notify_on && ctui_wm_notify_popups(&super->notify) > 0 &&
      ctui_wm_hub_count(super->hub, "popup") == 0 &&
      ctui_wm_super_now_ms() >= super->popup_not_before) {
    popup_launch(super);
  }
}

/* the popup itself is (re)launched from the main loop, not from here:
 * that's a blocking kitty call, and this runs inside Notify() */
static void notify_changed(CTUI_WM_NOTIFY *notify, void *userdata) {
  (void)notify;
  ctui_wm_super_notify_send(userdata, -1);
}

/* {"cmd":"dismiss"|"hide"|"invoke"|"clear","id","action"} from a
 * notification list or the popup */
void ctui_wm_super_notify_command(SUPER *super, int client,
                                  const CTUI_JSON *msg) {
  (void)client;
  const char *cmd = ctui_json_str(ctui_json_get(msg, "cmd"), "");
  unsigned id = ctui_json_uint(ctui_json_get(msg, "id"), 0);

  if (strcmp(cmd, "dismiss") == 0) {
    ctui_wm_notify_close(&super->notify, id, CTUI_WM_CLOSED_DISMISSED);
  }

  else if (strcmp(cmd, "hide") == 0) {
    ctui_wm_notify_hide(&super->notify, id);
  }

  else if (strcmp(cmd, "invoke") == 0) {
    const char *key = ctui_json_str(ctui_json_get(msg, "action"), "default");
    ctui_wm_super_dev_note_action(super, id, key);
    ctui_wm_notify_invoke(&super->notify, id, key);
  }

  else if (strcmp(cmd, "clear") == 0) {
    ctui_wm_notify_clear(&super->notify);
  }
}

/* --- the on-screen display --- */

void ctui_wm_super_osd_send(SUPER *super, int client) {
  CTUI_BUF buf = {0};
  ctui_wm_osd_json(&super->osd, &buf);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "osd", buf.s);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

static void osd_changed(void *userdata) {
  ctui_wm_super_osd_send(userdata, -1);
}

/* bottom center, like Plasma's: a bottom-edge os-panel narrowed by its
 * side margins, reserving nothing, as KWin's OnScreenDisplay type (the
 * "on-screen-display" namespace) */
static void osd_launch(SUPER *super) {
  const CHILD *host = ctui_wm_super_overlay_host(super, super->cfg->osd.screen);
  if (!host) {
    ctui_log(E_WRN, "[CTUI_WM:SUPER] - no running zone to show the OSD in\n");
    super->osd_not_before = ctui_wm_super_now_ms() + 2000;
    return;
  }

  const CTUI_WM_OSD_CFG *config = &super->cfg->osd;
  int width = ctui_wm_super_px(config->width, host->out_w);
  int side = (host->out_w - width) / 2;
  char output[80];
  char left[32];
  char right[32];
  char bottom[32];
  char lines[32];

  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", side > 0 ? side : 0);
  snprintf(right, sizeof right, "margin-right=%d", side > 0 ? side : 0);
  snprintf(bottom, sizeof bottom, "margin-bottom=%d",
           ctui_wm_super_px(config->margin, host->out_h));
  snprintf(lines, sizeof lines, "lines=%d", 3 + super->cfg->popups.rows);
  const char *panel[] = {"edge=bottom",
                         "layer=overlay",
                         "focus-policy=not-allowed",
                         "override-exclusive-zone=yes",
                         "exclusive-zone=0",
                         output,
                         left,
                         right,
                         bottom,
                         lines,
                         NULL};

  super->osd_not_before =
      ctui_wm_super_now_ms() +
      (ctui_wm_super_overlay_launch(super, host, "osd", "on-screen-display",
                                    panel, 1)
           ? 3000
           : 1000);
}

void ctui_wm_super_osd_check(SUPER *super) {
  if (super->osd_on && super->osd.visible &&
      ctui_wm_hub_count(super->hub, "osd") == 0 &&
      ctui_wm_super_now_ms() >= super->osd_not_before) {
    osd_launch(super);
  }
}

/* starts/stops/retunes the OSD service to match the config */
void ctui_wm_super_osd_apply(SUPER *super) {
  if (super->cfg->osd.enabled && !super->osd_on) {
    if (!super->bus) {
      super->bus = ctui_wm_bus_open();
    }

    ctui_wm_osd_init(&super->osd);
    super->osd.changed = osd_changed;
    super->osd.userdata = super;
    super->osd_on = super->bus && ctui_wm_osd_bus(&super->osd, super->bus) == 0;
  }

  else if (!super->cfg->osd.enabled && super->osd_on) {
    ctui_wm_osd_free(&super->osd);
    super->osd_on = 0;
    ctui_wm_super_osd_send(super, -1);
  }

  super->osd.timeout_ms = super->cfg->osd.timeout_ms;
}

/* whether the OSD shows volume changes itself: the config's "volume",
 * else unless KDE's plasma-pa does it (XDG_CURRENT_DESKTOP=KDE) */
static int osd_watches_volume(const SUPER *super) {
  if (super->cfg->osd.volume >= 0) {
    return super->cfg->osd.volume;
  }

  const char *desktop = getenv("XDG_CURRENT_DESKTOP");
  return !desktop || !strstr(desktop, "KDE");
}

void ctui_wm_super_osd_volume(SUPER *super) {
  if (!super->osd_on || !super->volume_on || !osd_watches_volume(super)) {
    return;
  }

  long now = ctui_wm_super_now_ms();
  for (int k = 0; k < 2; k++) {
    CTUI_WM_AUDIO_KIND kind = k ? CTUI_WM_AUDIO_SOURCE : CTUI_WM_AUDIO_SINK;
    const CTUI_WM_AUDIO *dev = NULL;

    for (int i = 0; !dev && i < super->volume.count; i++) {
      const CTUI_WM_AUDIO *item = &super->volume.items[i];
      dev = item->kind == kind && item->is_default ? item : NULL;
    }

    if (!dev) {
      continue;
    }

    int value = dev->mute ? 0 : dev->percent;
    int same_dev = super->osd_seen[k].valid &&
                   strcmp(super->osd_seen[k].name, dev->name) == 0;
    int moved = same_dev && super->osd_seen[k].value != value;

    snprintf(super->osd_seen[k].name, sizeof super->osd_seen[k].name, "%s",
             dev->name);
    super->osd_seen[k].value = value;
    super->osd_seen[k].valid = 1;

    /* a new default device isn't a change of volume; a widget's own
     * change is already on screen */
    if (!moved || (super->volume_cmd_at && now - super->volume_cmd_at < 1500)) {
      continue;
    }

    CTUI_WM_OSD_ARGS args = {.ints = {value, 100}, .int_count = 1};
    ctui_wm_osd_call(&super->osd,
                     k ? "microphoneVolumeChanged" : "volumeChanged", &args,
                     now);
  }
}

static void plasma_action(CTUI_WM_PLASMA_ACTION action, void *userdata) {
  SUPER *super = userdata;
  if (action == CTUI_WM_PLASMA_LAUNCHER && super->launcher_on) {
    ctui_wm_super_kbd_popup_toggle(super, &super->launch_pop, 1);
  }

  else if (action == CTUI_WM_PLASMA_CLIPBOARD && super->clip_on) {
    ctui_wm_super_kbd_popup_toggle(super, &super->clip_pop, 1);
  }
}

/* holds plasmashell's name while any service plasmashell used to provide
 * is on, and takes over the shortcuts of the ones that are */
void ctui_wm_super_plasma_apply(SUPER *super) {
  int want = super->osd_on || super->launcher_on || super->clip_on;
  if (want && !super->plasma_on) {
    if (!super->bus) {
      super->bus = ctui_wm_bus_open();
    }

    ctui_wm_plasma_init(&super->plasma);
    super->plasma.action = plasma_action;
    super->plasma.userdata = super;
    ctui_wm_plasma_set(&super->plasma, super->launcher_on, super->clip_on);
    super->plasma_on =
        super->bus && ctui_wm_plasma_bus(&super->plasma, super->bus) == 0;
  }

  else if (!want && super->plasma_on) {
    ctui_wm_plasma_free(&super->plasma);
    super->plasma_on = 0;
  }

  if (super->plasma_on) {
    ctui_wm_plasma_set(&super->plasma, super->launcher_on, super->clip_on);
  }
}

/* starts/stops/retunes the notification server to match the config */
void ctui_wm_super_notify_apply(SUPER *super) {
  const CTUI_WM_NOTIFY_CFG *config = &super->cfg->notifications;
  if (config->enabled && !super->notify_on) {
    if (!super->bus) {
      super->bus = ctui_wm_bus_open();
    }

    ctui_wm_notify_init(&super->notify);
    super->notify.changed = notify_changed;
    super->notify.userdata = super;

    if (super->bus) {
      ctui_wm_notify_bus(&super->notify, super->bus);
    }

    super->notify_on = 1;
  }

  else if (!config->enabled && super->notify_on) {
    ctui_wm_notify_free(&super->notify);
    super->notify_on = 0;
    ctui_wm_super_notify_send(super, -1);
  }

  super->notify.timeout_ms = config->timeout_ms;
  super->notify.history = config->history;
}
