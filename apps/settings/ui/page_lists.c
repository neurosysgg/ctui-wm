/* ctui-settings' Keys and Window rules pages: tables over the config's
 * lists, the rule editor (settings_internal.h) */
#define _GNU_SOURCE /* PATH_MAX (system.h) */

#include "settings_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- the pages' state (worked further down, drawn in draw.c) --- */

/* the rule editor's choices: the config's zones (by name, any screen's)
 * and screens, "default" first */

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

/* text with the list edit made by write(), committed; the lists (and
 * everything else) shown from the file after it */
void ctui_wm_settings_list_commit(SETTINGS_UI *ui,
                                  char *(*write)(SETTINGS_UI *ui,
                                                 const char *text, char *err,
                                                 size_t cap)) {
  char err[512];
  char *text = ctui_wm_jsonedit_load(ui->sh.config, err, sizeof err);

  if (!text) {
    ctui_wm_settings_status(ui, 1, "Can't read the config: %s", err);
    return;
  }

  char *cur = write(ui, text, err, sizeof err);
  if (!cur) {
    ctui_wm_settings_status(ui, 1, "Not saved: %s", err);
  }

  else if (ctui_wm_settings_commit(ui, text, cur, "") == 0) {
    ctui_wm_settings_show_all(ui, cur, 1);
  }

  else {
    ctui_wm_settings_show_all(ui, text, 1); /* the lists back to what's saved */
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
  SETTINGS_UI *ui = ctx;
  const CTUI_WM_KEYS_ITEM *item = &ui->keys.items[row];

  if (col == 0) {
    return item->key;
  }

  if (col == 1) {
    if (item->from == CTUI_WM_KEYS_UNBOUND) {
      snprintf(scratch, cap, "nothing (was: %s)", item->dflt);
      return scratch;
    }

    if (item->from == CTUI_WM_KEYS_CHANGED) {
      snprintf(scratch, cap, "%s (was: %s)", item->action, item->dflt);
      return scratch;
    }

    return item->action[0] ? item->action : "nothing";
  }

  return item->bad                            ? "✗ refused"
         : item->from == CTUI_WM_KEYS_CHANGED ? "yours"
         : item->from == CTUI_WM_KEYS_UNBOUND ? "unbound"
         : item->from == CTUI_WM_KEYS_ADDED   ? "yours"
                                              : "";
}

static unsigned char key_fg(void *ctx, int row) {
  SETTINGS_UI *ui = ctx;
  const CTUI_WM_KEYS_ITEM *item = &ui->keys.items[row];
  return item->bad                            ? ui->sh.style.error_fg
         : item->from == CTUI_WM_KEYS_UNBOUND ? ui->sh.style.dim_fg
         : item->from != CTUI_WM_KEYS_DEFAULT ? ui->sh.style.mark_fg
                                              : 0;
}

static char *key_write(SETTINGS_UI *ui, const char *text, char *err,
                       size_t cap) {
  return ctui_wm_keys_write(text, ui->lists.write_key, ui->lists.write_action,
                            err, cap);
}

/* key bound to action ("" = nothing, NULL = its default again) */
static void key_set(SETTINGS_UI *ui, const char *key, const char *action) {
  ui->lists.write_key = key;
  ui->lists.write_action = action;
  ctui_wm_settings_list_commit(ui, key_write);
  int i = ctui_wm_keys_find(&ui->keys, key);

  if (i >= 0) {
    ctui_table_select(&ui->keys_table, i);
  }
}

static void key_action_done(SETTINGS_UI *ui, int pick) {
  if (pick != 0) {
    return;
  }

  char why[256];
  if (ui->dlg_buf[0] &&
      ctui_wm_keys_check_action(ui->dlg_buf, why, sizeof why) != 0) {
    char again[256];
    snprintf(again, sizeof again, "%s", ui->dlg_buf);
    ctui_wm_settings_key_action_ask(ui, ui->lists.edit_key, again, why);

    return;
  }

  key_set(ui, ui->lists.edit_key, ui->dlg_buf);
}

/* what key does, asked (problem: why the last answer wasn't taken) */
void ctui_wm_settings_key_action_ask(SETTINGS_UI *ui, const char *key,
                                     const char *action, const char *problem) {
  char acts[768];
  ctui_wm_keys_actions(acts, sizeof acts);
  snprintf(ui->lists.edit_key, sizeof ui->lists.edit_key, "%s", key);
  snprintf(ui->dlg_text, sizeof ui->dlg_text, "%s%s%sEmpty: nothing. %s.",
           problem ? "✗ " : "", problem ? problem : "", problem ? ". " : "",
           acts);
  char title[96];

  snprintf(title, sizeof title, "What %s does", key);
  ctui_wm_settings_dialog_open(ui, title, key_action_done, 0, "Save", "Cancel",
                               DLG_END);
  ui->dlg_entry = (CTUI_ENTRY){.buf = ui->dlg_buf,
                               .cap = sizeof ui->dlg_buf,
                               .placeholder = "an action",
                               .style = &ui->sh.style};
  ctui_entry_set(&ui->dlg_entry, action);
  ui->dlg.entry = &ui->dlg_entry;
  ui->dlg.width = 70;
}

static void key_new_ask(SETTINGS_UI *ui, const char *spec, const char *problem);

static void key_new_done(SETTINGS_UI *ui, int pick) {
  if (pick != 0) {
    return;
  }

  char why[256];
  char spec[sizeof ui->dlg_buf];

  snprintf(spec, sizeof spec, "%s", ui->dlg_buf);
  if (ctui_wm_keys_check_key(spec, why, sizeof why) != 0) {
    key_new_ask(ui, spec, why);
    return;
  }

  int i = ctui_wm_keys_find(&ui->keys, spec);
  if (i >= 0) {
    /* bound already: that one, to change */
    ctui_table_select(&ui->keys_table, i);
    ctui_wm_settings_key_action_ask(ui, ui->keys.items[i].key,
                                    ui->keys.items[i].action, NULL);
    return;
  }

  ctui_wm_settings_key_action_ask(ui, spec, "", NULL);
}

static void key_new_ask(SETTINGS_UI *ui, const char *spec,
                        const char *problem) {
  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "%s%s%smod+mod+key: super+t, ctrl+alt+delete, super+shift+f1, "
           "XF86AudioPlay. Mods: super, ctrl, alt, shift; keys by xkb's "
           "names. \"super\" alone is a tap of it.",
           problem ? "✗ " : "", problem ? problem : "", problem ? ". " : "");
  ctui_wm_settings_dialog_open(ui, "A new key", key_new_done, 0, "Next",
                               "Cancel", DLG_END);
  ui->dlg_entry = (CTUI_ENTRY){.buf = ui->dlg_buf,
                               .cap = sizeof ui->dlg_buf,
                               .placeholder = "super+t",
                               .style = &ui->sh.style};
  ctui_entry_set(&ui->dlg_entry, spec);
  ui->dlg.entry = &ui->dlg_entry;
  ui->dlg.width = 64;
}

