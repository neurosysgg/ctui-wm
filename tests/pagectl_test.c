/* a page's form controls drawn in the look (src/webview/pagectl.c over
 * markup/view.c and widgets/drawn.c's controls under text): where the
 * look is on in kitty the view leaves their edges blank and their text on
 * the terminal's background, says where each one is, and each is put
 * under its text at its screen cell -- moved when the page scrolls, taken
 * away when it goes; without the look the text as it was. */
#define _GNU_SOURCE

#include "look/png.h"
#include "markup/markup.h"
#include "webview/pagectl.h"
#include "webview/pagelook.h"

#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

#include <inttypes.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char PAGE[] =
    "<p>Find: <input placeholder=x size=2> <button>Go</button></p>"
    "<p><input type=checkbox checked> yes <select><option>a</select></p>"
    "<p>one</p><p>two</p><p>three</p><p>four</p>";

static CTUI_COMPOSITOR *g_comp;
static CTUI_WM_MARKUP_VIEW g_view;
static CTUI_WIDGET g_widget;
static CTUI_DRAWN_UNDER g_under;
/* the picture files made */
static CTUI_WM_PAGECTL_PICS g_pics;
static CTUI_CELL g_roles[CMARKUP_ROLES];

static void draw(void) {
  ctui_compositor_clear(g_comp);
  ctui_wm_pagectl_draw(&g_view, &g_widget, g_comp, &g_under, 0x112233);
}

static const CTUI_CELL *cell(int row, int col) {
  return &g_comp->cells[(g_widget.y + row) * g_comp->cols + g_widget.x + col];
}

static int ctl_is(int i, int row, int col, int cols, int ctl) {
  if (i >= g_view.nctls) {
    return 0;
  }

  const CTUI_WM_MARKUP_VIEW_CTL *view_ctl = &g_view.ctls[i];
  return view_ctl->row == row && view_ctl->col == col &&
         view_ctl->cols == cols && view_ctl->ctl == ctl;
}

static int put_is(int i, int row, int col, int cols) {
  return i < g_under.nput && g_under.put[i].id && g_under.put[i].row == row &&
         g_under.put[i].col == col && g_under.put[i].cols == cols;
}

static void test_mapping(void) {
  CTUI_LOOK_CONTROL control =
      ctui_wm_pagectl_control(CMARKUP_CTL_SELECT, 0xabcdef);
  CTUI_TEST_ASSERT(control.kind == CTUI_LOOK_CTL_FIELD &&
                       control.glyph == CTUI_LOOK_GLYPH_DOWN &&
                       control.under == (CTUI_LOOK_CTL_TINT | 0xabcdefu),
                   "a drop-down: a field with ▾, on the paper");
  control = ctui_wm_pagectl_control(
      CMARKUP_CTL_CHECK | CMARKUP_CTL_ON | CMARKUP_CTL_OFF, 0);
  CTUI_TEST_ASSERT(control.kind == CTUI_LOOK_CTL_CHECK &&
                       control.flags ==
                           (CTUI_LOOK_CTL_CHECKED | CTUI_LOOK_CTL_OFF),
                   "a disabled checked box: CHECKED and OFF");
  CTUI_TEST_ASSERT(ctui_wm_pagectl_control(CMARKUP_CTL_BUTTON, 0).kind ==
                           CTUI_LOOK_CTL_BUTTON &&
                       ctui_wm_pagectl_control(CMARKUP_CTL_FIELD, 0).kind ==
                           CTUI_LOOK_CTL_FIELD &&
                       ctui_wm_pagectl_control(CMARKUP_CTL_RADIO, 0).kind ==
                           CTUI_LOOK_CTL_RADIO,
                   "a button raised, a field sunken, a radio button round");
}

