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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

void ctui_wm_mediaview_clear(CTUI_WM_MEDIAVIEW *view) {
  for (int i = 0; i < view->count; i++) {
    CTUI_WM_MEDIAVIEW_PLAYER *player = &view->players[i];
    free(player->name);
    free(player->identity);
    free(player->status);
    free(player->title);
    free(player->artist);
  }

  free(view->players);
  view->players = NULL;
  view->count = 0;
}

static char *field(const CTUI_JSON *json, const char *key) {
  return strdup(ctui_json_str(ctui_json_get(json, key), ""));
}

static int flag(const CTUI_JSON *json, const char *key) {
  return ctui_json_bool(ctui_json_get(json, key), 0);
}

int ctui_wm_mediaview_load(CTUI_WM_MEDIAVIEW *view, const CTUI_JSON *msg,
                           long now_ms) {
  const CTUI_JSON *list = ctui_json_get(msg, "media");
  if (!list || list->type != CTUI_JSON_ARRAY) {
    return 0;
  }

  ctui_wm_mediaview_clear(view);
  view->received_ms = now_ms;
  view->players =
      calloc((size_t)(list->count ? list->count : 1), sizeof *view->players);

  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *json = &list->items[i];
    if (!ctui_json_str(ctui_json_get(json, "name"), NULL)) {
      continue;
    }

    CTUI_WM_MEDIAVIEW_PLAYER *player = &view->players[view->count++];
    player->name = field(json, "name");
    player->identity = field(json, "identity");
    player->status = field(json, "status");
    player->title = field(json, "title");
    player->artist = field(json, "artist");
    player->length = ctui_json_llong(ctui_json_get(json, "length"), 0);
    player->position = ctui_json_llong(ctui_json_get(json, "position"), 0);
    player->rate = ctui_json_num(ctui_json_get(json, "rate"), 1.0);
    player->can_next = flag(json, "can_next");
    player->can_prev = flag(json, "can_prev");
    player->can_play = flag(json, "can_play");
    player->can_pause = flag(json, "can_pause");
    player->can_raise = flag(json, "can_raise");
  }

  return 1;
}

static int shown_index(const CTUI_WM_MEDIAVIEW *view) {
  for (int i = 0; view->pick && i < view->count; i++) {
    if (strcmp(view->players[i].name, view->pick) == 0) {
      return i;
    }
  }

  return view->count ? 0 : -1;
}

const CTUI_WM_MEDIAVIEW_PLAYER *
ctui_wm_mediaview_shown(const CTUI_WM_MEDIAVIEW *view) {
  int i = shown_index(view);
  return i < 0 ? NULL : &view->players[i];
}

void ctui_wm_mediaview_time(long long us, char *out, size_t cap) {
  long long seconds = us / 1000000;
  if (seconds >= 3600) {
    snprintf(out, cap, "%lld:%02lld:%02lld", seconds / 3600, seconds / 60 % 60,
             seconds % 60);
  }

  else {
    snprintf(out, cap, "%lld:%02lld", seconds / 60, seconds % 60);
  }
}

static int playing(const CTUI_WM_MEDIAVIEW_PLAYER *player) {
  return strcmp(player->status, "Playing") == 0;
}

static long long position(const CTUI_WM_MEDIAVIEW *view,
                          const CTUI_WM_MEDIAVIEW_PLAYER *player) {
  long now = view->now_ms ? view->now_ms : mono_ms();
  long long pos = player->position;

  if (playing(player) && now > view->received_ms) {
    pos +=
        (long long)((double)(now - view->received_ms) * 1000.0 * player->rate);
  }

  if (player->length > 0 && pos > player->length) {
    pos = player->length;
  }

  return pos;
}

static void add_hit(CTUI_WM_MEDIAVIEW *view, int row, int col0, int col1,
                    const char *action) {
  if (view->hit_count < CTUI_WM_MEDIAVIEW_MAX_HITS) {
    view->hits[view->hit_count++] = (CTUI_WM_MEDIAVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .action = action};
  }
}

