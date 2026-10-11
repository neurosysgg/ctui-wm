/* strdup() is POSIX, clock_gettime() too; not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/mediaview.h"

#include "look/drawn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define GLYPH_PREV "⏮"
#define GLYPH_NEXT "⏭"
#define GLYPH_PLAY "▶"
#define GLYPH_PAUSE "⏸"

CTUI_WM_MEDIAVIEW ctui_wm_mediaview_make(void) {
  return (CTUI_WM_MEDIAVIEW){.fg = CTUI_COLOR_DEFAULT,
                             .bg = CTUI_COLOR_DEFAULT,
                             .dim_fg = CTUI_COLOR_BLUE,
                             .bar_fg = CTUI_COLOR_CYAN,
                             .button_fg = CTUI_COLOR_CYAN,
                             .empty = "no media",
                             .conn = {.fd = -1}};
}

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void ctui_wm_mediaview_clear(CTUI_WM_MEDIAVIEW *mv) {
  for (int i = 0; i < mv->count; i++) {
    CTUI_WM_MEDIAVIEW_PLAYER *p = &mv->players[i];
    free(p->name);
    free(p->identity);
    free(p->status);
    free(p->title);
    free(p->artist);
  }
  free(mv->players);
  mv->players = NULL;
  mv->count = 0;
}

static char *field(const CTUI_JSON *j, const char *key) {
  return strdup(ctui_json_str(ctui_json_get(j, key), ""));
}

static int flag(const CTUI_JSON *j, const char *key) {
  return ctui_json_bool(ctui_json_get(j, key), 0);
}

int ctui_wm_mediaview_load(CTUI_WM_MEDIAVIEW *mv, const CTUI_JSON *msg,
                           long now_ms) {
  const CTUI_JSON *list = ctui_json_get(msg, "media");
  if (!list || list->type != CTUI_JSON_ARRAY) {
    return 0;
  }
  ctui_wm_mediaview_clear(mv);
  mv->received_ms = now_ms;
  mv->players =
      calloc((size_t)(list->count ? list->count : 1), sizeof *mv->players);
  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *j = &list->items[i];
    if (!ctui_json_str(ctui_json_get(j, "name"), NULL)) {
      continue;
    }
    CTUI_WM_MEDIAVIEW_PLAYER *p = &mv->players[mv->count++];
    p->name = field(j, "name");
    p->identity = field(j, "identity");
    p->status = field(j, "status");
    p->title = field(j, "title");
    p->artist = field(j, "artist");
    p->length = ctui_json_llong(ctui_json_get(j, "length"), 0);
    p->position = ctui_json_llong(ctui_json_get(j, "position"), 0);
    p->rate = ctui_json_num(ctui_json_get(j, "rate"), 1.0);
    p->can_next = flag(j, "can_next");
    p->can_prev = flag(j, "can_prev");
    p->can_play = flag(j, "can_play");
    p->can_pause = flag(j, "can_pause");
    p->can_raise = flag(j, "can_raise");
  }
  return 1;
}

static int shown_index(const CTUI_WM_MEDIAVIEW *mv) {
  for (int i = 0; mv->pick && i < mv->count; i++) {
    if (strcmp(mv->players[i].name, mv->pick) == 0) {
      return i;
    }
  }
  return mv->count ? 0 : -1;
}

const CTUI_WM_MEDIAVIEW_PLAYER *
ctui_wm_mediaview_shown(const CTUI_WM_MEDIAVIEW *mv) {
  int i = shown_index(mv);
  return i < 0 ? NULL : &mv->players[i];
}

void ctui_wm_mediaview_time(long long us, char *out, size_t cap) {
  long long s = us / 1000000;
  if (s >= 3600) {
    snprintf(out, cap, "%lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
  } else {
    snprintf(out, cap, "%lld:%02lld", s / 60, s % 60);
  }
}

static int playing(const CTUI_WM_MEDIAVIEW_PLAYER *p) {
  return strcmp(p->status, "Playing") == 0;
}

static long long position(const CTUI_WM_MEDIAVIEW *mv,
                          const CTUI_WM_MEDIAVIEW_PLAYER *p) {
  long now = mv->now_ms ? mv->now_ms : mono_ms();
  long long pos = p->position;
  if (playing(p) && now > mv->received_ms) {
    pos += (long long)((double)(now - mv->received_ms) * 1000.0 * p->rate);
  }
  if (p->length > 0 && pos > p->length) {
    pos = p->length;
  }
  return pos;
}

static void add_hit(CTUI_WM_MEDIAVIEW *mv, int row, int col0, int col1,
                    const char *action) {
  if (mv->hit_count < CTUI_WM_MEDIAVIEW_MAX_HITS) {
    mv->hits[mv->hit_count++] = (CTUI_WM_MEDIAVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .action = action};
  }
}

/* "⏮ ⏯ ⏭" (gap columns apart) at (row, col); disabled ones dimmed and not
 * clickable. Returns the columns used. */
