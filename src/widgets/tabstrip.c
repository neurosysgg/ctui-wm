/* sigaction/pipe2 are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "widgets/tabstrip.h"

#include "widgets/lookbits.h"

#include "base/config.h"
#include "base/hub.h"
#include "base/libc.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

/* the watcher fires in bursts (a tab closing is focus + close + tab bar
 * changes); one `ls` after the burst is enough */
#define CTUI_WM_TABSTRIP_DEBOUNCE_MS 25
#define CTUI_WM_TABSTRIP_TITLE_COLS 24
/* at most one refresh this often: a program retitling its window many
 * times a second costs one `ls` per interval, not one per title */
#define CTUI_WM_TABSTRIP_MIN_INTERVAL_MS 100
/* an Unsplit's new strip (CTUI_WM_STRIP_ADOPT): how long it waits for its
 * pane before starting a shell after all, and how often it looks */
#define CTUI_WM_TABSTRIP_ADOPT_MS 3000
#define CTUI_WM_TABSTRIP_ADOPT_POLL_MS 200
/* how long a repaired tab waits for its new strip to tag itself */
#define CTUI_WM_TABSTRIP_REPAIR_WAIT_MS 3000

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

CTUI_WM_TABSTRIP ctui_wm_tabstrip_make(void) {
  return (CTUI_WM_TABSTRIP){.rows = 1,
                            .fg = CTUI_COLOR_DEFAULT,
                            .bg = CTUI_COLOR_DEFAULT,
                            .active_fg = CTUI_COLOR_BLACK,
                            .active_bg = CTUI_COLOR_CYAN,
                            .idle_fg = CTUI_COLOR_BLACK,
                            .idle_bg = CTUI_COLOR_WHITE,
                            .pipe_rd = -1};
}

/* --- rendering --- */

/* n, lowered to at most max bytes of s without splitting a UTF-8
 * sequence: zero-width codepoints (combining marks, ZWJ, ...) cost no
 * columns, so a column prefix of a title any program can set (OSC 2)
 * isn't bounded in bytes */
static size_t clamp_bytes(const char *s, size_t n, size_t max) {
  if (n <= max) {
    return n;
  }
  n = max;
  while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) {
    n--;
  }
  return n;
}

/* title cut to CTUI_WM_TABSTRIP_TITLE_COLS columns (… where cut) */
static void short_title(const char *t, char *title, size_t cap) {
  size_t n = ctui_utf8_prefix(t, CTUI_WM_TABSTRIP_TITLE_COLS, NULL);
  if (t[n]) {
    n = ctui_utf8_prefix(t, CTUI_WM_TABSTRIP_TITLE_COLS - 1, NULL);
    n = clamp_bytes(t, n, cap - 4);
    memcpy(title, t, n);
    memcpy(title + n, "\xe2\x80\xa6", 4); /* … */
  } else {
    n = clamp_bytes(t, n, cap - 1);
    memcpy(title, t, n);
    title[n] = '\0';
  }
}

static int label_for(const CTUI_WM_MUX_TAB *t, int index, char *out,
                     size_t cap) {
  char title[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 1];
  short_title(t->title, title, sizeof title);
  snprintf(out, cap, " %d %s ", index + 1, title);
  return ctui_utf8_width(out);
}

/* what the strip shows, in order: tabs, group headers (" ▾ name " or,
 * folded, " ▸ name (n) "), a "┊" between a group's members and where it
 * ends, then the "+". A tab split into panes is shown the same way: a
 * header (" ▾ Halves ", folded " ▸ Halves (n) ") and an entry per pane
 * (" N title ", N its super+N), "┊" between them and after the last.
 * Folded, either keeps the tab (pane) you're in */
enum { ITEM_TAB, ITEM_GROUP, ITEM_END, ITEM_PLUS, ITEM_PANES, ITEM_PANE };

typedef struct {
  int kind;
  int tab;   /* ITEM_TAB, ITEM_PANES, ITEM_PANE: index in mux.tabs */
  int pane;  /* ITEM_PANE: index in the tab's windows */
  int group; /* ITEM_GROUP: the group's id */
  const CTUI_WM_MUX_GROUP *g;
  int count; /* ITEM_GROUP: tabs in it */
  int width;
} ITEM;

/* a group on the way down the tabs */
typedef struct {
  int id, folded;
  int shown;   /* its header is drawn (no folded group around it) */
  int visible; /* a tab inside it is drawn (only the active one, folded) */
} LEVEL;

static int group_label(const ITEM *it, char *out, size_t cap) {
  char name[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 1];
  const char *nm = it->g->name && *it->g->name ? it->g->name : "group";
  size_t n = ctui_utf8_prefix(nm, CTUI_WM_TABSTRIP_TITLE_COLS, NULL);
  n = clamp_bytes(nm, n, sizeof name - 1);
  memcpy(name, nm, n);
  name[n] = '\0';
  if (it->g->folded) {
    snprintf(out, cap, " \xe2\x96\xb8 %s (%d) ", name, it->count); /* ▸ */
  } else {
    snprintf(out, cap, " \xe2\x96\xbe %s ", name); /* ▾ */
  }
  return ctui_utf8_width(out);
}

