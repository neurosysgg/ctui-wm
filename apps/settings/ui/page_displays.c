/* ctui-settings' Displays page: the monitors live, a change tried and
 * then kept or not, the config's "outputs" (settings_internal.h) */
#define _GNU_SOURCE /* PATH_MAX (system.h) */

#include "settings_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the Displays page: the monitors live, and what the config's "outputs"
 * says of each */

void ctui_wm_settings_saved_load(SETTINGS_UI *ui, const CTUI_JSON *doc) {
  ui->disp.saved_count = 0;
  const CTUI_JSON *object = ctui_json_get(doc, "outputs");

  for (int i = 0; object && object->type == CTUI_JSON_OBJECT &&
                  i < object->count && ui->disp.saved_count < MAX_SAVED;
       i++) {
    char err[128];
    int slot = ui->disp.saved_count;

    snprintf(ui->disp.saved[slot].name, sizeof ui->disp.saved[slot].name, "%s",
             object->keys[i]);
    if (ctui_wm_output_cfg_parse(&object->items[i], ui->disp.saved[slot].name,
                                 &ui->disp.saved[slot].c, err,
                                 sizeof err) == 0) {
      ui->disp.saved_count++;
    }
  }
}

static const CTUI_WM_OUTPUT_CFG *saved_of(SETTINGS_UI *ui, const char *name) {
  for (int i = 0; i < ui->disp.saved_count; i++) {
    if (strcmp(ui->disp.saved[i].name, name) == 0) {
      return &ui->disp.saved[i].c;
    }
  }

  return NULL;
}

/* displays */

static const CTUI_TABLE_COLUMN DISP_COLUMNS[] = {
    {.title = "Monitor", .width = 30},
    {.title = "Mode", .width = 22},
    {.title = "Scale", .width = 6},
    {.title = "At", .width = 12},
    {.title = "Config"},
};

static int disp_heads(SETTINGS_UI *ui, const CTUI_WM_OUTHEAD **heads) {
  *heads = NULL;
  return ui->om ? ctui_wm_outman_heads(ui->om, heads) : 0;
}

/* "2560×1440 @ 120 Hz" */
static void mode_label(int w, int h, int refresh, char *out, size_t cap) {
  if (refresh > 0) {
    snprintf(out, cap, "%d×%d @ %.0f Hz", w, h, refresh / 1000.0);
  }

  else {
    snprintf(out, cap, "%d×%d", w, h);
  }
}

static const char *disp_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  SETTINGS_UI *ui = ctx;
  const CTUI_WM_OUTHEAD *heads;

  if (row >= disp_heads(ui, &heads)) {
    return "";
  }

  const CTUI_WM_OUTHEAD *h = &heads[row];
  CTUI_WM_OUTPUT_CFG st;
  ctui_wm_outman_state(h, &st);

  switch (col) {
  case 0:
    snprintf(scratch, cap, "%s  %s", h->name,
             h->model[0] ? h->model : h->description);
    return scratch;
  case 1:
    if (!h->enabled) {
      return "off";
    }

    mode_label(st.width, st.height, st.refresh, scratch, cap);
    return scratch;
  case 2:
    if (!h->enabled) {
      return "";
    }

    snprintf(scratch, cap, "%g", h->scale);
    return scratch;
  case 3:
    if (!h->enabled) {
      return "";
    }

    snprintf(scratch, cap, "%d, %d", h->x, h->y);
    return scratch;
  default: {
    const CTUI_WM_OUTPUT_CFG *config = saved_of(ui, h->name);
    return !config                             ? "not saved (the compositor's)"
           : ctui_wm_outman_differs(h, config) ? "differs from the config"
                                               : "saved";
  }
  }
}

/* (re)connected, the list as the compositor has it now */
void ctui_wm_settings_disp_open(SETTINGS_UI *ui) {
  if (!ui->om) {
    ui->om = ctui_wm_outman_open(ui->om_err, sizeof ui->om_err);
  }

  else if (ctui_wm_outman_refresh(ui->om) != 0) {
    ctui_wm_outman_close(ui->om);
    ui->om = ctui_wm_outman_open(ui->om_err, sizeof ui->om_err);
  }

  const CTUI_WM_OUTHEAD *heads;
  ui->disp_table.count = disp_heads(ui, &heads);
  ctui_table_select(&ui->disp_table, ui->disp_table.selected);
}