static void test_drawn(void) {
  drawn_begin();
  CTUI_LOOK look;
  ctui_look_builtin("win95", &look);
  ctui_wm_pagelook_roles(&look, g_roles);
  g_view.roles = g_roles;
  ctui_wm_markup_view_set(&g_view, cmarkup_html(PAGE, strlen(PAGE)));
  draw();
  CTUI_TEST_ASSERT(g_view.controls == 1 && g_view.nctls == 4,
                   "in a look in kitty: controls drawn, four on the page "
                   "(%d)",
                   g_view.nctls);
  CTUI_TEST_ASSERT(
      ctl_is(0, 0, 6, 6, CMARKUP_CTL_FIELD) &&
          ctl_is(1, 0, 13, 6, CMARKUP_CTL_BUTTON) &&
          ctl_is(2, 2, 0, 2, CMARKUP_CTL_CHECK | CMARKUP_CTL_ON) &&
          ctl_is(3, 2, 6, 7, CMARKUP_CTL_SELECT),
      "where each is: the field over \"[ x… ]\", the button over \"[ Go ]\", "
      "the check box two cells (its space), the drop-down over \"[ a ▾ ]\"");
  CTUI_TEST_ASSERT(cell(0, 6)->ch == ' ' && cell(0, 8)->ch == 'x' &&
                       cell(0, 11)->ch == ' ' && cell(0, 15)->ch == 'G' &&
                       cell(0, 18)->ch == ' ' && cell(2, 0)->ch == ' ' &&
                       cell(2, 10)->ch == ' ',
                   "their edges blank (brackets, ☑, ▾), their text kept");
  CTUI_TEST_ASSERT(cell(0, 15)->color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       cell(0, 15)->bg == CTUI_COLOR_DEFAULT &&
                       cell(0, 6)->bg == CTUI_COLOR_DEFAULT &&
                       cell(0, 0)->color_mode == CTUI_COLOR_MODE_RGB,
                   "a control's cells on the terminal's background (where "
                   "the image below shows), the page's on its paper");
  const unsigned char *trie_at = look.color[CTUI_LOOK_TEXT];

  CTUI_TEST_ASSERT(cell(0, 15)->fg_r == trie_at[0] &&
                       cell(0, 15)->fg_g == trie_at[1] &&
                       cell(0, 15)->fg_b == trie_at[2],
                   "a label in the look's text colour");
  CTUI_TEST_ASSERT(g_under.nput == 4 && put_is(0, 4, 9, 6) &&
                       put_is(1, 4, 16, 6) && put_is(2, 6, 3, 2) &&
                       put_is(3, 6, 9, 7) &&
                       g_under.put[0].id != g_under.put[1].id,
                   "each put under its text at its screen cell (1-based, the "
                   "widget at 2,3)");
  unsigned int field = g_under.put[0].id;

  draw();
  CTUI_TEST_ASSERT(g_under.nput == 4 && g_under.put[0].id == field,
                   "drawn again: the same images");

  g_view.top = 2;
  draw();
  CTUI_TEST_ASSERT(g_view.nctls == 2 && g_under.nput == 2 &&
                       put_is(0, 4, 3, 2) && put_is(1, 4, 9, 7),
                   "scrolled two lines: the field and button gone, the rest "
                   "moved up");
  const char *plain = "<p>no controls</p>";

  ctui_wm_markup_view_set(&g_view, cmarkup_html(plain, strlen(plain)));
  draw();
  CTUI_TEST_ASSERT(g_view.nctls == 0 && g_under.nput == 0,
                   "a page without any: none left put");
  ctui_wm_markup_view_set(&g_view, cmarkup_html(PAGE, strlen(PAGE)));
  draw();
  ctui_drawn_under_clear(&g_under);
  CTUI_TEST_ASSERT(g_under.nput == 0 && g_under.put == NULL && g_under.base,
                   "cleared: all taken away, its placement ids kept");
  drawn_end();

  draw();
  CTUI_TEST_ASSERT(g_view.controls == 0 && g_view.nctls == 0 &&
                       g_under.nput == 0 && cell(0, 6)->ch == '[' &&
                       cell(2, 0)->ch == 0x2611,
                   "no look: the brackets and ☑ as text, nothing put");
  free(g_under.put);
  free(g_under.next);
  g_view.roles = NULL;
}

/* a one-line bordered box and an inline badge as chips: one line, a frame
 * under each, their text in its own colours; box drawing again without
 * the look */
static void test_chips(void) {
  static const char page[] =
      "<style>.n{border:1px solid} .b{border:1px solid}</style>"
      "<div class=n>A <a href=x>notice</a></div>"
      "<p>x <span class=b>MIT</span> y</p>";
  drawn_begin();
  CTUI_LOOK look;
  ctui_look_builtin("win95", &look);
  ctui_wm_pagelook_roles(&look, g_roles);
  g_view.roles = g_roles;
  ctui_wm_markup_view_set(&g_view, cmarkup_html(page, strlen(page)));
  draw();
  CTUI_TEST_ASSERT(g_view.lines.nlines == 3 && g_view.nctls == 1 &&
                       g_view.lines.nframes == 1 &&
                       g_view.lines.frames[0].cols == 40 &&
                       ctl_is(0, 2, 2, 5, CMARKUP_CTL_CHIP),
                   "laid out with chips: the box one line, a frame in its "
                   "style over all of it, the badge's over │MIT│ (%d lines, "
                   "%d)",
                   g_view.lines.nlines, g_view.nctls);
  CTUI_TEST_ASSERT(cell(0, 0)->ch == ' ' && cell(0, 39)->ch == ' ' &&
                       cell(0, 2)->ch == 'A' && cell(2, 2)->ch == ' ' &&
                       cell(2, 3)->ch == 'M',
                   "the edges blank, the text kept");
  CTUI_CELL link = g_roles[CMARKUP_LINK];

  CTUI_TEST_ASSERT(cell(0, 4)->bg == CTUI_COLOR_DEFAULT &&
                       cell(0, 4)->fg_r == link.fg_r &&
                       cell(0, 4)->fg_b == link.fg_b,
                   "a link in a chip in the link's colour, over the frame");
  CTUI_TEST_ASSERT(g_under.nput == 2 &&
                       ctui_wm_pagectl_control(CMARKUP_CTL_CHIP, 0).kind ==
                           CTUI_LOOK_CTL_FRAME,
                   "each put under its text, as a frame");
  g_view.sel = 0;
  draw();
  int focus = -1;

  for (int i = 0; i < g_view.nctls; i++) {
    focus = g_view.ctls[i].ctl == CMARKUP_CTL_FOCUS ? i : focus;
  }

  CTUI_TEST_ASSERT(
      cell(0, 4)->bg == CTUI_COLOR_DEFAULT && cell(0, 4)->fg_r == link.fg_r &&
          cell(0, 4)->fg_b == link.fg_b && focus >= 0 &&
          g_view.ctls[focus].row == 0 && g_view.ctls[focus].col <= 4 &&
          g_view.ctls[focus].col + g_view.ctls[focus].cols > 4 &&
          g_view.ctls[focus].ink ==
              (CTUI_LOOK_CTL_TINT | (uint32_t)link.fg_r << 16 |
               (uint32_t)link.fg_g << 8 | link.fg_b),
      "the selected link keeps its colours, a focus rectangle listed round "
      "it in them (n3)");
  CTUI_LOOK_CONTROL control = ctui_wm_pagectl_focus(
      CTUI_LOOK_CTL_TINT | 0x0000ee, CTUI_LOOK_CTL_TINT | 0xffffff);

  CTUI_TEST_ASSERT(control.kind == CTUI_LOOK_CTL_BOX &&
                       control.box == CTUI_LOOK_BOX_DOTTED &&
                       control.sides == 0xf &&
                       (control.place & CTUI_LOOK_BOX_FLUSH) &&
                       (control.place & CTUI_LOOK_BOX_FLUSH_X) &&
                       control.tint == (CTUI_LOOK_CTL_TINT | 0x0000ee) &&
                       control.fill == (CTUI_LOOK_CTL_TINT | 0xffffff),
                   "the focus rectangle: dotted all round at the cells' "
                   "edges, in the link's ink, on its ground");
  g_view.sel = -1;
  drawn_end();
  draw();
  CTUI_TEST_ASSERT(g_view.lines.nlines == 5 && g_view.nctls == 0 &&
                       !strncmp(g_view.lines.text + g_view.lines.runs[0].off,
                                "┌", strlen("┌")),
                   "no look: laid out again, box drawing (%d lines)",
                   g_view.lines.nlines);
  free(g_under.put);
  free(g_under.next);
  memset(&g_under, 0, sizeof g_under);
  g_view.roles = NULL;
}