/* a split tab's header, like a group's: the tab's number is on its
 * panes' super+N instead */
static int panes_label(const CTUI_WM_MUX_TAB *t, char *out, size_t cap) {
  char name[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 1];
  short_title(ctui_wm_mux_panes_label(t), name, sizeof name);
  if (t->panes_folded) {
    snprintf(out, cap, " \xe2\x96\xb8 %s (%d) ", name, t->panes); /* ▸ */
  } else {
    snprintf(out, cap, " \xe2\x96\xbe %s ", name); /* ▾ */
  }
  return ctui_utf8_width(out);
}

/* pane j's number in its tab (from 1, as ctui_wm_mux_pane() counts) */
static int pane_number(const CTUI_WM_MUX_TAB *t, int j) {
  int n = 0;
  for (int i = 0; i <= j && i < t->window_count; i++) {
    n += !t->windows[i].is_strip;
  }
  return n;
}

static int item_label(const CTUI_WM_TABSTRIP *ts, const ITEM *it, char *out,
                      size_t cap) {
  char title[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 1];
  switch (it->kind) {
  case ITEM_TAB:
    return label_for(&ts->mux.tabs[it->tab], it->tab, out, cap);
  case ITEM_PANES:
    return panes_label(&ts->mux.tabs[it->tab], out, cap);
  case ITEM_PANE:
    short_title(ts->mux.tabs[it->tab].windows[it->pane].title, title,
                sizeof title);
    snprintf(out, cap, " %d %s ", pane_number(&ts->mux.tabs[it->tab], it->pane),
             title);
    return ctui_utf8_width(out);
  case ITEM_GROUP:
    return group_label(it, out, cap);
  case ITEM_END:
    snprintf(out, cap, "\xe2\x94\x8a"); /* ┊ */
    return 1;
  default:
    snprintf(out, cap, " + ");
    return 3;
  }
}

static int run_length(const CTUI_WM_MUX *mux, int from, int level, int id) {
  int n = 0;
  while (from + n < mux->tab_count && mux->tabs[from + n].depth > level &&
         mux->tabs[from + n].groups[level].id == id) {
    n++;
  }
  return n;
}

/* the items for mux (malloc'd), their count in *count, the active tab's
 * index among them in *active */
static ITEM *build_items(const CTUI_WM_TABSTRIP *ts, int *count, int *active) {
  const CTUI_WM_MUX *mux = &ts->mux;
  int cap = 8, n = 0, depth = 0, level_cap = 8;
  ITEM *items = malloc((size_t)cap * sizeof *items);
  LEVEL *levels = malloc((size_t)level_cap * sizeof *levels);
  *active = 0;
#define PUSH_ITEM(...)                                                         \
  do {                                                                         \
    if (n == cap) {                                                            \
      cap *= 2;                                                                \
      items = realloc(items, (size_t)cap * sizeof *items);                     \
    }                                                                          \
    items[n++] = (ITEM){__VA_ARGS__};                                          \
  } while (0)
/* a "┊" between two members of a group or of a split tab: before a
 * member that doesn't come first (right after its header, or after the
 * mark that closed an inner group) */
#define PUSH_SEP()                                                             \
  do {                                                                         \
    if (n && items[n - 1].kind != ITEM_GROUP &&                                \
        items[n - 1].kind != ITEM_END &&                                       \
        !(items[n - 1].kind == ITEM_PANES &&                                   \
          !mux->tabs[items[n - 1].tab].panes_folded)) {                        \
      PUSH_ITEM(.kind = ITEM_END);                                             \
    }                                                                          \
  } while (0)
  for (int i = 0; i <= mux->tab_count; i++) {
    const CTUI_WM_MUX_TAB *t = i < mux->tab_count ? &mux->tabs[i] : NULL;
    int c = 0;
    while (t && c < depth && c < t->depth && levels[c].id == t->groups[c].id) {
      c++;
    }
    /* the groups we've left */
    while (depth > c) {
      LEVEL *l = &levels[--depth];
      if (l->shown && (!l->folded || l->visible)) {
        PUSH_ITEM(.kind = ITEM_END);
      }
    }
    if (!t) {
      break;
    }
    /* the groups we enter */
    for (int d = depth; d < t->depth; d++) {
      int hidden = 0;
      for (int a = 0; a < depth; a++) {
        hidden |= levels[a].folded;
      }
      if (depth == level_cap) {
        level_cap *= 2;
        levels = realloc(levels, (size_t)level_cap * sizeof *levels);
      }
      levels[depth++] = (LEVEL){.id = t->groups[d].id,
                                .folded = t->groups[d].folded,
                                .shown = !hidden};
      if (!hidden) {
        if (d > 0) {
          PUSH_SEP();
        }
        PUSH_ITEM(.kind = ITEM_GROUP, .group = t->groups[d].id,
                  .g = &t->groups[d],
                  .count = run_length(mux, i, d, t->groups[d].id));
      }
    }
    int folded = 0;
    for (int a = 0; a < depth; a++) {
      folded |= levels[a].folded;
    }
    if (!folded || t->is_active) {
      for (int a = 0; a < depth; a++) {
        levels[a].visible = 1;
      }
      if (depth > 0) {
        PUSH_SEP();
      }
      if (t->is_active) {
        *active = n;
      }
      if (t->panes < 2) {
        PUSH_ITEM(.kind = ITEM_TAB, .tab = i);
        continue;
      }
      PUSH_ITEM(.kind = ITEM_PANES, .tab = i);
      /* folded: the pane you're in stays, as a folded group's tab does */
      for (int j = 0; j < t->window_count; j++) {
        if (t->windows[j].is_strip ||
            (t->panes_folded &&
             !(t->is_active && t->windows[j].id == t->last))) {
          continue;
        }
        if (items[n - 1].kind != ITEM_PANES) { /* not the first */
          PUSH_SEP();
        }
        if (t->is_active && t->windows[j].id == t->last) {
          *active = n;
        }
        PUSH_ITEM(.kind = ITEM_PANE, .tab = i, .pane = j);
      }
      if (!t->panes_folded || t->is_active) {
        PUSH_ITEM(.kind = ITEM_END);
      }
    }
  }
  PUSH_ITEM(.kind = ITEM_PLUS);
#undef PUSH_SEP
#undef PUSH_ITEM
  free(levels);
  char label[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 32];
  for (int i = 0; i < n; i++) {
    items[i].width = item_label(ts, &items[i], label, sizeof label);
  }
  *count = n;
  return items;
}

