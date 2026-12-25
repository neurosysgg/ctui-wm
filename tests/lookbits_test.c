/* widgets/lookbits.c: the popups' pieces in the look -- each a control
 * under the row's cells, nothing without a look (the text tier). */
#define _POSIX_C_SOURCE 200809L

#include "widgets/lookbits.h"

#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

/* the text the widget writes: on an accent bar's colour when set */
static const unsigned char *g_rgb;

static void text_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_look_puts_cut(self, comp, 0, 0, "Open", self->w, CTUI_COLOR_BLUE,
                        CTUI_COLOR_DEFAULT, g_rgb);
}

int main(void) {
  ctui_log_init(E_ALL);
  int rows = 3;
  int cols = 20;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, NULL, text_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);

  CTUI_DRAWN_UNDER under = {0};

  ctui_drawn_under_begin(&under);
  CTUI_TEST_ASSERT(!ctui_wm_look_accent_bar(&under, &widget, 0, 0, cols) &&
                       !ctui_wm_look_groove(&under, &widget, 1, 0, cols) &&
                       !ctui_wm_look_field(&under, &widget, 2, 0, cols) &&
                       !ctui_wm_look_button(&under, &widget, 2, 0, 6, 0) &&
                       under.nnext == 0,
                   "without a look: nothing, the caller's colours instead");

  drawn_begin();
  const unsigned char *rgb =
      ctui_wm_look_accent_bar(&under, &widget, 0, 0, cols);

  CTUI_TEST_ASSERT(rgb && rgb[0] == 0xff && rgb[1] == 0xff && rgb[2] == 0xff,
                   "the accent bar: its text in accent_text (95's white)");
  CTUI_TEST_ASSERT(ctui_wm_look_groove(&under, &widget, 1, 2, cols - 4) &&
                       ctui_wm_look_field(&under, &widget, 2, 0, 12) &&
                       ctui_wm_look_button(&under, &widget, 2, 13, 6,
                                           CTUI_LOOK_CTL_FOCUSED) &&
                       under.nnext == 4 && under.next[1].col == 3 &&
                       under.next[1].cols == cols - 4 &&
                       under.next[3].col == 14,
                   "a groove, a field and a button where they're asked for");
  CTUI_TEST_ASSERT(!ctui_wm_look_button(&under, &widget, 3, 0, 6, 0) &&
                       !ctui_wm_look_field(&under, &widget, 0, 0, 0) &&
                       under.nnext == 4,
                   "not below the widget, not 0 columns");

  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(screen->cells[0].ch == 'O' &&
                       screen->cells[0].fg == CTUI_COLOR_BLUE &&
                       screen->cells[0].color_mode == CTUI_COLOR_MODE_BASIC,
                   "puts_cut without a colour: the palette's");
  g_rgb = rgb;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(screen->cells[0].color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       screen->cells[0].fg_r == 0xff &&
                       screen->cells[0].bg == CTUI_COLOR_DEFAULT,
                   "with one: a 24-bit fg over the default bg (the bar shows)");
  g_rgb = NULL;
  ctui_drawn_under_end(&under);
  drawn_end();
  ctui_drawn_under_clear(&under);
  ctui_app_free(&app);
  ctui_screen_free(screen);

  return ctui_test_summary();
}
