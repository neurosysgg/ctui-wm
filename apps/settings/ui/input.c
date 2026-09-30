/* ctui-settings' keys and mouse, handed to what's open or the page
 * shown (settings_internal.h) */
#define _GNU_SOURCE /* PATH_MAX (system.h) */

#include "settings_internal.h"

#include <stdlib.h>

/* --- input --- */

static void enter_page(void) {
  PAGE *p = ctui_wm_settings_cur_page();
  if (p) {
    g_in_page = 1;
    /* the file as it is now: edits by hand, the layout editor's saves */
    char err[256];
    char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
    if (text) {
      ctui_wm_settings_show_all(text, 1);
      free(text);
    }
    if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
      ctui_wm_settings_disp_open();
    }
    ctui_wm_settings_system_read(p->def->kind);
    if (p->def->kind == CTUI_WM_SET_ROWS) {
      ctui_form_focus(&p->form, p->form.focus);
    }
  }
}

static void form_result(PAGE *p, int what) {
  const CTUI_WM_SETTING *s = &p->def->settings[p->form.focus];
  if (what == CTUI_FORM_CHANGED) {
    if (!(s->kind == CTUI_WM_SET_SECTION && !p->rows[p->form.focus].value &&
          ctui_wm_settings_section_off_ask(p, p->form.focus))) {
      ctui_wm_settings_changed(p, p->form.focus);
    }
  } else if (what == CTUI_FORM_PRESSED && s->kind == CTUI_WM_SET_TEXT &&
             ctui_wm_settings_xkb_check(s->check)) {
    ctui_wm_settings_pick_open(p, p->form.focus);
  }
}

int ctui_wm_settings_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (g_dlg.open) {
    ctui_wm_settings_dlg_result(ctui_dialog_key(&g_dlg, kp));
    return 1;
  }
  if (g_pick.open) {
    return ctui_wm_settings_pick_key(kp);
  }
  if (g_box.open) {
    return ctui_wm_settings_box_key(kp);
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }
  if (!g_in_page) {
    if ((kp->type == CTUI_KEY_CHAR && kp->ch == 'q') ||
        (kp->type == CTUI_KEY_ESC && ctui_wm_appshell_esc_quits(&g_sh))) {
      ctui_app_quit();
      return 0;
    }
    if (kp->type == CTUI_KEY_RIGHT || kp->type == CTUI_KEY_TAB) {
      enter_page();
      return 1;
    }
    int what = ctui_tabs_key(&g_side, kp);
    if (what == CTUI_TABS_ACTIVATE) {
      enter_page();
    }
    return what != CTUI_TABS_NONE;
  }
  PAGE *p = ctui_wm_settings_cur_page();
  if (p->def->kind == CTUI_WM_SET_ZONES && g_zlevel > 0) {
    g_status[0] = '\0';
    return ctui_wm_settings_zones_key(kp);
  }
  if (kp->type == CTUI_KEY_ESC) {
    g_in_page = 0;
    return 1;
  }
  if (p->def->kind == CTUI_WM_SET_KEYS) {
    g_status[0] = '\0';
    return ctui_wm_settings_keys_key(kp);
  }
  if (p->def->kind == CTUI_WM_SET_ZONES) {
    g_status[0] = '\0';
    return ctui_wm_settings_zones_key(kp);
  }
  if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
    g_status[0] = '\0';
    return ctui_wm_settings_disp_key(kp);
  }
  if (ctui_wm_settings_live_of(p) >= 0) {
    g_status[0] = '\0';
    return ctui_wm_settings_live_key(ctui_wm_settings_live_of(p), kp);
  }
  if (ctui_wm_settings_system_table(p->def->kind)) {
    g_status[0] = '\0';
    return ctui_wm_settings_system_key(p->def->kind, kp);
  }
  if (p->def->kind == CTUI_WM_SET_LOOK) {
    g_status[0] = '\0';
    return ctui_wm_settings_look_key(kp);
  }
  if (p->def->kind == CTUI_WM_SET_RULES) {
    g_status[0] = '\0';
    return ctui_wm_settings_rules_key(kp);
  }
  int what = ctui_form_key(&p->form, kp);
  form_result(p, what);
  return what != CTUI_FORM_NONE;
}