static int put_buttons(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_MEDIAVIEW *mv, const CTUI_WM_MEDIAVIEW_PLAYER *p,
                       int row, int col, int gap) {
  const struct {
    const char *glyph, *action;
    int enabled;
    CTUI_LOOK_GLYPH drawn;
  } buttons[] = {
      {GLYPH_PREV, "previous", p->can_prev, CTUI_LOOK_GLYPH_PREV},
      {playing(p) ? GLYPH_PAUSE : GLYPH_PLAY, "play-pause",
       playing(p) ? p->can_pause : p->can_play,
       playing(p) ? CTUI_LOOK_GLYPH_PAUSE : CTUI_LOOK_GLYPH_PLAY},
      {GLYPH_NEXT, "next", p->can_next, CTUI_LOOK_GLYPH_NEXT},
  };
  int x = col;
  for (int i = 0; i < 3; i++) {
    int w = ctui_utf8_width(buttons[i].glyph);
    if (x + w > self->w) {
      break;
    }
    /* in a look: a chip as wide as a pictogram, raised under the
     * pointer */
    int lit = buttons[i].enabled &&
              ctui_wm_hover_on(&mv->hover, row, x - (i ? gap / 2 : 0),
                               x + CTUI_DRAWN_PICTO_COLS + gap / 2);
    CTUI_LOOK_CONTROL chip = {.kind = CTUI_LOOK_CTL_CHIP,
                              .glyph = buttons[i].drawn,
                              .flags = !buttons[i].enabled ? CTUI_LOOK_CTL_OFF
                                       : lit               ? CTUI_LOOK_CTL_HOVER
                                                           : 0};
    w = ctui_drawn_or_text(
        self, comp, row, x, &chip, CTUI_DRAWN_PICTO_COLS, buttons[i].glyph,
        self->w - x, buttons[i].enabled ? mv->button_fg : mv->dim_fg, mv->bg);
    if (buttons[i].enabled) {
      /* the gap around a glyph counts as the button: they're tiny */
      add_hit(mv, row, x - (i ? gap / 2 : 0), x + w + gap / 2,
              buttons[i].action);
    }
    x += w + (i < 2 ? gap : 0);
  }
  return x - col;
}

static int buttons_width(int gap) {
  return 3 * (ctui_drawn_on() ? CTUI_DRAWN_PICTO_COLS : 1) + 2 * gap;
}

/* elapsed ━━━━──── length. Not without a length: browsers only report
 * position/length when the page sets them (Firefox: 0 and none), and a
 * clock counting up from 0 would be made up. */
static void put_progress(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         const CTUI_WM_MEDIAVIEW *mv,
                         const CTUI_WM_MEDIAVIEW_PLAYER *p, int row) {
  if (p->length <= 0) {
    return;
  }
  char at[16], len[16];
  long long pos = position(mv, p);
  ctui_wm_mediaview_time(pos, at, sizeof at);
  int col =
      ctui_widget_puts_cut(self, comp, row, 0, at, self->w, mv->dim_fg, mv->bg);
  ctui_wm_mediaview_time(p->length, len, sizeof len);
  int lw = (int)strlen(len);
  int bar = self->w - col - lw - 2;
  if (bar < 3) {
    return;
  }
  int filled = (int)((double)bar * (double)pos / (double)p->length + 0.5);
  /* in a look: a progress bar (a new image only per chunk / pixel) */
  CTUI_LOOK_CONTROL level = {.kind = CTUI_LOOK_CTL_LEVEL,
                             .value = (int)(pos * 1000 / p->length),
                             .max = 1000};
  int drawn = ctui_drawn_or_text(self, comp, row, col + 1, &level, bar, NULL,
                                 bar, mv->bar_fg, mv->bg);
  for (int i = 0; i < bar && !drawn; i++) {
    ctui_widget_puts(self, comp, row, col + 1 + i, i < filled ? "━" : "─",
                     i < filled ? mv->bar_fg : mv->dim_fg, mv->bg);
  }
  ctui_widget_puts_cut(self, comp, row, self->w - lw, len, lw, mv->dim_fg,
                       mv->bg);
}

