/* ctui-settings' Zones page: the screens' zones, the widgets in them,
 * their settings; new zones and screens (settings_internal.h) */
#define _GNU_SOURCE /* strdup */

#include "settings_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the Zones page: the zones, or (level 1 and deeper) the widgets of one,
 * into its rows and columns */
static CTUI_WM_ZONE_LIST g_zones;
CTUI_TABLE g_zones_table;
static CTUI_WM_WIDGET_LIST g_widgets;
CTUI_TABLE g_widgets_table;
int g_zlevel;
int g_zone_sel;             /* the zone whose widgets are shown */
static CTUI_WM_ZPATH g_zat; /* the widget whose children are listed */
static int g_zback[CTUI_WM_ZPATH_MAX]; /* the selection one level up */

void ctui_wm_settings_zones_load(const CTUI_JSON *doc) {
  ctui_wm_zones_free(&g_zones);
  ctui_wm_zones_load(doc, &g_zones);
  g_zones_table.count = g_zones.count;
  ctui_table_select(&g_zones_table, g_zones_table.selected);
  if (g_zlevel > 0) {
    ctui_wm_widgets_free(&g_widgets);
    if (ctui_wm_widgets_load(doc, &g_zat, &g_widgets) != 0) {
      g_zlevel = 0; /* gone meanwhile (edited by hand) */
    }
    g_widgets_table.count = g_widgets.count;
    ctui_table_select(&g_widgets_table, g_widgets_table.selected);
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
  (void)ctx;
  const CTUI_WM_ZONE_ITEM *z = &g_zones.items[row];
  if (col == 0) {
    snprintf(scratch, cap, "%s / %s", z->screen, z->zone);
    return scratch;
  }
  return col == 1 ? z->where : z->holds;
}

static const char *widget_cell(void *ctx, int row, int col, char *scratch,
                               size_t cap) {
  (void)ctx;
  const CTUI_WM_WIDGET_ITEM *w = &g_widgets.items[row];
  if (col == 0) {
    snprintf(scratch, cap, "%s%s", w->widget, w->container ? " ›" : "");
    return scratch;
  }
  if (col == 1) {
    return !g_widgets.container ? "whole" : w->size[0] ? w->size : "share";
  }
  return w->options;
}

static unsigned char widget_fg(void *ctx, int row) {
  (void)ctx;
  return g_widgets.items[row].container ? g_sh.style.title_fg : 0;
}

/* the widgets of what g_zat names, shown from the file */
static int zone_show(void) {
  char err[256];
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  CTUI_JSON *doc = text ? ctui_json_parse(text, NULL, 0) : NULL;
  ctui_wm_widgets_free(&g_widgets);
  int rc = doc ? ctui_wm_widgets_load(doc, &g_zat, &g_widgets) : -1;
  ctui_json_free(doc);
  free(text);
  g_widgets_table.count = rc == 0 ? g_widgets.count : 0;
  ctui_table_select(&g_widgets_table, 0);
  return rc;
}

/* "DP-1 / widgets › row" for the level shown */
void ctui_wm_settings_zone_crumb(char *out, size_t cap) {
  const CTUI_WM_ZONE_ITEM *z = &g_zones.items[g_zone_sel];
  size_t len = (size_t)snprintf(out, cap, "%s / %s", z->screen, z->zone);
  /* after "content": ("children", "[N]") pairs, one per level */
  for (int i = 6; i < g_zat.n && len < cap; i += 2) {
    len += (size_t)snprintf(out + len, cap - len, " › %s", g_zat.el[i]);
  }
  if (len < cap) {
    snprintf(out + len, cap - len, ": %s%s", g_widgets.kind,
             g_widgets.container ? "" : " (the one widget)");
  }
}

void ctui_wm_settings_zone_open(int i) {
  if (i < 0 || i >= g_zones.count) {
    return;
  }
  g_zone_sel = i;
  ctui_wm_zpath_content(&g_zat, g_zones.items[i].screen, g_zones.items[i].zone);
  if (zone_show() != 0) {
    ctui_wm_settings_status(1, "That zone has no content to show.");
    return;
  }
  g_zback[0] = g_zones_table.selected;
  g_zlevel = 1;
}

void ctui_wm_settings_zone_into(int i) {
  if (!g_widgets.container || !g_widgets.items[i].container ||
      g_zlevel >= CTUI_WM_ZPATH_MAX - 1) {
    ctui_wm_settings_status(0, "%s",
                            g_widgets.container
                                ? "Only a row or a column has widgets inside."
                                : "This zone holds one widget.");
    return;
  }
  g_zback[g_zlevel] = i;
  ctui_wm_zpath_push(&g_zat, "children", 0);
  ctui_wm_zpath_push(&g_zat, NULL, i);
  if (zone_show() != 0) {
    ctui_wm_zpath_pop(&g_zat);
    ctui_wm_zpath_pop(&g_zat);
    zone_show();
    return;
  }
  g_zlevel++;
}

static void zone_up(void) {
  g_zlevel--;
  if (g_zlevel == 0) {
    ctui_table_select(&g_zones_table, g_zback[0]);
    return;
  }
  ctui_wm_zpath_pop(&g_zat);
  ctui_wm_zpath_pop(&g_zat);
  zone_show();
  ctui_table_select(&g_widgets_table, g_zback[g_zlevel]);
}

/* an edit of the listed widgets, then the list (and the rest) from the
 * file */
enum { Z_SWAP, Z_REMOVE, Z_INSERT, Z_SIZE };
static int g_zop, g_zi;
static char g_zsize[sizeof g_dlg_buf];
static CTUI_JSON g_zwidget; /* Z_INSERT's */

static char *zone_write(const char *text, char *err, size_t cap) {
  switch (g_zop) {
  case Z_SWAP:
    return ctui_wm_widgets_swap(text, &g_zat, g_zi, err, cap);
  case Z_REMOVE:
    return ctui_wm_widgets_remove(text, &g_zat, g_zi, err, cap);
  case Z_INSERT:
    return ctui_wm_widgets_insert(text, &g_zat, g_zi, &g_zwidget, err, cap);
  default:
    return ctui_wm_widgets_size(text, &g_zat, g_zi, g_zsize, err, cap);
  }
}

static void zone_edit(int op, int i, int select) {
  g_zop = op;
  g_zi = i;
  ctui_wm_settings_list_commit(zone_write);
  ctui_table_select(&g_widgets_table, select);
}

static void zone_remove_done(int pick) {
  if (pick == 0) {
    zone_edit(Z_REMOVE, g_zi, g_zi);
  }
}

static void zone_size_ask(int i, const char *size, const char *problem);

static void zone_size_done(int pick) {
  if (pick != 0) {
    return;
  }
  char why[128];
  if (ctui_wm_widgets_check_size(g_dlg_buf, why, sizeof why) != 0) {
    char again[sizeof g_dlg_buf];
    snprintf(again, sizeof again, "%s", g_dlg_buf);
    zone_size_ask(g_zi, again, why);
    return;
  }
  snprintf(g_zsize, sizeof g_zsize, "%s", g_dlg_buf);
  zone_edit(Z_SIZE, g_zi, g_zi);
}

static void zone_size_ask(int i, const char *size, const char *problem) {
  g_zi = i;
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "%s%s%sAlong the %s: cells (8), or a share of what the fixed "
           "ones leave (45%%). Empty: an even share of the rest.",
           problem ? "✗ " : "", problem ? problem : "", problem ? ". " : "",
           strcmp(g_widgets.kind, "row") == 0 ? "row (columns)"
                                              : "column (rows)");
  static char title[96];
  snprintf(title, sizeof title, "The %s's size", g_widgets.items[i].widget);
  ctui_wm_settings_dialog_open(title, zone_size_done, 0, "Save", "Cancel",
                               DLG_END);
  g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf,
                             .cap = 32,
                             .placeholder = "share",
                             .style = &g_sh.style};
  ctui_entry_set(&g_dlg_entry, size);
  g_dlg.entry = &g_dlg_entry;
  g_dlg.width = 56;
}