/* it in the look at (row, col): a tab under its title (the one on screen
 * raised, its bottom open to the terminal; the others behind the sheet's
 * edge, dimmed), "+" a raised button, a header or a group's end in the
 * accent on the face; 0 when no control could be drawn (the text tier's
 * colours then) */
static int look_item(CTUI_WM_TABSTRIP *ts, CTUI_WIDGET *self,
                     CTUI_COMPOSITOR *comp, const CTUI_LOOK *l, const ITEM *it,
                     int on, int row, int col, const char *label) {
  int w = it->width < self->w - col ? it->width : self->w - col;
  const unsigned char *face = l->color[CTUI_LOOK_FACE];
  int role = CTUI_LOOK_ACCENT, ok = 1;
  if (it->kind == ITEM_TAB || it->kind == ITEM_PANE) {
    CTUI_LOOK_CONTROL c = {
        .kind = CTUI_LOOK_CTL_BOX,
        .box = on ? CTUI_LOOK_BOX_OUTSET : CTUI_LOOK_BOX_INSET,
        .sides = on ? 1 | 2 | 8 : 4, /* top, right, left; the bottom */
        .place = on ? CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_FLUSH_TOP |
                          CTUI_LOOK_BOX_FLUSH_X
                    : CTUI_LOOK_BOX_BOTTOM | CTUI_LOOK_BOX_FLUSH |
                          CTUI_LOOK_BOX_FLUSH_X,
        .span = w,
        .under = CTUI_LOOK_CTL_TINT | (uint32_t)face[0] << 16 |
                 (uint32_t)face[1] << 8 | face[2]};
    if (!on && ctui_wm_hover_on(&ts->hover, row, col, col + w)) {
      /* one behind the sheet under the pointer: its face lit, a third of
       * the way to the highlight */
      const unsigned char *hi = l->color[CTUI_LOOK_HIGHLIGHT];
      c.under = CTUI_LOOK_CTL_TINT;
      for (int k = 0; k < 3; k++) {
        c.under |= (uint32_t)(face[k] + (hi[k] - face[k]) / 3) << (16 - 8 * k);
      }
    }
    ok = ctui_drawn_under(&ts->under, self, row, col, &c, w);
    role = on ? CTUI_LOOK_TEXT : CTUI_LOOK_DISABLED;
  } else if (it->kind == ITEM_PLUS) {
    ok = ctui_wm_look_button(&ts->under, self, row, col, w,
                             ctui_wm_hover_on(&ts->hover, row, col, col + w)
                                 ? CTUI_LOOK_CTL_HOVER
                                 : 0);
    role = CTUI_LOOK_TEXT;
  }
  if (ok) {
    ctui_wm_look_puts_cut(self, comp, row, col, label, w, CTUI_COLOR_DEFAULT,
                          CTUI_COLOR_DEFAULT, l->color[role]);
  }
  return ok;
}

