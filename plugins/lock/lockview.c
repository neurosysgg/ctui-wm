/* explicit_bzero() is BSD/glibc: not C11 */
#define _DEFAULT_SOURCE

#include "lockview.h"

#include <stdio.h>
#include <string.h>

/* 5x7 digits, a row per byte, bit 4 = leftmost */
static const unsigned char DIGITS[10][7] = {
    {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e},
    {0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e},
    {0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f},
    {0x1e, 0x01, 0x01, 0x0e, 0x01, 0x01, 0x1e},
    {0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02},
    {0x1f, 0x10, 0x1e, 0x01, 0x01, 0x11, 0x0e},
    {0x0e, 0x10, 0x10, 0x1e, 0x11, 0x11, 0x0e},
    {0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e},
    {0x0e, 0x11, 0x11, 0x0f, 0x01, 0x01, 0x0e},
};
#define GLYPH_H 7

/* a big character's width in digit pixels (0 = not drawn), and its rows */
static int big_glyph(char ch, const unsigned char **rows) {
  static const unsigned char COLON[7] = {0, 0, 1, 0, 1, 0, 0};
  if (ch >= '0' && ch <= '9') {
    *rows = DIGITS[ch - '0'];
    return 5;
  }

  *rows = ch == ':' ? COLON : NULL;
  return ch == ':' ? 1 : ch == ' ' ? 3 : 0;
}

/* the text's width in digit pixels, a pixel's gap between characters */
static int big_width(const char *text) {
  int w = 0;
  for (const char *cur = text; *cur; cur++) {
    const unsigned char *rows;
    int gw = big_glyph(*cur, &rows);

    if (gw) {
      w += (w ? 1 : 0) + gw;
    }
  }

  return w;
}

/* a digit pixel is `scale` columns wide and `scale` half-rows tall (a cell is
 * about twice as tall as it is wide) */
int ctui_wm_lockview_big_size(const char *text, int cols, int rows, int *w,
                              int *h) {
  int width = big_width(text);
  int scale = 0;

  while (width && (scale + 1) * width <= cols &&
         ((scale + 1) * GLYPH_H + 1) / 2 <= rows) {
    scale++;
  }

  *w = scale * width;
  *h = (scale * GLYPH_H + 1) / 2;
  return scale;
}

static int big_pixel(const char *text, int scale, int x, int y) {
  int at = 0;
  for (const char *cur = text; *cur; cur++) {
    const unsigned char *rows;
    int gw = big_glyph(*cur, &rows);

    if (!gw) {
      continue;
    }

    at += at ? scale : 0;
    if (x < at + gw * scale) {
      if (x < at || !rows) {
        return 0;
      }

      int grid_x = (x - at) / scale;
      int glyph_y = y / scale;
      return glyph_y < GLYPH_H && rows[glyph_y] >> (gw - 1 - grid_x) & 1;
    }

    at += gw * scale;
  }

  return 0;
}

static void draw_big(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                     const char *text, int scale, int w, int h,
                     unsigned char fg, unsigned char bg) {
  for (int r = 0; r < h; r++) {
    for (int c = 0; c < w; c++) {
      int top = big_pixel(text, scale, c, 2 * r);
      int bottom = big_pixel(text, scale, c, 2 * r + 1);
      uint32_t ch = top && bottom ? 0x2588
                    : top         ? 0x2580
                    : bottom      ? 0x2584
                                  : ' ';

      ctui_widget_putc(self, comp, row + r, col + c, ch, fg, bg);
    }
  }
}

CTUI_WM_LOCKVIEW ctui_wm_lockview_make(int primary) {
  return (CTUI_WM_LOCKVIEW){.fg = CTUI_COLOR_DEFAULT,
                            .bg = CTUI_COLOR_DEFAULT,
                            .dim_fg = CTUI_COLOR_BLUE,
                            .error_fg = CTUI_COLOR_RED,
                            .warn_fg = CTUI_COLOR_YELLOW,
                            .primary = primary};
}

int ctui_wm_lockview_tick(CTUI_WM_LOCKVIEW *view, time_t now) {
  struct tm tm;
  localtime_r(&now, &tm);

  char clock[sizeof view->clock];
  char date[sizeof view->date];

  if (!strftime(clock, sizeof clock,
                view->clock_format ? view->clock_format : "%H:%M", &tm)) {
    clock[0] = '\0';
  }

  if (!strftime(date, sizeof date,
                view->date_format ? view->date_format : "%A, %d %B", &tm)) {
    date[0] = '\0';
  }

  if (strcmp(clock, view->clock) == 0 && strcmp(date, view->date) == 0) {
    return 0;
  }

  memcpy(view->clock, clock, sizeof clock);
  memcpy(view->date, date, sizeof date);
  return 1;
}

void ctui_wm_lockview_wipe(CTUI_WM_LOCKVIEW *view) {
  explicit_bzero(view->input, sizeof view->input);
}

