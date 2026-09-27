/* ctui-settings: the desktop's settings, a sidebar of pages (settings.c)
 * over the config, each change written into it in place (jsonedit.h: the
 * user's comments stay) a moment after the last one and the supervisor
 * reloaded over its hub. Runs in any terminal; without ctui-wm it still
 * edits the config (the next start reads it).
 *
 * Keys: up/down pick a page, Enter or right goes into it, Esc back out, q
 * quits from the sidebar; in a page the form's (form.h), and Enter on the
 * keyboard's layout / variant / options opens a list to pick from. */
#define _GNU_SOURCE /* strcasestr */

#include "app/appshell.h"
#include "compositor/outman.h"
#include "config.h"
#include "xdg/ini.h"
#include "xdg/mime.h"
#include "hub.h"
#include "hubconn.h"
#include "jsonedit.h"
#include "keys.h"
#include "look.h"
#include "live.h"
#include "rules.h" /* the river plugin's: "wm" checked as it will be */
#include "settings.h"
#include "system.h"
#include "wmrules.h"
#include "zones.h"
#include "xkb.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/form.h"
#include "widgets/table.h"
#include "widgets/tabs.h"

#include <math.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define SIDEBAR 20
#define SAVE_MS 700
#define MAX_PAGES 32
#define MAX_ROWS CTUI_WM_SET_MAX_ROWS
#define HEADER 3 /* the page's title, its line, a blank */

typedef struct {
  const CTUI_WM_SETTINGS_PAGE *def;
  CTUI_FORM_ROW rows[MAX_ROWS];
  CTUI_ENTRY entries[MAX_ROWS];
  char texts[MAX_ROWS][CTUI_WM_SET_TEXT_CAP];
  char hints[MAX_ROWS][200];
  unsigned char dirty[MAX_ROWS];
  unsigned char absent[MAX_ROWS]; /* an `inside` row, its object not there */
  CTUI_FORM form;
} PAGE;

static CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app;
static CTUI_WM_XKB g_xkb;
static PAGE g_pages[MAX_PAGES];
static int g_page_count;
static CTUI_TABS_ITEM g_side_items[2 * MAX_PAGES];
static int g_side_page[2 * MAX_PAGES]; /* a sidebar item's page, -1 */
static CTUI_TABS g_side = {.items = g_side_items, .vertical = 1};
static int g_in_page;
static char g_status[512];
static int g_status_err;
static CTUI_TIMER *g_save_timer;
static CTUI_WIDGET g_side_w, g_rule_w, g_page_w, g_form_w, g_status_w,
    g_pick_w, g_pick_table_w, g_dlg_w, g_list_w;

/* the dialog: one question at a time; done(pick) gets the button picked,
 * -1 for Esc */
static CTUI_DIALOG g_dlg;
static char g_dlg_text[1024];
static void (*g_dlg_done)(int pick);

static PAGE *cur_page(void) {
  int p = g_side_page[g_side.selected];
  return p >= 0 ? &g_pages[p] : NULL;
}

static void status(int err, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void status(int err, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_status_err = err;
}

/* --- the rows' hints and checks --- */

static int layout_row(const PAGE *p) {
  for (int i = 0; i < p->def->count; i++) {
    if (p->def->settings[i].check == CTUI_WM_CHECK_XKB_LAYOUT) {
      return i;
    }
  }
  return -1;
}

static int xkb_check(CTUI_WM_CHECK c) {
  return c == CTUI_WM_CHECK_XKB_LAYOUT || c == CTUI_WM_CHECK_XKB_VARIANT ||
         c == CTUI_WM_CHECK_XKB_OPTIONS;
}

/* row i's text checked (xkb): 0 with what it means in out, -1 with the
 * problem; 0 and "" for rows without a check */
static int check_row(const PAGE *p, int i, char *out, size_t cap) {
  const CTUI_WM_SETTING *s = &p->def->settings[i];
  const char *text = p->texts[i];
  out[0] = '\0';
  if (s->kind != CTUI_WM_SET_TEXT || !text[0]) {
    return 0;
  }
  if (!xkb_check(s->check)) {
    return ctui_wm_settings_check(s, text, out, cap);
  }
  if (!g_xkb.n_layouts) {
    return 0; /* no rules list to check against */
  }
  switch (s->check) {
  case CTUI_WM_CHECK_XKB_LAYOUT:
    return ctui_wm_xkb_describe_layout(&g_xkb, text, out, cap);
  case CTUI_WM_CHECK_XKB_VARIANT: {
    int l = layout_row(p);
    return ctui_wm_xkb_describe_variant(&g_xkb, l >= 0 ? p->texts[l] : "",
                                        text, out, cap);
  }
  case CTUI_WM_CHECK_XKB_OPTIONS:
    return ctui_wm_xkb_describe_options(&g_xkb, text, out, cap);
  default:
    break;
  }
  return 0;
}

static void refresh(PAGE *p) {
  for (int i = 0; i < p->def->count; i++) {
    const CTUI_WM_SETTING *s = &p->def->settings[i];
    CTUI_FORM_ROW *r = &p->rows[i];
    char checked[160];
    if (check_row(p, i, checked, sizeof checked) != 0) {
      snprintf(p->hints[i], sizeof p->hints[i], "✗ %s", checked);
    } else if (checked[0]) {
      snprintf(p->hints[i], sizeof p->hints[i], "%s", checked);
    } else {
      ctui_wm_settings_hint(s, r, p->hints[i], sizeof p->hints[i]);
    }
    if (p->absent[i]) {
      snprintf(p->hints[i], sizeof p->hints[i], "%s is off (Services)",
               s->path[0]);
    }
    r->hint = p->hints[i][0] ? p->hints[i] : NULL;
    r->disabled = (s->needs > 0 && !p->rows[s->needs - 1].value) ||
                  p->absent[i];
  }
}

/* --- the list pages' state (drawn and worked further down) --- */

static CTUI_WM_KEYS g_keys;
static CTUI_WM_RULE_LIST g_rules;
static CTUI_TABLE g_keys_table, g_rules_table;
/* the rule editor's choices: the config's zones (by name, any screen's)
 * and screens, "default" first */
#define MAX_NAMES 32
static char g_zone_names[MAX_NAMES][64], g_output_names[MAX_NAMES][64];
static const char *g_zone_opts[MAX_NAMES + 2], *g_output_opts[MAX_NAMES + 2];
static int g_zone_count, g_output_count;

static void add_name(char (*names)[64], const char **opts, int *count,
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

/* the Zones page: the zones, or (level 1 and deeper) the widgets of one,
 * into its rows and columns */
static CTUI_WM_ZONE_LIST g_zones;
static CTUI_TABLE g_zones_table;
static CTUI_WM_WIDGET_LIST g_widgets;
static CTUI_TABLE g_widgets_table;
static int g_zlevel;
static int g_zone_sel;      /* the zone whose widgets are shown */
static CTUI_WM_ZPATH g_zat; /* the widget whose children are listed */
static int g_zback[CTUI_WM_ZPATH_MAX]; /* the selection one level up */

static void zones_load(const CTUI_WM_JSON *doc) {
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

/* the Displays page: the monitors live, and what the config's "outputs"
 * says of each */
#define MAX_SAVED 16
static CTUI_WM_OUTMAN *g_om;
static char g_om_err[256];
static CTUI_TABLE g_disp_table;
static struct {
  char name[64];
  CTUI_WM_OUTPUT_CFG c;
} g_saved[MAX_SAVED];
static int g_saved_count;

static void saved_load(const CTUI_WM_JSON *doc) {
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

static void lists_load(const CTUI_WM_JSON *doc) {
  zones_load(doc);
  saved_load(doc);
  ctui_wm_keys_free(&g_keys);
  ctui_wm_keys_load(doc, &g_keys);
  g_keys_table.count = g_keys.count;
  ctui_table_select(&g_keys_table, g_keys_table.selected);
  ctui_wm_rules_free(&g_rules);
  ctui_wm_rules_load(doc, &g_rules);
  g_rules_table.count = g_rules.count;
  ctui_table_select(&g_rules_table, g_rules_table.selected);
  g_zone_opts[0] = g_output_opts[0] = "default";
  g_zone_count = g_output_count = 1;
  const CTUI_WM_JSON *sc = ctui_wm_json_get(doc, "screens");
  for (int i = 0; sc && sc->type == CTUI_WM_JSON_OBJECT && i < sc->count;
       i++) {
    add_name(g_output_names, g_output_opts, &g_output_count, sc->keys[i]);
    const CTUI_WM_JSON *z = ctui_wm_json_get(&sc->items[i], "zones");
    for (int j = 0; z && z->type == CTUI_WM_JSON_OBJECT && j < z->count;
         j++) {
      add_name(g_zone_names, g_zone_opts, &g_zone_count, z->keys[j]);
    }
  }
}

/* every row from the config's text; with keep_dirty, the rows changed
 * since the last save stay as they are */
static void show_all(const char *text, int keep_dirty) {
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, NULL, 0);
  for (int k = 0; k < g_page_count; k++) {
    PAGE *p = &g_pages[k];
    for (int i = 0; i < p->def->count; i++) {
      if (!(keep_dirty && p->dirty[i])) {
        ctui_wm_settings_show(doc, &p->def->settings[i], &p->rows[i]);
      }
      p->absent[i] = !ctui_wm_settings_there(doc, &p->def->settings[i]);
    }
    refresh(p);
  }
  lists_load(doc);
  ctui_wm_json_free(doc);
}

/* --- saving --- */

/* the river window manager's own check of "wm" (it refuses the whole
 * section over one bad key: every binding back to the defaults) */
static int wm_ok(const CTUI_WM_CONFIG *cfg, char *err, size_t cap) {
  CTUI_WM_RWM_RULES r;
  int ok = ctui_wm_rwm_rules_load(cfg, &r, err, cap) == 0;
  ctui_wm_rwm_rules_free(&r);
  return ok;
}

/* cur (the config's new text; text = as it was on disk) checked the way
 * the supervisor and the window manager will, saved, and the supervisor
 * told; the status line says how it went (held: what still waits). 0, or
 * -1 when nothing was written */
static int commit(const char *text, const char *cur, const char *held) {
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_config_parse(cur, g_sh.config, err, sizeof err);
  if (!cfg) {
    /* the supervisor's own check: a config it would refuse isn't written */
    status(1, "Not saved, ctui-wm would refuse the config: %s", err);
    return -1;
  }
  if (!wm_ok(cfg, err, sizeof err)) {
    status(1, "Not saved, the window manager would refuse \"wm\": %s", err);
    ctui_wm_config_free(cfg);
    return -1;
  }
  if (strcmp(cur, text) != 0 &&
      ctui_wm_jsonedit_save(g_sh.config, cur, err, sizeof err) != 0) {
    status(1, "Not saved: %s", err);
    ctui_wm_config_free(cfg);
    return -1;
  }
  g_sh.style = cfg->apps_style; /* "App colours" show at once */
  ctui_wm_config_free(cfg);
  const char *done;
  if (strcmp(cur, text) == 0) {
    done = "Nothing changed in the config.";
  } else if (ctui_wm_hub_alive(ctui_wm_hub_socket()) &&
             ctui_wm_hub_tell(ctui_wm_hub_socket(),
                              "{\"cmd\":\"reload\"}") == 0) {
    done = "Saved; ctui-wm was told to reload.";
  } else {
    done = "Saved; ctui-wm isn't running, it reads it on its next start.";
  }
  if (held[0]) {
    status(1, "%s Not yet: %s", done, held);
  } else {
    status(0, "%s", done);
  }
  ctui_logf(E_INF, "[CTUI_WM:SETTINGS] - %s (%s)\n", g_status, g_sh.config);
  return 0;
}

/* the rows changed since the last save, written into the config's text
 * as it is on disk now (edits made by hand meanwhile kept), checked the
 * way the supervisor will, saved, and the supervisor told. A row that
 * doesn't check out (a layout half typed) waits; the rest go. */
static void save_now(void) {
  char err[512], held[256] = "";
  static unsigned char go[MAX_PAGES][MAX_ROWS];
  int any = 0;
  for (int k = 0; k < g_page_count; k++) {
    PAGE *p = &g_pages[k];
    for (int i = 0; i < p->def->count; i++) {
      char why[160];
      go[k][i] = p->dirty[i] && check_row(p, i, why, sizeof why) == 0;
      if (p->dirty[i] && !go[k][i] && !held[0]) {
        snprintf(held, sizeof held, "%s: %s", p->def->settings[i].label,
                 why);
      }
      any |= go[k][i];
    }
  }
  if (!any) {
    if (held[0]) {
      status(1, "Not saved yet: %s", held);
    }
    return;
  }
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  if (!text) {
    status(1, "Can't read the config: %s", err);
    return;
  }
  char *cur = strdup(text);
  for (int k = 0; cur && k < g_page_count; k++) {
    PAGE *p = &g_pages[k];
    char *next = ctui_wm_settings_write(cur, p->def->settings, p->rows, go[k],
                                        p->def->count, err, sizeof err);
    free(cur);
    cur = next;
  }
  if (!cur) {
    status(1, "Not saved: %s", err);
  } else if (commit(text, cur, held) == 0) {
    for (int k = 0; k < g_page_count; k++) {
      for (int i = 0; i < MAX_ROWS; i++) {
        g_pages[k].dirty[i] &= !go[k][i];
      }
    }
    show_all(cur, 1); /* edits made by hand meanwhile show up too */
  }
  free(cur);
  free(text);
}

static int on_save_timer(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_save_timer);
  g_save_timer = NULL;
  save_now();
  return 1;
}

/* row i of p changed: saved once nothing changes for a moment */
static void changed(PAGE *p, int i) {
  p->dirty[i] = 1;
  refresh(p);
  if (g_save_timer) {
    ctui_timer_cancel(g_save_timer);
  }
  g_save_timer = ctui_timer_register(SAVE_MS, &g_side_w, on_save_timer);
  g_status[0] = '\0';
}

/* --- the dialog --- */

/* the buttons' end: a pointer, whatever the libc's NULL is (glibc,
 * musl); `sentinel` has the compiler check every call ends with it */
#define DLG_END ((const char *)NULL)
static void dialog_open(const char *title, void (*done)(int), int focus,
                        ...) __attribute__((sentinel));

/* opens the dialog; buttons NULL-terminated, focus the one Enter picks */
static void dialog_open(const char *title, void (*done)(int), int focus,
                        ...) {
  g_dlg.title = title;
  g_dlg.text = g_dlg_text;
  g_dlg.entry = NULL;
  g_dlg.progress = -1;
  g_dlg.style = &g_sh.style;
  g_dlg.button_count = 0;
  va_list ap;
  va_start(ap, focus);
  const char *b;
  while ((b = va_arg(ap, const char *)) &&
         g_dlg.button_count < CTUI_DIALOG_MAX_BUTTONS) {
    g_dlg.buttons[g_dlg.button_count++] = b;
  }
  va_end(ap);
  g_dlg.focus = focus;
  g_dlg.open = 1;
  g_dlg_done = done;
}

static void dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_dlg.open) {
    ctui_dialog_render(self, comp);
  }
}

