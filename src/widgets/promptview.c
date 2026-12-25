/* explicit_bzero() is a GNU/BSD extension, not C11 */
#define _GNU_SOURCE

#include "widgets/promptview.h"

#include "widgets/lookbits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* an answer's JSON: 4 fields of 511 bytes, each byte at worst a 6-byte
 * \u escape, plus the frame -- one allocation that never needs to grow */
#define ANSWER_CAP 16384

CTUI_WM_PROMPTVIEW ctui_wm_promptview_make(void) {
  return (CTUI_WM_PROMPTVIEW){.fg = CTUI_COLOR_DEFAULT,
                              .bg = CTUI_COLOR_DEFAULT,
                              .dim_fg = CTUI_COLOR_BLUE,
                              .title_fg = CTUI_COLOR_CYAN,
                              .error_fg = CTUI_COLOR_RED,
                              .sel_fg = CTUI_COLOR_BLACK,
                              .sel_bg = CTUI_COLOR_CYAN,
                              .max_lines = 20,
                              .conn = {.fd = -1}};
}

void ctui_wm_promptview_wipe(CTUI_WM_PROMPTVIEW *view) {
  for (int i = 0; i < CTUI_WM_PROMPT_MAX_FIELDS; i++) {
    explicit_bzero(view->fields[i].input, sizeof view->fields[i].input);
  }
}

void ctui_wm_promptview_wipe_buf(CTUI_BUF *buf) {
  if (buf->s) {
    explicit_bzero(buf->s, buf->cap);
    free(buf->s);
  }

  *buf = (CTUI_BUF){0};
}

static void copy(char *dst, size_t cap, const CTUI_JSON *value) {
  snprintf(dst, cap, "%s", ctui_json_str(value, ""));
}

int ctui_wm_promptview_load(CTUI_WM_PROMPTVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *part = ctui_json_get(msg, "prompt");
  if (!part) {
    return 0;
  }

  if (part->type != CTUI_JSON_OBJECT) {
    view->have = 0;
    ctui_wm_promptview_wipe(view);
    return 1;
  }

  unsigned id = ctui_json_uint(ctui_json_get(part, "id"), 0);
  int round = ctui_json_int(ctui_json_get(part, "round"), 0);
  int fresh = !view->have || id != view->id || round != view->round;

  if (fresh) {
    ctui_wm_promptview_wipe(view);
    view->field_count = 0;
    view->focus = 0;
    view->sent = 0;

    if (id != view->id) {
      view->reveal = 0;
    }
  }

  view->have = 1;
  view->id = id;
  view->round = round;
  copy(view->title, sizeof view->title, ctui_json_get(part, "title"));
  copy(view->text, sizeof view->text, ctui_json_get(part, "text"));
  copy(view->error, sizeof view->error, ctui_json_get(part, "error"));
  copy(view->accept, sizeof view->accept, ctui_json_get(part, "accept"));
  view->busy = ctui_json_bool(ctui_json_get(part, "busy"), 0);
  const CTUI_JSON *fields = ctui_json_get(part, "fields");
  int total = fields && fields->type == CTUI_JSON_ARRAY ? fields->count : 0;

  total = total < CTUI_WM_PROMPT_MAX_FIELDS ? total : CTUI_WM_PROMPT_MAX_FIELDS;
  for (int i = 0; i < total; i++) {
    const CTUI_JSON *item = &fields->items[i];
    CTUI_WM_PROMPTVIEW_FIELD *field = &view->fields[i];

    copy(field->label, sizeof field->label, ctui_json_get(item, "label"));
    field->secret = ctui_json_bool(ctui_json_get(item, "secret"), 0);

    if (i >= view->field_count) {
      /* new: starts with its given value */
      explicit_bzero(field->input, sizeof field->input);
      if (!field->secret) {
        copy(field->input, sizeof field->input, ctui_json_get(item, "value"));
      }
    }
  }

  for (int i = total; i < view->field_count; i++) {
    explicit_bzero(view->fields[i].input, sizeof view->fields[i].input);
  }

  view->field_count = total;
  if (view->focus >= total) {
    view->focus = total ? total - 1 : 0;
  }

  return 1;
}

/* --- layout --- */

/* the next line of *text_at wrapped at w columns (words kept whole where they
 * fit, '\n' breaks), into line; 0 when there's no more */