int ctui_wm_lockview_key(CTUI_WM_LOCKVIEW *view,
                         const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (!view->primary || view->checking) {
    return 0;
  }

  size_t len = strlen(view->input);
  switch (keypress->type) {
  case CTUI_KEY_ENTER:
    if (!len) {
      return 0;
    }

    view->checking = 1;
    view->message[0] = '\0';
    return CTUI_WM_LOCKVIEW_SUBMIT | CTUI_WM_LOCKVIEW_REDRAW;
  case CTUI_KEY_ESC:
    ctui_wm_lockview_wipe(view);
    return len ? CTUI_WM_LOCKVIEW_REDRAW : 0;
  case CTUI_KEY_CHAR:
    break;
  default:
    return 0;
  }

  uint32_t ch = keypress->ch;
  if (ch == 0x7f || ch == 0x08) {
    if (!len) {
      return 0;
    }

    size_t at = len - 1;
    while (at > 0 && (view->input[at] & 0xc0) == 0x80) {
      at--;
    }

    explicit_bzero(view->input + at, len - at);
  }

  else if (ch == 0x15 || (ch == 'u' && keypress->mods & CTUI_MOD_CTRL)) {
    ctui_wm_lockview_wipe(view);
  }

  else if (ch >= 0x20 && !(keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    char enc[8];
    int char_len = ctui_utf8_encode(ch, enc);

    if (char_len <= 0 || len + (size_t)char_len + 1 > sizeof view->input) {
      explicit_bzero(enc, sizeof enc);
      return 0;
    }

    memcpy(view->input + len, enc, (size_t)char_len);
    explicit_bzero(enc, sizeof enc);
  }

  else {
    return 0;
  }

  return CTUI_WM_LOCKVIEW_REDRAW;
}

void ctui_wm_lockview_result(CTUI_WM_LOCKVIEW *view, int ok,
                             const char *message) {
  ctui_wm_lockview_wipe(view);
  view->checking = 0;

  if (ok) {
    view->attempts = 0;
    view->message[0] = '\0';
    return;
  }

  view->attempts++;
  if (message && *message) {
    snprintf(view->message, sizeof view->message, "%s", message);
  }

  else {
    snprintf(view->message, sizeof view->message, "wrong password");
  }
}

/* text centred on row, cut to the widget */
static void put_centered(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         const char *text, unsigned char fg, unsigned char bg) {
  int width;
  size_t cut = ctui_utf8_prefix(text, self->w, &width);
  char buf[512];

  snprintf(buf, sizeof buf, "%.*s", (int)cut, text);
  ctui_widget_puts(self, comp, row, (self->w - width) / 2, buf, fg, bg);
}

void ctui_wm_lockview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_LOCKVIEW *view = self->widget_data;
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, r, c, ' ', view->fg, view->bg);
    }
  }

  /* the field's box, the status and the caps/layout rows */
  int below = view->primary ? 7 : 0;
  int box_w;
  int box_h;
  int scale = ctui_wm_lockview_big_size(
      view->clock, self->w * 3 / 5, (self->h - below - 2) / 3, &box_w, &box_h);
  int height = (scale ? box_h + 1 : 0) + 1 + below;
  int row = (self->h - height) / 2;

  if (row < 0) {
    row = 0;
  }

  if (scale) {
    draw_big(self, comp, row, (self->w - box_w) / 2, view->clock, scale, box_w,
             box_h, view->fg, view->bg);
    row += box_h + 1;
  }

  put_centered(self, comp, row, scale ? view->date : view->clock, view->dim_fg,
               view->bg);
  if (!view->primary) {
    return;
  }

  row += 2;
  int frame_w = self->w < 44 ? self->w : 44;
  int col = (self->w - frame_w) / 2;
  unsigned char box = view->checking ? view->dim_fg : view->fg;

  for (int c = 1; c < frame_w - 1; c++) {
    ctui_widget_putc(self, comp, row, col + c, 0x2500, box, view->bg);
    ctui_widget_putc(self, comp, row + 2, col + c, 0x2500, box, view->bg);
  }

  ctui_widget_putc(self, comp, row, col, 0x256d, box, view->bg);
  ctui_widget_putc(self, comp, row, col + frame_w - 1, 0x256e, box, view->bg);
  ctui_widget_putc(self, comp, row + 1, col, 0x2502, box, view->bg);
  ctui_widget_putc(self, comp, row + 1, col + frame_w - 1, 0x2502, box,
                   view->bg);
  ctui_widget_putc(self, comp, row + 2, col, 0x2570, box, view->bg);
  ctui_widget_putc(self, comp, row + 2, col + frame_w - 1, 0x256f, box,
                   view->bg);
  /* a dot per character typed, a cell apart, as many as fit */
  int chars = 0;

  for (const char *cur = view->input; *cur; cur++) {
    chars += (*cur & 0xc0) != 0x80;
  }

  int room = (frame_w - 3) / 2;
  for (int i = 0; i < chars && i < room; i++) {
    ctui_widget_putc(self, comp, row + 1, col + 2 + 2 * i, 0x25cf, view->fg,
                     view->bg);
  }

  row += 4;
  char status[320];
  unsigned char status_fg = view->dim_fg;

  if (view->checking) {
    snprintf(status, sizeof status, "checking\xe2\x80\xa6");
  }

  else if (view->message[0]) {
    snprintf(status, sizeof status, "%s", view->message);
    if (view->attempts > 1) {
      snprintf(status + strlen(status), sizeof status - strlen(status), " (%d)",
               view->attempts);
    }

    status_fg = view->error_fg;
  }

  else {
    snprintf(status, sizeof status, "type your password to unlock");
  }

  put_centered(self, comp, row, status, status_fg, view->bg);

  row += 2;
  char keys[128];

  snprintf(keys, sizeof keys, "%s%s%s", view->caps ? "caps lock" : "",
           view->caps && view->layout[0] ? " \xc2\xb7 " : "", view->layout);
  put_centered(self, comp, row, keys, view->caps ? view->warn_fg : view->dim_fg,
               view->bg);
}