/* what spans lines (n2): a table, a code block and a rule put a row at a
 * time under their text, nested ones over those they're in, moved as the
 * page scrolls; the cells over them on the terminal's background */
static void test_frames(void) {
  static const char page[] =
      "<table><tr><td>a</td><td>b</td></tr></table><pre>code</pre><hr>"
      "<p>end</p>";
  drawn_begin();
  CTUI_LOOK look;
  ctui_look_builtin("win95", &look);
  ctui_wm_pagelook_roles(&look, g_roles);
  g_view.roles = g_roles;
  ctui_wm_markup_view_set(&g_view, cmarkup_html(page, strlen(page)));
  g_view.top = 0;
  draw();
  /* table: lines 0-2 (raised), its two cells line 1; the code line 4; the
   * rule line 6 -- 5 rows shown: lines 0-4; placed at 1-based screen
   * cells (the pane at row 3, column 2) */
  int table = 0;
  int cells = 0;
  int field = 0;
  int rule = 0;

  for (int i = 0; i < g_under.nput; i++) {
    const CTUI_DRAWN_PUT *drawn_put = &g_under.put[i];
    table += drawn_put->z == CTUI_DRAWN_UNDER_Z - 64 && drawn_put->cols == 9;
    cells += drawn_put->z == CTUI_DRAWN_UNDER_Z - 63 && drawn_put->row == 5;
    field +=
        drawn_put->row == 8 && drawn_put->col == 3 && drawn_put->cols == 40;
    rule += drawn_put->row == 10;
  }

  CTUI_TEST_ASSERT(g_view.lines.nframes == 5 && table == 3 && cells == 2 &&
                       field == 1 && rule == 0,
                   "a row each: the table's three, its cells over it, the "
                   "code's field; the rule below the pane not put (%d %d %d "
                   "%d, %d frames)",
                   table, cells, field, rule, g_view.lines.nframes);
  CTUI_TEST_ASSERT(cell(1, 2)->ch == 'a' &&
                       cell(1, 2)->color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       cell(1, 0)->color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       cell(0, 0)->color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       cell(3, 0)->color_mode == CTUI_COLOR_MODE_RGB,
                   "the cells over frames on the terminal's background, the "
                   "rest on the paper");
  CMARKUP_FRAME frame = {.first = 3,
                         .last = 5,
                         .cols = 4,
                         .style = CMARKUP_FRAME_ERROR,
                         .flush = CMARKUP_FLUSH_ROWS};
  CTUI_LOOK_CONTROL control = ctui_wm_pagectl_frame(&frame, 3, 0x112233, 0, 0);
  CTUI_LOOK_CONTROL look_control =
      ctui_wm_pagectl_frame(&frame, 5, 0x112233, 0, 0);

  CTUI_TEST_ASSERT(
      control.kind == CTUI_LOOK_CTL_BOX && control.span == 4 &&
          control.place == (CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_FLUSH) &&
          look_control.place == (CTUI_LOOK_BOX_BOTTOM | CTUI_LOOK_BOX_FLUSH) &&
          !control.under && (control.tint & 0xffffffu) == 0xc82020u,
      "an error's icon: red, clear round it; its top and bottom "
      "rows");
  frame.style = CMARKUP_CSS_BORDER_SOLID;
  control = ctui_wm_pagectl_frame(&frame, 4, 0x112233,
                                  CTUI_LOOK_CTL_TINT | 0x445566, 0);
  CTUI_TEST_ASSERT(
      control.place == 0 && control.under == (CTUI_LOOK_CTL_TINT | 0x112233u) &&
          control.tint == (CTUI_LOOK_CTL_TINT | 0x445566u) && !control.fill,
      "a flat line: in the ink, over the paper; a middle row "
      "(no edge rows: nothing flush)");
  g_view.top = 3;
  draw();
  int moved = 0;

  for (int i = 0; i < g_under.nput; i++) {
    moved += g_under.put[i].row == 5 && g_under.put[i].cols == 40;
  }

  CTUI_TEST_ASSERT(moved == 1, "scrolled: the field's row moved up");
  drawn_end();
  draw();
  CTUI_TEST_ASSERT(g_view.lines.nframes == 0 && g_under.nput == 0,
                   "no look: no frames, nothing put");
  free(g_under.put);
  free(g_under.next);
  memset(&g_under, 0, sizeof g_under);
  g_view.roles = NULL;
}

/* the cell's background as 0xRRGGBB, or -1 when it has none of its own
 * (the terminal's: an image under it shows) */