/* "⏮ ⏯ ⏭" (gap columns apart) at (row, col); disabled ones dimmed and not
 * clickable. Returns the columns used. */
static int put_buttons(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_MEDIAVIEW *view,
                       const CTUI_WM_MEDIAVIEW_PLAYER *player, int row, int col,
                       int gap) {
  const struct {
    const char *glyph, *action;
    int enabled;
    CTUI_LOOK_GLYPH drawn;
  } buttons[] = {
      {GLYPH_PREV, "previous", player->can_prev, CTUI_LOOK_GLYPH_PREV},
      {playing(player) ? GLYPH_PAUSE : GLYPH_PLAY, "play-pause",
       playing(player) ? player->can_pause : player->can_play,
       playing(player) ? CTUI_LOOK_GLYPH_PAUSE : CTUI_LOOK_GLYPH_PLAY},
      {GLYPH_NEXT, "next", player->can_next, CTUI_LOOK_GLYPH_NEXT},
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
              ctui_wm_hover_on(&view->hover, row, x - (i ? gap / 2 : 0),
                               x + CTUI_DRAWN_PICTO_COLS + gap / 2);
    CTUI_LOOK_CONTROL chip = {.kind = CTUI_LOOK_CTL_CHIP,
                              .glyph = buttons[i].drawn,
                              .flags = !buttons[i].enabled ? CTUI_LOOK_CTL_OFF
                                       : lit               ? CTUI_LOOK_CTL_HOVER
                                                           : 0};

    w = ctui_drawn_or_text(self, comp, row, x, &chip, CTUI_DRAWN_PICTO_COLS,
                           buttons[i].glyph, self->w - x,
                           buttons[i].enabled ? view->button_fg : view->dim_fg,
                           view->bg);
    if (buttons[i].enabled) {
      /* the gap around a glyph counts as the button: they're tiny */
      add_hit(view, row, x - (i ? gap / 2 : 0), x + w + gap / 2,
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
                         const CTUI_WM_MEDIAVIEW *view,
                         const CTUI_WM_MEDIAVIEW_PLAYER *player, int row) {
  if (player->length <= 0) {
    return;
  }

  char at[16];
  char len[16];
  long long pos = position(view, player);
  ctui_wm_mediaview_time(pos, at, sizeof at);
  int col = ctui_widget_puts_cut(self, comp, row, 0, at, self->w, view->dim_fg,
                                 view->bg);
  ctui_wm_mediaview_time(player->length, len, sizeof len);
  int text_len = (int)strlen(len);
  int bar = self->w - col - text_len - 2;

  if (bar < 3) {
    return;
  }

  int filled = (int)((double)bar * (double)pos / (double)player->length + 0.5);
  /* in a look: a progress bar (a new image only per chunk / pixel) */
  CTUI_LOOK_CONTROL level = {.kind = CTUI_LOOK_CTL_LEVEL,
                             .value = (int)(pos * 1000 / player->length),
                             .max = 1000};
  int drawn = ctui_drawn_or_text(self, comp, row, col + 1, &level, bar, NULL,
                                 bar, view->bar_fg, view->bg);

  for (int i = 0; i < bar && !drawn; i++) {
    ctui_widget_puts(self, comp, row, col + 1 + i, i < filled ? "━" : "─",
                     i < filled ? view->bar_fg : view->dim_fg, view->bg);
  }

  ctui_widget_puts_cut(self, comp, row, self->w - text_len, len, text_len,
                       view->dim_fg, view->bg);
}

void ctui_wm_mediaview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_MEDIAVIEW *view = self->widget_data;
  view->hit_count = 0;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  const CTUI_WM_MEDIAVIEW_PLAYER *player = ctui_wm_mediaview_shown(view);
  if (!player) {
    ctui_widget_puts_cut(self, comp, (self->h - 1) / 2 * (self->h < 3), 0,
                         view->empty, self->w, view->dim_fg, view->bg);
    return;
  }

  const char *title = player->title[0] ? player->title : player->identity;
  const char *sub = player->artist[0] ? player->artist : player->identity;

  if (self->h < 3) {
    int row = (self->h - 1) / 2;
    int col = put_buttons(self, comp, view, player, row, 0, 1) + 1;
    int w = ctui_widget_puts_cut(self, comp, row, col, title, self->w - col,
                                 view->fg, view->bg);

    if (player->can_raise) {
      add_hit(view, row, col, col + w, "raise");
    }

    col += w;
    if (player->artist[0] && col + 3 < self->w) {
      col += ctui_widget_puts_cut(self, comp, row, col, " – ", 3, view->dim_fg,
                                  view->bg);
      ctui_widget_puts_cut(self, comp, row, col, player->artist, self->w - col,
                           view->dim_fg, view->bg);
    }

    return;
  }

  /* "1/2" when the wheel has players to choose from */
  char which[16] = "";
  if (view->count > 1) {
    snprintf(which, sizeof which, " %d/%d", shown_index(view) + 1, view->count);
  }

  int len = (int)strlen(which);
  int w = ctui_widget_puts_cut(self, comp, 0, 0, title, self->w - len, view->fg,
                               view->bg);
  ctui_widget_puts_cut(self, comp, 0, self->w - len, which, len, view->dim_fg,
                       view->bg);
  int second_w = ctui_widget_puts_cut(self, comp, 1, 0, sub, self->w,
                                      view->dim_fg, view->bg);

  if (player->can_raise) {
    add_hit(view, 0, 0, w, "raise");
    add_hit(view, 1, 0, second_w, "raise");
  }

  int row = 2;
  if (self->h >= 4) {
    put_progress(self, comp, view, player, row++);
  }

  int gap = 3;
  int col = (self->w - buttons_width(gap)) / 2;

  put_buttons(self, comp, view, player, row, col < 0 ? 0 : col, gap);
}

int ctui_wm_mediaview_click(const CTUI_WM_MEDIAVIEW *view, int row, int col,
                            char *out, size_t cap) {
  const CTUI_WM_MEDIAVIEW_PLAYER *player = ctui_wm_mediaview_shown(view);
  for (int h = 0; player && h < view->hit_count; h++) {
    const CTUI_WM_MEDIAVIEW_HIT *hit = &view->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }

    CTUI_BUF buf = {0};
    ctui_buf_printf(
        &buf, "{\"cmd\":\"media\",\"action\":\"%s\",\"name\":", hit->action);
    ctui_json_quote(&buf, player->name);
    ctui_buf_add(&buf, "}", 1);

    return ctui_buf_move(&buf, out, cap);
  }

  return 0;
}

int ctui_wm_mediaview_cycle(CTUI_WM_MEDIAVIEW *view, int delta) {
  if (view->count < 2) {
    return 0;
  }

  int i =
      ((shown_index(view) + delta) % view->count + view->count) % view->count;
  free(view->pick);
  view->pick = strdup(view->players[i].name);

  return 1;
}

/* the click test as hover.h asks it */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_mediaview_click(data, row, col, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_MEDIAVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (ctui_wm_hover_motion(mouse)) {
    /* a button: the hand, it raised */
    return ctui_wm_hover_click(&view->hover, self, mouse, view, click_of);
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    return ctui_wm_mediaview_cycle(
        view, mouse->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0 &&
      ctui_wm_mediaview_click(view, mouse->row - self->y, mouse->col - self->x,
                              cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 0;
}

/* the progress row moves on by itself while playing */
static int handle_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_MEDIAVIEW *view = self->widget_data;
  const CTUI_WM_MEDIAVIEW_PLAYER *player = ctui_wm_mediaview_shown(view);

  return player && playing(player) && player->length > 0 && self->h >= 4;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_MEDIAVIEW *view = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_mediaview_clear(view);
    return 1;
  }

  return ctui_wm_mediaview_load(view, msg, mono_ms());
}

void ctui_wm_mediaview_setup(CTUI_WIDGET *self) {
  CTUI_WM_MEDIAVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "media", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_timer_register(1000, self, handle_tick);
  ctui_wm_hubconn_start(&view->conn);
}
