#include "app/pagectl.h"

CTUI_WM_CONTROL ctui_wm_pagectl_control(int ctl, uint32_t paper) {
  CTUI_WM_CONTROL c = {.kind = CTUI_WM_CTL_BUTTON,
                       .under = CTUI_WM_CTL_TINT | (paper & 0xffffffu)};
  switch (ctl & CTUI_WM_MARKUP_CTL_KIND) {
  case CTUI_WM_MARKUP_CTL_FIELD:
    c.kind = CTUI_WM_CTL_FIELD;
    break;
  case CTUI_WM_MARKUP_CTL_SELECT:
    c.kind = CTUI_WM_CTL_FIELD;
    c.glyph = CTUI_WM_GLYPH_DOWN;
    break;
  case CTUI_WM_MARKUP_CTL_CHECK:
    c.kind = CTUI_WM_CTL_CHECK;
    break;
  case CTUI_WM_MARKUP_CTL_RADIO:
    c.kind = CTUI_WM_CTL_RADIO;
    break;
  case CTUI_WM_MARKUP_CTL_CHIP:
    c.kind = CTUI_WM_CTL_FRAME;
    break;
  default:
    break;
  }
  c.flags = ((ctl & CTUI_WM_MARKUP_CTL_ON) ? CTUI_WM_CTL_CHECKED : 0) |
            ((ctl & CTUI_WM_MARKUP_CTL_OFF) ? CTUI_WM_CTL_OFF : 0);
  return c;
}

_Static_assert((int)CTUI_WM_BOX_FIELD == (int)CTUI_WM_MARKUP_FRAME_FIELD &&
                   (int)CTUI_WM_BOX_ERROR == (int)CTUI_WM_MARKUP_FRAME_ERROR &&
                   (int)CTUI_WM_BOX_OUTSET == (int)CTUI_WM_CSS_BORDER_OUTSET,
               "a frame's style is its box");

/* the message boxes' icons: information blue, an error red */
#define INFO_BLUE 0x2058d0u
#define ERROR_RED 0xc82020u

CTUI_WM_CONTROL ctui_wm_pagectl_frame(const CTUI_WM_MARKUP_FRAME *f, int line,
                                      uint32_t paper, uint32_t ink) {
  CTUI_WM_CONTROL c = {
      .kind = CTUI_WM_CTL_BOX,
      .span = f->cols,
      .box = f->style,
      .sides = f->sides,
      .place =
          (uint8_t)((line == f->first ? CTUI_WM_BOX_TOP : 0) |
                    (line == f->last ? CTUI_WM_BOX_BOTTOM : 0) |
                    (f->flush & CTUI_WM_MARKUP_FLUSH_ROWS ? CTUI_WM_BOX_FLUSH
                                                          : 0) |
                    (f->flush & CTUI_WM_MARKUP_FLUSH_COLS ? CTUI_WM_BOX_FLUSH_X
                                                          : 0) |
                    (f->px >= 2 ? CTUI_WM_BOX_THICK : 0))};
  if (f->style >= CTUI_WM_BOX_INFO) {
    /* over the box it's in: clear around it */
    c.tint = f->style == CTUI_WM_BOX_ERROR  ? CTUI_WM_CTL_TINT | ERROR_RED
             : f->style == CTUI_WM_BOX_INFO ? CTUI_WM_CTL_TINT | INFO_BLUE
                                            : 0;
  } else {
    c.under = CTUI_WM_CTL_TINT | (paper & 0xffffffu);
    c.tint = ink & CTUI_WM_CTL_TINT ? ink : 0;
  }
  return c;
}

/* the frames shown: a row each, nested ones over those they're in, all
 * under the controls */
static void frames_draw(const CTUI_WM_MARKUP_VIEW *v, const CTUI_WIDGET *self,
                        CTUI_WM_DRAWN_UNDER *u, uint32_t paper) {
  int w = v->width < self->w ? v->width : self->w;
  /* flat lines in the ink the text tier's box drawing has */
  CTUI_CELL dim = ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_DIM);
  uint32_t ink = dim.color_mode == CTUI_COLOR_MODE_RGB ||
                         dim.color_mode == CTUI_COLOR_MODE_RGB_FG
                     ? CTUI_WM_CTL_TINT | (uint32_t)dim.fg_r << 16 |
                           (uint32_t)dim.fg_g << 8 | dim.fg_b
                     : 0;
  for (int i = 0; i < v->lines.nframes; i++) {
    const CTUI_WM_MARKUP_FRAME *f = &v->lines.frames[i];
    if (f->first >= v->top + self->h) {
      break;
    }
    int cols = f->col + f->cols > w ? w - f->col : f->cols;
    for (int li = f->first > v->top ? f->first : v->top;
         li <= f->last && li < v->top + self->h && cols > 0; li++) {
      CTUI_WM_CONTROL c = ctui_wm_pagectl_frame(f, li, paper, ink);
      ctui_wm_drawn_under_z(u, self, li - v->top, f->col, &c, cols, 1,
                            CTUI_WM_DRAWN_UNDER_Z - 64 + f->depth);
    }
  }
}

void ctui_wm_pagectl_draw(CTUI_WM_MARKUP_VIEW *v, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, CTUI_WM_DRAWN_UNDER *u,
                          uint32_t paper) {
  v->controls = ctui_wm_drawn_on();
  ctui_wm_markup_view_draw(v, self, comp);
  ctui_wm_drawn_under_begin(u);
  if (v->controls) {
    frames_draw(v, self, u, paper);
  }
  for (int i = 0; v->controls && i < v->nctls; i++) {
    const CTUI_WM_MARKUP_VIEW_CTL *k = &v->ctls[i];
    CTUI_WM_CONTROL c = ctui_wm_pagectl_control(k->ctl, paper);
    ctui_wm_drawn_under(u, self, k->row, k->col, &c, k->cols);
  }
  ctui_wm_drawn_under_end(u);
}
