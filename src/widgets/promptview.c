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

void ctui_wm_promptview_wipe(CTUI_WM_PROMPTVIEW *pv) {
  for (int i = 0; i < CTUI_WM_PROMPT_MAX_FIELDS; i++) {
    explicit_bzero(pv->fields[i].input, sizeof pv->fields[i].input);
  }
}

void ctui_wm_promptview_wipe_buf(CTUI_BUF *b) {
  if (b->s) {
    explicit_bzero(b->s, b->cap);
    free(b->s);
  }
  *b = (CTUI_BUF){0};
}

static void copy(char *dst, size_t cap, const CTUI_JSON *v) {
  snprintf(dst, cap, "%s", ctui_json_str(v, ""));
}

int ctui_wm_promptview_load(CTUI_WM_PROMPTVIEW *pv, const CTUI_JSON *msg) {
  const CTUI_JSON *p = ctui_json_get(msg, "prompt");
  if (!p) {
    return 0;
  }
  if (p->type != CTUI_JSON_OBJECT) {
    pv->have = 0;
    ctui_wm_promptview_wipe(pv);
    return 1;
  }
  unsigned id = ctui_json_uint(ctui_json_get(p, "id"), 0);
  int round = ctui_json_int(ctui_json_get(p, "round"), 0);
  int fresh = !pv->have || id != pv->id || round != pv->round;
  if (fresh) {
    ctui_wm_promptview_wipe(pv);
    pv->field_count = 0;
    pv->focus = 0;
    pv->sent = 0;
    if (id != pv->id) {
      pv->reveal = 0;
    }
  }
  pv->have = 1;
  pv->id = id;
  pv->round = round;
  copy(pv->title, sizeof pv->title, ctui_json_get(p, "title"));
  copy(pv->text, sizeof pv->text, ctui_json_get(p, "text"));
  copy(pv->error, sizeof pv->error, ctui_json_get(p, "error"));
  copy(pv->accept, sizeof pv->accept, ctui_json_get(p, "accept"));
  pv->busy = ctui_json_bool(ctui_json_get(p, "busy"), 0);
  const CTUI_JSON *fields = ctui_json_get(p, "fields");
  int n = fields && fields->type == CTUI_JSON_ARRAY ? fields->count : 0;
  n = n < CTUI_WM_PROMPT_MAX_FIELDS ? n : CTUI_WM_PROMPT_MAX_FIELDS;
  for (int i = 0; i < n; i++) {
    const CTUI_JSON *f = &fields->items[i];
    CTUI_WM_PROMPTVIEW_FIELD *pf = &pv->fields[i];
    copy(pf->label, sizeof pf->label, ctui_json_get(f, "label"));
    pf->secret = ctui_json_bool(ctui_json_get(f, "secret"), 0);
    if (i >= pv->field_count) { /* new: starts with its given value */
      explicit_bzero(pf->input, sizeof pf->input);
      if (!pf->secret) {
        copy(pf->input, sizeof pf->input, ctui_json_get(f, "value"));
      }
    }
  }
  for (int i = n; i < pv->field_count; i++) {
    explicit_bzero(pv->fields[i].input, sizeof pv->fields[i].input);
  }
  pv->field_count = n;
  if (pv->focus >= n) {
    pv->focus = n ? n - 1 : 0;
  }
  return 1;
}

/* --- layout --- */

/* the next line of *sp wrapped at w columns (words kept whole where they
 * fit, '\n' breaks), into line; 0 when there's no more */
static int wrap_next(const char **sp, int w, char *line, size_t cap) {
  const char *s = *sp;
  if (!s || !*s) {
    return 0;
  }
  char para[1024];
  size_t pn = strcspn(s, "\n");
  pn = pn < sizeof para - 1 ? pn : sizeof para - 1;
  memcpy(para, s, pn);
  para[pn] = '\0';
  int width;
  size_t n = w > 0 ? ctui_utf8_prefix(para, w, &width) : pn;
  if (n == 0 && pn > 0) { /* not even one character fits: take it anyway */
    n = ctui_utf8_cluster(para, pn, NULL, NULL);
    n = n ? n : 1;
  }
  if (n < pn) { /* break at the last blank that fits, if any */
    for (size_t i = n; i > 0; i--) {
      if (para[i] == ' ') {
        n = i;
        break;
      }
    }
  }
  size_t keep = n;
  while (keep > 0 && para[keep - 1] == ' ') {
    keep--;
  }
  keep = keep < cap - 1 ? keep : cap - 1;
  memcpy(line, para, keep);
  line[keep] = '\0';
  s += n;
  while (*s == ' ') {
    s++;
  }
  if (*s == '\n') {
    s++;
  }
  *sp = s;
  return 1;
}

