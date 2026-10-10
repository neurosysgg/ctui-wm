/* The multiplexer model (mux.c) built from a trimmed real `ls` capture,
 * and the tab strip rendering it -- everything short of talking to a live
 * kitty, which the zone's live test on DP-1 covers (see CLAUDE.md). */
/* strdup is POSIX, not C11; setenv, mkdtemp (drawn_fixture.h) */
#define _DEFAULT_SOURCE

#include "mux.h"
#include "widgets/tabstrip.h"

#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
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

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

/* a tab split into panes: a header, an entry per pane, a mark; folded, the
 * header alone (the mux itself is the fixture's, left as it was) */
static void test_panes(CTUI_WM_MUX *mux) {
  char err[256] = "";
  CTUI_JSON *vars = ctui_json_parse(
      "[{\"tabs\": [{\"id\": 1, \"is_active\": true, \"windows\": ["
      " {\"id\": 1, \"title\": \"s\", \"user_vars\": {\"ctui_wm\": "
      "\"strip\", \"ctui_wm_panes\": \"1,quad\"}},"
      " {\"id\": 2, \"title\": \"a\"}, {\"id\": 3, \"title\": \"b\"}]}]}]",
      err, sizeof err);
  CTUI_WM_MUX m2;
  ctui_wm_mux_from_ls(&m2, vars);
  CTUI_TEST_ASSERT(m2.tab_count == 1 && m2.tabs[0].panes_folded &&
                       strcmp(m2.tabs[0].panes_layout, "quad") == 0,
                   "the panes var: folded and the layout");
  CTUI_TEST_ASSERT(
      !m2.tabs[0].panes_name[0] &&
          strcmp(ctui_wm_mux_panes_label(&m2.tabs[0]), "Quarters") == 0,
      "no name: the layout's label");
  ctui_wm_mux_free(&m2);
  vars = ctui_json_parse(
      "[{\"tabs\": [{\"id\": 1, \"windows\": [{\"id\": 1, \"user_vars\":"
      " {\"ctui_wm\": \"strip\", \"ctui_wm_panes\": \"0,halves,logs, live\"}}"
      "]}]}]",
      err, sizeof err);
  ctui_wm_mux_from_ls(&m2, vars);
  CTUI_TEST_ASSERT(
      strcmp(m2.tabs[0].panes_layout, "halves") == 0 &&
          strcmp(ctui_wm_mux_panes_label(&m2.tabs[0]), "logs, live") == 0,
      "a name (commas and all) shows instead of the layout");
  ctui_wm_mux_free(&m2);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_mux_layout_label("55/27.5"), "Two thirds") ==
                           0 &&
                       strcmp(ctui_wm_mux_layout_label(""), "Split") == 0,
                   "layout labels, \"Split\" for a tab split by hand");

  CTUI_WM_MUX_TAB *t1 = &mux->tabs[0];
  CTUI_SCREEN *screen = ctui_screen_create(1, 60);
  CTUI_WM_TABSTRIP ts = ctui_wm_tabstrip_make();
  ts.in_kitty = 1;
  ts.mux = *mux;
  CTUI_WIDGET strip =
      ctui_widget_make(0, 0, 0, 0, &ts, ctui_wm_tabstrip_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&strip};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, 1, 60);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(
          screen, 0,
          " \xe2\x96\xbe Split  1 vim notes \xe2\x94\x8a 2 htop "
          "\xe2\x94\x8a 2 ~/Projects  + "),
      "a split tab: a header like a group's, its panes numbered as super+N "
      "counts them, a mark between, a mark");
  int pane = -1, header = -1;
  for (int i = 0; i < ts.hit_count; i++) {
    pane = ts.hits[i].window == 5 ? i : pane;
    header = ts.hits[i].panes ? i : header;
  }
  CTUI_TEST_ASSERT(pane >= 0 && ts.hits[pane].tab_id == 1 && header == 0 &&
                       ts.hits[header].tab_id == 1,
                   "panes and the header click as the tab's");

  /* on screen: the tab's last pane is the highlighted one */
  t1->is_active = 1;
  mux->tabs[1].is_active = 0;
  ts.mux = *mux;
  ctui_app_render(&app, screen);
  int col = ts.hits[pane].col0 + 1;
  CTUI_TEST_ASSERT(screen->cells[col].bg == CTUI_COLOR_CYAN &&
                       screen->cells[ts.hits[pane - 1].col0 + 1].bg ==
                           CTUI_COLOR_DEFAULT,
                   "the active tab's focused pane is highlighted");
  ts.mux.focused = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(screen->cells[col].bg == CTUI_COLOR_WHITE &&
                       screen->cells[col].fg == CTUI_COLOR_BLACK,
                   "the keyboard elsewhere: the idle colours instead");
  CTUI_BUF sum = {0};
  ctui_wm_mux_summary(&ts.mux, &sum);
  CTUI_TEST_ASSERT(
      sum.s && strstr(sum.s, "{\"tab\":1,\"title\":\"Split\",\"depth\":0,"
                             "\"panes\":2,\"folded\":false,\"active\":true},"
                             "{\"tab\":1,\"window\":2,\"title\":\"vim notes\","
                             "\"depth\":1,\"active\":false},{\"tab\":1,"
                             "\"window\":5,\"title\":\"htop\",\"depth\":1,"
                             "\"active\":true},{\"tab\":3"),
      "the summary: a split tab's panes below it, its focused one active: "
      "%s",
      sum.s);
  free(sum.s);

  t1->panes_folded = 1;
  free(t1->panes_layout);
  t1->panes_layout = strdup("halves");
  ts.mux = *mux;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0,
                             " \xe2\x96\xb8 Halves (2)  2 htop \xe2\x94\x8a 2 "
                             "~/Projects  + ") &&
          screen->cells[15].bg == CTUI_COLOR_CYAN &&
          screen->cells[1].bg != CTUI_COLOR_CYAN,
      "folded while on screen: the header and the pane you're in, lit, as "
      "a folded group");
  t1->is_active = 0;
  ts.mux.tabs[0].is_active = 0;
  ts.mux.tabs[1].is_active = 1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0,
                                          " \xe2\x96\xb8 Halves (2)  2 "
                                          "~/Projects  + "),
                   "folded elsewhere: the header alone");
  t1->panes_folded = 0;
  mux->tabs[1].is_active = 1;
  ctui_app_free(&app);
  ctui_screen_free(screen);
}

