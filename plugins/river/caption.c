#include "caption.h"

#include <string.h>

static const struct {
  CTUI_WM_RWM_PART part;
  unsigned flag;
} BUTTONS[CTUI_WM_RWM_CAPTION_BUTTONS] = {
    {CTUI_WM_RWM_PART_CLOSE, CTUI_WM_RWM_BTN_CLOSE},
    {CTUI_WM_RWM_PART_MINIMIZE, CTUI_WM_RWM_BTN_MINIMIZE},
    {CTUI_WM_RWM_PART_MAXIMIZE, CTUI_WM_RWM_BTN_MAXIMIZE},
};

CTUI_WM_RWM_PART ctui_wm_rwm_caption_part(int i) {
  return i >= 0 && i < CTUI_WM_RWM_CAPTION_BUTTONS ? BUTTONS[i].part
                                                   : CTUI_WM_RWM_PART_NONE;
}

unsigned ctui_wm_rwm_caption_flag(int i) {
  return i >= 0 && i < CTUI_WM_RWM_CAPTION_BUTTONS ? BUTTONS[i].flag : 0;
}

void ctui_wm_rwm_caption_layout(int w, int h, int scale120, int icon,
                                CTUI_WM_RWM_CAPTION *out) {
  memset(out, 0, sizeof *out);
  /* 95's 2 px round the buttons, at 1.0; between them too (macOS's even
   * spacing, the user's order) */
  int m = (2 * scale120 + 60) / 120;
  m = m < 1 ? 1 : m;
  int bh = h - 2 * m, bw = bh + 2;
  int lead = 2 * m;              /* before the title */
  int tx = m + 3 * (bw + m) + m; /* the title after the buttons */
  if (bh < 7 || tx + lead > w) {
    out->title = (CTUI_WM_RWM_RECT){lead, 0, w - 2 * lead, h};
    if (out->title.w < 0) {
      out->title.w = 0;
    }
    return;
  }
  for (int i = 0; i < CTUI_WM_RWM_CAPTION_BUTTONS; i++) {
    out->button[i] = (CTUI_WM_RWM_RECT){m + i * (bw + m), m, bw, bh};
  }
  if (icon > 0 && icon <= h && tx + icon + 2 * m + lead <= w) {
    out->icon = (CTUI_WM_RWM_RECT){tx, (h - icon) / 2, icon, icon};
    tx += icon + 2 * m;
  }
  out->title = (CTUI_WM_RWM_RECT){tx, 0, w - tx - m, h};
}

static int inside(const CTUI_WM_RWM_RECT *r, int x, int y) {
  return r->w > 0 && x >= r->x && x < r->x + r->w && y >= r->y &&
         y < r->y + r->h;
}

CTUI_WM_RWM_PART ctui_wm_rwm_caption_hit(const CTUI_WM_RWM_CAPTION *c, int w,
                                         int h, unsigned buttons, int x,
                                         int y) {
  if (x < 0 || y < 0 || x >= w || y >= h) {
    return CTUI_WM_RWM_PART_NONE;
  }
  for (int i = 0; i < CTUI_WM_RWM_CAPTION_BUTTONS; i++) {
    if (inside(&c->button[i], x, y)) {
      return (buttons & BUTTONS[i].flag) ? BUTTONS[i].part
                                         : CTUI_WM_RWM_PART_NONE;
    }
  }
  if (inside(&c->icon, x, y)) {
    return CTUI_WM_RWM_PART_ICON;
  }
  return CTUI_WM_RWM_PART_TITLE;
}

static int luma(const unsigned char c[3]) {
  return c[0] * 299 + c[1] * 587 + c[2] * 114;
}

void ctui_wm_rwm_caption_colors(const CTUI_LOOK *l, int active, uint8_t bg[3],
                                uint8_t fg[3]) {
  if (active) {
    memcpy(bg, l->color[CTUI_LOOK_ACCENT], 3);
    memcpy(fg, l->color[CTUI_LOOK_ACCENT_TEXT], 3);
    return;
  }
  /* 95's inactive caption: grey, its text a lighter grey -- the lighter
   * of the look's face (95's silver) and text (a dark look's) */
  const unsigned char *t = l->color[CTUI_LOOK_TEXT];
  const unsigned char *f = l->color[CTUI_LOOK_FACE];
  memcpy(bg, l->color[CTUI_LOOK_DISABLED], 3);
  memcpy(fg, luma(f) > luma(t) ? f : t, 3);
}

/* logical px at a scale, whole device px */
static int dev(int v, int scale120) { return (v * scale120 + 60) / 120; }

void ctui_wm_rwm_frame_side(int side, int w, int h, int b, int t, int scale120,
                            CTUI_WM_RWM_SIDE *out) {
  int bd = dev(b, scale120);
  out->fw = dev(w + 2 * b, scale120);
  /* the bar's height as it's drawn, then the window, then the bottom */
  out->fh = dev(t + b, scale120) + dev(h, scale120) + bd;
  if (side == CTUI_WM_RWM_SIDE_BOTTOM) {
    *out = (CTUI_WM_RWM_SIDE){-b, h, w + 2 * b,    b,       out->fw,
                              bd, 0, out->fh - bd, out->fw, out->fh};
    return;
  }
  int right = side == CTUI_WM_RWM_SIDE_RIGHT;
  /* every row of a side is the same: the middle one */
  *out = (CTUI_WM_RWM_SIDE){
      right ? w : -b,           0,           b,       h,      bd, 1,
      right ? out->fw - bd : 0, out->fh / 2, out->fw, out->fh};
}
