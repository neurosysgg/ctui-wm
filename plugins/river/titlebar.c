#include "titlebar.h"

#include <string.h>

#define SLOT_W 2 /* cells per light: a space, then the light */
#define SLOTS 3

/* left to right, as on macOS */
static const struct {
  unsigned flag;
  CTUI_WM_RWM_PART part;
  uint32_t symbol; /* shown under the pointer */
  uint8_t rgb[3];
} LIGHTS[SLOTS] = {
    {CTUI_WM_RWM_BTN_CLOSE, CTUI_WM_RWM_PART_CLOSE, 0x2297 /* ⊗ */,
     {0xff, 0x5f, 0x57}},
    {CTUI_WM_RWM_BTN_MINIMIZE, CTUI_WM_RWM_PART_MINIMIZE, 0x2296 /* ⊖ */,
     {0xfe, 0xbc, 0x2e}},
    {CTUI_WM_RWM_BTN_MAXIMIZE, CTUI_WM_RWM_PART_MAXIMIZE, 0x2295 /* ⊕ */,
     {0x28, 0xc8, 0x40}},
};

CTUI_WM_RWM_PART ctui_wm_rwm_titlebar_hit(int cols, unsigned buttons,
                                          int col) {
  if (col < 0 || col >= cols) {
    return CTUI_WM_RWM_PART_NONE;
  }
  int slot = col / SLOT_W;
  if (slot < SLOTS && (buttons & LIGHTS[slot].flag)) {
    return LIGHTS[slot].part;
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
  const uint8_t *bg = bar->bg;
  /* text in whichever of dark and light stands out */
  int luma = (bg[0] * 299 + bg[1] * 587 + bg[2] * 114) / 1000;
  const uint8_t *fg = luma > 140 ? DARK : LIGHT;
  uint8_t grey[3], dim[3];
  mix(grey, fg, bg, 96);
  mix(dim, fg, bg, 40);
  int cols = s->cols;
  for (int x = 0; x < cols; x++) {
    put(s, x, ' ', fg, bg);
  }
  int lit = bar->hover == CTUI_WM_RWM_PART_CLOSE ||
            bar->hover == CTUI_WM_RWM_PART_MINIMIZE ||
            bar->hover == CTUI_WM_RWM_PART_MAXIMIZE;
  for (int i = 0; i < SLOTS; i++) {
    int has = (bar->buttons & LIGHTS[i].flag) != 0;
    const uint8_t *c = !has                  ? dim
                       : bar->active || lit ? LIGHTS[i].rgb
                                             : grey;
    put(s, i * SLOT_W + 1, has && lit ? LIGHTS[i].symbol : 0x25CF /* ● */, c,
        bg);
  }
  /* the title after the lights, cut with … at the right edge */
  const char *t = bar->title ? bar->title : "";
  int x = SLOTS * SLOT_W + 2, room = cols - x - 1;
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