static long bg_of(int row, int col) {
  const CTUI_CELL *cell_at = cell(row, col);
  return cell_at->color_mode == CTUI_COLOR_MODE_RGB
             ? (long)cell_at->bg_r << 16 | (long)cell_at->bg_g << 8 |
                   cell_at->bg_b
             : -1;
}

/* n4: backgrounds as panels in the look's colours, a highlight's cells,
 * a legend's cells over its edge, edge rows flush by their own */
static void test_panels(void) {
  uint32_t out[CMARKUP_CSS_PANELS];
  ctui_wm_pagectl_panels(&g_view, 0xffffff, out);
  CTUI_TEST_ASSERT(out[CMARKUP_CSS_PANEL_FACE] == 0,
                   "no look: no panels' colours");
  drawn_begin();
  CTUI_LOOK look;
  ctui_look_builtin("win95", &look);
  ctui_wm_pagelook_roles(&look, g_roles);
  g_view.roles = g_roles;
  ctui_wm_pagectl_panels(&g_view, 0xffffff, out);
  CTUI_TEST_ASSERT(
      out[CMARKUP_CSS_PANEL_PAPER] == (CTUI_LOOK_CTL_TINT | 0xffffffu) &&
          out[CMARKUP_CSS_PANEL_FACE] == (CTUI_LOOK_CTL_TINT | 0xc0c0c0u) &&
          out[CMARKUP_CSS_PANEL_LIGHT] == (CTUI_LOOK_CTL_TINT | 0xdfdfdfu) &&
          out[CMARKUP_CSS_PANEL_RED] &&
          out[CMARKUP_CSS_PANEL_RED] != out[CMARKUP_CSS_PANEL_BLUE],
      "the paper, 95's face and halfway to it, a tint a hue "
      "(light %06x)",
      out[CMARKUP_CSS_PANEL_LIGHT] & 0xffffffu);
  static const char page[] =
      "<p>most of the text of this page is on its own white paper</p>"
      "<p>x <span style='background:#c0c0c0'>hi</span></p>"
      "<fieldset><legend>G</legend><p>y</p></fieldset>";

  ctui_wm_markup_view_set(&g_view, cmarkup_html(page, strlen(page)));
  for (int k = 0; k < 2; k++) {
    g_view.top = 3; /* (laid out by the first draw) */
    ctui_compositor_clear(g_comp);
    ctui_wm_pagectl_draw(&g_view, &g_widget, g_comp, &g_under, 0xffffff);
  }

  /* line 3 "x hi": the highlight's cells in the face; line 5 the
   * fieldset's top edge, its legend at column 3 */
  CTUI_TEST_ASSERT(cell(0, 2)->ch == 'h' && bg_of(0, 2) == 0xc0c0c0 &&
                       bg_of(0, 0) != 0xc0c0c0,
                   "a highlight's cells: its background in the look's colour "
                   "(%06lx)",
                   bg_of(0, 2));
  CTUI_TEST_ASSERT(cell(2, 3)->ch == 'G' && bg_of(2, 3) == 0xffffff &&
                       bg_of(2, 2) == 0xffffff && bg_of(2, 4) == 0xffffff &&
                       bg_of(2, 1) == -1 && bg_of(3, 3) == -1,
                   "the legend and a column either side hide the edge; the "
                   "rest of it on the terminal's background (%ld %ld %ld)",
                   bg_of(2, 3), bg_of(2, 1), bg_of(3, 3));
  CMARKUP_FRAME frame = {.first = 3,
                         .last = 5,
                         .cols = 4,
                         .style = CMARKUP_CSS_BORDER_SOLID,
                         .flush = CMARKUP_FLUSH_TOP};
  CTUI_LOOK_CONTROL a =
      ctui_wm_pagectl_frame(&frame, 3, 0xffffff, 0, 0x1abcdef);
  CTUI_LOOK_CONTROL b =
      ctui_wm_pagectl_frame(&frame, 5, 0xffffff, 0, 0x1abcdef);
  frame.last = 3;
  CTUI_LOOK_CONTROL control = ctui_wm_pagectl_frame(&frame, 3, 0xffffff, 0, 0);

  CTUI_TEST_ASSERT(
      (a.place & CTUI_LOOK_BOX_FLUSH) && !(b.place & CTUI_LOOK_BOX_FLUSH) &&
          a.fill == 0x1abcdefu && (control.place & CTUI_LOOK_BOX_FLUSH_TOP) &&
          !(control.place & CTUI_LOOK_BOX_FLUSH),
      "the top edge's padding in its row, the bottom one through "
      "the middle; the fill passed on");
  frame.style = CMARKUP_FRAME_INFO;
  CTUI_TEST_ASSERT(
      !ctui_wm_pagectl_frame(&frame, 3, 0xffffff, 0, 0x1abcdef).fill,
      "an icon: no fill");
  drawn_end();
  free(g_under.put);
  free(g_under.next);
  memset(&g_under, 0, sizeof g_under);
  g_view.roles = NULL;
}

/* two widgets' placements don't share ids */
static void test_bases(void) {
  CTUI_DRAWN_UNDER a = {0};
  CTUI_DRAWN_UNDER b = {0};

  ctui_drawn_under_begin(&a);
  ctui_drawn_under_begin(&b);
  CTUI_TEST_ASSERT(a.base && b.base && a.base != b.base &&
                       (a.base > b.base ? a.base - b.base : b.base - a.base) >=
                           0x10000,
                   "each its own range of placement ids");
  ctui_drawn_under_end(&a);
  ctui_drawn_under_end(&b);
}

/* n5: the view's pictures -- picture 0 there (a 4 x 4 one, its left half
 * clear), picture 1 not */