void ctui_wm_mediaview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_MEDIAVIEW *mv = self->widget_data;
  mv->hit_count = 0;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  const CTUI_WM_MEDIAVIEW_PLAYER *p = ctui_wm_mediaview_shown(mv);
  if (!p) {
    ctui_widget_puts_cut(self, comp, (self->h - 1) / 2 * (self->h < 3), 0,
                         mv->empty, self->w, mv->dim_fg, mv->bg);
    return;
  }
  const char *title = p->title[0] ? p->title : p->identity;
  const char *sub = p->artist[0] ? p->artist : p->identity;
  if (self->h < 3) {
    int row = (self->h - 1) / 2;
    int col = put_buttons(self, comp, mv, p, row, 0, 1) + 1;
    int w = ctui_widget_puts_cut(self, comp, row, col, title, self->w - col,
                                 mv->fg, mv->bg);
    if (p->can_raise) {
      add_hit(mv, row, col, col + w, "raise");
    }
    col += w;
    if (p->artist[0] && col + 3 < self->w) {
      col += ctui_widget_puts_cut(self, comp, row, col, " – ", 3, mv->dim_fg,
                                  mv->bg);
      ctui_widget_puts_cut(self, comp, row, col, p->artist, self->w - col,
                           mv->dim_fg, mv->bg);
    }
    return;
  }

  /* "1/2" when the wheel has players to choose from */
  char which[16] = "";
  if (mv->count > 1) {
    snprintf(which, sizeof which, " %d/%d", shown_index(mv) + 1, mv->count);
  }
  int ww = (int)strlen(which);
  int w = ctui_widget_puts_cut(self, comp, 0, 0, title, self->w - ww, mv->fg,
                               mv->bg);
  ctui_widget_puts_cut(self, comp, 0, self->w - ww, which, ww, mv->dim_fg,
                       mv->bg);
  int w2 =
      ctui_widget_puts_cut(self, comp, 1, 0, sub, self->w, mv->dim_fg, mv->bg);
  if (p->can_raise) {
    add_hit(mv, 0, 0, w, "raise");
    add_hit(mv, 1, 0, w2, "raise");
  }
  int row = 2;
  if (self->h >= 4) {
    put_progress(self, comp, mv, p, row++);
  }
  int gap = 3;
  int col = (self->w - buttons_width(gap)) / 2;
  put_buttons(self, comp, mv, p, row, col < 0 ? 0 : col, gap);
}

int ctui_wm_mediaview_click(const CTUI_WM_MEDIAVIEW *mv, int row, int col,
                            char *out, size_t cap) {
  const CTUI_WM_MEDIAVIEW_PLAYER *p = ctui_wm_mediaview_shown(mv);
  for (int h = 0; p && h < mv->hit_count; h++) {
    const CTUI_WM_MEDIAVIEW_HIT *hit = &mv->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }
    CTUI_BUF b = {0};
    ctui_buf_printf(
        &b, "{\"cmd\":\"media\",\"action\":\"%s\",\"name\":", hit->action);
    ctui_json_quote(&b, p->name);
    ctui_buf_add(&b, "}", 1);
    return ctui_buf_move(&b, out, cap);
  }
  return 0;
}

int ctui_wm_mediaview_cycle(CTUI_WM_MEDIAVIEW *mv, int delta) {
  if (mv->count < 2) {
    return 0;
  }
  int i = ((shown_index(mv) + delta) % mv->count + mv->count) % mv->count;
  free(mv->pick);
  mv->pick = strdup(mv->players[i].name);
  return 1;
}

/* the click test as hover.h asks it */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_mediaview_click(data, row, col, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_MEDIAVIEW *mv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (ctui_wm_hover_motion(m)) { /* a button: the hand, it raised */
    return ctui_wm_hover_click(&mv->hover, self, m, mv, click_of);
  }
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    return ctui_wm_mediaview_cycle(
        mv, m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
      ctui_wm_mediaview_click(mv, m->row - self->y, m->col - self->x, cmd,
                              sizeof cmd)) {
    ctui_wm_hubconn_send(&mv->conn, cmd);
  }
  return 0;
}

/* the progress row moves on by itself while playing */
static int handle_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_MEDIAVIEW *mv = self->widget_data;
  const CTUI_WM_MEDIAVIEW_PLAYER *p = ctui_wm_mediaview_shown(mv);
  return p && playing(p) && p->length > 0 && self->h >= 4;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_MEDIAVIEW *mv = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_mediaview_clear(mv);
    return 1;
  }
  return ctui_wm_mediaview_load(mv, msg, mono_ms());
}

void ctui_wm_mediaview_setup(CTUI_WIDGET *self) {
  CTUI_WM_MEDIAVIEW *mv = self->widget_data;
  mv->conn = (CTUI_WM_HUBCONN){
      .role = "media", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_timer_register(1000, self, handle_tick);
  ctui_wm_hubconn_start(&mv->conn);
}
