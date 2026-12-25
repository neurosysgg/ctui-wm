/* The overlay frame (widgets/frame.c): the content inset by
 * CTUI_WM_FRAME_MARGIN, the border and padding filled with the popup's bg
 * (the text tier: the stroke is a kitty image), a box too small for the
 * margin handing the content all of it, and "popups" in the config. */
/* mkstemp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/config.h"
#include "widgets/frame.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* the whole screen, then the frame's own layout (as the zone's
 * root_layout() does) */
static void root_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
  ctui_wm_frame_layout(self, comp);
}

/* fills its box with 'x', so the inset shows */
static void xs_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  for (int row = 0; row < self->h; row++) {
    for (int col = 0; col < self->w; col++) {
      ctui_widget_putc(self, comp, row, col, 'x', CTUI_COLOR_DEFAULT,
                       CTUI_COLOR_DEFAULT);
    }
  }
}

static CTUI_SCREEN *render(CTUI_WIDGET *frame, int rows, int cols) {
  frame->layout = root_layout;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET *widgets[] = {frame};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static unsigned char bg_at(CTUI_SCREEN *screen, int row, int col) {
  return screen->cells[row * screen->cols + col].bg;
}

static void test_inset(void) {
  unsigned char rgb[3] = {0x55, 0x55, 0x55};
  CTUI_WIDGET content = ctui_widget_make(0, 0, 0, 0, NULL, xs_render, NULL);
  CTUI_WIDGET *frame = ctui_wm_frame_wrap(&content, rgb, 0, CTUI_COLOR_BLUE);
  CTUI_SCREEN *screen = render(frame, 5, 10);

  CTUI_TEST_ASSERT(content.x == 2 && content.y == 1 && content.w == 6 &&
                       content.h == 3,
                   "the content is inset a row down and two columns across");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "  xxxxxx  ") &&
                       ctui_test_row_contains(screen, 3, "  xxxxxx  "),
                   "the content's rows sit between the padding");
  CTUI_TEST_ASSERT(ctui_test_cell(screen, 0, 4) == ' ' &&
                       ctui_test_cell(screen, 4, 4) == ' ' &&
                       ctui_test_cell(screen, 2, 1) == ' ',
                   "nothing of the content in the border or padding");
  CTUI_TEST_ASSERT(bg_at(screen, 0, 0) == CTUI_COLOR_BLUE &&
                       bg_at(screen, 4, 9) == CTUI_COLOR_BLUE &&
                       bg_at(screen, 2, 1) == CTUI_COLOR_BLUE,
                   "border and padding are the popup's bg");
  ctui_screen_free(screen);
  free(frame->widget_data);
  free(frame);
}

static void test_too_small(void) {
  unsigned char rgb[3] = {0, 0, 0};
  CTUI_WIDGET content = ctui_widget_make(0, 0, 0, 0, NULL, xs_render, NULL);
  CTUI_WIDGET *frame = ctui_wm_frame_wrap(&content, rgb, 1, CTUI_COLOR_DEFAULT);
  CTUI_SCREEN *screen = render(frame, 2, 4);

  CTUI_TEST_ASSERT(content.x == 0 && content.y == 0 && content.w == 4 &&
                       content.h == 2 &&
                       ctui_test_row_contains(screen, 0, "xxxx"),
                   "no room for the margin: the content gets the whole box");
  ctui_screen_free(screen);
  free(frame->widget_data);
  free(frame);
}

static CTUI_WM_CONFIG *load(const char *json, char *err, size_t cap) {
  char path[] = "/tmp/ctui-wm-frame-test-XXXXXX";
  int fd = mkstemp(path);

  if (fd < 0) {
    return NULL;
  }

  (void)!write(fd, json, strlen(json));
  close(fd);
  CTUI_WM_CONFIG *config = ctui_wm_config_load(path, err, cap);

  unlink(path);
  return config;
}

static void test_config(void) {
  char err[256] = "";
  const char *screens =
      "\"screens\": {\"DP-1\": {\"zones\": {\"a\": "
      "{\"rect\": {\"x\": 0, \"y\": 0, \"w\": \"100%\", \"h\": \"30px\"}, \"content\": "
      "{\"widget\": \"clock\"}}}}}";
  char json[512];
  snprintf(json, sizeof json, "{%s}", screens);
  CTUI_WM_CONFIG *config = load(json, err, sizeof err);

  CTUI_TEST_ASSERT(config && config->popups.border && !config->popups.rounded &&
                       !config->popups.has_rgb && config->popups.rows == 2 &&
                       config->popups.cols == 4,
                   "no \"popups\": framed, square, kitty's color8; 2 rows "
                   "and 4 columns more");
  ctui_wm_config_free(config);

  snprintf(json, sizeof json,
           "{\"popups\": {\"color\": \"#336699\", \"rounded\": true}, %s}",
           screens);
  config = load(json, err, sizeof err);
  CTUI_TEST_ASSERT(config && config->popups.has_rgb &&
                       config->popups.rgb[0] == 0x33 &&
                       config->popups.rgb[2] == 0x99 && config->popups.rounded,
                   "\"color\" and \"rounded\" are read");
  ctui_wm_config_free(config);

  snprintf(json, sizeof json, "{\"popups\": {\"border\": false}, %s}", screens);
  config = load(json, err, sizeof err);
  CTUI_TEST_ASSERT(config && !config->popups.border &&
                       config->popups.rows == 0 && config->popups.cols == 0,
                   "\"border\": false: popups keep their old size");
  ctui_wm_config_free(config);

  snprintf(json, sizeof json, "{\"popups\": {\"color\": \"grey\"}, %s}",
           screens);
  config = load(json, err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "#rrggbb"),
                   "a color that isn't #rrggbb is an error");
  ctui_wm_config_free(config);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_inset();
  test_too_small();
  test_config();

  return ctui_test_summary();
}