/* the config's "outputs" "NAME" set to `config` (NULL: removed) */

static char *disp_write(SETTINGS_UI *ui, const char *text, char *err,
                        size_t cap) {
  const char *path[] = {"outputs", ui->disp.write_name, NULL};
  const CTUI_WM_OUTPUT_CFG *config = ui->disp.write_cfg;

  if (!config) {
    char *out = ctui_wm_jsonedit_remove(text, path, err, cap);
    /* the last one gone: the section too */
    CTUI_JSON *doc = out ? ctui_json_parse(out, NULL, 0) : NULL;
    const CTUI_JSON *object = ctui_json_get(doc, "outputs");

    if (object && object->type == CTUI_JSON_OBJECT && object->count == 0) {
      const char *top[] = {"outputs", NULL};
      char *less = ctui_wm_jsonedit_remove(out, top, err, cap);

      free(out);
      out = less;
    }

    ctui_json_free(doc);
    return out;
  }

  CTUI_JSON values[7];
  char *keys[7];
  char mode[64];
  int total = 0;

  if (!config->enabled) {
    keys[total] = "enabled";
    values[total++] = (CTUI_JSON){.type = CTUI_JSON_BOOL, .boolean = 0};
  }

  else {
    ctui_wm_outman_mode_text(config->width, config->height, config->refresh,
                             mode, sizeof mode);
    keys[total] = "mode";
    values[total++] = (CTUI_JSON){.type = CTUI_JSON_STRING, .string = mode};
    keys[total] = "x";
    values[total++] =
        (CTUI_JSON){.type = CTUI_JSON_NUMBER, .number = config->x};
    keys[total] = "y";
    values[total++] =
        (CTUI_JSON){.type = CTUI_JSON_NUMBER, .number = config->y};
    keys[total] = "scale";
    values[total++] =
        (CTUI_JSON){.type = CTUI_JSON_NUMBER, .number = config->scale};

    if (config->transform > 0) {
      keys[total] = "transform";
      values[total++] = (CTUI_JSON){
          .type = CTUI_JSON_STRING,
          .string = (char *)ctui_wm_transform_name(config->transform)};
    }

    if (config->adaptive_sync == 1) {
      keys[total] = "adaptive_sync";
      values[total++] = (CTUI_JSON){.type = CTUI_JSON_BOOL, .boolean = 1};
    }
  }

  CTUI_JSON obj = {
      .type = CTUI_JSON_OBJECT, .items = values, .keys = keys, .count = total};
  return ctui_wm_jsonedit_set(text, path, &obj, err, cap);
}

static void disp_save(SETTINGS_UI *ui, const char *name,
                      const CTUI_WM_OUTPUT_CFG *config) {
  ui->disp.write_name = name;
  ui->disp.write_cfg = config;
  ctui_wm_settings_list_commit(ui, disp_write);
}

static const char *const ROTATIONS[] = {
    "normal",  "90°",         "180°",         "270°",
    "flipped", "flipped 90°", "flipped 180°", "flipped 270°"};
static const double SCALES[] = {1, 1.25, 1.5, 1.75, 2, 2.5, 3};
static const char *const OFF_ON[] = {"off", "on"};

static void de_hints(SETTINGS_UI *ui) {
  CTUI_FORM_ROW *row = ui->disp.de.rows;
  for (int i = DE_MODE; i <= DE_VRR; i++) {
    row[i].disabled = !row[DE_ON].value ||
                      (i == DE_VRR && ui->disp.de.head.adaptive_sync < 0);
  }

  row[DE_ON].hint = ui->disp.de.problem[0] ? ui->disp.de.problem : NULL;
  row[DE_X].hint = "logical px (after the scale)";
  row[DE_VRR].hint = ui->disp.de.head.adaptive_sync < 0 ? "not offered" : NULL;
  int mode_at = row[DE_MODE].value;

  row[DE_MODE].hint = mode_at >= 0 && mode_at < ui->disp.de.head.mode_count &&
                              ui->disp.de.modes[mode_at].preferred
                          ? "the monitor's own"
                          : NULL;
}

