/* The multiplexer model (mux.c) built from a trimmed real `ls` capture,
 * and the tab strip rendering it -- everything short of talking to a live
 * kitty, which the zone's live test on DP-1 covers (see CLAUDE.md). */
#include "mux.h"
#include "widgets/tabstrip.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

/* two tabs, tab 2 visible. Tab 1's active window is its strip (someone
 * clicked it), so its "last" must come from the focus history; kitty also
 * reports tab 1's active window as is_focused, which must not count. */
static const char LS[] =
    "[{\"id\": 1, \"is_focused\": true, \"tabs\": ["
    " {\"id\": 1, \"is_active\": false, \"title\": \"ctui-wm\","
    "  \"active_window_history\": [2, 5],"
    "  \"windows\": ["
    "   {\"id\": 1, \"is_active\": true, \"is_focused\": true, \"lines\": 1,"
    "    \"title\": \"ctui-wm\", \"cwd\": \"/state\","
    "    \"cmdline\": [\"/bin/ctui-wm\", \"zone\", \"DP-1/main\"],"
    "    \"user_vars\": {\"ctui_wm\": \"strip\"}},"
    "   {\"id\": 2, \"is_active\": false, \"is_focused\": false,"
    "    \"lines\": 30, \"title\": \"vim notes\", \"cwd\": \"/home/u\","
    "    \"user_vars\": {}},"
    "   {\"id\": 5, \"is_active\": false, \"is_focused\": false,"
    "    \"lines\": 30, \"title\": \"htop\", \"cwd\": \"/tmp\","
    "    \"user_vars\": {}}]},"
    " {\"id\": 3, \"is_active\": true, \"title\": \"~/Projects\","
    "  \"active_window_history\": [],"
    "  \"windows\": ["
    "   {\"id\": 7, \"is_active\": false, \"is_focused\": false,"
    "    \"lines\": 1, \"title\": \"ctui-wm\","
    "    \"user_vars\": {\"ctui_wm\": \"strip\"}},"
    "   {\"id\": 8, \"is_active\": true, \"is_focused\": true, \"lines\": 61,"
    "    \"title\": \"~/Projects\", \"cwd\": \"/home/u/Projects\","
    "    \"user_vars\": {}}]}]}]";

/* Arrange as...: which cell each window goes next to, and which way */
static void test_arrange_plan(void) {
  CTUI_WM_MUX_CELL c[8];
  double bias;
  int n = ctui_wm_mux_arrange_plan("quad", 2, c, 8, &bias);
  CTUI_TEST_ASSERT(n == 4 && bias == 0, "quad has four cells, whatever the "
                                        "window count (got %d)", n);
  CTUI_TEST_ASSERT(c[1].parent == 0 && c[1].horizontal && c[2].parent == 0 &&
                       !c[2].horizontal && c[3].parent == 1 &&
                       !c[3].horizontal,
                   "quad: B right of A, C under A, D under B");
  n = ctui_wm_mux_arrange_plan("halves", 4, c, 8, &bias);
  CTUI_TEST_ASSERT(n == 4 && c[1].horizontal && c[2].parent == 1 &&
                       !c[2].horizontal && c[3].parent == 2 &&
                       !c[3].horizontal,
                   "halves with four: the extras stack in the right half");
  n = ctui_wm_mux_arrange_plan("55/27.5", 2, c, 8, &bias);
  CTUI_TEST_ASSERT(n == 2 && bias > 66 && bias < 67,
                   "55/27.5: the anchor keeps two thirds (%.1f)", bias);
  n = ctui_wm_mux_arrange_plan("stack", 1, c, 8, &bias);
  CTUI_TEST_ASSERT(n == 2 && !c[1].horizontal, "stack: one below the other");
  CTUI_TEST_ASSERT(ctui_wm_mux_arrange_plan("grid", 2, c, 8, &bias) == -1 &&
                       ctui_wm_mux_arrange_plan("halves", 9, c, 8, &bias) ==
                           -1,
                   "unknown names and too many windows are refused");
}

