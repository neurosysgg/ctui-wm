/* ctui-settings: the desktop's settings, a sidebar of pages (settings.c)
 * over the config, each change written into it in place (jsonedit.h: the
 * user's comments stay) a moment after the last one and the supervisor
 * reloaded over its hub. Runs in any terminal; without ctui-wm it still
 * edits the config (the next start reads it).
 *
 * Keys: up/down pick a page, Enter or right goes into it, Esc back out, q
 * quits from the sidebar; in a page the form's (form.h), and Enter on the
 * keyboard's layout / variant / options opens a list to pick from.
 *
 * The screen is apps/settings/ui/ (settings_internal.h: its shared state):
 * this file sets it up and runs it; rows.c the rows and saving, dialog.c
 * the dialog and the boxes over a page, picker.c the lists to pick from,
 * page_*.c the pages that aren't plain rows, draw.c and input.c the rest. */
#define _GNU_SOURCE /* strncasecmp */

#include "settings_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

PAGE *ctui_wm_settings_cur_page(SETTINGS_UI *ui) {
  int page_at = ui->side_page[ui->side.selected];
  return page_at >= 0 ? &ui->pages[page_at] : NULL;
}

void ctui_wm_settings_status(SETTINGS_UI *ui, int err, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->status, sizeof ui->status, fmt, ap);
  va_end(ap);
  ui->status_err = err;
}

static void usage(FILE *file) {
  fprintf(file, "usage: ctui-settings [--config=PATH] [PAGE]\n"
                "  the desktop's settings; PAGE: the first page shown, by its "
                "title (keyboard,\n  touchpad, ...)\n");
}