static void de_countdown_text(SETTINGS_UI *ui) {
  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "Keep these display settings? Going back in %d s.",
           ui->disp.de.countdown);
}

/* every head back as it was before the try */
static void de_revert(SETTINGS_UI *ui) {
  char err[256];
  if (ui->om &&
      ctui_wm_outman_apply(ui->om, ui->disp.de.before, ui->disp.de.before_count,
                           0, err, sizeof err) != 0) {
    ctui_wm_settings_status(ui, 1, "Couldn't go back: %s", err);
  }

  else {
    ctui_wm_settings_status(ui, 0, "Back as it was.");
  }

  ctui_wm_settings_disp_open(ui);
}

static void de_timer_stop(SETTINGS_UI *ui) {
  if (ui->disp.de.timer) {
    ctui_timer_cancel(ui->disp.de.timer);
    ui->disp.de.timer = NULL;
  }
}

static void de_keep_done(SETTINGS_UI *ui, int pick) {
  de_timer_stop(ui);
  if (pick == 0) {
    CTUI_WM_OUTPUT_CFG config = ui->disp.de.tried;
    /* as the compositor has it now (it may round a scale) */
    const CTUI_WM_OUTHEAD *heads;
    int count = disp_heads(ui, &heads);

    for (int i = 0; i < count; i++) {
      if (strcmp(heads[i].name, ui->disp.de.name) == 0) {
        ctui_wm_outman_state(&heads[i], &config);
      }
    }

    config.name = ui->disp.de.name;
    disp_save(ui, ui->disp.de.name, &config);
  }

  else {
    de_revert(ui);
  }
}

static int de_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  SETTINGS_UI *ui = SETTINGS_UI_OF(self, side_w);
  (void)event;

  if (--ui->disp.de.countdown > 0 && ui->dlg.open) {
    de_countdown_text(ui);
    return 1;
  }

  de_timer_stop(ui);
  if (ui->dlg.open) {
    ui->dlg.open = 0;
    ui->dlg_done = NULL;
    de_revert(ui);
  }

  return 1;
}

static void de_apply(SETTINGS_UI *ui) {
  const CTUI_FORM_ROW *row = ui->disp.de.rows;
  CTUI_WM_OUTPUT_CFG config = {.name = ui->disp.de.name,
                               .enabled = row[DE_ON].value,
                               .transform = -1,
                               .adaptive_sync = -1};

  if (config.enabled) {
    int mode_at = row[DE_MODE].value;
    config.width = ui->disp.de.modes[mode_at].width;
    config.height = ui->disp.de.modes[mode_at].height;
    config.refresh = ui->disp.de.modes[mode_at].refresh;
    config.scale = ui->disp.de.scale_val[row[DE_SCALE].value];
    char *x_end;
    char *y_end;
    long x = strtol(ui->disp.de.xbuf, &x_end, 10);
    long y = strtol(ui->disp.de.ybuf, &y_end, 10);

    if (x_end == ui->disp.de.xbuf || *x_end || y_end == ui->disp.de.ybuf ||
        *y_end || x < 0 || y < 0 || x > 65535 || y > 65535) {
      snprintf(ui->disp.de.problem, sizeof ui->disp.de.problem,
               "✗ the position is two numbers, 0 or more");
      ctui_form_focus(&ui->box.form, DE_X);
      return;
    }

    config.has_pos = 1;
    config.x = (int)x;
    config.y = (int)y;
    config.transform = row[DE_ROT].value;

    if (ui->disp.de.head.adaptive_sync >= 0) {
      config.adaptive_sync = row[DE_VRR].value;
    }
  }

  const CTUI_WM_OUTHEAD *heads;
  int count = disp_heads(ui, &heads);
  int on = 0;

  ui->disp.de.before_count = 0;
  for (int i = 0; i < count && i < 16; i++) {
    on += strcmp(heads[i].name, ui->disp.de.name) == 0 ? config.enabled
                                                       : heads[i].enabled;
    snprintf(ui->disp.de.before_names[i], sizeof ui->disp.de.before_names[i],
             "%s", heads[i].name);
    ctui_wm_outman_state(&heads[i], &ui->disp.de.before[i]);
    ui->disp.de.before[i].name = ui->disp.de.before_names[i];
    ui->disp.de.before_count++;
  }

  if (!on) {
    snprintf(ui->disp.de.problem, sizeof ui->disp.de.problem,
             "✗ not every monitor off: nothing would show this");
    return;
  }

  char err[256];
  ui->box.open = 0;

  if (ctui_wm_outman_apply(ui->om, &config, 1, 1, err, sizeof err) != 0) {
    ctui_wm_settings_status(ui, 1, "Not tried: %s", err);
    ctui_wm_settings_disp_open(ui);
    return;
  }

  if (ctui_wm_outman_apply(ui->om, &config, 1, 0, err, sizeof err) != 0) {
    ctui_wm_settings_status(ui, 1, "Not applied: %s", err);
    ctui_wm_settings_disp_open(ui);
    return;
  }

  ctui_wm_settings_disp_open(ui);
  ui->disp.de.tried = config;
  ui->disp.de.countdown = 15;
  de_countdown_text(ui);
  ctui_wm_settings_dialog_open(ui, "Keep them?", de_keep_done, 0, "Keep",
                               "Go back", DLG_END);
  de_timer_stop(ui);
  ui->disp.de.timer = ctui_timer_register(1000, &ui->side_w, de_tick);
}