void ctui_wm_tabstrip_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_TABSTRIP *ts = self->widget_data;
  ts->hit_count = 0;
  if (!ts->in_kitty || !ts->mux.tab_count) {
    ctui_widget_puts(self, comp, 0, 0,
                     ts->in_kitty ? "tab strip: kitty is not answering"
                                  : "tab strip: not running in this "
                                    "zone's kitty panel",
                     CTUI_COLOR_RED, CTUI_COLOR_DEFAULT);
    return;
  }

  int n, active;
  ITEM *items = build_items(ts, &n, &active);
  /* where each item goes: one line scrolled so the active tab and the "+"
   * (the last item) stay in view, or with more lines, wrapped, starting
   * at the line that keeps the active tab in view */
  int rows[n], cols[n];
  memset(rows, 0, sizeof rows); /* gcc can't see active < n */
  int first = 0, span = 0, first_row = 0;
  if (self->h <= 1) {
    for (int i = 0; i <= active; i++) {
      span += items[i].width;
    }
    while (first < active && span > self->w - 3) {
      span -= items[first++].width;
    }
    for (int i = first, col = 0; i < n; i++) {
      rows[i] = 0;
      cols[i] = col;
      col += items[i].width;
    }
  } else {
    for (int i = 0, row = 0, col = 0; i < n; i++) {
      if (col > 0 && col + items[i].width > self->w) {
        row++;
        col = 0;
      }
      rows[i] = row;
      cols[i] = col;
      col += items[i].width;
    }
    if (rows[active] >= self->h) {
      first_row = rows[active] - self->h + 1;
    }
  }

  const CTUI_LOOK *l = ts->drawn && ctui_drawn_on() ? ctui_drawn_look() : NULL;
  if (l) {
    ctui_drawn_under_begin(&ts->under);
  }
  char label[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 32];
  for (int i = first; i < n; i++) {
    const ITEM *it = &items[i];
    int row = rows[i] - first_row;
    /* a tab may be cut at the edge, the "+" only shows whole */
    if (row < 0 || row >= self->h || cols[i] >= self->w ||
        (it->kind == ITEM_PLUS && cols[i] + it->width > self->w)) {
      continue;
    }
    item_label(ts, it, label, sizeof label);
    unsigned char fg = ts->fg, bg = ts->bg;
    const CTUI_WM_MUX_TAB *t =
        it->kind == ITEM_TAB || it->kind == ITEM_PANES || it->kind == ITEM_PANE
            ? &ts->mux.tabs[it->tab]
            : NULL;
    /* the tab on screen: its entry, its focused pane or its folded
     * header */
    int on = t && t->is_active &&
             (it->kind == ITEM_TAB ||
              (it->kind == ITEM_PANE && t->windows[it->pane].id == t->last));
    if (on) {
      /* the keyboard elsewhere (a window, a bar): current, not focused */
      fg = ts->mux.focused ? ts->active_fg : ts->idle_fg;
      bg = ts->mux.focused ? ts->active_bg : ts->idle_bg;
    } else if (it->kind == ITEM_GROUP || it->kind == ITEM_END ||
               it->kind == ITEM_PANES) {
      fg = ts->active_bg; /* groups in the accent colour */
    }
    if (!l || !look_item(ts, self, comp, l, it, on, row, cols[i], label)) {
      ctui_widget_puts(self, comp, row, cols[i], label, fg, bg);
    }
    if (it->kind != ITEM_END &&
        ts->hit_count < (int)(sizeof ts->hits / sizeof *ts->hits)) {
      ts->hits[ts->hit_count].row = row;
      ts->hits[ts->hit_count].col0 = cols[i];
      ts->hits[ts->hit_count].col1 = cols[i] + it->width;
      ts->hits[ts->hit_count].tab_id = t ? t->id : 0;
      ts->hits[ts->hit_count].group = it->kind == ITEM_GROUP ? it->group : 0;
      ts->hits[ts->hit_count].window =
          it->kind == ITEM_PANE && t ? t->windows[it->pane].id : 0;
      ts->hits[ts->hit_count].panes = it->kind == ITEM_PANES;
      ts->hit_count++;
    }
  }
  if (l) {
    ctui_drawn_under_end(&ts->under);
  } else if (ts->under.nput) {
    ctui_drawn_under_clear(&ts->under);
  }
  free(items);
}

/* --- keeping our tab in shape --- */

static int handle_debounced(CTUI_WIDGET *self, CTUI_EVENT *ev);

static int reload(CTUI_WM_TABSTRIP *ts) {
  ctui_wm_mux_free(&ts->mux);
  int rc = ctui_wm_mux_load(&ts->mux, &ts->kitty);
  /* the parsed `ls` was thousands of small allocations; hand the pages
   * back instead of every strip idling at the size of its biggest ls */
  ctui_wm_malloc_trim();
  return rc;
}

/* pins our window to ts->rows lines. kitty resizes splits by adjusting
 * their bias, so one increment can overshoot a line or two; a few
 * corrective rounds settle it */
