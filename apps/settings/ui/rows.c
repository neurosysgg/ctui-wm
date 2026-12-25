/* ctui-settings' rows: their hints and checks, every row shown from the
 * config's text, and saved into it (settings_internal.h) */
#define _GNU_SOURCE /* strdup */

#include "settings_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- the rows' hints and checks --- */

int ctui_wm_settings_layout_row(const PAGE *page) {
  for (int i = 0; i < page->def->count; i++) {
    if (page->def->settings[i].check == CTUI_WM_CHECK_XKB_LAYOUT) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_settings_xkb_check(CTUI_WM_CHECK check) {
  return check == CTUI_WM_CHECK_XKB_LAYOUT ||
         check == CTUI_WM_CHECK_XKB_VARIANT ||
         check == CTUI_WM_CHECK_XKB_OPTIONS;
}

/* row i's text checked (xkb): 0 with what it means in out, -1 with the
 * problem; 0 and "" for rows without a check */
static int check_row(SETTINGS_UI *ui, const PAGE *page, int i, char *out,
                     size_t cap) {
  const CTUI_WM_SETTING *setting = &page->def->settings[i];
  const char *text = page->texts[i];

  out[0] = '\0';
  if (setting->kind != CTUI_WM_SET_TEXT || !text[0]) {
    return 0;
  }

  if (!ctui_wm_settings_xkb_check(setting->check)) {
    return ctui_wm_settings_check(setting, text, out, cap);
  }

  if (!ui->xkb.n_layouts) {
    return 0; /* no rules list to check against */
  }

  switch (setting->check) {
  case CTUI_WM_CHECK_XKB_LAYOUT:
    return ctui_wm_xkb_describe_layout(&ui->xkb, text, out, cap);
  case CTUI_WM_CHECK_XKB_VARIANT: {
    int layout_row = ctui_wm_settings_layout_row(page);
    return ctui_wm_xkb_describe_variant(
        &ui->xkb, layout_row >= 0 ? page->texts[layout_row] : "", text, out,
        cap);
  }

  case CTUI_WM_CHECK_XKB_OPTIONS:
    return ctui_wm_xkb_describe_options(&ui->xkb, text, out, cap);
  default:
    break;
  }

  return 0;
}

void ctui_wm_settings_refresh(SETTINGS_UI *ui, PAGE *page) {
  for (int i = 0; i < page->def->count; i++) {
    const CTUI_WM_SETTING *setting = &page->def->settings[i];
    CTUI_FORM_ROW *row = &page->rows[i];
    char checked[160];

    if (check_row(ui, page, i, checked, sizeof checked) != 0) {
      snprintf(page->hints[i], sizeof page->hints[i], "✗ %s", checked);
    }

    else if (checked[0]) {
      snprintf(page->hints[i], sizeof page->hints[i], "%s", checked);
    }

    else {
      ctui_wm_settings_hint(setting, row, page->hints[i],
                            sizeof page->hints[i]);
    }

    if (page->absent[i]) {
      snprintf(page->hints[i], sizeof page->hints[i], "%s is off (Services)",
               setting->path[0]);
    }

    row->hint = page->hints[i][0] ? page->hints[i] : NULL;
    row->disabled =
        (setting->needs > 0 && !page->rows[setting->needs - 1].value) ||
        page->absent[i];
  }
}

static void lists_load(SETTINGS_UI *ui, const CTUI_JSON *doc) {
  ctui_wm_settings_zones_load(ui, doc);
  ctui_wm_settings_saved_load(ui, doc);
  ctui_wm_keys_free(&ui->keys);
  ctui_wm_keys_load(doc, &ui->keys);
  ui->keys_table.count = ui->keys.count;
  ctui_table_select(&ui->keys_table, ui->keys_table.selected);
  ctui_wm_rules_free(&ui->rules);
  ctui_wm_rules_load(doc, &ui->rules);
  ui->rules_table.count = ui->rules.count;
  ctui_table_select(&ui->rules_table, ui->rules_table.selected);
  ui->zone_opts[0] = ui->output_opts[0] = "default";
  ui->zone_count = ui->output_count = 1;
  const CTUI_JSON *screen = ctui_json_get(doc, "screens");

  for (int i = 0;
       screen && screen->type == CTUI_JSON_OBJECT && i < screen->count; i++) {
    ctui_wm_settings_add_name(ui->output_names, ui->output_opts,
                              &ui->output_count, screen->keys[i]);
    const CTUI_JSON *z = ctui_json_get(&screen->items[i], "zones");

    for (int j = 0; z && z->type == CTUI_JSON_OBJECT && j < z->count; j++) {
      ctui_wm_settings_add_name(ui->zone_names, ui->zone_opts, &ui->zone_count,
                                z->keys[j]);
    }
  }
}

/* every row from the config's text; with keep_dirty, the rows changed
 * since the last save stay as they are */
void ctui_wm_settings_show_all(SETTINGS_UI *ui, const char *text,
                               int keep_dirty) {
  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  for (int k = 0; k < ui->page_count; k++) {
    PAGE *page = &ui->pages[k];
    for (int i = 0; i < page->def->count; i++) {
      if (!(keep_dirty && page->dirty[i])) {
        ctui_wm_settings_show(doc, &page->def->settings[i], &page->rows[i]);
      }

      page->absent[i] = !ctui_wm_settings_there(doc, &page->def->settings[i]);
    }

    ctui_wm_settings_refresh(ui, page);
  }

  lists_load(ui, doc);
  ctui_json_free(doc);
}

/* --- saving --- */

/* the river window manager's own check of "wm" (it refuses the whole
 * section over one bad key: every binding back to the defaults) */
static int wm_ok(const CTUI_WM_CONFIG *config, char *err, size_t cap) {
  CTUI_WM_RWM_RULES rules;
  int ok = ctui_wm_rwm_rules_load(config, &rules, err, cap) == 0;

  ctui_wm_rwm_rules_free(&rules);
  return ok;
}

/* cur (the config's new text; text = as it was on disk) checked the way
 * the supervisor and the window manager will, saved, and the supervisor
 * told; the status line says how it went (held: what still waits). 0, or
 * -1 when nothing was written */
int ctui_wm_settings_commit(SETTINGS_UI *ui, const char *text, const char *cur,
                            const char *held) {
  char err[512];
  CTUI_WM_CONFIG *config =
      ctui_wm_config_parse(cur, ui->sh.config, err, sizeof err);

  if (!config) {
    /* the supervisor's own check: a config it would refuse isn't written */
    ctui_wm_settings_status(
        ui, 1, "Not saved, ctui-wm would refuse the config: %s", err);
    return -1;
  }

  if (!wm_ok(config, err, sizeof err)) {
    ctui_wm_settings_status(
        ui, 1, "Not saved, the window manager would refuse \"wm\": %s", err);
    ctui_wm_config_free(config);
    return -1;
  }

  if (strcmp(cur, text) != 0 &&
      ctui_wm_jsonedit_save(ui->sh.config, cur, err, sizeof err) != 0) {
    ctui_wm_settings_status(ui, 1, "Not saved: %s", err);
    ctui_wm_config_free(config);
    return -1;
  }

  ui->sh.style = config->apps_style; /* "App colours" show at once */
  ctui_wm_config_free(config);
  const char *done;

  if (strcmp(cur, text) == 0) {
    done = "Nothing changed in the config.";
  }

  else if (ctui_wm_hub_alive(ctui_wm_hub_socket()) &&
           ctui_wm_hub_tell(ctui_wm_hub_socket(), "{\"cmd\":\"reload\"}") ==
               0) {
    done = "Saved; ctui-wm was told to reload.";
  }

  else {
    done = "Saved; ctui-wm isn't running, it reads it on its next start.";
  }

  if (held[0]) {
    ctui_wm_settings_status(ui, 1, "%s Not yet: %s", done, held);
  }

  else {
    ctui_wm_settings_status(ui, 0, "%s", done);
  }

  ctui_logf(E_INF, "[CTUI_WM:SETTINGS] - %s (%s)\n", ui->status, ui->sh.config);
  return 0;
}

/* the rows changed since the last save, written into the config's text
 * as it is on disk now (edits made by hand meanwhile kept), checked the
 * way the supervisor will, saved, and the supervisor told. A row that
 * doesn't check out (a layout half typed) waits; the rest go. */
void ctui_wm_settings_save_now(SETTINGS_UI *ui) {
  char err[512];
  char held[256] = "";
  unsigned char to_write[MAX_PAGES][MAX_ROWS] = {{0}};
  int any = 0;

  for (int k = 0; k < ui->page_count; k++) {
    PAGE *page = &ui->pages[k];
    for (int i = 0; i < page->def->count; i++) {
      char why[160];
      to_write[k][i] =
          page->dirty[i] && check_row(ui, page, i, why, sizeof why) == 0;

      if (page->dirty[i] && !to_write[k][i] && !held[0]) {
        snprintf(held, sizeof held, "%s: %s", page->def->settings[i].label,
                 why);
      }

      any |= to_write[k][i];
    }
  }

  if (!any) {
    if (held[0]) {
      ctui_wm_settings_status(ui, 1, "Not saved yet: %s", held);
    }

    return;
  }

  char *text = ctui_wm_jsonedit_load(ui->sh.config, err, sizeof err);
  if (!text) {
    ctui_wm_settings_status(ui, 1, "Can't read the config: %s", err);
    return;
  }

  char *cur = strdup(text);
  for (int k = 0; cur && k < ui->page_count; k++) {
    PAGE *page = &ui->pages[k];
    char *next =
        ctui_wm_settings_write(cur, page->def->settings, page->rows,
                               to_write[k], page->def->count, err, sizeof err);

    free(cur);
    cur = next;
  }

  if (!cur) {
    ctui_wm_settings_status(ui, 1, "Not saved: %s", err);
  }

  else if (ctui_wm_settings_commit(ui, text, cur, held) == 0) {
    for (int k = 0; k < ui->page_count; k++) {
      for (int i = 0; i < MAX_ROWS; i++) {
        ui->pages[k].dirty[i] &= !to_write[k][i];
      }
    }

    /* edits made by hand meanwhile show up too */
    ctui_wm_settings_show_all(ui, cur, 1);
  }

  free(cur);
  free(text);
}

static int on_save_timer(CTUI_WIDGET *self, CTUI_EVENT *event) {
  SETTINGS_UI *ui = SETTINGS_UI_OF(self, side_w);
  (void)event;
  ctui_timer_cancel(ui->save_timer);
  ui->save_timer = NULL;
  ctui_wm_settings_save_now(ui);

  return 1;
}

/* row i of `page` changed: saved once nothing changes for a moment */
void ctui_wm_settings_changed(SETTINGS_UI *ui, PAGE *page, int i) {
  page->dirty[i] = 1;
  ctui_wm_settings_refresh(ui, page);

  if (ui->save_timer) {
    ctui_timer_cancel(ui->save_timer);
  }

  ui->save_timer = ctui_timer_register(SAVE_MS, &ui->side_w, on_save_timer);
  ui->status[0] = '\0';
}
