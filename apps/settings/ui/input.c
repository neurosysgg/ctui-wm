/* ctui-settings' keys and mouse, handed to what's open or the page
 * shown (settings_internal.h) */
#define _GNU_SOURCE /* PATH_MAX (system.h) */

#include "settings_internal.h"

#include <stdlib.h>

/* --- input --- */

static void enter_page(SETTINGS_UI *ui) {
  PAGE *p = ctui_wm_settings_cur_page(ui);
  if (p) {
    ui->in_page = 1;
    /* the file as it is now: edits by hand, the layout editor's saves */
    char err[256];
    char *text = ctui_wm_jsonedit_load(ui->sh.config, err, sizeof err);
    if (text) {
      ctui_wm_settings_show_all(ui, text, 1);
      free(text);
    }
    if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
      ctui_wm_settings_disp_open(ui);
    }
    ctui_wm_settings_system_read(ui, p->def->kind);
    if (p->def->kind == CTUI_WM_SET_ROWS) {
      ctui_form_focus(&p->form, p->form.focus);
    }
  }
}

static void form_result(SETTINGS_UI *ui, PAGE *p, int what) {
  const CTUI_WM_SETTING *s = &p->def->settings[p->form.focus];
  if (what == CTUI_FORM_CHANGED) {
    if (!(s->kind == CTUI_WM_SET_SECTION && !p->rows[p->form.focus].value &&
          ctui_wm_settings_section_off_ask(ui, p, p->form.focus))) {
      ctui_wm_settings_changed(ui, p, p->form.focus);
    }
  } else if (what == CTUI_FORM_PRESSED && s->kind == CTUI_WM_SET_TEXT &&
             ctui_wm_settings_xkb_check(s->check)) {
    ctui_wm_settings_pick_open(ui, p, p->form.focus);
  }
}

int ctui_wm_settings_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  SETTINGS_UI *ui = SETTINGS_UI_OF(self, side_w);
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (ui->dlg.open) {
    ctui_wm_settings_dlg_result(ui, ctui_dialog_key(&ui->dlg, kp));
    return 1;
  }
  if (ui->pick.open) {
    return ctui_wm_settings_pick_key(ui, kp);
  }
  if (ui->box.open) {
    return ctui_wm_settings_box_key(ui, kp);
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }
  if (!ui->in_page) {
    if ((kp->type == CTUI_KEY_CHAR && kp->ch == 'q') ||
        (kp->type == CTUI_KEY_ESC && ctui_wm_appshell_esc_quits(&ui->sh))) {
      ctui_app_quit();
      return 0;
    }
    if (kp->type == CTUI_KEY_RIGHT || kp->type == CTUI_KEY_TAB) {
      enter_page(ui);
      return 1;
    }
    int what = ctui_tabs_key(&ui->side, kp);
    if (what == CTUI_TABS_ACTIVATE) {
      enter_page(ui);
    }
    return what != CTUI_TABS_NONE;
  }
  PAGE *p = ctui_wm_settings_cur_page(ui);
  if (p->def->kind == CTUI_WM_SET_ZONES && ui->zlevel > 0) {
    ui->status[0] = '\0';
    return ctui_wm_settings_zones_key(ui, kp);
  }
  /* Esc leaves the page, but first closes a choice's list on it */
  if (kp->type == CTUI_KEY_ESC &&
      !ctui_form_list_open(p->def->kind == CTUI_WM_SET_LOOK ? &ui->look.form
                                                            : &p->form)) {
    ui->in_page = 0;
    return 1;
  }
  if (p->def->kind == CTUI_WM_SET_KEYS) {
    ui->status[0] = '\0';
    return ctui_wm_settings_keys_key(ui, kp);
  }
  if (p->def->kind == CTUI_WM_SET_ZONES) {
    ui->status[0] = '\0';
    return ctui_wm_settings_zones_key(ui, kp);
  }
  if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
    ui->status[0] = '\0';
    return ctui_wm_settings_disp_key(ui, kp);
  }
  if (ctui_wm_settings_live_of(p) >= 0) {
    ui->status[0] = '\0';
    return ctui_wm_settings_live_key(ui, ctui_wm_settings_live_of(p), kp);
  }
  if (ctui_wm_settings_system_table(ui, p->def->kind)) {
    ui->status[0] = '\0';
    return ctui_wm_settings_system_key(ui, p->def->kind, kp);
  }
  if (p->def->kind == CTUI_WM_SET_LOOK) {
    ui->status[0] = '\0';
    return ctui_wm_settings_look_key(ui, kp);
  }
  if (p->def->kind == CTUI_WM_SET_RULES) {
    ui->status[0] = '\0';
    return ctui_wm_settings_rules_key(ui, kp);
  }
  int what = ctui_form_key(&p->form, kp);
  form_result(ui, p, what);
  return what != CTUI_FORM_NONE;
}

/* the page's list, as the mouse handler below finds it (NULL: a form) */
static CTUI_TABLE *page_table(SETTINGS_UI *ui, const PAGE *p) {
  if (p->def->kind == CTUI_WM_SET_LOOK || p->def->kind == CTUI_WM_SET_ROWS) {
    return NULL;
  }
  if (ctui_wm_settings_system_table(ui, p->def->kind)) {
    return ctui_wm_settings_system_table(ui, p->def->kind);
  }
  if (ctui_wm_settings_live_of(p) >= 0) {
    return &ui->lv[ctui_wm_settings_live_of(p)].table;
  }
  if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
    return ui->om ? &ui->disp_table : NULL;
  }
  if (p->def->kind == CTUI_WM_SET_ZONES) {
    return ui->zlevel ? &ui->widgets_table : &ui->zones_table;
  }
  return p->def->kind == CTUI_WM_SET_KEYS ? &ui->keys_table : &ui->rules_table;
}

