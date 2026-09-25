/* the clipboard history */
#define _GNU_SOURCE

#include "super/super_internal.h"

/* --- the clipboard history --- */

/* after a change, the history file is written this much later */
#define CTUI_WM_CLIP_SAVE_MS 1000

void ctui_wm_super_clip_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_clipboard_json(&sv->clip, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "clipboard", b.s);
    ctui_wm_hub_broadcast(sv->hub, "clippopup", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void clip_changed(CTUI_WM_CLIPBOARD *c, void *userdata) {
  SUPER *sv = userdata;
  if (c->dirty && !sv->clip_save_at) {
    sv->clip_save_at = ctui_wm_super_now_ms() + CTUI_WM_CLIP_SAVE_MS;
  }
  ctui_wm_super_clip_send(sv, -1);
}

/* an entry was picked (or the DBus set/cleared the contents) */
static void clip_own(CTUI_WM_CLIPBOARD *c, const char *text, size_t len,
                     void *userdata) {
  (void)c;
  SUPER *sv = userdata;
  ctui_wm_wlclip_set(&sv->wlclip, text, len);
}

static void clip_got(CTUI_WM_WLCLIP *w, const char *text, size_t len,
                     void *userdata) {
  (void)w;
  SUPER *sv = userdata;
  if (text) {
    ctui_wm_clipboard_add(&sv->clip, text, len);
  } else {
    ctui_wm_clipboard_foreign(&sv->clip);
  }
}

/* klipper's "prevent empty clipboard": when the owner of the clipboard
 * exits, its content would be gone -- put the newest entry back */
static void clip_emptied(CTUI_WM_WLCLIP *w, void *userdata) {
  (void)w;
  SUPER *sv = userdata;
  if (sv->clip.count > 0) {
    ctui_log(E_INF, "[CTUI_WM:CLIP] - clipboard emptied; restoring the "
                    "newest entry\n");
    ctui_wm_clipboard_select(&sv->clip, sv->clip.items[0].id);
  } else {
    ctui_wm_clipboard_foreign(&sv->clip);
  }
}

static void clip_dbus_popup(CTUI_WM_CLIPBOARD *c, void *userdata) {
  (void)c;
  SUPER *sv = userdata;
  ctui_wm_super_kbd_popup_toggle(sv, &sv->clip_pop, 0);
}

void ctui_wm_super_clip_save_now(SUPER *sv) {
  sv->clip_save_at = 0;
  if (sv->clip.dirty) {
    ctui_wm_clipboard_save(&sv->clip);
  }
}

/* starts/stops/retunes the clipboard history to match the config */
void ctui_wm_super_clip_apply(SUPER *sv) {
  const CTUI_WM_CLIPBOARD_CFG *cc = &sv->cfg->clipboard;
  if (cc->enabled && !sv->clip_on) {
    ctui_wm_clipboard_init(&sv->clip);
    sv->clip.changed = clip_changed;
    sv->clip.own = clip_own;
    sv->clip.popup = clip_dbus_popup;
    sv->clip.userdata = sv;
    sv->clip.history = cc->history;
    if (cc->save) {
      char path[4096 + 32];
      snprintf(path, sizeof path, "%s/clipboard.json", sv->state_dir);
      sv->clip.path = strdup(path);
      ctui_wm_clipboard_load(&sv->clip);
    }
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    if (sv->bus) {
      ctui_wm_clipboard_bus(&sv->clip, sv->bus);
    }
    sv->wlclip = (CTUI_WM_WLCLIP){
        .got = clip_got, .emptied = clip_emptied, .userdata = sv};
    ctui_wm_wlclip_open(&sv->wlclip);
    sv->clip_on = 1;
  } else if (!cc->enabled && sv->clip_on) {
    ctui_wm_super_clip_save_now(sv);
    ctui_wm_wlclip_close(&sv->wlclip);
    ctui_wm_clipboard_free(&sv->clip);
    sv->clip_on = 0;
    ctui_wm_super_clip_send(sv, -1);
    return;
  }
  if (!sv->clip_on) {
    return;
  }
  ctui_wm_clipboard_set_history(&sv->clip, cc->history);
  if (!cc->save && sv->clip.path) {
    free(sv->clip.path);
    sv->clip.path = NULL;
  } else if (cc->save && !sv->clip.path) {
    char path[4096 + 32];
    snprintf(path, sizeof path, "%s/clipboard.json", sv->state_dir);
    sv->clip.path = strdup(path);
    sv->clip.dirty = 1;
    ctui_wm_super_clip_save_now(sv);
  }
}

void ctui_wm_super_clip_command(SUPER *sv, int client,
                                const CTUI_WM_JSON *msg) {
  (void)client;
  if (!sv->clip_on) {
    return;
  }
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  unsigned id = (unsigned)ctui_wm_json_num(ctui_wm_json_get(msg, "id"), 0);
  if (strcmp(action, "select") == 0) {
    ctui_wm_clipboard_select(&sv->clip, id);
  } else if (strcmp(action, "remove") == 0) {
    ctui_wm_clipboard_remove(&sv->clip, id);
  } else if (strcmp(action, "clear") == 0) {
    ctui_wm_clipboard_clear(&sv->clip);
  } else if (strcmp(action, "popup") == 0) {
    ctui_wm_super_kbd_popup_toggle(sv, &sv->clip_pop, 1);
  }
  /* "close": the popup is going; its hangup says the same */
}
