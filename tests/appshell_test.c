/* The built-in apps' shell (app/appshell.h): its flags, the "apps"
 * colours from the config (and a config that doesn't load), the log in
 * the state dir, the hub messages for opening a file and a tab; plus the
 * "apps" section's validation in config.c; the config's "look" as the
 * style's control hook (a form's toggle and slider drawn, or glyphs; a
 * textview's scrollbar); the apps' own chrome (tabs, a window, a list
 * box, a splitter, a groove, a pictogram). */
#define _GNU_SOURCE

#include "app/appshell.h"
#include "base/config.h"
#include "look/drawn.h"
#include "look/icon.h"
#include "widgets/form.h"
#include "widgets/lookicons.h"
#include "widgets/table.h"
#include "widgets/textview.h"

#include "ctui_test.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *CONFIG =
    "{ \"screens\": { \"DP-1\": { \"zones\": { \"top\": {\n"
    "    \"rect\": { \"edge\": \"top\", \"height\": 28 },\n"
    "    \"content\": { \"widget\": \"clock\" } } } } },\n"
    "  // the apps' colours\n"
    "  \"apps\": { \"sel_bg\": \"magenta\", \"dim_fg\": \"white\" },\n"
    "  \"look\": { \"base\": \"nt-dark\",\n"
    "            \"colors\": { \"accent\": \"#8058c8\" } } }\n";

/* kitty's placeholder cells in row */
static int placeholders(CTUI_SCREEN *screen, int row, int cols) {
  int count = 0;
  for (int c = 0; c < cols; c++) {
    count += ctui_test_cell(screen, row, c) == 0x10EEEE;
  }

  return count;
}

/* the drawn controls' images in the runtime dir */
static int images(void) {
  char dir[512];
  snprintf(dir, sizeof dir, "%s/ctui-wm", getenv("XDG_RUNTIME_DIR"));
  DIR *folder = opendir(dir);
  int count = 0;

  for (struct dirent *entry; folder && (entry = readdir(folder));) {
    count += strncmp(entry->d_name, "look-", 5) == 0;
  }

  if (folder) {
    closedir(folder);
  }

  return count;
}

/* a textview longer than its pane: the look's scrollbar down its last
 * column, its thumb snapped to quarter cells */
static void test_scrollbar(CTUI_WM_APPSHELL *shell) {
  static char text[500 * 12];
  size_t len = 0;

  for (int i = 0; i < 500; i++) {
    len += (size_t)snprintf(text + len, sizeof text - len, "line %d\n", i);
  }

  int cols = 30;
  int rows = 3;
  CTUI_COMPOSITOR *comp = ctui_compositor_create(rows, cols);
  CTUI_TEXTVIEW view = {.style = &shell->style};
  ctui_textview_set(&view, text, len);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, cols, rows, &view, ctui_textview_render, NULL);

  ctui_widget_init(&widget, comp);
  ctui_textview_render(&widget, comp);
  int bar = 1;

  for (int r = 0; r < rows; r++) {
    bar &= comp->cells[r * cols + cols - 1].ch == 0x10EEEE &&
           comp->cells[r * cols + cols - 2].ch != 0x10EEEE;
  }

  CTUI_TEST_ASSERT(view.bar_shown && bar,
                   "a textview longer than its pane: the scrollbar drawn "
                   "down its last column");
  int before = images();

  for (view.top = 0; view.top < 500 - rows; view.top++) {
    ctui_textview_render(&widget, comp);
  }

  CTUI_TEST_ASSERT(images() - before <= rows * 4,
                   "scrolled through 500 lines: its thumb in quarter cells "
                   "(%d images)",
                   images() - before);
  ctui_textview_free(&view);
  ctui_compositor_free(comp);
}

static const char *hover_cell(void *ctx, int row, int col, char *scratch,
                              size_t cap) {
  (void)ctx;
  snprintf(scratch, cap, "%s %d", col ? "size" : "row", row);
  return scratch;
}

/* hover in a look: the row under the pointer's faint bar and the lit
 * header are placements of their own under the text */
