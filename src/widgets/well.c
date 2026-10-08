#include "widgets/well.h"

#include <stdlib.h>

CTUI_WIDGET *ctui_wm_well_wrap(CTUI_WIDGET *content) {
  CTUI_WM_WELL *wl = calloc(1, sizeof *wl);
  CTUI_WIDGET *w = malloc(sizeof *w);
  if (!wl || !w) {
    free(wl);
    free(w);
    return content;
  }
  wl->content = content;
  *w = ctui_widget_make(0, 0, 0, 0, wl, ctui_wm_well_render,
                        ctui_wm_well_layout);
  return w;
}

void ctui_wm_well_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WELL *wl = self->widget_data;
  CTUI_WIDGET *c = wl->content;
  /* a column in from each side: the edge's 2 px stay off the text */
  int in = ctui_drawn_on() && self->w > 2;
  c->x = self->x + in;
  c->y = self->y;
  c->w = self->w - 2 * in;
  c->h = self->h;
  c->parent = self;
  ctui_widget_init(c, comp);
}

void ctui_wm_well_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WELL *wl = self->widget_data;
  CTUI_LOOK_CONTROL box = {.kind = CTUI_LOOK_CTL_BOX,
                           .box = CTUI_LOOK_BOX_FIELD,
                           .sides = 0xf,
                           .span = self->w,
                           .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM |
                                    CTUI_LOOK_BOX_FLUSH |
                                    CTUI_LOOK_BOX_FLUSH_X};
  /* below the content's own controls (a slider, a selection's bar) */
  ctui_drawn_under_begin(&wl->under);
  if (ctui_drawn_on() && self->w > 2 && self->h > 0) {
    ctui_drawn_under_z(&wl->under, self, 0, 0, &box, self->w, self->h,
                       CTUI_DRAWN_UNDER_Z - 1);
  }
  ctui_drawn_under_end(&wl->under);
  ctui_widget_dispatch_render(wl->content, comp);
}