static void dlg_result(int what) {
  if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
    void (*done)(int) = g_dlg_done;
    g_dlg_done = NULL;
    if (done) {
      done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
  }
}

/* turning a section off takes what's in it along: asked first when
 * there's something */
static struct {
  PAGE *page;
  int row;
} g_off;

static void section_off_done(int pick) {
  if (pick == 0) {
    g_off.page->rows[g_off.row].value = 0;
    changed(g_off.page, g_off.row);
  }
}

/* 1 if row i of p (a SECTION just switched off) waits for the question */
static int section_off_ask(PAGE *p, int i) {
  const CTUI_WM_SETTING *s = &p->def->settings[i];
  char err[256];
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  CTUI_WM_JSON *doc = text ? ctui_wm_json_parse(text, NULL, 0) : NULL;
  int n = ctui_wm_settings_members(doc, s);
  ctui_wm_json_free(doc);
  free(text);
  if (n == 0) {
    return 0;
  }
  p->rows[i].value = 1; /* until the answer */
  g_off.page = p;
  g_off.row = i;
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "\"%s\" has %d setting%s in the config; turning it off takes "
           "%s out with it (config.json.bak keeps the file as it was, until "
           "the next save).",
           s->path[0], n, n == 1 ? "" : "s", n == 1 ? "it" : "them");
  dialog_open("Turn it off?", section_off_done, 1, "Turn off", "Keep it",
              DLG_END);
  return 1;
}

/* --- a box over the page (the picker, the rule editor) --- */

static void draw_box(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int x, int y,
                     int w, int h, const char *title) {
  const CTUI_STYLE *st = &g_sh.style;
  for (int r = 0; r < h; r++) {
    for (int c = 0; c < w; c++) {
      int top = r == 0, bot = r == h - 1, lft = c == 0, rgt = c == w - 1;
      uint32_t ch = top && lft   ? 0x256d /* ╭ */
                    : top && rgt ? 0x256e
                    : bot && lft ? 0x2570
                    : bot && rgt ? 0x256f
                    : top || bot ? 0x2500
                    : lft || rgt ? 0x2502
                                 : ' ';
      ctui_widget_putc(self, comp, y + r, x + c, ch, st->title_fg, st->bg);
    }
  }
  ctui_widget_puts_cut(self, comp, y, x + 2, title, w - 4, st->title_fg,
                       st->bg);
}

/* --- the picker: xkb's list for a keyboard row --- */

static struct {
  int open;
  PAGE *page;
  int row;
  CTUI_WM_CHECK check;
  const CTUI_WM_XKB_ITEM *items;
  int n;
  int *shown; /* the items matching the filter */
  int count;
  char layout[64]; /* a variant's */
  char filter_buf[64];
  CTUI_ENTRY filter;
  CTUI_TABLE table;
  int x, y, w, h; /* the box, from the last render */
  char title[96];
  /* set: a pick goes here instead of into a keyboard row */
  void (*chosen)(const char *name);
} g_pick;

static const CTUI_TABLE_COLUMN PICK_COLUMNS[] = {
    {.title = "Name", .width = 22},
    {.title = "Description"},
};

static const char *pick_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  (void)scratch;
  (void)cap;
  const CTUI_WM_XKB_ITEM *it = &g_pick.items[g_pick.shown[row]];
  if (col == 0) {
    return it->name;
  }
  if (g_pick.check == CTUI_WM_CHECK_XKB_OPTIONS && it->of) {
    snprintf(scratch, cap, "%s: %s", it->of, it->desc);
    return scratch;
  }
  return it->desc;
}

/* how well item i matches the filter: 0 its name exactly, 1 its name's
 * start, 2 inside its name, 3 its description (or group); -1 not */
static int pick_rank(const CTUI_WM_XKB_ITEM *it, const char *f) {
  if (!*f) {
    return 0;
  }
  const char *at = strcasestr(it->name, f);
  if (at) {
    return strcasecmp(it->name, f) == 0 ? 0 : at == it->name ? 1 : 2;
  }
  return strcasestr(it->desc, f) || (it->of && strcasestr(it->of, f)) ? 3
                                                                       : -1;
}

static void pick_filter(void) {
  g_pick.count = 0;
  for (int rank = 0; rank <= 3; rank++) {
    for (int i = 0; i < g_pick.n; i++) {
      const CTUI_WM_XKB_ITEM *it = &g_pick.items[i];
      if (g_pick.check == CTUI_WM_CHECK_XKB_VARIANT &&
          (!it->of || strcmp(it->of, g_pick.layout) != 0)) {
        continue;
      }
      if (pick_rank(it, g_pick.filter_buf) == rank) {
        g_pick.shown[g_pick.count++] = i;
      }
    }
  }
  g_pick.table.count = g_pick.count;
  ctui_table_select(&g_pick.table, 0);
}

/* the comma list's last item starts here: the one a pick replaces */
static char *last_item(char *list) {
  char *c = strrchr(list, ',');
  return c ? c + 1 : list;
}

static void pick_show(const char *now);

static void pick_open(PAGE *p, int row) {
  const CTUI_WM_SETTING *s = &p->def->settings[row];
  if (!g_xkb.n_layouts) {
    status(1, "xkb's list of layouts isn't there (evdev.lst).");
    return;
  }
  g_pick.page = p;
  g_pick.row = row;
  g_pick.check = s->check;
  if (s->check == CTUI_WM_CHECK_XKB_VARIANT) {
    /* the variant for the layout at the same place in its list */
    int l = layout_row(p), k = 0;
    for (const char *c = p->texts[row]; *c; c++) {
      k += *c == ',';
    }
    const char *lp = l >= 0 ? p->texts[l] : "";
    for (int j = 0; j < k && lp; j++) {
      lp = strchr(lp, ',');
      lp = lp ? lp + 1 : NULL;
    }
    size_t len = lp ? strcspn(lp, ",") : 0;
    snprintf(g_pick.layout, sizeof g_pick.layout, "%.*s", (int)len,
             lp ? lp : "");
    if (!g_pick.layout[0]) {
      status(1, "Set the layout first: a variant is one of a layout's.");
      return;
    }
    g_pick.items = g_xkb.variants;
    g_pick.n = g_xkb.n_variants;
  } else if (s->check == CTUI_WM_CHECK_XKB_LAYOUT) {
    g_pick.items = g_xkb.layouts;
    g_pick.n = g_xkb.n_layouts;
  } else {
    g_pick.items = g_xkb.options;
    g_pick.n = g_xkb.n_options;
  }
  snprintf(g_pick.title, sizeof g_pick.title, " %s%s ",
           s->check == CTUI_WM_CHECK_XKB_LAYOUT    ? "Layouts"
           : s->check == CTUI_WM_CHECK_XKB_VARIANT ? "Variants of "
                                                   : "Options",
           s->check == CTUI_WM_CHECK_XKB_VARIANT ? g_pick.layout : "");
  g_pick.chosen = NULL;
  pick_show(last_item(p->texts[row]));
}

/* the list in g_pick.items shown, the cursor on now */
static void pick_show(const char *now) {
  free(g_pick.shown);
  g_pick.shown = calloc((size_t)g_pick.n + 1, sizeof *g_pick.shown);
  g_pick.filter = (CTUI_ENTRY){.buf = g_pick.filter_buf,
                               .cap = sizeof g_pick.filter_buf,
                               .placeholder = "type to filter",
                               .style = &g_sh.style};
  ctui_entry_clear(&g_pick.filter);
  g_pick.table = (CTUI_TABLE){.columns = PICK_COLUMNS,
                              .column_count = 2,
                              .header = 1,
                              .sort_col = -1,
                              .cell = pick_cell,
                              .style = &g_sh.style};
  pick_filter();
  for (int i = 0; i < g_pick.count; i++) {
    if (strcmp(g_pick.items[g_pick.shown[i]].name, now) == 0) {
      ctui_table_select(&g_pick.table, i);
    }
  }
  g_pick.open = 1;
}

static void pick_close(void) {
  g_pick.open = 0;
  free(g_pick.shown);
  g_pick.shown = NULL;
}

static void pick_choose(void) {
  if (g_pick.count > 0 && g_pick.chosen) {
    void (*chosen)(const char *) = g_pick.chosen;
    char name[64];
    snprintf(name, sizeof name, "%s",
             g_pick.items[g_pick.shown[g_pick.table.selected]].name);
    pick_close();
    chosen(name);
    return;
  }
  if (g_pick.count > 0) {
    PAGE *p = g_pick.page;
    char *text = p->texts[g_pick.row];
    char *at = last_item(text);
    const char *name = g_pick.items[g_pick.shown[g_pick.table.selected]].name;
    snprintf(at, CTUI_WM_SET_TEXT_CAP - (size_t)(at - text), "%s", name);
    ctui_entry_set(&p->entries[g_pick.row], text);
    changed(p, g_pick.row);
    status(0, "%s: %s (add another after a comma)",
           p->def->settings[g_pick.row].label, name);
  }
  pick_close();
}

static void pick_table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_pick.x + 2;
  self->y = g_pick.y + 3;
  self->w = g_pick.w - 4;
  self->h = g_pick.h - 4;
}

static void pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (!g_pick.open) {
    return;
  }
  const CTUI_STYLE *st = &g_sh.style;
  g_pick.w = self->w - 8 > 90 ? 90 : self->w - 8;
  g_pick.h = self->h - 4;
  g_pick.x = (self->w - g_pick.w) / 2;
  g_pick.y = 2;
  if (g_pick.w < 20 || g_pick.h < 6) {
    return;
  }
  draw_box(self, comp, g_pick.x, g_pick.y, g_pick.w, g_pick.h, g_pick.title);
  ctui_widget_puts(self, comp, g_pick.y + 1, g_pick.x + 2, "/", st->dim_fg,
                   st->bg);
  ctui_entry_draw(self, comp, g_pick.y + 1, g_pick.x + 4, g_pick.w - 6,
                  &g_pick.filter, 1);
  const char *keys = " enter: pick · esc: cancel ";
  ctui_widget_puts_cut(self, comp, g_pick.y + g_pick.h - 1, g_pick.x + 2,
                       keys, g_pick.w - 4, st->dim_fg, st->bg);
  ctui_widget_init(&g_pick_table_w, comp);
  ctui_widget_dispatch_render(&g_pick_table_w, comp);
}

static int pick_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  switch (kp->type) {
  case CTUI_KEY_ESC:
    pick_close();
    return 1;
  case CTUI_KEY_ENTER:
    pick_choose();
    return 1;
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
  case CTUI_KEY_PGUP:
  case CTUI_KEY_PGDN:
    return ctui_table_key(&g_pick.table, kp);
  default:
    if (ctui_entry_key(&g_pick.filter, kp)) {
      pick_filter();
    }
    return 1;
  }
}

