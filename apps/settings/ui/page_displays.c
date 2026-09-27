/* ctui-settings' Displays page: the monitors live, a change tried and
 * then kept or not, the config's "outputs" (settings_internal.h) */
#define _GNU_SOURCE /* PATH_MAX (appshell.h) */

#include "settings_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the Displays page: the monitors live, and what the config's "outputs"
 * says of each */
#define MAX_SAVED 16
CTUI_WM_OUTMAN *g_om;
char g_om_err[256];
CTUI_TABLE g_disp_table;
static struct {
  char name[64];
  CTUI_WM_OUTPUT_CFG c;
} g_saved[MAX_SAVED];
static int g_saved_count;

void ctui_wm_settings_saved_load(const CTUI_WM_JSON *doc) {
  g_saved_count = 0;
  const CTUI_WM_JSON *o = ctui_wm_json_get(doc, "outputs");
  for (int i = 0; o && o->type == CTUI_WM_JSON_OBJECT && i < o->count &&
                  g_saved_count < MAX_SAVED;
       i++) {
    char err[128];
    int k = g_saved_count;
    snprintf(g_saved[k].name, sizeof g_saved[k].name, "%s", o->keys[i]);
    if (ctui_wm_output_cfg_parse(&o->items[i], g_saved[k].name,
                                 &g_saved[k].c, err, sizeof err) == 0) {
      g_saved_count++;
    }
  }
}

static const CTUI_WM_OUTPUT_CFG *saved_of(const char *name) {
  for (int i = 0; i < g_saved_count; i++) {
    if (strcmp(g_saved[i].name, name) == 0) {
      return &g_saved[i].c;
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

static int disp_heads(const CTUI_WM_OUTHEAD **heads) {
  *heads = NULL;
  return g_om ? ctui_wm_outman_heads(g_om, heads) : 0;
}

/* "2560×1440 @ 120 Hz" */
static void mode_label(int w, int h, int refresh, char *out, size_t cap) {
  if (refresh > 0) {
    snprintf(out, cap, "%d×%d @ %.0f Hz", w, h, refresh / 1000.0);
  } else {
    snprintf(out, cap, "%d×%d", w, h);
  }
}

static const char *disp_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  const CTUI_WM_OUTHEAD *heads;
  if (row >= disp_heads(&heads)) {
    return "";
  }
  const CTUI_WM_OUTHEAD *h = &heads[row];
  CTUI_WM_OUTPUT_CFG st;
  ctui_wm_outman_state(h, &st);
  switch (col) {
  case 0:
    snprintf(scratch, cap, "%s  %s", h->name, h->model[0] ? h->model
                                                           : h->description);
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
    const CTUI_WM_OUTPUT_CFG *c = saved_of(h->name);
    return !c                            ? "not saved (the compositor's)"
           : ctui_wm_outman_differs(h, c) ? "differs from the config"
                                          : "saved";
  }
  }
}

/* (re)connected, the list as the compositor has it now */
void ctui_wm_settings_disp_open(void) {
  if (!g_om) {
    g_om = ctui_wm_outman_open(g_om_err, sizeof g_om_err);
  } else if (ctui_wm_outman_refresh(g_om) != 0) {
    ctui_wm_outman_close(g_om);
    g_om = ctui_wm_outman_open(g_om_err, sizeof g_om_err);
  }
  const CTUI_WM_OUTHEAD *heads;
  g_disp_table.count = disp_heads(&heads);
  ctui_table_select(&g_disp_table, g_disp_table.selected);
}

/* the config's "outputs" "NAME" set to c (NULL: removed) */
static const CTUI_WM_OUTPUT_CFG *g_disp_write_cfg;
static const char *g_disp_write_name;

static char *disp_write(const char *text, char *err, size_t cap) {
  const char *path[] = {"outputs", g_disp_write_name, NULL};
  const CTUI_WM_OUTPUT_CFG *c = g_disp_write_cfg;
  if (!c) {
    char *out = ctui_wm_jsonedit_remove(text, path, err, cap);
    /* the last one gone: the section too */
    CTUI_WM_JSON *doc = out ? ctui_wm_json_parse(out, NULL, 0) : NULL;
    const CTUI_WM_JSON *o = ctui_wm_json_get(doc, "outputs");
    if (o && o->type == CTUI_WM_JSON_OBJECT && o->count == 0) {
      const char *top[] = {"outputs", NULL};
      char *less = ctui_wm_jsonedit_remove(out, top, err, cap);
      free(out);
      out = less;
    }
    ctui_wm_json_free(doc);
    return out;
  }
  CTUI_WM_JSON v[7];
  char *k[7];
  char mode[64];
  int n = 0;
  if (!c->enabled) {
    k[n] = "enabled";
    v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_BOOL, .boolean = 0};
  } else {
    ctui_wm_outman_mode_text(c->width, c->height, c->refresh, mode,
                             sizeof mode);
    k[n] = "mode";
    v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_STRING, .string = mode};
    k[n] = "x";
    v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_NUMBER, .number = c->x};
    k[n] = "y";
    v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_NUMBER, .number = c->y};
    k[n] = "scale";
    v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_NUMBER, .number = c->scale};
    if (c->transform > 0) {
      k[n] = "transform";
      v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_STRING,
                              .string = (char *)ctui_wm_transform_name(
                                  c->transform)};
    }
    if (c->adaptive_sync == 1) {
      k[n] = "adaptive_sync";
      v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_BOOL, .boolean = 1};
    }
  }
  CTUI_WM_JSON obj = {.type = CTUI_WM_JSON_OBJECT, .items = v, .keys = k,
                      .count = n};
  return ctui_wm_jsonedit_set(text, path, &obj, err, cap);
}