/* a tab's split tree from `ls`: pairs name window groups, not windows */
static void test_split_of(void) {
  char err[128];
  CTUI_WM_JSON *tab = ctui_wm_json_parse(
      "{\"groups\": [{\"id\": 1, \"windows\": [1]},"
      " {\"id\": 9, \"windows\": [2]}, {\"id\": 4, \"windows\": [3]}],"
      " \"layout_state\": {\"pairs\": {\"horizontal\": false, \"one\": 1,"
      "  \"two\": {\"one\": 9, \"two\": 4}}}}",
      err, sizeof err);
  int top;
  CTUI_TEST_ASSERT(ctui_wm_mux_split_of(tab, 1, &top) == 0 && top,
                   "the strip: over the rest, the whole tab wide");
  CTUI_TEST_ASSERT(ctui_wm_mux_split_of(tab, 3, &top) == 1 && !top,
                   "window 3 (group 4) sits beside window 2");
  CTUI_TEST_ASSERT(ctui_wm_mux_split_of(tab, 7, &top) == -1,
                   "a window not in the tab has no split");
  ctui_wm_json_free(tab);
  tab = ctui_wm_json_parse(
      "{\"groups\": [{\"id\": 1, \"windows\": [1]}],"
      " \"layout_state\": {\"pairs\": {\"one\": 1}}}",
      err, sizeof err);
  CTUI_TEST_ASSERT(ctui_wm_mux_split_of(tab, 1, &top) == -1,
                   "a lone window isn't in a split");
  ctui_wm_json_free(tab);
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

int main(void) {
  ctui_log_init(E_ALL);

  char err[256];
  CTUI_WM_MUX mux;
  CTUI_TEST_ASSERT(
      ctui_wm_mux_from_ls(&mux, ctui_wm_json_parse(LS, err, sizeof err)) == 0,
      "fixture parses into a model");
  CTUI_TEST_ASSERT(mux.tab_count == 2, "two tabs (got %d)", mux.tab_count);

  CTUI_WM_MUX_TAB *t1 = &mux.tabs[0], *t2 = &mux.tabs[1];
  CTUI_TEST_ASSERT(t1->strip == 1 && t2->strip == 7,
                   "strips found by user var (%d, %d)", t1->strip, t2->strip);
  CTUI_TEST_ASSERT(t1->last == 5,
                   "strip active -> newest non-strip in history (got %d)",
                   t1->last);
  CTUI_TEST_ASSERT(strcmp(t1->title, "htop") == 0,
                   "tab title is its last window's, not the strip's (%s)",
                   t1->title);
  CTUI_TEST_ASSERT(t2->last == 8 && strcmp(t2->title, "~/Projects") == 0,
                   "active non-strip window is last (%d)", t2->last);
  CTUI_TEST_ASSERT(ctui_wm_mux_active_tab(&mux) == t2, "tab 2 is active");

  CTUI_WM_MUX_WINDOW *f = ctui_wm_mux_focused(&mux);
  CTUI_TEST_ASSERT(f && f->id == 8,
                   "focus is the visible tab's window, not the hidden "
                   "tab's (got %d)",
                   f ? f->id : -1);
  CTUI_TEST_ASSERT(!ctui_wm_mux_window(&mux, 1)->is_focused,
                   "hidden tab's active window isn't focused");
  CTUI_TEST_ASSERT(ctui_wm_mux_tab_of(&mux, 5) == t1, "window 5 in tab 1");
  CTUI_TEST_ASSERT(mux.strip_argv && mux.strip_argv[2] &&
                       strcmp(mux.strip_argv[2], "DP-1/main") == 0 &&
                       !mux.strip_argv[3],
                   "strip argv kept for cloning");
  CTUI_TEST_ASSERT(ctui_wm_mux_repairer(&mux) == 1,
                   "the lowest strip id repairs stripless tabs");
  t1->strip = 0;
  CTUI_TEST_ASSERT(ctui_wm_mux_repairer(&mux) == 7,
                   "its strip gone: the next one does");
  t1->strip = 1;

  /* the strip, rendered from that model */
  int rows = 1, cols = 40;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WM_TABSTRIP ts = ctui_wm_tabstrip_make();
  ts.in_kitty = 1;
  ts.mux = mux;
  CTUI_WIDGET strip =
      ctui_widget_make(0, 0, 0, 0, &ts, ctui_wm_tabstrip_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&strip};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);

  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " 1 htop  2 ~/Projects  + "),
                   "strip shows both tabs and the + button");
  CTUI_TEST_ASSERT(screen->cells[6].bg == CTUI_COLOR_DEFAULT &&
                       screen->cells[9].bg == CTUI_COLOR_CYAN,
                   "only the active tab is highlighted");
  CTUI_TEST_ASSERT(ts.hit_count == 3 && ts.hits[0].tab_id == 1 &&
                       ts.hits[1].tab_id == 3 && ts.hits[1].col0 == 8 &&
                       ts.hits[2].tab_id == 0,
                   "click targets line up with the labels");

  /* narrow: the active tab scrolls into view */
  ctui_test_resize(&app, screen, 1, 18);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " 2 ~/Projects  + "),
                   "active tab kept visible when the strip is narrow");

  /* more rows: the tabs wrap instead */
  ctui_test_resize(&app, screen, 2, 14);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " 1 htop ") &&
                       ctui_test_row_contains(screen, 1, " 2 ~/Projects "),
                   "two rows: the second tab wraps onto the next line");
  CTUI_TEST_ASSERT(ts.hit_count == 2 && ts.hits[1].row == 1 &&
                       ts.hits[1].col0 == 0,
                   "the \"+\" doesn't fit after it; hits carry their row");
  ctui_test_resize(&app, screen, 2, 18);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, " 2 ~/Projects  + ") &&
                       ts.hit_count == 3 && ts.hits[2].row == 1,
                   "with room, the \"+\" follows the last tab");

  /* a title of zero-width codepoints: 24 columns are far more than the
   * label's bytes (any program in the tab sets its title, OSC 2) */
  char *zw = malloc(1 + 300 * 2 + 1);
  size_t zn = 0;
  zw[zn++] = 'a';
  for (int i = 0; i < 300; i++) {
    zw[zn++] = '\xcc'; /* U+0301 combining acute accent */
    zw[zn++] = '\x81';
  }
  zw[zn] = '\0';
  free(t1->title);
  t1->title = zw;
  ctui_test_resize(&app, screen, 1, 40);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " 1 a") &&
                       ctui_test_row_contains(screen, 0, "2 ~/Projects"),
                   "a zero-width-heavy title is cut in bytes too");

  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_wm_mux_free(&mux);

  test_arrange_plan();
  test_split_of();
  return ctui_test_summary();
}