int ctui_wm_settings_keys_key(SETTINGS_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  const CTUI_WM_KEYS_ITEM *item =
      ui->keys.count ? &ui->keys.items[ui->keys_table.selected] : NULL;
  int ch = keypress->type == CTUI_KEY_CHAR ? (int)keypress->ch : 0;

  if (item && (keypress->type == CTUI_KEY_ENTER || ch == 'e')) {
    ctui_wm_settings_key_action_ask(ui, item->key, item->action, NULL);
  }

  else if (ch == 'a' || ch == 'n') {
    key_new_ask(ui, "", NULL);
  }

  else if (item && (ch == 'd' || keypress->type == CTUI_KEY_DELETE)) {
    if (!item->action[0] && item->from != CTUI_WM_KEYS_ADDED) {
      ctui_wm_settings_status(ui, 0, "%s does nothing already.", item->key);
    }

    else {
      char key[64];
      snprintf(key, sizeof key, "%s", item->key);
      key_set(ui, key, "");
    }
  }

  else if (item && ch == 'r') {
    if (item->from == CTUI_WM_KEYS_CHANGED ||
        item->from == CTUI_WM_KEYS_UNBOUND) {
      char key[64];
      snprintf(key, sizeof key, "%s", item->key);
      key_set(ui, key, NULL);
    }

    else {
      ctui_wm_settings_status(ui, 0, "%s",
                              item->from == CTUI_WM_KEYS_ADDED
                                  ? "One of yours: no default to go back to (d "
                                    "removes it)."
                                  : "That's the default already.");
    }
  }

  else {
    return ctui_table_key(&ui->keys_table, keypress) != CTUI_TABLE_NONE;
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
  SETTINGS_UI *ui = ctx;
  const CTUI_WM_RULE_ITEM *item = &ui->rules.items[row];

  if (col == 0) {
    return item->app_id;
  }

  ctui_wm_rules_describe(item, scratch, cap);
  return scratch[0] ? scratch : "nothing";
}

static char *rules_write(SETTINGS_UI *ui, const char *text, char *err,
                         size_t cap) {
  return ctui_wm_rules_edit(text, &ui->rules, ui->lists.rule_op,
                            ui->lists.rule_at, err, cap);
}

/* rules changed by op at i: into the config */
static void rules_commit(SETTINGS_UI *ui, CTUI_WM_RULES_OP op, int i) {
  ui->lists.rule_op = op;
  ui->lists.rule_at = i;
  ctui_wm_settings_list_commit(ui, rules_write);
}

static const char *const FRAME_OPTS[] = {"default", "always", "never"};
static const char *const FLOAT_OPTS[] = {"default", "floats", "tiled"};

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

static void rule_save(SETTINGS_UI *ui);
static void rule_hints(SETTINGS_UI *ui);

void ctui_wm_settings_rule_edit(SETTINGS_UI *ui, int index) {
  const CTUI_WM_RULE_ITEM blank = {.frame = -1, .floating = -1};
  const CTUI_WM_RULE_ITEM *item = index >= 0 ? &ui->rules.items[index] : &blank;

  ui->lists.re.index = index;
  ui->lists.re.problem[0] = '\0';
  ui->lists.re.app_entry =
      (CTUI_ENTRY){.buf = ui->lists.re.app,
                   .cap = sizeof ui->lists.re.app,
                   .placeholder = "zen, org.kde.*, steam_app_*",
                   .style = &ui->sh.style};
  ctui_entry_set(&ui->lists.re.app_entry, item->app_id);
  CTUI_FORM_ROW *w = ui->lists.re.rows;

  w[RE_APP] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                              .label = "App id",
                              .entry = &ui->lists.re.app_entry};
  w[RE_FRAME] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                .label = "Frame",
                                .options = FRAME_OPTS,
                                .option_count = 3,
                                .value = item->frame < 0 ? 0
                                         : item->frame   ? 1
                                                         : 2};
  w[RE_FLOAT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                .label = "Opens",
                                .options = FLOAT_OPTS,
                                .option_count = 3,
                                .value = item->floating < 0 ? 0
                                         : item->floating   ? 1
                                                            : 2};
  w[RE_ZONE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                               .label = "Fills zone",
                               .value = opt_of(ui->zone_opts, &ui->zone_count,
                                               ui->zone_names, item->zone)};
  w[RE_ZONE].options = ui->zone_opts;
  w[RE_ZONE].option_count = ui->zone_count;
  w[RE_OUTPUT] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                      .label = "On monitor",
                      .value = opt_of(ui->output_opts, &ui->output_count,
                                      ui->output_names, item->output)};
  w[RE_OUTPUT].options = ui->output_opts;
  w[RE_OUTPUT].option_count = ui->output_count;
  w[RE_GAP] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  w[RE_SAVE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  w[RE_CANCEL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  ctui_wm_settings_box_open(
      ui, index >= 0 ? " A window rule " : " A new window rule ",
      ui->lists.re.rows, RE_ROWS, RE_SAVE, rule_save, rule_hints);
}

static void rule_hints(SETTINGS_UI *ui) {
  CTUI_FORM_ROW *w = ui->lists.re.rows;
  w[RE_APP].hint =
      ui->lists.re.problem[0] ? ui->lists.re.problem : "a glob: * ? [...]";
  w[RE_FRAME].hint = w[RE_FRAME].value == 1   ? "even if it draws its own"
                     : w[RE_FRAME].value == 2 ? "not even a border"
                                              : NULL;
  w[RE_FLOAT].hint = w[RE_FLOAT].value == 1 ? "centred, 2/3 of its area" : NULL;
  w[RE_ZONE].hint = w[RE_ZONE].value ? "of the screen it opens on" : NULL;
}

static void rule_save(SETTINGS_UI *ui) {
  if (!ui->lists.re.app[0]) {
    snprintf(ui->lists.re.problem, sizeof ui->lists.re.problem,
             "✗ which app: an id");
    ctui_form_focus(&ui->box.form, RE_APP);
    return;
  }

  int added = ui->lists.re.index < 0;
  int i = added ? ctui_wm_rules_add(&ui->rules) : ui->lists.re.index;

  if (i < 0) {
    return;
  }

  CTUI_WM_RULE_ITEM *item = &ui->rules.items[i];
  const CTUI_FORM_ROW *w = ui->lists.re.rows;

  snprintf(item->app_id, sizeof item->app_id, "%s", ui->lists.re.app);
  item->frame = w[RE_FRAME].value == 0 ? -1 : w[RE_FRAME].value == 1;
  item->floating = w[RE_FLOAT].value == 0 ? -1 : w[RE_FLOAT].value == 1;
  snprintf(item->zone, sizeof item->zone, "%s",
           w[RE_ZONE].value ? w[RE_ZONE].options[w[RE_ZONE].value] : "");
  snprintf(item->output, sizeof item->output, "%s",
           w[RE_OUTPUT].value ? w[RE_OUTPUT].options[w[RE_OUTPUT].value] : "");
  ui->box.open = 0;
  rules_commit(ui, added ? CTUI_WM_RULES_ADD : CTUI_WM_RULES_SET, i);
  ctui_table_select(&ui->rules_table, i);
}

static void rule_delete_done(SETTINGS_UI *ui, int pick) {
  if (pick == 0 && ui->lists.del_rule < ui->rules.count) {
    ctui_wm_rules_remove(&ui->rules, ui->lists.del_rule);
    rules_commit(ui, CTUI_WM_RULES_REMOVE, ui->lists.del_rule);
  }
}

int ctui_wm_settings_rules_key(SETTINGS_UI *ui,
                               const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int sel = ui->rules_table.selected;
  int have = ui->rules.count > 0;
  int ch = keypress->type == CTUI_KEY_CHAR ? (int)keypress->ch : 0;

  if (have && (keypress->type == CTUI_KEY_ENTER || ch == 'e')) {
    ctui_wm_settings_rule_edit(ui, sel);
  }

  else if (ch == 'a' || ch == 'n') {
    ctui_wm_settings_rule_edit(ui, -1);
  }

  else if (have && (ch == 'd' || keypress->type == CTUI_KEY_DELETE)) {
    ui->lists.del_rule = sel;
    snprintf(ui->dlg_text, sizeof ui->dlg_text, "The rule for \"%s\" goes.",
             ui->rules.items[sel].app_id);
    ctui_wm_settings_dialog_open(ui, "Delete the rule?", rule_delete_done, 1,
                                 "Delete", "Keep it", DLG_END);
  }

  else if (have && (ch == '[' || ch == ']')) {
    int to = ctui_wm_rules_move(&ui->rules, sel, ch == '[' ? -1 : 1);
    if (to != sel) {
      rules_commit(ui, CTUI_WM_RULES_SWAP, to < sel ? to : sel);
      ctui_table_select(&ui->rules_table, to);
    }
  }

  else {
    return ctui_table_key(&ui->rules_table, keypress) != CTUI_TABLE_NONE;
  }

  return 1;
}

void ctui_wm_settings_lists_init(SETTINGS_UI *ui) {
  ui->keys_table = (CTUI_TABLE){.columns = KEY_COLUMNS,
                                .ctx = ui,
                                .column_count = 3,
                                .header = 1,
                                .sort_col = -1,
                                .cell = key_cell,
                                .row_fg = key_fg,
                                .style = &ui->sh.style};
  ui->rules_table = (CTUI_TABLE){.columns = RULE_COLUMNS,
                                 .ctx = ui,
                                 .column_count = 2,
                                 .header = 1,
                                 .sort_col = -1,
                                 .cell = rule_cell,
                                 .style = &ui->sh.style};
}

void ctui_wm_settings_lists_free(SETTINGS_UI *ui) {
  ctui_wm_keys_free(&ui->keys);
  ctui_wm_rules_free(&ui->rules);
}