static int wrap_next(const char **text_at, int w, char *line, size_t cap) {
  const char *text = *text_at;
  if (!text || !*text) {
    return 0;
  }

  char para[1024];
  size_t len = strcspn(text, "\n");

  len = len < sizeof para - 1 ? len : sizeof para - 1;
  memcpy(para, text, len);
  para[len] = '\0';
  int width;
  size_t cut = w > 0 ? ctui_utf8_prefix(para, w, &width) : len;

  if (cut == 0 && len > 0) {
    /* not even one character fits: take it anyway */
    cut = ctui_utf8_cluster(para, len, NULL, NULL);
    cut = cut ? cut : 1;
  }

  if (cut < len) {
    /* break at the last blank that fits, if any */
    for (size_t i = cut; i > 0; i--) {
      if (para[i] == ' ') {
        cut = i;
        break;
      }
    }
  }

  size_t keep = cut;
  while (keep > 0 && para[keep - 1] == ' ') {
    keep--;
  }

  keep = keep < cap - 1 ? keep : cap - 1;
  memcpy(line, para, keep);
  line[keep] = '\0';
  text += cut;

  while (*text == ' ') {
    text++;
  }

  if (*text == '\n') {
    text++;
  }

  *text_at = text;
  return 1;
}

static int text_lines(const char *text, int w) {
  char line[1024];
  int count = 0;

  while (wrap_next(&text, w, line, sizeof line)) {
    count++;
  }

  return count;
}

int ctui_wm_promptview_height(const CTUI_WM_PROMPTVIEW *view, int w) {
  if (!view->have) {
    return 1;
  }

  int extra = view->field_count + (view->error[0] ? 1 : 0);
  /* title, text, a blank, [fields, error, a blank], buttons */
  return 1 + text_lines(view->text, w) + 1 + (extra ? extra + 1 : 0) + 1;
}

static int label_width(const CTUI_WM_PROMPTVIEW *view) {
  int line_w = 0;
  for (int i = 0; i < view->field_count; i++) {
    int w = ctui_utf8_width(view->fields[i].label);
    line_w = w > line_w ? w : line_w;
  }

  return line_w;
}

static int count_chars(const char *text) {
  int count = 0;
  for (; *text; text++) {
    count += ((unsigned char)*text & 0xc0) != 0x80;
  }

  return count;
}

/* a field's input as shown: dots for a hidden secret, and only its end
 * when it's wider than cols (the cursor sits at the end) */
static void render_input(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         int col, int cols, const CTUI_WM_PROMPTVIEW *view,
                         const CTUI_WM_PROMPTVIEW_FIELD *field, int focused) {
  int room = focused ? cols - 1 : cols;
  if (room <= 0) {
    return;
  }

  int w = 0;
  if (field->secret && !view->reveal) {
    int count = count_chars(field->input);
    count = count < room ? count : room;

    for (int i = 0; i < count; i++) {
      ctui_widget_puts(self, comp, row, col + i, "\xe2\x80\xa2", view->fg,
                       view->bg);
    }

    w = count;
  }

  else {
    const char *text = field->input;
    while (ctui_utf8_width(text) > room) {
      text += ctui_utf8_cluster(text, (size_t)-1, NULL, NULL);
    }

    w = ctui_widget_puts_cut(self, comp, row, col, text, room, view->fg,
                             view->bg);
  }

  if (focused) {
    ctui_widget_puts(self, comp, row, col + w, " ", view->sel_fg, view->sel_bg);
  }
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_PROMPTVIEW *view);

