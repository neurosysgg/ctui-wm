/* the markup view (src/markup/view.c): c-markup's lines drawn into a
 * compositor -- attributes, decorations, the theme's and a look's
 * colours, links selected by key and mouse, the scrollbar through a
 * style's control hook, link titles, <blink> and <marquee> by the view's
 * clock. The library itself is tested in c-markup. */
#include "markup/view.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a style's control hook: '#' down the bar, what was asked kept */
static CTUI_CONTROL bar_asked;

static int bar_hook(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                    int cols, const CTUI_CONTROL *control, unsigned char bg,
                    void *arg) {
  (void)cols;
  (void)arg;
  bar_asked = *control;

  for (int r = 0; r < control->rows; r++) {
    ctui_widget_putc(self, comp, row + r, col, '#', 0, bg);
  }

  return 1;
}

/* CSS's decoration styles and colours onto the cells */
static void test_view_decoration(void) {
  CTUI_COMPOSITOR *comp = ctui_compositor_create(2, 20);
  CTUI_WM_MARKUP_VIEW view = {0};
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 20, 2, &view, ctui_wm_markup_view_render, NULL);
  ctui_widget_init(&widget, comp);
  const char *text = "<p><span style='text-decoration: underline wavy red'>w"
                     "</span> <span style='text-decoration: underline "
                     "double'>d</span></p>";

  ctui_wm_markup_view_set(&view, cmarkup_html(text, strlen(text)));
  ctui_compositor_clear(comp);
  ctui_wm_markup_view_render(&widget, comp);
  const CTUI_CELL *a = &comp->cells[0];
  const CTUI_CELL *b = &comp->cells[2];

  CTUI_TEST_ASSERT(a->ch == 'w' && a->attr == CTUI_ATTR_UL(CTUI_UL_CURLY) &&
                       a->ul_mode != 0,
                   "wavy red: a curly underline in a colour of its own "
                   "(attr %x, mode %d)",
                   a->attr, a->ul_mode);
  CTUI_TEST_ASSERT(b->ch == 'd' && b->attr == CTUI_ATTR_UL(CTUI_UL_DOUBLE) &&
                       b->ul_mode == 0,
                   "double in the text's colour");
  ctui_wm_markup_view_set(&view, NULL);
  ctui_compositor_free(comp);
}