/* adding: the kind picked, then (if it needs one) its value asked */
static CTUI_WM_XKB_ITEM g_kind_items[32];
static const CTUI_WM_WIDGET_KIND *g_add_kind;
static CTUI_JSON g_add_vals[2];
static char *g_add_keys[2];

/* a new zone being made: its screen and name, then the widget picked for
 * it (the same picker and question as adding a widget) */
static int g_zone_new;
static char g_zone_new_screen[64], g_zone_new_name[64];

static void zone_new_commit(void);

/* g_zwidget: the widget picked (g_add_kind), with the value it needs; a
 * row or column gets a clock to start from */
static void widget_build(const char *value) {
  g_add_keys[0] = "widget";
  g_add_vals[0] =
      (CTUI_JSON){.type = CTUI_JSON_STRING, .string = (char *)g_add_kind->name};
  g_zwidget = (CTUI_JSON){.type = CTUI_JSON_OBJECT,
                          .count = 1,
                          .items = g_add_vals,
                          .keys = g_add_keys};
  if (g_add_kind->needs) {
    g_add_keys[1] = (char *)g_add_kind->needs;
    g_add_vals[1] =
        (CTUI_JSON){.type = CTUI_JSON_STRING, .string = (char *)value};
    g_zwidget.count = 2;
  }
  CTUI_JSON kid[1], kids;
  char *kid_key[1] = {"widget"};
  CTUI_JSON kid_name = {.type = CTUI_JSON_STRING, .string = "clock"};
  if (strcmp(g_add_kind->name, "row") == 0 ||
      strcmp(g_add_kind->name, "column") == 0) {
    /* a container needs a widget in it: a clock to start from */
    kid[0] = (CTUI_JSON){.type = CTUI_JSON_OBJECT,
                         .count = 1,
                         .items = &kid_name,
                         .keys = kid_key};
    kids = (CTUI_JSON){.type = CTUI_JSON_ARRAY, .count = 1, .items = kid};
    g_add_keys[1] = "children";
    g_add_vals[1] = kids;
    g_zwidget.count = 2;
  }
  if (g_zone_new) {
    zone_new_commit(); /* kid, kids are still in scope here */
    return;
  }
  int at = g_widgets.count ? g_widgets_table.selected + 1 : 0;
  zone_edit(Z_INSERT, at, at);
}

