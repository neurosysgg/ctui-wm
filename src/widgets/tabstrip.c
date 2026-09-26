/* sigaction/pipe2 are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "widgets/tabstrip.h"

#include "config.h"
#include "hub.h"
#include "libc.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* the watcher fires in bursts (a tab closing is focus + close + tab bar
 * changes); one `ls` after the burst is enough */
#define CTUI_WM_TABSTRIP_DEBOUNCE_MS 25
#define CTUI_WM_TABSTRIP_TITLE_COLS 24
/* at most one refresh this often: a program retitling its window many
 * times a second costs one `ls` per interval, not one per title */
#define CTUI_WM_TABSTRIP_MIN_INTERVAL_MS 100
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

static int label_for(const CTUI_WM_MUX_TAB *t, int index, char *out,
                     size_t cap) {
  char title[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 1];
  size_t n = ctui_utf8_prefix(t->title, CTUI_WM_TABSTRIP_TITLE_COLS, NULL);
  if (t->title[n]) {
    n = ctui_utf8_prefix(t->title, CTUI_WM_TABSTRIP_TITLE_COLS - 1, NULL);
    n = clamp_bytes(t->title, n, sizeof title - 4);
    memcpy(title, t->title, n);
    memcpy(title + n, "\xe2\x80\xa6", 4); /* … */
  } else {
    n = clamp_bytes(t->title, n, sizeof title - 1);
    memcpy(title, t->title, n);
    title[n] = '\0';
  }
  snprintf(out, cap, " %d %s ", index + 1, title);
  return ctui_utf8_width(out);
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

  char label[CTUI_WM_TABSTRIP_TITLE_COLS * 4 + 32];
  int widths[ts->mux.tab_count + 1]; /* and the "+" */
  int active = 0;
  for (int i = 0; i < ts->mux.tab_count; i++) {
    widths[i] = label_for(&ts->mux.tabs[i], i, label, sizeof label);
    if (ts->mux.tabs[i].is_active) {
      active = i;
    }
  }
  /* where each tab (and the "+", index tab_count) goes: one line
   * scrolled so the active tab and the "+" stay in view, or with more
   * lines, wrapped, starting at the line that keeps the active tab in
   * view */
  int n = ts->mux.tab_count;
  int rows[n + 1], cols[n + 1];
  widths[n] = 3;
  int first = 0, span = 0, first_row = 0;
  if (self->h <= 1) {
    for (int i = 0; i <= active; i++) {
      span += widths[i];
    }
    while (first < active && span > self->w - 3) {
      span -= widths[first++];
    }
    for (int i = first, col = 0; i <= n; i++) {
      rows[i] = 0;
      cols[i] = col;
      col += widths[i];
    }
  } else {
    for (int i = 0, row = 0, col = 0; i <= n; i++) {
      if (col > 0 && col + widths[i] > self->w) {
        row++;
        col = 0;
      }
      rows[i] = row;
      cols[i] = col;
      col += widths[i];
    }
    if (rows[active] >= self->h) {
      first_row = rows[active] - self->h + 1;
    }
  }

  for (int i = first; i <= n; i++) {
    int row = rows[i] - first_row;
    /* a tab may be cut at the edge, the "+" only shows whole */
    if (row < 0 || row >= self->h || cols[i] >= self->w ||
        (i == n && cols[i] + widths[i] > self->w)) {
      continue;
    }
    int id = 0, on = 0;
    if (i < n) {
      const CTUI_WM_MUX_TAB *t = &ts->mux.tabs[i];
      label_for(t, i, label, sizeof label);
      id = t->id;
      on = t->is_active;
    } else {
      snprintf(label, sizeof label, " + ");
    }
    ctui_widget_puts(self, comp, row, cols[i], label,
                     on ? ts->active_fg : ts->fg, on ? ts->active_bg : ts->bg);
    if (ts->hit_count < (int)(sizeof ts->hits / sizeof *ts->hits)) {
      ts->hits[ts->hit_count].row = row;
      ts->hits[ts->hit_count].col0 = cols[i];
      ts->hits[ts->hit_count].col1 = cols[i] + widths[i];
      ts->hits[ts->hit_count].tab_id = id;
      ts->hit_count++;
    }
  }
}

/* --- keeping our tab in shape --- */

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

