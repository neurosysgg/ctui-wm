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

CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app;
CTUI_WM_XKB g_xkb;
PAGE g_pages[MAX_PAGES];
int g_page_count;
static CTUI_TABS_ITEM g_side_items[2 * MAX_PAGES];
static int g_side_page[2 * MAX_PAGES]; /* a sidebar item's page, -1 */
CTUI_TABS g_side = {.items = g_side_items, .vertical = 1};
int g_in_page;
char g_status[512];
int g_status_err;
CTUI_TIMER *g_save_timer;
CTUI_WIDGET g_side_w, g_rule_w, g_page_w, g_form_w, g_status_w,
    g_pick_w, g_pick_table_w, g_dlg_w, g_list_w;

PAGE *ctui_wm_settings_cur_page(void) {
  int p = g_side_page[g_side.selected];
  return p >= 0 ? &g_pages[p] : NULL;
}

void ctui_wm_settings_status(int err, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_status_err = err;
}

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-settings [--config=PATH] [PAGE]\n"
             "  the desktop's settings; PAGE: the first page shown, by its "
             "title (keyboard,\n  touchpad, ...)\n");
}

int main(int argc, char **argv) {
  if (ctui_wm_appshell_init(&g_sh, "settings", &argc, argv) != 0) {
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
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  if (!text) {
    fprintf(stderr, "ctui-settings: %s\n", err);
    return 1;
  }
  if (ctui_wm_xkb_load(&g_xkb, NULL) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SETTINGS] - no xkb rules list: layouts "
                     "unchecked\n");
  }

  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, NULL, 0);
  ctui_wm_settings_screens(doc); /* before the rows: their choices */
  ctui_wm_json_free(doc);

  /* the sidebar: a heading per group, the pages under it */
  int items = 0;
  const char *group = NULL;
  g_page_count = ctui_wm_settings_page_count < MAX_PAGES
                     ? ctui_wm_settings_page_count
                     : MAX_PAGES;
  for (int k = 0; k < g_page_count; k++) {
    PAGE *p = &g_pages[k];
    p->def = &ctui_wm_settings_pages[k];
    int n = p->def->count; /* <= MAX_ROWS: settings_test checks */
    ctui_wm_settings_rows(p->def->settings, n, p->rows, p->entries, p->texts);
    for (int i = 0; i < n; i++) {
      p->entries[i].style = &g_sh.style;
    }
    p->form = (CTUI_FORM){.rows = p->rows, .count = n, .drag = -1,
                          .style = &g_sh.style};
    if (!group || strcmp(group, p->def->group) != 0) {
      group = p->def->group;
      g_side_page[items] = -1;
      g_side_items[items++] = (CTUI_TABS_ITEM){.label = group, .heading = 1};
    }
    g_side_page[items] = k;
    g_side_items[items++] = (CTUI_TABS_ITEM){.label = p->def->title};
  }
  g_side.count = items;
  g_side.style = &g_sh.style;
  ctui_tabs_select(&g_side, 0);
  for (int i = 0; first && i < items; i++) {
    if (g_side_page[i] >= 0 && strncasecmp(g_side_items[i].label, first,
                                           strlen(first)) == 0) {
      ctui_tabs_select(&g_side, i);
      g_in_page = 1;
      break;
    }
  }
  ctui_wm_settings_lists_init();
  ctui_wm_settings_system_init();
  ctui_wm_settings_displays_init();
  ctui_wm_settings_zones_init();
  ctui_wm_settings_show_all(text, 0);
  free(text);

  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-settings: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);

  g_side_w = ctui_widget_make(0, 0, 0, 0, &g_side, ctui_tabs_render,
                              ctui_wm_settings_side_layout);
  g_rule_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_settings_rule_render,
                              ctui_wm_settings_rule_layout);
  g_page_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_settings_page_render,
                              ctui_wm_settings_page_layout);
  g_status_w =
      ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_settings_status_render,
                       ctui_wm_settings_status_layout);
  g_pick_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_settings_pick_render,
                              ctui_wm_settings_full_layout);
  g_form_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_form_render,
                              ctui_wm_settings_form_layout);
  g_pick_table_w =
      ctui_widget_make(0, 0, 0, 0, &g_pick.table, ctui_table_render,
                       ctui_wm_settings_pick_table_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, ctui_wm_settings_dlg_render,
                             ctui_wm_settings_full_layout);
  g_list_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_table_render,
                              ctui_wm_settings_form_layout);
  g_box_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_settings_box_render,
                             ctui_wm_settings_full_layout);
  g_box_form_w = ctui_widget_make(0, 0, 0, 0, &g_box.form, ctui_form_render,
                                  ctui_wm_settings_box_form_layout);
  CTUI_WIDGET *widgets[] = {&g_side_w, &g_rule_w, &g_page_w, &g_status_w,
                            &g_box_w,  &g_pick_w, &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 7, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-settings: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_side_w);
  ctui_wm_appshell_title("Settings");
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_side_w,
                      ctui_wm_settings_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_side_w,
                      ctui_wm_settings_on_mouse);

  ctui_app_run(&g_app, screen, 0);

  if (g_save_timer) { /* a change still waiting: saved on the way out */
    ctui_timer_cancel(g_save_timer);
    g_save_timer = NULL;
    ctui_wm_settings_save_now();
  }
  ctui_wm_settings_pick_close();
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  int unsaved = 0;
  for (int k = 0; k < g_page_count; k++) {
    for (int i = 0; i < MAX_ROWS; i++) {
      unsaved |= g_pages[k].dirty[i];
    }
  }
  if (unsaved) {
    fprintf(stderr, "ctui-settings: %s\n", g_status);
  }
  ctui_wm_xkb_free(&g_xkb);
  ctui_wm_settings_lists_free();
  ctui_wm_settings_displays_free();
  ctui_wm_settings_system_free();
  ctui_wm_settings_look_free();
  ctui_wm_settings_zones_free();
  return unsaved ? 1 : 0;
}
