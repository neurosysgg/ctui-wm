/* strdup()/localtime_r() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/notelist.h"

#include "widgets/lookbits.h"

#include "look/icon.h"
#include "widgets/runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

CTUI_WM_NOTELIST ctui_wm_notelist_make(int popup_mode) {
  return (CTUI_WM_NOTELIST){.popup_mode = popup_mode,
                            .body_lines = popup_mode ? 4 : 2,
                            .max_lines = 30,
                            .fg = CTUI_COLOR_DEFAULT,
                            .bg = CTUI_COLOR_DEFAULT,
                            .meta_fg = CTUI_COLOR_CYAN,
                            .button_fg = CTUI_COLOR_BLACK,
                            .button_bg = CTUI_COLOR_CYAN,
                            .critical_fg = CTUI_COLOR_RED,
                            .clear_col0 = -1,
                            .clear_col1 = -1,
                            .conn = {.fd = -1}};
}

/* --- the model --- */

void ctui_wm_notelist_clear(CTUI_WM_NOTELIST *nl) {
  for (int i = 0; i < nl->count; i++) {
    CTUI_WM_NOTELIST_NOTE *n = &nl->notes[i];
    free(n->app);
    free(n->summary);
    free(n->icon);
    free(n->body);
    for (int a = 0; a < n->action_count * 2; a++) {
      free(n->actions[a]);
    }
    free(n->actions);
  }
  free(nl->notes);
  nl->notes = NULL;
  nl->count = 0;
}

int ctui_wm_notelist_load(CTUI_WM_NOTELIST *nl, const CTUI_JSON *msg) {
  const CTUI_JSON *list = ctui_json_get(msg, "notifications");
  if (!list || list->type != CTUI_JSON_ARRAY) {
    return 0;
  }
  ctui_wm_notelist_clear(nl);
  nl->notes =
      calloc((size_t)(list->count ? list->count : 1), sizeof *nl->notes);
  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *j = &list->items[i];
    int popup = ctui_json_bool(ctui_json_get(j, "popup"), 0);
    if (nl->popup_mode && !popup) {
      continue;
    }
    CTUI_WM_NOTELIST_NOTE *n = &nl->notes[nl->count++];
    n->id = ctui_json_uint(ctui_json_get(j, "id"), 0);
    n->app = strdup(ctui_json_str(ctui_json_get(j, "app"), ""));
    n->summary = strdup(ctui_json_str(ctui_json_get(j, "summary"), ""));
    n->body = strdup(ctui_json_str(ctui_json_get(j, "body"), ""));
    n->icon = strdup(ctui_json_str(ctui_json_get(j, "icon_path"), ""));
    n->urgency = ctui_json_int(ctui_json_get(j, "urgency"), 1);
    n->time = ctui_json_llong(ctui_json_get(j, "time"), 0);
    n->popup = popup;
    const CTUI_JSON *acts = ctui_json_get(j, "actions");
    int pairs = acts && acts->type == CTUI_JSON_ARRAY ? acts->count : 0;
    n->actions = pairs ? calloc((size_t)pairs * 2, sizeof(char *)) : NULL;
    for (int a = 0; a < pairs; a++) {
      const CTUI_JSON *pair = &acts->items[a];
      const char *key = pair->type == CTUI_JSON_ARRAY && pair->count == 2
                            ? ctui_json_str(&pair->items[0], NULL)
                            : NULL;
      const char *label = key ? ctui_json_str(&pair->items[1], "") : NULL;
      if (key) {
        n->actions[n->action_count * 2] = strdup(key);
        n->actions[n->action_count * 2 + 1] = strdup(label);
        n->action_count++;
      }
    }
  }
  nl->have_snapshot = 1;
  if (nl->first >= nl->count) {
    nl->first = nl->count ? nl->count - 1 : 0;
  }
  return 1;
}

static int has_action(const CTUI_WM_NOTELIST_NOTE *n, const char *key) {
  for (int a = 0; a < n->action_count; a++) {
    if (strcmp(n->actions[a * 2], key) == 0) {
      return 1;
    }
  }
  return 0;
}

/* buttons: every action but "default", which is the card itself */
static int button_count(const CTUI_WM_NOTELIST_NOTE *n) {
  return n->action_count - has_action(n, "default");
}

static int body_rows(const CTUI_WM_NOTELIST *nl, const CTUI_WM_NOTELIST_NOTE *n,
                     int width) {
  const char *p = n->body, *line;
  size_t len;
  int rows = 0;
  while (rows < nl->body_lines && ctui_wm_wrap(&p, width, &line, &len)) {
    rows++;
  }
  return rows;
}

