/* sigaction/pipe2 are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "widgets/tabstrip.h"

#include "widgets/lookbits.h"

#include "base/config.h"
#include "base/hub.h"
#include "base/libc.h"
#include "base/winsize.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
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

/* `len`, lowered to at most max bytes of `text` without splitting a UTF-8
 * sequence: zero-width codepoints (combining marks, ZWJ, ...) cost no
 * columns, so a column prefix of a title any program can set (OSC 2)
 * isn't bounded in bytes */
static size_t clamp_bytes(const char *text, size_t len, size_t max) {
  if (len <= max) {
    return len;
  }

  len = max;
  while (len > 0 && ((unsigned char)text[len] & 0xC0) == 0x80) {
    len--;
  }

  return len;
}

/* title cut to CTUI_WM_TABSTRIP_TITLE_COLS columns (… where cut) */
static void short_title(const char *text, char *title, size_t cap) {
  size_t cut = ctui_utf8_prefix(text, CTUI_WM_TABSTRIP_TITLE_COLS, NULL);
  if (text[cut]) {
    cut = ctui_utf8_prefix(text, CTUI_WM_TABSTRIP_TITLE_COLS - 1, NULL);
    cut = clamp_bytes(text, cut, cap - 4);
    memcpy(title, text, cut);
    memcpy(title + cut, "\xe2\x80\xa6", 4); /* … */
  }

  else {
    cut = clamp_bytes(text, cut, cap - 1);
    memcpy(title, text, cut);
    title[cut] = '\0';
  }
}

