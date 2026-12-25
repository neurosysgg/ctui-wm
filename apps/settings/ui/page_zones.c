/* ctui-settings' Zones page: the screens' zones, the widgets in them,
 * their settings; new zones and screens (settings_internal.h) */
#define _GNU_SOURCE /* strdup */

#include "settings_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the Zones page: the zones, or (level 1 and deeper) the widgets of one,
 * into its rows and columns */

void ctui_wm_settings_zones_load(SETTINGS_UI *ui, const CTUI_JSON *doc) {
  ctui_wm_zones_free(&ui->zn.zones);
  ctui_wm_zones_load(doc, &ui->zn.zones);
  ui->zones_table.count = ui->zn.zones.count;
  ctui_table_select(&ui->zones_table, ui->zones_table.selected);

  if (ui->zlevel > 0) {
    ctui_wm_widgets_free(&ui->zn.widgets);
    if (ctui_wm_widgets_load(doc, &ui->zn.at, &ui->zn.widgets) != 0) {
      ui->zlevel = 0; /* gone meanwhile (edited by hand) */
    }

    ui->widgets_table.count = ui->zn.widgets.count;
    ctui_table_select(&ui->widgets_table, ui->widgets_table.selected);
  }
}

/* zones */

static const CTUI_TABLE_COLUMN ZONE_COLUMNS[] = {
    {.title = "Zone", .width = 22},
    {.title = "Where", .width = 30},
    {.title = "Holds"},
};

static const CTUI_TABLE_COLUMN WIDGET_COLUMNS[] = {
    {.title = "Widget", .width = 18},
    {.title = "Size", .width = 8},
    {.title = "Settings"},
};

static const char *zone_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  SETTINGS_UI *ui = ctx;
  const CTUI_WM_ZONE_ITEM *z = &ui->zn.zones.items[row];

  if (col == 0) {
    snprintf(scratch, cap, "%s / %s", z->screen, z->zone);
    return scratch;
  }

  return col == 1 ? z->where : z->holds;
}

static const char *widget_cell(void *ctx, int row, int col, char *scratch,
                               size_t cap) {
  SETTINGS_UI *ui = ctx;
  const CTUI_WM_WIDGET_ITEM *w = &ui->zn.widgets.items[row];

  if (col == 0) {
    snprintf(scratch, cap, "%s%s", w->widget, w->container ? " ›" : "");
    return scratch;
  }

  if (col == 1) {
    return !ui->zn.widgets.container ? "whole" : w->size[0] ? w->size : "share";
  }

  return w->options;
}

static unsigned char widget_fg(void *ctx, int row) {
  SETTINGS_UI *ui = ctx;
  return ui->zn.widgets.items[row].container ? ui->sh.style.title_fg : 0;
}

/* the widgets of what zn.at names, shown from the file */
static int zone_show(SETTINGS_UI *ui) {
  char err[256];
  char *text = ctui_wm_jsonedit_load(ui->sh.config, err, sizeof err);
  CTUI_JSON *doc = text ? ctui_json_parse(text, NULL, 0) : NULL;
  ctui_wm_widgets_free(&ui->zn.widgets);
  int rc = doc ? ctui_wm_widgets_load(doc, &ui->zn.at, &ui->zn.widgets) : -1;

  ctui_json_free(doc);
  free(text);
  ui->widgets_table.count = rc == 0 ? ui->zn.widgets.count : 0;
  ctui_table_select(&ui->widgets_table, 0);

  return rc;
}

/* "DP-1 / widgets › row" for the level shown */
void ctui_wm_settings_zone_crumb(SETTINGS_UI *ui, char *out, size_t cap) {
  const CTUI_WM_ZONE_ITEM *z = &ui->zn.zones.items[ui->zone_sel];
  size_t len = (size_t)snprintf(out, cap, "%s / %s", z->screen, z->zone);

  /* after "content": ("children", "[N]") pairs, one per level */
  for (int i = 6; i < ui->zn.at.n && len < cap; i += 2) {
    len += (size_t)snprintf(out + len, cap - len, " › %s", ui->zn.at.el[i]);
  }

  if (len < cap) {
    snprintf(out + len, cap - len, ": %s%s", ui->zn.widgets.kind,
             ui->zn.widgets.container ? "" : " (the one widget)");
  }
}

void ctui_wm_settings_zone_open(SETTINGS_UI *ui, int i) {
  if (i < 0 || i >= ui->zn.zones.count) {
    return;
  }

  ui->zone_sel = i;
  ctui_wm_zpath_content(&ui->zn.at, ui->zn.zones.items[i].screen,
                        ui->zn.zones.items[i].zone);

  if (zone_show(ui) != 0) {
    ctui_wm_settings_status(ui, 1, "That zone has no content to show.");
    return;
  }

  ui->zn.back[0] = ui->zones_table.selected;
  ui->zlevel = 1;
}

