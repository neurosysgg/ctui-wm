/* widgets/well.c: a widget in a sunken well -- in a look the edge under
 * the well's cells and the content a column in from each side; without
 * one the content gets the whole box. */
#define _DEFAULT_SOURCE

#include "widgets/well.h"

#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static void text_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_widget_puts(self, comp, 0, 0, "vol", CTUI_COLOR_DEFAULT,
                   CTUI_COLOR_DEFAULT);
}

int main(void) {
  ctui_log_init(E_ALL);
  int rows = 3;
  int cols = 12;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET text = ctui_widget_make(0, 0, 0, 0, NULL, text_render, NULL);
  CTUI_WIDGET *widget = ctui_wm_well_wrap(&text);
  widget->layout = NULL; /* the test's own: the whole screen, then the well's */
  CTUI_WIDGET root = ctui_widget_make(0, 0, 0, 0, widget->widget_data,
                                      ctui_wm_well_render, fill_layout);
  CTUI_WM_WELL *well = widget->widget_data;
  CTUI_WIDGET *widgets[] = {&root};
  CTUI_APP app;

  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_wm_well_layout(&root, app.comp);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(text.x == 0 && text.w == cols && text.h == rows &&
                       well->under.nput == 0 &&
                       ctui_test_cell(screen, 0, 0) == 'v',
                   "without a look: the whole box, nothing drawn");
  ctui_app_free(&app);

  drawn_begin();
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_wm_well_layout(&root, app.comp);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(text.x == 1 && text.w == cols - 2 && text.h == rows &&
                       ctui_test_cell(screen, 0, 1) == 'v' &&
                       ctui_test_cell(screen, 0, 0) == ' ',
                   "in a look: a column in from each side, every row");
  CTUI_TEST_ASSERT(well->under.nput == 1 && well->under.put[0].row == 1 &&
                       well->under.put[0].col == 1 &&
                       well->under.put[0].cols == cols &&
                       well->under.put[0].rows == rows &&
                       well->under.put[0].z < CTUI_DRAWN_UNDER_Z,
                   "the edge under the whole well, below the content's "
                   "controls");
  ctui_app_free(&app);
  drawn_end();
  ctui_drawn_under_clear(&well->under);
  free(well);
  free(widget);
  ctui_screen_free(screen);

  return ctui_test_summary();
}