void ctui_wm_settings_disp_edit(SETTINGS_UI *ui, int i) {
  const CTUI_WM_OUTHEAD *heads;
  if (i < 0 || i >= disp_heads(ui, &heads)) {
    return;
  }

  const CTUI_WM_OUTHEAD *h = &heads[i];
  snprintf(ui->disp.de.name, sizeof ui->disp.de.name, "%s", h->name);
  ui->disp.de.head = *h;
  ui->disp.de.problem[0] = '\0';
  int name_at = h->mode_count < MAX_MODES - 1 ? h->mode_count : MAX_MODES - 1;
  memcpy(ui->disp.de.modes, h->modes,
         (size_t)name_at * sizeof *ui->disp.de.modes);
  int cur = h->current;

  if (cur < 0 && h->enabled) {
    /* a custom mode: listed first */
    ui->disp.de.modes[name_at] =
        (CTUI_WM_OUTMODE){h->cur_w, h->cur_h, h->cur_refresh, 0};
    cur = name_at++;
  }

  if (name_at == 0) {
    ctui_wm_settings_status(ui, 1, "%s lists no modes.", h->name);
    return;
  }

  ui->disp.de.head.mode_count = name_at;
  for (int k = 0; k < name_at; k++) {
    mode_label(ui->disp.de.modes[k].width, ui->disp.de.modes[k].height,
               ui->disp.de.modes[k].refresh, ui->disp.de.mode_text[k],
               sizeof ui->disp.de.mode_text[k]);
    ui->disp.de.mode_opts[k] = ui->disp.de.mode_text[k];
  }

  if (cur < 0) {
    cur = ctui_wm_outman_match(h, 0, 0, 0);
  }

  ui->disp.de.scale_count = 0;
  int scale_at = 0;
  double now = h->scale > 0 ? h->scale : 1;

  for (size_t k = 0; k < sizeof SCALES / sizeof *SCALES; k++) {
    if (ui->disp.de.scale_count < 7 && now < SCALES[k] - 0.001 &&
        (k == 0 || now > SCALES[k - 1] + 0.001)) {
      ui->disp.de.scale_val[ui->disp.de.scale_count++] =
          now; /* between: its own */
    }

    ui->disp.de.scale_val[ui->disp.de.scale_count++] = SCALES[k];
  }

  if (now > SCALES[6] + 0.001 && ui->disp.de.scale_count < 8) {
    ui->disp.de.scale_val[ui->disp.de.scale_count++] = now;
  }

  for (int k = 0; k < ui->disp.de.scale_count; k++) {
    snprintf(ui->disp.de.scale_text[k], sizeof ui->disp.de.scale_text[k], "%g",
             ui->disp.de.scale_val[k]);
    ui->disp.de.scale_opts[k] = ui->disp.de.scale_text[k];

    if (fabs(ui->disp.de.scale_val[k] - now) < 0.001) {
      scale_at = k;
    }
  }

  ui->disp.de.xe = (CTUI_ENTRY){.buf = ui->disp.de.xbuf,
                                .cap = sizeof ui->disp.de.xbuf,
                                .style = &ui->sh.style};
  ui->disp.de.ye = (CTUI_ENTRY){.buf = ui->disp.de.ybuf,
                                .cap = sizeof ui->disp.de.ybuf,
                                .style = &ui->sh.style};
  char num[16];

  snprintf(num, sizeof num, "%d", h->x);
  ctui_entry_set(&ui->disp.de.xe, num);
  snprintf(num, sizeof num, "%d", h->y);
  ctui_entry_set(&ui->disp.de.ye, num);
  CTUI_FORM_ROW *row = ui->disp.de.rows;

  row[DE_ON] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_TOGGLE, .label = "On", .value = h->enabled};
  row[DE_MODE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                 .label = "Mode",
                                 .options = ui->disp.de.mode_opts,
                                 .option_count = name_at,
                                 .value = cur};
  row[DE_SCALE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                  .label = "Scale",
                                  .options = ui->disp.de.scale_opts,
                                  .option_count = ui->disp.de.scale_count,
                                  .value = scale_at};
  row[DE_X] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                              .label = "Left edge at",
                              .entry = &ui->disp.de.xe};
  row[DE_Y] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                              .label = "Top edge at",
                              .entry = &ui->disp.de.ye};
  row[DE_ROT] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_CHOICE,
      .label = "Rotation",
      .options = ROTATIONS,
      .option_count = 8,
      .value = h->transform >= 0 && h->transform < 8 ? h->transform : 0};
  row[DE_VRR] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                .label = "Adaptive sync",
                                .options = OFF_ON,
                                .option_count = 2,
                                .value = h->adaptive_sync == 1};
  row[DE_GAP] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  row[DE_APPLY] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Try it"};
  row[DE_CANCEL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  snprintf(ui->disp.de.title, sizeof ui->disp.de.title, " %s ", h->name);
  ctui_wm_settings_box_open(ui, ui->disp.de.title, ui->disp.de.rows, DE_ROWS,
                            DE_APPLY, de_apply, de_hints);
}