static void test_view(void) {
  CTUI_COMPOSITOR *comp = ctui_compositor_create(4, 20);
  CTUI_WM_MARKUP_VIEW view = {0};
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 20, 4, &view, ctui_wm_markup_view_render, NULL);
  ctui_widget_init(&widget, comp);
  const char *text = "# Hi\n\n**b** [one](u1)\n\nx\n\ny\n\n[two](u2)\n\nz\n";

  ctui_wm_markup_view_set(&view, cmarkup_md(text, strlen(text)));
  ctui_compositor_clear(comp);
  ctui_wm_markup_view_render(&widget, comp);
  CTUI_TEST_ASSERT(
      comp->cells[0].ch == 'H' && comp->cells[0].attr == CTUI_ATTR_BOLD &&
          comp->cells[60].ch == 'b' && comp->cells[60].attr == CTUI_ATTR_BOLD &&
          comp->cells[62].ch == 'o' &&
          comp->cells[62].attr == CTUI_ATTR_UNDERLINE,
      "drawn with its attributes: bold, a link underlined");
  CTUI_TEST_ASSERT(ctui_wm_markup_view_link(&view) == NULL,
                   "no link selected yet");
  CTUI_KEYPRESS_EVENT_DATA tab = {.type = CTUI_KEY_TAB};

  CTUI_TEST_ASSERT(ctui_wm_markup_view_key(&view, &tab) == 1 &&
                       strcmp(ctui_wm_markup_view_link(&view), "u1") == 0 &&
                       view.top == 0,
                   "Tab selects the first link shown");
  ctui_wm_markup_view_key(&view, &tab);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_markup_view_link(&view), "u2") == 0 &&
                       view.top > 0,
                   "the next one, scrolled to (top %d)", view.top);
  CTUI_KEYPRESS_EVENT_DATA back = {.type = CTUI_KEY_BACKTAB};

  ctui_wm_markup_view_key(&view, &back);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_markup_view_link(&view), "u1") == 0,
                   "Shift+Tab goes back");
  CTUI_KEYPRESS_EVENT_DATA home = {.type = CTUI_KEY_HOME};

  ctui_wm_markup_view_key(&view, &home);
  view.sel = -1;
  CTUI_MOUSE_EVENT_DATA click = {
      .action = CTUI_MOUSE_PRESS, .row = 3, .col = 3};

  CTUI_TEST_ASSERT(ctui_wm_markup_view_mouse(&view, &widget, &click) == 2 &&
                       strcmp(ctui_wm_markup_view_link(&view), "u1") == 0,
                   "a click on a link selects it and says so");
  ctui_compositor_clear(comp);
  ctui_wm_markup_view_render(&widget, comp);
  CTUI_TEST_ASSERT(comp->cells[62].bg == ctui_style_default.sel_bg,
                   "the selected link is highlighted");

  /* a style with a control hook: longer than the pane, laid out a column
   * narrower with a scrollbar in the last */
  CTUI_STYLE hooked = ctui_style_default;
  hooked.control = bar_hook;
  view.style = &hooked;
  ctui_wm_markup_view_key(&view, &home);
  ctui_compositor_clear(comp);
  ctui_wm_markup_view_render(&widget, comp);
  int lines = view.lines.nlines;
  CTUI_TEST_ASSERT(view.bar_shown && view.width == 19 &&
                       bar_asked.max == lines && bar_asked.span == 4 &&
                       bar_asked.rows == 4 && comp->cells[19].ch == '#',
                   "a scrollbar: %d lines, 4 shown, at the text's side", lines);
  CTUI_MOUSE_EVENT_DATA drag = {
      .action = CTUI_MOUSE_PRESS, .row = 0, .col = 19};

  ctui_wm_markup_view_mouse(&view, &widget, &drag); /* the thumb, at the top */
  drag =
      (CTUI_MOUSE_EVENT_DATA){.action = CTUI_MOUSE_MOTION, .row = 9, .col = 2};
  CTUI_TEST_ASSERT(ctui_wm_markup_view_mouse(&view, &widget, &drag) == 1 &&
                       view.top == lines - 4,
                   "dragged down past the pane: the end (%d)", view.top);
  drag.action = CTUI_MOUSE_RELEASE;
  ctui_wm_markup_view_mouse(&view, &widget, &drag);
  widget.h = 40;
  ctui_compositor_free(comp);
  comp = ctui_compositor_create(40, 20);
  ctui_widget_init(&widget, comp);
  ctui_wm_markup_view_render(&widget, comp);
  CTUI_TEST_ASSERT(!view.bar_shown && view.width == 20 && view.top == 0,
                   "all of it shown: the whole width again, no bar");
  ctui_wm_markup_view_free(&view);
  ctui_compositor_free(comp);
}

static void test_view_colours(void) {
  /* drawn: the theme's colour for text, a link keeps its own */
  CTUI_COMPOSITOR *comp = ctui_compositor_create(2, 30);
  CTUI_WM_MARKUP_VIEW view = {0};
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 30, 2, &view, ctui_wm_markup_view_render, NULL);
  ctui_widget_init(&widget, comp);
  const char *text = "<style>.e{color:red}</style><p>a <b class=e>b</b> "
                     "<a class=e href=u>c</a> <code class=e>d</code> plain</p>";

  ctui_wm_markup_view_set(&view, cmarkup_html(text, strlen(text)));
  ctui_compositor_clear(comp);
  ctui_wm_markup_view_render(&widget, comp);
  CTUI_TEST_ASSERT(comp->cells[0].fg != CTUI_COLOR_RED &&
                       comp->cells[2].fg == CTUI_COLOR_RED &&
                       comp->cells[2].attr & CTUI_ATTR_BOLD &&
                       comp->cells[4].fg == CTUI_COLOR_BLUE &&
                       comp->cells[6].color_mode == CTUI_COLOR_MODE_256 &&
                       comp->cells[6].fg == 1 && comp->cells[6].bg == 236,
                   "drawn: text red, the link blue, code red on its panel "
                   "(%d %d %d/%d)",
                   comp->cells[2].fg, comp->cells[4].fg, comp->cells[6].fg,
                   comp->cells[6].bg);
  CTUI_CELL roles[CMARKUP_ROLES];

  for (int r = 0; r < CMARKUP_ROLES; r++) {
    roles[r] =
        (CTUI_CELL){.color_mode = CTUI_COLOR_MODE_RGB, .fg_r = 200, .bg_r = 10};
  }

  roles[CMARKUP_RED].fg_r = 230;
  roles[CMARKUP_RED].fg_g = 120;
  roles[CMARKUP_RED].bg_r = 99; /* only its foreground counts */
  view.roles = roles;
  ctui_compositor_clear(comp);
  ctui_wm_markup_view_render(&widget, comp);
  CTUI_TEST_ASSERT(comp->cells[2].fg_r == 230 && comp->cells[2].fg_g == 120 &&
                       comp->cells[2].bg_r == 10 && comp->cells[0].fg_r == 200,
                   "a look's roles: the hue's ink on the page's paper");
  ctui_wm_markup_view_free(&view);
  ctui_compositor_free(comp);
}