static void fit_height(CTUI_WM_TABSTRIP *ts) {
  for (int round = 0; round < 4; round++) {
    CTUI_WM_MUX_WINDOW *w = ctui_wm_mux_window(&ts->mux, ts->kitty.self_id);
    if (!w || w->lines == ts->rows) {
      return;
    }
    ctui_logf(E_DBG, "[CTUI_WM:TABSTRIP] - fit: %d -> %d lines\n", w->lines,
              ts->rows);
    if (ctui_wm_kitty_resize(&ts->kitty, ts->kitty.self_id, "vertical",
                             ts->rows - w->lines) != 0 ||
        reload(ts) != 0) {
      return;
    }
  }
}

/* the visible strip tells the supervisor the tabs and whether the zone
 * has the keyboard (the window list, Alt+Tab), when that changed */
static void report(CTUI_WM_TABSTRIP *ts) {
  if (!ts->zone) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"tab\",\"action\":\"state\",\"zone\":");
  ctui_json_quote(&b, ts->zone);
  ctui_buf_printf(
      &b, ",\"focused\":%s,\"tabs\":", ts->mux.focused ? "true" : "false");
  ctui_wm_mux_summary(&ts->mux, &b);
  ctui_buf_add(&b, "}", 1);
  if (ts->reported && strcmp(ts->reported, b.s) == 0) {
    free(b.s);
    return;
  }
  if (ctui_wm_hub_tell(ctui_wm_hub_socket(), b.s) != 0) {
    free(b.s); /* no supervisor: the next refresh tries again */
    return;
  }
  free(ts->reported);
  ts->reported = b.s;
}

static int fill_tab(CTUI_WM_TABSTRIP *ts, int total_lines) {
  const char *cwd = getenv("CTUI_WM_SHELL_CWD");
  if (!cwd || !*cwd || ts->had_windows) {
    cwd = getenv("HOME");
  }
  const char *args[] = {ts->shell, NULL, NULL, NULL, NULL, NULL};
  /* the launcher's shift+Enter: the command first, in an interactive shell
   * (aliases work), then that shell stays, so the output does too */
  const char *cmd = ts->had_windows ? NULL : getenv("CTUI_WM_SHELL_CMD");
  CTUI_BUF line = {0};
  if (cmd && *cmd) {
    const char *sh = ts->shell ? ts->shell : getenv("SHELL");
    args[0] = sh && *sh ? sh : "/bin/sh";
    args[1] = "-ic";
    /* the command as an argument, not spliced into the script: eval'd, so
     * a trailing backslash or an open quote in it can't eat the exec (the
     * shell reports the error and stays) */
    const char *base = strrchr(args[0], '/');
    int fish = strcmp(base ? base + 1 : args[0], "fish") == 0;
    ctui_buf_printf(&line, "%s",
                    fish ? "eval $argv[2]; exec $argv[1]"
                         : "eval \"$1\"; exec \"$0\"");
    args[2] = line.s;
    args[3] = args[0];
    args[4] = cmd;
  }
  double bias = total_lines > ts->rows
                    ? 100.0 * (total_lines - ts->rows) / total_lines
                    : 90;
  /* the tab named too: kitty launches into the active tab otherwise
   * (dropping next_to), which is another new tab's when two are opened
   * back to back */
  CTUI_WM_LAUNCH spec = {.location = "hsplit",
                         .bias = bias,
                         .tab = ts->self_tab,
                         .next_to = ts->kitty.self_id,
                         .cwd = cwd,
                         .args = args[0] ? args : NULL};
  ctui_logf(E_INF, "[CTUI_WM:TABSTRIP] - tab %d is empty, starting a shell%s\n",
            ts->self_tab, line.s ? " with a command" : "");
  int rc = ctui_wm_kitty_launch(&ts->kitty, &spec) > 0 ? 0 : -1;
  free(line.s);
  return rc;
}

/* the repairer gives the visible tab a strip if it has none (but has a
 * real window); reloads if it did */
static void repair_tabs(CTUI_WM_TABSTRIP *ts) {
  if (ctui_wm_mux_repairer(&ts->mux) != ts->kitty.self_id) {
    return;
  }
  long now = now_ms();
  int added = 0;
  for (int i = 0; i < ts->mux.tab_count; i++) {
    const CTUI_WM_MUX_TAB *t = &ts->mux.tabs[i];
    /* only the visible tab: the new strip moves itself to the top with a
     * layout action, which acts on its tab's active window -- itself only
     * where the tab is the one shown. A hidden tab is repaired when it's
     * switched to (the watcher nudges us then) */
    if (t->strip || !t->last || !t->is_active) {
      continue;
    }
    int n = (int)(sizeof ts->repaired / sizeof *ts->repaired), slot = 0;
    int recent = 0;
    for (int r = 0; r < n; r++) {
      if (ts->repaired[r].tab_id == t->id &&
          now - ts->repaired[r].at_ms < CTUI_WM_TABSTRIP_REPAIR_WAIT_MS) {
        recent = 1;
      }
      if (ts->repaired[r].at_ms < ts->repaired[slot].at_ms) {
        slot = r;
      }
    }
    if (recent) {
      continue;
    }
    ctui_logf(E_INF, "[CTUI_WM:TABSTRIP] - tab %d has no strip, adding one\n",
              t->id);
    if (ctui_wm_mux_add_strip(&ts->kitty, &ts->mux, t->id, t->last) > 0) {
      ts->repaired[slot].tab_id = t->id;
      ts->repaired[slot].at_ms = now;
      added = 1;
    }
  }
  if (added) {
    reload(ts);
  }
}

