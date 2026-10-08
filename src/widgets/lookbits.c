#include "widgets/lookbits.h"

static int under(CTUI_DRAWN_UNDER *u, const CTUI_WIDGET *self, int row, int col,
                 const CTUI_LOOK_CONTROL *c, int cols) {
  return ctui_drawn_on() && row >= 0 && row < self->h && cols > 0 &&
         ctui_drawn_under(u, self, row, col, c, cols);
}

const unsigned char *ctui_wm_look_accent_bar(CTUI_DRAWN_UNDER *u,
                                             const CTUI_WIDGET *self, int row,
                                             int col, int cols) {
  const CTUI_LOOK *l = ctui_drawn_look();
  if (!l) {
    return NULL;
  }
  const unsigned char *a = l->color[CTUI_LOOK_ACCENT];
  CTUI_LOOK_CONTROL bar = {.kind = CTUI_LOOK_CTL_BOX,
                           .box = CTUI_LOOK_BOX_SOLID,
                           .span = cols,
                           .fill = CTUI_LOOK_CTL_TINT | (uint32_t)a[0] << 16 |
                                   (uint32_t)a[1] << 8 | a[2]};
  return under(u, self, row, col, &bar, cols) ? l->color[CTUI_LOOK_ACCENT_TEXT]
                                              : NULL;
}

int ctui_wm_look_groove(CTUI_DRAWN_UNDER *u, const CTUI_WIDGET *self, int row,
                        int col, int cols) {
  /* a page's rule: shadow over highlight through the middle of the row */
  CTUI_LOOK_CONTROL rule = {.kind = CTUI_LOOK_CTL_BOX,
                            .box = CTUI_LOOK_BOX_GROOVE,
                            .sides = 1,
                            .span = cols,
                            .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM |
                                     CTUI_LOOK_BOX_THICK};
  return under(u, self, row, col, &rule, cols);
}

int ctui_wm_look_field(CTUI_DRAWN_UNDER *u, const CTUI_WIDGET *self, int row,
                       int col, int cols) {
  CTUI_LOOK_CONTROL field = {.kind = CTUI_LOOK_CTL_FIELD};
  return under(u, self, row, col, &field, cols);
}

int ctui_wm_look_button(CTUI_DRAWN_UNDER *u, const CTUI_WIDGET *self, int row,
                        int col, int cols, unsigned flags) {
  CTUI_LOOK_CONTROL button = {.kind = CTUI_LOOK_CTL_BUTTON, .flags = flags};
  return under(u, self, row, col, &button, cols);
}

int ctui_wm_look_puts_cut(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                          int col, const char *s, int width, unsigned char fg,
                          unsigned char bg, const unsigned char *rgb) {
  if (!rgb) {
    return ctui_widget_puts_cut(self, comp, row, col, s, width, fg, bg);
  }
  CTUI_CELL pen = {.color_mode = CTUI_COLOR_MODE_RGB_FG,
                   .fg_r = rgb[0],
                   .fg_g = rgb[1],
                   .fg_b = rgb[2],
                   .bg = bg};
  return ctui_widget_puts_cut_cell(self, comp, row, col, s, width, &pen);
}