static int text_lines(const char *text, int w) {
  char line[1024];
  int n = 0;
  while (wrap_next(&text, w, line, sizeof line)) {
    n++;
  }
  return n;
}

int ctui_wm_promptview_height(const CTUI_WM_PROMPTVIEW *pv, int w) {
  if (!pv->have) {
    return 1;
  }
  int extra = pv->field_count + (pv->error[0] ? 1 : 0);
  /* title, text, a blank, [fields, error, a blank], buttons */
  return 1 + text_lines(pv->text, w) + 1 + (extra ? extra + 1 : 0) + 1;
}

static int label_width(const CTUI_WM_PROMPTVIEW *pv) {
  int lw = 0;
  for (int i = 0; i < pv->field_count; i++) {
    int w = ctui_utf8_width(pv->fields[i].label);
    lw = w > lw ? w : lw;
  }
  return lw;
}

static int count_chars(const char *s) {
  int n = 0;
  for (; *s; s++) {
    n += ((unsigned char)*s & 0xc0) != 0x80;
  }
  return n;
}

/* a field's input as shown: dots for a hidden secret, and only its end
 * when it's wider than cols (the cursor sits at the end) */
static void render_input(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         int col, int cols, const CTUI_WM_PROMPTVIEW *pv,
                         const CTUI_WM_PROMPTVIEW_FIELD *f, int focused) {
  int room = focused ? cols - 1 : cols;
  if (room <= 0) {
    return;
  }
  int w = 0;
  if (f->secret && !pv->reveal) {
    int n = count_chars(f->input);
    n = n < room ? n : room;
    for (int i = 0; i < n; i++) {
      ctui_widget_puts(self, comp, row, col + i, "\xe2\x80\xa2", pv->fg,
                       pv->bg);
    }
    w = n;
  } else {
    const char *s = f->input;
    while (ctui_utf8_width(s) > room) {
      s += ctui_utf8_cluster(s, (size_t)-1, NULL, NULL);
    }
    w = ctui_widget_puts_cut(self, comp, row, col, s, room, pv->fg, pv->bg);
  }
  if (focused) {
    ctui_widget_puts(self, comp, row, col + w, " ", pv->sel_fg, pv->sel_bg);
  }
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_PROMPTVIEW *pv);