void ctui_wm_settings_zone_into(SETTINGS_UI *ui, int i) {
  if (!ui->zn.widgets.container || !ui->zn.widgets.items[i].container ||
      ui->zlevel >= CTUI_WM_ZPATH_MAX - 1) {
    ctui_wm_settings_status(ui, 0, "%s",
                            ui->zn.widgets.container
                                ? "Only a row or a column has widgets inside."
                                : "This zone holds one widget.");
    return;
  }

  ui->zn.back[ui->zlevel] = i;
  ctui_wm_zpath_push(&ui->zn.at, "children", 0);
  ctui_wm_zpath_push(&ui->zn.at, NULL, i);

  if (zone_show(ui) != 0) {
    ctui_wm_zpath_pop(&ui->zn.at);
    ctui_wm_zpath_pop(&ui->zn.at);
    zone_show(ui);

    return;
  }

  ui->zlevel++;
}

static void zone_up(SETTINGS_UI *ui) {
  ui->zlevel--;
  if (ui->zlevel == 0) {
    ctui_table_select(&ui->zones_table, ui->zn.back[0]);
    return;
  }

  ctui_wm_zpath_pop(&ui->zn.at);
  ctui_wm_zpath_pop(&ui->zn.at);
  zone_show(ui);
  ctui_table_select(&ui->widgets_table, ui->zn.back[ui->zlevel]);
}

/* an edit of the listed widgets, then the list (and the rest) from the
 * file */

static char *zone_write(SETTINGS_UI *ui, const char *text, char *err,
                        size_t cap) {
  switch (ui->zn.op) {
  case Z_SWAP:
    return ctui_wm_widgets_swap(text, &ui->zn.at, ui->zn.i, err, cap);
  case Z_REMOVE:
    return ctui_wm_widgets_remove(text, &ui->zn.at, ui->zn.i, err, cap);
  case Z_INSERT:
    return ctui_wm_widgets_insert(text, &ui->zn.at, ui->zn.i, &ui->zn.widget,
                                  err, cap);
  default:
    return ctui_wm_widgets_size(text, &ui->zn.at, ui->zn.i, ui->zn.size, err,
                                cap);
  }
}

static void zone_edit(SETTINGS_UI *ui, int op, int i, int select) {
  ui->zn.op = op;
  ui->zn.i = i;
  ctui_wm_settings_list_commit(ui, zone_write);
  ctui_table_select(&ui->widgets_table, select);
}

static void zone_remove_done(SETTINGS_UI *ui, int pick) {
  if (pick == 0) {
    zone_edit(ui, Z_REMOVE, ui->zn.i, ui->zn.i);
  }
}

static void zone_size_ask(SETTINGS_UI *ui, int i, const char *size,
                          const char *problem);

static void zone_size_done(SETTINGS_UI *ui, int pick) {
  if (pick != 0) {
    return;
  }

  char why[128];
  if (ctui_wm_widgets_check_size(ui->dlg_buf, why, sizeof why) != 0) {
    char again[sizeof ui->dlg_buf];
    snprintf(again, sizeof again, "%s", ui->dlg_buf);
    zone_size_ask(ui, ui->zn.i, again, why);

    return;
  }

  snprintf(ui->zn.size, sizeof ui->zn.size, "%s", ui->dlg_buf);
  zone_edit(ui, Z_SIZE, ui->zn.i, ui->zn.i);
}

static void zone_size_ask(SETTINGS_UI *ui, int i, const char *size,
                          const char *problem) {
  ui->zn.i = i;
  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "%s%s%sAlong the %s: cells (8), or a share of what the fixed "
           "ones leave (45%%). Empty: an even share of the rest.",
           problem ? "✗ " : "", problem ? problem : "", problem ? ". " : "",
           strcmp(ui->zn.widgets.kind, "row") == 0 ? "row (columns)"
                                                   : "column (rows)");
  char title[96];

  snprintf(title, sizeof title, "The %s's size",
           ui->zn.widgets.items[i].widget);
  ctui_wm_settings_dialog_open(ui, title, zone_size_done, 0, "Save", "Cancel",
                               DLG_END);
  ui->dlg_entry = (CTUI_ENTRY){.buf = ui->dlg_buf,
                               .cap = 32,
                               .placeholder = "share",
                               .style = &ui->sh.style};
  ctui_entry_set(&ui->dlg_entry, size);
  ui->dlg.entry = &ui->dlg_entry;
  ui->dlg.width = 56;
}

/* adding: the kind picked, then (if it needs one) its value asked */

/* a new zone being made: its screen and name, then the widget picked for
 * it (the same picker and question as adding a widget) */

static void zone_new_commit(SETTINGS_UI *ui);

/* zn.widget: the widget picked (zn.add_kind), with the value it needs; a
 * row or column gets a clock to start from */
