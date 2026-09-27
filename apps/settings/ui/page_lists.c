/* ctui-settings' Keys and Window rules pages: tables over the config's
 * lists, the rule editor (settings_internal.h) */
#define _GNU_SOURCE /* PATH_MAX (system.h) */

#include "settings_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- the pages' state (worked further down, drawn in draw.c) --- */

CTUI_WM_KEYS g_keys;
CTUI_WM_RULE_LIST g_rules;
CTUI_TABLE g_keys_table, g_rules_table;
/* the rule editor's choices: the config's zones (by name, any screen's)
 * and screens, "default" first */
char g_zone_names[MAX_NAMES][64], g_output_names[MAX_NAMES][64];
const char *g_zone_opts[MAX_NAMES + 2], *g_output_opts[MAX_NAMES + 2];
int g_zone_count, g_output_count;

void ctui_wm_settings_add_name(char (*names)[64], const char **opts, int *count,
                               const char *name) {
  for (int i = 1; i < *count; i++) {
    if (strcmp(opts[i], name) == 0) {
      return;
    }
  }
  if (*count <= MAX_NAMES) {
    snprintf(names[*count - 1], 64, "%s", name);
    opts[*count] = names[*count - 1];
    (*count)++;
  }
}

/* --- the list pages: keys, window rules --- */

static char g_edit_key[256]; /* the key the action dialog is about */

/* text with the list edit made by write(), committed; the lists (and
 * everything else) shown from the file after it */
void ctui_wm_settings_list_commit(char *(*write)(const char *text, char *err,
                                                 size_t cap)) {
  char err[512];
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  if (!text) {
    ctui_wm_settings_status(1, "Can't read the config: %s", err);
    return;
  }
  char *cur = write(text, err, sizeof err);
  if (!cur) {
    ctui_wm_settings_status(1, "Not saved: %s", err);
  } else if (ctui_wm_settings_commit(text, cur, "") == 0) {
    ctui_wm_settings_show_all(cur, 1);
  } else {
    ctui_wm_settings_show_all(text, 1); /* the lists back to what's saved */
  }
  free(cur);
  free(text);
}

/* keys */

static const CTUI_TABLE_COLUMN KEY_COLUMNS[] = {
    {.title = "Key", .width = 24},
    {.title = "Does"},
    {.title = "", .width = 12},
};

static const char *key_cell(void *ctx, int row, int col, char *scratch,
                            size_t cap) {
  (void)ctx;
  const CTUI_WM_KEYS_ITEM *it = &g_keys.items[row];
  if (col == 0) {
    return it->key;
  }
  if (col == 1) {
    if (it->from == CTUI_WM_KEYS_UNBOUND) {
      snprintf(scratch, cap, "nothing (was: %s)", it->dflt);
      return scratch;
    }
    if (it->from == CTUI_WM_KEYS_CHANGED) {
      snprintf(scratch, cap, "%s (was: %s)", it->action, it->dflt);
      return scratch;
    }
    return it->action[0] ? it->action : "nothing";
  }
  return it->bad                            ? "✗ refused"
         : it->from == CTUI_WM_KEYS_CHANGED ? "yours"
         : it->from == CTUI_WM_KEYS_UNBOUND ? "unbound"
         : it->from == CTUI_WM_KEYS_ADDED   ? "yours"
                                            : "";
}

static unsigned char key_fg(void *ctx, int row) {
  (void)ctx;
  const CTUI_WM_KEYS_ITEM *it = &g_keys.items[row];
  return it->bad                            ? g_sh.style.error_fg
         : it->from == CTUI_WM_KEYS_UNBOUND ? g_sh.style.dim_fg
         : it->from != CTUI_WM_KEYS_DEFAULT ? g_sh.style.mark_fg
                                            : 0;
}

static const char *g_write_key, *g_write_action;

static char *key_write(const char *text, char *err, size_t cap) {
  return ctui_wm_keys_write(text, g_write_key, g_write_action, err, cap);
}

/* key bound to action ("" = nothing, NULL = its default again) */
static void key_set(const char *key, const char *action) {
  g_write_key = key;
  g_write_action = action;
  ctui_wm_settings_list_commit(key_write);
  int i = ctui_wm_keys_find(&g_keys, key);
  if (i >= 0) {
    ctui_table_select(&g_keys_table, i);
  }
}

