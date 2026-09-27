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
static int big_glyph(char c, const unsigned char **rows) {
  static const unsigned char COLON[7] = {0, 0, 1, 0, 1, 0, 0};
  if (c >= '0' && c <= '9') {
    *rows = DIGITS[c - '0'];
    return 5;
  }
  *rows = c == ':' ? COLON : NULL;
  return c == ':' ? 1 : c == ' ' ? 3 : 0;
}

/* the text's width in digit pixels, a pixel's gap between characters */
static int big_width(const char *text) {
  int w = 0;
  for (const char *p = text; *p; p++) {
    const unsigned char *rows;
    int gw = big_glyph(*p, &rows);
    if (gw) {
      w += (w ? 1 : 0) + gw;
    }
  }
  return w;
}

/* a digit pixel is s columns wide and s half-rows tall (a cell is about
 * twice as tall as it is wide) */
int ctui_wm_lockview_big_size(const char *text, int cols, int rows, int *w,
                              int *h) {
  int pw = big_width(text);
  int s = 0;
  while (pw && (s + 1) * pw <= cols && ((s + 1) * GLYPH_H + 1) / 2 <= rows) {
    s++;
  }
  *w = s * pw;
  *h = (s * GLYPH_H + 1) / 2;
  return s;
}

static int big_pixel(const char *text, int s, int x, int y) {
  int at = 0;
  for (const char *p = text; *p; p++) {
    const unsigned char *rows;
    int gw = big_glyph(*p, &rows);
    if (!gw) {
      continue;
    }
    at += at ? s : 0;
    if (x < at + gw * s) {
      if (x < at || !rows) {
        return 0;
      }
      int gx = (x - at) / s, gy = y / s;
      return gy < GLYPH_H && rows[gy] >> (gw - 1 - gx) & 1;
    }
    at += gw * s;
  }
  return 0;
}