static unsigned g_pic_id;
static unsigned pic(void *ctx, int img, int cols, int rows) {
  (void)ctx;
  static unsigned char rgba[4 * 4 * 4];

  for (int i = 0; i < 16; i++) {
    unsigned char *out = rgba + i * 4;
    out[0] = 250;
    out[1] = 10;
    out[2] = 10;
    out[3] = i % 4 < 2 ? 40 : 255;
  }

  return img == 0 ? (g_pic_id = ctui_wm_pagectl_picture(&g_pics, rgba, 4, 4, 42,
                                                        cols, rows))
                  : 0;
}

static void test_pictures(void) {
  drawn_begin();
  CTUI_LOOK look;
  ctui_look_builtin("win95", &look);
  ctui_wm_pagelook_roles(&look, g_roles);
  g_view.roles = g_roles;
  g_view.picture = pic;
  const char *page = "<p>x <img src=a.png width=32 height=32 alt=a> y</p>"
                     "<p>z <img src=b.png alt=bee></p>";

  ctui_wm_markup_view_set(&g_view, cmarkup_html(page, strlen(page)));
  ctui_drawn_under_begin(&g_under);
  draw();
  /* 2 lines high: in the line after "x ", its top row risen over it */
  const CTUI_CELL *a = cell(0, 2);
  const CTUI_CELL *b = cell(1, 5);
  CTUI_CELL paper = g_roles[CMARKUP_TEXT];
  CTUI_TEST_ASSERT(
      g_pic_id && a->ch == CTUI_GFX_KITTY_PLACEHOLDER && a->kitty_row == 1 &&
          b->ch == CTUI_GFX_KITTY_PLACEHOLDER && b->kitty_row == 2 &&
          cell(0, 6)->ch == ' ' && cell(1, 0)->ch == 'x' &&
          cell(1, 7)->ch == 'y' && a->fg_b == (g_pic_id & 0xff) &&
          a->color_mode == CTUI_COLOR_MODE_RGB && a->bg_r == paper.bg_r &&
          a->bg_g == paper.bg_g,
      "32 x 32 px: 4 x 2 cells of kitty's placeholders in the line, a "
      "row of the image each, on the paper (id %u)",
      g_pic_id);
  char path[512];
  snprintf(path, sizeof path, "%s/ctui-wm/pic-%016x-36x40.png", g_drawn_root,
           42);
  unsigned char *px = NULL;
  int w = 0;
  int h = 0;
  int ok = 1;

  if (ctui_look_png_load(path, &px, &w, &h) == 0) {
    for (int i = 0; i < w * h; i++) {
      const unsigned char *out = px + i * 4;
      ok &= (out[3] == 0 || out[3] == 255) && out[0] % 51 == 0 &&
            out[1] % 51 == 0 && out[2] % 51 == 0;
    }

    ok &= px[3] == 0 && px[(w - 1) * 4 + 3] == 255 && px[(w - 1) * 4] == 255;
  }

  free(px);
  CTUI_TEST_ASSERT(w == 36 && h == 40 && ok,
                   "its PNG at the cells' pixels (9 x 20 a cell: %d x %d): "
                   "the web colours, a 1-bit mask (the clear half clear)",
                   w, h);
  /* picture 1 (scrolled into the pane): a sunken box, its icon at the
   * top left, its alt text after them */
  g_view.top = 2;
  draw();
  const CMARKUP_FRAME *frame = NULL;

  for (int i = 0; i < g_view.lines.nframes; i++) {
    frame = g_view.lines.frames[i].img == 1 ? &g_view.lines.frames[i] : frame;
  }

  int row = frame ? frame->first - g_view.top : -1;
  int box = 0;
  int icon = 0;

  for (int i = 0; frame && i < g_under.nput; i++) {
    /* 1-based screen cells */
    box += g_under.put[i].row == g_widget.y + row + 1 &&
           g_under.put[i].col == g_widget.x + frame->col + 1 &&
           g_under.put[i].cols == 3 + 3 + 1;
    icon += g_under.put[i].row == g_widget.y + row + 1 &&
            g_under.put[i].col == g_widget.x + frame->col + 1 &&
            g_under.put[i].cols == 2;
  }

  CTUI_TEST_ASSERT(frame && box == 1 && icon == 1 &&
                       cell(row, frame->col)->ch == ' ' &&
                       cell(row, frame->col + 3)->ch == 'b' &&
                       cell(row, frame->col)->bg == CTUI_COLOR_DEFAULT,
                   "a picture not there: its box and its icon under the "
                   "alt text (%d %d, %d put)",
                   box, icon, g_under.nput);
  ctui_wm_pagectl_pictures_clear(&g_pics);
  CTUI_TEST_ASSERT(access(path, F_OK) != 0, "its files removed at exit");
  g_view.picture = NULL;
  ctui_drawn_under_clear(&g_under);
  drawn_end();
}

/* an animation: each frame's file at the cells' pixels next to the
 * picture's, written when it's placed; asked again, the same id */
