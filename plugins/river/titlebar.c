#include "titlebar.h"

#include "caption.h"

#include <string.h>

#define SLOT_W 3 /* cells per light: a space, then the light's 2 */
#define SLOTS CTUI_WM_RWM_LIGHTS

/* left to right, as on macOS */
static const struct {
  unsigned flag;
  CTUI_WM_RWM_PART part;
  char sign; /* shown under the pointer */
  uint8_t rgb[3];
} LIGHTS[SLOTS] = {
    {CTUI_WM_RWM_BTN_CLOSE, CTUI_WM_RWM_PART_CLOSE, 'x', {0xff, 0x5f, 0x57}},
    {CTUI_WM_RWM_BTN_MINIMIZE,
     CTUI_WM_RWM_PART_MINIMIZE,
     '-',
     {0xfe, 0xbc, 0x2e}},
    {CTUI_WM_RWM_BTN_MAXIMIZE,
     CTUI_WM_RWM_PART_MAXIMIZE,
     '+',
     {0x28, 0xc8, 0x40}},
};

CTUI_WM_RWM_PART ctui_wm_rwm_titlebar_hit(int cols, unsigned buttons, int col) {
  if (col < 0 || col >= cols) {
    return CTUI_WM_RWM_PART_NONE;
  }

  int slot = col / SLOT_W;
  if (slot < SLOTS && (buttons & LIGHTS[slot].flag)) {
    return LIGHTS[slot].part;
  }

  return CTUI_WM_RWM_PART_TITLE;
}

static void put(CTUI_SCREEN *screen, int col, uint32_t ch, const uint8_t fg[3],
                const uint8_t bg[3]) {
  if (col < 0 || col >= screen->cols) {
    return;
  }

  CTUI_CELL *cell = &screen->cells[col];
  *cell = (CTUI_CELL){.ch = ch, .color_mode = CTUI_COLOR_MODE_RGB};
  cell->fg_r = fg[0];
  cell->fg_g = fg[1];
  cell->fg_b = fg[2];
  cell->bg_r = bg[0];
  cell->bg_g = bg[1];
  cell->bg_b = bg[2];
}

/* a over b, `percent` of 256 */
static void mix(uint8_t out[3], const uint8_t a[3], const uint8_t b[3],
                int percent) {
  for (int i = 0; i < 3; i++) {
    out[i] = (uint8_t)((a[i] * percent + b[i] * (256 - percent)) / 256);
  }
}

/* the bar's text colour and the frame's, in whichever of dark and light
 * stands out */
static const uint8_t *text_fg(const uint8_t bg[3]) {
  static const uint8_t DARK[3] = {0x1c, 0x1f, 0x26};
  static const uint8_t LIGHT[3] = {0xec, 0xef, 0xf4};
  int luma = (bg[0] * 299 + bg[1] * 587 + bg[2] * 114) / 1000;

  return luma > 140 ? DARK : LIGHT;
}

void ctui_wm_rwm_titlebar_light(const CTUI_WM_RWM_TITLEBAR *bar, int i,
                                CTUI_WM_RWM_LIGHT *out) {
  const uint8_t *fg = text_fg(bar->bg);
  uint8_t grey[3];
  uint8_t dim[3];

  mix(grey, fg, bar->bg, 96);
  mix(dim, fg, bar->bg, 40);
  int lit = bar->hover == CTUI_WM_RWM_PART_CLOSE ||
            bar->hover == CTUI_WM_RWM_PART_MINIMIZE ||
            bar->hover == CTUI_WM_RWM_PART_MAXIMIZE;
  int has = (bar->buttons & LIGHTS[i].flag) != 0;
  const uint8_t *bytes = !has ? dim : bar->active || lit ? LIGHTS[i].rgb : grey;

  out->col = i * SLOT_W + 1;
  memcpy(out->rgb, bytes, sizeof out->rgb);
  out->sign = has && lit ? LIGHTS[i].sign : 0;
}

void ctui_wm_rwm_titlebar_render(CTUI_SCREEN *screen,
                                 const CTUI_WM_RWM_TITLEBAR *bar) {
  const uint8_t *bg = bar->bg;
  const uint8_t *fg = text_fg(bg);
  uint8_t cbg[3];
  uint8_t cfg[3];

  if (bar->look) {
    ctui_wm_rwm_caption_colors(bar->look, bar->active, cbg, cfg);
    bg = cbg;
    fg = cfg;
  }

  int cols = screen->cols;
  for (int x = 0; x < cols; x++) {
    put(screen, x, ' ', fg, bg);
  }

  /* the title after the lights, cut with … at the right edge */
  const char *text = bar->title ? bar->title : "";
  int x = bar->look ? 0 : SLOTS * SLOT_W + 1;
  int room = cols - x - (bar->look ? 0 : 1);
  int width = ctui_utf8_width(text);

  while (*text && room > 0) {
    uint32_t first;
    uint32_t codepoint;
    int w;

    ctui_utf8_decode(text, &first);
    text += ctui_utf8_cluster(text, (size_t)-1, &codepoint, &w);

    if (first < 0x20 || w == 0) {
      continue;
    }

    width -= w;
    if (width > 0 && room - w < 1) {
      put(screen, x, 0x2026, fg, bg); /* … */
      break;
    }

    if (w > room) {
      break;
    }

    put(screen, x, codepoint, fg, bg);
    if (w == 2) {
      put(screen, x + 1, CTUI_CELL_CONT, fg, bg);
    }

    x += w;
    room -= w;
  }
}