void ctui_wm_promptview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_PROMPTVIEW *view = self->widget_data;
  ctui_drawn_under_begin(&view->under);
  render(self, comp, view);
  ctui_drawn_under_end(&view->under);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_PROMPTVIEW *view) {
  view->field_row = view->button_row = -1;
  if (!view->have || self->w < 4 || self->h < 1) {
    return;
  }

  int w = self->w;
  int row = 0;
  ctui_widget_puts_cut(self, comp, row++, 0, view->title, w, view->title_fg,
                       view->bg);
  const char *text = view->text;
  char line[1024];

  while (row < self->h && wrap_next(&text, w, line, sizeof line)) {
    ctui_widget_puts_cut(self, comp, row++, 0, line, w, view->fg, view->bg);
  }

  row++;
  int width = label_width(view);

  view->field_row = row;
  for (int i = 0; i < view->field_count && row < self->h; i++, row++) {
    const CTUI_WM_PROMPTVIEW_FIELD *field = &view->fields[i];
    ctui_widget_puts_cut(self, comp, row, 0, field->label, w, view->dim_fg,
                         view->bg);
    /* in a look a sunken field, the text a column in from its edge */
    int sunk =
        ctui_wm_look_field(&view->under, self, row, width + 1, w - width - 1);

    render_input(self, comp, row, width + 2, w - width - 2 - sunk, view, field,
                 i == view->focus && !view->busy && !view->sent);
  }

  if (view->error[0] && row < self->h) {
    ctui_widget_puts_cut(self, comp, row++, 0, view->error, w, view->error_fg,
                         view->bg);
  }

  if (view->field_count || view->error[0]) {
    row++;
  }

  if (row >= self->h) {
    row = self->h - 1; /* too short: the buttons win */
  }

  view->button_row = row;

  /* " Connect "  " Cancel "            Enter · Esc · ctrl+r shows */
  int col = 0;
  char label[80];

  view->accept_from = view->accept_to = -1;
  if (view->busy || view->sent) {
    col += ctui_widget_puts_cut(self, comp, row, col, "Checking\xe2\x80\xa6", w,
                                view->dim_fg, view->bg);
  }

  else {
    snprintf(label, sizeof label, " %s ", view->accept);
    view->accept_from = col;
    /* in a look raised buttons, the default one with 95's focus mark */
    int lw2 = ctui_utf8_width(label);
    int raised = ctui_wm_look_button(
        &view->under, self, row, col, lw2 < w - col ? lw2 : w - col,
        CTUI_LOOK_CTL_FOCUSED |
            (ctui_wm_hover_on(&view->hover, row, col, col + lw2)
                 ? CTUI_LOOK_CTL_HOVER
                 : 0));

    col += ctui_widget_puts_cut(self, comp, row, col, label, w - col,
                                raised ? view->fg : view->sel_fg,
                                raised ? view->bg : view->sel_bg);
    view->accept_to = col;
  }

  col += 2;
  view->cancel_from = col;
  ctui_wm_look_button(&view->under, self, row, col, 8 < w - col ? 8 : w - col,
                      ctui_wm_hover_on(&view->hover, row, col, col + 8)
                          ? CTUI_LOOK_CTL_HOVER
                          : 0); /* " Cancel " */
  col += ctui_widget_puts_cut(self, comp, row, col, " Cancel ", w - col,
                              view->fg, view->bg);
  view->cancel_to = col;
  int secrets = 0;

  for (int i = 0; i < view->field_count; i++) {
    secrets |= view->fields[i].secret;
  }

  const char *hint = secrets ? (view->reveal ? "Enter \xc2\xb7 Esc \xc2\xb7 "
                                               "ctrl+r hides"
                                             : "Enter \xc2\xb7 Esc \xc2\xb7 "
                                               "ctrl+r shows")
                             : "Enter \xc2\xb7 Esc";
  int half_w = ctui_utf8_width(hint);

  if (col + 2 + half_w <= w) {
    ctui_widget_puts_cut(self, comp, row, w - half_w, hint, half_w,
                         view->dim_fg, view->bg);
  }
}

/* --- input --- */

static void cancel_msg(CTUI_WM_PROMPTVIEW *view, CTUI_BUF *out) {
  ctui_buf_printf(out,
                  "{\"cmd\":\"prompt\",\"action\":\"cancel\","
                  "\"id\":%u}",
                  view->id);
  view->sent = 1;
  ctui_wm_promptview_wipe(view);
}

static void answer_msg(CTUI_WM_PROMPTVIEW *view, CTUI_BUF *out) {
  out->s = malloc(ANSWER_CAP);
  out->cap = ANSWER_CAP;
  out->len = 0;
  out->s[0] = '\0';
  ctui_buf_printf(out,
                  "{\"cmd\":\"prompt\",\"action\":\"answer\","
                  "\"id\":%u,\"round\":%d,\"values\":[",
                  view->id, view->round);

  for (int i = 0; i < view->field_count; i++) {
    if (i) {
      ctui_buf_add(out, ",", 1);
    }

    ctui_json_quote(out, view->fields[i].input);
  }

  ctui_buf_add(out, "]}", 2);
  view->sent = 1;
  ctui_wm_promptview_wipe(view);
}