static void disp_save(const char *name, const CTUI_WM_OUTPUT_CFG *c) {
  g_disp_write_name = name;
  g_disp_write_cfg = c;
  ctui_wm_settings_list_commit(disp_write);
}

/* the edit box */
enum { DE_ON, DE_MODE, DE_SCALE, DE_X, DE_Y, DE_ROT, DE_VRR, DE_GAP,
       DE_APPLY, DE_CANCEL, DE_ROWS };
static const char *const ROTATIONS[] = {
    "normal", "90°", "180°", "270°", "flipped", "flipped 90°",
    "flipped 180°", "flipped 270°"};
static const double SCALES[] = {1, 1.25, 1.5, 1.75, 2, 2.5, 3};
static const char *const OFF_ON[] = {"off", "on"};
#define MAX_MODES 128

static struct {
  char name[64];
  CTUI_WM_OUTHEAD head; /* as it was (its modes copied below) */
  CTUI_WM_OUTMODE modes[MAX_MODES];
  char mode_text[MAX_MODES][48];
  const char *mode_opts[MAX_MODES];
  char scale_text[8][16];
  const char *scale_opts[8];
  double scale_val[8];
  int scale_count;
  char xbuf[16], ybuf[16];
  CTUI_ENTRY xe, ye;
  CTUI_FORM_ROW rows[DE_ROWS];
  char title[96];
  char problem[160];
  /* the try: every head as it was, to go back to */
  CTUI_WM_OUTPUT_CFG before[16];
  char before_names[16][64];
  int before_count;
  CTUI_WM_OUTPUT_CFG tried;
  int countdown;
  CTUI_TIMER *timer;
} g_de;

static void de_hints(void) {
  CTUI_FORM_ROW *r = g_de.rows;
  for (int i = DE_MODE; i <= DE_VRR; i++) {
    r[i].disabled = !r[DE_ON].value || (i == DE_VRR &&
                                        g_de.head.adaptive_sync < 0);
  }
  r[DE_ON].hint = g_de.problem[0] ? g_de.problem : NULL;
  r[DE_X].hint = "logical px (after the scale)";
  r[DE_VRR].hint = g_de.head.adaptive_sync < 0 ? "not offered" : NULL;
  int m = r[DE_MODE].value;
  r[DE_MODE].hint = m >= 0 && m < g_de.head.mode_count &&
                            g_de.modes[m].preferred
                        ? "the monitor's own"
                        : NULL;
}

static void de_countdown_text(void) {
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "Keep these display settings? Going back in %d s.",
           g_de.countdown);
}

/* every head back as it was before the try */
static void de_revert(void) {
  char err[256];
  if (g_om && ctui_wm_outman_apply(g_om, g_de.before, g_de.before_count, 0,
                                   err, sizeof err) != 0) {
    ctui_wm_settings_status(1, "Couldn't go back: %s", err);
  } else {
    ctui_wm_settings_status(0, "Back as it was.");
  }
  ctui_wm_settings_disp_open();
}

static void de_timer_stop(void) {
  if (g_de.timer) {
    ctui_timer_cancel(g_de.timer);
    g_de.timer = NULL;
  }
}

static void de_keep_done(int pick) {
  de_timer_stop();
  if (pick == 0) {
    CTUI_WM_OUTPUT_CFG c = g_de.tried;
    /* as the compositor has it now (it may round a scale) */
    const CTUI_WM_OUTHEAD *heads;
    int n = disp_heads(&heads);
    for (int i = 0; i < n; i++) {
      if (strcmp(heads[i].name, g_de.name) == 0) {
        ctui_wm_outman_state(&heads[i], &c);
      }
    }
    c.name = g_de.name;
    disp_save(g_de.name, &c);
  } else {
    de_revert();
  }
}