static int fill_tab(CTUI_WM_TABSTRIP *ts, int total_lines) {
  const char *cwd = getenv("CTUI_WM_SHELL_CWD");
  if (!cwd || !*cwd || ts->had_windows) {
    cwd = getenv("HOME");
  }
  const char *args[] = {ts->shell, NULL, NULL, NULL, NULL, NULL};
  /* the launcher's shift+Enter: the command first, in an interactive shell
   * (aliases work), then that shell stays, so the output does too */
  const char *cmd = ts->had_windows ? NULL : getenv("CTUI_WM_SHELL_CMD");
  CTUI_WM_BUF line = {0};
  if (cmd && *cmd) {
    const char *sh = ts->shell ? ts->shell : getenv("SHELL");
    args[0] = sh && *sh ? sh : "/bin/sh";
    args[1] = "-ic";
    /* the command as an argument, not spliced into the script: eval'd, so
     * a trailing backslash or an open quote in it can't eat the exec (the
     * shell reports the error and stays) */
    const char *base = strrchr(args[0], '/');
    int fish = strcmp(base ? base + 1 : args[0], "fish") == 0;
    ctui_wm_buf_printf(&line, "%s", fish ? "eval $argv[2]; exec $argv[1]"
                                         : "eval \"$1\"; exec \"$0\"");
    args[2] = line.s;
    args[3] = args[0];
    args[4] = cmd;
  }
  double bias = total_lines > ts->rows
                    ? 100.0 * (total_lines - ts->rows) / total_lines
                    : 90;
  CTUI_WM_LAUNCH spec = {.location = "hsplit",
                         .bias = bias,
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
  fit_height(ts);
  repair_tabs(ts);

  /* the strip is for clicking, not typing: hand focus straight back */
  me = ctui_wm_mux_window(&ts->mux, ts->kitty.self_id);
  tab = ctui_wm_mux_tab_of(&ts->mux, ts->kitty.self_id);
  if (me && me->is_focused && tab && tab->last) {
    ctui_wm_kitty_match(&ts->kitty, "focus-window", "id", tab->last, 0);
  }
  return 1;
}

/* --- events --- */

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
    long wait = CTUI_WM_TABSTRIP_MIN_INTERVAL_MS - (now_ms() - ts->refreshed_ms);
    ts->debounce = ctui_timer_register(
        wait > CTUI_WM_TABSTRIP_DEBOUNCE_MS ? (int)wait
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

/* a right click on tab_id: switch to it, then ask the supervisor for its
 * menu (Arrange as, ...) under our row */
static void tab_menu(CTUI_WM_TABSTRIP *ts, CTUI_WIDGET *self, int tab_id,
                     int row, int col) {
  ctui_wm_mux_focus_tab(&ts->kitty, &ts->mux, tab_id);
  struct winsize ws = {0};
  if (!ts->zone || ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0) {
    return;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"cmd\":\"tab\",\"action\":\"menu\",\"zone\":");
  ctui_wm_json_quote(&b, ts->zone);
  ctui_wm_buf_printf(&b,
                     ",\"tab\":%d,\"col\":%d,\"row\":%d,\"cols\":%d,"
                     "\"rows\":%d,\"xpixel\":%d,\"ypixel\":%d}",
                     tab_id, self->x + col, self->y + row, ws.ws_col,
                     ws.ws_row, ws.ws_xpixel, ws.ws_ypixel);
  if (ctui_wm_hub_tell(ctui_wm_hub_socket(), b.s) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TABSTRIP] - no supervisor for the tab menu\n");
  }
  free(b.s);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_TABSTRIP *ts = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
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
    int id = ts->hits[i].tab_id;
    if (id == 0) {
      if (m->button == 0) {
        ctui_wm_mux_new_tab(&ts->kitty, &ts->mux, NULL, NULL);
      }
    } else if (m->button == 1) {
      ctui_wm_kitty_match(&ts->kitty, "close-tab", "id", id, 0);
    } else if (m->button == 2) {
      tab_menu(ts, self, id, m->row - self->y, ts->hits[i].col0);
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
  ctui_mouse_enable(0);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("terminal", CTUI_RESIZE_EVENT, self, handle_resize);

  /* launched strips come tagged; the panel's first window tags itself */
  ctui_wm_kitty_set_var(&ts->kitty, ts->kitty.self_id,
                        CTUI_WM_STRIP_VAR "=" CTUI_WM_STRIP_VALUE);
  /* a repair (ctui_wm_mux_add_strip()): we were split off a window
   * somewhere in the tab; go to the top, full width */
  const char *repair = getenv("CTUI_WM_STRIP_REPAIR");
  if (repair && *repair) {
    ctui_wm_kitty_action(&ts->kitty, ts->kitty.self_id,
                         "layout_action move_to_screen_edge top");
  }
  ctui_wm_tabstrip_refresh(self);
}