static size_t prev_char(const char *text, size_t at) {
  while (at > 0 && ((unsigned char)text[--at] & 0xc0) == 0x80) {
  }

  return at;
}

int ctui_wm_promptview_key(CTUI_WM_PROMPTVIEW *view,
                           const CTUI_KEYPRESS_EVENT_DATA *keypress,
                           CTUI_BUF *out) {
  if (!view->have) {
    return 0;
  }

  if (keypress->type == CTUI_KEY_ESC ||
      (keypress->type == CTUI_KEY_CHAR && keypress->ch == 0x03)) {
    cancel_msg(view, out);
    return CTUI_WM_PROMPTVIEW_SEND | CTUI_WM_PROMPTVIEW_REDRAW;
  }

  if (view->busy || view->sent) {
    return 0;
  }

  int count = view->field_count;
  switch (keypress->type) {
  case CTUI_KEY_TAB:
  case CTUI_KEY_DOWN:
    if (count > 1) {
      view->focus = (view->focus + 1) % count;
      return CTUI_WM_PROMPTVIEW_REDRAW;
    }

    return 0;
  case CTUI_KEY_BACKTAB:
  case CTUI_KEY_UP:
    if (count > 1) {
      view->focus = (view->focus + count - 1) % count;
      return CTUI_WM_PROMPTVIEW_REDRAW;
    }

    return 0;
  case CTUI_KEY_ENTER:
    if (view->focus < count - 1) {
      view->focus++;
      return CTUI_WM_PROMPTVIEW_REDRAW;
    }

    answer_msg(view, out);
    return CTUI_WM_PROMPTVIEW_SEND | CTUI_WM_PROMPTVIEW_REDRAW;
  case CTUI_KEY_CHAR:
    break;
  default:
    return 0;
  }

  uint32_t ch = keypress->ch;
  if (ch == 0x12) {
    /* ctrl+r */
    view->reveal = !view->reveal;
    return CTUI_WM_PROMPTVIEW_REDRAW;
  }

  if (!count) {
    return 0;
  }

  char *in = view->fields[view->focus].input;
  size_t len = strlen(in);

  if (ch == 0x7f || ch == 0x08) {
    size_t at = prev_char(in, len);
    explicit_bzero(in + at, len - at);
  }

  else if (ch == 0x15) {
    /* ctrl+u */
    explicit_bzero(in, len);
  }

  else if (ch == 0x17) {
    /* ctrl+w: back over blanks, then a word */
    size_t at = len;
    while (at > 0 && in[at - 1] == ' ') {
      at--;
    }

    while (at > 0 && in[at - 1] != ' ') {
      at--;
    }

    explicit_bzero(in + at, len - at);
  }

  else if (ch >= 0x20 && !(keypress->mods & CTUI_MOD_ALT)) {
    char enc[8];
    int char_len = ctui_utf8_encode(ch, enc);

    if (char_len <= 0 ||
        len + (size_t)char_len + 1 > sizeof view->fields[0].input) {
      return 0;
    }

    memcpy(in + len, enc, (size_t)char_len);
    in[len + (size_t)char_len] = '\0';
    explicit_bzero(enc, sizeof enc);
  }

  else {
    return 0;
  }

  return CTUI_WM_PROMPTVIEW_REDRAW;
}

int ctui_wm_promptview_click(CTUI_WM_PROMPTVIEW *view, int row, int col,
                             CTUI_BUF *out) {
  if (!view->have) {
    return 0;
  }

  if (row == view->button_row) {
    if (col >= view->cancel_from && col < view->cancel_to) {
      cancel_msg(view, out);
      return CTUI_WM_PROMPTVIEW_SEND | CTUI_WM_PROMPTVIEW_REDRAW;
    }

    if (col >= view->accept_from && col < view->accept_to && !view->busy &&
        !view->sent) {
      answer_msg(view, out);
      return CTUI_WM_PROMPTVIEW_SEND | CTUI_WM_PROMPTVIEW_REDRAW;
    }

    return 0;
  }

  int i = row - view->field_row;
  if (view->field_row >= 0 && i >= 0 && i < view->field_count &&
      i != view->focus) {
    view->focus = i;
    return CTUI_WM_PROMPTVIEW_REDRAW;
  }

  return 0;
}