/* Arrange as...: which cell each window goes next to, and which way */
static void test_arrange_plan(void) {
  CTUI_WM_MUX_CELL c[8];
  double bias;
  int n = ctui_wm_mux_arrange_plan("quad", 2, c, 8, &bias);
  CTUI_TEST_ASSERT(n == 4 && bias == 0,
                   "quad has four cells, whatever the "
                   "window count (got %d)",
                   n);
  CTUI_TEST_ASSERT(c[1].parent == 0 && c[1].horizontal && c[2].parent == 0 &&
                       !c[2].horizontal && c[3].parent == 1 && !c[3].horizontal,
                   "quad: B right of A, C under A, D under B");
  n = ctui_wm_mux_arrange_plan("halves", 4, c, 8, &bias);
  CTUI_TEST_ASSERT(n == 4 && c[1].horizontal && c[2].parent == 1 &&
                       !c[2].horizontal && c[3].parent == 2 && !c[3].horizontal,
                   "halves with four: the extras stack in the right half");
  n = ctui_wm_mux_arrange_plan("55/27.5", 2, c, 8, &bias);
  CTUI_TEST_ASSERT(n == 2 && bias > 66 && bias < 67,
                   "55/27.5: the anchor keeps two thirds (%.1f)", bias);
  n = ctui_wm_mux_arrange_plan("stack", 1, c, 8, &bias);
  CTUI_TEST_ASSERT(n == 2 && !c[1].horizontal, "stack: one below the other");
  CTUI_TEST_ASSERT(ctui_wm_mux_arrange_plan("grid", 2, c, 8, &bias) == -1 &&
                       ctui_wm_mux_arrange_plan("halves", 9, c, 8, &bias) == -1,
                   "unknown names and too many windows are refused");
}

