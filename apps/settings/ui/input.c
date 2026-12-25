/* ctui-settings' keys and mouse, handed to what's open or the page
 * shown (settings_internal.h) */
#define _GNU_SOURCE /* PATH_MAX (system.h) */

#include "settings_internal.h"

#include <stdlib.h>

/* --- input --- */

static void enter_page(SETTINGS_UI *ui) {
  PAGE *page = ctui_wm_settings_cur_page(ui);
  if (page) {
    ui->in_page = 1;
    /* the file as it is now: edits by hand, the layout editor's saves */
    char err[256];
    char *text = ctui_wm_jsonedit_load(ui->sh.config, err, sizeof err);

    if (text) {
      ctui_wm_settings_show_all(ui, text, 1);
      free(text);
    }

    if (page->def->kind == CTUI_WM_SET_DISPLAYS) {
      ctui_wm_settings_disp_open(ui);
    }

    ctui_wm_settings_system_read(ui, page->def->kind);
    if (page->def->kind == CTUI_WM_SET_ROWS) {
      ctui_form_focus(&page->form, page->form.focus);
    }
  }
}

static void form_result(SETTINGS_UI *ui, PAGE *page, int what) {
  const CTUI_WM_SETTING *setting = &page->def->settings[page->form.focus];
  if (what == CTUI_FORM_CHANGED) {
    if (!(setting->kind == CTUI_WM_SET_SECTION &&
          !page->rows[page->form.focus].value &&
          ctui_wm_settings_section_off_ask(ui, page, page->form.focus))) {
      ctui_wm_settings_changed(ui, page, page->form.focus);
    }
  }

  else if (what == CTUI_FORM_PRESSED && setting->kind == CTUI_WM_SET_TEXT &&
           ctui_wm_settings_xkb_check(setting->check)) {
    ctui_wm_settings_pick_open(ui, page, page->form.focus);
  }
}

int ctui_wm_settings_on_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  SETTINGS_UI *ui = SETTINGS_UI_OF(self, side_w);
  const CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;

  if (ui->dlg.open) {
    ctui_wm_settings_dlg_result(ui, ctui_dialog_key(&ui->dlg, keypress));
    return 1;
  }

  if (ui->pick.open) {
    return ctui_wm_settings_pick_key(ui, keypress);
  }

  if (ui->box.open) {
    return ctui_wm_settings_box_key(ui, keypress);
  }

  if (keypress->type == CTUI_KEY_CHAR && keypress->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }

  if (!ui->in_page) {
    if ((keypress->type == CTUI_KEY_CHAR && keypress->ch == 'q') ||
        (keypress->type == CTUI_KEY_ESC &&
         ctui_wm_appshell_esc_quits(&ui->sh))) {
      ctui_app_quit();
      return 0;
    }

    if (keypress->type == CTUI_KEY_RIGHT || keypress->type == CTUI_KEY_TAB) {
      enter_page(ui);
      return 1;
    }

    int what = ctui_tabs_key(&ui->side, keypress);
    if (what == CTUI_TABS_ACTIVATE) {
      enter_page(ui);
    }

    return what != CTUI_TABS_NONE;
  }

  PAGE *page = ctui_wm_settings_cur_page(ui);
  if (page->def->kind == CTUI_WM_SET_ZONES && ui->zlevel > 0) {
    ui->status[0] = '\0';
    return ctui_wm_settings_zones_key(ui, keypress);
  }

  /* Esc leaves the page, but first closes a choice's list on it */
  if (keypress->type == CTUI_KEY_ESC &&
      !ctui_form_list_open(page->def->kind == CTUI_WM_SET_LOOK ? &ui->look.form
                                                               : &page->form)) {
    ui->in_page = 0;
    return 1;
  }

  if (page->def->kind == CTUI_WM_SET_KEYS) {
    ui->status[0] = '\0';
    return ctui_wm_settings_keys_key(ui, keypress);
  }

  if (page->def->kind == CTUI_WM_SET_ZONES) {
    ui->status[0] = '\0';
    return ctui_wm_settings_zones_key(ui, keypress);
  }

  if (page->def->kind == CTUI_WM_SET_DISPLAYS) {
    ui->status[0] = '\0';
    return ctui_wm_settings_disp_key(ui, keypress);
  }

  if (ctui_wm_settings_live_of(page) >= 0) {
    ui->status[0] = '\0';
    return ctui_wm_settings_live_key(ui, ctui_wm_settings_live_of(page),
                                     keypress);
  }

  if (ctui_wm_settings_system_table(ui, page->def->kind)) {
    ui->status[0] = '\0';
    return ctui_wm_settings_system_key(ui, page->def->kind, keypress);
  }

  if (page->def->kind == CTUI_WM_SET_LOOK) {
    ui->status[0] = '\0';
    return ctui_wm_settings_look_key(ui, keypress);
  }

  if (page->def->kind == CTUI_WM_SET_RULES) {
    ui->status[0] = '\0';
    return ctui_wm_settings_rules_key(ui, keypress);
  }

  int what = ctui_form_key(&page->form, keypress);
  form_result(ui, page, what);
  return what != CTUI_FORM_NONE;
}