static void test_animation(void) {
  drawn_begin();
  static unsigned char a[2 * 2 * 4];
  static unsigned char b[2 * 2 * 4];
  static unsigned char bytes[2 * 2 * 4];

  memset(a, 255, sizeof a);
  memset(b, 0, sizeof b);
  memset(bytes, 128, sizeof bytes);

  for (int i = 3; i < 16; i += 4) {
    b[i] = bytes[i] = 255;
  }

  CTUI_WM_IMAGE_FRAME more[2] = {{b, 50}, {bytes, 70}};
  unsigned id = ctui_wm_pagectl_animation(&g_pics, a, 2, 2, 30, more, 2,
                                          CMARKUP_CSS_FIT_FILL, 0x77, 2, 1);
  char path[512];
  char file_path[512];
  char second_path[512];

  snprintf(path, sizeof path, "%s/ctui-wm/pic-%016x-18x20.png", g_drawn_root,
           0x77);
  snprintf(file_path, sizeof file_path, "%s/ctui-wm/pic-%016x-18x20-1.png",
           g_drawn_root, 0x77);
  snprintf(second_path, sizeof second_path, "%s/ctui-wm/pic-%016x-18x20-2.png",
           g_drawn_root, 0x77);
  CTUI_TEST_ASSERT(id && access(path, R_OK) == 0 &&
                       access(file_path, R_OK) == 0 &&
                       access(second_path, R_OK) == 0,
                   "placed: the picture's file and a file each for the two "
                   "frames after it (id %u)",
                   id);
  unlink(file_path);
  CTUI_TEST_ASSERT(
      ctui_wm_pagectl_animation(&g_pics, a, 2, 2, 30, more, 2,
                                CMARKUP_CSS_FIT_FILL, 0x77, 2, 1) == id &&
          access(file_path, F_OK) != 0,
      "asked again: the same id, the frames not sent (or written) again");
  ctui_wm_pagectl_pictures_clear(&g_pics);
  drawn_end();
}

/* a page-sized picture (past ctui's deflate cap: the broken-picture icon
 * on every big one, session 142) is drawn; one that can't be written
 * fails once, said once, and isn't tried on every draw */
static void test_big_and_failed(void) {
  drawn_begin();
  static unsigned char px[8 * 8 * 4];

  for (size_t i = 0; i < sizeof px; i++) {
    px[i] = (unsigned char)(i * 29);
  }

  char path[512];
  snprintf(path, sizeof path, "%s/ctui-wm/pic-%016x-450x400.png", g_drawn_root,
           0x55);
  unsigned id = ctui_wm_pagectl_animation(&g_pics, px, 8, 8, 0, NULL, 0,
                                          CMARKUP_CSS_FIT_FILL, 0x55, 50, 20);
  int w = 0;
  int h = 0;
  CTUI_TEST_ASSERT(
      id && !ctui_wm_pagectl_failed(&g_pics) &&
          ctui_look_png_size(path, &w, &h) == 0 && w == 450 && h == 400,
      "50 x 20 cells (450 x 400 px): its file made, drawn (%dx%d)", w, h);
  char dir[512];

  snprintf(dir, sizeof dir, "%s/ctui-wm", g_drawn_root);
  chmod(dir, 0500);
  int first = ctui_wm_pagectl_animation(&g_pics, px, 8, 8, 0, NULL, 0,
                                        CMARKUP_CSS_FIT_FILL, 0x56, 3, 1) == 0;
  const char *failed_url = ctui_wm_pagectl_failed(&g_pics);
  int said = failed_url && strstr(failed_url, "pic-0000000000000056-27x20.png");
  int again = ctui_wm_pagectl_animation(&g_pics, px, 8, 8, 0, NULL, 0,
                                        CMARKUP_CSS_FIT_FILL, 0x56, 3, 1) == 0;

  chmod(dir, 0700);
  CTUI_TEST_ASSERT(first && said && again && !ctui_wm_pagectl_failed(&g_pics),
                   "can't be written: 0, its path said the first time, not "
                   "the next");
  ctui_wm_pagectl_pictures_clear(&g_pics);
  drawn_end();
}

/* the work thread's results handed to pf (the app's loop): 1 if one
 * of its files came */
static int made(CTUI_WM_FETCH *fetch, int ms) {
  struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};
  for (int i = 0; i < ms / 10; i++) {
    CTUI_WM_FETCHED fetched;
    if (ctui_wm_fetch_take(fetch, &fetched)) {
      if (ctui_wm_pagectl_take(&g_pics, &fetched)) {
        return 1;
      }

      ctui_wm_fetched_free(&fetched);
    }

    poll(&poll_fd, 1, 10);
  }

  return 0;
}

/* p5: with a fetcher, a big picture's files are made on its work thread
 * -- 0 (the box) until they come, from a copy of the frames (the page's
 * may change meanwhile), then drawn; dropped with their files when
 * cleared first; a failure said by the draw after it */
