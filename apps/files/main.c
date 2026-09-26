/* ctui-files: a file manager in the terminal (phase 12, step 3a). A
 * places sidebar, the directory as a table, a preview of the selection,
 * a status line; opening through the app shell (app/appshell.h). See
 * docs/files.md. */
#define _GNU_SOURCE

#include "dir.h"
#include "places.h"
#include "preview.h"

#include "app/appshell.h"

#include "ctui.h"
#include "widgets/entry.h"
#include "widgets/table.h"
#include "widgets/tabs.h"
#include "widgets/textview.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

#define RELOAD_MS 150 /* a burst of changes, read once */

enum { FOCUS_TABLE, FOCUS_PREVIEW, FOCUS_PLACES, FOCUS_FILTER };

static CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app;
static CTUI_WM_FILES_DIR g_dir;
static CTUI_WM_FILES_PLACES g_places;
static CTUI_TABS_ITEM g_place_items[CTUI_WM_FILES_PLACES_MAX];
static CTUI_TABS g_side = {.items = g_place_items, .vertical = 1};
static const CTUI_TABLE_COLUMN g_columns[] = {
    {.title = "Name"},
    {.title = "Size", .width = 7, .align_right = 1},
    {.title = "Modified", .width = 12},
};
static CTUI_TABLE g_table = {.columns = g_columns,
                             .column_count = 3,
                             .header = 1,
                             .sort_col = 0};
static CTUI_TEXTVIEW g_text = {.wrap = 1};
static CTUI_WM_FILES_PREVIEW g_pv;
static char g_pv_name[256];
static CTUI_ENTRY g_filter = {.buf = g_dir.filter,
                              .cap = sizeof g_dir.filter,
                              .placeholder = "filter"};
static int g_focus = FOCUS_TABLE;
static char g_status[512];
static char g_home[PATH_MAX];
static int g_inotify = -1, g_wd = -1;
static CTUI_TIMER *g_reload;

/* geometry, from the terminal's size: the columns each pane starts at
 * and its width (0 = hidden) */
static int g_side_w, g_table_x, g_table_w, g_pv_x, g_pv_w;

static CTUI_WIDGET g_header_w, g_side_w_, g_table_w_, g_pv_w_, g_text_w,
    g_rules_w, g_status_w;

/* --- the directory --- */

static void status(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void status(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
}

static CTUI_WM_FILE *selected(void) {
  return g_dir.shown_count > 0 && g_table.selected < g_dir.shown_count
             ? ctui_wm_files_at(&g_dir, g_table.selected)
             : NULL;
}

static void preview_update(void) {
  CTUI_WM_FILE *f = selected();
  if (f && !strcmp(g_pv_name, f->name) && g_pv.info[0]) {
    return;
  }
  ctui_wm_files_preview_free(&g_pv);
  ctui_textview_free(&g_text);
  g_pv = (CTUI_WM_FILES_PREVIEW){0};
  g_pv_name[0] = '\0';
  if (!f || !g_pv_w) {
    return;
  }
  char path[PATH_MAX];
  if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0) {
    return;
  }
  snprintf(g_pv_name, sizeof g_pv_name, "%s", f->name);
  ctui_wm_files_preview(&g_pv, path, f, time(NULL));
  if (g_pv.body) {
    ctui_textview_set(&g_text, g_pv.body, g_pv.len);
  }
}

static void table_sync(void) {
  g_table.count = g_dir.shown_count;
  g_table.sort_col = g_dir.sort == CTUI_WM_FILES_BY_SIZE   ? 1
                     : g_dir.sort == CTUI_WM_FILES_BY_TIME ? 2
                                                           : 0;
  g_table.sort_desc = g_dir.desc;
  ctui_table_select(&g_table, g_table.selected);
}

/* the view again (filter, hidden, sort changed), the selection kept on
 * the same name where it's still shown */
static void review(void) {
  CTUI_WM_FILE *f = selected();
  char keep[256] = "";
  if (f) {
    snprintf(keep, sizeof keep, "%s", f->name);
  }
  ctui_wm_files_view(&g_dir);
  int at = keep[0] ? ctui_wm_files_find(&g_dir, keep) : -1;
  g_table.selected = at >= 0 ? at : 0;
  table_sync();
  g_pv_name[0] = '\0';
  preview_update();
}

