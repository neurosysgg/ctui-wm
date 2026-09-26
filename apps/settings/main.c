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
#include "config.h"
#include "hub.h"
#include "jsonedit.h"
#include "rules.h" /* the river plugin's: "wm" checked as it will be */
#include "settings.h"
#include "xkb.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/form.h"
#include "widgets/table.h"
#include "widgets/tabs.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define SIDEBAR 20
#define SAVE_MS 700
#define MAX_PAGES 16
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
    g_pick_w, g_pick_table_w, g_dlg_w;

/* the dialog: one question at a time; done(pick) gets the button picked,
 * -1 for Esc */
static CTUI_DIALOG g_dlg;
static char g_dlg_text[512];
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
  CTUI_WM_CONFIG *cfg =
      cur ? ctui_wm_config_parse(cur, g_sh.config, err, sizeof err) : NULL;
  if (!cur) {
    status(1, "Not saved: %s", err);
  } else if (!cfg) {
    /* the supervisor's own check: a config it would refuse isn't written */
    status(1, "Not saved, ctui-wm would refuse the config: %s", err);
  } else if (!wm_ok(cfg, err, sizeof err)) {
    status(1, "Not saved, the window manager would refuse \"wm\": %s", err);
    ctui_wm_config_free(cfg);
    cfg = NULL;
  } else if (strcmp(cur, text) != 0 &&
             ctui_wm_jsonedit_save(g_sh.config, cur, err, sizeof err) != 0) {
    status(1, "Not saved: %s", err);
    ctui_wm_config_free(cfg);
    cfg = NULL;
  }
  if (!cfg) {
    free(cur);
    free(text);
    return;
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
  for (int k = 0; k < g_page_count; k++) {
    for (int i = 0; i < MAX_ROWS; i++) {
      g_pages[k].dirty[i] &= !go[k][i];
    }
  }
  show_all(cur, 1); /* edits made by hand meanwhile show up too */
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
              NULL);
  return 1;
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
  /* the cursor on what's there now */
  const char *now = last_item(p->texts[row]);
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
  for (int r = 0; r < g_pick.h; r++) {
    for (int c = 0; c < g_pick.w; c++) {
      int top = r == 0, bot = r == g_pick.h - 1, lft = c == 0,
          rgt = c == g_pick.w - 1;
      uint32_t ch = top && lft   ? 0x256d /* ╭ */
                    : top && rgt ? 0x256e
                    : bot && lft ? 0x2570
                    : bot && rgt ? 0x256f
                    : top || bot ? 0x2500
                    : lft || rgt ? 0x2502
                                 : ' ';
      ctui_widget_putc(self, comp, g_pick.y + r, g_pick.x + c, ch,
                       st->title_fg, st->bg);
    }
  }
  char title[128];
  snprintf(title, sizeof title, " %s%s%s ",
           g_pick.check == CTUI_WM_CHECK_XKB_LAYOUT    ? "Layouts"
           : g_pick.check == CTUI_WM_CHECK_XKB_VARIANT ? "Variants of "
                                                       : "Options",
           g_pick.check == CTUI_WM_CHECK_XKB_VARIANT ? g_pick.layout : "",
           "");
  ctui_widget_puts_cut(self, comp, g_pick.y, g_pick.x + 2, title,
                       g_pick.w - 4, st->title_fg, st->bg);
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
  g_form_w.widget_data = &p->form;
  ctui_widget_init(&g_form_w, comp);
  ctui_widget_dispatch_render(&g_form_w, comp);
}

static void status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const char *s = g_status;
  if (!*s) {
    PAGE *p = cur_page();
    s = !g_in_page ? "up/down: a page · enter: into it · q: quit"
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
    ctui_form_focus(&p->form, p->form.focus);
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
  if (kp->type == CTUI_KEY_ESC) {
    g_in_page = 0;
    return 1;
  }
  PAGE *p = cur_page();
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
  CTUI_WIDGET *widgets[] = {&g_side_w, &g_rule_w,  &g_page_w,
                            &g_status_w, &g_pick_w, &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 6, rows, cols) != 0) {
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
  return unsaved ? 1 : 0;
}