static void zone_insert(const char *value) { widget_build(value); }

static void zone_add_value_done(int pick) {
  if (pick != 0) {
    g_zone_new = 0;
    return;
  }
  if (!g_dlg_buf[0]) {
    ctui_wm_settings_status(1, "Not added: the %s needs its %s.",
                            g_add_kind->name, g_add_kind->needs);
    g_zone_new = 0;
    return;
  }
  zone_insert(g_dlg_buf);
  g_zone_new = 0;
}

static void zone_add_chosen(const char *name) {
  g_add_kind = NULL;
  for (int i = 0; i < ctui_wm_widget_kind_count; i++) {
    if (strcmp(ctui_wm_widget_kinds[i].name, name) == 0) {
      g_add_kind = &ctui_wm_widget_kinds[i];
    }
  }
  if (!g_add_kind) {
    return;
  }
  if (!g_add_kind->needs) {
    zone_insert(NULL);
    g_zone_new = 0;
    return;
  }
  snprintf(g_dlg_text, sizeof g_dlg_text, "%s", g_add_kind->prompt);
  static char title[64];
  snprintf(title, sizeof title, "A new %s", g_add_kind->name);
  ctui_wm_settings_dialog_open(title, zone_add_value_done, 0, "Add", "Cancel",
                               DLG_END);
  g_dlg_entry = (CTUI_ENTRY){
      .buf = g_dlg_buf, .cap = sizeof g_dlg_buf, .style = &g_sh.style};
  ctui_entry_clear(&g_dlg_entry);
  g_dlg.entry = &g_dlg_entry;
  g_dlg.width = 60;
}