static void test_made_later(void) {
  drawn_begin();
  CTUI_WM_FETCH *fetch = ctui_wm_fetch_new(NULL, 1, NULL);

  g_pics.fx = fetch;
  enum { S = 200 };
  static unsigned char a[S * S * 4];
  static unsigned char b[S * S * 4];

  for (int i = 0; i < S * S; i++) {
    memcpy(a + i * 4, "\xff\x00\x00\xff", 4); /* red */
    memcpy(b + i * 4, "\x00\x00\xff\xff", 4); /* blue */
  }

  CTUI_WM_IMAGE_FRAME more[1] = {{.rgba = b, .gap_ms = 50}};
  char path[512];
  char first_path[512];

  snprintf(path, sizeof path, "%s/ctui-wm/pic-%016x-90x100.png", g_drawn_root,
           0x91);
  snprintf(first_path, sizeof first_path, "%s/ctui-wm/pic-%016x-90x100-1.png",
           g_drawn_root, 0x91);
  unsigned id = ctui_wm_pagectl_animation(&g_pics, a, S, S, 30, more, 1,
                                          CMARKUP_CSS_FIT_FILL, 0x91, 10, 5);
  unsigned again = ctui_wm_pagectl_animation(&g_pics, a, S, S, 30, more, 1,
                                             CMARKUP_CSS_FIT_FILL, 0x91, 10, 5);

  /* the page's pixels changed under it: the files still the copy's */
  memset(a, 0, sizeof a);
  memset(b, 0, sizeof b);
  int came = made(fetch, 3000);
  unsigned char *px = NULL;
  unsigned char *px1 = NULL;
  int w = 0;
  int h = 0;
  int first_w = 0;
  int first_h = 0;
  int ok = ctui_look_png_load(path, &px, &w, &h) == 0 &&
           ctui_look_png_load(first_path, &px1, &first_w, &first_h) == 0 &&
           w == 90 && h == 100 && px[0] == 255 && px[2] == 0 && px1[0] == 0 &&
           px1[2] == 255;

  free(px);
  free(px1);

  for (int i = 0; i < S * S; i++) {
    memcpy(a + i * 4, "\xff\x00\x00\xff", 4);
  }

  unsigned now = ctui_wm_pagectl_animation(&g_pics, a, S, S, 30, more, 1,
                                           CMARKUP_CSS_FIT_FILL, 0x91, 10, 5);
  CTUI_TEST_ASSERT(!id && !again && !ctui_wm_pagectl_failed(&g_pics) && came &&
                       ok && now,
                   "made on the work thread: 0 meanwhile (twice: one job), "
                   "its frames' files from their copies (red, blue), then "
                   "drawn (id %u)",
                   now);
  /* cleared while it's made: dropped, its files with it */
  char file_path[512];

  snprintf(file_path, sizeof file_path, "%s/ctui-wm/pic-%016x-90x100.png",
           g_drawn_root, 0x92);
  ctui_wm_pagectl_animation(&g_pics, a, S, S, 0, NULL, 0, CMARKUP_CSS_FIT_FILL,
                            0x92, 10, 5);
  ctui_wm_pagectl_pictures_clear(&g_pics);

  for (int i = 0; i < 300 && ctui_wm_fetch_pending(fetch); i++) {
    poll(NULL, 0, 10);
  }

  CTUI_TEST_ASSERT(!ctui_wm_fetch_pending(fetch) &&
                       access(file_path, F_OK) != 0 &&
                       access(path, F_OK) != 0 && !made(fetch, 100),
                   "cleared while it's made: no result, no file");
  /* one the work thread can't write: said by the next draw, once */
  char dir[512];

  snprintf(dir, sizeof dir, "%s/ctui-wm", g_drawn_root);
  chmod(dir, 0500);
  unsigned bad = ctui_wm_pagectl_animation(&g_pics, a, S, S, 0, NULL, 0,
                                           CMARKUP_CSS_FIT_FILL, 0x93, 10, 5);
  int failed = made(fetch, 3000);
  chmod(dir, 0700);
  int zero = !ctui_wm_pagectl_animation(&g_pics, a, S, S, 0, NULL, 0,
                                        CMARKUP_CSS_FIT_FILL, 0x93, 10, 5);
  const char *failed_url = ctui_wm_pagectl_failed(&g_pics);
  int said =
      failed_url && strstr(failed_url, "pic-0000000000000093-90x100.png");
  int quiet = !ctui_wm_pagectl_animation(&g_pics, a, S, S, 0, NULL, 0,
                                         CMARKUP_CSS_FIT_FILL, 0x93, 10, 5) &&
              !ctui_wm_pagectl_failed(&g_pics);

  CTUI_TEST_ASSERT(!bad && failed && zero && said && quiet,
                   "can't be written there: said by the draw after, not "
                   "tried again");
  ctui_wm_pagectl_pictures_clear(&g_pics);
  g_pics.fx = NULL;
  ctui_wm_fetch_free(fetch);
  drawn_end();
}

/* big pictures' files (stored, ~720 KB at 450 x 400 px) kept to 64 MB in
 * all: the oldest go, the newest stay */
static void test_pics_bytes(void) {
  drawn_begin();
  static unsigned char px[8 * 8 * 4];
  memset(px, 200, sizeof px);
  int count = 120;

  for (int i = 0; i < count; i++) {
    ctui_wm_pagectl_animation(&g_pics, px, 8, 8, 0, NULL, 0,
                              CMARKUP_CSS_FIT_FILL, 0x1000 + (uint64_t)i, 50,
                              20);
  }

  long total = 0;
  int kept = 0;

  for (int i = 0; i < count; i++) {
    char path[512];
    snprintf(path, sizeof path, "%s/ctui-wm/pic-%016x-450x400.png",
             g_drawn_root, 0x1000 + i);
    struct stat file_info;

    if (stat(path, &file_info) == 0) {
      total += (long)file_info.st_size;
      kept++;
    }
  }

  char first[512];
  char last[512];

  snprintf(first, sizeof first, "%s/ctui-wm/pic-%016x-450x400.png",
           g_drawn_root, 0x1000);
  snprintf(last, sizeof last, "%s/ctui-wm/pic-%016x-450x400.png", g_drawn_root,
           0x1000 + count - 1);
  CTUI_TEST_ASSERT(total <= 64L << 20 && kept > 50 && kept < count &&
                       access(first, F_OK) != 0 && access(last, F_OK) == 0,
                   "%d big pictures: %d files kept, %ld KB (64 MB at most), "
                   "the oldest gone",
                   count, kept, total >> 10);
  ctui_wm_pagectl_pictures_clear(&g_pics);
  drawn_end();
}

/* CSS's object-fit: a 4 x 2 picture (red left, blue right) in a box 2
 * cells by 1 (18 x 20 px): contain leaves room above and below, cover
 * cuts its middle */