int ctui_wm_tabstrip_refresh(CTUI_WIDGET *self) {
  CTUI_WM_TABSTRIP *ts = self->widget_data;
  if (!ts->in_kitty) {
    return 0;
  }
  ts->refreshed_ms = now_ms();
  if (reload(ts) != 0) {
    return 1;
  }
  CTUI_WM_MUX_TAB *tab = ctui_wm_mux_tab_of(&ts->mux, ts->kitty.self_id);
  CTUI_WM_MUX_WINDOW *me = ctui_wm_mux_window(&ts->mux, ts->kitty.self_id);
  if (!tab || !me) {
    ctui_logf(E_WRN, "[CTUI_WM:TABSTRIP] - window %d not in ls\n",
              ts->kitty.self_id);
    return 1;
  }
  ts->self_tab = tab->id;
  if (tab->strips > 1 && tab->strip != ts->kitty.self_id) {
    /* a second strip in this tab (the other is on top): ours goes, and
     * with the window this process ends */
    ctui_logf(E_INF,
              "[CTUI_WM:TABSTRIP] - tab %d has %d strips, closing "
              "window %d\n",
              tab->id, tab->strips, ts->kitty.self_id);
    ctui_wm_kitty_match(&ts->kitty, "close-window", "id", ts->kitty.self_id, 0);
    return 0;
  }

  if (!tab->last && !ts->had_windows && ts->adopt_until_ms &&
      now_ms() < ts->adopt_until_ms) {
    /* an Unsplit's tab: its pane is on the way, no shell of our own */
    if (!ts->debounce) {
      ts->debounce = ctui_timer_register(CTUI_WM_TABSTRIP_ADOPT_POLL_MS, self,
                                         handle_debounced);
    }
    return 1;
  }
  if (!tab->last) {
    if (ts->had_windows && ts->mux.tab_count > 1) {
      ctui_logf(E_INF, "[CTUI_WM:TABSTRIP] - tab %d emptied, closing it\n",
                tab->id);
      ctui_wm_kitty_match(&ts->kitty, "close-tab", "id", tab->id, 0);
      return 0;
    }
    if (fill_tab(ts, me->lines) != 0 || reload(ts) != 0) {
      return 1;
    }
    tab = ctui_wm_mux_tab_of(&ts->mux, ts->kitty.self_id);
    if (!tab) {
      return 1;
    }
  }
  ts->had_windows = 1;
  if (tab->panes < 2 &&
      (tab->panes_layout[0] || tab->panes_name[0] || tab->panes_folded)) {
    /* back to one pane: a later split starts with a plain header */
    ctui_wm_mux_set_panes(&ts->kitty, tab, "", 0, "");
  }
  fit_height(ts);
  repair_tabs(ts);

  /* the strip is for clicking, not typing: hand focus straight back */
  me = ctui_wm_mux_window(&ts->mux, ts->kitty.self_id);
  tab = ctui_wm_mux_tab_of(&ts->mux, ts->kitty.self_id);
  if (me && me->is_focused && tab && tab->last) {
    ctui_wm_kitty_match(&ts->kitty, "focus-window", "id", tab->last, 0);
  }
  if (tab && tab->is_active) {
    report(ts);
  }
  return 1;
}

/* --- events --- */

/* SIGUSR1 wakes the loop through this pipe (a global: the handler's) */
static int g_pipe_wr = -1;

static void on_sigusr1(int sig) {
  (void)sig;
  int saved = errno;
  if (write(g_pipe_wr, "x", 1) < 0) {
    /* pipe full: a refresh is already pending */
  }
  errno = saved;
}

static int handle_debounced(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_TABSTRIP *ts = self->widget_data;
  ctui_timer_cancel(ts->debounce);
  ts->debounce = NULL;
  return ctui_wm_tabstrip_refresh(self);
}

static int handle_nudge(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_TABSTRIP *ts = self->widget_data;
  char buf[64];
  while (read(ts->pipe_rd, buf, sizeof buf) > 0) {
  }
  if (!ts->debounce) {
    long wait =
        CTUI_WM_TABSTRIP_MIN_INTERVAL_MS - (now_ms() - ts->refreshed_ms);
    ts->debounce = ctui_timer_register(wait > CTUI_WM_TABSTRIP_DEBOUNCE_MS
                                           ? (int)wait
                                           : CTUI_WM_TABSTRIP_DEBOUNCE_MS,
                                       self, handle_debounced);
  }
  return 0;
}

