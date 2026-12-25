/* The art widget (widgets/art.c): text art parsing (ANSI colors, tabs,
 * wide glyphs), centering and clipping, the image path's PNG check and
 * ImageMagick conversion, and an image drawn as a placeholder block. */
/* mkdtemp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/art.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_SCREEN *render(CTUI_WM_ART *art, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, art, ctui_wm_art_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static CTUI_CELL *cell(CTUI_WM_ART *art, int row, int col) {
  return &art->cells[row * art->cols + col];
}

static void test_plain(void) {
  CTUI_WM_ART art = {.fg = CTUI_COLOR_GREEN, .bg = CTUI_COLOR_DEFAULT};
  ctui_wm_art_parse(&art, " /\\_/\\\n( o.o )\n > ^ <\n");
  CTUI_TEST_ASSERT(art.rows == 3 && art.cols == 7,
                   "three lines, as wide as the widest; a trailing newline "
                   "adds no row");
  CTUI_TEST_ASSERT(cell(&art, 0, 1)->ch == '/' && cell(&art, 0, 6)->ch == ' ' &&
                       cell(&art, 0, 1)->fg == CTUI_COLOR_GREEN &&
                       cell(&art, 0, 1)->color_mode == CTUI_COLOR_MODE_BASIC,
                   "short lines are padded; default colors become the "
                   "widget's fg/bg");

  CTUI_SCREEN *screen = render(&art, 5, 11);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "   /\\_/\\") &&
                       ctui_test_row_contains(screen, 2, "  ( o.o )") &&
                       ctui_test_row_contains(screen, 3, "   > ^ <"),
                   "the block is centered both ways");
  ctui_screen_free(screen);

  screen = render(&art, 1, 3);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "o.o"),
                   "a block bigger than the widget shows its middle");
  ctui_screen_free(screen);
  free(art.cells);
}

static void test_tabs_wide_controls(void) {
  CTUI_WM_ART art = {0};
  ctui_wm_art_parse(&art, "a\tb\r\n猫x\x07");
  CTUI_TEST_ASSERT(art.rows == 2 && art.cols == 9 &&
                       cell(&art, 0, 8)->ch == 'b',
                   "a tab pads to the next multiple of 8; CR is dropped");
  CTUI_TEST_ASSERT(cell(&art, 1, 0)->ch == 0x732B &&
                       cell(&art, 1, 1)->ch == CTUI_CELL_CONT &&
                       cell(&art, 1, 2)->ch == 'x' &&
                       cell(&art, 1, 3)->ch == ' ',
                   "a wide glyph takes two cells; control bytes are dropped");
  free(art.cells);
}

static void test_ansi(void) {
  CTUI_WM_ART art = {.fg = CTUI_COLOR_DEFAULT, .bg = CTUI_COLOR_DEFAULT};
  ctui_wm_art_parse(&art, "\x1b[31mR\x1b[0mD\x1b[91mB"
                          "\x1b[38;5;196mI\x1b[38;2;1;2;3mT"
                          "\x1b[48;2;4;5;6mX\x1b[39mY\x1b[49;32mG"
                          "\x1b]8;;http://x\x1b\\\x1b[2Kz\x1b(B.");
  CTUI_TEST_ASSERT(cell(&art, 0, 0)->ch == 'R' &&
                       cell(&art, 0, 0)->fg == CTUI_COLOR_RED &&
                       cell(&art, 0, 0)->color_mode == CTUI_COLOR_MODE_BASIC,
                   "SGR 31 is the terminal's own red");
  CTUI_TEST_ASSERT(cell(&art, 0, 1)->fg == CTUI_COLOR_DEFAULT, "SGR 0 resets");
  CTUI_TEST_ASSERT(cell(&art, 0, 2)->color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       cell(&art, 0, 2)->fg_r == 0xff &&
                       cell(&art, 0, 2)->fg_g == 0,
                   "a bright color (91) becomes xterm's RGB, over a basic bg");
  CTUI_TEST_ASSERT(cell(&art, 0, 3)->fg_r == 0xff &&
                       cell(&art, 0, 3)->fg_g == 0 &&
                       cell(&art, 0, 3)->fg_b == 0,
                   "38;5;196 is the 256-color cube's red");
  CTUI_TEST_ASSERT(cell(&art, 0, 4)->fg_r == 1 && cell(&art, 0, 4)->fg_b == 3,
                   "38;2;r;g;b is truecolor");
  CTUI_WM_ART big = {.fg = CTUI_COLOR_DEFAULT, .bg = CTUI_COLOR_DEFAULT};

  ctui_wm_art_parse(&big, "\x1b[99999999999;38;5;4444444444mQ");
  CTUI_TEST_ASSERT(big.cols == 1 && big.cells[0].ch == 'Q' &&
                       big.cells[0].fg == CTUI_COLOR_DEFAULT,
                   "numbers too big for an int mean nothing (fuzz: overflow)");
  free(big.cells);
  CTUI_CELL *x = cell(&art, 0, 5);
  CTUI_TEST_ASSERT(x->color_mode == CTUI_COLOR_MODE_RGB && x->fg_r == 1 &&
                       x->bg_r == 4 && x->bg_b == 6,
                   "an RGB bg makes an RGB cell, keeping the fg");
  CTUI_CELL *y = cell(&art, 0, 6);

  CTUI_TEST_ASSERT(y->color_mode == CTUI_COLOR_MODE_RGB && y->fg_r == 0xe5 &&
                       y->bg_g == 5,
                   "a default fg over an RGB bg falls back to xterm white");
  CTUI_TEST_ASSERT(cell(&art, 0, 7)->color_mode == CTUI_COLOR_MODE_BASIC &&
                       cell(&art, 0, 7)->fg == CTUI_COLOR_GREEN &&
                       cell(&art, 0, 7)->bg == CTUI_COLOR_DEFAULT,
                   "49 drops the bg in the same SGR as 32 sets a fg");
  CTUI_TEST_ASSERT(art.cols == 10 && cell(&art, 0, 8)->ch == 'z' &&
                       cell(&art, 0, 9)->ch == '.',
                   "OSC, other CSI and charset escapes leave nothing behind");

  CTUI_SCREEN *screen = render(&art, 1, 10);
  CTUI_CELL *on = &screen->cells[5];

  CTUI_TEST_ASSERT(on->ch == 'X' && on->color_mode == CTUI_COLOR_MODE_RGB &&
                       on->bg_b == 6,
                   "cells render in their own color mode");
  ctui_screen_free(screen);
  free(art.cells);
}

static void test_png(const char *dir) {
  char path[512];
  char out[512];
  char err[256];
  char cache[512];

  snprintf(cache, sizeof cache, "%s/cache", dir);

  snprintf(path, sizeof path, "%s/a.png", dir);
  FILE *file = fopen(path, "wb");

  if (file) {
    fwrite("\x89PNG\r\n\x1a\nrest", 1, 12, file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }

  CTUI_TEST_ASSERT(
      ctui_wm_art_png(path, cache, out, sizeof out, err, sizeof err) == 0 &&
          strcmp(out, path) == 0,
      "a PNG (by its magic, whatever the name) is used in place");

  snprintf(path, sizeof path, "%s/missing.jpg", dir);
  CTUI_TEST_ASSERT(
      ctui_wm_art_png(path, cache, out, sizeof out, err, sizeof err) == -1 &&
          strstr(err, "missing.jpg"),
      "a missing image is an error naming it");

  if (system("command -v magick >/dev/null") != 0) {
    printf("  --  skipping the conversion checks: no magick\n");
    return;
  }

  snprintf(path, sizeof path, "%s/b.ppm", dir);
  file = fopen(path, "wb");

  if (file) {
    fwrite("P6 1 1 255\n\xff\x00\x00", 1, 14, file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }

  CTUI_TEST_ASSERT(
      ctui_wm_art_png(path, cache, out, sizeof out, err, sizeof err) == 0 &&
          strncmp(out, cache, strlen(cache)) == 0,
      "anything else is converted into the cache");
  file = fopen(out, "rb");
  char head[8] = {0};

  if (file) {
    CTUI_TEST_ASSERT(fread(head, 1, 8, file) == 8,
                     "the conversion is readable");
    fclose(file);
  }

  CTUI_TEST_ASSERT(memcmp(head, "\x89PNG", 4) == 0, "... and is a PNG");
  struct stat before;
  struct stat after;
  stat(out, &before);
  char again[512];

  ctui_wm_art_png(path, cache, again, sizeof again, err, sizeof err);
  stat(again, &after);
  CTUI_TEST_ASSERT(strcmp(again, out) == 0 && before.st_ino == after.st_ino,
                   "a conversion newer than its source is reused");

  /* a relative name starting with "-" is a file, not an option */
  char cwd[512];
  if (getcwd(cwd, sizeof cwd) && chdir(dir) == 0) {
    file = fopen("-d.ppm", "wb");
    if (file) {
      fwrite("P6 1 1 255\n\x00\xff\x00", 1, 14, file);
      fclose(file);
    }

    else {
      CTUI_TEST_ASSERT(0, "can't write -d.ppm");
    }

    CTUI_TEST_ASSERT(
        ctui_wm_art_png("-d.ppm", cache, out, sizeof out, err, sizeof err) == 0,
        "a relative \"-d.ppm\" converts (%s)", err);
    CTUI_TEST_ASSERT(chdir(cwd) == 0, "back");
  }

  snprintf(path, sizeof path, "%s/c.jpg", dir);
  file = fopen(path, "wb");

  if (file) {
    fwrite("not an image", 1, 12, file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }

  CTUI_TEST_ASSERT(
      ctui_wm_art_png(path, cache, out, sizeof out, err, sizeof err) == -1 &&
          strstr(err, "couldn't convert"),
      "a file ImageMagick can't read is an error");
}