static int de_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  if (--g_de.countdown > 0 && g_dlg.open) {
    de_countdown_text();
    return 1;
  }
  de_timer_stop();
  if (g_dlg.open) {
    g_dlg.open = 0;
    g_dlg_done = NULL;
    de_revert();
  }
  return 1;
}

static void de_apply(void) {
  const CTUI_FORM_ROW *r = g_de.rows;
  CTUI_WM_OUTPUT_CFG c = {.name = g_de.name, .enabled = r[DE_ON].value,
                          .transform = -1, .adaptive_sync = -1};
  if (c.enabled) {
    int m = r[DE_MODE].value;
    c.width = g_de.modes[m].width;
    c.height = g_de.modes[m].height;
    c.refresh = g_de.modes[m].refresh;
    c.scale = g_de.scale_val[r[DE_SCALE].value];
    char *e1, *e2;
    long x = strtol(g_de.xbuf, &e1, 10), y = strtol(g_de.ybuf, &e2, 10);
    if (e1 == g_de.xbuf || *e1 || e2 == g_de.ybuf || *e2 || x < 0 ||
        y < 0 || x > 65535 || y > 65535) {
      snprintf(g_de.problem, sizeof g_de.problem,
               "✗ the position is two numbers, 0 or more");
      ctui_form_focus(&g_box.form, DE_X);
      return;
    }
    c.has_pos = 1;
    c.x = (int)x;
    c.y = (int)y;
    c.transform = r[DE_ROT].value;
    if (g_de.head.adaptive_sync >= 0) {
      c.adaptive_sync = r[DE_VRR].value;
    }
  }
  const CTUI_WM_OUTHEAD *heads;
  int n = disp_heads(&heads);
  int on = 0;
  g_de.before_count = 0;
  for (int i = 0; i < n && i < 16; i++) {
    on += strcmp(heads[i].name, g_de.name) == 0 ? c.enabled
                                                : heads[i].enabled;
    snprintf(g_de.before_names[i], sizeof g_de.before_names[i], "%s",
             heads[i].name);
    ctui_wm_outman_state(&heads[i], &g_de.before[i]);
    g_de.before[i].name = g_de.before_names[i];
    g_de.before_count++;
  }
  if (!on) {
    snprintf(g_de.problem, sizeof g_de.problem,
             "✗ not every monitor off: nothing would show this");
    return;
  }
  char err[256];
  g_box.open = 0;
  if (ctui_wm_outman_apply(g_om, &c, 1, 1, err, sizeof err) != 0) {
    ctui_wm_settings_status(1, "Not tried: %s", err);
    ctui_wm_settings_disp_open();
    return;
  }
  if (ctui_wm_outman_apply(g_om, &c, 1, 0, err, sizeof err) != 0) {
    ctui_wm_settings_status(1, "Not applied: %s", err);
    ctui_wm_settings_disp_open();
    return;
  }
  ctui_wm_settings_disp_open();
  g_de.tried = c;
  g_de.countdown = 15;
  de_countdown_text();
  ctui_wm_settings_dialog_open("Keep them?", de_keep_done, 0, "Keep", "Go back",
                               DLG_END);
  de_timer_stop();
  g_de.timer = ctui_timer_register(1000, &g_side_w, de_tick);
}