/* the sidebar marks the place we're in, if it's one */
static void side_sync(void) {
  for (int i = 0; i < g_places.count; i++) {
    if (g_places.items[i].path[0] &&
        !strcmp(g_places.items[i].path, g_dir.path)) {
      g_side.selected = i;
      return;
    }
  }
}

static void watch_dir(void) {
  if (g_inotify < 0) {
    return;
  }
  if (g_wd >= 0) {
    inotify_rm_watch(g_inotify, g_wd);
  }
  g_wd = inotify_add_watch(g_inotify, g_dir.path,
                           IN_CREATE | IN_DELETE | IN_MOVED_FROM |
                               IN_MOVED_TO | IN_ATTRIB | IN_CLOSE_WRITE |
                               IN_DELETE_SELF | IN_MOVE_SELF);
}

/* reads path; the selection on select (a name) if given and there, else
 * the first row. 0, or -1 (the directory shown stays as it was) */
static int go(const char *path, const char *select) {
  CTUI_WM_FILES_DIR next = {.hidden = g_dir.hidden,
                            .sort = g_dir.sort,
                            .desc = g_dir.desc};
  if (ctui_wm_files_load(&next, path) != 0) {
    status("%s: %s", path, strerror(next.error));
    ctui_wm_files_free(&next);
    return -1;
  }
  int same = strcmp(next.path, g_dir.path) == 0;
  if (same) { /* a reload keeps the filter */
    memcpy(next.filter, g_dir.filter, sizeof next.filter);
    ctui_wm_files_view(&next);
  }
  ctui_wm_files_free(&g_dir);
  g_dir = next;
  int at = select ? ctui_wm_files_find(&g_dir, select) : -1;
  if (!same) {
    g_table.scroll = 0;
    g_status[0] = '\0';
  }
  g_table.selected = at >= 0 ? at : same ? g_table.selected : 0;
  table_sync();
  g_pv_name[0] = '\0';
  preview_update();
  if (!same) {
    watch_dir();
    side_sync();
  }
  return 0;
}

static void go_up(void) {
  if (!strcmp(g_dir.path, "/")) {
    return;
  }
  char parent[PATH_MAX], child[256];
  const char *slash = strrchr(g_dir.path, '/');
  snprintf(child, sizeof child, "%s", slash + 1);
  snprintf(parent, sizeof parent, "%.*s",
           (int)(slash == g_dir.path ? 1 : slash - g_dir.path), g_dir.path);
  g_dir.filter[0] = '\0';
  go(parent, child);
}

static int reload_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_reload);
  g_reload = NULL;
  CTUI_WM_FILE *f = selected();
  char keep[256] = "";
  if (f) {
    snprintf(keep, sizeof keep, "%s", f->name);
  }
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", g_dir.path);
  /* gone: the nearest directory above that's still there */
  while (go(path, keep[0] ? keep : NULL) != 0 && strcmp(path, "/")) {
    char *slash = strrchr(path, '/');
    slash[slash == path ? 1 : 0] = '\0';
    keep[0] = '\0';
  }
  return 1;
}

static int on_inotify(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
  while (read(g_inotify, buf, sizeof buf) > 0) {
  }
  if (!g_reload) {
    g_reload = ctui_timer_register(RELOAD_MS, self, reload_tick);
  }
  return 0;
}

/* --- opening --- */

static void open_selected(void) {
  CTUI_WM_FILE *f = selected();
  if (!f) {
    return;
  }
  char path[PATH_MAX];
  if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0) {
    return;
  }
  if (f->is_dir) {
    g_dir.filter[0] = '\0';
    go(path, NULL);
    return;
  }
  status("%s %s", ctui_wm_appshell_open(&g_sh, path) == 0 ? "opened"
                                                         : "can't open",
         f->name);
}

static void edit_selected(void) {
  CTUI_WM_FILE *f = selected();
  if (!f || f->is_dir) {
    return;
  }
  char path[PATH_MAX];
  if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0) {
    return;
  }
  const char *ed = getenv("VISUAL");
  if (!ed || !*ed) {
    ed = getenv("EDITOR");
  }
  char *const argv[] = {(char *)(ed && *ed ? ed : "vi"), path, NULL};
  int rc = ctui_wm_appshell_terminal(&g_sh, g_dir.path, argv);
  status("%s%s %s", rc == 0 ? "" : "can't run ", argv[0], f->name);
}