static void test_hover(CTUI_WM_APPSHELL *shell) {
  int rows = 6;
  int cols = 30;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_TABLE_COLUMN columns[] = {{.title = "Name"},
                                 {.title = "Size", .width = 8}};
  CTUI_TABLE table = {.columns = columns,
                      .column_count = 2,
                      .count = 4,
                      .header = 1,
                      .sort_col = -1,
                      .cell = hover_cell,
                      .style = &shell->style};
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, cols, rows, &table, ctui_table_render, NULL);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_wm_appshell_under_hooks(shell, &app);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &widget,
                      ctui_table_handle_mouse);
  ctui_app_render(&app, screen);
  int plain = ctui_wm_appshell_under_shown();
  int redrawn = ctui_test_mouse(&app, screen, CTUI_MOUSE_MOTION, -1, 3, 4);

  CTUI_TEST_ASSERT(redrawn && table.hover == 3 && table.selected == 0 &&
                       ctui_wm_appshell_under_shown() == plain + 1 &&
                       ctui_test_row_contains(screen, 3, "row 2"),
                   "a row under the pointer: its faint bar (%d placements, "
                   "%d before), the cursor where it was",
                   ctui_wm_appshell_under_shown(), plain);
  ctui_test_mouse(&app, screen, CTUI_MOUSE_MOTION, -1, 0, 2);
  CTUI_TEST_ASSERT(table.hover == 0 && table.hover_head == 1 &&
                       ctui_wm_appshell_under_shown() == plain &&
                       strcmp(ctui_pointer_current(), "pointer") == 0,
                   "a header under it: lit (a picture of its own, %d), the "
                   "hand",
                   ctui_wm_appshell_under_shown());
  ctui_test_mouse(&app, screen, CTUI_MOUSE_MOTION, -1, 5, 40);
  CTUI_TEST_ASSERT(table.hover == 0 && table.hover_head == 0,
                   "off the table: nothing lit");
  ctui_app_free(&app);
  ctui_screen_free(screen);
}

/* a dragged splitter (h5): the resize arrows over it, a press takes it, a
 * motion moves it, a release lets go; its column kept within bounds */
static void test_split(void) {
  CTUI_WM_APPSHELL_SPLIT split = {0};
  CTUI_TEST_ASSERT(ctui_wm_appshell_split_at(&split, 20, 8, 40) == 20,
                   "not dragged: the app's own column");
  CTUI_MOUSE_EVENT_DATA mouse = {
      .action = CTUI_MOUSE_MOTION, .button = -1, .row = 3, .col = 22};

  CTUI_TEST_ASSERT(
      !ctui_wm_appshell_split_mouse(&split, &mouse, 2, 22, 1, 10) &&
          strcmp(ctui_pointer_current(), "ew-resize") == 0,
      "over it: the resize arrows, nothing taken");
  mouse.action = CTUI_MOUSE_PRESS;
  mouse.button = 0;
  CTUI_TEST_ASSERT(ctui_wm_appshell_split_mouse(&split, &mouse, 2, 22, 1, 10) &&
                       split.dragging && split.at == 20,
                   "a press takes it where it is");
  mouse.action = CTUI_MOUSE_MOTION;
  mouse.col = 32;
  mouse.row = 40; /* a drag goes on off its rows */
  CTUI_TEST_ASSERT(ctui_wm_appshell_split_mouse(&split, &mouse, 2, 22, 1, 10) &&
                       split.at == 30,
                   "dragged: it follows the pointer (%d)", split.at);
  mouse.action = CTUI_MOUSE_RELEASE;
  CTUI_TEST_ASSERT(ctui_wm_appshell_split_mouse(&split, &mouse, 2, 32, 1, 10) &&
                       !split.dragging,
                   "a release lets go");
  split.at = 90;
  CTUI_TEST_ASSERT(ctui_wm_appshell_split_at(&split, 20, 8, 40) == 40,
                   "dragged past the bounds: kept within");
  mouse.action = CTUI_MOUSE_MOTION;
  mouse.button = -1;
  mouse.col = 5;
  mouse.row = 3;
  ctui_pointer_shape(NULL);
  CTUI_TEST_ASSERT(
      !ctui_wm_appshell_split_mouse(&split, &mouse, 2, 22, 1, 10) &&
          strcmp(ctui_pointer_current(), "default") == 0,
      "away from it: nothing claimed");
}

/* a widget drawing blanks over cols cells of row 2 from col 0 when on (a
 * dialog over a form, say) */
static int g_cover, g_cover_cols;

static void cover_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  for (int c = 0; g_cover && c < g_cover_cols; c++) {
    ctui_widget_putc(self, comp, 2, c, ' ', CTUI_COLOR_DEFAULT,
                     CTUI_COLOR_DEFAULT);
  }
}