static int handle_resize(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_TABSTRIP *ts = self->widget_data;
  /* someone dragged the strip (or kitty relaid out the tab): re-pin */
  if (ts->in_kitty && self->h != ts->rows && !ts->debounce) {
    ts->debounce = ctui_timer_register(CTUI_WM_TABSTRIP_DEBOUNCE_MS, self,
                                       handle_debounced);
  }
  return 0;
}

static int tab_index(const CTUI_WM_MUX *mux, int tab_id) {
  for (int i = 0; i < mux->tab_count; i++) {
    if (mux->tabs[i].id == tab_id) {
      return i;
    }
  }
  return -1;
}

/* a right click on tab_id (switched to first), on group's header or a
 * split tab's (panes): ask the supervisor for its menu (Arrange as, ...;
 * Fold, ...) under our row */
static void tab_menu(CTUI_WM_TABSTRIP *ts, CTUI_WIDGET *self, int tab_id,
                     int group, int panes, int row, int col) {
  if (tab_id) {
    ctui_wm_mux_focus_tab(&ts->kitty, &ts->mux, tab_id);
  }
  struct winsize ws = {0};
  if (!ts->zone || ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"tab\",\"action\":\"%s\",\"zone\":",
                  group   ? "group-menu"
                  : panes ? "split-menu"
                          : "menu");
  ctui_json_quote(&b, ts->zone);
  ctui_buf_printf(&b,
                  ",\"tab\":%d,\"group\":%d,\"col\":%d,\"row\":%d,"
                  "\"cols\":%d,\"rows\":%d,\"xpixel\":%d,\"ypixel\":%d}",
                  tab_id, group, self->x + col, self->y + row, ws.ws_col,
                  ws.ws_row, ws.ws_xpixel, ws.ws_ypixel);
  if (ctui_wm_hub_tell(ctui_wm_hub_socket(), b.s) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TABSTRIP] - no supervisor for the tab menu\n");
  }
  free(b.s);
}

/* the pointer moved, no button held: the hand over a tab, a pane, a
 * header, +, the one under it lit; 1 if that changed */
static int hover(CTUI_WM_TABSTRIP *ts, CTUI_WIDGET *self,
                 const CTUI_MOUSE_EVENT_DATA *m) {
  if (!ts->in_kitty || !ctui_widget_contains(self, m->row, m->col)) {
    return ctui_wm_hover_follow(&ts->hover, -1, -1, 0, NULL);
  }
  int row = m->row - self->y, col = m->col - self->x;
  unsigned long key = 0;
  for (int i = 0; i < ts->hit_count && !key; i++) {
    if (row == ts->hits[i].row && col >= ts->hits[i].col0 &&
        col < ts->hits[i].col1) {
      key = (unsigned long)i + 1;
    }
  }
  return ctui_wm_hover_follow(&ts->hover, row, col, key,
                              key ? "pointer" : NULL);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_TABSTRIP *ts = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (ctui_wm_hover_motion(m)) {
    return hover(ts, self, m);
  }
  if (!ts->in_kitty || !ts->mux.tab_count ||
      !ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  CTUI_WM_MUX_TAB *active = ctui_wm_mux_active_tab(&ts->mux);
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int i = active ? tab_index(&ts->mux, active->id) : 0;
    i += m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1;
    i = (i + ts->mux.tab_count) % ts->mux.tab_count;
    ctui_wm_mux_focus_tab(&ts->kitty, &ts->mux, ts->mux.tabs[i].id);
    return 0;
  }
  if (m->action != CTUI_MOUSE_PRESS) {
    return 0;
  }
  /* any row: a strip wraps its tabs onto as many as it has */
  int row = m->row - self->y, col = m->col - self->x;
  for (int i = 0; i < ts->hit_count; i++) {
    if (row != ts->hits[i].row || col < ts->hits[i].col0 ||
        col >= ts->hits[i].col1) {
      continue;
    }
    int id = ts->hits[i].tab_id, group = ts->hits[i].group;
    int window = ts->hits[i].window;
    int is_active = active && active->id == id;
    /* headers, a group's and a split tab's alike: left = go there, and
     * once there fold/unfold; middle = close all of it; right = its menu */
    if (ts->hits[i].panes && m->button == 0) {
      if (!is_active) {
        ctui_wm_mux_focus_tab(&ts->kitty, &ts->mux, id);
      } else if (ctui_wm_mux_set_panes(&ts->kitty, active, NULL, -1, NULL) ==
                 0) {
        /* an older kitty watcher doesn't nudge us for the var */
        return ctui_wm_tabstrip_refresh(self);
      }
    } else if (ts->hits[i].panes && m->button == 2) {
      tab_menu(ts, self, id, 0, 1, m->row - self->y, ts->hits[i].col0);
    } else if (window && m->button == 0) {
      ctui_wm_kitty_match(&ts->kitty, "focus-window", "id", window, 0);
    } else if (window && m->button == 1) {
      ctui_wm_kitty_match(&ts->kitty, "close-window", "id", window, 0);
    } else if (window && m->button == 2) {
      /* the menu's Arrange as starts from the pane clicked */
      ctui_wm_kitty_match(&ts->kitty, "focus-window", "id", window, 0);
      tab_menu(ts, self, id, 0, 0, m->row - self->y, ts->hits[i].col0);
    } else if (group) {
      int inside = 0;
      for (int d = 0; active && d < active->depth; d++) {
        inside |= active->groups[d].id == group;
      }
      const CTUI_WM_MUX_TAB *to = ctui_wm_mux_group_target(&ts->mux, group);
      if (m->button == 0 && !inside && to) {
        ctui_wm_mux_focus_tab(&ts->kitty, &ts->mux, to->id);
      } else if (m->button == 0) {
        ctui_wm_mux_fold(&ts->kitty, &ts->mux, group, -1);
      } else if (m->button == 1) {
        for (int t = 0; t < ts->mux.tab_count; t++) {
          const CTUI_WM_MUX_TAB *tt = &ts->mux.tabs[t];
          for (int d = 0; d < tt->depth; d++) {
            if (tt->groups[d].id == group) {
              ctui_wm_kitty_match(&ts->kitty, "close-tab", "id", tt->id, 0);
              break;
            }
          }
        }
      } else if (m->button == 2) {
        tab_menu(ts, self, 0, group, 0, m->row - self->y, ts->hits[i].col0);
      }
    } else if (id == 0) {
      if (m->button == 0) {
        ctui_wm_mux_new_tab(&ts->kitty, &ts->mux, NULL, NULL);
      }
    } else if (m->button == 1) {
      ctui_wm_kitty_match(&ts->kitty, "close-tab", "id", id, 0);
    } else if (m->button == 2) {
      tab_menu(ts, self, id, 0, 0, m->row - self->y, ts->hits[i].col0);
    } else if (m->button == 0) {
      ctui_wm_mux_focus_tab(&ts->kitty, &ts->mux, id);
    }
    return 0;
  }
  /* a click on empty strip: just don't keep the focus */
  if (active && active->last) {
    ctui_wm_kitty_match(&ts->kitty, "focus-window", "id", active->last, 0);
  }
  return 0;
}