static void key_action_done(int pick) {
  if (pick != 0) {
    return;
  }
  char why[256];
  if (g_dlg_buf[0] &&
      ctui_wm_keys_check_action(g_dlg_buf, why, sizeof why) != 0) {
    char again[256];
    snprintf(again, sizeof again, "%s", g_dlg_buf);
    ctui_wm_settings_key_action_ask(g_edit_key, again, why);
    return;
  }
  key_set(g_edit_key, g_dlg_buf);
}

/* what key does, asked (problem: why the last answer wasn't taken) */
void ctui_wm_settings_key_action_ask(const char *key, const char *action,
                                     const char *problem) {
  char acts[768];
  ctui_wm_keys_actions(acts, sizeof acts);
  snprintf(g_edit_key, sizeof g_edit_key, "%s", key);
  snprintf(g_dlg_text, sizeof g_dlg_text, "%s%s%sEmpty: nothing. %s.",
           problem ? "✗ " : "", problem ? problem : "", problem ? ". " : "",
           acts);
  static char title[96];
  snprintf(title, sizeof title, "What %s does", key);
  ctui_wm_settings_dialog_open(title, key_action_done, 0, "Save", "Cancel",
                               DLG_END);
  g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf,
                             .cap = sizeof g_dlg_buf,
                             .placeholder = "an action",
                             .style = &g_sh.style};
  ctui_entry_set(&g_dlg_entry, action);
  g_dlg.entry = &g_dlg_entry;
  g_dlg.width = 70;
}

static void key_new_ask(const char *spec, const char *problem);

static void key_new_done(int pick) {
  if (pick != 0) {
    return;
  }
  char why[256], spec[sizeof g_dlg_buf];
  snprintf(spec, sizeof spec, "%s", g_dlg_buf);
  if (ctui_wm_keys_check_key(spec, why, sizeof why) != 0) {
    key_new_ask(spec, why);
    return;
  }
  int i = ctui_wm_keys_find(&g_keys, spec);
  if (i >= 0) { /* bound already: that one, to change */
    ctui_table_select(&g_keys_table, i);
    ctui_wm_settings_key_action_ask(g_keys.items[i].key, g_keys.items[i].action,
                                    NULL);
    return;
  }
  ctui_wm_settings_key_action_ask(spec, "", NULL);
}

static void key_new_ask(const char *spec, const char *problem) {
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "%s%s%smod+mod+key: super+t, ctrl+alt+delete, super+shift+f1, "
           "XF86AudioPlay. Mods: super, ctrl, alt, shift; keys by xkb's "
           "names. \"super\" alone is a tap of it.",
           problem ? "✗ " : "", problem ? problem : "", problem ? ". " : "");
  ctui_wm_settings_dialog_open("A new key", key_new_done, 0, "Next", "Cancel",
                               DLG_END);
  g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf,
                             .cap = sizeof g_dlg_buf,
                             .placeholder = "super+t",
                             .style = &g_sh.style};
  ctui_entry_set(&g_dlg_entry, spec);
  g_dlg.entry = &g_dlg_entry;
  g_dlg.width = 64;
}

int ctui_wm_settings_keys_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const CTUI_WM_KEYS_ITEM *it =
      g_keys.count ? &g_keys.items[g_keys_table.selected] : NULL;
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  if (it && (kp->type == CTUI_KEY_ENTER || ch == 'e')) {
    ctui_wm_settings_key_action_ask(it->key, it->action, NULL);
  } else if (ch == 'a' || ch == 'n') {
    key_new_ask("", NULL);
  } else if (it && (ch == 'd' || kp->type == CTUI_KEY_DELETE)) {
    if (!it->action[0] && it->from != CTUI_WM_KEYS_ADDED) {
      ctui_wm_settings_status(0, "%s does nothing already.", it->key);
    } else {
      char key[64];
      snprintf(key, sizeof key, "%s", it->key);
      key_set(key, "");
    }
  } else if (it && ch == 'r') {
    if (it->from == CTUI_WM_KEYS_CHANGED || it->from == CTUI_WM_KEYS_UNBOUND) {
      char key[64];
      snprintf(key, sizeof key, "%s", it->key);
      key_set(key, NULL);
    } else {
      ctui_wm_settings_status(0, "%s",
                              it->from == CTUI_WM_KEYS_ADDED
                                  ? "One of yours: no default to go back to (d "
                                    "removes it)."
                                  : "That's the default already.");
    }
  } else {
    return ctui_table_key(&g_keys_table, kp) != CTUI_TABLE_NONE;
  }
  return 1;
}