/* a status line on a panel */
static void panel_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_appshell_panel(self, 0, 0, self->w, 1);
  ctui_widget_puts(self, comp, 0, 1, "ready", CTUI_COLOR_DEFAULT,
                   CTUI_COLOR_DEFAULT);
}

/* a cell's fg as the look's text colour (recoloured) */
static int look_ink(const CTUI_CELL *cell, const CTUI_LOOK *look) {
  const unsigned char *trie_at = look->color[CTUI_LOOK_TEXT];
  return cell->color_mode == CTUI_COLOR_MODE_RGB_FG &&
         cell->fg_r == trie_at[0] && cell->fg_g == trie_at[1] &&
         cell->fg_b == trie_at[2];
}

/* the controls drawn under text: a group, a choice, a button, a panel;
 * one drawn over goes, and comes back */
static void test_under(CTUI_WM_APPSHELL *shell) {
  int rows = 5;
  int cols = 40;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  static const char *const opts[] = {"flat", "adaptive"};
  CTUI_FORM_ROW frows[] = {
      {.kind = CTUI_FORM_HEADING, .label = "Pointer"},
      {.kind = CTUI_FORM_CHOICE,
       .label = "Accel",
       .options = opts,
       .option_count = 2},
      {.kind = CTUI_FORM_BUTTON, .label = "Apply"},
  };
  CTUI_FORM form = {.rows = frows, .count = 3, .style = &shell->style};
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, cols, 3, &form, ctui_form_render, NULL);
  CTUI_WIDGET cover = ctui_widget_make(0, 0, cols, 3, NULL, cover_render, NULL);
  CTUI_WIDGET st = ctui_widget_make(0, 4, cols, 1, NULL, panel_render, NULL);
  CTUI_WIDGET *widgets[] = {&widget, &cover, &st};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 3, rows, cols);
  ctui_wm_appshell_under_hooks(shell, &app);
  ctui_app_render(&app, screen);
  int shown = ctui_wm_appshell_under_shown();
  int at = -1;

  for (int c = 0; c < cols; c++) {
    at = at < 0 && ctui_test_cell(screen, 2, c) == 'A' ? c : at;
  }

  const CTUI_CELL *apply = at >= 0 ? &app.comp->cells[2 * cols + at] : NULL;
  CTUI_TEST_ASSERT(shown == 6 && !ctui_test_row_contains(screen, 2, "[ ") &&
                       !ctui_test_row_contains(screen, 1, "\xe2\x80\xb9") &&
                       ctui_test_row_contains(screen, 0, "  Pointer") &&
                       apply && look_ink(apply, &shell->look),
                   "under the text: the group's 3 rows, the choice's field, "
                   "the button, the panel (%d); the labels plain, the "
                   "button's in the look's ink",
                   shown);
  const CTUI_CELL *ready = &app.comp->cells[4 * cols + 1];

  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 4, "ready") &&
                       look_ink(ready, &shell->look),
                   "the status line's text on its panel in the look's ink");
  g_cover = 1;
  g_cover_cols = at + 3;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_wm_appshell_under_shown() == 4,
                   "a widget drawn over the button: it and the group's last "
                   "row go (%d)",
                   ctui_wm_appshell_under_shown());
  g_cover = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_wm_appshell_under_shown() == 6,
                   "... and come back when it's gone");
  ctui_app_free(&app);
  ctui_screen_free(screen);
}

/* a cell's fg as the look's role colour */
static int role_ink(const CTUI_CELL *cell, const CTUI_LOOK *look, int role) {
  const unsigned char *trie_at = look->color[role];
  return cell->color_mode == CTUI_COLOR_MODE_RGB_FG &&
         cell->fg_r == trie_at[0] && cell->fg_g == trie_at[1] &&
         cell->fg_b == trie_at[2];
}

/* the apps' own chrome: a tab row, a popup with a list box, a disabled
 * button in it, a pane rule, a groove */
static CTUI_WM_APPSHELL *g_csh;
static int g_drawn[6];
static int g_picto[2]; /* a tinted dot, one with no text */