static int card_rows(const CTUI_WM_NOTELIST *nl, const CTUI_WM_NOTELIST_NOTE *n,
                     int width) {
  return 1 + body_rows(nl, n, width) + (button_count(n) > 0);
}

int ctui_wm_notelist_height(const CTUI_WM_NOTELIST *nl, int width) {
  int rows = 0;
  for (int i = 0; i < nl->count; i++) {
    rows += card_rows(nl, &nl->notes[i], width) + (i > 0); /* separators */
  }
  return rows;
}

/* --- rendering --- */

static void add_hit(CTUI_WM_NOTELIST *nl, int row, int col0, int col1, int note,
                    int action) {
  if (nl->hit_count < CTUI_WM_NOTELIST_MAX_HITS) {
    nl->hits[nl->hit_count++] = (CTUI_WM_NOTELIST_HIT){.row = row,
                                                       .col0 = col0,
                                                       .col1 = col1,
                                                       .id = nl->notes[note].id,
                                                       .action = action,
                                                       .note = note};
  }
}

static void format_time(long long t, char *out, size_t cap) {
  time_t when = (time_t)t, now = time(NULL);
  struct tm tw, tn;
  localtime_r(&when, &tw);
  localtime_r(&now, &tn);
  strftime(out, cap,
           tw.tm_yday == tn.tm_yday && tw.tm_year == tn.tm_year ? "%H:%M"
                                                                : "%d %b",
           &tw);
}

/* the title row's text on the look's accent bar (NULL: none) */
/* puts at most the columns left of limit, "…" where it cuts; on the
 * accent bar in the look's accent_text */
static void put_clipped(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                        int col, int limit, const char *s, unsigned char fg,
                        unsigned char bg) {
  ctui_wm_look_puts_cut(self, comp, row, col, s, limit - col, fg, bg,
                        ((const CTUI_WM_NOTELIST *)self->widget_data)->bar_rgb);
}

/* draws note i from row on, clipped at the widget's bottom; returns the
 * rows it took */
static int render_card(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_NOTELIST *nl, int i, int row) {
  const CTUI_WM_NOTELIST_NOTE *n = &nl->notes[i];
  int w = self->w, start = row;

  /* title row: summary on the left, "app  12:34" on the right */
  char when[32], meta[160];
  format_time(n->time, when, sizeof when);
  snprintf(meta, sizeof meta, " %.100s %s", n->app, when);
  int meta_w = ctui_utf8_width(meta);
  if (meta_w > w / 2) {
    snprintf(meta, sizeof meta, " %s", when);
    meta_w = ctui_utf8_width(meta);
  }
  /* the app's icon leads the title row */
  unsigned int icon = ctui_icon_id(n->icon);
  int title_col = icon ? CTUI_ICON_COLS + 1 : 0;
  if (row < self->h) {
    unsigned char sfg = n->urgency == 2 ? nl->critical_fg : nl->fg;
    /* a popup card's title row: the look's title bar */
    nl->bar_rgb = nl->popup_mode
                      ? ctui_wm_look_accent_bar(&nl->under, self, row, 0, w)
                      : NULL;
    if (icon) {
      ctui_icon_put(self, comp, row, 0, icon, nl->bg);
    }
    put_clipped(self, comp, row, title_col, w - meta_w,
                n->summary[0] ? n->summary : "(no summary)", sfg, nl->bg);
    put_clipped(self, comp, row, w - meta_w, w, meta, nl->meta_fg, nl->bg);
    nl->bar_rgb = NULL;
  }
  row++;

  const char *p = n->body, *line;
  size_t len;
  int body = 0;
  while (body < nl->body_lines && ctui_wm_wrap(&p, w, &line, &len)) {
    char chunk[len + 4];
    memcpy(chunk, line, len);
    chunk[len] = '\0';
    if (body == nl->body_lines - 1 && *p) {
      /* more text than rows: mark the cut */
      size_t keep = ctui_utf8_prefix(chunk, w - 1, NULL);
      memcpy(chunk + keep, "\xe2\x80\xa6", 4);
    }
    if (row < self->h) {
      ctui_widget_puts(self, comp, row, 0, chunk, nl->fg, nl->bg);
    }
    row++;
    body++;
  }

  if (button_count(n) > 0) {
    int col = 0;
    for (int a = 0; a < n->action_count; a++) {
      if (strcmp(n->actions[a * 2], "default") == 0) {
        continue;
      }
      char label[80];
      snprintf(label, sizeof label, " %.64s ", n->actions[a * 2 + 1]);
      int lw = ctui_utf8_width(label);
      if (col + lw > w) {
        break;
      }
      if (row < self->h) {
        int raised =
            ctui_wm_look_button(&nl->under, self, row, col, lw,
                                ctui_wm_hover_on(&nl->hover, row, col, col + lw)
                                    ? CTUI_LOOK_CTL_HOVER
                                    : 0);
        ctui_widget_puts(self, comp, row, col, label,
                         raised ? nl->fg : nl->button_fg,
                         raised ? nl->bg : nl->button_bg);
        add_hit(nl, row, col, col + lw, i, a);
      }
      col += lw + 1;
    }
    row++;
  }

  /* the card as a whole; buttons are found first (added first) */
  for (int r = start; r < row && r < self->h; r++) {
    add_hit(nl, r, 0, w, i, -1);
  }
  return row - start;
}