static void draw_big(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                     const char *text, int s, int w, int h, unsigned char fg,
                     unsigned char bg) {
  for (int r = 0; r < h; r++) {
    for (int c = 0; c < w; c++) {
      int top = big_pixel(text, s, c, 2 * r);
      int bottom = big_pixel(text, s, c, 2 * r + 1);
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

int ctui_wm_lockview_tick(CTUI_WM_LOCKVIEW *lv, time_t now) {
  struct tm tm;
  localtime_r(&now, &tm);
  char clock[sizeof lv->clock], date[sizeof lv->date];
  if (!strftime(clock, sizeof clock,
                lv->clock_format ? lv->clock_format : "%H:%M", &tm)) {
    clock[0] = '\0';
  }
  if (!strftime(date, sizeof date,
                lv->date_format ? lv->date_format : "%A, %d %B", &tm)) {
    date[0] = '\0';
  }
  if (strcmp(clock, lv->clock) == 0 && strcmp(date, lv->date) == 0) {
    return 0;
  }
  memcpy(lv->clock, clock, sizeof clock);
  memcpy(lv->date, date, sizeof date);
  return 1;
}

void ctui_wm_lockview_wipe(CTUI_WM_LOCKVIEW *lv) {
  explicit_bzero(lv->input, sizeof lv->input);
}

int ctui_wm_lockview_key(CTUI_WM_LOCKVIEW *lv,
                         const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (!lv->primary || lv->checking) {
    return 0;
  }
  size_t len = strlen(lv->input);
  switch (kp->type) {
  case CTUI_KEY_ENTER:
    if (!len) {
      return 0;
    }
    lv->checking = 1;
    lv->message[0] = '\0';
    return CTUI_WM_LOCKVIEW_SUBMIT | CTUI_WM_LOCKVIEW_REDRAW;
  case CTUI_KEY_ESC:
    ctui_wm_lockview_wipe(lv);
    return len ? CTUI_WM_LOCKVIEW_REDRAW : 0;
  case CTUI_KEY_CHAR:
    break;
  default:
    return 0;
  }
  uint32_t ch = kp->ch;
  if (ch == 0x7f || ch == 0x08) {
    if (!len) {
      return 0;
    }
    size_t at = len - 1;
    while (at > 0 && (lv->input[at] & 0xc0) == 0x80) {
      at--;
    }
    explicit_bzero(lv->input + at, len - at);
  } else if (ch == 0x15 || (ch == 'u' && kp->mods & CTUI_MOD_CTRL)) {
    ctui_wm_lockview_wipe(lv);
  } else if (ch >= 0x20 && !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    char enc[8];
    int k = ctui_utf8_encode(ch, enc);
    if (k <= 0 || len + (size_t)k + 1 > sizeof lv->input) {
      explicit_bzero(enc, sizeof enc);
      return 0;
    }
    memcpy(lv->input + len, enc, (size_t)k);
    explicit_bzero(enc, sizeof enc);
  } else {
    return 0;
  }
  return CTUI_WM_LOCKVIEW_REDRAW;
}

void ctui_wm_lockview_result(CTUI_WM_LOCKVIEW *lv, int ok,
                             const char *message) {
  ctui_wm_lockview_wipe(lv);
  lv->checking = 0;
  if (ok) {
    lv->attempts = 0;
    lv->message[0] = '\0';
    return;
  }
  lv->attempts++;
  if (message && *message) {
    snprintf(lv->message, sizeof lv->message, "%s", message);
  } else {
    snprintf(lv->message, sizeof lv->message, "wrong password");
  }
}

/* text centred on row, cut to the widget */
static void put_centered(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         const char *text, unsigned char fg, unsigned char bg) {
  int width;
  size_t n = ctui_utf8_prefix(text, self->w, &width);
  char buf[512];
  snprintf(buf, sizeof buf, "%.*s", (int)n, text);
  ctui_widget_puts(self, comp, row, (self->w - width) / 2, buf, fg, bg);
}

void ctui_wm_lockview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_LOCKVIEW *lv = self->widget_data;
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, r, c, ' ', lv->fg, lv->bg);
    }
  }
  /* the field's box, the status and the caps/layout rows */
  int below = lv->primary ? 7 : 0;
  int bw, bh;
  int s = ctui_wm_lockview_big_size(lv->clock, self->w * 3 / 5,
                                    (self->h - below - 2) / 3, &bw, &bh);
  int height = (s ? bh + 1 : 0) + 1 + below;
  int row = (self->h - height) / 2;
  if (row < 0) {
    row = 0;
  }
  if (s) {
    draw_big(self, comp, row, (self->w - bw) / 2, lv->clock, s, bw, bh, lv->fg,
             lv->bg);
    row += bh + 1;
  }
  put_centered(self, comp, row, s ? lv->date : lv->clock, lv->dim_fg, lv->bg);
  if (!lv->primary) {
    return;
  }

  row += 2;
  int fw = self->w < 44 ? self->w : 44;
  int col = (self->w - fw) / 2;
  unsigned char box = lv->checking ? lv->dim_fg : lv->fg;
  for (int c = 1; c < fw - 1; c++) {
    ctui_widget_putc(self, comp, row, col + c, 0x2500, box, lv->bg);
    ctui_widget_putc(self, comp, row + 2, col + c, 0x2500, box, lv->bg);
  }
  ctui_widget_putc(self, comp, row, col, 0x256d, box, lv->bg);
  ctui_widget_putc(self, comp, row, col + fw - 1, 0x256e, box, lv->bg);
  ctui_widget_putc(self, comp, row + 1, col, 0x2502, box, lv->bg);
  ctui_widget_putc(self, comp, row + 1, col + fw - 1, 0x2502, box, lv->bg);
  ctui_widget_putc(self, comp, row + 2, col, 0x2570, box, lv->bg);
  ctui_widget_putc(self, comp, row + 2, col + fw - 1, 0x256f, box, lv->bg);
  /* a dot per character typed, a cell apart, as many as fit */
  int chars = 0;
  for (const char *p = lv->input; *p; p++) {
    chars += (*p & 0xc0) != 0x80;
  }
  int room = (fw - 3) / 2;
  for (int i = 0; i < chars && i < room; i++) {
    ctui_widget_putc(self, comp, row + 1, col + 2 + 2 * i, 0x25cf, lv->fg,
                     lv->bg);
  }

  row += 4;
  char status[320];
  unsigned char status_fg = lv->dim_fg;
  if (lv->checking) {
    snprintf(status, sizeof status, "checking\xe2\x80\xa6");
  } else if (lv->message[0]) {
    snprintf(status, sizeof status, "%s", lv->message);
    if (lv->attempts > 1) {
      snprintf(status + strlen(status), sizeof status - strlen(status), " (%d)",
               lv->attempts);
    }
    status_fg = lv->error_fg;
  } else {
    snprintf(status, sizeof status, "type your password to unlock");
  }
  put_centered(self, comp, row, status, status_fg, lv->bg);

  row += 2;
  char keys[128];
  snprintf(keys, sizeof keys, "%s%s%s", lv->caps ? "caps lock" : "",
           lv->caps && lv->layout[0] ? " \xc2\xb7 " : "", lv->layout);
  put_centered(self, comp, row, keys, lv->caps ? lv->warn_fg : lv->dim_fg,
               lv->bg);
}