static void chrome_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &g_csh->style;
  g_drawn[0] = ctui_wm_appshell_bar(self, 0, 0, self->w);
  g_drawn[1] = ctui_wm_appshell_sheet_tab(self, 0, 1, 6, 1, 0) &&
               ctui_wm_appshell_sheet_tab(self, 0, 7, 6, 0, 1);
  ctui_widget_puts(self, comp, 0, 1, " one ", style->fg, style->bg);
  ctui_widget_puts(self, comp, 0, 7, " two ", style->fg, style->bg);
  g_drawn[2] = ctui_wm_appshell_splitter(self, comp, 1, 0, 8, style->bg);
  g_drawn[3] = ctui_wm_appshell_box(g_csh, self, comp, 1, 4, 30, 8, "Go to",
                                    "esc cancel");
  g_drawn[4] = ctui_wm_appshell_listbox(self, 2, 5, 28, 2);
  ctui_wm_appshell_list_row(g_csh, self, comp, 2, 6, 26, "alpha", 0);
  ctui_wm_appshell_list_row(g_csh, self, comp, 3, 6, 26, "beta", 1);
  CTUI_CONTROL off = {.kind = CTUI_CONTROL_BUTTON, .disabled = 1};

  if (ctui_wm_appshell_control(g_csh, self, comp, 5, 6, 6, &off, style->bg)) {
    ctui_widget_puts(self, comp, 5, 6, " Undo ", style->fg, style->bg);
  }

  /* in the window: an item that's off (faint), a dim hint beside it */
  CTUI_CELL faint = {
      .fg = style->dim_fg, .bg = style->bg, .attr = CTUI_ATTR_DIM};
  ctui_widget_puts_cell(self, comp, 4, 6, "Remove", (size_t)-1, &faint);
  ctui_widget_puts(self, comp, 4, 20, "Del", style->dim_fg, style->bg);
  g_drawn[5] = ctui_wm_appshell_groove(self, 9, 0, self->w);
  g_picto[0] =
      ctui_wm_appshell_picto(self, comp, 6, 1, 4, CTUI_LOOK_PICTO_DOT, 1, 1, 0,
                             0xd02020L, "\xe2\x97\x8f", style->fg, style->bg);
  g_picto[1] =
      ctui_wm_appshell_picto(self, comp, 6, 34, 4, CTUI_LOOK_PICTO_EXPANDER, 0,
                             1, 0, -1, NULL, style->fg, style->bg);
}

static void test_chrome(CTUI_WM_APPSHELL *shell) {
  int rows = 10;
  int cols = 40;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  g_csh = shell;
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, cols, rows, NULL, chrome_render, NULL);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_wm_appshell_under_hooks(shell, &app);
  ctui_app_render(&app, screen);
  const CTUI_CELL *cell = app.comp->cells;
  const CTUI_LOOK *look = &shell->look;
  int all = 1;

  for (int i = 0; i < 6; i++) {
    all &= g_drawn[i] != 0;
  }

  /* the bar, 2 tabs, the box's 8 rows, the list box, the bar under beta,
   * the button, the groove */
  CTUI_TEST_ASSERT(all && ctui_wm_appshell_under_shown() == 15,
                   "in the look: bar, tabs, splitter, window, list box, "
                   "groove all drawn (%d under the text)",
                   ctui_wm_appshell_under_shown());
  CTUI_TEST_ASSERT(placeholders(screen, 4, cols) >= 1 &&
                       ctui_test_cell(screen, 4, 0) == 0x10EEEE,
                   "the splitter over its column");
  CTUI_TEST_ASSERT(!ctui_test_row_contains(screen, 1, "\xe2\x95\xad") &&
                       ctui_test_row_contains(screen, 1, "Go to") &&
                       role_ink(&cell[1 * cols + 7], look, CTUI_LOOK_TEXT) &&
                       ctui_test_row_contains(screen, 7, "esc cancel"),
                   "the window: no box drawing, its title in the look's text "
                   "(the style's title colour too), the keys in its last row");
  CTUI_TEST_ASSERT(
      role_ink(&cell[2 * cols + 7], look, CTUI_LOOK_TEXT) &&
          role_ink(&cell[3 * cols + 7], look, CTUI_LOOK_ACCENT_TEXT),
      "the list: a line in the look's text, the selected one "
      "on the accent bar in its text colour");
  CTUI_TEST_ASSERT(role_ink(&cell[5 * cols + 7], look, CTUI_LOOK_DISABLED),
                   "a disabled button in the window keeps its own ink: the "
                   "innermost control's wins");
  CTUI_TEST_ASSERT(role_ink(&cell[0 * cols + 2], look, CTUI_LOOK_TEXT) &&
                       role_ink(&cell[0 * cols + 8], look, CTUI_LOOK_TEXT),
                   "the tabs' labels in the look's text");
  CTUI_TEST_ASSERT(role_ink(&cell[4 * cols + 6], look, CTUI_LOOK_DISABLED) &&
                       !(cell[4 * cols + 6].attr & CTUI_ATTR_DIM) &&
                       role_ink(&cell[4 * cols + 20], look, CTUI_LOOK_TEXT),
                   "something off (faint) in the look's disabled colour, no "
                   "longer faint; a dim hint in its text");
  CTUI_TEST_ASSERT(g_picto[0] == 2 && g_picto[1] == 2 &&
                       ctui_test_cell(screen, 6, 1) == 0x10EEEE &&
                       ctui_test_cell(screen, 6, 2) == 0x10EEEE &&
                       ctui_test_cell(screen, 6, 35) == 0x10EEEE,
                   "pictograms: 2 cells each, tinted or not");
  ctui_icon_enable(0);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(g_picto[0] == 1 && g_picto[1] == 0 &&
                       ctui_test_row_contains(screen, 6, "\xe2\x97\x8f"),
                   "no pictograms drawn: the glyph (1 cell), or nothing for "
                   "a table's text to follow");
  CTUI_TEST_ASSERT(
      !g_drawn[0] && !g_drawn[2] && !g_drawn[3] && !g_drawn[4] && !g_drawn[5] &&
          ctui_test_row_contains(screen, 1, "\xe2\x95\xad") &&
          ctui_test_row_contains(screen, 1, " Go to ") &&
          app.comp->cells[3 * cols + 7].bg == shell->style.sel_bg &&
          ctui_wm_appshell_under_shown() == 0,
      "nothing drawn: box drawing, the selection on sel_bg");
  ctui_icon_enable(1);
  ctui_app_free(&app);
  ctui_screen_free(screen);
}