static void render_separator(CTUI_WM_NOTELIST *nl, CTUI_WIDGET *self,
                             CTUI_COMPOSITOR *comp, int row, unsigned char fg) {
  if (row >= self->h ||
      ctui_wm_look_groove(&nl->under, self, row, 0, self->w)) {
    return;
  }
  for (int c = 0; c < self->w; c++) {
    ctui_widget_puts(self, comp, row, c, "\xe2\x94\x80", fg,
                     CTUI_COLOR_DEFAULT);
  }
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_NOTELIST *nl);

void ctui_wm_notelist_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_NOTELIST *nl = self->widget_data;
  ctui_drawn_under_begin(&nl->under);
  render(self, comp, nl);
  nl->bar_rgb = NULL;
  ctui_drawn_under_end(&nl->under);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_NOTELIST *nl) {
  nl->hit_count = 0;
  nl->clear_col0 = nl->clear_col1 = -1;
  int row = 0;

  if (!nl->popup_mode) {
    char head[64];
    snprintf(head, sizeof head, "Notifications (%d)", nl->count);
    ctui_widget_puts(self, comp, 0, 0,
                     nl->have_snapshot ? head : "Notifications (offline)",
                     nl->meta_fg, nl->bg);
    if (nl->count) {
      static const char clear[] = " clear ";
      nl->clear_col0 = self->w - (int)(sizeof clear - 1);
      nl->clear_col1 = self->w;
      int raised = ctui_wm_look_button(
          &nl->under, self, 0, nl->clear_col0, (int)(sizeof clear - 1),
          ctui_wm_hover_on(&nl->hover, 0, nl->clear_col0, nl->clear_col1)
              ? CTUI_LOOK_CTL_HOVER
              : 0);
      ctui_widget_puts(self, comp, 0, nl->clear_col0, clear,
                       raised ? nl->fg : nl->button_fg,
                       raised ? nl->bg : nl->button_bg);
    }
    render_separator(nl, self, comp, 1, nl->meta_fg);
    row = 2;
    if (!nl->count && nl->have_snapshot) {
      ctui_widget_puts(self, comp, row, 0, "nothing new", nl->meta_fg, nl->bg);
    }
  }

  /* history longer than its room: a scrollbar in the last column, the
   * cards a column narrower */
  nl->bar_rows = !nl->popup_mode && self->w > 12 && self->h > 2 &&
                         ctui_wm_notelist_height(nl, self->w - 1) > self->h - 2
                     ? self->h - 2
                     : 0;
  nl->bar_span = 0;
  self->w -= nl->bar_rows > 0;
  for (int i = nl->popup_mode ? 0 : nl->first; i < nl->count && row < self->h;
       i++) {
    if (row > (nl->popup_mode ? 0 : 2)) {
      render_separator(nl, self, comp, row++, nl->meta_fg);
    }
    row += render_card(self, comp, nl, i, row);
    nl->bar_span++;
  }
  self->w += nl->bar_rows > 0;
  if (nl->bar_rows) {
    ctui_wm_look_scrollbar_span(self, comp, 2, self->w - 1, nl->bar_rows,
                                nl->count, nl->bar_span, nl->first, nl->fg,
                                nl->meta_fg, nl->bg);
  }
}

/* --- input --- */