void ctui_wm_promptview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_PROMPTVIEW *pv = self->widget_data;
  ctui_drawn_under_begin(&pv->under);
  render(self, comp, pv);
  ctui_drawn_under_end(&pv->under);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_PROMPTVIEW *pv) {
  pv->field_row = pv->button_row = -1;
  if (!pv->have || self->w < 4 || self->h < 1) {
    return;
  }
  int w = self->w, row = 0;
  ctui_widget_puts_cut(self, comp, row++, 0, pv->title, w, pv->title_fg,
                       pv->bg);
  const char *text = pv->text;
  char line[1024];
  while (row < self->h && wrap_next(&text, w, line, sizeof line)) {
    ctui_widget_puts_cut(self, comp, row++, 0, line, w, pv->fg, pv->bg);
  }
  row++;
  int lw = label_width(pv);
  pv->field_row = row;
  for (int i = 0; i < pv->field_count && row < self->h; i++, row++) {
    const CTUI_WM_PROMPTVIEW_FIELD *f = &pv->fields[i];
    ctui_widget_puts_cut(self, comp, row, 0, f->label, w, pv->dim_fg, pv->bg);
    /* in a look a sunken field, the text a column in from its edge */
    int sunk = ctui_wm_look_field(&pv->under, self, row, lw + 1, w - lw - 1);
    render_input(self, comp, row, lw + 2, w - lw - 2 - sunk, pv, f,
                 i == pv->focus && !pv->busy && !pv->sent);
  }
  if (pv->error[0] && row < self->h) {
    ctui_widget_puts_cut(self, comp, row++, 0, pv->error, w, pv->error_fg,
                         pv->bg);
  }
  if (pv->field_count || pv->error[0]) {
    row++;
  }
  if (row >= self->h) {
    row = self->h - 1; /* too short: the buttons win */
  }
  pv->button_row = row;

  /* " Connect "  " Cancel "            Enter · Esc · ctrl+r shows */
  int col = 0;
  char label[80];
  pv->accept_from = pv->accept_to = -1;
  if (pv->busy || pv->sent) {
    col += ctui_widget_puts_cut(self, comp, row, col, "Checking\xe2\x80\xa6", w,
                                pv->dim_fg, pv->bg);
  } else {
    snprintf(label, sizeof label, " %s ", pv->accept);
    pv->accept_from = col;
    /* in a look raised buttons, the default one with 95's focus mark */
    int lw2 = ctui_utf8_width(label);
    int raised = ctui_wm_look_button(
        &pv->under, self, row, col, lw2 < w - col ? lw2 : w - col,
        CTUI_LOOK_CTL_FOCUSED |
            (ctui_wm_hover_on(&pv->hover, row, col, col + lw2)
                 ? CTUI_LOOK_CTL_HOVER
                 : 0));
    col += ctui_widget_puts_cut(self, comp, row, col, label, w - col,
                                raised ? pv->fg : pv->sel_fg,
                                raised ? pv->bg : pv->sel_bg);
    pv->accept_to = col;
  }
  col += 2;
  pv->cancel_from = col;
  ctui_wm_look_button(&pv->under, self, row, col, 8 < w - col ? 8 : w - col,
                      ctui_wm_hover_on(&pv->hover, row, col, col + 8)
                          ? CTUI_LOOK_CTL_HOVER
                          : 0); /* " Cancel " */
  col += ctui_widget_puts_cut(self, comp, row, col, " Cancel ", w - col, pv->fg,
                              pv->bg);
  pv->cancel_to = col;
  int secrets = 0;
  for (int i = 0; i < pv->field_count; i++) {
    secrets |= pv->fields[i].secret;
  }
  const char *hint = secrets ? (pv->reveal ? "Enter \xc2\xb7 Esc \xc2\xb7 "
                                             "ctrl+r hides"
                                           : "Enter \xc2\xb7 Esc \xc2\xb7 "
                                             "ctrl+r shows")
                             : "Enter \xc2\xb7 Esc";
  int hw = ctui_utf8_width(hint);
  if (col + 2 + hw <= w) {
    ctui_widget_puts_cut(self, comp, row, w - hw, hint, hw, pv->dim_fg, pv->bg);
  }
}

/* --- input --- */

static void cancel_msg(CTUI_WM_PROMPTVIEW *pv, CTUI_BUF *out) {
  ctui_buf_printf(out,
                  "{\"cmd\":\"prompt\",\"action\":\"cancel\","
                  "\"id\":%u}",
                  pv->id);
  pv->sent = 1;
  ctui_wm_promptview_wipe(pv);
}

static void answer_msg(CTUI_WM_PROMPTVIEW *pv, CTUI_BUF *out) {
  out->s = malloc(ANSWER_CAP);
  out->cap = ANSWER_CAP;
  out->len = 0;
  out->s[0] = '\0';
  ctui_buf_printf(out,
                  "{\"cmd\":\"prompt\",\"action\":\"answer\","
                  "\"id\":%u,\"round\":%d,\"values\":[",
                  pv->id, pv->round);
  for (int i = 0; i < pv->field_count; i++) {
    if (i) {
      ctui_buf_add(out, ",", 1);
    }
    ctui_json_quote(out, pv->fields[i].input);
  }
  ctui_buf_add(out, "]}", 2);
  pv->sent = 1;
  ctui_wm_promptview_wipe(pv);
}