/* a sunken panel (ctui-top's boxes), a table-like widget drawn inside it
 * afterwards */
static CTUI_WM_APPSHELL *g_ssh;
static int g_sunken;

static void sunken_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &g_ssh->style;
  g_sunken = ctui_wm_appshell_sunken(self, 0, 0, self->w, self->h);
  ctui_widget_puts(self, comp, 0, 1, " CPU ", style->title_fg, style->bg);
}

static void inside_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_widget_puts(self, comp, 0, 0, "1271 river", CTUI_COLOR_GREEN,
                   g_ssh->style.bg);
}

static void test_sunken(CTUI_WM_APPSHELL *shell) {
  int rows = 6;
  int cols = 20;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  g_ssh = shell;
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, cols, rows, NULL, sunken_render, NULL);
  CTUI_WIDGET in =
      ctui_widget_make(2, 1, cols - 4, 3, NULL, inside_render, NULL);
  CTUI_WIDGET *widgets[] = {&widget, &in};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 2, rows, cols);
  ctui_wm_appshell_under_hooks(shell, &app);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(
      g_sunken && ctui_wm_appshell_under_shown() == 4 &&
          role_ink(&app.comp->cells[2], &shell->look, CTUI_LOOK_TEXT),
      "a sunken panel: the heading's face, the sides', the "
      "well (%d), all kept under a widget drawn inside it; the "
      "heading in the look's text",
      ctui_wm_appshell_under_shown());
  CTUI_TEST_ASSERT(app.comp->cells[1 * cols + 2].fg == CTUI_COLOR_GREEN &&
                       app.comp->cells[1 * cols + 2].color_mode ==
                           CTUI_COLOR_MODE_BASIC,
                   "the well's text keeps its colours");
  ctui_icon_enable(0);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(!g_sunken && ctui_wm_appshell_under_shown() == 0,
                   "nothing drawn: 0, the caller's glyphs");
  ctui_icon_enable(1);
  ctui_app_free(&app);
  ctui_screen_free(screen);
}