/* the page's list, as the mouse handler below finds it (NULL: a form) */
static CTUI_TABLE *page_table(SETTINGS_UI *ui, const PAGE *page) {
  if (page->def->kind == CTUI_WM_SET_LOOK ||
      page->def->kind == CTUI_WM_SET_ROWS) {
    return NULL;
  }

  if (ctui_wm_settings_system_table(ui, page->def->kind)) {
    return ctui_wm_settings_system_table(ui, page->def->kind);
  }

  if (ctui_wm_settings_live_of(page) >= 0) {
    return &ui->lv[ctui_wm_settings_live_of(page)].table;
  }

  if (page->def->kind == CTUI_WM_SET_DISPLAYS) {
    return ui->om ? &ui->disp_table : NULL;
  }

  if (page->def->kind == CTUI_WM_SET_ZONES) {
    return ui->zlevel ? &ui->widgets_table : &ui->zones_table;
  }

  return page->def->kind == CTUI_WM_SET_KEYS ? &ui->keys_table
                                             : &ui->rules_table;
}

/* the pointer moved, no button held: what's under it lit and its shape
 * said; 1 if something lit changed */
static int hover(SETTINGS_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (ui->dlg.open) {
    return ctui_dialog_mouse(&ui->dlg, mouse) != CTUI_DIALOG_NONE;
  }

  if (ui->pick.open || ui->box.open) {
    return 0;
  }

  int changed =
      ctui_tabs_mouse(&ui->side, &ui->side_w, mouse) == CTUI_TABS_HOVER;
  PAGE *page = ctui_wm_settings_cur_page(ui);

  if (!page) {
    return changed;
  }

  CTUI_TABLE *table = page_table(ui, page);
  if (table) {
    return changed |
           (ctui_table_mouse(table, &ui->list_w, mouse) == CTUI_TABLE_HOVER);
  }

  CTUI_FORM *form =
      page->def->kind == CTUI_WM_SET_LOOK ? &ui->look.form : &page->form;
  return changed |
         (ctui_form_mouse(form, &ui->form_w, mouse) == CTUI_FORM_HOVER);
}