/* a tab's split tree from `ls`: pairs name window groups, not windows */
static void test_split_of(void) {
  char err[128] = "";
  CTUI_JSON *tab = ctui_json_parse(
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
  ctui_json_free(tab);
  tab = ctui_json_parse("{\"groups\": [{\"id\": 1, \"windows\": [1]}],"
                        " \"layout_state\": {\"pairs\": {\"one\": 1}}}",
                        err, sizeof err);
  CTUI_TEST_ASSERT(ctui_wm_mux_split_of(tab, 1, &top) == -1,
                   "a lone window isn't in a split");
  ctui_json_free(tab);

  /* two strips in a tab (session 66, live): a repair strip on top with
   * the panes var, the first one squeezed to the bottom */
  CTUI_WM_MUX m;
  ctui_wm_mux_from_ls(
      &m, ctui_json_parse(
              "[{\"tabs\": [{\"id\": 1, \"is_active\": true,"
              " \"groups\": [{\"id\": 1, \"windows\": [1]},"
              "  {\"id\": 2, \"windows\": [2]}, {\"id\": 3, \"windows\": [3]},"
              "  {\"id\": 6, \"windows\": [4]}],"
              " \"layout_state\": {\"pairs\": {\"horizontal\": false,"
              "  \"one\": 2, \"two\": {\"horizontal\": false, \"one\": {"
              "  \"bias\": 0.66, \"one\": 3, \"two\": 6}, \"two\": 1}}},"
              " \"windows\": ["
              " {\"id\": 1, \"user_vars\": {\"ctui_wm\": \"strip\"}},"
              " {\"id\": 2, \"user_vars\": {\"ctui_wm\": \"strip\","
              "  \"ctui_wm_panes\": \"0,55/27.5,main()\"}},"
              " {\"id\": 3, \"title\": \"a\"}, {\"id\": 4, \"title\": \"b\"}"
              "]}]}]",
              err, sizeof err));
  CTUI_TEST_ASSERT(
      m.tabs[0].strips == 2 && m.tabs[0].strip == 2 && m.tabs[0].strip_top &&
          strcmp(m.tabs[0].panes_name, "main()") == 0 && m.tabs[0].panes == 2,
      "two strips: the one on top is the tab's (window 1 "
      "closes itself), its panes var read");
  ctui_wm_mux_free(&m);
  ctui_wm_mux_from_ls(
      &m, ctui_json_parse(
              "[{\"tabs\": [{\"id\": 1, \"windows\": ["
              " {\"id\": 3, \"title\": \"a\"},"
              " {\"id\": 5, \"user_vars\": {\"ctui_wm\": \"strip\"}},"
              " {\"id\": 4, \"user_vars\": {\"ctui_wm\": \"strip\"}}]}]}]",
              err, sizeof err));
  CTUI_TEST_ASSERT(m.tabs[0].strips == 2 && m.tabs[0].strip == 5 &&
                       !m.tabs[0].strip_top,
                   "two strips, neither on top: the first in kitty's order");
  ctui_wm_mux_free(&m);
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* a model of tabs named by their group paths (the var's format), for
 * the group tests; tab `active` (0-based) is the visible one */
static void groups_model(CTUI_WM_MUX *mux, const char *const *paths, int n,
                         int active) {
  memset(mux, 0, sizeof *mux);
  mux->tabs = calloc((size_t)n, sizeof *mux->tabs);
  mux->tab_count = n;
  for (int i = 0; i < n; i++) {
    CTUI_WM_MUX_TAB *t = &mux->tabs[i];
    char title[16];
    snprintf(title, sizeof title, "t%d", i + 1);
    t->id = 10 + i;
    t->strip = 100 + i;
    t->last = 200 + i;
    t->is_active = i == active;
    t->title = malloc(strlen(title) + 1);
    strcpy(t->title, title);
    t->depth = ctui_wm_mux_groups_parse(paths[i], &t->groups);
  }
}

/* plan r's path of tab i, formatted, compared with want */
static int path_is(const CTUI_WM_MUX_REGROUP *r, int i, const char *want) {
  char *got = ctui_wm_mux_groups_format(r->paths[i], r->depths[i]);
  int ok = strcmp(got, want) == 0;
  if (!ok) {
    printf("    tab %d: got \"%s\", want \"%s\"\n", i + 1, got, want);
  }
  free(got);
  return ok;
}

static void test_groups(void) {
  CTUI_WM_MUX_GROUP *g;
  int d = ctui_wm_mux_groups_parse("3,0,build/7,1,a%2Cb%2F%25", &g);
  CTUI_TEST_ASSERT(d == 2 && g[0].id == 3 && !g[0].folded &&
                       strcmp(g[0].name, "build") == 0 && g[1].folded &&
                       strcmp(g[1].name, "a,b/%") == 0,
                   "a path parses, names unescaped");
  char *back = ctui_wm_mux_groups_format(g, d);
  CTUI_TEST_ASSERT(strcmp(back, "3,0,build/7,1,a%2Cb%2F%25") == 0,
                   "and formats back the same (%s)", back);
  free(back);
  ctui_wm_mux_groups_free(g, d);
  CTUI_TEST_ASSERT(ctui_wm_mux_groups_parse("", &g) == 0 &&
                       ctui_wm_mux_groups_parse("x/2,0,ok", &g) == 1 &&
                       g[0].id == 2,
                   "empty = no group; a broken entry is skipped");
  ctui_wm_mux_groups_free(g, 1);

  CTUI_WM_MUX mux;
  CTUI_WM_MUX_REGROUP r;
  /* two loose tabs: a new group around them */
  const char *loose[] = {"", "", "5,0,old"};
  groups_model(&mux, loose, 3, 1);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_group_left(&mux, &r) == 0 &&
                       path_is(&r, 0, "6,0,Group 6") &&
                       path_is(&r, 1, "6,0,Group 6") &&
                       path_is(&r, 2, "5,0,old"),
                   "grouping two loose tabs makes a new group (next free id)");
  ctui_wm_mux_regroup_free(&r);
  ctui_wm_mux_free(&mux);

  /* the left one is two levels deep: one level per press */
  const char *deep[] = {"1,0,A/2,0,B", ""};
  groups_model(&mux, deep, 2, 1);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_group_left(&mux, &r) == 0 &&
                       path_is(&r, 1, "1,0,A"),
                   "next to a nested group: join its outer group first");
  ctui_wm_mux_regroup_free(&r);
  ctui_wm_mux_free(&mux);
  const char *deeper[] = {"1,0,A/2,0,B", "1,0,A"};
  groups_model(&mux, deeper, 2, 1);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_group_left(&mux, &r) == 0 &&
                       path_is(&r, 1, "1,0,A/2,0,B"),
                   "then the inner one");
  ctui_wm_mux_regroup_free(&r);
  ctui_wm_mux_free(&mux);

  /* we're first in a group, the left one is loose: it joins ours */
  const char *first[] = {"", "4,0,G", "4,0,G"};
  groups_model(&mux, first, 3, 1);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_group_left(&mux, &r) == 0 &&
                       path_is(&r, 0, "4,0,G") && path_is(&r, 1, "4,0,G"),
                   "a loose tab on the left joins our group");
  ctui_wm_mux_regroup_free(&r);
  ctui_wm_mux_free(&mux);

  groups_model(&mux, first, 3, 0);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_group_left(&mux, &r) == -1,
                   "the first tab has nothing on its left");
  ctui_wm_mux_free(&mux);

  /* leaving from the middle of a group moves past its end */
  const char *mid[] = {"4,0,G", "4,0,G/8,0,H", "4,0,G/8,0,H", "4,0,G/8,0,H",
                       ""};
  groups_model(&mux, mid, 5, 2);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_ungroup(&mux, &r) == 0 &&
                       path_is(&r, 2, "4,0,G") && r.move == 1,
                   "leaving H from its middle: one level up, moved past H "
                   "(move %d)",
                   r.move);
  ctui_wm_mux_regroup_free(&r);
  ctui_wm_mux_free(&mux);
  groups_model(&mux, mid, 5, 1);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_ungroup(&mux, &r) == 0 && r.move == 0,
                   "from its first tab: no move");
  ctui_wm_mux_regroup_free(&r);
  ctui_wm_mux_free(&mux);
  groups_model(&mux, mid, 5, 4);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_ungroup(&mux, &r) == -1,
                   "a loose tab has no group to leave");
  ctui_wm_mux_free(&mux);

  /* fold and dissolve reach every member */
  groups_model(&mux, mid, 5, 0);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_fold(&mux, 8, -1, &r) == 0 &&
                       path_is(&r, 1, "4,0,G/8,1,H") &&
                       path_is(&r, 3, "4,0,G/8,1,H") && path_is(&r, 0, "4,0,G"),
                   "folding H marks all of its tabs");
  ctui_wm_mux_regroup_free(&r);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_dissolve(&mux, 4, &r) == 0 &&
                       path_is(&r, 0, "") && path_is(&r, 2, "8,0,H"),
                   "dissolving G keeps H, one level up");
  ctui_wm_mux_regroup_free(&r);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_fold(&mux, 99, -1, &r) == -1,
                   "an unknown group: nothing to do");
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_rename(&mux, 8, "tests, 50%/all", &r) ==
                           0 &&
                       path_is(&r, 1, "4,0,G/8,0,tests%2C 50%25%2Fall") &&
                       path_is(&r, 3, "4,0,G/8,0,tests%2C 50%25%2Fall") &&
                       path_is(&r, 0, "4,0,G"),
                   "renaming H reaches all of its tabs, escaped");
  ctui_wm_mux_regroup_free(&r);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_rename(&mux, 8, "", &r) == -1 &&
                       ctui_wm_mux_plan_rename(&mux, 99, "x", &r) == -1,
                   "no empty names, no unknown groups");
  ctui_wm_mux_free(&mux);

  /* moving a group swaps it with its neighbour at the same level: a tab
   * or a whole group, never out of its parent */
  const char *mv[] = {
      "", "1,0,A", "1,0,A", "1,0,A/2,0,B", "1,0,A/2,0,B", "1,0,A/3,0,C",
      "", "5,0,D"};
  groups_model(&mux, mv, 8, 0);
  int a0 = -1, a1 = -1, b1 = -1;
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_move_group(&mux, 1, -1, &a0, &a1, &b1) ==
                           0 &&
                       a0 == 0 && a1 == 1 && b1 == 6,
                   "A left: past the loose tab 0 (%d %d %d)", a0, a1, b1);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_move_group(&mux, 1, 1, &a0, &a1, &b1) ==
                           0 &&
                       a0 == 1 && a1 == 6 && b1 == 7,
                   "A right: past tab 6");
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_move_group(&mux, 2, -1, &a0, &a1, &b1) ==
                           0 &&
                       a0 == 2 && a1 == 3 && b1 == 5,
                   "B left: past A's loose tab 2, inside A");
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_move_group(&mux, 2, 1, &a0, &a1, &b1) ==
                           0 &&
                       a0 == 3 && a1 == 5 && b1 == 6,
                   "B right: past the whole group C");
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_move_group(&mux, 3, 1, &a0, &a1, &b1) == -1,
                   "C is last in A: can't leave it by moving");
  CTUI_TEST_ASSERT(
      ctui_wm_mux_plan_move_group(&mux, 5, 1, &a0, &a1, &b1) == -1 &&
          ctui_wm_mux_plan_move_group(&mux, 5, -1, &a0, &a1, &b1) == 0 &&
          a0 == 6 && a1 == 7 && b1 == 8,
      "D: last overall, left past tab 6");
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_move_group(&mux, 1, -1, &a0, &a1, &b1) ==
                           0 &&
                       ctui_wm_mux_innermost_group(&mux) == 0,
                   "tab 0 is in no group");
  ctui_wm_mux_free(&mux);
  groups_model(&mux, mv, 8, 4);
  CTUI_TEST_ASSERT(ctui_wm_mux_innermost_group(&mux) == 2,
                   "tab 4's innermost group is B");
  ctui_wm_mux_free(&mux);

  /* the strip */
  const char *shown[] = {
      "",          "3,0,build", "3,0,build/7,0,test", "3,0,build/7,0,test",
      "3,0,build", ""};
  groups_model(&mux, shown, 6, 5);
  int rows = 1, cols = 80;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WM_TABSTRIP ts = ctui_wm_tabstrip_make();
  ts.in_kitty = 1;
  ts.mux = mux;
  CTUI_WIDGET strip =
      ctui_widget_make(0, 0, 0, 0, &ts, ctui_wm_tabstrip_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&strip};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  CTUI_BUF sum = {0};
  ctui_wm_mux_summary(&mux, &sum);
  CTUI_TEST_ASSERT(
      sum.s &&
          strcmp(
              sum.s,
              "[{\"tab\":10,\"title\":\"t1\",\"depth\":0,\"panes\":0,"
              "\"folded\":false,\"active\":false},{\"group\":3,\"name\":\"build\","
              "\"depth\":0,\"folded\":false,\"count\":4},{\"tab\":11,"
              "\"title\":\"t2\",\"depth\":1,\"panes\":0,\"folded\":false,\"active\":false},"
              "{\"group\":7,\"name\":\"test\",\"depth\":1,\"folded\":"
              "false,\"count\":2},{\"tab\":12,\"title\":\"t3\",\"depth\":2,"
              "\"panes\":0,\"folded\":false,\"active\":false},{\"tab\":13,\"title\":\"t4\","
              "\"depth\":2,\"panes\":0,\"folded\":false,\"active\":false},{\"tab\":14,"
              "\"title\":\"t5\",\"depth\":1,\"panes\":0,\"folded\":false,\"active\":false},"
              "{\"tab\":15,\"title\":\"t6\",\"depth\":0,\"panes\":0,"
              "\"folded\":false,\"active\":true}]") == 0,
      "the summary: headers before their members, depths: %s", sum.s);
  free(sum.s);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(
                       screen, 0,
                       " 1 t1  \xe2\x96\xbe build  2 t2 \xe2\x94\x8a"
                       " \xe2\x96\xbe test  3 t3 \xe2\x94\x8a 4 t4 \xe2\x94\x8a"
                       " 5 t5 \xe2\x94\x8a 6 t6  + "),
                   "groups open inline, a mark between members, each closed "
                   "by one");
  int header = -1;
  for (int i = 0; i < ts.hit_count; i++) {
    header = ts.hits[i].group == 7 && header < 0 ? i : header;
  }
  CTUI_TEST_ASSERT(header >= 0 && ts.hits[header].tab_id == 0,
                   "a group's header is a click target of its own");

  /* build folded, the active tab inside test: shown after the header */
  for (int i = 1; i <= 4; i++) {
    ts.mux.tabs[i].groups[0].folded = 1;
  }
  ts.mux.tabs[5].is_active = 0;
  ts.mux.tabs[3].is_active = 1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0,
                             " 1 t1  \xe2\x96\xb8 build (4)  4 t4 \xe2\x94\x8a"
                             " 6 t6  + "),
      "folded: name and count, only the active tab inside shows");
  sum = (CTUI_BUF){0};
  ctui_wm_mux_summary(&ts.mux, &sum);
  CTUI_TEST_ASSERT(
      sum.s &&
          strcmp(
              sum.s,
              "[{\"tab\":10,\"title\":\"t1\",\"depth\":0,\"panes\":0,"
              "\"folded\":false,\"active\":false},{\"group\":3,\"name\":\"build\","
              "\"depth\":0,\"folded\":true,\"count\":4},{\"tab\":13,"
              "\"title\":\"t4\",\"depth\":2,\"panes\":0,\"folded\":false,\"active\":true},"
              "{\"tab\":15,\"title\":\"t6\",\"depth\":0,\"panes\":0,"
              "\"folded\":false,\"active\":false}]") == 0,
      "the summary, folded: the header and the active tab inside: %s", sum.s);
  free(sum.s);
  ts.mux.tabs[3].is_active = 0;
  ts.mux.tabs[0].is_active = 1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(
                       screen, 0, " 1 t1  \xe2\x96\xb8 build (4)  6 t6  + "),
                   "folded with nothing active inside: just the header");

  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_wm_mux_free(&ts.mux);

  /* moving a tab: past its neighbour at its own level, a tab or a group */
  groups_model(&mux, shown, 6, 5);
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_move_tab(&mux, 11, 1, &a0, &a1, &b1) == 0 &&
                       a0 == 1 && a1 == 2 && b1 == 4,
                   "t2 right: past the whole group test, inside build");
  CTUI_TEST_ASSERT(ctui_wm_mux_plan_move_tab(&mux, 10, 1, &a0, &a1, &b1) == 0 &&
                       a0 == 0 && a1 == 1 && b1 == 5,
                   "t1 right: past the whole group build");
  CTUI_TEST_ASSERT(
      ctui_wm_mux_plan_move_tab(&mux, 14, 1, &a0, &a1, &b1) == -1 &&
          ctui_wm_mux_plan_move_tab(&mux, 12, -1, &a0, &a1, &b1) == -1,
      "last (first) in its group: nowhere to go");

  /* going to a group: its tab used last, else its first */
  CTUI_TEST_ASSERT(ctui_wm_mux_group_target(&mux, 7) == &mux.tabs[2] &&
                       ctui_wm_mux_group_target(&mux, 99) == NULL,
                   "never used: the group's first tab");
  mux.tabs[2].focused_at = 5;
  mux.tabs[3].focused_at = 9;
  CTUI_TEST_ASSERT(ctui_wm_mux_group_target(&mux, 7) == &mux.tabs[3] &&
                       ctui_wm_mux_group_target(&mux, 3) == &mux.tabs[3],
                   "the one used last, nested groups too");
  mux.tabs[1].focused_at = 20;
  CTUI_TEST_ASSERT(ctui_wm_mux_group_target(&mux, 3) == &mux.tabs[1],
                   "build's own tab used later");
  ctui_wm_mux_free(&mux);
}