/* window rules */

static const CTUI_TABLE_COLUMN RULE_COLUMNS[] = {
    {.title = "App id", .width = 30},
    {.title = "Gets"},
};

static const char *rule_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  const CTUI_WM_RULE_ITEM *r = &g_rules.items[row];
  if (col == 0) {
    return r->app_id;
  }
  ctui_wm_rules_describe(r, scratch, cap);
  return scratch[0] ? scratch : "nothing";
}

static CTUI_WM_RULES_OP g_rule_op;
static int g_rule_at;

static char *rules_write(const char *text, char *err, size_t cap) {
  return ctui_wm_rules_edit(text, &g_rules, g_rule_op, g_rule_at, err, cap);
}

/* g_rules changed by op at i: into the config */
static void rules_commit(CTUI_WM_RULES_OP op, int i) {
  g_rule_op = op;
  g_rule_at = i;
  ctui_wm_settings_list_commit(rules_write);
}

/* the rule editor */
enum {
  RE_APP,
  RE_FRAME,
  RE_FLOAT,
  RE_ZONE,
  RE_OUTPUT,
  RE_GAP,
  RE_SAVE,
  RE_CANCEL,
  RE_ROWS
};
static const char *const FRAME_OPTS[] = {"default", "always", "never"};
static const char *const FLOAT_OPTS[] = {"default", "floats", "tiled"};

static struct {
  int index; /* the rule edited; -1 = a new one */
  char app[128];
  CTUI_ENTRY app_entry;
  CTUI_FORM_ROW rows[RE_ROWS];
  char problem[128];
} g_re;

/* the choice showing name in opts (added to them if it isn't there) */
static int opt_of(const char **opts, int *count, char (*names)[64],
                  const char *name) {
  if (!name[0]) {
    return 0;
  }
  ctui_wm_settings_add_name(names, opts, count, name);
  for (int i = 1; i < *count; i++) {
    if (strcmp(opts[i], name) == 0) {
      return i;
    }
  }
  return 0;
}

static void rule_save(void);
static void rule_hints(void);

