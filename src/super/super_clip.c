/* the clipboard history */
#define _GNU_SOURCE

#include "super/super_internal.h"

/* --- the clipboard history --- */

/* after a change, the history file is written this much later */
#define CTUI_WM_CLIP_SAVE_MS 1000

void ctui_wm_super_clip_send(SUPER *super, int client) {
  CTUI_BUF buf = {0};
  ctui_wm_clipboard_json(&super->clip, &buf);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "clipboard", buf.s);
    ctui_wm_hub_broadcast(super->hub, "clippopup", buf.s);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

static void clip_changed(CTUI_WM_CLIPBOARD *clipboard, void *userdata) {
  SUPER *super = userdata;
  if (clipboard->dirty && !super->clip_save_at) {
    super->clip_save_at = ctui_wm_super_now_ms() + CTUI_WM_CLIP_SAVE_MS;
  }

  ctui_wm_super_clip_send(super, -1);
}

/* an entry was picked (or the DBus set/cleared the contents) */
static void clip_own(CTUI_WM_CLIPBOARD *clipboard, const char *text, size_t len,
                     void *userdata) {
  (void)clipboard;
  SUPER *super = userdata;

  ctui_wm_wlclip_set(&super->wlclip, text, len);
}

static void clip_got(CTUI_WM_WLCLIP *clip, const char *text, size_t len,
                     void *userdata) {
  (void)clip;
  SUPER *super = userdata;

  if (text) {
    ctui_wm_clipboard_add(&super->clip, text, len);
  }

  else {
    ctui_wm_clipboard_foreign(&super->clip);
  }
}

/* klipper's "prevent empty clipboard": when the owner of the clipboard
 * exits, its content would be gone -- put the newest entry back */
static void clip_emptied(CTUI_WM_WLCLIP *clip, void *userdata) {
  (void)clip;
  SUPER *super = userdata;

  if (super->clip.count > 0) {
    ctui_log(E_INF, "[CTUI_WM:CLIP] - clipboard emptied; restoring the "
                    "newest entry\n");
    ctui_wm_clipboard_select(&super->clip, super->clip.items[0].id);
  }

  else {
    ctui_wm_clipboard_foreign(&super->clip);
  }
}

static void clip_dbus_popup(CTUI_WM_CLIPBOARD *clipboard, void *userdata) {
  (void)clipboard;
  SUPER *super = userdata;

  ctui_wm_super_kbd_popup_toggle(super, &super->clip_pop, 0);
}

void ctui_wm_super_clip_save_now(SUPER *super) {
  super->clip_save_at = 0;
  if (super->clip.dirty) {
    ctui_wm_clipboard_save(&super->clip);
  }
}

/* starts/stops/retunes the clipboard history to match the config */
void ctui_wm_super_clip_apply(SUPER *super) {
  const CTUI_WM_CLIPBOARD_CFG *cc = &super->cfg->clipboard;
  if (cc->enabled && !super->clip_on) {
    ctui_wm_clipboard_init(&super->clip);
    super->clip.changed = clip_changed;
    super->clip.own = clip_own;
    super->clip.popup = clip_dbus_popup;
    super->clip.userdata = super;
    super->clip.history = cc->history;

    if (cc->save) {
      char path[4096 + 32];
      snprintf(path, sizeof path, "%s/clipboard.json", super->state_dir);
      super->clip.path = strdup(path);
      ctui_wm_clipboard_load(&super->clip);
    }

    if (!super->bus) {
      super->bus = ctui_wm_bus_open();
    }

    if (super->bus) {
      ctui_wm_clipboard_bus(&super->clip, super->bus);
    }

    super->wlclip = (CTUI_WM_WLCLIP){
        .got = clip_got, .emptied = clip_emptied, .userdata = super};
    ctui_wm_wlclip_open(&super->wlclip);
    super->clip_on = 1;
  }

  else if (!cc->enabled && super->clip_on) {
    ctui_wm_super_clip_save_now(super);
    ctui_wm_wlclip_close(&super->wlclip);
    ctui_wm_clipboard_free(&super->clip);
    super->clip_on = 0;
    ctui_wm_super_clip_send(super, -1);

    return;
  }

  if (!super->clip_on) {
    return;
  }

  ctui_wm_clipboard_set_history(&super->clip, cc->history);
  if (!cc->save && super->clip.path) {
    free(super->clip.path);
    super->clip.path = NULL;
  }

  else if (cc->save && !super->clip.path) {
    char path[4096 + 32];
    snprintf(path, sizeof path, "%s/clipboard.json", super->state_dir);
    super->clip.path = strdup(path);
    super->clip.dirty = 1;
    ctui_wm_super_clip_save_now(super);
  }
}

void ctui_wm_super_clip_command(SUPER *super, int client,
                                const CTUI_JSON *msg) {
  (void)client;
  if (!super->clip_on) {
    return;
  }

  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  unsigned id = ctui_json_uint(ctui_json_get(msg, "id"), 0);

  if (strcmp(action, "select") == 0) {
    ctui_wm_clipboard_select(&super->clip, id);
  }

  else if (strcmp(action, "remove") == 0) {
    ctui_wm_clipboard_remove(&super->clip, id);
  }

  else if (strcmp(action, "clear") == 0) {
    ctui_wm_clipboard_clear(&super->clip);
  }

  else if (strcmp(action, "popup") == 0) {
    ctui_wm_super_kbd_popup_toggle(super, &super->clip_pop, 1);
  }
  /* "close": the popup is going; its hangup says the same */
}