static void zone_add(void) {
  int n = 0;
  for (; n < ctui_wm_widget_kind_count && n < 32; n++) {
    g_kind_items[n] =
        (CTUI_WM_XKB_ITEM){.name = (char *)ctui_wm_widget_kinds[n].name,
                           .desc = (char *)ctui_wm_widget_kinds[n].about};
  }
  g_pick.items = g_kind_items;
  g_pick.n = n;
  g_pick.check = CTUI_WM_CHECK_NONE;
  g_pick.chosen = zone_add_chosen;
  if (g_zone_new) {
    snprintf(g_pick.title, sizeof g_pick.title, " What %s holds ",
             g_zone_new_name);
  } else {
    snprintf(g_pick.title, sizeof g_pick.title,
             " A widget to add after "
             "the selected one ");
  }
  ctui_wm_settings_pick_show("");
}

/* --- new zones and screens, deleting them --- */

static char *zone_new_write(const char *text, char *err, size_t cap) {
  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  char *out = ctui_wm_zone_new(text, doc, g_zone_new_screen, g_zone_new_name,
                               &g_zwidget, err, cap);
  ctui_json_free(doc);
  return out;
}

static void zone_new_commit(void) {
  ctui_wm_settings_list_commit(zone_new_write);
  ctui_wm_settings_status(0,
                          "%s / %s made, a box in the middle: l moves it "
                          "(the layout editor).",
                          g_zone_new_screen, g_zone_new_name);
}

static void zone_new_name_done(int pick) {
  if (pick != 0) {
    return;
  }
  char why[128];
  if (ctui_wm_zone_check_name(g_dlg_buf, why, sizeof why) != 0) {
    ctui_wm_settings_status(1, "Not made: %s.", why);
    return;
  }
  snprintf(g_zone_new_name, sizeof g_zone_new_name, "%.63s", g_dlg_buf);
  g_zone_new = 1;
  zone_add(); /* the widget next */
}

static void zone_new_ask(void) {
  const char *screen =
      g_zones.count ? g_zones.items[g_zones_table.selected].screen : "";
  if (!screen[0]) {
    ctui_wm_settings_status(1, "No screen yet: A adds one.");
    return;
  }
  snprintf(g_zone_new_screen, sizeof g_zone_new_screen, "%s", screen);
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "A new zone on %s: its name. Its widget comes next; it starts as "
           "a box in the middle of the screen, for the layout editor (l).",
           screen);
  ctui_wm_settings_dialog_open("A new zone", zone_new_name_done, 0, "Next",
                               "Cancel", DLG_END);
  g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf,
                             .cap = 60,
                             .placeholder = "its name",
                             .style = &g_sh.style};
  ctui_entry_clear(&g_dlg_entry);
  g_dlg.entry = &g_dlg_entry;
  g_dlg.width = 60;
}

static char g_zdel_screen[64], g_zdel_zone[64];

static char *zone_delete_write(const char *text, char *err, size_t cap) {
  return g_zdel_zone[0]
             ? ctui_wm_zone_delete(text, g_zdel_screen, g_zdel_zone, err, cap)
             : ctui_wm_screen_delete(text, g_zdel_screen, err, cap);
}

static void zone_delete_done(int pick) {
  if (pick == 0) {
    ctui_wm_settings_list_commit(zone_delete_write);
  }
}

/* the selected zone (whole = 0), or its whole screen */
static void zone_delete_ask(int whole) {
  if (!g_zones.count) {
    return;
  }
  const CTUI_WM_ZONE_ITEM *z = &g_zones.items[g_zones_table.selected];
  snprintf(g_zdel_screen, sizeof g_zdel_screen, "%s", z->screen);
  snprintf(g_zdel_zone, sizeof g_zdel_zone, "%s", whole ? "" : z->zone);
  int zones = 0;
  for (int i = 0; i < g_zones.count; i++) {
    zones += !strcmp(g_zones.items[i].screen, z->screen);
  }
  static char title[160];
  if (whole) {
    snprintf(title, sizeof title, "Delete the screen %s?", z->screen);
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "Its %d zone%s go%s, with the comment lines above %s. The "
             "monitor stays; ctui-wm just leaves it alone.",
             zones, zones == 1 ? "" : "s", zones == 1 ? "es" : "",
             zones == 1 ? "it" : "them");
  } else {
    snprintf(title, sizeof title, "Delete %s / %s?", z->screen, z->zone);
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "The zone goes, with its widgets and the comment lines above "
             "it.%s",
             z->terminal ? " A terminal zone's tabs and shells end with it."
                         : "");
  }
  ctui_wm_settings_dialog_open(title, zone_delete_done, 1, "Delete", "Keep it",
                               DLG_END);
}