static int fit_px(int fit, uint64_t key, int x, int y, unsigned char px[4]) {
  static unsigned char rgba[4 * 2 * 4];
  for (int i = 0; i < 8; i++) {
    unsigned char *out = rgba + i * 4;
    int left = i % 4 < 2;

    out[0] = left ? 255 : 0;
    out[1] = 0;
    out[2] = left ? 0 : 255;
    out[3] = 255;
  }

  if (!ctui_wm_pagectl_animation(&g_pics, rgba, 4, 2, 0, NULL, 0, fit, key, 2,
                                 1)) {
    return -1;
  }

  char path[512];
  snprintf(path, sizeof path, "%s/ctui-wm/pic-%016" PRIx64 "-18x20.png",
           g_drawn_root,
           (uint64_t)(key ^ (uint64_t)fit * 0x9e3779b97f4a7c15ULL));
  unsigned char *img = NULL;
  int w = 0;
  int h = 0;

  if (ctui_look_png_load(path, &img, &w, &h) != 0 || w != 18 || h != 20) {
    free(img);
    return -1;
  }

  memcpy(px, img + ((size_t)y * 18 + (size_t)x) * 4, 4);
  free(img);
  return 0;
}

static void test_fit(void) {
  drawn_begin();
  unsigned char top[4];
  unsigned char mid[4];
  unsigned char left[4];
  unsigned char right[4];
  int ok = fit_px(CMARKUP_CSS_FIT_CONTAIN, 0x99, 9, 0, top) == 0 &&
           fit_px(CMARKUP_CSS_FIT_CONTAIN, 0x99, 9, 10, mid) == 0;

  CTUI_TEST_ASSERT(ok && top[3] == 0 && mid[3] == 255,
                   "contain: clear above, the picture across the middle");
  ok = fit_px(CMARKUP_CSS_FIT_COVER, 0x9a, 0, 10, left) == 0 &&
       fit_px(CMARKUP_CSS_FIT_COVER, 0x9a, 17, 0, right) == 0;
  CTUI_TEST_ASSERT(ok && left[3] == 255 && right[3] == 255 && left[0] > 200 &&
                       right[0] > 200,
                   "cover: all of the box, its middle's red right across");
  ok = fit_px(CMARKUP_CSS_FIT_FILL, 0x9b, 17, 0, right) == 0;
  CTUI_TEST_ASSERT(ok && right[2] > 200 && right[0] < 50,
                   "fill: stretched, blue at the right");
  ctui_wm_pagectl_pictures_clear(&g_pics);
  drawn_end();
}

/* the page's controls are links too (form.c): the selected button's
 * label in a focus rectangle, the button still one control; a check box
 * without its label after it marked to draw its own */
static void test_selected_controls(void) {
  drawn_begin();
  CMARKUP_STATE none = {0};

  ctui_wm_markup_view_set(
      &g_view, cmarkup_page_as(PAGE, strlen(PAGE), 0, NULL, NULL, &none));
  draw(); /* laid out: its links */
  const CMARKUP_DOM *dom = cmarkup_dom(g_view.doc);
  int button = -1;
  int box = -1;

  for (int line_at = 0; line_at < g_view.lines.nlinks; line_at++) {
    int elem = cmarkup_control(g_view.doc, line_at);
    const char *name = elem >= 0 ? cmarkup_dom_name(dom, elem) : "";

    button = !strcmp(name, "button") ? line_at : button;
    box = !strcmp(name, "input") && cmarkup_dom_attr(dom, elem, "checked")
              ? line_at
              : box;
  }

  g_view.sel = button;
  draw();
  int buttons = 0;
  int at = -1;

  for (int i = 0; i < g_view.nctls; i++) {
    buttons += g_view.ctls[i].ctl == CMARKUP_CTL_BUTTON;
    at = g_view.ctls[i].ctl == CMARKUP_CTL_FOCUS ? i : at;
  }

  CTUI_TEST_ASSERT(button >= 0 && buttons == 1 &&
                       ctl_is(1, 0, 13, 6, CMARKUP_CTL_BUTTON) && at >= 0 &&
                       g_view.ctls[at].col == 15 && g_view.ctls[at].cols == 2,
                   "a selected button: one control, its label (\"Go\") in a "
                   "focus rectangle");
  g_view.sel = box;
  draw();
  at = -1;
  int sel = -1;

  for (int i = 0; i < g_view.nctls; i++) {
    at = g_view.ctls[i].ctl == CMARKUP_CTL_FOCUS ? i : at;
    sel = (g_view.ctls[i].ctl & CMARKUP_CTL_SEL) ? i : sel;
  }

  CTUI_TEST_ASSERT(box >= 0 && at < 0 && sel >= 0 &&
                       (g_view.ctls[sel].ctl & CMARKUP_CTL_KIND) ==
                           CMARKUP_CTL_CHECK &&
                       (ctui_wm_pagectl_control(g_view.ctls[sel].ctl, 0).flags &
                        CTUI_LOOK_CTL_FOCUSED),
                   "a selected check box with no label after it: focused "
                   "itself, no rectangle over its cells");
  g_view.sel = -1;
  drawn_end();
  draw();
}

int main(void) {
  g_comp = ctui_compositor_create(12, 50);
  g_widget =
      ctui_widget_make(2, 3, 40, 5, NULL, ctui_wm_markup_view_render, NULL);
  ctui_widget_init(&g_widget, g_comp);
  g_view.sel = -1;
  test_mapping();
  test_drawn();
  test_selected_controls();
  test_chips();
  test_frames();
  test_panels();
  test_bases();
  test_pictures();
  test_animation();
  test_big_and_failed();
  test_made_later();
  test_pics_bytes();
  test_fit();
  ctui_wm_markup_view_free(&g_view);
  ctui_compositor_free(g_comp);

  return ctui_test_summary();
}