static void widget_build(SETTINGS_UI *ui, const char *value) {
  ui->zn.add_keys[0] = "widget";
  ui->zn.add_vals[0] = (CTUI_JSON){.type = CTUI_JSON_STRING,
                                   .string = (char *)ui->zn.add_kind->name};
  ui->zn.widget = (CTUI_JSON){.type = CTUI_JSON_OBJECT,
                              .count = 1,
                              .items = ui->zn.add_vals,
                              .keys = ui->zn.add_keys};

  if (ui->zn.add_kind->needs) {
    ui->zn.add_keys[1] = (char *)ui->zn.add_kind->needs;
    ui->zn.add_vals[1] =
        (CTUI_JSON){.type = CTUI_JSON_STRING, .string = (char *)value};
    ui->zn.widget.count = 2;
  }

  CTUI_JSON kid[1];
  CTUI_JSON kids;
  char *kid_key[1] = {"widget"};
  CTUI_JSON kid_name = {.type = CTUI_JSON_STRING, .string = "clock"};

  if (strcmp(ui->zn.add_kind->name, "row") == 0 ||
      strcmp(ui->zn.add_kind->name, "column") == 0) {
    /* a container needs a widget in it: a clock to start from */
    kid[0] = (CTUI_JSON){.type = CTUI_JSON_OBJECT,
                         .count = 1,
                         .items = &kid_name,
                         .keys = kid_key};
    kids = (CTUI_JSON){.type = CTUI_JSON_ARRAY, .count = 1, .items = kid};
    ui->zn.add_keys[1] = "children";
    ui->zn.add_vals[1] = kids;
    ui->zn.widget.count = 2;
  }

  if (ui->zn.zone_new) {
    zone_new_commit(ui); /* kid, kids are still in scope here */
    return;
  }

  int at = ui->zn.widgets.count ? ui->widgets_table.selected + 1 : 0;
  zone_edit(ui, Z_INSERT, at, at);
}

static void zone_insert(SETTINGS_UI *ui, const char *value) {
  widget_build(ui, value);
}

static void zone_add_value_done(SETTINGS_UI *ui, int pick) {
  if (pick != 0) {
    ui->zn.zone_new = 0;
    return;
  }

  if (!ui->dlg_buf[0]) {
    ctui_wm_settings_status(ui, 1, "Not added: the %s needs its %s.",
                            ui->zn.add_kind->name, ui->zn.add_kind->needs);
    ui->zn.zone_new = 0;
    return;
  }

  zone_insert(ui, ui->dlg_buf);
  ui->zn.zone_new = 0;
}

static void zone_add_chosen(SETTINGS_UI *ui, const char *name) {
  ui->zn.add_kind = NULL;
  for (int i = 0; i < ctui_wm_widget_kind_count; i++) {
    if (strcmp(ctui_wm_widget_kinds[i].name, name) == 0) {
      ui->zn.add_kind = &ctui_wm_widget_kinds[i];
    }
  }

  if (!ui->zn.add_kind) {
    return;
  }

  if (!ui->zn.add_kind->needs) {
    zone_insert(ui, NULL);
    ui->zn.zone_new = 0;
    return;
  }

  snprintf(ui->dlg_text, sizeof ui->dlg_text, "%s", ui->zn.add_kind->prompt);
  char title[64];

  snprintf(title, sizeof title, "A new %s", ui->zn.add_kind->name);
  ctui_wm_settings_dialog_open(ui, title, zone_add_value_done, 0, "Add",
                               "Cancel", DLG_END);
  ui->dlg_entry = (CTUI_ENTRY){
      .buf = ui->dlg_buf, .cap = sizeof ui->dlg_buf, .style = &ui->sh.style};
  ctui_entry_clear(&ui->dlg_entry);
  ui->dlg.entry = &ui->dlg_entry;
  ui->dlg.width = 60;
}

static void zone_add(SETTINGS_UI *ui) {
  int count = 0;
  for (; count < ctui_wm_widget_kind_count && count < 32; count++) {
    ui->zn.kind_items[count] =
        (CTUI_WM_XKB_ITEM){.name = (char *)ctui_wm_widget_kinds[count].name,
                           .desc = (char *)ctui_wm_widget_kinds[count].about};
  }

  ui->pick.items = ui->zn.kind_items;
  ui->pick.n = count;
  ui->pick.check = CTUI_WM_CHECK_NONE;
  ui->pick.chosen = zone_add_chosen;

  if (ui->zn.zone_new) {
    snprintf(ui->pick.title, sizeof ui->pick.title, " What %s holds ",
             ui->zn.zone_new_name);
  }

  else {
    snprintf(ui->pick.title, sizeof ui->pick.title,
             " A widget to add after "
             "the selected one ");
  }

  ctui_wm_settings_pick_show(ui, "");
}