static char g_screen_new[64];

static char *screen_new_write(const char *text, char *err, size_t cap) {
  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  char *out = ctui_wm_screen_new(text, doc, g_screen_new, err, cap);
  ctui_json_free(doc);
  return out;
}

static void screen_new_done(int pick) {
  if (pick != 0) {
    return;
  }
  snprintf(g_screen_new, sizeof g_screen_new, "%.63s", g_dlg_buf);
  ctui_wm_settings_list_commit(screen_new_write);
}

static void screen_new_ask(void) {
  /* the first monitor the compositor has that the config doesn't */
  char guess[64] = "", seen[256] = "";
  if (!g_om) {
    g_om = ctui_wm_outman_open(g_om_err, sizeof g_om_err);
  }
  const CTUI_WM_OUTHEAD *heads = NULL;
  int n = g_om ? ctui_wm_outman_heads(g_om, &heads) : 0;
  for (int h = 0; h < n; h++) {
    int known = 0;
    for (int i = 0; i < g_zones.count && !known; i++) {
      known = !strcmp(g_zones.items[i].screen, heads[h].name);
    }
    size_t l = strlen(seen);
    snprintf(seen + l, sizeof seen - l, "%s%s", l ? ", " : "", heads[h].name);
    if (!known && !guess[0]) {
      snprintf(guess, sizeof guess, "%s", heads[h].name);
    }
  }
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "A monitor for ctui-wm to use: its connector's name%s%s. It "
           "starts with a top bar and a clock.",
           seen[0] ? " (here: " : "", seen[0] ? seen : "");
  if (seen[0]) {
    size_t l = strlen(g_dlg_text);
    /* close the parenthesis after the list */
    char *dot = strstr(g_dlg_text, ". It starts");
    if (dot && l + 1 < sizeof g_dlg_text) {
      memmove(dot + 1, dot, strlen(dot) + 1);
      *dot = ')';
    }
  }
  ctui_wm_settings_dialog_open("A new screen", screen_new_done, 0, "Add",
                               "Cancel", DLG_END);
  g_dlg_entry = (CTUI_ENTRY){
      .buf = g_dlg_buf, .cap = 60, .placeholder = "DP-2", .style = &g_sh.style};
  ctui_entry_set(&g_dlg_entry, guess);
  g_dlg.entry = &g_dlg_entry;
  g_dlg.width = 64;
}

/* --- a widget's own settings: key = value rows in a box --- */

static struct {
  CTUI_WM_ZPATH at;
  int container, i;
  CTUI_WM_WIDGET_OPT opts[CTUI_WM_WIDGET_OPTS];
  int n;
  CTUI_FORM_ROW rows[CTUI_WM_WIDGET_OPTS + 5];
  CTUI_ENTRY entries[CTUI_WM_WIDGET_OPTS];
  char texts[CTUI_WM_WIDGET_OPTS][512];
  int add_row, save_row;
  char title[160];
  char new_key[64], new_value[512];
} g_wo;

static void opts_open(int i);

static char *opts_write(const char *text, char *err, size_t cap) {
  char *cur = strdup(text);
  for (int k = 0; cur && k < g_wo.n; k++) {
    if (!strcmp(g_wo.texts[k], g_wo.opts[k].value)) {
      continue;
    }
    char *next = ctui_wm_widget_opt_set(cur, &g_wo.at, g_wo.container, g_wo.i,
                                        g_wo.opts[k].key, g_wo.texts[k],
                                        g_wo.opts[k].is_string, err, cap);
    free(cur);
    cur = next;
  }
  return cur;
}

static char *opts_add_write(const char *text, char *err, size_t cap) {
  return ctui_wm_widget_opt_set(text, &g_wo.at, g_wo.container, g_wo.i,
                                g_wo.new_key, g_wo.new_value, -1, err, cap);
}

