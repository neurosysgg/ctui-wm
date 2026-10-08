#ifndef CTUI_WM_WIDGETS_WELL_H
#define CTUI_WM_WIDGETS_WELL_H

#include "look/drawn.h"

#include "ctui.h"

/* A widget in a sunken well (a column's or row's "wells"): in a look,
 * 95's list box edge (sunken, the groove inside) under the well's cells,
 * the content in its rows and all but a column each side; without one
 * the content gets the whole box and nothing is drawn. */

typedef struct {
  CTUI_WIDGET *content;
  CTUI_DRAWN_UNDER under; /* the edge under the cells */
} CTUI_WM_WELL;

/* content in a well (both malloc'd, kept for the process) */
CTUI_WIDGET *ctui_wm_well_wrap(CTUI_WIDGET *content);

void ctui_wm_well_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_well_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

#endif