/* --- new zones and screens, deleting them --- */

static char *zone_new_write(SETTINGS_UI *ui, const char *text, char *err,
                            size_t cap) {
  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  char *out = ctui_wm_zone_new(text, doc, ui->zn.zone_new_screen,
                               ui->zn.zone_new_name, &ui->zn.widget, err, cap);

  ctui_json_free(doc);
  return out;
}

static void zone_new_commit(SETTINGS_UI *ui) {
  ctui_wm_settings_list_commit(ui, zone_new_write);
  ctui_wm_settings_status(ui, 0,
                          "%s / %s made, a box in the middle: l moves it "
                          "(the layout editor).",
                          ui->zn.zone_new_screen, ui->zn.zone_new_name);
}

static void zone_new_name_done(SETTINGS_UI *ui, int pick) {
  if (pick != 0) {
    return;
  }

  char why[128];
  if (ctui_wm_zone_check_name(ui->dlg_buf, why, sizeof why) != 0) {
    ctui_wm_settings_status(ui, 1, "Not made: %s.", why);
    return;
  }

  snprintf(ui->zn.zone_new_name, sizeof ui->zn.zone_new_name, "%.63s",
           ui->dlg_buf);
  ui->zn.zone_new = 1;
  zone_add(ui); /* the widget next */
}

static void zone_new_ask(SETTINGS_UI *ui) {
  const char *screen = ui->zn.zones.count
                           ? ui->zn.zones.items[ui->zones_table.selected].screen
                           : "";
  if (!screen[0]) {
    ctui_wm_settings_status(ui, 1, "No screen yet: A adds one.");
    return;
  }

  snprintf(ui->zn.zone_new_screen, sizeof ui->zn.zone_new_screen, "%s", screen);
  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "A new zone on %s: its name. Its widget comes next; it starts as "
           "a box in the middle of the screen, for the layout editor (l).",
           screen);
  ctui_wm_settings_dialog_open(ui, "A new zone", zone_new_name_done, 0, "Next",
                               "Cancel", DLG_END);
  ui->dlg_entry = (CTUI_ENTRY){.buf = ui->dlg_buf,
                               .cap = 60,
                               .placeholder = "its name",
                               .style = &ui->sh.style};
  ctui_entry_clear(&ui->dlg_entry);
  ui->dlg.entry = &ui->dlg_entry;
  ui->dlg.width = 60;
}

static char *zone_delete_write(SETTINGS_UI *ui, const char *text, char *err,
                               size_t cap) {
  return ui->zn.del_zone[0]
             ? ctui_wm_zone_delete(text, ui->zn.del_screen, ui->zn.del_zone,
                                   err, cap)
             : ctui_wm_screen_delete(text, ui->zn.del_screen, err, cap);
}

static void zone_delete_done(SETTINGS_UI *ui, int pick) {
  if (pick == 0) {
    ctui_wm_settings_list_commit(ui, zone_delete_write);
  }
}

/* the selected zone (whole = 0), or its whole screen */
static void zone_delete_ask(SETTINGS_UI *ui, int whole) {
  if (!ui->zn.zones.count) {
    return;
  }

  const CTUI_WM_ZONE_ITEM *z = &ui->zn.zones.items[ui->zones_table.selected];
  snprintf(ui->zn.del_screen, sizeof ui->zn.del_screen, "%s", z->screen);
  snprintf(ui->zn.del_zone, sizeof ui->zn.del_zone, "%s", whole ? "" : z->zone);
  int zones = 0;

  for (int i = 0; i < ui->zn.zones.count; i++) {
    zones += !strcmp(ui->zn.zones.items[i].screen, z->screen);
  }

  char title[160];
  if (whole) {
    snprintf(title, sizeof title, "Delete the screen %s?", z->screen);
    snprintf(ui->dlg_text, sizeof ui->dlg_text,
             "Its %d zone%s go%s, with the comment lines above %s. The "
             "monitor stays; ctui-wm just leaves it alone.",
             zones, zones == 1 ? "" : "s", zones == 1 ? "es" : "",
             zones == 1 ? "it" : "them");
  }

  else {
    snprintf(title, sizeof title, "Delete %s / %s?", z->screen, z->zone);
    snprintf(ui->dlg_text, sizeof ui->dlg_text,
             "The zone goes, with its widgets and the comment lines above "
             "it.%s",
             z->terminal ? " A terminal zone's tabs and shells end with it."
                         : "");
  }

  ctui_wm_settings_dialog_open(ui, title, zone_delete_done, 1, "Delete",
                               "Keep it", DLG_END);
}

static char *screen_new_write(SETTINGS_UI *ui, const char *text, char *err,
                              size_t cap) {
  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  char *out = ctui_wm_screen_new(text, doc, ui->zn.screen_new, err, cap);

  ctui_json_free(doc);
  return out;
}