static int pick_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  int inside = m->col >= g_pick.x && m->col < g_pick.x + g_pick.w &&
               m->row >= g_pick.y && m->row < g_pick.y + g_pick.h;
  if (!inside) {
    if (m->action == CTUI_MOUSE_PRESS) {
      pick_close();
    }
    return 1;
  }
  int what = ctui_table_mouse(&g_pick.table, &g_pick_table_w, m);
  if (what == CTUI_TABLE_ACTIVATE) {
    pick_choose();
  }
  return 1;
}

/* --- the list pages: keys, window rules --- */

static char g_dlg_buf[256];
static CTUI_ENTRY g_dlg_entry;
static char g_edit_key[256]; /* the key the action dialog is about */

/* text with the list edit made by write(), committed; the lists (and
 * everything else) shown from the file after it */
static void list_commit(char *(*write)(const char *text, char *err,
                                       size_t cap)) {
  char err[512];
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  if (!text) {
    status(1, "Can't read the config: %s", err);
    return;
  }
  char *cur = write(text, err, sizeof err);
  if (!cur) {
    status(1, "Not saved: %s", err);
  } else if (commit(text, cur, "") == 0) {
    show_all(cur, 1);
  } else {
    show_all(text, 1); /* the lists back to what's saved */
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
  return it->bad                                ? "✗ refused"
         : it->from == CTUI_WM_KEYS_CHANGED     ? "yours"
         : it->from == CTUI_WM_KEYS_UNBOUND     ? "unbound"
         : it->from == CTUI_WM_KEYS_ADDED       ? "yours"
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
  list_commit(key_write);
  int i = ctui_wm_keys_find(&g_keys, key);
  if (i >= 0) {
    ctui_table_select(&g_keys_table, i);
  }
}

static void key_action_ask(const char *key, const char *action,
                           const char *problem);

static void key_action_done(int pick) {
  if (pick != 0) {
    return;
  }
  char why[256];
  if (g_dlg_buf[0] &&
      ctui_wm_keys_check_action(g_dlg_buf, why, sizeof why) != 0) {
    char again[256];
    snprintf(again, sizeof again, "%s", g_dlg_buf);
    key_action_ask(g_edit_key, again, why);
    return;
  }
  key_set(g_edit_key, g_dlg_buf);
}

/* what key does, asked (problem: why the last answer wasn't taken) */
static void key_action_ask(const char *key, const char *action,
                           const char *problem) {
  char acts[768];
  ctui_wm_keys_actions(acts, sizeof acts);
  snprintf(g_edit_key, sizeof g_edit_key, "%s", key);
  snprintf(g_dlg_text, sizeof g_dlg_text, "%s%s%sEmpty: nothing. %s.",
           problem ? "✗ " : "", problem ? problem : "", problem ? ". " : "",
           acts);
  static char title[96];
  snprintf(title, sizeof title, "What %s does", key);
  dialog_open(title, key_action_done, 0, "Save", "Cancel", DLG_END);
  g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf, .cap = sizeof g_dlg_buf,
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
    key_action_ask(g_keys.items[i].key, g_keys.items[i].action, NULL);
    return;
  }
  key_action_ask(spec, "", NULL);
}

static void key_new_ask(const char *spec, const char *problem) {
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "%s%s%smod+mod+key: super+t, ctrl+alt+delete, super+shift+f1, "
           "XF86AudioPlay. Mods: super, ctrl, alt, shift; keys by xkb's "
           "names. \"super\" alone is a tap of it.",
           problem ? "✗ " : "", problem ? problem : "", problem ? ". " : "");
  dialog_open("A new key", key_new_done, 0, "Next", "Cancel", DLG_END);
  g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf, .cap = sizeof g_dlg_buf,
                             .placeholder = "super+t",
                             .style = &g_sh.style};
  ctui_entry_set(&g_dlg_entry, spec);
  g_dlg.entry = &g_dlg_entry;
  g_dlg.width = 64;
}

static int keys_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const CTUI_WM_KEYS_ITEM *it =
      g_keys.count ? &g_keys.items[g_keys_table.selected] : NULL;
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  if (it && (kp->type == CTUI_KEY_ENTER || ch == 'e')) {
    key_action_ask(it->key, it->action, NULL);
  } else if (ch == 'a' || ch == 'n') {
    key_new_ask("", NULL);
  } else if (it && (ch == 'd' || kp->type == CTUI_KEY_DELETE)) {
    if (!it->action[0] && it->from != CTUI_WM_KEYS_ADDED) {
      status(0, "%s does nothing already.", it->key);
    } else {
      char key[64];
      snprintf(key, sizeof key, "%s", it->key);
      key_set(key, "");
    }
  } else if (it && ch == 'r') {
    if (it->from == CTUI_WM_KEYS_CHANGED ||
        it->from == CTUI_WM_KEYS_UNBOUND) {
      char key[64];
      snprintf(key, sizeof key, "%s", it->key);
      key_set(key, NULL);
    } else {
      status(0, "%s", it->from == CTUI_WM_KEYS_ADDED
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
  list_commit(rules_write);
}

/* --- a form in a box over the page (a rule, a zone's settings) --- */

static struct {
  int open;
  const char *title;
  CTUI_FORM form;
  int save_row;         /* its Save button; Cancel is the row after it */
  void (*save)(void);   /* Save pressed, or Enter in an entry */
  void (*hints)(void);  /* the rows' hints, before each draw */
  int x, y, w, h;
} g_box;
static CTUI_WIDGET g_box_w, g_box_form_w;

static void box_open(const char *title, CTUI_FORM_ROW *rows, int count,
                     int save_row, void (*save)(void), void (*hints)(void)) {
  g_box.title = title;
  g_box.form = (CTUI_FORM){.rows = rows, .count = count, .drag = -1,
                           .style = &g_sh.style};
  g_box.save_row = save_row;
  g_box.save = save;
  g_box.hints = hints;
  ctui_form_focus(&g_box.form, 0);
  g_box.open = 1;
}

static void box_result(int what) {
  if (what == CTUI_FORM_PRESSED) {
    if (g_box.form.focus == g_box.save_row + 1) {
      g_box.open = 0;
    } else {
      g_box.save();
    }
  }
  if (g_box.open && g_box.hints) {
    g_box.hints();
  }
}

static int box_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    g_box.open = 0;
    return 1;
  }
  box_result(ctui_form_key(&g_box.form, kp));
  return 1;
}

static int box_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  int inside = m->col >= g_box.x && m->col < g_box.x + g_box.w &&
               m->row >= g_box.y && m->row < g_box.y + g_box.h;
  if (inside) { /* a click beside it doesn't lose the edits */
    box_result(ctui_form_mouse(&g_box.form, &g_box_form_w, m));
  }
  return 1;
}

static void box_form_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_box.x + 2;
  self->y = g_box.y + 2;
  self->w = g_box.w - 4;
  self->h = g_box.h - 3;
}

static void box_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (!g_box.open) {
    return;
  }
  g_box.w = self->w - 8 > 72 ? 72 : self->w - 8;
  g_box.h = g_box.form.count + 4;
  g_box.x = (self->w - g_box.w) / 2;
  g_box.y = self->h > g_box.h + 4 ? 3 : 0;
  if (g_box.w < 30 || g_box.h > self->h) {
    return;
  }
  if (g_box.hints) {
    g_box.hints();
  }
  draw_box(self, comp, g_box.x, g_box.y, g_box.w, g_box.h, g_box.title);
  ctui_widget_puts_cut(self, comp, g_box.y + g_box.h - 1, g_box.x + 2,
                       " enter on save · esc: cancel ", g_box.w - 4,
                       g_sh.style.dim_fg, g_sh.style.bg);
  ctui_widget_init(&g_box_form_w, comp);
  ctui_widget_dispatch_render(&g_box_form_w, comp);
}

/* the rule editor */
enum { RE_APP, RE_FRAME, RE_FLOAT, RE_ZONE, RE_OUTPUT, RE_GAP, RE_SAVE,
       RE_CANCEL, RE_ROWS };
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
  add_name(names, opts, count, name);
  for (int i = 1; i < *count; i++) {
    if (strcmp(opts[i], name) == 0) {
      return i;
    }
  }
  return 0;
}

static void rule_save(void);
static void rule_hints(void);

static void rule_edit(int index) {
  const CTUI_WM_RULE_ITEM blank = {.frame = -1, .floating = -1};
  const CTUI_WM_RULE_ITEM *r = index >= 0 ? &g_rules.items[index] : &blank;
  g_re.index = index;
  g_re.problem[0] = '\0';
  g_re.app_entry = (CTUI_ENTRY){.buf = g_re.app, .cap = sizeof g_re.app,
                                .placeholder = "zen, org.kde.*, steam_app_*",
                                .style = &g_sh.style};
  ctui_entry_set(&g_re.app_entry, r->app_id);
  CTUI_FORM_ROW *w = g_re.rows;
  w[RE_APP] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "App id",
                              .entry = &g_re.app_entry};
  w[RE_FRAME] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE, .label = "Frame",
                                .options = FRAME_OPTS, .option_count = 3,
                                .value = r->frame < 0 ? 0 : r->frame ? 1 : 2};
  w[RE_FLOAT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE, .label = "Opens",
                                .options = FLOAT_OPTS, .option_count = 3,
                                .value = r->floating < 0 ? 0
                                         : r->floating   ? 1
                                                         : 2};
  w[RE_ZONE] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_CHOICE, .label = "Fills zone",
      .value = opt_of(g_zone_opts, &g_zone_count, g_zone_names, r->zone)};
  w[RE_ZONE].options = g_zone_opts;
  w[RE_ZONE].option_count = g_zone_count;
  w[RE_OUTPUT] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_CHOICE, .label = "On monitor",
      .value =
          opt_of(g_output_opts, &g_output_count, g_output_names, r->output)};
  w[RE_OUTPUT].options = g_output_opts;
  w[RE_OUTPUT].option_count = g_output_count;
  w[RE_GAP] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  w[RE_SAVE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  w[RE_CANCEL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  box_open(index >= 0 ? " A window rule " : " A new window rule ", g_re.rows,
           RE_ROWS, RE_SAVE, rule_save, rule_hints);
}

static void rule_hints(void) {
  CTUI_FORM_ROW *w = g_re.rows;
  w[RE_APP].hint = g_re.problem[0] ? g_re.problem : "a glob: * ? [...]";
  w[RE_FRAME].hint = w[RE_FRAME].value == 1   ? "even if it draws its own"
                     : w[RE_FRAME].value == 2 ? "not even a border"
                                              : NULL;
  w[RE_FLOAT].hint = w[RE_FLOAT].value == 1 ? "centred, 2/3 of its area"
                                            : NULL;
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
           w[RE_OUTPUT].value ? w[RE_OUTPUT].options[w[RE_OUTPUT].value]
                              : "");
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

static int rules_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int sel = g_rules_table.selected;
  int have = g_rules.count > 0;
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  if (have && (kp->type == CTUI_KEY_ENTER || ch == 'e')) {
    rule_edit(sel);
  } else if (ch == 'a' || ch == 'n') {
    rule_edit(-1);
  } else if (have && (ch == 'd' || kp->type == CTUI_KEY_DELETE)) {
    g_del_rule = sel;
    snprintf(g_dlg_text, sizeof g_dlg_text, "The rule for \"%s\" goes.",
             g_rules.items[sel].app_id);
    dialog_open("Delete the rule?", rule_delete_done, 1, "Delete", "Keep it",
                DLG_END);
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
static void disp_open(void) {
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
  list_commit(disp_write);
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
    status(1, "Couldn't go back: %s", err);
  } else {
    status(0, "Back as it was.");
  }
  disp_open();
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
    status(1, "Not tried: %s", err);
    disp_open();
    return;
  }
  if (ctui_wm_outman_apply(g_om, &c, 1, 0, err, sizeof err) != 0) {
    status(1, "Not applied: %s", err);
    disp_open();
    return;
  }
  disp_open();
  g_de.tried = c;
  g_de.countdown = 15;
  de_countdown_text();
  dialog_open("Keep them?", de_keep_done, 0, "Keep", "Go back", DLG_END);
  de_timer_stop();
  g_de.timer = ctui_timer_register(1000, &g_side_w, de_tick);
}

static void disp_edit(int i) {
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
    status(1, "%s lists no modes.", h->name);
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
  box_open(g_de.title, g_de.rows, DE_ROWS, DE_APPLY, de_apply, de_hints);
}