static void go_place(int i) {
  if (i >= 0 && i < g_places.count && g_places.items[i].path[0]) {
    g_dir.filter[0] = '\0';
    if (go(g_places.items[i].path, NULL) == 0) {
      g_focus = FOCUS_TABLE;
    }
  }
}

/* --- drawing --- */

static void layout_panes(int cols) {
  g_side_w = cols >= 50 ? (cols >= 100 ? 20 : 16) : 0;
  int rest = cols - (g_side_w ? g_side_w + 1 : 0);
  g_pv_w = cols >= 70 ? rest * (cols >= 100 ? 40 : 35) / 100 : 0;
  g_table_x = g_side_w ? g_side_w + 1 : 0;
  g_table_w = rest - (g_pv_w ? g_pv_w + 1 : 0);
  g_pv_x = g_table_x + g_table_w + 1;
}

/* first in the widgets: the panes' columns for the layouts after it */
static void header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  layout_panes(comp->cols);
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = 1;
}

static void side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 1;
  self->w = g_side_w;
  self->h = comp->rows - 2;
}

static void table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = g_table_x;
  self->y = 1;
  self->w = g_pv_w && g_table_w > 1 ? g_table_w - 1 : g_table_w;
  self->h = comp->rows - 2;
}

#define PV_INFO 4 /* rows above the body: name, two info lines, a blank */

static void pv_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = g_pv_x;
  self->y = 1;
  self->w = g_pv_w;
  self->h = comp->rows - 2;
}

/* a column's margin from the rule */
static void text_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = g_pv_x + 1;
  self->y = 1 + PV_INFO;
  self->w = g_pv_w > 1 ? g_pv_w - 1 : 0;
  self->h = comp->rows - 2 - PV_INFO;
  if (self->h < 0) {
    self->h = 0;
  }
}

static void full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

static void header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  char path[PATH_MAX + 2];
  size_t hl = strlen(g_home);
  if (hl > 1 && !strncmp(g_dir.path, g_home, hl) &&
      (g_dir.path[hl] == '/' || !g_dir.path[hl])) {
    snprintf(path, sizeof path, "~%s", g_dir.path + hl);
  } else {
    snprintf(path, sizeof path, "%s", g_dir.path);
  }
  int hidden = 0;
  for (int i = 0; i < g_dir.all_count; i++) {
    hidden += g_dir.all[i].name[0] == '.';
  }
  char right[128];
  if (g_dir.filter[0]) {
    snprintf(right, sizeof right, "%d match%s of %d", g_dir.shown_count,
             g_dir.shown_count == 1 ? "" : "es", g_dir.all_count);
  } else if (!g_dir.hidden && hidden) {
    snprintf(right, sizeof right, "%d item%s \xc2\xb7 %d hidden",
             g_dir.shown_count, g_dir.shown_count == 1 ? "" : "s", hidden);
  } else {
    snprintf(right, sizeof right, "%d item%s", g_dir.shown_count,
             g_dir.shown_count == 1 ? "" : "s");
  }
  int rw = ctui_utf8_width(right);
  int room = self->w - rw - 2;
  ctui_widget_puts_cut(self, comp, 0, 1, path, room > 1 ? room - 1 : 0,
                       st->title_fg, st->bg);
  if (room > 8) {
    ctui_widget_puts(self, comp, 0, self->w - rw - 1, right, st->dim_fg,
                     st->bg);
  }
}

static void rules_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  for (int r = 1; r < self->h - 1; r++) {
    if (g_side_w) {
      ctui_widget_putc(self, comp, r, g_side_w, 0x2502, st->dim_fg, st->bg);
    }
    if (g_pv_w) {
      ctui_widget_putc(self, comp, r, g_pv_x - 1, 0x2502, st->dim_fg,
                       st->bg);
    }
  }
}

static void side_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (self->w > 0) {
    ctui_tabs_render(self, comp);
  }
}