void ctui_wm_settings_disp_edit(int i) {
  const CTUI_WM_OUTHEAD *heads;
  if (i < 0 || i >= disp_heads(&heads)) {
    return;
  }
  const CTUI_WM_OUTHEAD *h = &heads[i];
  snprintf(g_de.name, sizeof g_de.name, "%s", h->name);
  g_de.head = *h;
  g_de.problem[0] = '\0';
  int nm = h->mode_count < MAX_MODES - 1 ? h->mode_count : MAX_MODES - 1;
  memcpy(g_de.modes, h->modes, (size_t)nm * sizeof *g_de.modes);
  int cur = h->current;
  if (cur < 0 && h->enabled) { /* a custom mode: listed first */
    g_de.modes[nm] = (CTUI_WM_OUTMODE){h->cur_w, h->cur_h, h->cur_refresh, 0};
    cur = nm++;
  }
  if (nm == 0) {
    ctui_wm_settings_status(1, "%s lists no modes.", h->name);
    return;
  }
  g_de.head.mode_count = nm;
  for (int k = 0; k < nm; k++) {
    mode_label(g_de.modes[k].width, g_de.modes[k].height,
               g_de.modes[k].refresh, g_de.mode_text[k],
               sizeof g_de.mode_text[k]);
    g_de.mode_opts[k] = g_de.mode_text[k];
  }
  if (cur < 0) {
    cur = ctui_wm_outman_match(h, 0, 0, 0);
  }
  g_de.scale_count = 0;
  int scale_at = 0;
  double now = h->scale > 0 ? h->scale : 1;
  for (size_t k = 0; k < sizeof SCALES / sizeof *SCALES; k++) {
    if (g_de.scale_count < 7 && now < SCALES[k] - 0.001 &&
        (k == 0 || now > SCALES[k - 1] + 0.001)) {
      g_de.scale_val[g_de.scale_count++] = now; /* between: its own */
    }
    g_de.scale_val[g_de.scale_count++] = SCALES[k];
  }
  if (now > SCALES[6] + 0.001 && g_de.scale_count < 8) {
    g_de.scale_val[g_de.scale_count++] = now;
  }
  for (int k = 0; k < g_de.scale_count; k++) {
    snprintf(g_de.scale_text[k], sizeof g_de.scale_text[k], "%g",
             g_de.scale_val[k]);
    g_de.scale_opts[k] = g_de.scale_text[k];
    if (fabs(g_de.scale_val[k] - now) < 0.001) {
      scale_at = k;
    }
  }
  g_de.xe = (CTUI_ENTRY){.buf = g_de.xbuf, .cap = sizeof g_de.xbuf,
                         .style = &g_sh.style};
  g_de.ye = (CTUI_ENTRY){.buf = g_de.ybuf, .cap = sizeof g_de.ybuf,
                         .style = &g_sh.style};
  char num[16];
  snprintf(num, sizeof num, "%d", h->x);
  ctui_entry_set(&g_de.xe, num);
  snprintf(num, sizeof num, "%d", h->y);
  ctui_entry_set(&g_de.ye, num);
  CTUI_FORM_ROW *r = g_de.rows;
  r[DE_ON] = (CTUI_FORM_ROW){.kind = CTUI_FORM_TOGGLE, .label = "On",
                             .value = h->enabled};
  r[DE_MODE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE, .label = "Mode",
                               .options = g_de.mode_opts,
                               .option_count = nm, .value = cur};
  r[DE_SCALE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE, .label = "Scale",
                                .options = g_de.scale_opts,
                                .option_count = g_de.scale_count,
                                .value = scale_at};
  r[DE_X] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "Left edge at",
                            .entry = &g_de.xe};
  r[DE_Y] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "Top edge at",
                            .entry = &g_de.ye};
  r[DE_ROT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE, .label = "Rotation",
                              .options = ROTATIONS, .option_count = 8,
                              .value = h->transform >= 0 && h->transform < 8
                                           ? h->transform
                                           : 0};
  r[DE_VRR] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                              .label = "Adaptive sync", .options = OFF_ON,
                              .option_count = 2,
                              .value = h->adaptive_sync == 1};
  r[DE_GAP] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  r[DE_APPLY] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Try it"};
  r[DE_CANCEL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  snprintf(g_de.title, sizeof g_de.title, " %s ", h->name);
  ctui_wm_settings_box_open(g_de.title, g_de.rows, DE_ROWS, DE_APPLY, de_apply,
                            de_hints);
}

int ctui_wm_settings_disp_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  const CTUI_WM_OUTHEAD *heads;
  int n = disp_heads(&heads);
  int sel = g_disp_table.selected;
  if (!g_om) {
    return 0;
  }
  if (n && (kp->type == CTUI_KEY_ENTER || ch == 'e')) {
    ctui_wm_settings_disp_edit(sel);
  } else if (n && ch == 's') {
    CTUI_WM_OUTPUT_CFG c;
    ctui_wm_outman_state(&heads[sel], &c);
    char name[64];
    snprintf(name, sizeof name, "%s", heads[sel].name);
    c.name = name;
    disp_save(name, &c);
  } else if (n && (ch == 'd' || kp->type == CTUI_KEY_DELETE)) {
    if (!saved_of(heads[sel].name)) {
      ctui_wm_settings_status(0, "%s isn't in the config.", heads[sel].name);
    } else {
      char name[64];
      snprintf(name, sizeof name, "%s", heads[sel].name);
      disp_save(name, NULL);
    }
  } else if (ch == 'g') {
    ctui_wm_settings_disp_open();
  } else {
    return ctui_table_key(&g_disp_table, kp) != CTUI_TABLE_NONE;
  }
  return 1;
}

void ctui_wm_settings_displays_init(void) {
  g_disp_table = (CTUI_TABLE){.columns = DISP_COLUMNS, .column_count = 5,
                              .header = 1, .sort_col = -1,
                              .cell = disp_cell, .style = &g_sh.style};
}

void ctui_wm_settings_displays_free(void) { ctui_wm_outman_close(g_om); }
