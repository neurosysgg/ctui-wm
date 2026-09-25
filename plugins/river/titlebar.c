#include "titlebar.h"

#include <string.h>

#define BTN_W 3

/* the buttons from the right edge: close, maximize, minimize */
static const struct {
  unsigned flag;
  CTUI_WM_RWM_PART part;
} BUTTONS[] = {
    {CTUI_WM_RWM_BTN_CLOSE, CTUI_WM_RWM_PART_CLOSE},
    {CTUI_WM_RWM_BTN_MAXIMIZE, CTUI_WM_RWM_PART_MAXIMIZE},
    {CTUI_WM_RWM_BTN_MINIMIZE, CTUI_WM_RWM_PART_MINIMIZE},
};

/* the first column of part's button, -1 if the bar has none */
static int button_col(int cols, unsigned buttons, CTUI_WM_RWM_PART part) {
  int x = cols;
  for (size_t i = 0; i < sizeof BUTTONS / sizeof *BUTTONS; i++) {
    if (!(buttons & BUTTONS[i].flag)) {
      continue;
    }
    x -= BTN_W;
    if (BUTTONS[i].part == part) {
      return x >= 0 ? x : -1;
    }
  }
  return -1;
}

CTUI_WM_RWM_PART ctui_wm_rwm_titlebar_hit(int cols, unsigned buttons,
                                          int col) {
  if (col < 0 || col >= cols) {
    return CTUI_WM_RWM_PART_NONE;
  }
  for (size_t i = 0; i < sizeof BUTTONS / sizeof *BUTTONS; i++) {
    int x = button_col(cols, buttons, BUTTONS[i].part);
    if (x >= 0 && col >= x && col < x + BTN_W) {
      return BUTTONS[i].part;
    }
  }
  return CTUI_WM_RWM_PART_TITLE;
}

static void put(CTUI_SCREEN *s, int col, uint32_t ch, const uint8_t fg[3],
                const uint8_t bg[3]) {
  if (col < 0 || col >= s->cols) {
    return;
  }
  CTUI_CELL *c = &s->cells[col];
  *c = (CTUI_CELL){.ch = ch, .color_mode = CTUI_COLOR_MODE_RGB};
  c->fg_r = fg[0], c->fg_g = fg[1], c->fg_b = fg[2];
  c->bg_r = bg[0], c->bg_g = bg[1], c->bg_b = bg[2];
}

/* a over b, t of 256 */
static void mix(uint8_t out[3], const uint8_t a[3], const uint8_t b[3],
                int t) {
  for (int i = 0; i < 3; i++) {
    out[i] = (uint8_t)((a[i] * t + b[i] * (256 - t)) / 256);
  }
}

void ctui_wm_rwm_titlebar_render(CTUI_SCREEN *s,
                                 const CTUI_WM_RWM_TITLEBAR *bar) {
  static const uint8_t DARK[3] = {0x1c, 0x1f, 0x26};
  static const uint8_t LIGHT[3] = {0xec, 0xef, 0xf4};
  static const uint8_t RED[3] = {0xbf, 0x3b, 0x3b};
  const uint8_t *bg = bar->bg;
  /* text in whichever of dark and light stands out */
  int luma = (bg[0] * 299 + bg[1] * 587 + bg[2] * 114) / 1000;
  const uint8_t *fg = luma > 140 ? DARK : LIGHT;
  int cols = s->cols;
  for (int x = 0; x < cols; x++) {
    put(s, x, ' ', fg, bg);
  }
  int end = cols;
  for (size_t i = 0; i < sizeof BUTTONS / sizeof *BUTTONS; i++) {
    CTUI_WM_RWM_PART part = BUTTONS[i].part;
    int x = button_col(cols, bar->buttons, part);
    if (x < 0) {
      continue;
    }
    end = x < end ? x : end;
    uint8_t lit[3];
    const uint8_t *b = bg, *f = fg;
    if (bar->hover == part) {
      if (part == CTUI_WM_RWM_PART_CLOSE) {
        b = RED, f = LIGHT;
      } else {
        mix(lit, fg, bg, 64);
        b = lit;
      }
    }
    uint32_t glyph = part == CTUI_WM_RWM_PART_CLOSE      ? 0x2715 /* ✕ */
                     : part == CTUI_WM_RWM_PART_MINIMIZE ? 0x2500 /* ─ */
                     : bar->maximized                    ? 0x25A3 /* ▣ */
                                                         : 0x25A1; /* □ */
    put(s, x, ' ', f, b);
    put(s, x + 1, glyph, f, b);
    put(s, x + 2, ' ', f, b);
  }
  /* the title from column 1, cut with … where the buttons start */
  const char *t = bar->title ? bar->title : "";
  int room = end - 2, x = 1;
  int width = ctui_utf8_width(t);
  while (*t && room > 0) {
    uint32_t cp;
    t += ctui_utf8_decode(t, &cp);
    int w = ctui_utf8_cpwidth(cp);
    if (cp < 0x20 || w == 0) {
      continue;
    }
    width -= w;
    if (width > 0 && room - w < 1) {
      put(s, x, 0x2026, fg, bg); /* … */
      break;
    }
    if (w > room) {
      break;
    }
    put(s, x, cp, fg, bg);
    if (w == 2) {
      put(s, x + 1, CTUI_CELL_CONT, fg, bg);
    }
    x += w, room -= w;
  }
}