int ctui_wm_settings_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int held = ctui_scrollbar_held(m); /* a thumb's drag, wherever it went */
  if (g_dlg.open) {
    ctui_wm_settings_dlg_result(ctui_dialog_mouse(&g_dlg, m));
    return 1;
  }
  if (g_pick.open) {
    return ctui_wm_settings_pick_mouse(m);
  }
  if (g_box.open) {
    return ctui_wm_settings_box_mouse(m);
  }
  if (m->col < SIDEBAR && !held) {
    int what = ctui_tabs_mouse(&g_side, &g_side_w, m);
    if (m->action == CTUI_MOUSE_PRESS) {
      g_in_page = 0;
      return 1;
    }
    return what != CTUI_TABS_NONE;
  }
  PAGE *p = ctui_wm_settings_cur_page();
  if (!p) {
    return 0;
  }
  int was = g_in_page;
  if (m->action == CTUI_MOUSE_PRESS) {
    g_in_page = 1;
  }
  if (p->def->kind == CTUI_WM_SET_LOOK) {
    int what = ctui_form_mouse(&g_look.form, &g_form_w, m);
    if (what == CTUI_FORM_CHANGED &&
        g_look.rows[g_look.form.focus].kind != CTUI_FORM_ENTRY) {
      ctui_wm_settings_look_changed(g_look.form.focus);
    }
    return !was || what != CTUI_FORM_NONE;
  }
  if (ctui_wm_settings_system_table(p->def->kind)) {
    CTUI_TABLE *t = ctui_wm_settings_system_table(p->def->kind);
    int what = ctui_table_mouse(t, &g_list_w, m);
    if (what == CTUI_TABLE_ACTIVATE) {
      CTUI_KEYPRESS_EVENT_DATA enter = {.type = CTUI_KEY_ENTER};
      ctui_wm_settings_system_key(p->def->kind, &enter);
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (ctui_wm_settings_live_of(p) >= 0) {
    int k = ctui_wm_settings_live_of(p);
    int what = ctui_table_mouse(&g_lv[k].table, &g_list_w, m);
    ctui_wm_settings_live_fix(k, 1);
    if (what == CTUI_TABLE_ACTIVATE) {
      ctui_wm_settings_live_send(k, "enter");
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
    int what =
        g_om ? ctui_table_mouse(&g_disp_table, &g_list_w, m) : CTUI_TABLE_NONE;
    if (what == CTUI_TABLE_ACTIVATE && g_disp_table.count > 0) {
      ctui_wm_settings_disp_edit(g_disp_table.selected);
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (p->def->kind == CTUI_WM_SET_ZONES) {
    CTUI_TABLE *t = g_zlevel ? &g_widgets_table : &g_zones_table;
    int what = ctui_table_mouse(t, &g_list_w, m);
    if (what == CTUI_TABLE_ACTIVATE && t->count > 0) {
      if (g_zlevel) {
        ctui_wm_settings_zone_into(t->selected);
      } else {
        ctui_wm_settings_zone_open(t->selected);
      }
    } else if (what == CTUI_TABLE_MENU && t->count > 0) {
      ctui_wm_settings_zone_settings(g_zlevel ? g_zone_sel : t->selected);
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (p->def->kind != CTUI_WM_SET_ROWS) {
    int keys = p->def->kind == CTUI_WM_SET_KEYS;
    CTUI_TABLE *t = keys ? &g_keys_table : &g_rules_table;
    int what = ctui_table_mouse(t, &g_list_w, m);
    if (what == CTUI_TABLE_ACTIVATE && t->count > 0) {
      if (keys) {
        const CTUI_WM_KEYS_ITEM *it = &g_keys.items[t->selected];
        ctui_wm_settings_key_action_ask(it->key, it->action, NULL);
      } else {
        ctui_wm_settings_rule_edit(t->selected);
      }
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  int what = ctui_form_mouse(&p->form, &g_form_w, m);
  form_result(p, what);
  return !was || what != CTUI_FORM_NONE;
}