static void opts_add_done(int pick) {
  if (pick != 0) {
    opts_open(g_wo.i);
    return;
  }
  /* "key = value", or "key value" */
  char *eq = strchr(g_dlg_buf, '=');
  char *sp = strchr(g_dlg_buf, ' ');
  char *cut = eq ? eq : sp;
  if (!cut) {
    ctui_wm_settings_status(1, "Not added: a name, \"=\", then the value.");
    return;
  }
  size_t kl = (size_t)(cut - g_dlg_buf);
  while (kl && g_dlg_buf[kl - 1] == ' ') {
    kl--;
  }
  const char *v = cut + 1;
  while (*v == ' ') {
    v++;
  }
  snprintf(g_wo.new_key, sizeof g_wo.new_key, "%.*s", (int)kl, g_dlg_buf);
  snprintf(g_wo.new_value, sizeof g_wo.new_value, "%s", v);
  if (!g_wo.new_value[0]) {
    ctui_wm_settings_status(1, "Not added: %s needs a value.", g_wo.new_key);
    return;
  }
  ctui_wm_settings_list_commit(opts_add_write);
  opts_open(g_wo.i);
}

static void opts_save(void) {
  if (g_box.form.focus == g_wo.add_row) {
    g_box.open = 0;
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "name = value (JSON: 5, true, \"text\", [1, 2]; anything else "
             "is taken as text). The keys each widget knows: its section in "
             "the manual (ctui-wm docs widgets).");
    ctui_wm_settings_dialog_open("Add a setting", opts_add_done, 0, "Add",
                                 "Cancel", DLG_END);
    g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf,
                               .cap = sizeof g_dlg_buf,
                               .placeholder = "format = \"%H:%M\"",
                               .style = &g_sh.style};
    ctui_entry_clear(&g_dlg_entry);
    g_dlg.entry = &g_dlg_entry;
    g_dlg.width = 70;
    return;
  }
  g_box.open = 0;
  ctui_wm_settings_list_commit(opts_write);
}

/* widget i of the list shown (the one widget when it isn't a list) */
static void opts_open(int i) {
  char err[256];
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  CTUI_JSON *doc = text ? ctui_json_parse(text, NULL, 0) : NULL;
  free(text);
  g_wo.at = g_zat;
  g_wo.container = g_widgets.container;
  g_wo.i = i;
  g_wo.n = doc ? ctui_wm_widget_opts(doc, &g_zat, g_wo.container, i, g_wo.opts,
                                     CTUI_WM_WIDGET_OPTS)
               : -1;
  ctui_json_free(doc);
  if (g_wo.n < 0) {
    ctui_wm_settings_status(1, "No widget there to set up.");
    return;
  }
  int n = 0;
  for (int k = 0; k < g_wo.n; k++) {
    snprintf(g_wo.texts[k], sizeof g_wo.texts[k], "%s", g_wo.opts[k].value);
    g_wo.entries[k] = (CTUI_ENTRY){.buf = g_wo.texts[k],
                                   .cap = sizeof g_wo.texts[k],
                                   .placeholder = "(removed)",
                                   .style = &g_sh.style};
    ctui_entry_set(&g_wo.entries[k], g_wo.opts[k].value);
    g_wo.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                                     .label = g_wo.opts[k].key,
                                     .entry = &g_wo.entries[k]};
  }
  if (!g_wo.n) {
    g_wo.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING,
                                     .label = "nothing set: its defaults"};
  }
  g_wo.add_row = n;
  g_wo.rows[n++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Add a setting..."};
  g_wo.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  g_wo.save_row = n;
  g_wo.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  g_wo.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  snprintf(g_wo.title, sizeof g_wo.title,
           " The %s's settings (empty: "
           "removed) ",
           g_widgets.items[i].widget);
  ctui_wm_settings_box_open(g_wo.title, g_wo.rows, n, g_wo.save_row, opts_save,
                            NULL);
}

/* the zone settings box: its rows are settings (settings.h) bound to the
 * zone's paths, written on Save */
