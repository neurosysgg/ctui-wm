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

void ctui_wm_pagectl_draw(CTUI_WM_MARKUP_VIEW *v, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, CTUI_WM_DRAWN_UNDER *u,
                          uint32_t paper) {
  v->controls = ctui_wm_drawn_on();
  ctui_wm_markup_view_draw(v, self, comp);
  ctui_wm_drawn_under_begin(u);
  for (int i = 0; v->controls && i < v->nctls; i++) {
    const CTUI_WM_MARKUP_VIEW_CTL *k = &v->ctls[i];
    CTUI_WM_CONTROL c = ctui_wm_pagectl_control(k->ctl, paper);
    ctui_wm_drawn_under(u, self, k->row, k->col, &c, k->cols);
  }
  ctui_wm_drawn_under_end(u);
}