int main(int argc, char **argv) {
  static SETTINGS_UI state;
  SETTINGS_UI *ui = &state;

  ui->side = (CTUI_TABS){.items = ui->side_items, .vertical = 1};
  if (ctui_wm_appshell_init(&ui->sh, "settings", &argc, argv) != 0) {
    return 2;
  }

  const char *first = NULL;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
      usage(stdout);
      return 0;
    }

    if (argv[i][0] == '-' || first) {
      usage(stderr);
      return 2;
    }

    first = argv[i];
  }

  char err[512];
  char *text = ctui_wm_jsonedit_load(ui->sh.config, err, sizeof err);

  if (!text) {
    fprintf(stderr, "ctui-settings: %s\n", err);
    return 1;
  }

  if (ctui_wm_xkb_load(&ui->xkb, NULL) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SETTINGS] - no xkb rules list: layouts "
                     "unchecked\n");
  }

  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  ctui_wm_settings_screens(&ui->choices, doc); /* before the rows */
  ctui_json_free(doc);

  /* the sidebar: a heading per group, the pages under it */
  int items = 0;
  const char *group = NULL;

  ui->page_count = ctui_wm_settings_page_count < MAX_PAGES
                       ? ctui_wm_settings_page_count
                       : MAX_PAGES;
  for (int k = 0; k < ui->page_count; k++) {
    PAGE *page = &ui->pages[k];
    page->def = &ctui_wm_settings_pages[k];
    int total = page->def->count; /* <= MAX_ROWS: settings_test checks */

    ctui_wm_settings_rows(&ui->choices, page->def->settings, total, page->rows,
                          page->entries, page->texts);
    for (int i = 0; i < total; i++) {
      page->entries[i].style = &ui->sh.style;
    }

    page->form = (CTUI_FORM){
        .rows = page->rows, .count = total, .drag = -1, .style = &ui->sh.style};
    if (!group || strcmp(group, page->def->group) != 0) {
      group = page->def->group;
      ui->side_page[items] = -1;
      ui->side_items[items++] = (CTUI_TABS_ITEM){.label = group, .heading = 1};
    }

    ui->side_page[items] = k;
    ui->side_items[items++] = (CTUI_TABS_ITEM){.label = page->def->title};
  }

  ui->side.count = items;
  ui->side.style = &ui->sh.style;
  ctui_tabs_select(&ui->side, 0);

  for (int i = 0; first && i < items; i++) {
    if (ui->side_page[i] >= 0 &&
        strncasecmp(ui->side_items[i].label, first, strlen(first)) == 0) {
      ctui_tabs_select(&ui->side, i);
      ui->in_page = 1;
      break;
    }
  }

  ctui_wm_settings_lists_init(ui);
  ctui_wm_settings_system_init(ui);
  ctui_wm_settings_displays_init(ui);
  ctui_wm_settings_zones_init(ui);
  ctui_wm_settings_show_all(ui, text, 0);
  free(text);

  CTUI_GFX_MODE mode = CTUI_GFX_ANSI16;
  int rows;
  int cols;

  /* a ctui-term pane's link when there's one, else the terminal */
  if (ctui_wm_appshell_start(&ui->sh, E_WRN | E_ERR, &mode, &rows, &cols) !=
      0) {
    fprintf(stderr, "ctui-settings: can't set up the terminal\n");
    return 1;
  }

  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);

  ui->side_w = ctui_widget_make(0, 0, 0, 0, &ui->side, ctui_tabs_render,
                                ctui_wm_settings_side_layout);
  ui->rule_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_settings_rule_render,
                                ctui_wm_settings_rule_layout);
  ui->page_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_settings_page_render,
                                ctui_wm_settings_page_layout);
  ui->status_w =
      ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_settings_status_render,
                       ctui_wm_settings_status_layout);
  ui->pick_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_settings_pick_render,
                                ctui_wm_settings_full_layout);
  ui->form_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_form_render,
                                ctui_wm_settings_form_layout);
  ui->pick_table_w =
      ctui_widget_make(0, 0, 0, 0, &ui->pick.table, ctui_table_render,
                       ctui_wm_settings_pick_table_layout);
  ui->dlg_w =
      ctui_widget_make(0, 0, 0, 0, &ui->dlg, ctui_wm_settings_dlg_render,
                       ctui_wm_settings_full_layout);
  ui->list_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_table_render,
                                ctui_wm_settings_form_layout);
  ui->box_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_settings_box_render,
                               ctui_wm_settings_full_layout);
  ui->box_form_w = ctui_widget_make(0, 0, 0, 0, &ui->box.form, ctui_form_render,
                                    ctui_wm_settings_box_form_layout);
  CTUI_WIDGET *widgets[] = {&ui->side_w,   &ui->rule_w, &ui->page_w,
                            &ui->status_w, &ui->box_w,  &ui->pick_w,
                            &ui->dlg_w};

  if (ctui_app_init(&ui->app, widgets, 7, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-settings: can't set up the app\n");
    return 1;
  }

  ctui_wm_appshell_setup(&ui->sh, &ui->app, &ui->side_w);
  ctui_wm_appshell_title("Settings");
  /* the selectors a test reads (node/ui.h; nothing without ui/) */
  ctui_ui_name(ui->sh.ui, &ui->side, "pages", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->dlg, "dialog", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->box.form, "box", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->pick.table, "pick", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->pick.filter, "pick_filter", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->keys_table, "keys", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->rules_table, "rules", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->disp_table, "displays", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->zones_table, "zones", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->widgets_table, "widgets", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->look.form, "look", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->sys.def_table, "defaults", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->sys.auto_table, "autostart", CTUI_UI_RDONLY,
               NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->sys.time_table, "time", CTUI_UI_RDONLY, NULL,
               NULL);

  for (int k = 0; k < ui->page_count; k++) {
    char slug[48];
    char name[64];

    ctui_ui_slug(ui->pages[k].def->title, slug, sizeof slug);
    snprintf(name, sizeof name, "page/%s", slug);
    ctui_ui_name(ui->sh.ui, &ui->pages[k].form, name, CTUI_UI_RDONLY, NULL,
                 NULL);
  }

  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->side_w,
                      ctui_wm_settings_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->side_w,
                      ctui_wm_settings_on_mouse);

  ctui_wm_appshell_attach(&ui->sh, screen);
  ctui_app_run(&ui->app, screen, 0);

  ctui_wm_appshell_done(&ui->sh);

  if (ui->save_timer) {
    /* a change still waiting: saved on the way out */
    ctui_timer_cancel(ui->save_timer);
    ui->save_timer = NULL;
    ctui_wm_settings_save_now(ui);
  }

  ctui_wm_settings_pick_close(ui);
  ctui_app_free(&ui->app);
  ctui_wm_appshell_stop(&ui->sh); /* the link gives the screen its sink back */
  ctui_screen_free(screen);
  ctui_shutdown();
  int unsaved = 0;

  for (int k = 0; k < ui->page_count; k++) {
    for (int i = 0; i < MAX_ROWS; i++) {
      unsaved |= ui->pages[k].dirty[i];
    }
  }

  if (unsaved) {
    fprintf(stderr, "ctui-settings: %s\n", ui->status);
  }

  ctui_wm_xkb_free(&ui->xkb);
  ctui_wm_settings_lists_free(ui);
  ctui_wm_settings_displays_free(ui);
  ctui_wm_settings_system_free(ui);
  ctui_wm_settings_look_free(ui);
  ctui_wm_settings_zones_free(ui);

  return unsaved ? 1 : 0;
}