int ctui_wm_notelist_click(const CTUI_WM_NOTELIST *nl, int row, int col,
                           int button, char *out, size_t cap) {
  if (!nl->popup_mode && row == 0 && button == 0 && col >= nl->clear_col0 &&
      col < nl->clear_col1) {
    snprintf(out, cap, "{\"cmd\":\"clear\"}");
    return 1;
  }
  for (int h = 0; h < nl->hit_count; h++) {
    const CTUI_WM_NOTELIST_HIT *hit = &nl->hits[h];
    if (hit->row != row || col < hit->col0 || col >= hit->col1) {
      continue;
    }
    const CTUI_WM_NOTELIST_NOTE *n = &nl->notes[hit->note];
    if (button != 0) {
      snprintf(out, cap, "{\"cmd\":\"dismiss\",\"id\":%u}", hit->id);
    } else if (hit->action >= 0 || has_action(n, "default")) {
      CTUI_BUF b = {0};
      ctui_buf_printf(&b, "{\"cmd\":\"invoke\",\"id\":%u,\"action\":", hit->id);
      ctui_json_quote(&b, hit->action >= 0 ? n->actions[hit->action * 2]
                                           : "default");
      ctui_buf_add(&b, "}", 1);
      ctui_buf_move(&b, out, cap);
    } else if (nl->popup_mode) {
      snprintf(out, cap, "{\"cmd\":\"hide\",\"id\":%u}", hit->id);
    } else {
      return 0;
    }
    return 1;
  }
  return 0;
}

/* the click test as hover.h asks it (a left click's) */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_notelist_click(data, row, col, 0, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_NOTELIST *nl = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (nl->bar_rows > 0 &&
      (ctui_scrollbar_held(m) || ctui_widget_contains(self, m->row, m->col))) {
    int to = ctui_scrollbar_mouse(&nl->bar, self, 2, self->w - 1, nl->bar_rows,
                                  nl->count, nl->bar_span, nl->first, m);
    if (to >= 0) {
      nl->first = to;
      return 1;
    }
  }
  if (ctui_wm_hover_motion(m)) { /* the hand, a button lit */
    return ctui_wm_hover_click(&nl->hover, self, m, nl, click_of);
  }
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    if (nl->popup_mode) {
      return 0;
    }
    int first = nl->first + (m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
    if (first < 0 || first >= nl->count) {
      return 0;
    }
    nl->first = first;
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_notelist_click(nl, m->row - self->y, m->col - self->x, m->button,
                             cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&nl->conn, cmd);
  }
  return 0;
}

/* popup: fit the panel to the cards (the resize is async; the new size
 * arrives as a SIGWINCH), or leave once there's nothing to show */
static void popup_fit(CTUI_WIDGET *self, CTUI_WM_NOTELIST *nl) {
  if (!nl->count) {
    ctui_logf(E_INF, "[CTUI_WM:NOTELIST] - no popups left, closing @ tick %d\n",
              ctui_tick_advance());
    ctui_app_quit();
    return;
  }
  int lines = ctui_wm_notelist_height(nl, self->w);
  if (lines > nl->max_lines) {
    lines = nl->max_lines;
  }
  lines += nl->frame_lines;
  if (lines != nl->panel_lines && nl->kitty.self_id) {
    char setting[32];
    snprintf(setting, sizeof setting, "lines=%d", lines);
    const char *settings[] = {setting, NULL};
    if (ctui_wm_kitty_panel_set(&nl->kitty, nl->kitty.self_id, settings) == 0) {
      nl->panel_lines = lines;
    }
  }
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WIDGET *self = conn->widget;
  CTUI_WM_NOTELIST *nl = self->widget_data;
  if (!msg) {
    /* supervisor gone: a popup has nobody to report clicks to, and a
     * restarted supervisor has an empty store anyway */
    if (nl->popup_mode) {
      ctui_app_quit();
    }
    ctui_wm_notelist_clear(nl);
    nl->have_snapshot = 0;
    return 1;
  }
  if (!ctui_wm_notelist_load(nl, msg)) {
    return 0;
  }
  if (nl->popup_mode) {
    popup_fit(self, nl);
  }
  return 1;
}

void ctui_wm_notelist_setup(CTUI_WIDGET *self) {
  CTUI_WM_NOTELIST *nl = self->widget_data;
  nl->conn =
      (CTUI_WM_HUBCONN){.role = nl->popup_mode ? "popup" : "notifications",
                        .widget = self,
                        .on_message = on_message};
  if (nl->popup_mode) {
    ctui_wm_kitty_from_env(&nl->kitty);
  }
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&nl->conn);
  if (nl->popup_mode && !ctui_wm_hubconn_connected(&nl->conn)) {
    /* launched by a supervisor that's gone already: nothing will come */
    ctui_app_quit();
  }
}
