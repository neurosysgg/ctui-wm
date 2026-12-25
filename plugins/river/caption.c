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
  int margin = (2 * scale120 + 60) / 120;
  margin = margin < 1 ? 1 : margin;
  int box_h = h - 2 * margin;
  int box_w = box_h + 2;
  int lead = 2 * margin; /* before the title */
  int tx =
      margin + 3 * (box_w + margin) + margin; /* the title after the buttons */

  if (box_h < 7 || tx + lead > w) {
    out->title = (CTUI_WM_RWM_RECT){lead, 0, w - 2 * lead, h};
    if (out->title.w < 0) {
      out->title.w = 0;
    }

    return;
  }

  for (int i = 0; i < CTUI_WM_RWM_CAPTION_BUTTONS; i++) {
    out->button[i] =
        (CTUI_WM_RWM_RECT){margin + i * (box_w + margin), margin, box_w, box_h};
  }

  if (icon > 0 && icon <= h && tx + icon + 2 * margin + lead <= w) {
    out->icon = (CTUI_WM_RWM_RECT){tx, (h - icon) / 2, icon, icon};
    tx += icon + 2 * margin;
  }

  out->title = (CTUI_WM_RWM_RECT){tx, 0, w - tx - margin, h};
}

static int inside(const CTUI_WM_RWM_RECT *rect, int x, int y) {
  return rect->w > 0 && x >= rect->x && x < rect->x + rect->w && y >= rect->y &&
         y < rect->y + rect->h;
}

CTUI_WM_RWM_PART ctui_wm_rwm_caption_hit(const CTUI_WM_RWM_CAPTION *caption,
                                         int w, int h, unsigned buttons, int x,
                                         int y) {
  if (x < 0 || y < 0 || x >= w || y >= h) {
    return CTUI_WM_RWM_PART_NONE;
  }

  for (int i = 0; i < CTUI_WM_RWM_CAPTION_BUTTONS; i++) {
    if (inside(&caption->button[i], x, y)) {
      return (buttons & BUTTONS[i].flag) ? BUTTONS[i].part
                                         : CTUI_WM_RWM_PART_NONE;
    }
  }

  if (inside(&caption->icon, x, y)) {
    return CTUI_WM_RWM_PART_ICON;
  }

  return CTUI_WM_RWM_PART_TITLE;
}

static int luma(const unsigned char bytes[3]) {
  return bytes[0] * 299 + bytes[1] * 587 + bytes[2] * 114;
}

void ctui_wm_rwm_caption_colors(const CTUI_LOOK *look, int active,
                                uint8_t bg[3], uint8_t fg[3]) {
  if (active) {
    memcpy(bg, look->color[CTUI_LOOK_ACCENT], 3);
    memcpy(fg, look->color[CTUI_LOOK_ACCENT_TEXT], 3);
    return;
  }

  /* 95's inactive caption: grey, its text a lighter grey -- the lighter
   * of the look's face (95's silver) and text (a dark look's) */
  const unsigned char *trie_at = look->color[CTUI_LOOK_TEXT];
  const unsigned char *face = look->color[CTUI_LOOK_FACE];

  memcpy(bg, look->color[CTUI_LOOK_DISABLED], 3);
  memcpy(fg, luma(face) > luma(trie_at) ? face : trie_at, 3);
}

/* logical px at a scale, whole device px */
static int dev(int value, int scale120) {
  return (value * scale120 + 60) / 120;
}

void ctui_wm_rwm_frame_side(int side, int w, int h, int border, int title_h,
                            int scale120, CTUI_WM_RWM_SIDE *out) {
  int border_px = dev(border, scale120);
  out->fw = dev(w + 2 * border, scale120);
  /* the bar's height as it's drawn, then the window, then the bottom */
  out->fh = dev(title_h + border, scale120) + dev(h, scale120) + border_px;

  if (side == CTUI_WM_RWM_SIDE_BOTTOM) {
    *out =
        (CTUI_WM_RWM_SIDE){-border,   h, w + 2 * border,      border,  out->fw,
                           border_px, 0, out->fh - border_px, out->fw, out->fh};
    return;
  }

  int right = side == CTUI_WM_RWM_SIDE_RIGHT;
  /* every row of a side is the same: the middle one */
  *out = (CTUI_WM_RWM_SIDE){right ? w : -border,
                            0,
                            border,
                            h,
                            border_px,
                            1,
                            right ? out->fw - border_px : 0,
                            out->fh / 2,
                            out->fw,
                            out->fh};
}