/* the config's look through the shell's style: a form's controls */
static void test_look(CTUI_WM_APPSHELL *shell) {
  CTUI_TEST_ASSERT(shell->has_look && shell->style.control &&
                       shell->look.color[CTUI_LOOK_ACCENT][0] == 0x80 &&
                       shell->look.color[CTUI_LOOK_ACCENT][2] == 0xc8,
                   "the config's look is the shell's, its hook in the style");
  int rows = 4;
  int cols = 40;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_FORM_ROW frows[] = {
      {.kind = CTUI_FORM_TOGGLE, .label = "On", .value = 1},
      {.kind = CTUI_FORM_SLIDER, .label = "Rate", .value = 40, .max = 100},
  };
  CTUI_FORM form = {.rows = frows, .count = 2, .style = &shell->style};
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, cols, 2, &form, ctui_form_render, NULL);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "[x]") &&
                       !placeholders(screen, 0, cols) &&
                       !placeholders(screen, 1, cols),
                   "before setup (or outside kitty): the glyphs");
  /* what ctui_wm_appshell_setup() does in kitty */
  const char *run = getenv("XDG_RUNTIME_DIR");

  mkdir(run ? run : "", 0700); /* the images go below it */
  ctui_icon_enable(1);
  ctui_wm_lookicons_set(&shell->look);
  ctui_drawn_cell(9, 20);
  ctui_app_render(&app, screen);
  int bar = placeholders(screen, 1, cols);
  CTUI_TEST_ASSERT(placeholders(screen, 0, cols) == 3 &&
                       !ctui_test_row_contains(screen, 0, "[x]") && bar > 8 &&
                       ctui_test_row_contains(screen, 1, " 40"),
                   "drawing on: the toggle over its 3 cells, the slider over "
                   "its bar (%d cells), its number text",
                   bar);
  CTUI_CONTROL meter = {.kind = CTUI_CONTROL_PROGRESS, .value = 30, .max = 100};
  CTUI_COMPOSITOR *comp = app.comp;

  CTUI_TEST_ASSERT(
      ctui_wm_appshell_control(shell, &widget, comp, 1, 0, 5, &meter, 0),
      "an app's own control goes the same way");
  test_scrollbar(shell);
  test_under(shell);
  test_hover(shell);
  test_split();
  test_sunken(shell);
  test_chrome(shell);
  ctui_icon_enable(0);
  CTUI_TEST_ASSERT(
      !ctui_wm_appshell_control(shell, &widget, comp, 1, 0, 5, &meter, 0),
      "... and is the app's to draw when nothing is drawn");
  ctui_icon_reset();
  ctui_drawn_cell(0, 0);
  ctui_wm_lookicons_set(NULL);
  ctui_app_free(&app);
  ctui_screen_free(screen);
}

