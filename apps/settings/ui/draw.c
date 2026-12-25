/* ctui-settings' layout and drawing: the sidebar, the page, the status
 * line (settings_internal.h) */
#define _GNU_SOURCE /* PATH_MAX (system.h) */

#include "settings_internal.h"

#include "look/drawn.h"

#include <stdio.h>

/* --- layout and drawing --- */

void ctui_wm_settings_side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 1;
  self->w = SIDEBAR;
  self->h = comp->rows - 2;
}

void ctui_wm_settings_rule_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = SIDEBAR;
  self->y = 0;
  self->w = 1;
  self->h = comp->rows - 1;
}

void ctui_wm_settings_page_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = SIDEBAR + 2;
  self->y = 0;
  self->w = comp->cols - SIDEBAR - 2;
  self->h = comp->rows - 1;
}

void ctui_wm_settings_form_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = SIDEBAR + 2;
  self->y = HEADER;
  self->w = comp->cols - SIDEBAR - 3;
  self->h = comp->rows - 1 - HEADER;
}

void ctui_wm_settings_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_settings_full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

void ctui_wm_settings_rule_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  SETTINGS_UI *ui = self->widget_data;
  if (ctui_wm_appshell_splitter(self, comp, 0, 0, self->h, ui->sh.style.bg)) {
    return;
  }

  for (int r = 0; r < self->h; r++) {
    ctui_widget_putc(self, comp, r, 0, 0x2502,
                     ui->in_page ? ui->sh.style.dim_fg : ui->sh.style.title_fg,
                     ui->sh.style.bg);
  }
}

void ctui_wm_settings_page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  SETTINGS_UI *ui = self->widget_data;
  PAGE *page = ctui_wm_settings_cur_page(ui);

  if (!page) {
    return;
  }

  ctui_widget_puts_cut(self, comp, 0, 0, page->def->title, self->w,
                       ui->sh.style.title_fg, ui->sh.style.bg);
  ctui_widget_puts_cut(self, comp, 1, 0, page->def->about, self->w,
                       ui->sh.style.dim_fg, ui->sh.style.bg);

  if (page->def->kind == CTUI_WM_SET_LOOK) {
    if (!ui->look.read) {
      ctui_wm_settings_look_read(ui);
    }

    ui->form_w.widget_data = &ui->look.form;
    ctui_widget_init(&ui->form_w, comp);
    ctui_widget_dispatch_render(&ui->form_w, comp);

    return;
  }

  CTUI_TABLE *st = ctui_wm_settings_system_table(ui, page->def->kind);
  if (st) {
    int slot = page->def->kind == CTUI_WM_SET_DEFAULTS    ? 0
               : page->def->kind == CTUI_WM_SET_AUTOSTART ? 1
                                                          : 2;
    if (!ui->sys.shown[slot]) {
      ui->sys.shown[slot] = 1;
      ctui_wm_settings_system_read(ui, page->def->kind);
    }

    if (page->def->kind == CTUI_WM_SET_TIME && !ui->time_ok) {
      ctui_widget_puts_cut(self, comp, HEADER, 0,
                           "timedatectl didn't answer (no systemd here?).",
                           self->w, ui->sh.style.dim_fg, ui->sh.style.bg);
      return;
    }

    ui->list_w.widget_data = st;
    ctui_widget_init(&ui->list_w, comp);
    ctui_widget_dispatch_render(&ui->list_w, comp);

    return;
  }

  int live_kind = ctui_wm_settings_live_of(page);
  if (live_kind >= 0) {
    ctui_wm_settings_live_start(ui, live_kind);
    const CTUI_WM_LIVE *live = &ui->lv[live_kind].live;
    const char *why = NULL;
    char off[160];

    if (!ctui_wm_hubconn_connected(&ui->lv[live_kind].conn)) {
      why = "ctui-wm isn't running here: this page shows its services. "
            "o: the full tool.";
    }

    else if (!live->got || !live->loaded) {
      snprintf(off, sizeof off,
               "Nothing yet: \"%s\" is off (Services), or still starting. "
               "o: the full tool.",
               ctui_wm_live_service(live_kind));
      why = off;
    }

    else if (live_kind == CTUI_WM_LIVE_MOUSE && live->count == 0) {
      why = "No Logitech mouse: \"mouse\" is off (Services), or it's been "
            "asleep since ctui-wm started (move it).";
    }

    if (why) {
      ctui_widget_puts_cut(self, comp, HEADER, 0, why, self->w,
                           ui->sh.style.dim_fg, ui->sh.style.bg);
      return;
    }

    ui->lv[live_kind].live.drawn = ctui_drawn_on();
    ui->list_w.widget_data = &ui->lv[live_kind].table;
    ctui_widget_init(&ui->list_w, comp);
    ctui_widget_dispatch_render(&ui->list_w, comp);
    ctui_wm_settings_live_controls(&ui->list_w, comp);

    return;
  }

  if (page->def->kind == CTUI_WM_SET_DISPLAYS) {
    if (!ui->om && !ui->om_err[0]) {
      ctui_wm_settings_disp_open(ui); /* first shown */
    }

    if (!ui->om) {
      ctui_widget_puts_cut(self, comp, HEADER, 0, ui->om_err, self->w,
                           ui->sh.style.error_fg, ui->sh.style.bg);
      return;
    }

    ui->list_w.widget_data = &ui->disp_table;
    ctui_widget_init(&ui->list_w, comp);
    ctui_widget_dispatch_render(&ui->list_w, comp);

    return;
  }

  if (page->def->kind == CTUI_WM_SET_ZONES) {
    ui->list_w.widget_data = ui->zlevel ? &ui->widgets_table : &ui->zones_table;
    if (ui->zlevel) {
      char crumb[256];
      ctui_wm_settings_zone_crumb(ui, crumb, sizeof crumb);
      ctui_widget_puts_cut(self, comp, 2, 0, crumb, self->w,
                           ui->sh.style.title_fg, ui->sh.style.bg);
    }

    ctui_widget_init(&ui->list_w, comp);
    ctui_widget_dispatch_render(&ui->list_w, comp);
    return;
  }

  if (page->def->kind != CTUI_WM_SET_ROWS) {
    ui->list_w.widget_data = page->def->kind == CTUI_WM_SET_KEYS
                                 ? &ui->keys_table
                                 : &ui->rules_table;
    ctui_widget_init(&ui->list_w, comp);
    ctui_widget_dispatch_render(&ui->list_w, comp);

    if (page->def->kind == CTUI_WM_SET_RULES && ui->rules.count == 0) {
      ctui_widget_puts_cut(self, comp, HEADER + 2, 0,
                           "No rules: every window gets the defaults. a: a "
                           "new one.",
                           self->w, ui->sh.style.dim_fg, ui->sh.style.bg);
    }

    return;
  }

  ui->form_w.widget_data = &page->form;
  ctui_widget_init(&ui->form_w, comp);
  ctui_widget_dispatch_render(&ui->form_w, comp);
}