void ctui_wm_settings_rule_edit(int index) {
  const CTUI_WM_RULE_ITEM blank = {.frame = -1, .floating = -1};
  const CTUI_WM_RULE_ITEM *r = index >= 0 ? &g_rules.items[index] : &blank;
  g_re.index = index;
  g_re.problem[0] = '\0';
  g_re.app_entry = (CTUI_ENTRY){.buf = g_re.app,
                                .cap = sizeof g_re.app,
                                .placeholder = "zen, org.kde.*, steam_app_*",
                                .style = &g_sh.style};
  ctui_entry_set(&g_re.app_entry, r->app_id);
  CTUI_FORM_ROW *w = g_re.rows;
  w[RE_APP] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "App id", .entry = &g_re.app_entry};
  w[RE_FRAME] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                .label = "Frame",
                                .options = FRAME_OPTS,
                                .option_count = 3,
                                .value = r->frame < 0 ? 0
                                         : r->frame   ? 1
                                                      : 2};
  w[RE_FLOAT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                .label = "Opens",
                                .options = FLOAT_OPTS,
                                .option_count = 3,
                                .value = r->floating < 0 ? 0
                                         : r->floating   ? 1
                                                         : 2};
  w[RE_ZONE] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_CHOICE,
      .label = "Fills zone",
      .value = opt_of(g_zone_opts, &g_zone_count, g_zone_names, r->zone)};
  w[RE_ZONE].options = g_zone_opts;
  w[RE_ZONE].option_count = g_zone_count;
  w[RE_OUTPUT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                 .label = "On monitor",
                                 .value = opt_of(g_output_opts, &g_output_count,
                                                 g_output_names, r->output)};
  w[RE_OUTPUT].options = g_output_opts;
  w[RE_OUTPUT].option_count = g_output_count;
  w[RE_GAP] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  w[RE_SAVE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  w[RE_CANCEL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  ctui_wm_settings_box_open(index >= 0 ? " A window rule "
                                       : " A new window rule ",
                            g_re.rows, RE_ROWS, RE_SAVE, rule_save, rule_hints);
}

static void rule_hints(void) {
  CTUI_FORM_ROW *w = g_re.rows;
  w[RE_APP].hint = g_re.problem[0] ? g_re.problem : "a glob: * ? [...]";
  w[RE_FRAME].hint = w[RE_FRAME].value == 1   ? "even if it draws its own"
                     : w[RE_FRAME].value == 2 ? "not even a border"
                                              : NULL;
  w[RE_FLOAT].hint = w[RE_FLOAT].value == 1 ? "centred, 2/3 of its area" : NULL;
  w[RE_ZONE].hint = w[RE_ZONE].value ? "of the screen it opens on" : NULL;
}

static void rule_save(void) {
  if (!g_re.app[0]) {
    snprintf(g_re.problem, sizeof g_re.problem, "✗ which app: an id");
    ctui_form_focus(&g_box.form, RE_APP);
    return;
  }
  int added = g_re.index < 0;
  int i = added ? ctui_wm_rules_add(&g_rules) : g_re.index;
  if (i < 0) {
    return;
  }
  CTUI_WM_RULE_ITEM *r = &g_rules.items[i];
  const CTUI_FORM_ROW *w = g_re.rows;
  snprintf(r->app_id, sizeof r->app_id, "%s", g_re.app);
  r->frame = w[RE_FRAME].value == 0 ? -1 : w[RE_FRAME].value == 1;
  r->floating = w[RE_FLOAT].value == 0 ? -1 : w[RE_FLOAT].value == 1;
  snprintf(r->zone, sizeof r->zone, "%s",
           w[RE_ZONE].value ? w[RE_ZONE].options[w[RE_ZONE].value] : "");
  snprintf(r->output, sizeof r->output, "%s",
           w[RE_OUTPUT].value ? w[RE_OUTPUT].options[w[RE_OUTPUT].value] : "");
  g_box.open = 0;
  rules_commit(added ? CTUI_WM_RULES_ADD : CTUI_WM_RULES_SET, i);
  ctui_table_select(&g_rules_table, i);
}

static int g_del_rule;

static void rule_delete_done(int pick) {
  if (pick == 0 && g_del_rule < g_rules.count) {
    ctui_wm_rules_remove(&g_rules, g_del_rule);
    rules_commit(CTUI_WM_RULES_REMOVE, g_del_rule);
  }
}

int ctui_wm_settings_rules_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int sel = g_rules_table.selected;
  int have = g_rules.count > 0;
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  if (have && (kp->type == CTUI_KEY_ENTER || ch == 'e')) {
    ctui_wm_settings_rule_edit(sel);
  } else if (ch == 'a' || ch == 'n') {
    ctui_wm_settings_rule_edit(-1);
  } else if (have && (ch == 'd' || kp->type == CTUI_KEY_DELETE)) {
    g_del_rule = sel;
    snprintf(g_dlg_text, sizeof g_dlg_text, "The rule for \"%s\" goes.",
             g_rules.items[sel].app_id);
    ctui_wm_settings_dialog_open("Delete the rule?", rule_delete_done, 1,
                                 "Delete", "Keep it", DLG_END);
  } else if (have && (ch == '[' || ch == ']')) {
    int to = ctui_wm_rules_move(&g_rules, sel, ch == '[' ? -1 : 1);
    if (to != sel) {
      rules_commit(CTUI_WM_RULES_SWAP, to < sel ? to : sel);
      ctui_table_select(&g_rules_table, to);
    }
  } else {
    return ctui_table_key(&g_rules_table, kp) != CTUI_TABLE_NONE;
  }
  return 1;
}

void ctui_wm_settings_lists_init(void) {
  g_keys_table = (CTUI_TABLE){.columns = KEY_COLUMNS,
                              .column_count = 3,
                              .header = 1,
                              .sort_col = -1,
                              .cell = key_cell,
                              .row_fg = key_fg,
                              .style = &g_sh.style};
  g_rules_table = (CTUI_TABLE){.columns = RULE_COLUMNS,
                               .column_count = 2,
                               .header = 1,
                               .sort_col = -1,
                               .cell = rule_cell,
                               .style = &g_sh.style};
}

void ctui_wm_settings_lists_free(void) {
  ctui_wm_keys_free(&g_keys);
  ctui_wm_rules_free(&g_rules);
}