static int disp_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  const CTUI_WM_OUTHEAD *heads;
  int n = disp_heads(&heads);
  int sel = g_disp_table.selected;
  if (!g_om) {
    return 0;
  }
  if (n && (kp->type == CTUI_KEY_ENTER || ch == 'e')) {
    disp_edit(sel);
  } else if (n && ch == 's') {
    CTUI_WM_OUTPUT_CFG c;
    ctui_wm_outman_state(&heads[sel], &c);
    char name[64];
    snprintf(name, sizeof name, "%s", heads[sel].name);
    c.name = name;
    disp_save(name, &c);
  } else if (n && (ch == 'd' || kp->type == CTUI_KEY_DELETE)) {
    if (!saved_of(heads[sel].name)) {
      status(0, "%s isn't in the config.", heads[sel].name);
    } else {
      char name[64];
      snprintf(name, sizeof name, "%s", heads[sel].name);
      disp_save(name, NULL);
    }
  } else if (ch == 'g') {
    disp_open();
  } else {
    return ctui_table_key(&g_disp_table, kp) != CTUI_TABLE_NONE;
  }
  return 1;
}

/* sound, network, bluetooth, power, mouse: the supervisor's services over
 * the hub */

enum { LIVE_N = 5 };
static struct {
  CTUI_WM_LIVE live;
  CTUI_TABLE table;
  CTUI_WM_HUBCONN conn;
  CTUI_WIDGET owner; /* the hub connection's (its handlers run as it) */
  int started;
} g_lv[LIVE_N];
static int g_lv_forget; /* the row a confirm is about */

static const CTUI_TABLE_COLUMN LIVE_COLUMNS[] = {
    {.title = "", .width = 34},
    {.title = "", .width = 18},
    {.title = ""},
};

static int live_of(const PAGE *p) {
  switch (p ? p->def->kind : CTUI_WM_SET_ROWS) {
  case CTUI_WM_SET_SOUND:
    return CTUI_WM_LIVE_SOUND;
  case CTUI_WM_SET_NETWORK:
    return CTUI_WM_LIVE_NETWORK;
  case CTUI_WM_SET_BLUETOOTH:
    return CTUI_WM_LIVE_BLUETOOTH;
  case CTUI_WM_SET_POWER:
    return CTUI_WM_LIVE_POWER;
  case CTUI_WM_SET_MOUSE:
    return CTUI_WM_LIVE_MOUSE;
  default:
    return -1;
  }
}

static const char *live_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  ctui_wm_live_cell(ctx, row, col, scratch, cap);
  return scratch;
}

static unsigned char live_fg(void *ctx, int row) {
  const CTUI_WM_LIVE *l = ctx;
  return l->rows[row].kind == CTUI_WM_LIVE_HEAD ? g_sh.style.title_fg : 0;
}

/* the cursor off a heading, in dir */
static void live_fix(int k, int dir) {
  CTUI_TABLE *t = &g_lv[k].table;
  int at = ctui_wm_live_next(&g_lv[k].live, t->selected, dir);
  if (at < 0) {
    at = ctui_wm_live_next(&g_lv[k].live, t->selected, -dir);
  }
  if (at >= 0 && at != t->selected) {
    ctui_table_select(t, at);
  }
}

static int live_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
  int k = 0;
  while (k < LIVE_N - 1 && conn != &g_lv[k].conn) {
    k++;
  }
  if (!msg) {
    ctui_wm_live_clear(&g_lv[k].live);
    g_lv[k].live.got = 0;
    g_lv[k].table.count = 0;
    return 1;
  }
  if (!ctui_wm_live_take(&g_lv[k].live, msg)) {
    return 0;
  }
  g_lv[k].table.count = g_lv[k].live.count;
  ctui_table_select(&g_lv[k].table, g_lv[k].table.selected);
  live_fix(k, 1);
  return 1;
}

/* the page's hub connection, from its first showing on */
static void live_start(int k) {
  if (g_lv[k].started) {
    return;
  }
  g_lv[k].started = 1;
  g_lv[k].live.page = (CTUI_WM_LIVE_PAGE)k;
  g_lv[k].owner = ctui_widget_make(0, 0, 0, 0, NULL, NULL, NULL);
  g_lv[k].conn = (CTUI_WM_HUBCONN){.role = ctui_wm_live_role(k),
                                   .widget = &g_lv[k].owner,
                                   .on_message = live_message};
  g_lv[k].table = (CTUI_TABLE){.columns = LIVE_COLUMNS, .column_count = 3,
                               .sort_col = -1, .cell = live_cell,
                               .row_fg = live_fg, .ctx = &g_lv[k].live,
                               .style = &g_sh.style};
  ctui_wm_hubconn_start(&g_lv[k].conn);
}

static void live_send(int k, const char *verb) {
  char line[CTUI_WM_HUBCONN_CMD_MAX], what[160];
  if (ctui_wm_live_command(&g_lv[k].live, g_lv[k].table.selected, verb, line,
                           sizeof line, what, sizeof what) != 0) {
    return;
  }
  if (ctui_wm_hubconn_send(&g_lv[k].conn, line) != 0) {
    status(1, "ctui-wm isn't answering.");
  } else if (what[0]) {
    status(0, "%s", what);
  }
}

static void live_confirm_done(int pick) {
  if (pick == 0) {
    int k = g_lv_forget >> 16;
    ctui_table_select(&g_lv[k].table, g_lv_forget & 0xffff);
    live_send(k, k == CTUI_WM_LIVE_NETWORK ? "forget" : "remove");
  }
}

static int in_path(const char *name) {
  const char *path = getenv("PATH");
  char buf[4096];
  while (path && *path) {
    size_t n = strcspn(path, ":");
    snprintf(buf, sizeof buf, "%.*s/%s", (int)n, path, name);
    if (n && access(buf, X_OK) == 0) {
      return 1;
    }
    path += n + (path[n] == ':');
  }
  return 0;
}

/* a GUI program, on its own (not our child once it runs) */
static int spawn_detached(const char *prog) {
  pid_t pid = fork();
  if (pid == 0) {
    setsid();
    if (fork() == 0) {
      int fd = open("/dev/null", O_RDWR);
      if (fd >= 0) {
        dup2(fd, 0);
        dup2(fd, 1);
        dup2(fd, 2);
      }
      execlp(prog, prog, (char *)NULL);
      _exit(127);
    }
    _exit(0);
  }
  if (pid > 0) {
    waitpid(pid, NULL, 0);
  }
  return pid > 0 ? 0 : -1;
}

/* the page's full tool: a terminal one here, else a GUI one */
static void live_tool(int k) {
  static const char *const tui[LIVE_N][3] = {
      {"wiremix", NULL}, {"nmtui", NULL}, {"bluetui", "bluetoothctl", NULL},
      {NULL}, {NULL}};
  static const char *const gui[LIVE_N][3] = {
      {"pwvucontrol", "pavucontrol", NULL},
      {"nm-connection-editor", NULL},
      {"blueman-manager", NULL},
      {NULL},
      {"solaar", NULL}};
  if (!tui[k][0] && !gui[k][0]) {
    status(0, "Nothing more to open for this page.");
    return;
  }
  for (int i = 0; tui[k][i]; i++) {
    if (in_path(tui[k][i])) {
      char *argv[] = {(char *)tui[k][i], NULL};
      ctui_wm_appshell_run_here(NULL, argv);
      status(0, "Back from %s.", tui[k][i]);
      return;
    }
  }
  for (int i = 0; gui[k][i]; i++) {
    if (in_path(gui[k][i]) && spawn_detached(gui[k][i]) == 0) {
      status(0, "%s opened.", gui[k][i]);
      return;
    }
  }
  status(1, "None of %s%s%s is installed.", tui[k][0] ? tui[k][0] : "",
         tui[k][0] && gui[k][0] ? ", " : "", gui[k][0] ? gui[k][0] : "");
}

static int live_key(int k, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  CTUI_WM_LIVE *l = &g_lv[k].live;
  int sel = g_lv[k].table.selected;
  const CTUI_WM_LIVE_ROW *r = sel >= 0 && sel < l->count ? &l->rows[sel]
                                                         : NULL;
  if (ch == 'o') {
    live_tool(k);
  } else if (kp->type == CTUI_KEY_ENTER || ch == ' ') {
    live_send(k, "enter");
  } else if ((k == CTUI_WM_LIVE_SOUND || k == CTUI_WM_LIVE_POWER ||
              k == CTUI_WM_LIVE_MOUSE) &&
             (kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_RIGHT ||
              ch == '-' || ch == '+')) {
    live_send(k, kp->type == CTUI_KEY_RIGHT || ch == '+' ? "up" : "down");
  } else if (k == CTUI_WM_LIVE_SOUND && ch == 'm') {
    live_send(k, "mute");
  } else if (k == CTUI_WM_LIVE_NETWORK && ch == 'w') {
    live_send(k, "wifi");
  } else if ((k == CTUI_WM_LIVE_NETWORK || k == CTUI_WM_LIVE_BLUETOOTH) &&
             ch == 's') {
    live_send(k, "scan");
  } else if (k == CTUI_WM_LIVE_BLUETOOTH && ch == 'p') {
    live_send(k, "power");
  } else if (r && ((k == CTUI_WM_LIVE_NETWORK && ch == 'f') ||
                   (k == CTUI_WM_LIVE_BLUETOOTH && ch == 'r'))) {
    char line[CTUI_WM_HUBCONN_CMD_MAX];
    if (ctui_wm_live_command(l, sel, k == CTUI_WM_LIVE_NETWORK ? "forget"
                                                               : "remove",
                             line, sizeof line, NULL, 0) != 0) {
      status(0, "%s", k == CTUI_WM_LIVE_NETWORK
                          ? "Only a saved network can be forgotten."
                          : "Only a paired device can be removed.");
      return 1;
    }
    char name[128];
    ctui_wm_live_cell(l, sel, 0, name, sizeof name);
    g_lv_forget = k << 16 | sel;
    snprintf(g_dlg_text, sizeof g_dlg_text, "%s",
             k == CTUI_WM_LIVE_NETWORK
                 ? "Its saved settings go, the password too."
                 : "It's unpaired: to use it again, pair it again.");
    static char title[160];
    snprintf(title, sizeof title, "%s %s?",
             k == CTUI_WM_LIVE_NETWORK ? "Forget" : "Remove",
             name + strspn(name, " "));
    dialog_open(title, live_confirm_done, 1,
                k == CTUI_WM_LIVE_NETWORK ? "Forget" : "Remove", "Keep it",
                DLG_END);
  } else {
    int old = g_lv[k].table.selected;
    int what = ctui_table_key(&g_lv[k].table, kp);
    live_fix(k, g_lv[k].table.selected >= old ? 1 : -1);
    return what != CTUI_TABLE_NONE;
  }
  return 1;
}

/* default apps, autostart, date & time */

static CTUI_WM_APPS g_apps;
static int g_apps_read;
static CTUI_TABLE g_def_table, g_auto_table, g_time_table;
static CTUI_WM_AUTOSTART *g_auto;
static int g_auto_count;
static CTUI_WM_TIMEINFO g_time;
static int g_time_ok;
static CTUI_WM_XKB_ITEM g_pick_items[128]; /* a picker over apps / zones */
static char *g_zone_names_all; /* timedatectl list-timezones' output */
static int g_def_kind;

static const CTUI_TABLE_COLUMN DEF_COLUMNS[] = {
    {.title = "For", .width = 18},
    {.title = "Opens with", .width = 30},
    {.title = ""},
};

static const CTUI_TABLE_COLUMN AUTO_COLUMNS[] = {
    {.title = "Starts", .width = 34},
    {.title = "", .width = 6},
    {.title = ""},
};

static const CTUI_TABLE_COLUMN TIME_COLUMNS[] = {
    {.title = "", .width = 22},
    {.title = ""},
};

static void apps_read(void) {
  if (!g_apps_read) {
    ctui_wm_apps_scan(&g_apps, NULL);
    g_apps_read = 1;
  }
}

static const char *def_cell(void *ctx, int row, int col, char *scratch,
                            size_t cap) {
  (void)ctx;
  const CTUI_WM_DEFAULT_KIND *k = &ctui_wm_default_kinds[row];
  if (col == 0) {
    return k->label;
  }
  const CTUI_WM_APP *a = ctui_wm_mime_default(&g_apps, k->types[0]);
  if (col == 1) {
    return a ? a->name : "nothing yet";
  }
  snprintf(scratch, cap, "%s", a ? a->id : "");
  return scratch;
}

static void def_chosen(const char *id) {
  const CTUI_WM_DEFAULT_KIND *k = &ctui_wm_default_kinds[g_def_kind];
  char path[PATH_MAX];
  ctui_wm_defaults_path(path, sizeof path);
  char *text = ctui_wm_ini_load(path);
  char *out = text ? ctui_wm_defaults_write(text, k, id) : NULL;
  if (!out || ctui_wm_ini_save(path, out) != 0) {
    status(1, "Couldn't write %s.", path);
  } else {
    const CTUI_WM_APP *now = ctui_wm_mime_default(&g_apps, k->types[0]);
    if (now && strcmp(now->id, id) == 0) {
      status(0, "%s: %s.", k->label, now->name);
    } else {
      status(1, "Written, but a desktop's own list (e.g. river-mimeapps.list) "
                "still says otherwise.");
    }
  }
  free(text);
  free(out);
}