static void table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (g_dir.error) {
    ctui_widget_puts_cut(self, comp, 1, 1, strerror(g_dir.error), self->w - 1,
                         st->error_fg, st->bg);
    return;
  }
  ctui_table_render(self, comp);
  if (!g_dir.shown_count && self->h > 1) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         g_dir.filter[0] ? "nothing matches" : "empty",
                         self->w - 1, st->dim_fg, st->bg);
  }
}

static void pv_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (self->w <= 0 || !g_pv_name[0]) {
    return;
  }
  ctui_widget_puts_cut(self, comp, 0, 1, g_pv_name, self->w - 1,
                       st->title_fg, st->bg);
  const char *s = g_pv.info;
  for (int r = 1; r < PV_INFO - 1 && *s; r++) {
    size_t n = strcspn(s, "\n");
    char line[512];
    snprintf(line, sizeof line, "%.*s", (int)n, s);
    ctui_widget_puts_cut(self, comp, r, 1, line, self->w - 1, st->dim_fg,
                         st->bg);
    s += n + (s[n] == '\n');
  }
}

static void text_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (self->w > 0 && self->h > 0 && g_text.lines) {
    ctui_textview_render(self, comp);
  }
}

static void status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (g_focus == FOCUS_FILTER || g_dir.filter[0]) {
    ctui_widget_puts(self, comp, 0, 1, "/", st->title_fg, st->bg);
    ctui_entry_draw(self, comp, 0, 3, self->w / 2, &g_filter,
                    g_focus == FOCUS_FILTER);
    if (g_focus == FOCUS_FILTER) {
      const char *hint = "enter keep \xc2\xb7 esc clear";
      int hw = ctui_utf8_width(hint);
      if (self->w / 2 + 4 + hw < self->w) {
        ctui_widget_puts(self, comp, 0, self->w - hw - 1, hint, st->dim_fg,
                         st->bg);
      }
      return;
    }
  }
  const char *text =
      g_status[0] ? g_status
                  : "enter open \xc2\xb7 \xe2\x8c\xab up \xc2\xb7 / filter "
                    "\xc2\xb7 . hidden \xc2\xb7 s sort \xc2\xb7 e edit "
                    "\xc2\xb7 tab panes \xc2\xb7 q quit";
  int x = g_dir.filter[0] ? self->w / 2 + 5 : 1;
  ctui_widget_puts_cut(self, comp, 0, x, text, self->w - x - 1,
                       g_status[0] ? st->fg : st->dim_fg, st->bg);
}

/* --- the table's cells --- */

static const char *cell(void *ctx, int row, int col, char *scratch,
                        size_t cap) {
  (void)ctx;
  const CTUI_WM_FILE *f = ctui_wm_files_at(&g_dir, row);
  if (col == 0) {
    snprintf(scratch, cap, " %s%s", f->name, f->is_dir ? "/" : "");
  } else if (col == 1) {
    if (f->is_dir) {
      return "";
    }
    ctui_wm_files_size(f->size, scratch, cap);
  } else {
    ctui_wm_files_time(f->mtime, time(NULL), scratch, cap);
  }
  return scratch;
}

static unsigned char row_fg(void *ctx, int row) {
  (void)ctx;
  const CTUI_WM_FILE *f = ctui_wm_files_at(&g_dir, row);
  return f->broken   ? CTUI_COLOR_RED
         : f->is_dir ? CTUI_COLOR_BLUE
         : f->is_link ? CTUI_COLOR_CYAN
         : f->exec   ? CTUI_COLOR_GREEN
                     : 0;
}

/* --- input --- */

static int filter_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    ctui_entry_clear(&g_filter);
    g_focus = FOCUS_TABLE;
    review();
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER || kp->type == CTUI_KEY_DOWN ||
      kp->type == CTUI_KEY_UP) {
    g_focus = FOCUS_TABLE;
    if (kp->type != CTUI_KEY_ENTER) {
      ctui_table_key(&g_table, kp);
      preview_update();
    }
    return 1;
  }
  size_t len = strlen(g_dir.filter);
  if (!ctui_entry_key(&g_filter, kp)) {
    return 0;
  }
  if (strlen(g_dir.filter) != len) {
    ctui_wm_files_view(&g_dir);
    g_table.selected = 0;
    g_table.scroll = 0;
    table_sync();
    g_pv_name[0] = '\0';
    preview_update();
  }
  return 1;
}