static size_t prev_char(const char *s, size_t at) {
  while (at > 0 && ((unsigned char)s[--at] & 0xc0) == 0x80) {
  }
  return at;
}

int ctui_wm_promptview_key(CTUI_WM_PROMPTVIEW *pv,
                           const CTUI_KEYPRESS_EVENT_DATA *kp, CTUI_BUF *out) {
  if (!pv->have) {
    return 0;
  }
  if (kp->type == CTUI_KEY_ESC ||
      (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03)) {
    cancel_msg(pv, out);
    return CTUI_WM_PROMPTVIEW_SEND | CTUI_WM_PROMPTVIEW_REDRAW;
  }
  if (pv->busy || pv->sent) {
    return 0;
  }
  int n = pv->field_count;
  switch (kp->type) {
  case CTUI_KEY_TAB:
  case CTUI_KEY_DOWN:
    if (n > 1) {
      pv->focus = (pv->focus + 1) % n;
      return CTUI_WM_PROMPTVIEW_REDRAW;
    }
    return 0;
  case CTUI_KEY_BACKTAB:
  case CTUI_KEY_UP:
    if (n > 1) {
      pv->focus = (pv->focus + n - 1) % n;
      return CTUI_WM_PROMPTVIEW_REDRAW;
    }
    return 0;
  case CTUI_KEY_ENTER:
    if (pv->focus < n - 1) {
      pv->focus++;
      return CTUI_WM_PROMPTVIEW_REDRAW;
    }
    answer_msg(pv, out);
    return CTUI_WM_PROMPTVIEW_SEND | CTUI_WM_PROMPTVIEW_REDRAW;
  case CTUI_KEY_CHAR:
    break;
  default:
    return 0;
  }
  uint32_t ch = kp->ch;
  if (ch == 0x12) { /* ctrl+r */
    pv->reveal = !pv->reveal;
    return CTUI_WM_PROMPTVIEW_REDRAW;
  }
  if (!n) {
    return 0;
  }
  char *in = pv->fields[pv->focus].input;
  size_t len = strlen(in);
  if (ch == 0x7f || ch == 0x08) {
    size_t at = prev_char(in, len);
    explicit_bzero(in + at, len - at);
  } else if (ch == 0x15) { /* ctrl+u */
    explicit_bzero(in, len);
  } else if (ch == 0x17) { /* ctrl+w: back over blanks, then a word */
    size_t at = len;
    while (at > 0 && in[at - 1] == ' ') {
      at--;
    }
    while (at > 0 && in[at - 1] != ' ') {
      at--;
    }
    explicit_bzero(in + at, len - at);
  } else if (ch >= 0x20 && !(kp->mods & CTUI_MOD_ALT)) {
    char enc[8];
    int k = ctui_utf8_encode(ch, enc);
    if (k <= 0 || len + (size_t)k + 1 > sizeof pv->fields[0].input) {
      return 0;
    }
    memcpy(in + len, enc, (size_t)k);
    in[len + (size_t)k] = '\0';
    explicit_bzero(enc, sizeof enc);
  } else {
    return 0;
  }
  return CTUI_WM_PROMPTVIEW_REDRAW;
}

int ctui_wm_promptview_click(CTUI_WM_PROMPTVIEW *pv, int row, int col,
                             CTUI_BUF *out) {
  if (!pv->have) {
    return 0;
  }
  if (row == pv->button_row) {
    if (col >= pv->cancel_from && col < pv->cancel_to) {
      cancel_msg(pv, out);
      return CTUI_WM_PROMPTVIEW_SEND | CTUI_WM_PROMPTVIEW_REDRAW;
    }
    if (col >= pv->accept_from && col < pv->accept_to && !pv->busy &&
        !pv->sent) {
      answer_msg(pv, out);
      return CTUI_WM_PROMPTVIEW_SEND | CTUI_WM_PROMPTVIEW_REDRAW;
    }
    return 0;
  }
  int i = row - pv->field_row;
  if (pv->field_row >= 0 && i >= 0 && i < pv->field_count && i != pv->focus) {
    pv->focus = i;
    return CTUI_WM_PROMPTVIEW_REDRAW;
  }
  return 0;
}

/* --- running it --- */