enum { ZS_LAYER, ZS_RESERVE, ZS_WINDOWS, ZS_SHARED, ZS_FACE, ZS_GAP, ZS_N };
static const char *const LAYERS[] = {"background", "bottom", "top", "overlay",
                                     NULL};
static struct {
  char screen[64], zone[64];
  CTUI_WM_SETTING s[ZS_N];
  int use[ZS_N]; /* the row applies to this zone */
  int map[ZS_N]; /* the form row of setting i, -1 */
  CTUI_FORM_ROW rows[ZS_N + 3];
  CTUI_FORM_ROW srows[ZS_N]; /* the settings' own rows */
  CTUI_ENTRY entries[ZS_N];
  char texts[ZS_N][CTUI_WM_SET_TEXT_CAP];
  int shown[ZS_N]; /* the values when it opened */
  char hints[ZS_N][160];
  int n, save;
  char title[160];
} g_zs;

static void zs_hints(void) {
  for (int i = 0; i < ZS_N; i++) {
    int r = g_zs.map[i];
    if (r >= 0) {
      g_zs.srows[i].value = g_zs.rows[r].value;
      ctui_wm_settings_hint(&g_zs.s[i], &g_zs.srows[i], g_zs.hints[i],
                            sizeof g_zs.hints[i]);
      g_zs.rows[r].hint = g_zs.hints[i][0] ? g_zs.hints[i] : NULL;
    }
  }
}

static char *zs_write(const char *text, char *err, size_t cap) {
  unsigned char dirty[ZS_N];
  for (int i = 0; i < ZS_N; i++) {
    int r = g_zs.map[i];
    dirty[i] = r >= 0 && g_zs.rows[r].value != g_zs.shown[i];
    if (r >= 0) {
      g_zs.srows[i].value = g_zs.rows[r].value;
    }
  }
  return ctui_wm_settings_write(text, g_zs.s, g_zs.srows, dirty, ZS_N, err,
                                cap);
}

static void zs_save(void) {
  g_box.open = 0;
  ctui_wm_settings_list_commit(zs_write);
}