static int table_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (kp->type == CTUI_KEY_RIGHT || ch == 'l') {
    open_selected();
    return 1;
  }
  if (kp->type == CTUI_KEY_LEFT || ch == 'h' || ch == 0x7f || ch == 0x08) {
    go_up();
    return 1;
  }
  switch (ch) {
  case '/':
    g_focus = FOCUS_FILTER;
    g_filter.cursor = strlen(g_dir.filter);
    return 1;
  case '.':
    g_dir.hidden = !g_dir.hidden;
    review();
    status(g_dir.hidden ? "showing hidden files" : "hiding hidden files");
    return 1;
  case 's': {
    static const char *const by[] = {"name", "size", "time"};
    g_dir.sort = (g_dir.sort + 1) % 3;
    g_dir.desc = 0;
    review();
    status("sorted by %s", by[g_dir.sort]);
    return 1;
  }
  case 'S':
    g_dir.desc = !g_dir.desc;
    review();
    return 1;
  case '~':
    g_dir.filter[0] = '\0';
    go(g_home, NULL);
    return 1;
  case 'e':
    edit_selected();
    return 1;
  case 0x12: /* ctrl+r */
    go(g_dir.path, NULL);
    status("reloaded");
    return 1;
  case 'j':
  case 'k': {
    CTUI_KEYPRESS_EVENT_DATA arrow = {.type = ch == 'j' ? CTUI_KEY_DOWN
                                                        : CTUI_KEY_UP};
    kp = &arrow;
    int what = ctui_table_key(&g_table, kp);
    preview_update();
    return what != CTUI_TABLE_NONE;
  }
  default:
    break;
  }
  int what = ctui_table_key(&g_table, kp);
  if (what == CTUI_TABLE_ACTIVATE) {
    open_selected();
  } else if (what == CTUI_TABLE_MOVED) {
    g_status[0] = '\0';
    preview_update();
  }
  return what != CTUI_TABLE_NONE;
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }
  if (g_focus == FOCUS_FILTER) {
    return filter_key(kp);
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    int order[] = {FOCUS_TABLE, FOCUS_PREVIEW, FOCUS_PLACES};
    int n = 0, at = 0;
    int shown[3];
    for (int i = 0; i < 3; i++) {
      if ((order[i] == FOCUS_PREVIEW && !g_pv_w) ||
          (order[i] == FOCUS_PLACES && !g_side_w)) {
        continue;
      }
      if (order[i] == g_focus) {
        at = n;
      }
      shown[n++] = order[i];
    }
    g_focus = shown[(at + (kp->type == CTUI_KEY_TAB ? 1 : n - 1)) % n];
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'q') {
    ctui_app_quit();
    return 0;
  }
  if (kp->type == CTUI_KEY_ESC) {
    if (g_dir.filter[0]) {
      ctui_entry_clear(&g_filter);
      review();
      return 1;
    }
    if (g_focus != FOCUS_TABLE) {
      g_focus = FOCUS_TABLE;
      return 1;
    }
    if (ctui_wm_appshell_esc_quits(&g_sh)) {
      ctui_app_quit();
    }
    return 0;
  }
  if (g_focus == FOCUS_PLACES) {
    int what = ctui_tabs_key(&g_side, kp);
    if (what == CTUI_TABS_ACTIVATE ||
        (kp->type == CTUI_KEY_RIGHT && g_side.selected >= 0)) {
      go_place(g_side.selected);
      return 1;
    }
    return what != CTUI_TABS_NONE;
  }
  if (g_focus == FOCUS_PREVIEW) {
    return ctui_textview_key(&g_text, kp);
  }
  return table_key(kp);
}