static void def_pick(int row) {
  const CTUI_WM_DEFAULT_KIND *k = &ctui_wm_default_kinds[row];
  const CTUI_WM_APP *c[128];
  int n = ctui_wm_defaults_candidates(&g_apps, k, c, 128);
  if (n == 0) {
    status(1, "No installed app says it opens %s.", k->types[0]);
    return;
  }
  for (int i = 0; i < n; i++) {
    g_pick_items[i] = (CTUI_WM_XKB_ITEM){.name = c[i]->id,
                                         .desc = c[i]->name};
  }
  g_def_kind = row;
  g_pick.items = g_pick_items;
  g_pick.n = n;
  g_pick.check = CTUI_WM_CHECK_NONE;
  g_pick.chosen = def_chosen;
  snprintf(g_pick.title, sizeof g_pick.title, " %s ", k->label);
  pick_show(c[0]->id);
}

static void auto_read(void) {
  free(g_auto);
  g_auto = ctui_wm_autostart_list(&g_auto_count);
  g_auto_table.count = g_auto_count;
  ctui_table_select(&g_auto_table, g_auto_table.selected);
}

static const char *auto_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  const CTUI_WM_AUTOSTART *a = &g_auto[row];
  if (col == 0) {
    return a->name;
  }
  if (col == 1) {
    return a->enabled ? "on" : "off";
  }
  snprintf(scratch, cap, "%s%s%s", a->here ? "" : "not in this desktop · ",
           a->file, a->user && a->system ? " (yours over the system's)"
                    : a->user          ? " (yours)"
                                       : "");
  return scratch;
}

static unsigned char auto_fg(void *ctx, int row) {
  (void)ctx;
  return !g_auto[row].enabled || !g_auto[row].here ? g_sh.style.dim_fg : 0;
}

/* timedatectl's view */
static void time_read(void) {
  FILE *f = popen("timedatectl show 2>/dev/null", "r");
  char buf[2048];
  size_t len = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
  buf[len] = '\0';
  if (f) {
    pclose(f);
  }
  g_time_ok = ctui_wm_time_parse(buf, &g_time) == 0;
  g_time_table.count = g_time_ok ? 4 : 0;
}

static const char *time_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  static const char *const labels[] = {"Time zone", "Network time",
                                       "In sync", "Now"};
  if (col == 0) {
    return labels[row];
  }
  switch (row) {
  case 0:
    return g_time.zone;
  case 1:
    return !g_time.can_ntp ? "no NTP service" : g_time.ntp ? "on" : "off";
  case 2:
    return g_time.synced ? "yes" : "not (yet)";
  default: {
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(scratch, cap, "%A %d %B %Y, %H:%M (%Z)", &tm);
    return scratch;
  }
  }
}

static void time_run(const char *verb, const char *arg) {
  char *argv[] = {"timedatectl", (char *)verb, (char *)arg, NULL};
  int rc = ctui_wm_appshell_run_here(NULL, argv);
  time_read();
  status(rc != 0, rc == 0 ? "Done." : "timedatectl said no (see above, "
                                      "or no permission).");
}

static void time_zone_chosen(const char *zone) {
  time_run("set-timezone", zone);
}

static void time_zone_pick(void) {
  free(g_zone_names_all);
  g_zone_names_all = NULL;
  FILE *f = popen("timedatectl list-timezones 2>/dev/null", "r");
  CTUI_WM_BUF b = {0};
  char chunk[4096];
  size_t got;
  while (f && (got = fread(chunk, 1, sizeof chunk, f)) > 0) {
    ctui_wm_buf_add(&b, chunk, got);
  }
  if (f) {
    pclose(f);
  }
  g_zone_names_all = b.s;
  static CTUI_WM_XKB_ITEM *items;
  static int cap;
  int n = 0;
  for (char *p = g_zone_names_all; p && *p;) {
    char *e = strchr(p, '\n');
    if (e) {
      *e = '\0';
    }
    if (n == cap) {
      cap = cap ? cap * 2 : 512;
      CTUI_WM_XKB_ITEM *g = realloc(items, (size_t)cap * sizeof *items);
      if (!g) {
        break;
      }
      items = g;
    }
    items[n++] = (CTUI_WM_XKB_ITEM){.name = p, .desc = ""};
    p = e ? e + 1 : p + strlen(p);
  }
  if (!n) {
    status(1, "timedatectl lists no time zones.");
    return;
  }
  g_pick.items = items;
  g_pick.n = n;
  g_pick.check = CTUI_WM_CHECK_NONE;
  g_pick.chosen = time_zone_chosen;
  snprintf(g_pick.title, sizeof g_pick.title, " Time zones ");
  pick_show(g_time.zone);
}

static int system_key(CTUI_WM_SET_PAGE_KIND kind,
                      const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  int enter = kp->type == CTUI_KEY_ENTER || ch == ' ';
  if (kind == CTUI_WM_SET_DEFAULTS) {
    if (enter) {
      def_pick(g_def_table.selected);
      return 1;
    }
    return ctui_table_key(&g_def_table, kp) != CTUI_TABLE_NONE;
  }
  if (kind == CTUI_WM_SET_AUTOSTART) {
    if (enter && g_auto_count) {
      const CTUI_WM_AUTOSTART *a = &g_auto[g_auto_table.selected];
      if (ctui_wm_autostart_set(a, !a->enabled) != 0) {
        status(1, "Couldn't write the autostart entry.");
      } else {
        status(0, "%s: %s from the next login.", a->name,
               a->enabled ? "off" : "on");
      }
      auto_read();
      return 1;
    }
    return ctui_table_key(&g_auto_table, kp) != CTUI_TABLE_NONE;
  }
  if (!g_time_ok) {
    return 0;
  }
  if (enter && g_time_table.selected == 0) {
    time_zone_pick();
    return 1;
  }
  if (enter && g_time_table.selected == 1 && g_time.can_ntp) {
    time_run("set-ntp", g_time.ntp ? "false" : "true");
    return 1;
  }
  if (ch == 'g') {
    time_read();
    return 1;
  }
  return ctui_table_key(&g_time_table, kp) != CTUI_TABLE_NONE;
}

static CTUI_TABLE *system_table(CTUI_WM_SET_PAGE_KIND kind) {
  return kind == CTUI_WM_SET_DEFAULTS    ? &g_def_table
         : kind == CTUI_WM_SET_AUTOSTART ? &g_auto_table
         : kind == CTUI_WM_SET_TIME      ? &g_time_table
                                         : NULL;
}

/* the page's data, read when it's first shown and when entered */
static void system_read(CTUI_WM_SET_PAGE_KIND kind) {
  if (kind == CTUI_WM_SET_DEFAULTS) {
    apps_read();
  } else if (kind == CTUI_WM_SET_AUTOSTART) {
    auto_read();
  } else if (kind == CTUI_WM_SET_TIME) {
    time_read();
  }
}

/* appearance */

enum { LK_H1, LK_STYLE, LK_G1, LK_H2, LK_GTK, LK_ICONS, LK_CURSOR, LK_SIZE,
       LK_G2, LK_H3, LK_FONT, LK_MONO, LK_ROWS };
static const char *const STYLES[] = {"default", "dark", "light"};
static const char *const SCHEMES[] = {"default", "prefer-dark",
                                      "prefer-light"};
#define GSCHEMA "org.gnome.desktop.interface"

static struct {
  int read, have_gsettings;
  char **names[3]; /* gtk, icons, cursors: the installed */
  const char **opts[3];
  int opt_count[3];
  char cur[3][128]; /* what's set, installed or not */
  char font[128], mono[128];
  CTUI_ENTRY fe, me;
  CTUI_FORM_ROW rows[LK_ROWS];
  CTUI_FORM form;
} g_look;

/* the value gsettings has for key, plain, into out ("" without it) */
static void gget(const char *key, char *out, size_t cap) {
  out[0] = '\0';
  if (!g_look.have_gsettings) {
    return;
  }
  char cmd[256], line[256] = "";
  snprintf(cmd, sizeof cmd, "gsettings get " GSCHEMA " %s 2>/dev/null", key);
  FILE *f = popen(cmd, "r");
  if (f) {
    if (!fgets(line, sizeof line, f)) {
      line[0] = '\0';
    }
    pclose(f);
  }
  ctui_wm_look_unquote(line, out, cap);
}

/* gsettings set key to value (GVariant text): 0, or -1 */
static int gset(const char *key, const char *value) {
  if (!g_look.have_gsettings) {
    return -1;
  }
  pid_t pid = fork();
  if (pid == 0) {
    int fd = open("/dev/null", O_RDWR);
    if (fd >= 0) {
      dup2(fd, 0);
      dup2(fd, 1);
      dup2(fd, 2);
    }
    execlp("gsettings", "gsettings", "set", GSCHEMA, key, value,
           (char *)NULL);
    _exit(127);
  }
  int st = 0;
  if (pid < 0 || waitpid(pid, &st, 0) < 0) {
    return -1;
  }
  return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

/* GTK 3's settings.ini (and GTK 4's where it has one): key = value, NULL
 * removes it */
static void gtk_ini(const char *key, const char *value) {
  const char *x = getenv("XDG_CONFIG_HOME");
  char base[PATH_MAX];
  if (x && *x) {
    snprintf(base, sizeof base, "%s", x);
  } else {
    snprintf(base, sizeof base, "%s/.config",
             getenv("HOME") ? getenv("HOME") : ".");
  }
  for (int v = 3; v <= 4; v++) {
    char path[PATH_MAX + 32];
    snprintf(path, sizeof path, "%s/gtk-%d.0/settings.ini", base, v);
    if (v == 4 && access(path, F_OK) != 0) {
      continue; /* GTK 4 reads gsettings; its file only if there is one */
    }
    char *text = ctui_wm_ini_load(path);
    char *out = text ? ctui_wm_ini_set(text, "Settings", key, value) : NULL;
    if (out && strcmp(out, text) != 0) {
      ctui_wm_ini_save(path, out);
    }
    free(text);
    free(out);
  }
}

/* options: the installed themes, the one set added if it isn't */
static void look_opts(int k) {
  int n = 0;
  while (g_look.names[k][n]) {
    n++;
  }
  free(g_look.opts[k]);
  g_look.opts[k] = calloc((size_t)n + 2, sizeof *g_look.opts[k]);
  int m = 0, found = 0;
  for (int i = 0; i < n; i++) {
    g_look.opts[k][m++] = g_look.names[k][i];
    found |= strcmp(g_look.names[k][i], g_look.cur[k]) == 0;
  }
  if (!found && g_look.cur[k][0]) {
    g_look.opts[k][m++] = g_look.cur[k];
  }
  g_look.opt_count[k] = m;
}

static int opt_index(int k) {
  for (int i = 0; i < g_look.opt_count[k]; i++) {
    if (strcmp(g_look.opts[k][i], g_look.cur[k]) == 0) {
      return i;
    }
  }
  return 0;
}

static void look_read(void) {
  g_look.have_gsettings = in_path("gsettings");
  static const CTUI_WM_LOOK_KIND kinds[3] = {
      CTUI_WM_LOOK_GTK, CTUI_WM_LOOK_ICONS, CTUI_WM_LOOK_CURSORS};
  static const char *const keys[3] = {"gtk-theme", "icon-theme",
                                      "cursor-theme"};
  for (int k = 0; k < 3; k++) {
    ctui_wm_look_free(g_look.names[k]);
    g_look.names[k] = ctui_wm_look_themes(kinds[k]);
    gget(keys[k], g_look.cur[k], sizeof g_look.cur[k]);
    look_opts(k);
  }
  char scheme[64], size[16];
  gget("color-scheme", scheme, sizeof scheme);
  gget("cursor-size", size, sizeof size);
  gget("font-name", g_look.font, sizeof g_look.font);
  gget("monospace-font-name", g_look.mono, sizeof g_look.mono);
  g_look.fe = (CTUI_ENTRY){.buf = g_look.font, .cap = sizeof g_look.font,
                           .placeholder = "Cantarell 11",
                           .style = &g_sh.style};
  g_look.me = (CTUI_ENTRY){.buf = g_look.mono, .cap = sizeof g_look.mono,
                           .placeholder = "Monospace 10",
                           .style = &g_sh.style};
  ctui_entry_set(&g_look.fe, g_look.font);
  ctui_entry_set(&g_look.me, g_look.mono);
  CTUI_FORM_ROW *r = g_look.rows;
  r[LK_H1] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = "Colours"};
  r[LK_STYLE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE, .label = "Style",
                                .options = STYLES, .option_count = 3};
  for (int i = 0; i < 3; i++) {
    if (strcmp(scheme, SCHEMES[i]) == 0) {
      r[LK_STYLE].value = i;
    }
  }
  r[LK_G1] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  r[LK_H2] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = "Themes"};
  const char *labels[3] = {"Apps (GTK)", "Icons", "Cursor"};
  for (int k = 0; k < 3; k++) {
    r[LK_GTK + k] = (CTUI_FORM_ROW){
        .kind = CTUI_FORM_CHOICE, .label = labels[k],
        .options = g_look.opts[k], .option_count = g_look.opt_count[k],
        .value = opt_index(k), .disabled = g_look.opt_count[k] == 0};
  }
  int sz = atoi(size);
  r[LK_SIZE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                               .label = "Cursor size", .min = 16,
                               .max = 96, .step = 8,
                               .value = sz >= 16 && sz <= 96 ? sz : 24};
  r[LK_G2] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  r[LK_H3] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = "Fonts"};
  r[LK_FONT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "Text",
                               .entry = &g_look.fe};
  r[LK_MONO] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "Monospace",
                               .entry = &g_look.me};
  if (!g_look.read) {
    g_look.form = (CTUI_FORM){.rows = g_look.rows, .count = LK_ROWS,
                              .drag = -1, .style = &g_sh.style};
    ctui_form_focus(&g_look.form, LK_STYLE);
  }
  g_look.read = 1;
  r[LK_STYLE].hint = "the portal's colour scheme: most apps switch at once";
  r[LK_GTK].hint = "GTK 3 apps: from their next start";
  r[LK_CURSOR].hint = "river's pointer at once, apps from their next start";
  r[LK_FONT].hint = "Enter sets it: \"Family Size\"";
}