void ctui_wm_settings_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  SETTINGS_UI *ui = self->widget_data;
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const char *text = ui->status;

  if (!*text) {
    PAGE *page = ctui_wm_settings_cur_page(ui);
    text =
        !ui->in_page   ? "up/down: a page · enter: into it · q: quit"
        : ui->box.open ? "tab, up/down: a field · left/right: a choice · esc: "
                         "cancel"
        : page && page->def->kind == CTUI_WM_SET_SOUND
            ? "enter: the default · ←/→: volume · m: mute · o: the mixer "
              "(wiremix, pavucontrol) · esc: back"
        : page && page->def->kind == CTUI_WM_SET_NETWORK
            ? "enter: connect/disconnect · s: scan · w: Wi-Fi on/off · f: "
              "forget · o: nmtui · esc: back"
        : page && page->def->kind == CTUI_WM_SET_LOOK
            ? "left/right: a choice (set at once) · enter in a font: set it "
              "· o: nwg-look / qt6ct · esc: back"
        : page && page->def->kind == CTUI_WM_SET_DEFAULTS
            ? "enter: pick the app · esc: back"
        : page && page->def->kind == CTUI_WM_SET_AUTOSTART
            ? "enter, space: on/off (from the next login) · esc: back"
        : page && page->def->kind == CTUI_WM_SET_TIME
            ? "enter: pick the time zone / network time on/off (asks for "
              "the password) · g: look again · esc: back"
        : page && page->def->kind == CTUI_WM_SET_POWER
            ? "enter: that profile / sleep blocked or not · ←/→: brightness "
              "· esc: back"
        : page && page->def->kind == CTUI_WM_SET_MOUSE
            ? "←/→: step it · enter: the next preset / rate / level, or "
              "ctui-wm's settings / the mouse's profile · esc: back"
        : page && page->def->kind == CTUI_WM_SET_BLUETOOTH
            ? "enter: connect/disconnect/pair · s: look for devices · p: "
              "on/off · r: remove · o: bluetui · esc: back"
        : page && page->def->kind == CTUI_WM_SET_DISPLAYS
            ? "enter: change (tried, then kept or not) · s: save as it is · "
              "d: out of the config · g: look again · esc: back"
        : page && page->def->kind == CTUI_WM_SET_ZONES && !ui->zlevel
            ? "enter: its widgets · e: its settings · a/d: a new zone / "
              "delete it · A/D: a new screen / delete it · l: the layout "
              "editor · esc: back"
        : page && page->def->kind == CTUI_WM_SET_ZONES
            ? "a: add · d: remove · [ ]: move · s: size · o: its own "
              "settings · enter: into a row or column · e: the zone's "
              "settings · esc: up"
        : page && page->def->kind == CTUI_WM_SET_KEYS
            ? "enter: change · a: a new key · d: unbind · r: back to the "
              "default · esc: back"
        : page && page->def->kind == CTUI_WM_SET_RULES
            ? "enter: change · a: a new rule · d: delete · [ ]: move up/down "
              "(the first rule saying a thing wins) · esc: back"
        : page && ctui_wm_settings_layout_row(page) >= 0
            ? "changes are saved as you make them · enter on a keyboard "
              "row: a list to pick from · esc: back"
            : "changes are saved as you make them · esc: back";
  }

  ctui_widget_puts_cut(self, comp, 0, 1, text, self->w - 1,
                       ui->status_err ? ui->sh.style.error_fg
                                      : ui->sh.style.dim_fg,
                       ui->sh.style.bg);
}