static void write_file(const char *path, const char *text) {
  FILE *file = fopen(path, "w");
  if (file) {
    fputs(text, file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
}

int main(void) {
  ctui_log_init(E_ALL);
  char dir[] = "/tmp/ctui-wm-appshell-XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "a scratch dir");
  char cfg_path[256];
  char state[256];
  char run[256];
  char arg[300];

  snprintf(cfg_path, sizeof cfg_path, "%s/config.json", dir);
  snprintf(state, sizeof state, "%s/state", dir);
  snprintf(run, sizeof run, "%s/run", dir);
  write_file(cfg_path, CONFIG);
  setenv("XDG_STATE_HOME", state, 1);
  setenv("XDG_RUNTIME_DIR", run, 1); /* no hub there */

  /* --- flags --- */
  snprintf(arg, sizeof arg, "--config=%s", cfg_path);
  char *argv[] = {"ctui-files", "--popup", "/etc", arg, "--", "--popup", NULL};
  int argc = 6;
  CTUI_WM_APPSHELL shell;
  int rc = ctui_wm_appshell_init(&shell, "files", &argc, argv);

  CTUI_TEST_ASSERT(rc == 0 && shell.popup && !strcmp(shell.config, cfg_path),
                   "--popup and --config= are the shell's");
  CTUI_TEST_ASSERT(argc == 4 && !strcmp(argv[1], "/etc") &&
                       !strcmp(argv[2], "--") && !strcmp(argv[3], "--popup") &&
                       !argv[4],
                   "the rest is the app's, and nothing after --");
  CTUI_TEST_ASSERT(ctui_wm_appshell_esc_quits(&shell), "Esc quits a popup");
  CTUI_TEST_ASSERT(!shell.hub, "no supervisor in a scratch runtime dir");
  test_look(&shell);

  /* --- choosing a file: ctui-files' chooser, the picks into a file --- */
  const char *filters[] = {"Sounds\tglob:*.wav", "All\tglob:*", NULL};
  char **choose_argv = ctui_wm_appshell_choose_argv(
      &shell, "save", "/music", "a b.flac", "Save it", filters, "/run/x");
  int arg_count = 0;

  while (choose_argv && choose_argv[arg_count]) {
    arg_count++;
  }

  char want_cfg[4200];
  snprintf(want_cfg, sizeof want_cfg, "--config=%s", cfg_path);
  CTUI_TEST_ASSERT(
      choose_argv && arg_count == 10 && strstr(choose_argv[0], "ctui-files") &&
          !strcmp(choose_argv[1], "--chooser=save") &&
          !strcmp(choose_argv[2], "--chooser-out=/run/x") &&
          !strcmp(choose_argv[3], want_cfg) &&
          !strcmp(choose_argv[4], "--title=Save it") &&
          !strcmp(choose_argv[5], "--name=a b.flac") &&
          !strcmp(choose_argv[6], "--filter=Sounds\tglob:*.wav") &&
          !strcmp(choose_argv[7], "--filter=All\tglob:*") &&
          !strcmp(choose_argv[8], "--") && !strcmp(choose_argv[9], "/music"),
      "choose: ctui-files --chooser=save with the picks' file, "
      "config, title, name, filters, then the dir");
  free(choose_argv);
  choose_argv = ctui_wm_appshell_choose_argv(NULL, "open", NULL, NULL, NULL,
                                             NULL, "/run/y");
  arg_count = 0;

  while (choose_argv && choose_argv[arg_count]) {
    arg_count++;
  }

  CTUI_TEST_ASSERT(choose_argv && arg_count == 5 &&
                       !strcmp(choose_argv[1], "--chooser=open") &&
                       !strcmp(choose_argv[4], "."),
                   "choose: bare, it starts in the cwd");
  free(choose_argv);

  /* --- colours --- */
  CTUI_TEST_ASSERT(shell.style.sel_bg == CTUI_COLOR_MAGENTA &&
                       shell.style.dim_fg == CTUI_COLOR_WHITE &&
                       shell.style.sel_fg == ctui_style_default.sel_fg,
                   "the config's \"apps\" colours over the defaults");
  CTUI_TEST_ASSERT(!shell.log_note[0], "nothing to note");

  /* --- the log --- */
  char want[512];
  snprintf(want, sizeof want, "%s/ctui-wm/apps/files.log", state);
  CTUI_TEST_ASSERT(!strcmp(shell.log, want), "the log in the state dir (%s)",
                   shell.log);
  snprintf(want, sizeof want, "%s/ctui-wm/apps", state);
  CTUI_TEST_ASSERT(access(want, W_OK) == 0, "its directory made");

  /* a config that doesn't load: defaults, and a note for the log */
  write_file(cfg_path, "{ \"apps\": { \"sel_bg\": \"mauve\" } }");
  char *argv2[] = {"ctui-files", arg, NULL};

  argc = 2;
  ctui_wm_appshell_init(&shell, "files", &argc, argv2);
  CTUI_TEST_ASSERT(
      shell.style.sel_bg == ctui_style_default.sel_bg && !shell.popup &&
          strstr(shell.log_note, "default colours"),
      "a broken config: default colours, noted (%s)", shell.log_note);
  char *argv3[] = {"ctui-files", "--config=", NULL};

  argc = 2;
  CTUI_TEST_ASSERT(ctui_wm_appshell_init(&shell, "files", &argc, argv3) == -1,
                   "--config= wants a path");

  /* --link=FD: the supervisor's, a popup's surface on ctui-host */
  char *argv_link[] = {"ctui-files", "--popup",  "--link=3",
                       "--",         "--link=4", NULL};

  argc = 5;
  CTUI_TEST_ASSERT(ctui_wm_appshell_init(&shell, "files", &argc, argv_link) ==
                           0 &&
                       shell.link_fd == 3 && shell.popup && argc == 3 &&
                       !strcmp(argv_link[2], "--link=4"),
                   "--link=FD taken, one after \"--\" the app's");
  const char *const bad_links[] = {"--link=", "--link=x", "--link=1",
                                   "--link=3x"};

  for (int i = 0; i < 4; i++) {
    char flag[16];
    snprintf(flag, sizeof flag, "%s", bad_links[i]);
    char *argv_bad[] = {"ctui-files", flag, NULL};

    argc = 2;
    CTUI_TEST_ASSERT(ctui_wm_appshell_init(&shell, "files", &argc, argv_bad) ==
                         -1,
                     "%s refused", flag);
  }

  /* --- "apps" in the config --- */
  char err[256] = "";
  CTUI_WM_CONFIG *config = ctui_wm_config_parse(
      "{ \"screens\": {}, \"apps\": { \"sel_bg\": \"mauve\" } }", "t", err,
      sizeof err);

  CTUI_TEST_ASSERT(!config && strstr(err, "colour name"),
                   "an unknown colour is an error: %s", err);
  config = ctui_wm_config_parse(
      "{ \"screens\": {}, \"apps\": { \"bold\": 1 } }", "t", err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "unknown key \"bold\""),
                   "so is an unknown key: %s", err);
  config = ctui_wm_config_parse("{ \"screens\": {}, \"apps\": [] }", "t", err,
                                sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "must be an object"),
                   "\"apps\" is an object: %s", err);
  config = ctui_wm_config_parse(
      "{ \"screens\": {}, \"apps\": { \"ui_nodes\": true } }", "t", err,
      sizeof err);
  CTUI_TEST_ASSERT(config && config->apps_ui_nodes == 1,
                   "\"ui_nodes\": true publishes the apps' ui/");
  ctui_wm_config_free(config);
  config =
      ctui_wm_config_parse("{ \"screens\": {}, \"apps\": { \"ui_nodes\": 1 } }",
                           "t", err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "true or false"),
                   "\"ui_nodes\" is a bool: %s", err);
  /* --ui-nodes: the shell's, and it sets the environment ui/ reads */
  unsetenv("CTUI_UI_NODES");
  char *argv4[] = {"ctui-files", "--ui-nodes", "/etc", NULL};
  argc = 3;
  int took = ctui_wm_appshell_init(&shell, "files", &argc, argv4);
  const char *on = getenv("CTUI_UI_NODES");

  CTUI_TEST_ASSERT(took == 0 && argc == 2 && !strcmp(argv4[1], "/etc") && on &&
                       !strcmp(on, "1"),
                   "--ui-nodes is the shell's: $CTUI_UI_NODES=1");
  unsetenv("CTUI_UI_NODES");

  /* --- the hub messages --- */
  CTUI_BUF buf = {0};
  ctui_wm_appshell_open_msg("/tmp/a \"b\".txt", &buf);
  CTUI_TEST_ASSERT(!strcmp(buf.s, "{\"cmd\":\"app\",\"action\":\"open\","
                                  "\"path\":\"/tmp/a \\\"b\\\".txt\"}"),
                   "open: %s", buf.s);
  free(buf.s);
  buf = (CTUI_BUF){0};
  char cwd[4096];
  char expect[4200];

  CTUI_TEST_ASSERT(getcwd(cwd, sizeof cwd) != NULL, "the cwd");
  ctui_wm_appshell_open_msg("notes.md", &buf);
  snprintf(expect, sizeof expect,
           "{\"cmd\":\"app\",\"action\":\"open\",\"path\":\"%s/notes.md\"}",
           cwd);
  CTUI_TEST_ASSERT(!strcmp(buf.s, expect), "a relative path made absolute");
  free(buf.s);
  buf = (CTUI_BUF){0};
  ctui_wm_appshell_open_msg("https://example.org/a?b", &buf);
  CTUI_TEST_ASSERT(!strcmp(buf.s, "{\"cmd\":\"app\",\"action\":\"open\","
                                  "\"path\":\"https://example.org/a?b\"}"),
                   "a URL passed as it is: %s", buf.s);
  free(buf.s);
  buf = (CTUI_BUF){0};
  char *cmd[] = {"nvim", "a b.c", NULL};

  ctui_wm_appshell_tab_msg("/home/x", cmd, &buf);
  CTUI_TEST_ASSERT(!strcmp(buf.s, "{\"cmd\":\"app\",\"action\":\"tab\","
                                  "\"cwd\":\"/home/x\",\"argv\":[\"nvim\","
                                  "\"a b.c\"]}"),
                   "tab: %s", buf.s);
  free(buf.s);
  buf = (CTUI_BUF){0};
  ctui_wm_appshell_tab_msg(NULL, cmd, &buf);
  snprintf(expect, sizeof expect, "\"cwd\":\"%s\"", cwd);
  CTUI_TEST_ASSERT(strstr(buf.s, expect) != NULL, "no cwd: the app's");
  free(buf.s);

  shell.hub = 0;
  CTUI_TEST_ASSERT(ctui_wm_appshell_tab(&shell, NULL, cmd) == -1,
                   "no hub: a tab is the caller's to run");

  char remove_cmd[512];
  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf '%s'", dir);
  CTUI_TEST_ASSERT(system(remove_cmd) == 0, "cleaned up");

  return ctui_test_summary();
}