int ctui_wm_settings_disp_key(SETTINGS_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int ch = keypress->type == CTUI_KEY_CHAR ? (int)keypress->ch : 0;
  const CTUI_WM_OUTHEAD *heads;
  int count = disp_heads(ui, &heads);
  int sel = ui->disp_table.selected;

  if (!ui->om) {
    return 0;
  }

  if (count && (keypress->type == CTUI_KEY_ENTER || ch == 'e')) {
    ctui_wm_settings_disp_edit(ui, sel);
  }

  else if (count && ch == 's') {
    CTUI_WM_OUTPUT_CFG config;
    ctui_wm_outman_state(&heads[sel], &config);

    char name[64];
    snprintf(name, sizeof name, "%s", heads[sel].name);
    config.name = name;
    disp_save(ui, name, &config);
  }

  else if (count && (ch == 'd' || keypress->type == CTUI_KEY_DELETE)) {
    if (!saved_of(ui, heads[sel].name)) {
      ctui_wm_settings_status(ui, 0, "%s isn't in the config.",
                              heads[sel].name);
    }

    else {
      char name[64];
      snprintf(name, sizeof name, "%s", heads[sel].name);
      disp_save(ui, name, NULL);
    }
  }

  else if (ch == 'g') {
    ctui_wm_settings_disp_open(ui);
  }

  else {
    return ctui_table_key(&ui->disp_table, keypress) != CTUI_TABLE_NONE;
  }

  return 1;
}

void ctui_wm_settings_displays_init(SETTINGS_UI *ui) {
  ui->disp_table = (CTUI_TABLE){.columns = DISP_COLUMNS,
                                .ctx = ui,
                                .column_count = 5,
                                .header = 1,
                                .sort_col = -1,
                                .cell = disp_cell,
                                .style = &ui->sh.style};
}

void ctui_wm_settings_displays_free(SETTINGS_UI *ui) {
  ctui_wm_outman_close(ui->om);
}