/* the config's "wm" "cursor" and "cursor_size": river's pointer */
static char g_wm_cursor[128];
static int g_wm_cursor_size;

static char *wm_cursor_write(const char *text, char *err, size_t cap) {
  const char *p1[] = {"wm", "cursor", NULL};
  const char *p2[] = {"wm", "cursor_size", NULL};
  CTUI_WM_JSON v = {.type = CTUI_WM_JSON_STRING, .string = g_wm_cursor};
  CTUI_WM_JSON n = {.type = CTUI_WM_JSON_NUMBER,
                    .number = g_wm_cursor_size};
  char *a = ctui_wm_jsonedit_set(text, p1, &v, err, cap);
  char *b = a ? ctui_wm_jsonedit_set(a, p2, &n, err, cap) : NULL;
  free(a);
  return b;
}

/* ~/.icons/default/index.theme: X11 apps' default cursor */
static void default_cursor(const char *theme) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/.icons/default/index.theme",
           getenv("HOME") ? getenv("HOME") : ".");
  char *text = ctui_wm_ini_load(path);
  char *out = text ? ctui_wm_ini_set(text, "Icon Theme", "Inherits", theme)
                   : NULL;
  if (out && strcmp(out, text) != 0) {
    ctui_wm_ini_save(path, out);
  }
  free(text);
  free(out);
}

static void look_changed(int row) {
  const CTUI_FORM_ROW *r = &g_look.rows[row];
  char q[300];
  int rc = 0;
  switch (row) {
  case LK_STYLE:
    ctui_wm_look_quote(SCHEMES[r->value], q, sizeof q);
    rc = gset("color-scheme", q);
    gtk_ini("gtk-application-prefer-dark-theme",
            r->value == 1 ? "true" : r->value == 2 ? "false" : NULL);
    break;
  case LK_GTK:
  case LK_ICONS:
  case LK_CURSOR: {
    static const char *const keys[3] = {"gtk-theme", "icon-theme",
                                        "cursor-theme"};
    int k = row - LK_GTK;
    const char *name = g_look.opts[k][r->value];
    ctui_wm_look_quote(name, q, sizeof q);
    rc = gset(keys[k], q);
    gtk_ini(ctui_wm_look_ini_key(keys[k]), name);
    snprintf(g_look.cur[k], sizeof g_look.cur[k], "%s", name);
    if (row == LK_CURSOR) {
      default_cursor(name);
    }
    break;
  }
  case LK_SIZE:
    snprintf(q, sizeof q, "%d", r->value);
    rc = gset("cursor-size", q);
    gtk_ini("gtk-cursor-theme-size", q);
    break;
  case LK_FONT:
  case LK_MONO:
    ctui_wm_look_quote(r->entry->buf, q, sizeof q);
    rc = gset(row == LK_FONT ? "font-name" : "monospace-font-name", q);
    if (row == LK_FONT) {
      gtk_ini("gtk-font-name", r->entry->buf);
    }
    break;
  default:
    return;
  }
  if (row == LK_CURSOR || row == LK_SIZE) {
    /* river's pointer: through the config, the WM reloads it */
    snprintf(g_wm_cursor, sizeof g_wm_cursor, "%s",
             g_look.opts[2] && g_look.opt_count[2]
                 ? g_look.opts[2][g_look.rows[LK_CURSOR].value]
                 : "default");
    g_wm_cursor_size = g_look.rows[LK_SIZE].value;
    list_commit(wm_cursor_write);
  } else {
    status(rc != 0, rc == 0 ? "Set."
                            : g_look.have_gsettings
                                ? "gsettings refused it."
                                : "No gsettings here: only GTK 3's "
                                  "settings.ini was written.");
  }
}

static int look_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'o' &&
      g_look.rows[g_look.form.focus].kind != CTUI_FORM_ENTRY) {
    const char *tools[] = {"nwg-look", "qt6ct", "qt5ct", NULL};
    for (int i = 0; tools[i]; i++) {
      if (in_path(tools[i]) && spawn_detached(tools[i]) == 0) {
        status(0, "%s opened.", tools[i]);
        return 1;
      }
    }
    status(1, "None of nwg-look, qt6ct is installed.");
    return 1;
  }
  int what = ctui_form_key(&g_look.form, kp);
  int row = g_look.form.focus;
  if ((what == CTUI_FORM_CHANGED &&
       g_look.rows[row].kind != CTUI_FORM_ENTRY) ||
      (what == CTUI_FORM_PRESSED && g_look.rows[row].kind == CTUI_FORM_ENTRY)) {
    look_changed(row);
  }
  return what != CTUI_FORM_NONE;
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
  CTUI_WM_JSON *doc = text ? ctui_wm_json_parse(text, NULL, 0) : NULL;
  ctui_wm_widgets_free(&g_widgets);
  int rc = doc ? ctui_wm_widgets_load(doc, &g_zat, &g_widgets) : -1;
  ctui_wm_json_free(doc);
  free(text);
  g_widgets_table.count = rc == 0 ? g_widgets.count : 0;
  ctui_table_select(&g_widgets_table, 0);
  return rc;
}

/* "DP-1 / widgets › row" for the level shown */
static void zone_crumb(char *out, size_t cap) {
  const CTUI_WM_ZONE_ITEM *z = &g_zones.items[g_zone_sel];
  size_t len = (size_t)snprintf(out, cap, "%s / %s", z->screen, z->zone);
  /* after "content": ("children", "[N]") pairs, one per level */
  for (int i = 6; i < g_zat.n && len < cap; i += 2) {
    len += (size_t)snprintf(out + len, cap - len, " › %s",
                            g_zat.el[i]);
  }
  if (len < cap) {
    snprintf(out + len, cap - len, ": %s%s", g_widgets.kind,
             g_widgets.container ? "" : " (the one widget)");
  }
}

static void zone_open(int i) {
  if (i < 0 || i >= g_zones.count) {
    return;
  }
  g_zone_sel = i;
  ctui_wm_zpath_content(&g_zat, g_zones.items[i].screen,
                        g_zones.items[i].zone);
  if (zone_show() != 0) {
    status(1, "That zone has no content to show.");
    return;
  }
  g_zback[0] = g_zones_table.selected;
  g_zlevel = 1;
}

static void zone_into(int i) {
  if (!g_widgets.container || !g_widgets.items[i].container ||
      g_zlevel >= CTUI_WM_ZPATH_MAX - 1) {
    status(0, "%s", g_widgets.container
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
static CTUI_WM_JSON g_zwidget; /* Z_INSERT's */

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
  list_commit(zone_write);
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
  dialog_open(title, zone_size_done, 0, "Save", "Cancel", DLG_END);
  g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf, .cap = 32,
                             .placeholder = "share", .style = &g_sh.style};
  ctui_entry_set(&g_dlg_entry, size);
  g_dlg.entry = &g_dlg_entry;
  g_dlg.width = 56;
}

/* adding: the kind picked, then (if it needs one) its value asked */
static CTUI_WM_XKB_ITEM g_kind_items[32];
static const CTUI_WM_WIDGET_KIND *g_add_kind;
static CTUI_WM_JSON g_add_vals[2];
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
  g_add_vals[0] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_STRING,
                                 .string = (char *)g_add_kind->name};
  g_zwidget = (CTUI_WM_JSON){.type = CTUI_WM_JSON_OBJECT, .count = 1,
                             .items = g_add_vals, .keys = g_add_keys};
  if (g_add_kind->needs) {
    g_add_keys[1] = (char *)g_add_kind->needs;
    g_add_vals[1] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_STRING,
                                   .string = (char *)value};
    g_zwidget.count = 2;
  }
  CTUI_WM_JSON kid[1], kids;
  char *kid_key[1] = {"widget"};
  CTUI_WM_JSON kid_name = {.type = CTUI_WM_JSON_STRING, .string = "clock"};
  if (strcmp(g_add_kind->name, "row") == 0 ||
      strcmp(g_add_kind->name, "column") == 0) {
    /* a container needs a widget in it: a clock to start from */
    kid[0] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_OBJECT, .count = 1,
                            .items = &kid_name, .keys = kid_key};
    kids = (CTUI_WM_JSON){.type = CTUI_WM_JSON_ARRAY, .count = 1,
                          .items = kid};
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
    status(1, "Not added: the %s needs its %s.", g_add_kind->name,
           g_add_kind->needs);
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
  dialog_open(title, zone_add_value_done, 0, "Add", "Cancel", DLG_END);
  g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf, .cap = sizeof g_dlg_buf,
                             .style = &g_sh.style};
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
    snprintf(g_pick.title, sizeof g_pick.title, " A widget to add after "
                                                "the selected one ");
  }
  pick_show("");
}

/* --- new zones and screens, deleting them --- */

static char *zone_new_write(const char *text, char *err, size_t cap) {
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, NULL, 0);
  char *out = ctui_wm_zone_new(text, doc, g_zone_new_screen, g_zone_new_name,
                               &g_zwidget, err, cap);
  ctui_wm_json_free(doc);
  return out;
}

static void zone_new_commit(void) {
  list_commit(zone_new_write);
  status(0, "%s / %s made, a box in the middle: l moves it (the layout "
            "editor).",
         g_zone_new_screen, g_zone_new_name);
}

static void zone_new_name_done(int pick) {
  if (pick != 0) {
    return;
  }
  char why[128];
  if (ctui_wm_zone_check_name(g_dlg_buf, why, sizeof why) != 0) {
    status(1, "Not made: %s.", why);
    return;
  }
  snprintf(g_zone_new_name, sizeof g_zone_new_name, "%.63s", g_dlg_buf);
  g_zone_new = 1;
  zone_add(); /* the widget next */
}

static void zone_new_ask(void) {
  const char *screen = g_zones.count
                           ? g_zones.items[g_zones_table.selected].screen
                           : "";
  if (!screen[0]) {
    status(1, "No screen yet: A adds one.");
    return;
  }
  snprintf(g_zone_new_screen, sizeof g_zone_new_screen, "%s", screen);
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "A new zone on %s: its name. Its widget comes next; it starts as "
           "a box in the middle of the screen, for the layout editor (l).",
           screen);
  dialog_open("A new zone", zone_new_name_done, 0, "Next", "Cancel", DLG_END);
  g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf, .cap = 60,
                             .placeholder = "its name", .style = &g_sh.style};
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
    list_commit(zone_delete_write);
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
  dialog_open(title, zone_delete_done, 1, "Delete", "Keep it", DLG_END);
}

static char g_screen_new[64];

static char *screen_new_write(const char *text, char *err, size_t cap) {
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, NULL, 0);
  char *out = ctui_wm_screen_new(text, doc, g_screen_new, err, cap);
  ctui_wm_json_free(doc);
  return out;
}

static void screen_new_done(int pick) {
  if (pick != 0) {
    return;
  }
  snprintf(g_screen_new, sizeof g_screen_new, "%.63s", g_dlg_buf);
  list_commit(screen_new_write);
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
  dialog_open("A new screen", screen_new_done, 0, "Add", "Cancel", DLG_END);
  g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf, .cap = 60,
                             .placeholder = "DP-2", .style = &g_sh.style};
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
    status(1, "Not added: a name, \"=\", then the value.");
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
    status(1, "Not added: %s needs a value.", g_wo.new_key);
    return;
  }
  list_commit(opts_add_write);
  opts_open(g_wo.i);
}

