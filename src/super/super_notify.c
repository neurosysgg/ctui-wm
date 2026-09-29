/* the notification service and its popup; the on-screen display */
#define _GNU_SOURCE

#include "super/super_internal.h"

/* --- notifications: the service, its popup, and the hub --- */

/* each note's PNG: its pixels, else the image hint, else app_icon, else
 * its desktop entry's icon; one still being looked up comes with the next
 * send (icons_changed) */
static void notify_icons(SUPER *sv) {
  for (int i = 0; i < sv->notify.count; i++) {
    CTUI_WM_NOTE *n = &sv->notify.notes[i];
    if (n->icon_path) {
      continue;
    }
    CTUI_WM_ICONS *ic = ctui_wm_super_icons(sv);
    const char *path = NULL;
    if (n->pixels) {
      path = ctui_wm_icons_pixmap(ic, n->pixels, n->pixels_w, n->pixels_h);
    }
    if (!path && *n->image) {
      path = ctui_wm_icons_name(ic, n->image, NULL);
    }
    /* the app's icon through the look's filter; an image stays as sent */
    if (!path && *n->icon) {
      path = ctui_wm_icons_filtered(ic, ctui_wm_icons_name(ic, n->icon, NULL),
                                    n->icon);
    }
    if (!path && *n->desktop) {
      path = ctui_wm_icons_filtered(ic, ctui_wm_icons_app(ic, n->desktop, NULL),
                                    n->desktop);
    }
    if (path || ctui_wm_icons_idle(ic)) {
      n->icon_path = strdup(path ? path : ""); /* "": settled, none */
      free(n->pixels);                         /* the PNG has them now */
      n->pixels = NULL;
    }
  }
}

int ctui_wm_super_notify_icons_owed(const SUPER *sv) {
  for (int i = 0; i < sv->notify.count; i++) {
    const CTUI_WM_NOTE *n = &sv->notify.notes[i];
    if (!n->icon_path && (n->pixels || *n->image || *n->icon || *n->desktop)) {
      return 1;
    }
  }
  return 0;
}