static void test_image_render(void) {
  CTUI_WM_ART art = {
      .png = "/x.png", .image_id = 0xA70001, .bg = CTUI_COLOR_DEFAULT};
  CTUI_SCREEN *screen = render(&art, 3, 4);
  CTUI_CELL *top_left = &screen->cells[0];
  CTUI_CELL *bottom_right = &screen->cells[2 * 4 + 3];

  CTUI_TEST_ASSERT(top_left->ch == CTUI_GFX_KITTY_PLACEHOLDER &&
                       bottom_right->ch == CTUI_GFX_KITTY_PLACEHOLDER &&
                       top_left->fg_r == 0xA7 && top_left->fg_b == 0x01 &&
                       top_left->kitty_row == 1 && bottom_right->kitty_row == 3,
                   "an image fills the widget with placeholders, row by row");
  CTUI_TEST_ASSERT(art.placed_cols == 4 && art.placed_rows == 3,
                   "... placed at the widget's size");
  ctui_screen_free(screen);

  art.image_id = 0;
  screen = render(&art, 2, 2);
  CTUI_TEST_ASSERT(screen->cells[0].ch == ' ',
                   "without kitty (no image id) it stays blank");
  ctui_screen_free(screen);
}

int main(void) {
  ctui_log_init(E_ALL);
  char dir[] = "/tmp/ctui-wm-art-XXXXXX";

  if (!mkdtemp(dir)) {
    return 1;
  }

  test_plain();
  test_tabs_wide_controls();
  test_ansi();
  test_png(dir);
  test_image_render();

  char cmd[128];
  snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
  CTUI_TEST_ASSERT(system(cmd) == 0, "temp dir removed");

  return ctui_test_summary();
}