static void opts_save(void) {
  if (g_box.form.focus == g_wo.add_row) {
    g_box.open = 0;
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "name = value (JSON: 5, true, \"text\", [1, 2]; anything else "
             "is taken as text). The keys each widget knows: its section in "
             "the manual (ctui-wm docs widgets).");
    dialog_open("Add a setting", opts_add_done, 0, "Add", "Cancel", DLG_END);
    g_dlg_entry = (CTUI_ENTRY){.buf = g_dlg_buf, .cap = sizeof g_dlg_buf,
                               .placeholder = "format = \"%H:%M\"",
                               .style = &g_sh.style};
    ctui_entry_clear(&g_dlg_entry);
    g_dlg.entry = &g_dlg_entry;
    g_dlg.width = 70;
    return;
  }
  g_box.open = 0;
  list_commit(opts_write);
}

/* widget i of the list shown (the one widget when it isn't a list) */
static void opts_open(int i) {
  char err[256];
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  CTUI_WM_JSON *doc = text ? ctui_wm_json_parse(text, NULL, 0) : NULL;
  free(text);
  g_wo.at = g_zat;
  g_wo.container = g_widgets.container;
  g_wo.i = i;
  g_wo.n = doc ? ctui_wm_widget_opts(doc, &g_zat, g_wo.container, i, g_wo.opts,
                                     CTUI_WM_WIDGET_OPTS)
               : -1;
  ctui_wm_json_free(doc);
  if (g_wo.n < 0) {
    status(1, "No widget there to set up.");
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
  g_wo.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON,
                                   .label = "Add a setting..."};
  g_wo.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  g_wo.save_row = n;
  g_wo.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  g_wo.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON,
                                   .label = "Cancel"};
  snprintf(g_wo.title, sizeof g_wo.title, " The %s's settings (empty: "
                                          "removed) ",
           g_widgets.items[i].widget);
  box_open(g_wo.title, g_wo.rows, n, g_wo.save_row, opts_save, NULL);
}

/* the zone settings box: its rows are settings (settings.h) bound to the
 * zone's paths, written on Save */
enum { ZS_LAYER, ZS_RESERVE, ZS_WINDOWS, ZS_SHARED, ZS_GAP, ZS_N };
static const char *const LAYERS[] = {"background", "bottom", "top",
                                     "overlay", NULL};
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
  list_commit(zs_write);
}

static void zone_settings(int i) {
  if (i < 0 || i >= g_zones.count) {
    return;
  }
  const CTUI_WM_ZONE_ITEM *z = &g_zones.items[i];
  snprintf(g_zs.screen, sizeof g_zs.screen, "%s", z->screen);
  snprintf(g_zs.zone, sizeof g_zs.zone, "%s", z->zone);
#define ZP(...) {"screens", g_zs.screen, "zones", g_zs.zone, __VA_ARGS__}
  const CTUI_WM_SETTING defs[ZS_N] = {
      [ZS_LAYER] = {.kind = CTUI_WM_SET_WORD, .label = "Layer",
                    .path = ZP("layer", NULL), .words = LAYERS,
                    .dflt = "bottom"},
      [ZS_RESERVE] = {.kind = CTUI_WM_SET_BOOL,
                      .label = "Keep maximized windows off it",
                      .path = ZP("reserve", NULL), .dflt = "off"},
      [ZS_WINDOWS] = {.kind = CTUI_WM_SET_BOOL, .label = "New windows fill it",
                      .path = ZP("windows", NULL), .dflt = "off"},
      [ZS_SHARED] = {.kind = CTUI_WM_SET_BOOL, .label = "In the shared kitty",
                     .path = ZP("shared", NULL),
                     .dflt = "on (~4 MB instead of ~80)"},
      [ZS_GAP] = {.kind = CTUI_WM_SET_NUMBER, .label = "Gap between widgets",
                  .path = ZP("content", "gap", NULL), .min = 0, .max = 8,
                  .step = 1, .unset = 0, .unit = " cells", .zero = "none"},
  };
#undef ZP
  memcpy(g_zs.s, defs, sizeof defs);
  g_zs.use[ZS_LAYER] = g_zs.use[ZS_WINDOWS] = 1;
  g_zs.use[ZS_RESERVE] = z->edge;
  g_zs.use[ZS_SHARED] = !z->terminal;
  g_zs.use[ZS_GAP] = z->container;
  ctui_wm_settings_rows(g_zs.s, ZS_N, g_zs.srows, g_zs.entries, g_zs.texts);
  char err[256];
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  CTUI_WM_JSON *doc = text ? ctui_wm_json_parse(text, NULL, 0) : NULL;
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
  ctui_wm_json_free(doc);
  g_zs.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  g_zs.save = n;
  g_zs.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  g_zs.rows[n++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON,
                                   .label = "Cancel"};
  snprintf(g_zs.title, sizeof g_zs.title, " %s / %s ", z->screen, z->zone);
  box_open(g_zs.title, g_zs.rows, n, g_zs.save, zs_save, zs_hints);
}

static int zones_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  if (g_zlevel == 0) {
    int sel = g_zones_table.selected;
    if (g_zones.count && (kp->type == CTUI_KEY_ENTER ||
                          kp->type == CTUI_KEY_RIGHT)) {
      zone_open(sel);
    } else if (g_zones.count && ch == 'e') {
      zone_settings(sel);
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
                                                 "\"action\":\"edit\"}") ==
              0) {
        status(0, "The layout editor is on: drag the zones' edges, Enter "
                  "saves, Esc drops it.");
      } else {
        status(1, "The layout editor needs ctui-wm running.");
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
    zone_into(sel);
  } else if (ch == 'e' && g_zlevel == 1) {
    zone_settings(g_zone_sel);
  } else if (ch == 'o' && g_widgets.count) {
    opts_open(sel);
  } else if (!many && (ch == 'a' || ch == 'd' || ch == 's' || ch == '[' ||
                       ch == ']' || kp->type == CTUI_KEY_DELETE)) {
    status(0, "This zone holds one widget (%s); for more, its content has "
              "to be a row or a column (by hand, for now).",
           g_widgets.kind);
  } else if (ch == 'a') {
    zone_add();
  } else if (ch == 'd' || kp->type == CTUI_KEY_DELETE) {
    if (g_widgets.count <= 1) {
      status(1, "A row or column needs a widget in it.");
    } else {
      g_zi = sel;
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "The %s goes from the zone, with its settings and the "
               "comment lines above it.",
               g_widgets.items[sel].widget);
      dialog_open("Remove the widget?", zone_remove_done, 1, "Remove",
                  "Keep it", DLG_END);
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

/* --- layout and drawing --- */

static void side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 1;
  self->w = SIDEBAR;
  self->h = comp->rows - 2;
}

static void rule_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = SIDEBAR;
  self->y = 0;
  self->w = 1;
  self->h = comp->rows - 1;
}

static void page_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = SIDEBAR + 2;
  self->y = 0;
  self->w = comp->cols - SIDEBAR - 2;
  self->h = comp->rows - 1;
}

static void form_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = SIDEBAR + 2;
  self->y = HEADER;
  self->w = comp->cols - SIDEBAR - 3;
  self->h = comp->rows - 1 - HEADER;
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

static void full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

static void rule_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  for (int r = 0; r < self->h; r++) {
    ctui_widget_putc(self, comp, r, 0, 0x2502,
                     g_in_page ? g_sh.style.dim_fg : g_sh.style.title_fg,
                     g_sh.style.bg);
  }
}

static void page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  PAGE *p = cur_page();
  if (!p) {
    return;
  }
  ctui_widget_puts_cut(self, comp, 0, 0, p->def->title, self->w,
                       g_sh.style.title_fg, g_sh.style.bg);
  ctui_widget_puts_cut(self, comp, 1, 0, p->def->about, self->w,
                       g_sh.style.dim_fg, g_sh.style.bg);
  if (p->def->kind == CTUI_WM_SET_LOOK) {
    if (!g_look.read) {
      look_read();
    }
    g_form_w.widget_data = &g_look.form;
    ctui_widget_init(&g_form_w, comp);
    ctui_widget_dispatch_render(&g_form_w, comp);
    return;
  }
  CTUI_TABLE *st = system_table(p->def->kind);
  if (st) {
    static int shown[3];
    int k = p->def->kind == CTUI_WM_SET_DEFAULTS    ? 0
            : p->def->kind == CTUI_WM_SET_AUTOSTART ? 1
                                                    : 2;
    if (!shown[k]) {
      shown[k] = 1;
      system_read(p->def->kind);
    }
    if (p->def->kind == CTUI_WM_SET_TIME && !g_time_ok) {
      ctui_widget_puts_cut(self, comp, HEADER, 0,
                           "timedatectl didn't answer (no systemd here?).",
                           self->w, g_sh.style.dim_fg, g_sh.style.bg);
      return;
    }
    g_list_w.widget_data = st;
    ctui_widget_init(&g_list_w, comp);
    ctui_widget_dispatch_render(&g_list_w, comp);
    return;
  }
  int lk = live_of(p);
  if (lk >= 0) {
    live_start(lk);
    const CTUI_WM_LIVE *l = &g_lv[lk].live;
    const char *why = NULL;
    static char off[160];
    if (!ctui_wm_hubconn_connected(&g_lv[lk].conn)) {
      why = "ctui-wm isn't running here: this page shows its services. "
            "o: the full tool.";
    } else if (!l->got || !l->loaded) {
      snprintf(off, sizeof off,
               "Nothing yet: \"%s\" is off (Services), or still starting. "
               "o: the full tool.",
               ctui_wm_live_service(lk));
      why = off;
    } else if (lk == CTUI_WM_LIVE_MOUSE && l->count == 0) {
      why = "No Logitech mouse: \"mouse\" is off (Services), or it's been "
            "asleep since ctui-wm started (move it).";
    }
    if (why) {
      ctui_widget_puts_cut(self, comp, HEADER, 0, why, self->w,
                           g_sh.style.dim_fg, g_sh.style.bg);
      return;
    }
    g_list_w.widget_data = &g_lv[lk].table;
    ctui_widget_init(&g_list_w, comp);
    ctui_widget_dispatch_render(&g_list_w, comp);
    return;
  }
  if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
    if (!g_om && !g_om_err[0]) {
      disp_open(); /* first shown */
    }
    if (!g_om) {
      ctui_widget_puts_cut(self, comp, HEADER, 0, g_om_err, self->w,
                           g_sh.style.error_fg, g_sh.style.bg);
      return;
    }
    g_list_w.widget_data = &g_disp_table;
    ctui_widget_init(&g_list_w, comp);
    ctui_widget_dispatch_render(&g_list_w, comp);
    return;
  }
  if (p->def->kind == CTUI_WM_SET_ZONES) {
    g_list_w.widget_data = g_zlevel ? &g_widgets_table : &g_zones_table;
    if (g_zlevel) {
      char crumb[256];
      zone_crumb(crumb, sizeof crumb);
      ctui_widget_puts_cut(self, comp, 2, 0, crumb, self->w,
                           g_sh.style.title_fg, g_sh.style.bg);
    }
    ctui_widget_init(&g_list_w, comp);
    ctui_widget_dispatch_render(&g_list_w, comp);
    return;
  }
  if (p->def->kind != CTUI_WM_SET_ROWS) {
    g_list_w.widget_data = p->def->kind == CTUI_WM_SET_KEYS ? &g_keys_table
                                                           : &g_rules_table;
    ctui_widget_init(&g_list_w, comp);
    ctui_widget_dispatch_render(&g_list_w, comp);
    if (p->def->kind == CTUI_WM_SET_RULES && g_rules.count == 0) {
      ctui_widget_puts_cut(self, comp, HEADER + 2, 0,
                           "No rules: every window gets the defaults. a: a "
                           "new one.",
                           self->w, g_sh.style.dim_fg, g_sh.style.bg);
    }
    return;
  }
  g_form_w.widget_data = &p->form;
  ctui_widget_init(&g_form_w, comp);
  ctui_widget_dispatch_render(&g_form_w, comp);
}