/* --- running it --- */

static void act(CTUI_WM_PROMPTVIEW *view, int what, CTUI_BUF *out) {
  if (what & CTUI_WM_PROMPTVIEW_SEND) {
    ctui_logf(E_INF, "[CTUI_WM:PROMPT] - prompt %u: %s @ tick %d\n", view->id,
              strstr(out->s, "\"cancel\"") ? "cancel" : "answer",
              ctui_tick_advance());
    ctui_wm_hubconn_send(&view->conn, out->s);
  }

  ctui_wm_promptview_wipe_buf(out);
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_PROMPTVIEW *view = self->widget_data;
  CTUI_BUF out = {0};
  int what = ctui_wm_promptview_key(view, event->event_data, &out);

  act(view, what, &out);
  return what != 0;
}

/* the pointer moved, no button held: a button lit with the hand, the
 * I-beam over a field; 1 if the lit one changed */
static int hover(CTUI_WM_PROMPTVIEW *view, const CTUI_WIDGET *self,
                 const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (!view->have || !ctui_widget_contains(self, mouse->row, mouse->col)) {
    return ctui_wm_hover_follow(&view->hover, -1, -1, 0, NULL);
  }

  int row = mouse->row - self->y;
  int col = mouse->col - self->x;
  int i = row - view->field_row;
  unsigned long key = 0;
  const char *shape = NULL;

  if (row == view->button_row && col >= view->accept_from &&
      col < view->accept_to) {
    key = 1;
  }

  else if (row == view->button_row && col >= view->cancel_from &&
           col < view->cancel_to) {
    key = 2;
  }

  else if (view->field_row >= 0 && i >= 0 && i < view->field_count) {
    shape = "text";
  }

  return ctui_wm_hover_follow(&view->hover, row, col, key,
                              key ? "pointer" : shape);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_PROMPTVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (ctui_wm_hover_motion(mouse)) {
    return hover(view, self, mouse);
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button ||
      !ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  CTUI_BUF out = {0};
  int what = ctui_wm_promptview_click(view, mouse->row - self->y,
                                      mouse->col - self->x, &out);

  act(view, what, &out);
  return what != 0;
}

/* fit the panel to the prompt (async: the new size comes as a SIGWINCH) */
static void fit(CTUI_WIDGET *self, CTUI_WM_PROMPTVIEW *view) {
  int lines = ctui_wm_promptview_height(view, self->w);
  lines = lines < view->max_lines ? lines : view->max_lines;
  lines += view->frame_lines;

  if (lines != view->panel_lines && ctui_wm_panel_mine(&view->kitty)) {
    char setting[32];
    snprintf(setting, sizeof setting, "lines=%d", lines);
    const char *settings[] = {setting, NULL};

    if (ctui_wm_panel_set(&view->kitty, settings) == 0) {
      view->panel_lines = lines;
    }
  }
}

static void quit(CTUI_WM_PROMPTVIEW *view, const char *why) {
  ctui_logf(E_INF, "[CTUI_WM:PROMPT] - popup closing (%s) @ tick %d\n", why,
            ctui_tick_advance());
  ctui_wm_promptview_wipe(view);
  ctui_app_quit();
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WIDGET *self = conn->widget;
  CTUI_WM_PROMPTVIEW *view = self->widget_data;

  if (!msg) {
    quit(view, "the supervisor's gone"); /* nobody to answer */
    return 0;
  }

  if (!ctui_wm_promptview_load(view, msg)) {
    return 0;
  }

  if (!view->have) {
    quit(view, "nothing left to ask");
    return 0;
  }

  fit(self, view);
  return 1;
}

void ctui_wm_promptview_setup(CTUI_WIDGET *self) {
  CTUI_WM_PROMPTVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "prompt", .widget = self, .on_message = on_message};
  ctui_wm_kitty_from_env(&view->kitty);
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&view->conn);

  if (!ctui_wm_hubconn_connected(&view->conn)) {
    ctui_app_quit();
  }
}