static void act(CTUI_WM_PROMPTVIEW *pv, int what, CTUI_BUF *out) {
  if (what & CTUI_WM_PROMPTVIEW_SEND) {
    ctui_logf(E_INF, "[CTUI_WM:PROMPT] - prompt %u: %s @ tick %d\n", pv->id,
              strstr(out->s, "\"cancel\"") ? "cancel" : "answer",
              ctui_tick_advance());
    ctui_wm_hubconn_send(&pv->conn, out->s);
  }
  ctui_wm_promptview_wipe_buf(out);
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_PROMPTVIEW *pv = self->widget_data;
  CTUI_BUF out = {0};
  int what = ctui_wm_promptview_key(pv, ev->event_data, &out);
  act(pv, what, &out);
  return what != 0;
}

/* the pointer moved, no button held: a button lit with the hand, the
 * I-beam over a field; 1 if the lit one changed */
static int hover(CTUI_WM_PROMPTVIEW *pv, const CTUI_WIDGET *self,
                 const CTUI_MOUSE_EVENT_DATA *m) {
  if (!pv->have || !ctui_widget_contains(self, m->row, m->col)) {
    return ctui_wm_hover_follow(&pv->hover, -1, -1, 0, NULL);
  }
  int row = m->row - self->y, col = m->col - self->x;
  int i = row - pv->field_row;
  unsigned long key = 0;
  const char *shape = NULL;
  if (row == pv->button_row && col >= pv->accept_from && col < pv->accept_to) {
    key = 1;
  } else if (row == pv->button_row && col >= pv->cancel_from &&
             col < pv->cancel_to) {
    key = 2;
  } else if (pv->field_row >= 0 && i >= 0 && i < pv->field_count) {
    shape = "text";
  }
  return ctui_wm_hover_follow(&pv->hover, row, col, key,
                              key ? "pointer" : shape);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_PROMPTVIEW *pv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (ctui_wm_hover_motion(m)) {
    return hover(pv, self, m);
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button ||
      !ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  CTUI_BUF out = {0};
  int what =
      ctui_wm_promptview_click(pv, m->row - self->y, m->col - self->x, &out);
  act(pv, what, &out);
  return what != 0;
}

/* fit the panel to the prompt (async: the new size comes as a SIGWINCH) */
static void fit(CTUI_WIDGET *self, CTUI_WM_PROMPTVIEW *pv) {
  int lines = ctui_wm_promptview_height(pv, self->w);
  lines = lines < pv->max_lines ? lines : pv->max_lines;
  lines += pv->frame_lines;
  if (lines != pv->panel_lines && pv->kitty.self_id) {
    char setting[32];
    snprintf(setting, sizeof setting, "lines=%d", lines);
    const char *settings[] = {setting, NULL};
    if (ctui_wm_kitty_panel_set(&pv->kitty, pv->kitty.self_id, settings) == 0) {
      pv->panel_lines = lines;
    }
  }
}

static void quit(CTUI_WM_PROMPTVIEW *pv, const char *why) {
  ctui_logf(E_INF, "[CTUI_WM:PROMPT] - popup closing (%s) @ tick %d\n", why,
            ctui_tick_advance());
  ctui_wm_promptview_wipe(pv);
  ctui_app_quit();
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WIDGET *self = conn->widget;
  CTUI_WM_PROMPTVIEW *pv = self->widget_data;
  if (!msg) {
    quit(pv, "the supervisor's gone"); /* nobody to answer */
    return 0;
  }
  if (!ctui_wm_promptview_load(pv, msg)) {
    return 0;
  }
  if (!pv->have) {
    quit(pv, "nothing left to ask");
    return 0;
  }
  fit(self, pv);
  return 1;
}

void ctui_wm_promptview_setup(CTUI_WIDGET *self) {
  CTUI_WM_PROMPTVIEW *pv = self->widget_data;
  pv->conn = (CTUI_WM_HUBCONN){
      .role = "prompt", .widget = self, .on_message = on_message};
  ctui_wm_kitty_from_env(&pv->kitty);
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&pv->conn);
  if (!ctui_wm_hubconn_connected(&pv->conn)) {
    ctui_app_quit();
  }
}