static void status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const char *s = g_status;
  if (!*s) {
    PAGE *p = cur_page();
    s = !g_in_page ? "up/down: a page · enter: into it · q: quit"
        : g_box.open ? "tab, up/down: a field · left/right: a choice · esc: "
                      "cancel"
        : p && p->def->kind == CTUI_WM_SET_SOUND
            ? "enter: the default · ←/→: volume · m: mute · o: the mixer "
              "(wiremix, pavucontrol) · esc: back"
        : p && p->def->kind == CTUI_WM_SET_NETWORK
            ? "enter: connect/disconnect · s: scan · w: Wi-Fi on/off · f: "
              "forget · o: nmtui · esc: back"
        : p && p->def->kind == CTUI_WM_SET_LOOK
            ? "left/right: a choice (set at once) · enter in a font: set it "
              "· o: nwg-look / qt6ct · esc: back"
        : p && p->def->kind == CTUI_WM_SET_DEFAULTS
            ? "enter: pick the app · esc: back"
        : p && p->def->kind == CTUI_WM_SET_AUTOSTART
            ? "enter, space: on/off (from the next login) · esc: back"
        : p && p->def->kind == CTUI_WM_SET_TIME
            ? "enter: pick the time zone / network time on/off (asks for "
              "the password) · g: look again · esc: back"
        : p && p->def->kind == CTUI_WM_SET_POWER
            ? "enter: that profile / sleep blocked or not · ←/→: brightness "
              "· esc: back"
        : p && p->def->kind == CTUI_WM_SET_MOUSE
            ? "←/→: step it · enter: the next preset / rate / level, or "
              "ctui-wm's settings / the mouse's profile · esc: back"
        : p && p->def->kind == CTUI_WM_SET_BLUETOOTH
            ? "enter: connect/disconnect/pair · s: look for devices · p: "
              "on/off · r: remove · o: bluetui · esc: back"
        : p && p->def->kind == CTUI_WM_SET_DISPLAYS
            ? "enter: change (tried, then kept or not) · s: save as it is · "
              "d: out of the config · g: look again · esc: back"
        : p && p->def->kind == CTUI_WM_SET_ZONES && !g_zlevel
            ? "enter: its widgets · e: its settings · a/d: a new zone / "
              "delete it · A/D: a new screen / delete it · l: the layout "
              "editor · esc: back"
        : p && p->def->kind == CTUI_WM_SET_ZONES
            ? "a: add · d: remove · [ ]: move · s: size · o: its own "
              "settings · enter: into a row or column · e: the zone's "
              "settings · esc: up"
        : p && p->def->kind == CTUI_WM_SET_KEYS
            ? "enter: change · a: a new key · d: unbind · r: back to the "
              "default · esc: back"
        : p && p->def->kind == CTUI_WM_SET_RULES
            ? "enter: change · a: a new rule · d: delete · [ ]: move up/down "
              "(the first rule saying a thing wins) · esc: back"
        : p && layout_row(p) >= 0
            ? "changes are saved as you make them · enter on a keyboard "
              "row: a list to pick from · esc: back"
            : "changes are saved as you make them · esc: back";
  }
  ctui_widget_puts_cut(self, comp, 0, 1, s, self->w - 1,
                       g_status_err ? g_sh.style.error_fg : g_sh.style.dim_fg,
                       g_sh.style.bg);
}

/* --- input --- */

static void enter_page(void) {
  PAGE *p = cur_page();
  if (p) {
    g_in_page = 1;
    /* the file as it is now: edits by hand, the layout editor's saves */
    char err[256];
    char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
    if (text) {
      show_all(text, 1);
      free(text);
    }
    if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
      disp_open();
    }
    system_read(p->def->kind);
    if (p->def->kind == CTUI_WM_SET_ROWS) {
      ctui_form_focus(&p->form, p->form.focus);
    }
  }
}

static void form_result(PAGE *p, int what) {
  const CTUI_WM_SETTING *s = &p->def->settings[p->form.focus];
  if (what == CTUI_FORM_CHANGED) {
    if (!(s->kind == CTUI_WM_SET_SECTION && !p->rows[p->form.focus].value &&
          section_off_ask(p, p->form.focus))) {
      changed(p, p->form.focus);
    }
  } else if (what == CTUI_FORM_PRESSED && s->kind == CTUI_WM_SET_TEXT &&
             xkb_check(s->check)) {
    pick_open(p, p->form.focus);
  }
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (g_dlg.open) {
    dlg_result(ctui_dialog_key(&g_dlg, kp));
    return 1;
  }
  if (g_pick.open) {
    return pick_key(kp);
  }
  if (g_box.open) {
    return box_key(kp);
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }
  if (!g_in_page) {
    if ((kp->type == CTUI_KEY_CHAR && kp->ch == 'q') ||
        (kp->type == CTUI_KEY_ESC && ctui_wm_appshell_esc_quits(&g_sh))) {
      ctui_app_quit();
      return 0;
    }
    if (kp->type == CTUI_KEY_RIGHT || kp->type == CTUI_KEY_TAB) {
      enter_page();
      return 1;
    }
    int what = ctui_tabs_key(&g_side, kp);
    if (what == CTUI_TABS_ACTIVATE) {
      enter_page();
    }
    return what != CTUI_TABS_NONE;
  }
  PAGE *p = cur_page();
  if (p->def->kind == CTUI_WM_SET_ZONES && g_zlevel > 0) {
    g_status[0] = '\0';
    return zones_key(kp);
  }
  if (kp->type == CTUI_KEY_ESC) {
    g_in_page = 0;
    return 1;
  }
  if (p->def->kind == CTUI_WM_SET_KEYS) {
    g_status[0] = '\0';
    return keys_key(kp);
  }
  if (p->def->kind == CTUI_WM_SET_ZONES) {
    g_status[0] = '\0';
    return zones_key(kp);
  }
  if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
    g_status[0] = '\0';
    return disp_key(kp);
  }
  if (live_of(p) >= 0) {
    g_status[0] = '\0';
    return live_key(live_of(p), kp);
  }
  if (system_table(p->def->kind)) {
    g_status[0] = '\0';
    return system_key(p->def->kind, kp);
  }
  if (p->def->kind == CTUI_WM_SET_LOOK) {
    g_status[0] = '\0';
    return look_key(kp);
  }
  if (p->def->kind == CTUI_WM_SET_RULES) {
    g_status[0] = '\0';
    return rules_key(kp);
  }
  int what = ctui_form_key(&p->form, kp);
  form_result(p, what);
  return what != CTUI_FORM_NONE;
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (g_dlg.open) {
    dlg_result(ctui_dialog_mouse(&g_dlg, m));
    return 1;
  }
  if (g_pick.open) {
    return pick_mouse(m);
  }
  if (g_box.open) {
    return box_mouse(m);
  }
  if (m->col < SIDEBAR) {
    int what = ctui_tabs_mouse(&g_side, &g_side_w, m);
    if (m->action == CTUI_MOUSE_PRESS) {
      g_in_page = 0;
      return 1;
    }
    return what != CTUI_TABS_NONE;
  }
  PAGE *p = cur_page();
  if (!p) {
    return 0;
  }
  int was = g_in_page;
  if (m->action == CTUI_MOUSE_PRESS) {
    g_in_page = 1;
  }
  if (p->def->kind == CTUI_WM_SET_LOOK) {
    int what = ctui_form_mouse(&g_look.form, &g_form_w, m);
    if (what == CTUI_FORM_CHANGED &&
        g_look.rows[g_look.form.focus].kind != CTUI_FORM_ENTRY) {
      look_changed(g_look.form.focus);
    }
    return !was || what != CTUI_FORM_NONE;
  }
  if (system_table(p->def->kind)) {
    CTUI_TABLE *t = system_table(p->def->kind);
    int what = ctui_table_mouse(t, &g_list_w, m);
    if (what == CTUI_TABLE_ACTIVATE) {
      CTUI_KEYPRESS_EVENT_DATA enter = {.type = CTUI_KEY_ENTER};
      system_key(p->def->kind, &enter);
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (live_of(p) >= 0) {
    int k = live_of(p);
    int what = ctui_table_mouse(&g_lv[k].table, &g_list_w, m);
    live_fix(k, 1);
    if (what == CTUI_TABLE_ACTIVATE) {
      live_send(k, "enter");
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (p->def->kind == CTUI_WM_SET_DISPLAYS) {
    int what = g_om ? ctui_table_mouse(&g_disp_table, &g_list_w, m)
                    : CTUI_TABLE_NONE;
    if (what == CTUI_TABLE_ACTIVATE && g_disp_table.count > 0) {
      disp_edit(g_disp_table.selected);
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (p->def->kind == CTUI_WM_SET_ZONES) {
    CTUI_TABLE *t = g_zlevel ? &g_widgets_table : &g_zones_table;
    int what = ctui_table_mouse(t, &g_list_w, m);
    if (what == CTUI_TABLE_ACTIVATE && t->count > 0) {
      if (g_zlevel) {
        zone_into(t->selected);
      } else {
        zone_open(t->selected);
      }
    } else if (what == CTUI_TABLE_MENU && t->count > 0) {
      zone_settings(g_zlevel ? g_zone_sel : t->selected);
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  if (p->def->kind != CTUI_WM_SET_ROWS) {
    int keys = p->def->kind == CTUI_WM_SET_KEYS;
    CTUI_TABLE *t = keys ? &g_keys_table : &g_rules_table;
    int what = ctui_table_mouse(t, &g_list_w, m);
    if (what == CTUI_TABLE_ACTIVATE && t->count > 0) {
      if (keys) {
        const CTUI_WM_KEYS_ITEM *it = &g_keys.items[t->selected];
        key_action_ask(it->key, it->action, NULL);
      } else {
        rule_edit(t->selected);
      }
    }
    return !was || what != CTUI_TABLE_NONE;
  }
  int what = ctui_form_mouse(&p->form, &g_form_w, m);
  form_result(p, what);
  return !was || what != CTUI_FORM_NONE;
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
  g_keys_table = (CTUI_TABLE){.columns = KEY_COLUMNS, .column_count = 3,
                              .header = 1, .sort_col = -1, .cell = key_cell,
                              .row_fg = key_fg, .style = &g_sh.style};
  g_rules_table = (CTUI_TABLE){.columns = RULE_COLUMNS, .column_count = 2,
                               .header = 1, .sort_col = -1,
                               .cell = rule_cell, .style = &g_sh.style};
  g_def_table = (CTUI_TABLE){.columns = DEF_COLUMNS, .column_count = 3,
                             .header = 1, .sort_col = -1, .cell = def_cell,
                             .count = ctui_wm_default_kind_count,
                             .style = &g_sh.style};
  g_auto_table = (CTUI_TABLE){.columns = AUTO_COLUMNS, .column_count = 3,
                              .header = 1, .sort_col = -1,
                              .cell = auto_cell, .row_fg = auto_fg,
                              .style = &g_sh.style};
  g_time_table = (CTUI_TABLE){.columns = TIME_COLUMNS, .column_count = 2,
                              .sort_col = -1, .cell = time_cell,
                              .style = &g_sh.style};
  g_disp_table = (CTUI_TABLE){.columns = DISP_COLUMNS, .column_count = 5,
                              .header = 1, .sort_col = -1,
                              .cell = disp_cell, .style = &g_sh.style};
  g_zones_table = (CTUI_TABLE){.columns = ZONE_COLUMNS, .column_count = 3,
                               .header = 1, .sort_col = -1,
                               .cell = zone_cell, .style = &g_sh.style};
  g_widgets_table = (CTUI_TABLE){.columns = WIDGET_COLUMNS,
                                 .column_count = 3, .header = 1,
                                 .sort_col = -1, .cell = widget_cell,
                                 .row_fg = widget_fg, .style = &g_sh.style};
  show_all(text, 0);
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
                              side_layout);
  g_rule_w = ctui_widget_make(0, 0, 0, 0, NULL, rule_render, rule_layout);
  g_page_w = ctui_widget_make(0, 0, 0, 0, NULL, page_render, page_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, status_render,
                                status_layout);
  g_pick_w = ctui_widget_make(0, 0, 0, 0, NULL, pick_render, full_layout);
  g_form_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_form_render, form_layout);
  g_pick_table_w = ctui_widget_make(0, 0, 0, 0, &g_pick.table,
                                    ctui_table_render, pick_table_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, dlg_render, full_layout);
  g_list_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_table_render,
                              form_layout);
  g_box_w = ctui_widget_make(0, 0, 0, 0, NULL, box_render, full_layout);
  g_box_form_w = ctui_widget_make(0, 0, 0, 0, &g_box.form, ctui_form_render,
                                  box_form_layout);
  CTUI_WIDGET *widgets[] = {&g_side_w, &g_rule_w, &g_page_w, &g_status_w,
                            &g_box_w,  &g_pick_w, &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 7, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-settings: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_side_w);
  ctui_wm_appshell_title("Settings");
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_side_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_side_w, on_mouse);

  ctui_app_run(&g_app, screen, 0);

  if (g_save_timer) { /* a change still waiting: saved on the way out */
    ctui_timer_cancel(g_save_timer);
    g_save_timer = NULL;
    save_now();
  }
  pick_close();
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
  ctui_wm_keys_free(&g_keys);
  ctui_wm_rules_free(&g_rules);
  ctui_wm_zones_free(&g_zones);
  ctui_wm_widgets_free(&g_widgets);
  ctui_wm_outman_close(g_om);
  for (int k = 0; k < LIVE_N; k++) {
    ctui_wm_live_clear(&g_lv[k].live);
  }
  free(g_auto);
  free(g_zone_names_all);
  for (int k = 0; k < 3; k++) {
    ctui_wm_look_free(g_look.names[k]);
    free(g_look.opts[k]);
  }
  ctui_wm_apps_free(&g_apps);
  return unsaved ? 1 : 0;
}