/* the view's link titles */
static void test_view_link_titles(void) {
  CTUI_WM_MARKUP_VIEW view = {0};
  const char *text = "[x](/x 'T')";

  ctui_wm_markup_view_set(&view, cmarkup_md(text, strlen(text)));
  cmarkup_layout(view.doc, 20, &view.lines);
  CTUI_TEST_ASSERT(ctui_wm_markup_view_link_title(&view, 0) &&
                       !strcmp(ctui_wm_markup_view_link_title(&view, 0), "T") &&
                       !ctui_wm_markup_view_link_title(&view, 1) &&
                       !ctui_wm_markup_view_link_title(&view, -1),
                   "the view's: a link's title, none out of range");
  ctui_wm_markup_view_free(&view);
}

/* the row of a 20 x 3 view's draw, as text */
static const char *drawn_row(CTUI_COMPOSITOR *comp, int row_at) {
  static char buf[64];
  for (int c = 0; c < 20; c++) {
    unsigned ch = comp->cells[row_at * 20 + c].ch;
    buf[c] = ch >= 32 && ch < 127 ? (char)ch : '?';
  }

  buf[20] = '\0';
  return buf;
}

/* <blink> and <marquee> drawn by the view's clock */
static void test_view_blink_marquee(void) {
  /* drawn: 20 x 3 */
  CTUI_COMPOSITOR *comp = ctui_compositor_create(3, 20);
  CTUI_WM_MARKUP_VIEW view = {0};
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 20, 3, &view, ctui_wm_markup_view_render, NULL);
  ctui_widget_init(&widget, comp);
  const char *page = "<p>x <blink>on</blink></p><marquee>go</marquee>";

  ctui_wm_markup_view_set(&view, cmarkup_html(page, strlen(page)));
  ctui_compositor_clear(comp);
  ctui_wm_markup_view_render(&widget, comp);
  CTUI_TEST_ASSERT(!strncmp(drawn_row(comp, 0), "x on", 4) &&
                       !strncmp(drawn_row(comp, 2), "go", 2) && !view.moving,
                   "no clock: blink shown, the marquee still ('%s')",
                   drawn_row(comp, 2));
  view.clock_ms = 1000; /* blink on; the marquee 8 steps in: at column 12 */
  ctui_compositor_clear(comp);
  ctui_wm_markup_view_render(&widget, comp);
  CTUI_TEST_ASSERT(!strncmp(drawn_row(comp, 0), "x on", 4) &&
                       !strcmp(drawn_row(comp, 2), "            go      ") &&
                       view.moving,
                   "1 s: blink on, the marquee 8 columns in from the right "
                   "('%s')",
                   drawn_row(comp, 2));
  view.clock_ms = 1625; /* blink off (1.5-2 s); 13 steps: column 7 */
  ctui_compositor_clear(comp);
  ctui_wm_markup_view_render(&widget, comp);
  CTUI_TEST_ASSERT(!strncmp(drawn_row(comp, 0), "x   ", 4),
                   "the second half second: blink off ('%s')",
                   drawn_row(comp, 0));
  CTUI_TEST_ASSERT(!strcmp(drawn_row(comp, 2), "       go           "),
                   "the marquee 13 columns in ('%s')", drawn_row(comp, 2));
  view.clock_ms = 125 * 21; /* 21 steps: half out on the left */
  ctui_compositor_clear(comp);
  ctui_wm_markup_view_render(&widget, comp);
  CTUI_TEST_ASSERT(!strcmp(drawn_row(comp, 2), "o                   "),
                   "going out on the left ('%s')", drawn_row(comp, 2));
  CTUI_TEST_ASSERT(comp->cells[2].attr == 0 || !(comp->cells[2].attr & 0x80),
                   "the blink bit never reaches a cell");
  ctui_wm_markup_view_free(&view);
  ctui_compositor_free(comp);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_view_decoration();
  test_view();
  test_view_colours();
  test_view_link_titles();
  test_view_blink_marquee();

  return ctui_test_summary();
}