/* the strip (1) over panes 2 | (3 over 4) */
static void test_at_top(void) {
  char err[128];
  /* panes in layout order: a swap (move_window) reorders "groups" only */
  CTUI_WM_MUX m;
  ctui_wm_mux_from_ls(
      &m, ctui_json_parse(
              "[{\"tabs\": [{\"id\": 1, \"is_active\": true, \"windows\": "
              "[{\"id\": 1, \"user_vars\": {\"ctui_wm\": \"strip\"}}, "
              "{\"id\": 2}, {\"id\": 3}], \"groups\": [{\"id\": 1, "
              "\"windows\": [1]}, {\"id\": 3, \"windows\": [3]}, {\"id\": 2, "
              "\"windows\": [2]}]}]}]",
              err, sizeof err));
  CTUI_TEST_ASSERT(m.tab_count == 1 && ctui_wm_mux_pane(&m.tabs[0], 1) == 3 &&
                       ctui_wm_mux_pane(&m.tabs[0], 2) == 2,
                   "panes count in layout order, not creation order");
  ctui_wm_mux_free(&m);
  CTUI_JSON *tab = ctui_json_parse(
      "{\"groups\": [{\"id\": 1, \"windows\": [1]}, {\"id\": 2, "
      "\"windows\": [2]}, {\"id\": 3, \"windows\": [3]}, {\"id\": 4, "
      "\"windows\": [4]}], \"layout_state\": {\"pairs\": {\"horizontal\": "
      "false, \"one\": 1, \"two\": {\"horizontal\": true, \"one\": 2, "
      "\"two\": {\"horizontal\": false, \"one\": 3, \"two\": 4}}}}}",
      err, sizeof err);
  CTUI_TEST_ASSERT(ctui_wm_mux_at_top(tab, 2) && ctui_wm_mux_at_top(tab, 3) &&
                       !ctui_wm_mux_at_top(tab, 4) &&
                       !ctui_wm_mux_at_top(tab, 1) &&
                       !ctui_wm_mux_at_top(tab, 9),
                   "up from 2 or 3 would hit the strip, from 4 it's 3");
  ctui_json_free(tab);
}