static void screen_new_done(SETTINGS_UI *ui, int pick) {
  if (pick != 0) {
    return;
  }

  snprintf(ui->zn.screen_new, sizeof ui->zn.screen_new, "%.63s", ui->dlg_buf);
  ctui_wm_settings_list_commit(ui, screen_new_write);
}

static void screen_new_ask(SETTINGS_UI *ui) {
  /* the first monitor the compositor has that the config doesn't */
  char guess[64] = "";
  char seen[256] = "";

  if (!ui->om) {
    ui->om = ctui_wm_outman_open(ui->om_err, sizeof ui->om_err);
  }

  const CTUI_WM_OUTHEAD *heads = NULL;
  int total = ui->om ? ctui_wm_outman_heads(ui->om, &heads) : 0;

  for (int h = 0; h < total; h++) {
    int known = 0;
    for (int i = 0; i < ui->zn.zones.count && !known; i++) {
      known = !strcmp(ui->zn.zones.items[i].screen, heads[h].name);
    }

    size_t len = strlen(seen);
    snprintf(seen + len, sizeof seen - len, "%s%s", len ? ", " : "",
             heads[h].name);

    if (!known && !guess[0]) {
      snprintf(guess, sizeof guess, "%s", heads[h].name);
    }
  }

  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "A monitor for ctui-wm to use: its connector's name%s%s. It "
           "starts with a top bar and a clock.",
           seen[0] ? " (here: " : "", seen[0] ? seen : "");
  if (seen[0]) {
    size_t text_len = strlen(ui->dlg_text);
    /* close the parenthesis after the list */
    char *dot = strstr(ui->dlg_text, ". It starts");

    if (dot && text_len + 1 < sizeof ui->dlg_text) {
      memmove(dot + 1, dot, strlen(dot) + 1);
      *dot = ')';
    }
  }

  ctui_wm_settings_dialog_open(ui, "A new screen", screen_new_done, 0, "Add",
                               "Cancel", DLG_END);
  ui->dlg_entry = (CTUI_ENTRY){.buf = ui->dlg_buf,
                               .cap = 60,
                               .placeholder = "DP-2",
                               .style = &ui->sh.style};
  ctui_entry_set(&ui->dlg_entry, guess);
  ui->dlg.entry = &ui->dlg_entry;
  ui->dlg.width = 64;
}

/* --- a widget's own settings: key = value rows in a box --- */

static void opts_open(SETTINGS_UI *ui, int i);

static char *opts_write(SETTINGS_UI *ui, const char *text, char *err,
                        size_t cap) {
  char *cur = strdup(text);
  for (int k = 0; cur && k < ui->zn.wo.n; k++) {
    if (!strcmp(ui->zn.wo.texts[k], ui->zn.wo.opts[k].value)) {
      continue;
    }

    char *next = ctui_wm_widget_opt_set(cur, &ui->zn.wo.at, ui->zn.wo.container,
                                        ui->zn.wo.i, ui->zn.wo.opts[k].key,
                                        ui->zn.wo.texts[k],
                                        ui->zn.wo.opts[k].is_string, err, cap);
    free(cur);
    cur = next;
  }

  return cur;
}

static char *opts_add_write(SETTINGS_UI *ui, const char *text, char *err,
                            size_t cap) {
  return ctui_wm_widget_opt_set(text, &ui->zn.wo.at, ui->zn.wo.container,
                                ui->zn.wo.i, ui->zn.wo.new_key,
                                ui->zn.wo.new_value, -1, err, cap);
}

static void opts_add_done(SETTINGS_UI *ui, int pick) {
  if (pick != 0) {
    opts_open(ui, ui->zn.wo.i);
    return;
  }

  /* "key = value", or "key value" */
  char *equals = strchr(ui->dlg_buf, '=');
  char *space = strchr(ui->dlg_buf, ' ');
  char *cut = equals ? equals : space;

  if (!cut) {
    ctui_wm_settings_status(ui, 1, "Not added: a name, \"=\", then the value.");
    return;
  }

  size_t key_len = (size_t)(cut - ui->dlg_buf);
  while (key_len && ui->dlg_buf[key_len - 1] == ' ') {
    key_len--;
  }

  const char *value = cut + 1;
  while (*value == ' ') {
    value++;
  }

  snprintf(ui->zn.wo.new_key, sizeof ui->zn.wo.new_key, "%.*s", (int)key_len,
           ui->dlg_buf);
  snprintf(ui->zn.wo.new_value, sizeof ui->zn.wo.new_value, "%s", value);

  if (!ui->zn.wo.new_value[0]) {
    ctui_wm_settings_status(ui, 1, "Not added: %s needs a value.",
                            ui->zn.wo.new_key);
    return;
  }

  ctui_wm_settings_list_commit(ui, opts_add_write);
  opts_open(ui, ui->zn.wo.i);
}