static int in(const CTUI_WIDGET *w, const CTUI_MOUSE_EVENT_DATA *m) {
  return w->w > 0 && ctui_widget_contains(w, m->row, m->col);
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int press = m->action == CTUI_MOUSE_PRESS;
  if (in(&g_side_w_, m)) {
    int row = g_side.scroll + m->row - g_side_w_.y;
    ctui_tabs_mouse(&g_side, &g_side_w_, m);
    if (press && m->button == 0 && row == g_side.selected) {
      go_place(row);
    }
    return 1;
  }
  if (in(&g_table_w_, m)) {
    if (press && g_focus != FOCUS_FILTER) {
      g_focus = FOCUS_TABLE;
    }
    int what = ctui_table_mouse(&g_table, &g_table_w_, m);
    if (what == CTUI_TABLE_SORT) {
      g_dir.sort = g_table.sort_col == 1   ? CTUI_WM_FILES_BY_SIZE
                   : g_table.sort_col == 2 ? CTUI_WM_FILES_BY_TIME
                                           : CTUI_WM_FILES_BY_NAME;
      g_dir.desc = g_table.sort_desc;
      review();
    } else if (what == CTUI_TABLE_ACTIVATE) {
      open_selected();
    } else if (what == CTUI_TABLE_MOVED || what == CTUI_TABLE_MENU) {
      preview_update();
    }
    return 1;
  }
  if (in(&g_pv_w_, m)) {
    if (press) {
      g_focus = FOCUS_PREVIEW;
    }
    ctui_textview_mouse(&g_text, &g_pv_w_, m); /* the wheel anywhere on it */
    return 1;
  }
  return 0;
}

/* --- setup --- */

static void places_load(void) {
  const char *cfg = getenv("XDG_CONFIG_HOME");
  char config[PATH_MAX + 16];
  snprintf(config, sizeof config, "%s", cfg && *cfg ? cfg : "");
  if (!config[0]) {
    snprintf(config, sizeof config, "%s/.config", g_home);
  }
  ctui_wm_files_places_load(&g_places, g_home, config, "/proc/self/mounts");
  for (int i = 0; i < g_places.count; i++) {
    g_place_items[i] = (CTUI_TABS_ITEM){.label = g_places.items[i].label,
                                        .heading = !g_places.items[i].path[0]};
  }
  g_side.count = g_places.count;
}

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-files [--popup] [--config=PATH] [DIRECTORY]\n"
             "A file manager: the directory (default: the current one) as a "
             "table,\na preview of the selection, places on the left. "
             "See docs/files.md.\n");
}

int main(int argc, char **argv) {
  if (ctui_wm_appshell_init(&g_sh, "files", &argc, argv) != 0) {
    return 2;
  }
  if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
    usage(stdout);
    return 0;
  }
  if (argc > 2 || (argc == 2 && argv[1][0] == '-' && strcmp(argv[1], "-"))) {
    usage(stderr);
    return 2;
  }
  const char *home = getenv("HOME");
  snprintf(g_home, sizeof g_home, "%s", home && *home ? home : "/");
  const char *start = argc == 2 ? argv[1] : ".";

  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-files: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);

  g_table.cell = cell;
  g_table.row_fg = row_fg;
  g_table.style = &g_sh.style;
  g_side.style = &g_sh.style;
  g_text.style = &g_sh.style;
  g_filter.style = &g_sh.style;
  places_load();

  g_header_w = ctui_widget_make(0, 0, 0, 0, NULL, header_render,
                                header_layout);
  g_side_w_ = ctui_widget_make(0, 0, 0, 0, &g_side, side_render, side_layout);
  g_table_w_ = ctui_widget_make(0, 0, 0, 0, &g_table, table_render,
                                table_layout);
  g_pv_w_ = ctui_widget_make(0, 0, 0, 0, NULL, pv_render, pv_layout);
  g_text_w = ctui_widget_make(0, 0, 0, 0, &g_text, text_render, text_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, status_render,
                                status_layout);
  g_rules_w = ctui_widget_make(0, 0, 0, 0, NULL, rules_render, full_layout);
  CTUI_WIDGET *widgets[] = {&g_header_w, &g_rules_w, &g_side_w_, &g_table_w_,
                            &g_pv_w_,    &g_text_w,  &g_status_w};
  if (ctui_app_init(&g_app, widgets, 7, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-files: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_header_w);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w, on_mouse);

  g_inotify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (g_inotify >= 0) {
    ctui_io_watch(g_inotify, CTUI_IO_READ, &g_header_w, on_inotify);
  }
  if (go(start, NULL) != 0 && go(g_home, NULL) != 0) {
    go("/", NULL);
  }

  ctui_app_run(&g_app, screen, 0);

  ctui_wm_files_preview_free(&g_pv);
  ctui_textview_free(&g_text);
  ctui_wm_files_free(&g_dir);
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  if (g_inotify >= 0) {
    close(g_inotify);
  }
  return 0;
}