int main(void) {
  ctui_log_init(E_ALL);

  char err[256] = "";
  CTUI_WM_MUX mux;
  CTUI_TEST_ASSERT(
      ctui_wm_mux_from_ls(&mux, ctui_json_parse(LS, err, sizeof err)) == 0,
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
  CTUI_TEST_ASSERT(mux.focused, "a focused window: the panel has the keyboard");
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
  CTUI_TEST_ASSERT(t1->panes == 2 && t2->panes == 1 && !t1->panes_folded &&
                       t1->panes_layout && !t1->panes_layout[0],
                   "panes counted, no header state without the var");
  CTUI_TEST_ASSERT(
      ctui_wm_mux_pane(t1, 1) == 2 && ctui_wm_mux_pane(t1, 2) == 5 &&
          !ctui_wm_mux_pane(t1, 3) && !ctui_wm_mux_pane(t1, 0) &&
          ctui_wm_mux_pane(t2, 1) == 8 && !ctui_wm_mux_pane(NULL, 1),
      "pane N counts the tab's windows without its strip");
  CTUI_TEST_ASSERT(ctui_wm_mux_tab_name(t1) == ctui_wm_mux_panes_label(t1) &&
                       ctui_wm_mux_tab_name(t2) == t2->title,
                   "a tab is renamed from its header if split, else its title");
  test_panes(&mux);
  test_at_top();
  /* the tests below are about tabs: tab 1 as one of them */
  t1->panes = 1;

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

  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, " 1 htop  2 ~/Projects  + "),
      "strip shows both tabs and the + button");
  CTUI_TEST_ASSERT(screen->cells[6].bg == CTUI_COLOR_DEFAULT &&
                       screen->cells[9].bg == CTUI_COLOR_CYAN,
                   "only the active tab is highlighted");

  /* in a look: 95's property-sheet tabs under the titles */
  drawn_begin();
  ts.drawn = 1;
  ctui_app_render(&app, screen);
  const CTUI_CELL *hid = &screen->cells[3], *cur = &screen->cells[11];
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, " 1 htop  2 ~/Projects  + ") &&
          ts.under.nput == 3 && ts.under.put[0].col == 1 &&
          ts.under.put[0].cols == 8 && ts.under.put[1].col == 9 &&
          ts.under.put[1].cols == 14 && ts.under.put[2].col == 23 &&
          ts.under.put[2].cols == 3,
      "a tab under each title (1-based), the + a button (%d)", ts.under.nput);
  CTUI_TEST_ASSERT(cur->bg == CTUI_COLOR_DEFAULT &&
                       cur->color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       cur->fg_r == 0 && hid->fg_r == 0x80 &&
                       hid->bg == CTUI_COLOR_DEFAULT,
                   "titles over the tabs: the shown one's in the text "
                   "colour, the others' dimmed");
  ts.drawn = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ts.under.nput == 0 && screen->cells[9].bg == CTUI_COLOR_CYAN,
                   "no look: gone, the palette's colours back");
  drawn_end();
  free(ts.under.put);
  free(ts.under.next);
  ts.under = (CTUI_DRAWN_UNDER){0};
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
  char label[8 + 300 * 2];
  snprintf(label, sizeof label, " 1 %s", zw);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, label) &&
                       ctui_test_row_contains(screen, 0, "2 ~/Projects"),
                   "a zero-width-heavy title is cut in bytes too (one "
                   "glyph: a with its accents, as many as a cell keeps)");

  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_wm_mux_free(&mux);

  test_arrange_plan();
  test_groups();
  test_split_of();
  return ctui_test_summary();
}