/* the pointer moved, no button held: what's under it lit and its shape
 * said; 1 if something lit changed */
static int hover(SETTINGS_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  if (ui->dlg.open) {
    return ctui_dialog_mouse(&ui->dlg, m) != CTUI_DIALOG_NONE;
  }
  if (ui->pick.open || ui->box.open) {
    return 0;
  }
  int changed = ctui_tabs_mouse(&ui->side, &ui->side_w, m) == CTUI_TABS_HOVER;
  PAGE *p = ctui_wm_settings_cur_page(ui);
  if (!p) {
    return changed;
  }
  CTUI_TABLE *t = page_table(ui, p);
  if (t) {
    return changed | (ctui_table_mouse(t, &ui->list_w, m) == CTUI_TABLE_HOVER);
  }
  CTUI_FORM *f = p->def->kind == CTUI_WM_SET_LOOK ? &ui->look.form : &p->form;
  return changed | (ctui_form_mouse(f, &ui->form_w, m) == CTUI_FORM_HOVER);
}

int ctui_wm_settings_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  SETTINGS_UI *ui = SETTINGS_UI_OF(self, side_w);
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (ctui_wm_appshell_hovering(m) && !ctui_scrollbar_held(m)) {
    return hover(ui, m);
  }
  int held = ctui_scrollbar_held(m); /* a thumb's drag, wherever it went */
  if (ui->dlg.open) {
    ctui_wm_settings_dlg_result(ui, ctui_dialog_mouse(&ui->dlg, m));
    return 1;
  }
  if (ui->pick.open) {
    return ctui_wm_settings_pick_mouse(ui, m);
  }
  if (ui->box.open) {
    return ctui_wm_settings_box_mouse(ui, m);
  }
  if (m->col < SIDEBAR && !held) {
    int what = ctui_tabs_mouse(&ui->side, &ui->side_w, m);
    if (m->action == CTUI_MOUSE_PRESS) {
      ui->in_page = 0;
      return 1;
    }
    return what != CTUI_TABS_NONE;
  }
  PAGE *p = ctui_wm_settings_cur_page(ui);
  if (!p) {
    return 0;
  }
  int was = ui->in_page;
  if (m->action == CTUI_MOUSE_PRESS) {
    ui->in_page = 1;
  }
  if (p->def->kind == CTUI_WM_SET_LOOK) {
    int what = ctui_form_mouse(&ui->look.form, &ui->form_w, m);
    if (what == CTUI_FORM_CHANGED &&
        ui->look.rows[ui->look.form.focus].kind != CTUI_FORM_ENTRY) {
      ctui_wm_settings_look_changed(ui, ui->look.form.focus);
    }
    return !was || what != CTUI_FORM_NONE;
  }
  if (ctui_wm_settings_system_table(ui, p->def->kind)) {
    CTUI_TABLE *t = ctui_wm_settings_system_table(ui, p->def->kind);
    int what = ctui_table_mouse(t, &ui->list_w, m);
    if (what == CTUI_TABLE_ACTIVATE) {
      CTUI_KEYPRESS_EVENT_DATA enter = {.type = CTUI_KEY_ENTER};
      ctui_wm_settings_system_key(ui, p->def->kind, &enter);
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (ctui_wm_settings_live_of(p) >= 0) {
    int k = ctui_wm_settings_live_of(p);
    int what = ctui_table_mouse(&ui->lv[k].table, &ui->list_w, m);
    ctui_wm_settings_live_fix(ui, k, 1);
    if (what == CTUI_TABLE_ACTIVATE) {
      ctui_wm_settings_live_send(ui, k, "enter");
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
    int what = ui->om ? ctui_table_mouse(&ui->disp_table, &ui->list_w, m)
                      : CTUI_TABLE_NONE;
    if (what == CTUI_TABLE_ACTIVATE && ui->disp_table.count > 0) {
      ctui_wm_settings_disp_edit(ui, ui->disp_table.selected);
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (p->def->kind == CTUI_WM_SET_ZONES) {
    CTUI_TABLE *t = ui->zlevel ? &ui->widgets_table : &ui->zones_table;
    int what = ctui_table_mouse(t, &ui->list_w, m);
    if (what == CTUI_TABLE_ACTIVATE && t->count > 0) {
      if (ui->zlevel) {
        ctui_wm_settings_zone_into(ui, t->selected);
      } else {
        ctui_wm_settings_zone_open(ui, t->selected);
      }
    } else if (what == CTUI_TABLE_MENU && t->count > 0) {
      ctui_wm_settings_zone_settings(ui,
                                     ui->zlevel ? ui->zone_sel : t->selected);
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (p->def->kind != CTUI_WM_SET_ROWS) {
    int keys = p->def->kind == CTUI_WM_SET_KEYS;
    CTUI_TABLE *t = keys ? &ui->keys_table : &ui->rules_table;
    int what = ctui_table_mouse(t, &ui->list_w, m);
    if (what == CTUI_TABLE_ACTIVATE && t->count > 0) {
      if (keys) {
        const CTUI_WM_KEYS_ITEM *it = &ui->keys.items[t->selected];
        ctui_wm_settings_key_action_ask(ui, it->key, it->action, NULL);
      } else {
        ctui_wm_settings_rule_edit(ui, t->selected);
      }
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  int what = ctui_form_mouse(&p->form, &ui->form_w, m);
  form_result(ui, p, what);
  return !was || what != CTUI_FORM_NONE;
}