int ctui_wm_settings_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  SETTINGS_UI *ui = SETTINGS_UI_OF(self, side_w);
  const CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (ctui_wm_appshell_hovering(mouse) && !ctui_scrollbar_held(mouse)) {
    return hover(ui, mouse);
  }

  int held = ctui_scrollbar_held(mouse); /* a thumb's drag, wherever it went */
  if (ui->dlg.open) {
    ctui_wm_settings_dlg_result(ui, ctui_dialog_mouse(&ui->dlg, mouse));
    return 1;
  }

  if (ui->pick.open) {
    return ctui_wm_settings_pick_mouse(ui, mouse);
  }

  if (ui->box.open) {
    return ctui_wm_settings_box_mouse(ui, mouse);
  }

  if (mouse->col < SIDEBAR && !held) {
    int what = ctui_tabs_mouse(&ui->side, &ui->side_w, mouse);
    if (mouse->action == CTUI_MOUSE_PRESS) {
      ui->in_page = 0;
      return 1;
    }

    return what != CTUI_TABS_NONE;
  }

  PAGE *page = ctui_wm_settings_cur_page(ui);
  if (!page) {
    return 0;
  }

  int was = ui->in_page;
  if (mouse->action == CTUI_MOUSE_PRESS) {
    ui->in_page = 1;
  }

  if (page->def->kind == CTUI_WM_SET_LOOK) {
    int what = ctui_form_mouse(&ui->look.form, &ui->form_w, mouse);
    if (what == CTUI_FORM_CHANGED &&
        ui->look.rows[ui->look.form.focus].kind != CTUI_FORM_ENTRY) {
      ctui_wm_settings_look_changed(ui, ui->look.form.focus);
    }

    return !was || what != CTUI_FORM_NONE;
  }

  if (ctui_wm_settings_system_table(ui, page->def->kind)) {
    CTUI_TABLE *table = ctui_wm_settings_system_table(ui, page->def->kind);
    int what = ctui_table_mouse(table, &ui->list_w, mouse);

    if (what == CTUI_TABLE_ACTIVATE) {
      CTUI_KEYPRESS_EVENT_DATA enter = {.type = CTUI_KEY_ENTER};
      ctui_wm_settings_system_key(ui, page->def->kind, &enter);
    }

    return !was || what != CTUI_TABLE_NONE;
  }

  if (ctui_wm_settings_live_of(page) >= 0) {
    int slot = ctui_wm_settings_live_of(page);
    int what = ctui_table_mouse(&ui->lv[slot].table, &ui->list_w, mouse);

    ctui_wm_settings_live_fix(ui, slot, 1);
    if (what == CTUI_TABLE_ACTIVATE) {
      ctui_wm_settings_live_send(ui, slot, "enter");
    }

    return !was || what != CTUI_TABLE_NONE;
  }

  if (page->def->kind == CTUI_WM_SET_DISPLAYS) {
    int what = ui->om ? ctui_table_mouse(&ui->disp_table, &ui->list_w, mouse)
                      : CTUI_TABLE_NONE;
    if (what == CTUI_TABLE_ACTIVATE && ui->disp_table.count > 0) {
      ctui_wm_settings_disp_edit(ui, ui->disp_table.selected);
    }

    return !was || what != CTUI_TABLE_NONE;
  }

  if (page->def->kind == CTUI_WM_SET_ZONES) {
    CTUI_TABLE *table = ui->zlevel ? &ui->widgets_table : &ui->zones_table;
    int what = ctui_table_mouse(table, &ui->list_w, mouse);

    if (what == CTUI_TABLE_ACTIVATE && table->count > 0) {
      if (ui->zlevel) {
        ctui_wm_settings_zone_into(ui, table->selected);
      }

      else {
        ctui_wm_settings_zone_open(ui, table->selected);
      }
    }

    else if (what == CTUI_TABLE_MENU && table->count > 0) {
      ctui_wm_settings_zone_settings(ui, ui->zlevel ? ui->zone_sel
                                                    : table->selected);
    }

    return !was || what != CTUI_TABLE_NONE;
  }

  if (page->def->kind != CTUI_WM_SET_ROWS) {
    int keys = page->def->kind == CTUI_WM_SET_KEYS;
    CTUI_TABLE *table = keys ? &ui->keys_table : &ui->rules_table;
    int what = ctui_table_mouse(table, &ui->list_w, mouse);

    if (what == CTUI_TABLE_ACTIVATE && table->count > 0) {
      if (keys) {
        const CTUI_WM_KEYS_ITEM *item = &ui->keys.items[table->selected];
        ctui_wm_settings_key_action_ask(ui, item->key, item->action, NULL);
      }

      else {
        ctui_wm_settings_rule_edit(ui, table->selected);
      }
    }

    return !was || what != CTUI_TABLE_NONE;
  }

  int what = ctui_form_mouse(&page->form, &ui->form_w, mouse);
  form_result(ui, page, what);
  return !was || what != CTUI_FORM_NONE;
}