/* to client, or (client < 0) every notification list and the popup */
void ctui_wm_super_notify_send(SUPER *sv, int client) {
  notify_icons(sv);
  CTUI_WM_BUF b = {0};
  ctui_wm_notify_json(&sv->notify, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "notifications", b.s);
    ctui_wm_hub_broadcast(sv->hub, "popup", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

/* the notification popup, top-right */
static void popup_launch(SUPER *sv) {
  const CHILD *host =
      ctui_wm_super_overlay_host(sv, sv->cfg->notifications.screen);
  if (!host) {
    ctui_log(E_WRN, "[CTUI_WM:SUPER] - no running zone to show popups in\n");
    sv->popup_not_before = ctui_wm_super_now_ms() + 2000;
    return;
  }
  const CTUI_WM_NOTIFY_CFG *nc = &sv->cfg->notifications;
  int width = ctui_wm_super_px(nc->width, host->out_w),
      margin = ctui_wm_super_px(nc->margin, host->out_w);
  char output[80], left[32], top[32], columns[32], lines[32];
  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", host->out_w - width - margin);
  snprintf(top, sizeof top, "margin-top=%d", margin);
  snprintf(columns, sizeof columns, "columns=%dpx", width);
  /* the popup fits itself to its cards once it's up */
  snprintf(lines, sizeof lines, "lines=%d", 4 + sv->cfg->popups.rows);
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
  sv->popup_not_before =
      ctui_wm_super_now_ms() +
      (ctui_wm_super_overlay_launch(sv, host, "popup", "notification", panel, 1)
           ? 5000
           : 1000);
}

void ctui_wm_super_popup_check(SUPER *sv) {
  if (sv->notify_on && ctui_wm_notify_popups(&sv->notify) > 0 &&
      ctui_wm_hub_count(sv->hub, "popup") == 0 &&
      ctui_wm_super_now_ms() >= sv->popup_not_before) {
    popup_launch(sv);
  }
}

/* the popup itself is (re)launched from the main loop, not from here:
 * that's a blocking kitty call, and this runs inside Notify() */
static void notify_changed(CTUI_WM_NOTIFY *n, void *userdata) {
  (void)n;
  ctui_wm_super_notify_send(userdata, -1);
}

/* {"cmd":"dismiss"|"hide"|"invoke"|"clear","id","action"} from a
 * notification list or the popup */
void ctui_wm_super_notify_command(SUPER *sv, int client,
                                  const CTUI_WM_JSON *msg) {
  (void)client;
  const char *cmd = ctui_wm_json_str(ctui_wm_json_get(msg, "cmd"), "");
  unsigned id = ctui_wm_json_uint(ctui_wm_json_get(msg, "id"), 0);
  if (strcmp(cmd, "dismiss") == 0) {
    ctui_wm_notify_close(&sv->notify, id, CTUI_WM_CLOSED_DISMISSED);
  } else if (strcmp(cmd, "hide") == 0) {
    ctui_wm_notify_hide(&sv->notify, id);
  } else if (strcmp(cmd, "invoke") == 0) {
    const char *key =
        ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "default");
    ctui_wm_super_dev_note_action(sv, id, key);
    ctui_wm_notify_invoke(&sv->notify, id, key);
  } else if (strcmp(cmd, "clear") == 0) {
    ctui_wm_notify_clear(&sv->notify);
  }
}

/* --- the on-screen display --- */

void ctui_wm_super_osd_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_osd_json(&sv->osd, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "osd", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void osd_changed(void *userdata) {
  ctui_wm_super_osd_send(userdata, -1);
}

/* bottom center, like Plasma's: a bottom-edge os-panel narrowed by its
 * side margins, reserving nothing, as KWin's OnScreenDisplay type (the
 * "on-screen-display" namespace) */
static void osd_launch(SUPER *sv) {
  const CHILD *host = ctui_wm_super_overlay_host(sv, sv->cfg->osd.screen);
  if (!host) {
    ctui_log(E_WRN, "[CTUI_WM:SUPER] - no running zone to show the OSD in\n");
    sv->osd_not_before = ctui_wm_super_now_ms() + 2000;
    return;
  }
  const CTUI_WM_OSD_CFG *oc = &sv->cfg->osd;
  int width = ctui_wm_super_px(oc->width, host->out_w);
  int side = (host->out_w - width) / 2;
  char output[80], left[32], right[32], bottom[32], lines[32];
  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", side > 0 ? side : 0);
  snprintf(right, sizeof right, "margin-right=%d", side > 0 ? side : 0);
  snprintf(bottom, sizeof bottom, "margin-bottom=%d",
           ctui_wm_super_px(oc->margin, host->out_h));
  snprintf(lines, sizeof lines, "lines=%d", 3 + sv->cfg->popups.rows);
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
  sv->osd_not_before = ctui_wm_super_now_ms() +
                       (ctui_wm_super_overlay_launch(
                            sv, host, "osd", "on-screen-display", panel, 1)
                            ? 3000
                            : 1000);
}

void ctui_wm_super_osd_check(SUPER *sv) {
  if (sv->osd_on && sv->osd.visible && ctui_wm_hub_count(sv->hub, "osd") == 0 &&
      ctui_wm_super_now_ms() >= sv->osd_not_before) {
    osd_launch(sv);
  }
}

/* starts/stops/retunes the OSD service to match the config */
void ctui_wm_super_osd_apply(SUPER *sv) {
  if (sv->cfg->osd.enabled && !sv->osd_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_osd_init(&sv->osd);
    sv->osd.changed = osd_changed;
    sv->osd.userdata = sv;
    sv->osd_on = sv->bus && ctui_wm_osd_bus(&sv->osd, sv->bus) == 0;
  } else if (!sv->cfg->osd.enabled && sv->osd_on) {
    ctui_wm_osd_free(&sv->osd);
    sv->osd_on = 0;
    ctui_wm_super_osd_send(sv, -1);
  }
  sv->osd.timeout_ms = sv->cfg->osd.timeout_ms;
}

/* whether the OSD shows volume changes itself: the config's "volume",
 * else unless KDE's plasma-pa does it (XDG_CURRENT_DESKTOP=KDE) */
static int osd_watches_volume(const SUPER *sv) {
  if (sv->cfg->osd.volume >= 0) {
    return sv->cfg->osd.volume;
  }
  const char *desktop = getenv("XDG_CURRENT_DESKTOP");
  return !desktop || !strstr(desktop, "KDE");
}

void ctui_wm_super_osd_volume(SUPER *sv) {
  if (!sv->osd_on || !sv->volume_on || !osd_watches_volume(sv)) {
    return;
  }
  long now = ctui_wm_super_now_ms();
  for (int k = 0; k < 2; k++) {
    CTUI_WM_AUDIO_KIND kind = k ? CTUI_WM_AUDIO_SOURCE : CTUI_WM_AUDIO_SINK;
    const CTUI_WM_AUDIO *dev = NULL;
    for (int i = 0; !dev && i < sv->volume.count; i++) {
      const CTUI_WM_AUDIO *a = &sv->volume.items[i];
      dev = a->kind == kind && a->is_default ? a : NULL;
    }
    if (!dev) {
      continue;
    }
    int value = dev->mute ? 0 : dev->percent;
    int same_dev =
        sv->osd_seen[k].valid && strcmp(sv->osd_seen[k].name, dev->name) == 0;
    int moved = same_dev && sv->osd_seen[k].value != value;
    snprintf(sv->osd_seen[k].name, sizeof sv->osd_seen[k].name, "%s",
             dev->name);
    sv->osd_seen[k].value = value;
    sv->osd_seen[k].valid = 1;
    /* a new default device isn't a change of volume; a widget's own
     * change is already on screen */
    if (!moved || (sv->volume_cmd_at && now - sv->volume_cmd_at < 1500)) {
      continue;
    }
    CTUI_WM_OSD_ARGS args = {.ints = {value, 100}, .int_count = 1};
    ctui_wm_osd_call(&sv->osd, k ? "microphoneVolumeChanged" : "volumeChanged",
                     &args, now);
  }
}

static void plasma_action(CTUI_WM_PLASMA_ACTION a, void *userdata) {
  SUPER *sv = userdata;
  if (a == CTUI_WM_PLASMA_LAUNCHER && sv->launcher_on) {
    ctui_wm_super_kbd_popup_toggle(sv, &sv->launch_pop, 1);
  } else if (a == CTUI_WM_PLASMA_CLIPBOARD && sv->clip_on) {
    ctui_wm_super_kbd_popup_toggle(sv, &sv->clip_pop, 1);
  }
}

/* holds plasmashell's name while any service plasmashell used to provide
 * is on, and takes over the shortcuts of the ones that are */
void ctui_wm_super_plasma_apply(SUPER *sv) {
  int want = sv->osd_on || sv->launcher_on || sv->clip_on;
  if (want && !sv->plasma_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_plasma_init(&sv->plasma);
    sv->plasma.action = plasma_action;
    sv->plasma.userdata = sv;
    ctui_wm_plasma_set(&sv->plasma, sv->launcher_on, sv->clip_on);
    sv->plasma_on = sv->bus && ctui_wm_plasma_bus(&sv->plasma, sv->bus) == 0;
  } else if (!want && sv->plasma_on) {
    ctui_wm_plasma_free(&sv->plasma);
    sv->plasma_on = 0;
  }
  if (sv->plasma_on) {
    ctui_wm_plasma_set(&sv->plasma, sv->launcher_on, sv->clip_on);
  }
}

/* starts/stops/retunes the notification server to match the config */
void ctui_wm_super_notify_apply(SUPER *sv) {
  const CTUI_WM_NOTIFY_CFG *nc = &sv->cfg->notifications;
  if (nc->enabled && !sv->notify_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_notify_init(&sv->notify);
    sv->notify.changed = notify_changed;
    sv->notify.userdata = sv;
    if (sv->bus) {
      ctui_wm_notify_bus(&sv->notify, sv->bus);
    }
    sv->notify_on = 1;
  } else if (!nc->enabled && sv->notify_on) {
    ctui_wm_notify_free(&sv->notify);
    sv->notify_on = 0;
    ctui_wm_super_notify_send(sv, -1);
  }
  sv->notify.timeout_ms = nc->timeout_ms;
  sv->notify.history = nc->history;
}