void ctui_wm_tabstrip_setup(CTUI_WIDGET *self) {
  CTUI_WM_TABSTRIP *ts = self->widget_data;
  if (ctui_wm_kitty_from_env(&ts->kitty) != 0 || !ts->kitty.self_id ||
      (ts->socket && strcmp(ts->kitty.path, ts->socket) != 0)) {
    ctui_logf(E_WRN,
              "[CTUI_WM:TABSTRIP] - not in our zone's kitty (want %s), "
              "running as a dummy\n",
              ts->socket ? ts->socket : "?");
    return;
  }
  ts->in_kitty = 1;

  int fds[2];
  if (pipe2(fds, O_NONBLOCK | O_CLOEXEC) == 0) {
    ts->pipe_rd = fds[0];
    g_pipe_wr = fds[1];
    struct sigaction sa = {.sa_handler = on_sigusr1};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGUSR1, &sa, NULL);
    ctui_io_watch(ts->pipe_rd, CTUI_IO_READ, self, handle_nudge);
  }
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("terminal", CTUI_RESIZE_EVENT, self, handle_resize);

  /* launched strips come tagged; the panel's first window tags itself */
  ctui_wm_kitty_set_var(&ts->kitty, ts->kitty.self_id,
                        CTUI_WM_STRIP_VAR "=" CTUI_WM_STRIP_VALUE);
  /* a repair (ctui_wm_mux_add_strip()): we were split off a window
   * somewhere in the tab; go to the top, full width */
  const char *repair = getenv("CTUI_WM_STRIP_REPAIR");
  const CTUI_WM_MUX_TAB *tab =
      repair && *repair && reload(ts) == 0
          ? ctui_wm_mux_tab_of(&ts->mux, ts->kitty.self_id)
          : NULL;
  if (repair && *repair &&
      !(tab && tab->strip == ts->kitty.self_id && tab->strip_top)) {
    ctui_wm_kitty_action(&ts->kitty, ts->kitty.self_id,
                         "layout_action move_to_screen_edge top");
  }
  /* once: an in-place upgrade (SIGUSR2 -> exec) keeps the environment,
   * and moving again then rebuilds the tab's splits around us */
  unsetenv("CTUI_WM_STRIP_REPAIR");
  const char *adopt = getenv(CTUI_WM_STRIP_ADOPT);
  if (adopt && *adopt) {
    ts->adopt_until_ms = now_ms() + CTUI_WM_TABSTRIP_ADOPT_MS;
  }
  unsetenv(CTUI_WM_STRIP_ADOPT);
  ctui_wm_tabstrip_refresh(self);
}