void ctui_wm_settings_zone_settings(int i) {
  if (i < 0 || i >= g_zones.count) {
    return;
  }
  const CTUI_WM_ZONE_ITEM *z = &g_zones.items[i];
  snprintf(g_zs.screen, sizeof g_zs.screen, "%s", z->screen);
  snprintf(g_zs.zone, sizeof g_zs.zone, "%s", z->zone);
#define ZP(...)                                                                \
  {                                                                            \
    "screens", g_zs.screen, "zones", g_zs.zone, __VA_ARGS__                    \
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
  memcpy(g_zs.s, defs, sizeof defs);
  g_zs.use[ZS_LAYER] = g_zs.use[ZS_WINDOWS] = 1;
  g_zs.use[ZS_RESERVE] = z->edge;
  g_zs.use[ZS_SHARED] = g_zs.use[ZS_FACE] = !z->terminal;
  g_zs.use[ZS_GAP] = z->container;
  ctui_wm_settings_rows(g_zs.s, ZS_N, g_zs.srows, g_zs.entries, g_zs.texts);
  char err[256];
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  CTUI_JSON *doc = text ? ctui_json_parse(text, NULL, 0) : NULL;
  free(text);
  int n = 0;
  for (int k = 0; k < ZS_N; k++) {
    ctui_wm_settings_show(doc, &g_zs.s[k], &g_zs.srows[k]);
    g_zs.shown[k] = g_zs.srows[k].value;
    g_zs.map[k] = g_zs.use[k] ? n : -1;
    if (g_zs.use[k]) {
      g_zs.rows[n++] = g_zs.srows[k];
    }
  }
  ctui_json_free(doc);
  g_zs.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  g_zs.save = n;
  g_zs.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  g_zs.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  snprintf(g_zs.title, sizeof g_zs.title, " %s / %s ", z->screen, z->zone);
  ctui_wm_settings_box_open(g_zs.title, g_zs.rows, n, g_zs.save, zs_save,
                            zs_hints);
}

int ctui_wm_settings_zones_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  if (g_zlevel == 0) {
    int sel = g_zones_table.selected;
    if (g_zones.count &&
        (kp->type == CTUI_KEY_ENTER || kp->type == CTUI_KEY_RIGHT)) {
      ctui_wm_settings_zone_open(sel);
    } else if (g_zones.count && ch == 'e') {
      ctui_wm_settings_zone_settings(sel);
    } else if (ch == 'a') {
      zone_new_ask();
    } else if (g_zones.count && (ch == 'd' || kp->type == CTUI_KEY_DELETE)) {
      zone_delete_ask(0);
    } else if (ch == 'A') {
      screen_new_ask();
    } else if (g_zones.count && ch == 'D') {
      zone_delete_ask(1);
    } else if (ch == 'l') {
      if (ctui_wm_hub_alive(ctui_wm_hub_socket()) &&
          ctui_wm_hub_tell(ctui_wm_hub_socket(), "{\"cmd\":\"layout\","
                                                 "\"action\":\"edit\"}") == 0) {
        ctui_wm_settings_status(
            0, "The layout editor is on: drag the zones' edges, Enter "
               "saves, Esc drops it.");
      } else {
        ctui_wm_settings_status(1, "The layout editor needs ctui-wm running.");
      }
    } else {
      return ctui_table_key(&g_zones_table, kp) != CTUI_TABLE_NONE;
    }
    return 1;
  }
  int sel = g_widgets_table.selected;
  int many = g_widgets.container;
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_LEFT) {
    zone_up();
  } else if (kp->type == CTUI_KEY_ENTER || kp->type == CTUI_KEY_RIGHT) {
    ctui_wm_settings_zone_into(sel);
  } else if (ch == 'e' && g_zlevel == 1) {
    ctui_wm_settings_zone_settings(g_zone_sel);
  } else if (ch == 'o' && g_widgets.count) {
    opts_open(sel);
  } else if (!many && (ch == 'a' || ch == 'd' || ch == 's' || ch == '[' ||
                       ch == ']' || kp->type == CTUI_KEY_DELETE)) {
    ctui_wm_settings_status(0,
                            "This zone holds one widget (%s); for more, its "
                            "content has to be a row or a column (by hand, "
                            "for now).",
                            g_widgets.kind);
  } else if (ch == 'a') {
    zone_add();
  } else if (ch == 'd' || kp->type == CTUI_KEY_DELETE) {
    if (g_widgets.count <= 1) {
      ctui_wm_settings_status(1, "A row or column needs a widget in it.");
    } else {
      g_zi = sel;
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "The %s goes from the zone, with its settings and the "
               "comment lines above it.",
               g_widgets.items[sel].widget);
      ctui_wm_settings_dialog_open("Remove the widget?", zone_remove_done, 1,
                                   "Remove", "Keep it", DLG_END);
    }
  } else if (ch == 's') {
    zone_size_ask(sel, g_widgets.items[sel].size, NULL);
  } else if (ch == '[' || ch == ']') {
    int with = ch == '[' ? sel - 1 : sel + 1;
    if (with >= 0 && with < g_widgets.count) {
      zone_edit(Z_SWAP, sel < with ? sel : with, with);
    }
  } else {
    return ctui_table_key(&g_widgets_table, kp) != CTUI_TABLE_NONE;
  }
  return 1;
}

void ctui_wm_settings_zones_init(void) {
  g_zones_table = (CTUI_TABLE){.columns = ZONE_COLUMNS,
                               .column_count = 3,
                               .header = 1,
                               .sort_col = -1,
                               .cell = zone_cell,
                               .style = &g_sh.style};
  g_widgets_table = (CTUI_TABLE){.columns = WIDGET_COLUMNS,
                                 .column_count = 3,
                                 .header = 1,
                                 .sort_col = -1,
                                 .cell = widget_cell,
                                 .row_fg = widget_fg,
                                 .style = &g_sh.style};
}

void ctui_wm_settings_zones_free(void) {
  ctui_wm_zones_free(&g_zones);
  ctui_wm_widgets_free(&g_widgets);
}