static int label_for(const CTUI_WM_MUX_TAB *tab, int index, char *out,
                     size_t cap) {
  char title[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 1];
  short_title(tab->title, title, sizeof title);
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

static int group_label(const ITEM *item, char *out, size_t cap) {
  char name[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 1];
  const char *name_at =
      item->g->name && *item->g->name ? item->g->name : "group";
  size_t cut = ctui_utf8_prefix(name_at, CTUI_WM_TABSTRIP_TITLE_COLS, NULL);

  cut = clamp_bytes(name_at, cut, sizeof name - 1);
  memcpy(name, name_at, cut);
  name[cut] = '\0';

  if (item->g->folded) {
    snprintf(out, cap, " \xe2\x96\xb8 %s (%d) ", name, item->count); /* ▸ */
  }

  else {
    snprintf(out, cap, " \xe2\x96\xbe %s ", name); /* ▾ */
  }

  return ctui_utf8_width(out);
}

/* a split tab's header, like a group's: the tab's number is on its
 * panes' super+N instead */
static int panes_label(const CTUI_WM_MUX_TAB *tab, char *out, size_t cap) {
  char name[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 1];
  short_title(ctui_wm_mux_panes_label(tab), name, sizeof name);

  if (tab->panes_folded) {
    snprintf(out, cap, " \xe2\x96\xb8 %s (%d) ", name, tab->panes); /* ▸ */
  }

  else {
    snprintf(out, cap, " \xe2\x96\xbe %s ", name); /* ▾ */
  }

  return ctui_utf8_width(out);
}

/* pane j's number in its tab (from 1, as ctui_wm_mux_pane() counts) */
static int pane_number(const CTUI_WM_MUX_TAB *tab, int j) {
  int count = 0;
  for (int i = 0; i <= j && i < tab->window_count; i++) {
    count += !tab->windows[i].is_strip;
  }

  return count;
}

static int item_label(const CTUI_WM_TABSTRIP *strip, const ITEM *item,
                      char *out, size_t cap) {
  char title[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 1];
  switch (item->kind) {
  case ITEM_TAB:
    return label_for(&strip->mux.tabs[item->tab], item->tab, out, cap);
  case ITEM_PANES:
    return panes_label(&strip->mux.tabs[item->tab], out, cap);
  case ITEM_PANE:
    short_title(strip->mux.tabs[item->tab].windows[item->pane].title, title,
                sizeof title);
    snprintf(out, cap, " %d %s ",
             pane_number(&strip->mux.tabs[item->tab], item->pane), title);
    return ctui_utf8_width(out);
  case ITEM_GROUP:
    return group_label(item, out, cap);
  case ITEM_END:
    snprintf(out, cap, "\xe2\x94\x8a"); /* ┊ */
    return 1;
  default:
    snprintf(out, cap, " + ");
    return 3;
  }
}

static int run_length(const CTUI_WM_MUX *mux, int from, int level, int id) {
  int count = 0;
  while (from + count < mux->tab_count &&
         mux->tabs[from + count].depth > level &&
         mux->tabs[from + count].groups[level].id == id) {
    count++;
  }

  return count;
}

/* the items for mux (malloc'd), their count in *count, the active tab's
 * index among them in *active */
static ITEM *build_items(const CTUI_WM_TABSTRIP *strip, int *count,
                         int *active) {
  const CTUI_WM_MUX *mux = &strip->mux;
  int cap = 8;
  int total = 0;
  int depth = 0;
  int level_cap = 8;
  ITEM *items = malloc((size_t)cap * sizeof *items);
  LEVEL *levels = malloc((size_t)level_cap * sizeof *levels);

  *active = 0;
#define PUSH_ITEM(...)                                                         \
  do {                                                                         \
    if (total == cap) {                                                        \
      cap *= 2;                                                                \
      items = realloc(items, (size_t)cap * sizeof *items);                     \
    }                                                                          \
    items[total++] = (ITEM){__VA_ARGS__};                                      \
  } while (0)
/* a "┊" between two members of a group or of a split tab: before a
 * member that doesn't come first (right after its header, or after the
 * mark that closed an inner group) */
#define PUSH_SEP()                                                             \
  do {                                                                         \
    if (total && items[total - 1].kind != ITEM_GROUP &&                        \
        items[total - 1].kind != ITEM_END &&                                   \
        !(items[total - 1].kind == ITEM_PANES &&                               \
          !mux->tabs[items[total - 1].tab].panes_folded)) {                    \
      PUSH_ITEM(.kind = ITEM_END);                                             \
    }                                                                          \
  } while (0)
  for (int i = 0; i <= mux->tab_count; i++) {
    const CTUI_WM_MUX_TAB *tab = i < mux->tab_count ? &mux->tabs[i] : NULL;
    int common = 0;

    while (tab && common < depth && common < tab->depth &&
           levels[common].id == tab->groups[common].id) {
      common++;
    }

    /* the groups we've left */
    while (depth > common) {
      LEVEL *level = &levels[--depth];
      if (level->shown && (!level->folded || level->visible)) {
        PUSH_ITEM(.kind = ITEM_END);
      }
    }

    if (!tab) {
      break;
    }

    /* the groups we enter */
    for (int level = depth; level < tab->depth; level++) {
      int hidden = 0;
      for (int active_at = 0; active_at < depth; active_at++) {
        hidden |= levels[active_at].folded;
      }

      if (depth == level_cap) {
        level_cap *= 2;
        levels = realloc(levels, (size_t)level_cap * sizeof *levels);
      }

      levels[depth++] = (LEVEL){.id = tab->groups[level].id,
                                .folded = tab->groups[level].folded,
                                .shown = !hidden};
      if (!hidden) {
        if (level > 0) {
          PUSH_SEP();
        }

        PUSH_ITEM(.kind = ITEM_GROUP, .group = tab->groups[level].id,
                  .g = &tab->groups[level],
                  .count = run_length(mux, i, level, tab->groups[level].id));
      }
    }

    int folded = 0;
    for (int active_at = 0; active_at < depth; active_at++) {
      folded |= levels[active_at].folded;
    }

    if (!folded || tab->is_active) {
      for (int active_at = 0; active_at < depth; active_at++) {
        levels[active_at].visible = 1;
      }

      if (depth > 0) {
        PUSH_SEP();
      }

      if (tab->is_active) {
        *active = total;
      }

      if (tab->panes < 2) {
        PUSH_ITEM(.kind = ITEM_TAB, .tab = i);
        continue;
      }

      PUSH_ITEM(.kind = ITEM_PANES, .tab = i);
      /* folded: the pane you're in stays, as a folded group's tab does */
      for (int j = 0; j < tab->window_count; j++) {
        if (tab->windows[j].is_strip ||
            (tab->panes_folded &&
             !(tab->is_active && tab->windows[j].id == tab->last))) {
          continue;
        }

        if (items[total - 1].kind != ITEM_PANES) {
          /* not the first */
          PUSH_SEP();
        }

        if (tab->is_active && tab->windows[j].id == tab->last) {
          *active = total;
        }

        PUSH_ITEM(.kind = ITEM_PANE, .tab = i, .pane = j);
      }

      if (!tab->panes_folded || tab->is_active) {
        PUSH_ITEM(.kind = ITEM_END);
      }
    }
  }

  PUSH_ITEM(.kind = ITEM_PLUS);
#undef PUSH_SEP
#undef PUSH_ITEM
  free(levels);
  char label[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 32];

  for (int i = 0; i < total; i++) {
    items[i].width = item_label(strip, &items[i], label, sizeof label);
  }

  *count = total;
  return items;
}

/* `item` in the look at (row, col): a tab under its title (the one on screen
 * raised, its bottom open to the terminal; the others behind the sheet's
 * edge, dimmed), "+" a raised button, a header or a group's end in the
 * accent on the face; 0 when no control could be drawn (the text tier's
 * colours then) */
static int look_item(CTUI_WM_TABSTRIP *strip, CTUI_WIDGET *self,
                     CTUI_COMPOSITOR *comp, const CTUI_LOOK *look,
                     const ITEM *item, int on, int row, int col,
                     const char *label) {
  int w = item->width < self->w - col ? item->width : self->w - col;
  const unsigned char *face = look->color[CTUI_LOOK_FACE];
  int role = CTUI_LOOK_ACCENT;
  int ok = 1;

  if (item->kind == ITEM_TAB || item->kind == ITEM_PANE) {
    CTUI_LOOK_CONTROL control = {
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
    if (!on && ctui_wm_hover_on(&strip->hover, row, col, col + w)) {
      /* one behind the sheet under the pointer: its face lit, a third of
       * the way to the highlight */
      const unsigned char *hi = look->color[CTUI_LOOK_HIGHLIGHT];
      control.under = CTUI_LOOK_CTL_TINT;

      for (int k = 0; k < 3; k++) {
        control.under |= (uint32_t)(face[k] + (hi[k] - face[k]) / 3)
                         << (16 - 8 * k);
      }
    }

    ok = ctui_drawn_under(&strip->under, self, row, col, &control, w);
    role = on ? CTUI_LOOK_TEXT : CTUI_LOOK_DISABLED;
  }

  else if (item->kind == ITEM_PLUS) {
    ok = ctui_wm_look_button(&strip->under, self, row, col, w,
                             ctui_wm_hover_on(&strip->hover, row, col, col + w)
                                 ? CTUI_LOOK_CTL_HOVER
                                 : 0);
    role = CTUI_LOOK_TEXT;
  }

  if (ok) {
    ctui_wm_look_puts_cut(self, comp, row, col, label, w, CTUI_COLOR_DEFAULT,
                          CTUI_COLOR_DEFAULT, look->color[role]);
  }

  return ok;
}

void ctui_wm_tabstrip_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_TABSTRIP *strip = self->widget_data;
  strip->hit_count = 0;

  if (!strip->in_kitty || !strip->mux.tab_count) {
    ctui_widget_puts(self, comp, 0, 0,
                     strip->in_kitty ? "tab strip: kitty is not answering"
                                     : "tab strip: not running in this "
                                       "zone's kitty panel",
                     CTUI_COLOR_RED, CTUI_COLOR_DEFAULT);
    return;
  }

  int count;
  int active;
  ITEM *items = build_items(strip, &count, &active);
  /* where each item goes: one line scrolled so the active tab and the "+"
   * (the last item) stay in view, or with more lines, wrapped, starting
   * at the line that keeps the active tab in view */
  int rows[count];
  int cols[count];
  memset(rows, 0, sizeof rows); /* gcc can't see active < `count` */
  int first = 0;
  int span = 0;
  int first_row = 0;

  if (self->h <= 1) {
    for (int i = 0; i <= active; i++) {
      span += items[i].width;
    }

    while (first < active && span > self->w - 3) {
      span -= items[first++].width;
    }

    for (int i = first, col = 0; i < count; i++) {
      rows[i] = 0;
      cols[i] = col;
      col += items[i].width;
    }
  }

  else {
    for (int i = 0, row = 0, col = 0; i < count; i++) {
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

  const CTUI_LOOK *look =
      strip->drawn && ctui_drawn_on() ? ctui_drawn_look() : NULL;
  if (look) {
    ctui_drawn_under_begin(&strip->under);
  }

  char label[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 32];
  for (int i = first; i < count; i++) {
    const ITEM *item = &items[i];
    int row = rows[i] - first_row;

    /* a tab may be cut at the edge, the "+" only shows whole */
    if (row < 0 || row >= self->h || cols[i] >= self->w ||
        (item->kind == ITEM_PLUS && cols[i] + item->width > self->w)) {
      continue;
    }

    item_label(strip, item, label, sizeof label);
    unsigned char fg = strip->fg;
    unsigned char bg = strip->bg;
    const CTUI_WM_MUX_TAB *tab = item->kind == ITEM_TAB ||
                                         item->kind == ITEM_PANES ||
                                         item->kind == ITEM_PANE
                                     ? &strip->mux.tabs[item->tab]
                                     : NULL;
    /* the tab on screen: its entry, its focused pane or its folded
     * header */
    int on =
        tab && tab->is_active &&
        (item->kind == ITEM_TAB ||
         (item->kind == ITEM_PANE && tab->windows[item->pane].id == tab->last));

    if (on) {
      /* the keyboard elsewhere (a window, a bar): current, not focused */
      fg = strip->mux.focused ? strip->active_fg : strip->idle_fg;
      bg = strip->mux.focused ? strip->active_bg : strip->idle_bg;
    }

    else if (item->kind == ITEM_GROUP || item->kind == ITEM_END ||
             item->kind == ITEM_PANES) {
      fg = strip->active_bg; /* groups in the accent colour */
    }

    if (!look ||
        !look_item(strip, self, comp, look, item, on, row, cols[i], label)) {
      ctui_widget_puts(self, comp, row, cols[i], label, fg, bg);
    }

    if (item->kind != ITEM_END &&
        strip->hit_count < (int)(sizeof strip->hits / sizeof *strip->hits)) {
      strip->hits[strip->hit_count].row = row;
      strip->hits[strip->hit_count].col0 = cols[i];
      strip->hits[strip->hit_count].col1 = cols[i] + item->width;
      strip->hits[strip->hit_count].tab_id = tab ? tab->id : 0;
      strip->hits[strip->hit_count].group =
          item->kind == ITEM_GROUP ? item->group : 0;
      strip->hits[strip->hit_count].window =
          item->kind == ITEM_PANE && tab ? tab->windows[item->pane].id : 0;
      strip->hits[strip->hit_count].panes = item->kind == ITEM_PANES;
      strip->hit_count++;
    }
  }

  if (look) {
    ctui_drawn_under_end(&strip->under);
  }

  else if (strip->under.nput) {
    ctui_drawn_under_clear(&strip->under);
  }

  free(items);
}

/* --- keeping our tab in shape --- */

static int handle_debounced(CTUI_WIDGET *self, CTUI_EVENT *event);

static int reload(CTUI_WM_TABSTRIP *strip) {
  ctui_wm_mux_free(&strip->mux);
  int rc = ctui_wm_mux_load(&strip->mux, &strip->kitty);

  /* the parsed `ls` was thousands of small allocations; hand the pages
   * back instead of every strip idling at the size of its biggest ls */
  ctui_wm_malloc_trim();
  return rc;
}

/* pins our window to strip->rows lines. kitty resizes splits by adjusting
 * their bias, so one increment can overshoot a line or two; a few
 * corrective rounds settle it */
static void fit_height(CTUI_WM_TABSTRIP *strip) {
  for (int round = 0; round < 4; round++) {
    CTUI_WM_MUX_WINDOW *window =
        ctui_wm_mux_window(&strip->mux, strip->kitty.self_id);
    if (!window || window->lines == strip->rows) {
      return;
    }

    ctui_logf(E_DBG, "[CTUI_WM:TABSTRIP] - fit: %d -> %d lines\n",
              window->lines, strip->rows);
    if (ctui_wm_kitty_resize(&strip->kitty, strip->kitty.self_id, "vertical",
                             strip->rows - window->lines) != 0 ||
        reload(strip) != 0) {
      return;
    }
  }
}

/* the visible strip tells the supervisor the tabs and whether the zone
 * has the keyboard (the window list, Alt+Tab), when that changed */
static void report(CTUI_WM_TABSTRIP *strip) {
  if (!strip->zone) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"tab\",\"action\":\"state\",\"zone\":");
  ctui_json_quote(&buf, strip->zone);
  ctui_buf_printf(
      &buf, ",\"focused\":%s,\"tabs\":", strip->mux.focused ? "true" : "false");
  ctui_wm_mux_summary(&strip->mux, &buf);
  ctui_buf_add(&buf, "}", 1);

  if (strip->reported && strcmp(strip->reported, buf.s) == 0) {
    free(buf.s);
    return;
  }

  if (ctui_wm_hub_tell(ctui_wm_hub_socket(), buf.s) != 0) {
    free(buf.s); /* no supervisor: the next refresh tries again */
    return;
  }

  free(strip->reported);
  strip->reported = buf.s;
}

static int fill_tab(CTUI_WM_TABSTRIP *strip, int total_lines) {
  const char *cwd = getenv("CTUI_WM_SHELL_CWD");
  if (!cwd || !*cwd || strip->had_windows) {
    cwd = getenv("HOME");
  }

  const char *args[] = {strip->shell, NULL, NULL, NULL, NULL, NULL};
  /* the launcher's shift+Enter: the command first, in an interactive shell
   * (aliases work), then that shell stays, so the output does too */
  const char *cmd = strip->had_windows ? NULL : getenv("CTUI_WM_SHELL_CMD");
  CTUI_BUF line = {0};

  if (cmd && *cmd) {
    const char *shell = strip->shell ? strip->shell : getenv("SHELL");
    args[0] = shell && *shell ? shell : "/bin/sh";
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

  double bias = total_lines > strip->rows
                    ? 100.0 * (total_lines - strip->rows) / total_lines
                    : 90;
  /* the tab named too: kitty launches into the active tab otherwise
   * (dropping next_to), which is another new tab's when two are opened
   * back to back */
  CTUI_WM_LAUNCH spec = {.location = "hsplit",
                         .bias = bias,
                         .tab = strip->self_tab,
                         .next_to = strip->kitty.self_id,
                         .cwd = cwd,
                         .args = args[0] ? args : NULL};
  ctui_logf(E_INF, "[CTUI_WM:TABSTRIP] - tab %d is empty, starting a shell%s\n",
            strip->self_tab, line.s ? " with a command" : "");
  int rc = ctui_wm_kitty_launch(&strip->kitty, &spec) > 0 ? 0 : -1;

  free(line.s);
  return rc;
}

/* the repairer gives the visible tab a strip if it has none (but has a
 * real window); reloads if it did */
static void repair_tabs(CTUI_WM_TABSTRIP *strip) {
  if (ctui_wm_mux_repairer(&strip->mux) != strip->kitty.self_id) {
    return;
  }

  long now = now_ms();
  int added = 0;

  for (int i = 0; i < strip->mux.tab_count; i++) {
    const CTUI_WM_MUX_TAB *tab = &strip->mux.tabs[i];
    /* only the visible tab: the new strip moves itself to the top with a
     * layout action, which acts on its tab's active window -- itself only
     * where the tab is the one shown. A hidden tab is repaired when it's
     * switched to (the watcher nudges us then) */
    if (tab->strip || !tab->last || !tab->is_active) {
      continue;
    }

    int count = (int)(sizeof strip->repaired / sizeof *strip->repaired);
    int slot = 0;
    int recent = 0;

    for (int r = 0; r < count; r++) {
      if (strip->repaired[r].tab_id == tab->id &&
          now - strip->repaired[r].at_ms < CTUI_WM_TABSTRIP_REPAIR_WAIT_MS) {
        recent = 1;
      }

      if (strip->repaired[r].at_ms < strip->repaired[slot].at_ms) {
        slot = r;
      }
    }

    if (recent) {
      continue;
    }

    ctui_logf(E_INF, "[CTUI_WM:TABSTRIP] - tab %d has no strip, adding one\n",
              tab->id);
    if (ctui_wm_mux_add_strip(&strip->kitty, &strip->mux, tab->id, tab->last) >
        0) {
      strip->repaired[slot].tab_id = tab->id;
      strip->repaired[slot].at_ms = now;
      added = 1;
    }
  }

  if (added) {
    reload(strip);
  }
}

int ctui_wm_tabstrip_refresh(CTUI_WIDGET *self) {
  CTUI_WM_TABSTRIP *strip = self->widget_data;
  if (!strip->in_kitty) {
    return 0;
  }

  strip->refreshed_ms = now_ms();
  if (reload(strip) != 0) {
    return 1;
  }

  CTUI_WM_MUX_TAB *tab = ctui_wm_mux_tab_of(&strip->mux, strip->kitty.self_id);
  CTUI_WM_MUX_WINDOW *own_window =
      ctui_wm_mux_window(&strip->mux, strip->kitty.self_id);

  if (!tab || !own_window) {
    ctui_logf(E_WRN, "[CTUI_WM:TABSTRIP] - window %d not in ls\n",
              strip->kitty.self_id);
    return 1;
  }

  strip->self_tab = tab->id;
  if (tab->strips > 1 && tab->strip != strip->kitty.self_id) {
    /* a second strip in this tab (the other is on top): ours goes, and
     * with the window this process ends */
    ctui_logf(E_INF,
              "[CTUI_WM:TABSTRIP] - tab %d has %d strips, closing "
              "window %d\n",
              tab->id, tab->strips, strip->kitty.self_id);
    ctui_wm_kitty_match(&strip->kitty, "close-window", "id",
                        strip->kitty.self_id, 0);
    return 0;
  }

  if (!tab->last && !strip->had_windows && strip->adopt_until_ms &&
      now_ms() < strip->adopt_until_ms) {
    /* an Unsplit's tab: its pane is on the way, no shell of our own */
    if (!strip->debounce) {
      strip->debounce = ctui_timer_register(CTUI_WM_TABSTRIP_ADOPT_POLL_MS,
                                            self, handle_debounced);
    }

    return 1;
  }

  if (!tab->last) {
    if (strip->had_windows && strip->mux.tab_count > 1) {
      ctui_logf(E_INF, "[CTUI_WM:TABSTRIP] - tab %d emptied, closing it\n",
                tab->id);
      ctui_wm_kitty_match(&strip->kitty, "close-tab", "id", tab->id, 0);
      return 0;
    }

    if (fill_tab(strip, own_window->lines) != 0 || reload(strip) != 0) {
      return 1;
    }

    tab = ctui_wm_mux_tab_of(&strip->mux, strip->kitty.self_id);
    if (!tab) {
      return 1;
    }
  }

  strip->had_windows = 1;
  if (tab->panes < 2 &&
      (tab->panes_layout[0] || tab->panes_name[0] || tab->panes_folded)) {
    /* back to one pane: a later split starts with a plain header */
    ctui_wm_mux_set_panes(&strip->kitty, tab, "", 0, "");
  }

  fit_height(strip);
  repair_tabs(strip);

  /* the strip is for clicking, not typing: hand focus straight back */
  own_window = ctui_wm_mux_window(&strip->mux, strip->kitty.self_id);
  tab = ctui_wm_mux_tab_of(&strip->mux, strip->kitty.self_id);

  if (own_window && own_window->is_focused && tab && tab->last) {
    ctui_wm_kitty_match(&strip->kitty, "focus-window", "id", tab->last, 0);
  }

  if (tab && tab->is_active) {
    report(strip);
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

static int handle_debounced(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_TABSTRIP *strip = self->widget_data;

  ctui_timer_cancel(strip->debounce);
  strip->debounce = NULL;
  return ctui_wm_tabstrip_refresh(self);
}

static int handle_nudge(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_TABSTRIP *strip = self->widget_data;
  char buf[64];

  while (read(strip->pipe_rd, buf, sizeof buf) > 0) {
  }

  if (!strip->debounce) {
    long wait =
        CTUI_WM_TABSTRIP_MIN_INTERVAL_MS - (now_ms() - strip->refreshed_ms);
    strip->debounce = ctui_timer_register(wait > CTUI_WM_TABSTRIP_DEBOUNCE_MS
                                              ? (int)wait
                                              : CTUI_WM_TABSTRIP_DEBOUNCE_MS,
                                          self, handle_debounced);
  }

  return 0;
}

static int handle_resize(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_TABSTRIP *strip = self->widget_data;

  /* someone dragged the strip (or kitty relaid out the tab): re-pin */
  if (strip->in_kitty && self->h != strip->rows && !strip->debounce) {
    strip->debounce = ctui_timer_register(CTUI_WM_TABSTRIP_DEBOUNCE_MS, self,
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
static void tab_menu(CTUI_WM_TABSTRIP *strip, CTUI_WIDGET *self, int tab_id,
                     int group, int panes, int row, int col) {
  if (tab_id) {
    ctui_wm_mux_focus_tab(&strip->kitty, &strip->mux, tab_id);
  }

  struct winsize size = {0};
  if (!strip->zone || ctui_wm_winsize(&size) != 0) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"tab\",\"action\":\"%s\",\"zone\":",
                  group   ? "group-menu"
                  : panes ? "split-menu"
                          : "menu");
  ctui_json_quote(&buf, strip->zone);
  ctui_buf_printf(&buf,
                  ",\"tab\":%d,\"group\":%d,\"col\":%d,\"row\":%d,"
                  "\"cols\":%d,\"rows\":%d,\"xpixel\":%d,\"ypixel\":%d}",
                  tab_id, group, self->x + col, self->y + row, size.ws_col,
                  size.ws_row, size.ws_xpixel, size.ws_ypixel);

  if (ctui_wm_hub_tell(ctui_wm_hub_socket(), buf.s) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TABSTRIP] - no supervisor for the tab menu\n");
  }

  free(buf.s);
}

/* the pointer moved, no button held: the hand over a tab, a pane, a
 * header, +, the one under it lit; 1 if that changed */
static int hover(CTUI_WM_TABSTRIP *strip, CTUI_WIDGET *self,
                 const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (!strip->in_kitty || !ctui_widget_contains(self, mouse->row, mouse->col)) {
    return ctui_wm_hover_follow(&strip->hover, -1, -1, 0, NULL);
  }

  int row = mouse->row - self->y;
  int col = mouse->col - self->x;
  unsigned long key = 0;

  for (int i = 0; i < strip->hit_count && !key; i++) {
    if (row == strip->hits[i].row && col >= strip->hits[i].col0 &&
        col < strip->hits[i].col1) {
      key = (unsigned long)i + 1;
    }
  }

  return ctui_wm_hover_follow(&strip->hover, row, col, key,
                              key ? "pointer" : NULL);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_TABSTRIP *strip = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (ctui_wm_hover_motion(mouse)) {
    return hover(strip, self, mouse);
  }

  if (!strip->in_kitty || !strip->mux.tab_count ||
      !ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  CTUI_WM_MUX_TAB *active = ctui_wm_mux_active_tab(&strip->mux);
  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    int i = active ? tab_index(&strip->mux, active->id) : 0;
    i += mouse->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1;
    i = (i + strip->mux.tab_count) % strip->mux.tab_count;
    ctui_wm_mux_focus_tab(&strip->kitty, &strip->mux, strip->mux.tabs[i].id);

    return 0;
  }

  if (mouse->action != CTUI_MOUSE_PRESS) {
    return 0;
  }

  /* any row: a strip wraps its tabs onto as many as it has */
  int row = mouse->row - self->y;
  int col = mouse->col - self->x;

  for (int i = 0; i < strip->hit_count; i++) {
    if (row != strip->hits[i].row || col < strip->hits[i].col0 ||
        col >= strip->hits[i].col1) {
      continue;
    }

    int id = strip->hits[i].tab_id;
    int group = strip->hits[i].group;
    int window = strip->hits[i].window;
    int is_active = active && active->id == id;

    /* headers, a group's and a split tab's alike: left = go there, and
     * once there fold/unfold; middle = close all of it; right = its menu */
    if (strip->hits[i].panes && mouse->button == 0) {
      if (!is_active) {
        ctui_wm_mux_focus_tab(&strip->kitty, &strip->mux, id);
      }

      else if (ctui_wm_mux_set_panes(&strip->kitty, active, NULL, -1, NULL) ==
               0) {
        /* an older kitty watcher doesn't nudge us for the var */
        return ctui_wm_tabstrip_refresh(self);
      }
    }

    else if (strip->hits[i].panes && mouse->button == 2) {
      tab_menu(strip, self, id, 0, 1, mouse->row - self->y,
               strip->hits[i].col0);
    }

    else if (window && mouse->button == 0) {
      ctui_wm_kitty_match(&strip->kitty, "focus-window", "id", window, 0);
    }

    else if (window && mouse->button == 1) {
      ctui_wm_kitty_match(&strip->kitty, "close-window", "id", window, 0);
    }

    else if (window && mouse->button == 2) {
      /* the menu's Arrange as starts from the pane clicked */
      ctui_wm_kitty_match(&strip->kitty, "focus-window", "id", window, 0);
      tab_menu(strip, self, id, 0, 0, mouse->row - self->y,
               strip->hits[i].col0);
    }

    else if (group) {
      int inside = 0;
      for (int drop_at = 0; active && drop_at < active->depth; drop_at++) {
        inside |= active->groups[drop_at].id == group;
      }

      const CTUI_WM_MUX_TAB *to = ctui_wm_mux_group_target(&strip->mux, group);
      if (mouse->button == 0 && !inside && to) {
        ctui_wm_mux_focus_tab(&strip->kitty, &strip->mux, to->id);
      }

      else if (mouse->button == 0) {
        ctui_wm_mux_fold(&strip->kitty, &strip->mux, group, -1);
      }

      else if (mouse->button == 1) {
        for (int tab_at = 0; tab_at < strip->mux.tab_count; tab_at++) {
          const CTUI_WM_MUX_TAB *tab = &strip->mux.tabs[tab_at];
          for (int drop_at = 0; drop_at < tab->depth; drop_at++) {
            if (tab->groups[drop_at].id == group) {
              ctui_wm_kitty_match(&strip->kitty, "close-tab", "id", tab->id, 0);
              break;
            }
          }
        }
      }

      else if (mouse->button == 2) {
        tab_menu(strip, self, 0, group, 0, mouse->row - self->y,
                 strip->hits[i].col0);
      }
    }

    else if (id == 0) {
      if (mouse->button == 0) {
        ctui_wm_mux_new_tab(&strip->kitty, &strip->mux, NULL, NULL);
      }
    }

    else if (mouse->button == 1) {
      ctui_wm_kitty_match(&strip->kitty, "close-tab", "id", id, 0);
    }

    else if (mouse->button == 2) {
      tab_menu(strip, self, id, 0, 0, mouse->row - self->y,
               strip->hits[i].col0);
    }

    else if (mouse->button == 0) {
      ctui_wm_mux_focus_tab(&strip->kitty, &strip->mux, id);
    }

    return 0;
  }

  /* a click on empty strip: just don't keep the focus */
  if (active && active->last) {
    ctui_wm_kitty_match(&strip->kitty, "focus-window", "id", active->last, 0);
  }

  return 0;
}

void ctui_wm_tabstrip_setup(CTUI_WIDGET *self) {
  CTUI_WM_TABSTRIP *strip = self->widget_data;
  if (ctui_wm_kitty_from_env(&strip->kitty) != 0 || !strip->kitty.self_id ||
      (strip->socket && strcmp(strip->kitty.path, strip->socket) != 0)) {
    ctui_logf(E_WRN,
              "[CTUI_WM:TABSTRIP] - not in our zone's kitty (want %s), "
              "running as a dummy\n",
              strip->socket ? strip->socket : "?");
    return;
  }

  strip->in_kitty = 1;

  int fds[2];
  if (pipe2(fds, O_NONBLOCK | O_CLOEXEC) == 0) {
    strip->pipe_rd = fds[0];
    g_pipe_wr = fds[1];
    struct sigaction action = {.sa_handler = on_sigusr1};

    sigemptyset(&action.sa_mask);
    sigaction(SIGUSR1, &action, NULL);
    ctui_io_watch(strip->pipe_rd, CTUI_IO_READ, self, handle_nudge);
  }

  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("terminal", CTUI_RESIZE_EVENT, self, handle_resize);

  /* launched strips come tagged; the panel's first window tags itself */
  ctui_wm_kitty_set_var(&strip->kitty, strip->kitty.self_id,
                        CTUI_WM_STRIP_VAR "=" CTUI_WM_STRIP_VALUE);
  /* a repair (ctui_wm_mux_add_strip()): we were split off a window
   * somewhere in the tab; go to the top, full width */
  const char *repair = getenv("CTUI_WM_STRIP_REPAIR");
  const CTUI_WM_MUX_TAB *tab =
      repair && *repair && reload(strip) == 0
          ? ctui_wm_mux_tab_of(&strip->mux, strip->kitty.self_id)
          : NULL;

  if (repair && *repair &&
      !(tab && tab->strip == strip->kitty.self_id && tab->strip_top)) {
    ctui_wm_kitty_action(&strip->kitty, strip->kitty.self_id,
                         "layout_action move_to_screen_edge top");
  }

  /* once: an in-place upgrade (SIGUSR2 -> exec) keeps the environment,
   * and moving again then rebuilds the tab's splits around us */
  unsetenv("CTUI_WM_STRIP_REPAIR");
  const char *adopt = getenv(CTUI_WM_STRIP_ADOPT);

  if (adopt && *adopt) {
    strip->adopt_until_ms = now_ms() + CTUI_WM_TABSTRIP_ADOPT_MS;
  }

  unsetenv(CTUI_WM_STRIP_ADOPT);
  ctui_wm_tabstrip_refresh(self);
}
