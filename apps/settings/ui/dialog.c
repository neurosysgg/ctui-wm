/* ctui-settings' dialog, and the boxes over a page: a form in a box (a
 * rule, a zone's settings) (settings_internal.h) */
#define _GNU_SOURCE /* PATH_MAX (system.h) */

#include "settings_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- the dialog --- */

/* the dialog: one question at a time; done(pick) gets the button picked,
 * -1 for Esc */

/* opens the dialog; buttons NULL-terminated, focus the one Enter picks */
void ctui_wm_settings_dialog_open(SETTINGS_UI *ui, const char *title,
                                  void (*done)(SETTINGS_UI *ui, int), int focus,
                                  ...) {
  snprintf(ui->dlg_title, sizeof ui->dlg_title, "%s", title);
  ui->dlg.title = ui->dlg_title;
  ui->dlg.text = ui->dlg_text;
  ui->dlg.entry = NULL;
  ui->dlg.progress = -1;
  ui->dlg.style = &ui->sh.style;
  ui->dlg.button_count = 0;
  va_list ap;
  va_start(ap, focus);
  const char *buf;

  while ((buf = va_arg(ap, const char *)) &&
         ui->dlg.button_count < CTUI_DIALOG_MAX_BUTTONS) {
    ui->dlg.buttons[ui->dlg.button_count++] = buf;
  }

  va_end(ap);
  ui->dlg.focus = focus;
  ui->dlg.open = 1;
  ui->dlg_done = done;
}

void ctui_wm_settings_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  SETTINGS_UI *ui = SETTINGS_UI_OF(self, dlg_w);
  if (ui->dlg.open) {
    ctui_dialog_render(self, comp);
  }
}

void ctui_wm_settings_dlg_result(SETTINGS_UI *ui, int what) {
  if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
    void (*done)(SETTINGS_UI *, int) = ui->dlg_done;
    ui->dlg_done = NULL;

    if (done) {
      done(ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
    }
  }
}

/* turning a section off takes what's in it along: asked first when
 * there's something */

static void section_off_done(SETTINGS_UI *ui, int pick) {
  if (pick == 0) {
    ui->off.page->rows[ui->off.row].value = 0;
    ctui_wm_settings_changed(ui, ui->off.page, ui->off.row);
  }
}

/* 1 if row i of `page` (a SECTION just switched off) waits for the question */
int ctui_wm_settings_section_off_ask(SETTINGS_UI *ui, PAGE *page, int i) {
  const CTUI_WM_SETTING *setting = &page->def->settings[i];
  char err[256];
  char *text = ctui_wm_jsonedit_load(ui->sh.config, err, sizeof err);
  CTUI_JSON *doc = text ? ctui_json_parse(text, NULL, 0) : NULL;
  int count = ctui_wm_settings_members(doc, setting);

  ctui_json_free(doc);
  free(text);

  if (count == 0) {
    return 0;
  }

  page->rows[i].value = 1; /* until the answer */
  ui->off.page = page;
  ui->off.row = i;
  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "\"%s\" has %d setting%s in the config; turning it off takes "
           "%s out with it (config.json.bak keeps the file as it was, until "
           "the next save).",
           setting->path[0], count, count == 1 ? "" : "s",
           count == 1 ? "it" : "them");
  ctui_wm_settings_dialog_open(ui, "Turn it off?", section_off_done, 1,
                               "Turn off", "Keep it", DLG_END);

  return 1;
}

/* --- a box over the page (the picker, the rule editor) --- */

void ctui_wm_settings_draw_box(SETTINGS_UI *ui, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int x, int y, int w,
                               int h, const char *title, const char *hint) {
  /* the titles come with a space each side, as box drawing wanted */
  char text[256];
  snprintf(text, sizeof text, "%s", title + strspn(title, " "));

  for (size_t len = strlen(text); len && text[len - 1] == ' ';) {
    text[--len] = '\0';
  }

  ctui_wm_appshell_box(&ui->sh, self, comp, y, x, w, h, text, hint);
}

/* the dialog's entry, for a question that takes a text */

/* --- a form in a box over the page (a rule, a zone's settings) --- */

void ctui_wm_settings_box_open(SETTINGS_UI *ui, const char *title,
                               CTUI_FORM_ROW *rows, int count, int save_row,
                               void (*save)(SETTINGS_UI *ui),
                               void (*hints)(SETTINGS_UI *ui)) {
  snprintf(ui->box.title_text, sizeof ui->box.title_text, "%s", title);
  ui->box.title = ui->box.title_text;
  ui->box.form = (CTUI_FORM){
      .rows = rows, .count = count, .drag = -1, .style = &ui->sh.style};
  ui->box.save_row = save_row;
  ui->box.save = save;
  ui->box.hints = hints;
  ctui_form_focus(&ui->box.form, 0);
  ui->box.open = 1;
}

static void box_result(SETTINGS_UI *ui, int what) {
  if (what == CTUI_FORM_PRESSED) {
    if (ui->box.form.focus == ui->box.save_row + 1) {
      ui->box.open = 0;
    }

    else {
      ui->box.save(ui);
    }
  }

  if (ui->box.open && ui->box.hints) {
    ui->box.hints(ui);
  }
}

int ctui_wm_settings_box_key(SETTINGS_UI *ui,
                             const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type == CTUI_KEY_ESC && !ctui_form_list_open(&ui->box.form)) {
    ui->box.open = 0;
    return 1;
  }

  box_result(ui, ctui_form_key(&ui->box.form, keypress));
  return 1;
}

int ctui_wm_settings_box_mouse(SETTINGS_UI *ui,
                               const CTUI_MOUSE_EVENT_DATA *mouse) {
  int inside = mouse->col >= ui->box.x && mouse->col < ui->box.x + ui->box.w &&
               mouse->row >= ui->box.y && mouse->row < ui->box.y + ui->box.h;
  if (inside) {
    /* a click beside it doesn't lose the edits */
    box_result(ui, ctui_form_mouse(&ui->box.form, &ui->box_form_w, mouse));
  }

  return 1;
}

void ctui_wm_settings_box_form_layout(CTUI_WIDGET *self,
                                      CTUI_COMPOSITOR *comp) {
  SETTINGS_UI *ui = SETTINGS_UI_OF(self, box_form_w);
  (void)comp;
  self->x = ui->box.x + 2;
  self->y = ui->box.y + 2;
  self->w = ui->box.w - 4;
  self->h = ui->box.h - 4;
}

void ctui_wm_settings_box_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  SETTINGS_UI *ui = self->widget_data;
  if (!ui->box.open) {
    return;
  }

  ui->box.w = self->w - 8 > 72 ? 72 : self->w - 8;
  ui->box.h = ui->box.form.count + 5; /* the keys in its last row */
  ui->box.x = (self->w - ui->box.w) / 2;
  ui->box.y = self->h > ui->box.h + 4 ? 3 : 0;

  if (ui->box.w < 30 || ui->box.h > self->h) {
    return;
  }

  if (ui->box.hints) {
    ui->box.hints(ui);
  }

  ctui_wm_settings_draw_box(ui, self, comp, ui->box.x, ui->box.y, ui->box.w,
                            ui->box.h, ui->box.title,
                            "enter on save \xc2\xb7 esc cancel");
  ctui_widget_init(&ui->box_form_w, comp);
  ctui_widget_dispatch_render(&ui->box_form_w, comp);
}
