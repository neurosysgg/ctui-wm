#include "widgets/well.h"

#include <stdlib.h>

CTUI_WIDGET *ctui_wm_well_wrap(CTUI_WIDGET *content) {
  CTUI_WM_WELL *well = calloc(1, sizeof *well);
  CTUI_WIDGET *widget = malloc(sizeof *widget);

  if (!well || !widget) {
    free(well);
    free(widget);
    return content;
  }

  well->content = content;
  *widget = ctui_widget_make(0, 0, 0, 0, well, ctui_wm_well_render,
                             ctui_wm_well_layout);
  return widget;
}

void ctui_wm_well_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WELL *well = self->widget_data;
  CTUI_WIDGET *widget = well->content;
  /* a column in from each side: the edge's 2 px stay off the text */
  int in = ctui_drawn_on() && self->w > 2;

  widget->x = self->x + in;
  widget->y = self->y;
  widget->w = self->w - 2 * in;
  widget->h = self->h;
  widget->parent = self;
  ctui_widget_init(widget, comp);
}

void ctui_wm_well_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WELL *well = self->widget_data;
  CTUI_LOOK_CONTROL box = {.kind = CTUI_LOOK_CTL_BOX,
                           .box = CTUI_LOOK_BOX_FIELD,
                           .sides = 0xf,
                           .span = self->w,
                           .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM |
                                    CTUI_LOOK_BOX_FLUSH |
                                    CTUI_LOOK_BOX_FLUSH_X};

  /* below the content's own controls (a slider, a selection's bar) */
  ctui_drawn_under_begin(&well->under);
  if (ctui_drawn_on() && self->w > 2 && self->h > 0) {
    ctui_drawn_under_z(&well->under, self, 0, 0, &box, self->w, self->h,
                       CTUI_DRAWN_UNDER_Z - 1);
  }

  ctui_drawn_under_end(&well->under);
  ctui_widget_dispatch_render(well->content, comp);
}