static void opts_save(SETTINGS_UI *ui) {
  if (ui->box.form.focus == ui->zn.wo.add_row) {
    ui->box.open = 0;
    snprintf(ui->dlg_text, sizeof ui->dlg_text,
             "name = value (JSON: 5, true, \"text\", [1, 2]; anything else "
             "is taken as text). The keys each widget knows: its section in "
             "the manual (ctui-wm docs widgets).");
    ctui_wm_settings_dialog_open(ui, "Add a setting", opts_add_done, 0, "Add",
                                 "Cancel", DLG_END);
    ui->dlg_entry = (CTUI_ENTRY){.buf = ui->dlg_buf,
                                 .cap = sizeof ui->dlg_buf,
                                 .placeholder = "format = \"%H:%M\"",
                                 .style = &ui->sh.style};
    ctui_entry_clear(&ui->dlg_entry);
    ui->dlg.entry = &ui->dlg_entry;
    ui->dlg.width = 70;

    return;
  }

  ui->box.open = 0;
  ctui_wm_settings_list_commit(ui, opts_write);
}

/* widget i of the list shown (the one widget when it isn't a list) */
static void opts_open(SETTINGS_UI *ui, int i) {
  char err[256];
  char *text = ctui_wm_jsonedit_load(ui->sh.config, err, sizeof err);
  CTUI_JSON *doc = text ? ctui_json_parse(text, NULL, 0) : NULL;

  free(text);
  ui->zn.wo.at = ui->zn.at;
  ui->zn.wo.container = ui->zn.widgets.container;
  ui->zn.wo.i = i;
  ui->zn.wo.n =
      doc ? ctui_wm_widget_opts(doc, &ui->zn.at, ui->zn.wo.container, i,
                                ui->zn.wo.opts, CTUI_WM_WIDGET_OPTS)
          : -1;
  ctui_json_free(doc);

  if (ui->zn.wo.n < 0) {
    ctui_wm_settings_status(ui, 1, "No widget there to set up.");
    return;
  }

  int count = 0;
  for (int k = 0; k < ui->zn.wo.n; k++) {
    snprintf(ui->zn.wo.texts[k], sizeof ui->zn.wo.texts[k], "%s",
             ui->zn.wo.opts[k].value);
    ui->zn.wo.entries[k] = (CTUI_ENTRY){.buf = ui->zn.wo.texts[k],
                                        .cap = sizeof ui->zn.wo.texts[k],
                                        .placeholder = "(removed)",
                                        .style = &ui->sh.style};
    ctui_entry_set(&ui->zn.wo.entries[k], ui->zn.wo.opts[k].value);
    ui->zn.wo.rows[count++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                                              .label = ui->zn.wo.opts[k].key,
                                              .entry = &ui->zn.wo.entries[k]};
  }

  if (!ui->zn.wo.n) {
    ui->zn.wo.rows[count++] = (CTUI_FORM_ROW){
        .kind = CTUI_FORM_HEADING, .label = "nothing set: its defaults"};
  }

  ui->zn.wo.add_row = count;
  ui->zn.wo.rows[count++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Add a setting..."};
  ui->zn.wo.rows[count++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  ui->zn.wo.save_row = count;
  ui->zn.wo.rows[count++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  ui->zn.wo.rows[count++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  snprintf(ui->zn.wo.title, sizeof ui->zn.wo.title,
           " The %s's settings (empty: "
           "removed) ",
           ui->zn.widgets.items[i].widget);
  ctui_wm_settings_box_open(ui, ui->zn.wo.title, ui->zn.wo.rows, count,
                            ui->zn.wo.save_row, opts_save, NULL);
}

/* the zone settings box: its rows are settings (settings.h) bound to the
 * zone's paths, written on Save */
static const char *const LAYERS[] = {"background", "bottom", "top", "overlay",
                                     NULL};

static void zs_hints(SETTINGS_UI *ui) {
  for (int i = 0; i < ZS_N; i++) {
    int zone_row = ui->zn.zs.map[i];
    if (zone_row >= 0) {
      ui->zn.zs.srows[i].value = ui->zn.zs.rows[zone_row].value;
      ctui_wm_settings_hint(&ui->zn.zs.s[i], &ui->zn.zs.srows[i],
                            ui->zn.zs.hints[i], sizeof ui->zn.zs.hints[i]);
      ui->zn.zs.rows[zone_row].hint =
          ui->zn.zs.hints[i][0] ? ui->zn.zs.hints[i] : NULL;
    }
  }
}

static char *zs_write(SETTINGS_UI *ui, const char *text, char *err,
                      size_t cap) {
  unsigned char dirty[ZS_N];
  for (int i = 0; i < ZS_N; i++) {
    int zone_row = ui->zn.zs.map[i];
    dirty[i] =
        zone_row >= 0 && ui->zn.zs.rows[zone_row].value != ui->zn.zs.shown[i];

    if (zone_row >= 0) {
      ui->zn.zs.srows[i].value = ui->zn.zs.rows[zone_row].value;
    }
  }

  return ctui_wm_settings_write(text, ui->zn.zs.s, ui->zn.zs.srows, dirty, ZS_N,
                                err, cap);
}

static void zs_save(SETTINGS_UI *ui) {
  ui->box.open = 0;
  ctui_wm_settings_list_commit(ui, zs_write);
}

void ctui_wm_settings_zone_settings(SETTINGS_UI *ui, int i) {
  if (i < 0 || i >= ui->zn.zones.count) {
    return;
  }

  const CTUI_WM_ZONE_ITEM *z = &ui->zn.zones.items[i];
  snprintf(ui->zn.zs.screen, sizeof ui->zn.zs.screen, "%s", z->screen);
  snprintf(ui->zn.zs.zone, sizeof ui->zn.zs.zone, "%s", z->zone);
#define ZP(...)                                                                \
  {                                                                            \
    "screens", ui->zn.zs.screen, "zones", ui->zn.zs.zone, __VA_ARGS__          \
  }
  const CTUI_WM_SETTING defs[ZS_N] = {
      [ZS_LAYER] = {.kind = CTUI_WM_SET_WORD,
                    .label = "Layer",
                    .path = ZP("layer", NULL),
                    .words = LAYERS,
                    .dflt = "bottom"},
      [ZS_RESERVE] = {.kind = CTUI_WM_SET_BOOL,
                      .label = "Keep maximized windows off it",
                      .path = ZP("reserve", NULL),
                      .dflt = "off"},
      [ZS_WINDOWS] = {.kind = CTUI_WM_SET_BOOL,
                      .label = "New windows fill it",
                      .path = ZP("windows", NULL),
                      .dflt = "off"},
      [ZS_SHARED] = {.kind = CTUI_WM_SET_BOOL,
                     .label = "In the shared kitty",
                     .path = ZP("shared", NULL),
                     .dflt = "on (~4 MB instead of ~80)"},
      [ZS_FACE] = {.kind = CTUI_WM_SET_BOOL,
                   .label = "A bar in the look's face",
                   .path = ZP("face", NULL),
                   .dflt = z->edge ? "on" : "off"},
      [ZS_GAP] = {.kind = CTUI_WM_SET_NUMBER,
                  .label = "Gap between widgets",
                  .path = ZP("content", "gap", NULL),
                  .min = 0,
                  .max = 8,
                  .step = 1,
                  .unset = 0,
                  .unit = " cells",
                  .zero = "none"},
  };
#undef ZP
  memcpy(ui->zn.zs.s, defs, sizeof defs);
  ui->zn.zs.use[ZS_LAYER] = ui->zn.zs.use[ZS_WINDOWS] = 1;
  ui->zn.zs.use[ZS_RESERVE] = z->edge;
  ui->zn.zs.use[ZS_SHARED] = ui->zn.zs.use[ZS_FACE] = !z->terminal;
  ui->zn.zs.use[ZS_GAP] = z->container;
  ctui_wm_settings_rows(&ui->choices, ui->zn.zs.s, ZS_N, ui->zn.zs.srows,
                        ui->zn.zs.entries, ui->zn.zs.texts);
  char err[256];
  char *text = ctui_wm_jsonedit_load(ui->sh.config, err, sizeof err);
  CTUI_JSON *doc = text ? ctui_json_parse(text, NULL, 0) : NULL;
  free(text);
  int total = 0;

  for (int k = 0; k < ZS_N; k++) {
    ctui_wm_settings_show(doc, &ui->zn.zs.s[k], &ui->zn.zs.srows[k]);
    ui->zn.zs.shown[k] = ui->zn.zs.srows[k].value;
    ui->zn.zs.map[k] = ui->zn.zs.use[k] ? total : -1;

    if (ui->zn.zs.use[k]) {
      ui->zn.zs.rows[total++] = ui->zn.zs.srows[k];
    }
  }

  ctui_json_free(doc);
  ui->zn.zs.rows[total++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  ui->zn.zs.save = total;
  ui->zn.zs.rows[total++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  ui->zn.zs.rows[total++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  snprintf(ui->zn.zs.title, sizeof ui->zn.zs.title, " %s / %s ", z->screen,
           z->zone);
  ctui_wm_settings_box_open(ui, ui->zn.zs.title, ui->zn.zs.rows, total,
                            ui->zn.zs.save, zs_save, zs_hints);
}

int ctui_wm_settings_zones_key(SETTINGS_UI *ui,
                               const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int ch = keypress->type == CTUI_KEY_CHAR ? (int)keypress->ch : 0;
  if (ui->zlevel == 0) {
    int sel = ui->zones_table.selected;
    if (ui->zn.zones.count && (keypress->type == CTUI_KEY_ENTER ||
                               keypress->type == CTUI_KEY_RIGHT)) {
      ctui_wm_settings_zone_open(ui, sel);
    }

    else if (ui->zn.zones.count && ch == 'e') {
      ctui_wm_settings_zone_settings(ui, sel);
    }

    else if (ch == 'a') {
      zone_new_ask(ui);
    }

    else if (ui->zn.zones.count &&
             (ch == 'd' || keypress->type == CTUI_KEY_DELETE)) {
      zone_delete_ask(ui, 0);
    }

    else if (ch == 'A') {
      screen_new_ask(ui);
    }

    else if (ui->zn.zones.count && ch == 'D') {
      zone_delete_ask(ui, 1);
    }

    else if (ch == 'l') {
      if (ctui_wm_hub_alive(ctui_wm_hub_socket()) &&
          ctui_wm_hub_tell(ctui_wm_hub_socket(), "{\"cmd\":\"layout\","
                                                 "\"action\":\"edit\"}") == 0) {
        ctui_wm_settings_status(
            ui, 0,
            "The layout editor is on: drag the zones' edges, Enter "
            "saves, Esc drops it.");
      }

      else {
        ctui_wm_settings_status(ui, 1,
                                "The layout editor needs ctui-wm running.");
      }
    }

    else {
      return ctui_table_key(&ui->zones_table, keypress) != CTUI_TABLE_NONE;
    }

    return 1;
  }

  int sel = ui->widgets_table.selected;
  int many = ui->zn.widgets.container;

  if (keypress->type == CTUI_KEY_ESC || keypress->type == CTUI_KEY_LEFT) {
    zone_up(ui);
  }

  else if (keypress->type == CTUI_KEY_ENTER ||
           keypress->type == CTUI_KEY_RIGHT) {
    ctui_wm_settings_zone_into(ui, sel);
  }

  else if (ch == 'e' && ui->zlevel == 1) {
    ctui_wm_settings_zone_settings(ui, ui->zone_sel);
  }

  else if (ch == 'o' && ui->zn.widgets.count) {
    opts_open(ui, sel);
  }

  else if (!many && (ch == 'a' || ch == 'd' || ch == 's' || ch == '[' ||
                     ch == ']' || keypress->type == CTUI_KEY_DELETE)) {
    ctui_wm_settings_status(ui, 0,
                            "This zone holds one widget (%s); for more, its "
                            "content has to be a row or a column (by hand, "
                            "for now).",
                            ui->zn.widgets.kind);
  }

  else if (ch == 'a') {
    zone_add(ui);
  }

  else if (ch == 'd' || keypress->type == CTUI_KEY_DELETE) {
    if (ui->zn.widgets.count <= 1) {
      ctui_wm_settings_status(ui, 1, "A row or column needs a widget in it.");
    }

    else {
      ui->zn.i = sel;
      snprintf(ui->dlg_text, sizeof ui->dlg_text,
               "The %s goes from the zone, with its settings and the "
               "comment lines above it.",
               ui->zn.widgets.items[sel].widget);
      ctui_wm_settings_dialog_open(ui, "Remove the widget?", zone_remove_done,
                                   1, "Remove", "Keep it", DLG_END);
    }
  }

  else if (ch == 's') {
    zone_size_ask(ui, sel, ui->zn.widgets.items[sel].size, NULL);
  }

  else if (ch == '[' || ch == ']') {
    int with = ch == '[' ? sel - 1 : sel + 1;
    if (with >= 0 && with < ui->zn.widgets.count) {
      zone_edit(ui, Z_SWAP, sel < with ? sel : with, with);
    }
  }

  else {
    return ctui_table_key(&ui->widgets_table, keypress) != CTUI_TABLE_NONE;
  }

  return 1;
}

void ctui_wm_settings_zones_init(SETTINGS_UI *ui) {
  ui->zones_table = (CTUI_TABLE){.columns = ZONE_COLUMNS,
                                 .ctx = ui,
                                 .column_count = 3,
                                 .header = 1,
                                 .sort_col = -1,
                                 .cell = zone_cell,
                                 .style = &ui->sh.style};
  ui->widgets_table = (CTUI_TABLE){.columns = WIDGET_COLUMNS,
                                   .ctx = ui,
                                   .column_count = 3,
                                   .header = 1,
                                   .sort_col = -1,
                                   .cell = widget_cell,
                                   .row_fg = widget_fg,
                                   .style = &ui->sh.style};
}

void ctui_wm_settings_zones_free(SETTINGS_UI *ui) {
  ctui_wm_zones_free(&ui->zn.zones);
  ctui_wm_widgets_free(&ui->zn.widgets);
}
