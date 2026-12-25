/* ctui-term's multiplexer (apps/term/termmux.c): tabs, pane trees, the
 * layout in cells, focus by direction, presets and arrange, unsplit, and
 * the groups through mux.c's planners -- the model alone, no terminals;
 * and the control verbs over it (apps/term/termctl.c) */
/* strdup is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "term/termctl.h"
#include "term/termmux.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int freed;
static void free_data(void *ctx) {
  freed++;
  free(ctx);
}

static CTUI_WM_TERM_PANE *tagged(CTUI_WM_TERM_PANE *pane) {
  pane->data = malloc(1);
  return pane;
}

/* the rectangle pane_id got in `tab` laid out in area; w = -1 if none */
static CTUI_WM_TERM_RECT rect_of(const CTUI_WM_TERM_TAB *tab,
                                 CTUI_WM_TERM_RECT area, int pane_id) {
  CTUI_WM_TERM_PLACE placed[32];
  int count = ctui_wm_term_mux_layout(tab, area, placed, 32);

  for (int i = 0; i < count && i < 32; i++) {
    if (placed[i].pane && placed[i].pane->id == pane_id) {
      return placed[i].r;
    }
  }

  return (CTUI_WM_TERM_RECT){0, 0, -1, -1};
}

static int rect_is(CTUI_WM_TERM_RECT rect, int x, int y, int w, int h) {
  if (rect.x == x && rect.y == y && rect.w == w && rect.h == h) {
    return 1;
  }

  printf("    got %d,%d %dx%d, want %d,%d %dx%d\n", rect.x, rect.y, rect.w,
         rect.h, x, y, w, h);
  return 0;
}

/* the tabs' ids in order, as "1 3 2" */
static const char *order(const CTUI_WM_TERM_MUX *mux) {
  static char text[128];
  int order_at = 0;

  text[0] = '\0';
  for (int i = 0; i < mux->tab_count && order_at < 120; i++) {
    order_at += snprintf(text + order_at, sizeof text - (size_t)order_at,
                         "%s%d", i ? " " : "", mux->tabs[i]->id);
  }

  return text;
}

static const CTUI_WM_TERM_RECT AREA = {0, 0, 81, 25};

static void test_tabs(void) {
  CTUI_WM_TERM_MUX mux;
  ctui_wm_term_mux_init(&mux, free_data);
  freed = 0;
  CTUI_TEST_ASSERT(!ctui_wm_term_mux_active(&mux) &&
                       !ctui_wm_term_mux_focused(&mux),
                   "an empty mux has no tab and no pane");
  CTUI_WM_TERM_PANE *a = tagged(ctui_wm_term_mux_new_tab(&mux, "/home"));
  CTUI_WM_TERM_PANE *b = tagged(ctui_wm_term_mux_new_tab(&mux, NULL));

  CTUI_TEST_ASSERT(mux.tab_count == 2 && a->id == 1 && b->id == 2 &&
                       ctui_wm_term_mux_focused(&mux) == b &&
                       strcmp(a->cwd, "/home") == 0 && !b->cwd,
                   "two tabs: the new one active, its pane focused");
  ctui_wm_term_mux_set_title(a, "zsh");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_mux_tab_label(mux.tabs[0]), "zsh") ==
                           0 &&
                       strcmp(ctui_wm_term_mux_tab_label(mux.tabs[1]), "") == 0,
                   "a single pane's tab is labelled by its title");
  ctui_wm_term_mux_rename_tab(mux.tabs[0], "work");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_mux_tab_label(mux.tabs[0]), "work") == 0,
                   "renamed, the name wins over the title");
  ctui_wm_term_mux_rename_tab(mux.tabs[0], "");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_mux_tab_label(mux.tabs[0]), "zsh") == 0,
                   "an empty name gives the title back");

  CTUI_TEST_ASSERT(ctui_wm_term_mux_focus_tab(&mux, 1) == 0 &&
                       ctui_wm_term_mux_focused(&mux) == a &&
                       ctui_wm_term_mux_focus_tab(&mux, 9) == -1,
                   "focusing a tab focuses its pane; an unknown one fails");
  CTUI_WM_TERM_TAB *in;
  CTUI_TEST_ASSERT(ctui_wm_term_mux_pane(&mux, 2, &in) == b &&
                       in == mux.tabs[1] &&
                       !ctui_wm_term_mux_pane(&mux, 7, &in) && !in,
                   "a pane is found with its tab");

  CTUI_WM_TERM_PANE *pane = tagged(ctui_wm_term_mux_new_tab(&mux, NULL));
  CTUI_TEST_ASSERT(strcmp(order(&mux), "1 2 3") == 0,
                   "a tab outside any group goes at the end");
  (void)pane;
  /* closing the active (last) tab: its left neighbour */
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close(&mux, 3) == 0 && mux.tab_count == 2 &&
                       ctui_wm_term_mux_active(&mux)->id == 2 && freed == 1,
                   "a tab's last pane closed closes the tab, its data freed");
  ctui_wm_term_mux_focus_tab(&mux, 1);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close_tab(&mux, 1) == 0 &&
                       ctui_wm_term_mux_active(&mux)->id == 2 && freed == 2,
                   "the first tab closed: the next is active");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close_tab(&mux, 2) == 0 &&
                       mux.active == -1 && freed == 3,
                   "the last tab closed: none active");
  ctui_wm_term_mux_free(&mux);
}

static void test_split_layout(void) {
  CTUI_WM_TERM_MUX mux;
  ctui_wm_term_mux_init(&mux, free_data);
  freed = 0;
  CTUI_WM_TERM_PANE *a = tagged(ctui_wm_term_mux_new_tab(&mux, "/src"));
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(&mux);
  CTUI_TEST_ASSERT(rect_is(rect_of(tab, AREA, a->id), 0, 0, 81, 25),
                   "one pane fills the area");
  CTUI_WM_TERM_PANE *b =
      tagged(ctui_wm_term_mux_split(&mux, a->id, CTUI_WM_TERM_SIDE, 0.5));

  CTUI_TEST_ASSERT(b && strcmp(b->cwd, "/src") == 0 && tab->focus == a->id,
                   "a split: the new pane in the same directory, the focus "
                   "kept");
  CTUI_TEST_ASSERT(rect_is(rect_of(tab, AREA, a->id), 0, 0, 40, 25) &&
                       rect_is(rect_of(tab, AREA, b->id), 41, 0, 40, 25),
                   "side by side: 40 | border | 40");
  CTUI_WM_TERM_PLACE placed[8];
  int count = ctui_wm_term_mux_layout(tab, AREA, placed, 8);
  CTUI_TEST_ASSERT(count == 3 && !placed[1].pane &&
                       placed[1].split == CTUI_WM_TERM_SIDE &&
                       rect_is(placed[1].r, 40, 0, 1, 25),
                   "the border between them is a column");
  CTUI_WM_TERM_PANE *term_pane =
      tagged(ctui_wm_term_mux_split(&mux, b->id, CTUI_WM_TERM_STACK, 0.5));

  CTUI_TEST_ASSERT(
      rect_is(rect_of(tab, AREA, b->id), 41, 0, 40, 12) &&
          rect_is(rect_of(tab, AREA, term_pane->id), 41, 13, 40, 12),
      "the right one stacked: 12 / border / 12");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_panes(tab, NULL, 0) == 3 &&
                       ctui_wm_term_mux_nth(tab, 1) == a &&
                       ctui_wm_term_mux_nth(tab, 3) == term_pane &&
                       !ctui_wm_term_mux_nth(tab, 4),
                   "the panes in order: left, then top right, bottom right");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_mux_tab_label(tab), "Split") == 0,
                   "a split tab without a preset is labelled Split");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_at(tab, AREA, 10, 5) == a &&
                       ctui_wm_term_mux_at(tab, AREA, 60, 20) == term_pane &&
                       !ctui_wm_term_mux_at(tab, AREA, 40, 5),
                   "a cell's pane; none on a border");
  CTUI_WM_TERM_PANE *pane_d =
      tagged(ctui_wm_term_mux_split(&mux, a->id, CTUI_WM_TERM_SIDE, 0.25));
  CTUI_TEST_ASSERT(rect_is(rect_of(tab, AREA, a->id), 0, 0, 29, 25) &&
                       rect_is(rect_of(tab, AREA, pane_d->id), 30, 0, 10, 25),
                   "a quarter share: 29 | 10 of the left half's 40");

  /* a tiny area: no room for a border, the bigger share takes it */
  CTUI_WM_TERM_RECT tiny = {0, 0, 2, 25};
  CTUI_TEST_ASSERT(rect_is(rect_of(tab, tiny, a->id), 0, 0, 2, 25) &&
                       rect_of(tab, tiny, b->id).w == -1,
                   "2 columns: one pane shown, the other left out");

  /* closing: the sibling takes the parent's place, the focus moves to the
   * pane focused last */
  ctui_wm_term_mux_focus(&mux, term_pane->id);
  ctui_wm_term_mux_focus(&mux, pane_d->id);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close(&mux, pane_d->id) == 0 &&
                       freed == 1 && tab->focus == term_pane->id,
                   "the focused pane closed: the one focused before it");
  CTUI_TEST_ASSERT(rect_is(rect_of(tab, AREA, a->id), 0, 0, 40, 25),
                   "its sibling has its space back");
  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_close(&mux, b->id) == 0 &&
          rect_is(rect_of(tab, AREA, term_pane->id), 41, 0, 40, 25),
      "the top right closed: the bottom right fills the column");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close(&mux, 99) == -1, "no such pane");
  ctui_wm_term_mux_free(&mux);
  CTUI_TEST_ASSERT(freed == 4, "freeing the mux frees every pane's data");
}

static void test_directions(void) {
  CTUI_WM_TERM_MUX mux;
  ctui_wm_term_mux_init(&mux, free_data);

  /* quad: a | b over `pane` | `term_pane` */
  CTUI_WM_TERM_PANE *a = ctui_wm_term_mux_new_tab(&mux, NULL);
  CTUI_WM_TERM_PANE *made[3];
  CTUI_TEST_ASSERT(ctui_wm_term_mux_preset(&mux, "quad", made) == 3,
                   "quad makes three panes");
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(&mux);
  CTUI_WM_TERM_PANE *b = made[0];
  CTUI_WM_TERM_PANE *pane = made[1];
  CTUI_WM_TERM_PANE *term_pane = made[2];

  CTUI_TEST_ASSERT(
      rect_is(rect_of(tab, AREA, a->id), 0, 0, 40, 12) &&
          rect_is(rect_of(tab, AREA, pane->id), 0, 13, 40, 12) &&
          rect_is(rect_of(tab, AREA, b->id), 41, 0, 40, 12) &&
          rect_is(rect_of(tab, AREA, term_pane->id), 41, 13, 40, 12),
      "quad: four quarters");
  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_neighbour(&mux, AREA, CTUI_WM_TERM_RIGHT) == b &&
          ctui_wm_term_mux_neighbour(&mux, AREA, CTUI_WM_TERM_DOWN) == pane &&
          !ctui_wm_term_mux_neighbour(&mux, AREA, CTUI_WM_TERM_LEFT) &&
          !ctui_wm_term_mux_neighbour(&mux, AREA, CTUI_WM_TERM_UP),
      "from the top left: right and down, nothing left or up");
  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_focus_dir(&mux, AREA, CTUI_WM_TERM_RIGHT) == 0 &&
          ctui_wm_term_mux_focus_dir(&mux, AREA, CTUI_WM_TERM_DOWN) == 0 &&
          ctui_wm_term_mux_focused(&mux) == term_pane &&
          ctui_wm_term_mux_focus_dir(&mux, AREA, CTUI_WM_TERM_DOWN) == -1,
      "right, then down: the bottom right; down again: the edge");

  /* a tall pane beside two: going left from either reaches it, going
   * right from it picks the one focused last */
  CTUI_WM_TERM_MUX other_mux;
  ctui_wm_term_mux_init(&other_mux, NULL);

  CTUI_WM_TERM_PANE *left_pane = ctui_wm_term_mux_new_tab(&other_mux, NULL);
  CTUI_WM_TERM_PANE *right_top =
      ctui_wm_term_mux_split(&other_mux, left_pane->id, CTUI_WM_TERM_SIDE, 0.5);
  CTUI_WM_TERM_PANE *right_bottom = ctui_wm_term_mux_split(
      &other_mux, right_top->id, CTUI_WM_TERM_STACK, 0.5);

  ctui_wm_term_mux_focus(&other_mux, right_bottom->id);
  ctui_wm_term_mux_focus(&other_mux, left_pane->id);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_neighbour(
                       &other_mux, AREA, CTUI_WM_TERM_RIGHT) == right_bottom,
                   "an even overlap: the pane focused last");
  ctui_wm_term_mux_focus(&other_mux, right_top->id);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_neighbour(&other_mux, AREA,
                                              CTUI_WM_TERM_LEFT) == left_pane,
                   "left from the top right: the tall pane");

  /* moving a pane: it trades places, the focus with it (`right_top` was focused
   * after `right_bottom` now) */
  ctui_wm_term_mux_focus(&other_mux, left_pane->id);
  CTUI_WM_TERM_TAB *other_tab = ctui_wm_term_mux_active(&other_mux);

  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_move_pane(&other_mux, AREA, CTUI_WM_TERM_RIGHT) == 0 &&
          other_tab->focus == left_pane->id &&
          rect_is(rect_of(other_tab, AREA, left_pane->id), 41, 0, 40, 12) &&
          rect_is(rect_of(other_tab, AREA, right_top->id), 0, 0, 40, 25),
      "moved right: it swaps with the top right (focused last)");
  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_move_pane(&other_mux, AREA, CTUI_WM_TERM_DOWN) == 0 &&
          rect_is(rect_of(other_tab, AREA, left_pane->id), 41, 13, 40, 12) &&
          rect_is(rect_of(other_tab, AREA, right_bottom->id), 41, 0, 40, 12),
      "then down: siblings swap");
  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_move_pane(&other_mux, AREA, CTUI_WM_TERM_DOWN) == -1,
      "nothing below: no move");

  /* growing: the border on that side moves */
  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_grow(&other_mux, CTUI_WM_TERM_UP, 0.2) == 0 &&
          rect_is(rect_of(other_tab, AREA, left_pane->id), 41, 8, 40, 17),
      "grown up by a fifth of the column");
  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_grow(&other_mux, CTUI_WM_TERM_LEFT, 0.1) == 0 &&
          rect_is(rect_of(other_tab, AREA, left_pane->id), 33, 8, 48, 17),
      "grown left: the side split's border moves");
  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_grow(&other_mux, CTUI_WM_TERM_RIGHT, 0.1) == -1 &&
          ctui_wm_term_mux_grow(&other_mux, CTUI_WM_TERM_DOWN, 0.1) == -1,
      "no border on the right or below: nothing to move");
  ctui_wm_term_mux_grow(&other_mux, CTUI_WM_TERM_LEFT, 5);
  CTUI_TEST_ASSERT(rect_of(other_tab, AREA, right_bottom->id).w >= 1,
                   "growing stops short of squeezing a pane out");
  ctui_wm_term_mux_free(&other_mux);
  ctui_wm_term_mux_free(&mux);
}

static void test_presets(void) {
  CTUI_WM_TERM_MUX mux;
  ctui_wm_term_mux_init(&mux, NULL);

  CTUI_WM_TERM_PANE *a = ctui_wm_term_mux_new_tab(&mux, NULL);
  CTUI_WM_TERM_PANE *made[8];
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(&mux);

  CTUI_TEST_ASSERT(ctui_wm_term_mux_preset(&mux, "55/27.5", made) == 1 &&
                       rect_is(rect_of(tab, AREA, a->id), 0, 0, 53, 25) &&
                       rect_is(rect_of(tab, AREA, made[0]->id), 54, 0, 27, 25),
                   "55/27.5: two thirds | a third");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_preset(&mux, "thirds", made) == -1,
                   "an unknown preset");

  /* arrange: the focused pane first; three panes as halves stack the two
   * others in the right half, evenly */
  CTUI_WM_TERM_PANE *b = made[0];
  CTUI_WM_TERM_PANE *pane =
      ctui_wm_term_mux_split(&mux, b->id, CTUI_WM_TERM_SIDE, 0.5);

  ctui_wm_term_mux_focus(&mux, pane->id);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_arrange(&mux, "halves", made, 8) == 0 &&
                       strcmp(tab->panes_layout, "halves") == 0 &&
                       strcmp(ctui_wm_term_mux_tab_label(tab), "Halves") == 0,
                   "three panes as halves: none made, the header says so");
  CTUI_TEST_ASSERT(rect_is(rect_of(tab, AREA, pane->id), 0, 0, 40, 25) &&
                       rect_is(rect_of(tab, AREA, a->id), 41, 0, 40, 12) &&
                       rect_is(rect_of(tab, AREA, b->id), 41, 13, 40, 12),
                   "the focused pane left, the others on the right in order");

  /* five as stack: the anchor on top, four sharing the bottom evenly */
  CTUI_WM_TERM_PANE *term_pane =
      ctui_wm_term_mux_split(&mux, b->id, CTUI_WM_TERM_SIDE, 0.5);
  CTUI_WM_TERM_PANE *pane_e =
      ctui_wm_term_mux_split(&mux, term_pane->id, CTUI_WM_TERM_SIDE, 0.5);
  CTUI_WM_TERM_RECT tall = {0, 0, 80, 101};
  CTUI_TEST_ASSERT(ctui_wm_term_mux_arrange(&mux, "stack", made, 8) == 0 &&
                       rect_is(rect_of(tab, tall, pane->id), 0, 0, 80, 50),
                   "five as stack: the anchor has the top half");
  int h[4];
  CTUI_WM_TERM_PANE *rest[4] = {a, b, term_pane, pane_e};

  for (int i = 0; i < 4; i++) {
    h[i] = rect_of(tab, tall, rest[i]->id).h;
  }

  CTUI_TEST_ASSERT(h[0] >= 11 && h[0] <= 12 && h[1] >= 11 && h[1] <= 12 &&
                       h[2] >= 11 && h[2] <= 12 && h[3] >= 11 && h[3] <= 12 &&
                       rect_of(tab, tall, a->id).y <
                           rect_of(tab, tall, pane_e->id).y,
                   "the four others share the bottom evenly, in order");

  /* one pane as quad: three new ones */
  CTUI_WM_TERM_MUX lone_mux;
  ctui_wm_term_mux_init(&lone_mux, NULL);

  CTUI_WM_TERM_PANE *only = ctui_wm_term_mux_new_tab(&lone_mux, "/w");
  CTUI_WM_TERM_TAB *lone_tab = ctui_wm_term_mux_active(&lone_mux);

  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_arrange(&lone_mux, "quad", made, 8) == 3 &&
          strcmp(made[0]->cwd, "/w") == 0 &&
          rect_is(rect_of(lone_tab, AREA, only->id), 0, 0, 40, 12) &&
          rect_is(rect_of(lone_tab, AREA, made[2]->id), 41, 13, 40, 12),
      "one pane as quad: three new panes in its directory");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_arrange(&lone_mux, "nope", made, 8) == -1 &&
                       ctui_wm_term_mux_panes(lone_tab, NULL, 0) == 4,
                   "an unknown preset changes nothing");
  ctui_wm_term_mux_arrange(&lone_mux, "55/27.5", made, 8);
  CTUI_TEST_ASSERT(rect_is(rect_of(lone_tab, AREA, only->id), 0, 0, 53, 25),
                   "re-arranged as 55/27.5: the anchor keeps two thirds");
  ctui_wm_term_mux_free(&lone_mux);
  ctui_wm_term_mux_free(&mux);
}

static void test_unsplit(void) {
  CTUI_WM_TERM_MUX mux;
  ctui_wm_term_mux_init(&mux, free_data);
  freed = 0;
  tagged(ctui_wm_term_mux_new_tab(&mux, NULL));
  CTUI_WM_TERM_PANE *a = tagged(ctui_wm_term_mux_new_tab(&mux, NULL));
  CTUI_WM_TERM_PANE *b =
      tagged(ctui_wm_term_mux_split(&mux, a->id, CTUI_WM_TERM_SIDE, 0.5));
  CTUI_WM_TERM_PANE *term_pane =
      tagged(ctui_wm_term_mux_split(&mux, b->id, CTUI_WM_TERM_STACK, 0.5));

  tagged(ctui_wm_term_mux_new_tab(&mux, NULL));
  ctui_wm_term_mux_focus(&mux, term_pane->id);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_group_left(&mux) == 0,
                   "tab 2 grouped with tab 1");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_unsplit(&mux, 2) == 0 &&
                       mux.tab_count == 5 &&
                       strcmp(order(&mux), "1 2 4 5 3") == 0,
                   "unsplit: a tab for each later pane, right after it");
  CTUI_WM_TERM_TAB *tab2 = ctui_wm_term_mux_tab(&mux, 2);
  CTUI_WM_TERM_TAB *tab4 = ctui_wm_term_mux_tab(&mux, 4);
  CTUI_WM_TERM_TAB *tab5 = ctui_wm_term_mux_tab(&mux, 5);

  CTUI_TEST_ASSERT(
      tab2->root->split == CTUI_WM_TERM_LEAF && tab4->root->pane.id == b->id &&
          tab5->root->pane.id == term_pane->id && tab4->depth == 1 &&
          tab5->depth == 1 && tab4->groups[0].id == tab2->groups[0].id,
      "the panes in order, in the tab's group");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_active(&mux) == tab2 &&
                       tab2->focus == a->id && freed == 0,
                   "the tab stays active with its first pane; no data freed");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_unsplit(&mux, 2) == -1,
                   "one pane: nothing to unsplit");
  ctui_wm_term_mux_free(&mux);
  CTUI_TEST_ASSERT(freed == 5, "every pane's data freed once");
}

static void test_groups(void) {
  CTUI_WM_TERM_MUX mux;
  ctui_wm_term_mux_init(&mux, NULL);

  for (int i = 0; i < 4; i++) {
    ctui_wm_term_mux_new_tab(&mux, NULL);
  }

  ctui_wm_term_mux_focus_tab(&mux, 1);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_group_left(&mux) == -1,
                   "the first tab has no left neighbour to join");
  ctui_wm_term_mux_focus_tab(&mux, 2);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_group_left(&mux) == 0 &&
                       mux.tabs[0]->depth == 1 && mux.tabs[1]->depth == 1 &&
                       strcmp(mux.tabs[0]->groups[0].name, "Group 1") == 0,
                   "group left: tabs 1 and 2 in a new Group 1");
  int group_id = mux.tabs[0]->groups[0].id;

  ctui_wm_term_mux_new_tab(&mux, NULL);
  CTUI_TEST_ASSERT(strcmp(order(&mux), "1 2 5 3 4") == 0 &&
                       mux.tabs[2]->depth == 1 &&
                       mux.tabs[2]->groups[0].id == group_id,
                   "a new tab in a group goes right after, into the group");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_fold(&mux, group_id, -1) == 0 &&
                       mux.tabs[0]->groups[0].folded &&
                       mux.tabs[2]->groups[0].folded,
                   "folded: every member says so");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_rename_group(&mux, group_id, "work") == 0 &&
                       strcmp(mux.tabs[1]->groups[0].name, "work") == 0 &&
                       ctui_wm_term_mux_rename_group(&mux, group_id, "") == -1,
                   "renamed; an empty name refused");

  /* the summary the window list shows: the folded group's header, the
   * active tab in it, the rest hidden */
  CTUI_WM_MUX view;
  CTUI_BUF script_text = {0};

  ctui_wm_term_mux_view(&mux, &view);
  ctui_wm_mux_summary(&view, &script_text);
  ctui_wm_mux_free(&view);
  CTUI_TEST_ASSERT(script_text.s &&
                       strstr(script_text.s, "{\"group\":1,\"name\":\"work\","
                                             "\"depth\":0,\"folded\":true,"
                                             "\"count\":3}") &&
                       strstr(script_text.s, "{\"tab\":5,") &&
                       !strstr(script_text.s, "\"tab\":1,") &&
                       strstr(script_text.s, "{\"tab\":3,"),
                   "the summary over the view: the folded group, the active "
                   "tab, the ones outside");
  free(script_text.s);
  ctui_wm_term_mux_fold(&mux, group_id, 0);

  /* moves: a tab past its neighbour stays in its group; a group past a
   * tab */
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_tab(&mux, 5, -1) == 0 &&
                       strcmp(order(&mux), "1 5 2 3 4") == 0 &&
                       ctui_wm_term_mux_active(&mux)->id == 5,
                   "tab 5 one place left, still active");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_tab(&mux, 2, 1) == -1,
                   "the group's last tab can't leave it by moving");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_group(&mux, group_id, 1) == 0 &&
                       strcmp(order(&mux), "3 1 5 2 4") == 0,
                   "the group moved past tab 3");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_group(&mux, group_id, -1) == 0 &&
                       strcmp(order(&mux), "1 5 2 3 4") == 0 &&
                       ctui_wm_term_mux_move_group(&mux, group_id, -1) == -1,
                   "and back; it's first then");

  /* going to the group: its tab used last */
  ctui_wm_term_mux_focus_tab(&mux, 2);
  ctui_wm_term_mux_focus_tab(&mux, 4);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_goto_group(&mux, group_id) == 0 &&
                       ctui_wm_term_mux_active(&mux)->id == 2,
                   "going to the group lands on its tab used last");

  /* ungroup from the middle: past the group's end */
  ctui_wm_term_mux_focus_tab(&mux, 5);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_ungroup(&mux) == 0 &&
                       strcmp(order(&mux), "1 2 5 3 4") == 0 &&
                       ctui_wm_term_mux_active(&mux)->id == 5 &&
                       ctui_wm_term_mux_active(&mux)->depth == 0,
                   "ungrouped from the middle: it leaves past the group");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_dissolve(&mux, group_id) == 0 &&
                       mux.tabs[0]->depth == 0 && mux.tabs[1]->depth == 0 &&
                       ctui_wm_term_mux_dissolve(&mux, group_id) == -1,
                   "dissolved: nobody's in it, a second time fails");

  /* the summary of a split tab: its panes one level deeper */
  ctui_wm_term_mux_focus_tab(&mux, 3);
  CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_focused(&mux);
  ctui_wm_term_mux_set_title(pane, "vim");
  CTUI_WM_TERM_PANE *term_pane =
      ctui_wm_term_mux_split(&mux, pane->id, CTUI_WM_TERM_SIDE, 0.5);

  ctui_wm_term_mux_set_title(term_pane, "zsh");
  ctui_wm_term_mux_set_panes(ctui_wm_term_mux_active(&mux), NULL, 0, "edit");
  script_text = (CTUI_BUF){0};
  ctui_wm_term_mux_view(&mux, &view);
  ctui_wm_mux_summary(&view, &script_text);
  ctui_wm_mux_free(&view);
  char want[160];

  snprintf(want, sizeof want,
           "{\"tab\":3,\"title\":\"edit\",\"depth\":0,\"panes\":2,"
           "\"folded\":false,\"active\":true},{\"tab\":3,\"window\":%d,"
           "\"title\":\"vim\",\"depth\":1,\"active\":true}",
           pane->id);
  CTUI_TEST_ASSERT(script_text.s && strstr(script_text.s, want) &&
                       strstr(script_text.s, "\"zsh\""),
                   "a split tab's header and its panes in the summary");
  free(script_text.s);
  ctui_wm_term_mux_free(&mux);
}

static int spawned;
static int fake_spawn(void *ctx, CTUI_WM_TERM_PANE *pane) {
  (void)ctx;
  (void)pane;
  spawned++;

  return 0;
}

static char asked_buf[32];
static const char *asked;
static int fake_ask(void *ctx, const char *what) {
  (void)ctx;
  snprintf(asked_buf, sizeof asked_buf, "%s", what);
  asked = asked_buf;

  return 0;
}

/* line's verb run; its reply into a static buffer */
static int ctl(CTUI_WM_TERM_MUX *mux, const char *line, const char **reply) {
  static char out[1024];
  CTUI_WM_TERM_CTL term_ctl = {
      .spawn = fake_spawn, .ask = fake_ask, .area = AREA};
  CTUI_BUF buf = {0};
  int rc = ctui_wm_term_ctl(mux, line, &term_ctl, &buf);

  snprintf(out, sizeof out, "%s", buf.s ? buf.s : "");
  free(buf.s);
  *reply = out;

  return rc;
}

static void test_ctl(void) {
  CTUI_WM_TERM_MUX mux;
  const char *rest;

  ctui_wm_term_mux_init(&mux, NULL);
  ctui_wm_term_mux_new_tab(&mux, "/w");
  spawned = 0;
  CTUI_TEST_ASSERT(ctl(&mux, "ls\n", &rest) == CTUI_WM_TERM_CTL_OK &&
                       strncmp(rest, "[{\"tab\":1,", 10) == 0,
                   "ls: the window list's JSON");
  CTUI_TEST_ASSERT(ctl(&mux, "new-tab", &rest) == 0 &&
                       strcmp(rest, "ok") == 0 && mux.tab_count == 2 &&
                       spawned == 1 &&
                       strcmp(ctui_wm_term_mux_focused(&mux)->cwd, "/w") == 0,
                   "new-tab: a shell started, in the focused pane's "
                   "directory");
  CTUI_TEST_ASSERT(ctl(&mux, "layout quad", &rest) == 0 && spawned == 4 &&
                       ctl(&mux, "layout thirds", &rest) == 1 &&
                       strstr(rest, "no such layout"),
                   "layout quad: three shells; an unknown layout fails");
  CTUI_TEST_ASSERT(
      ctl(&mux, "pane 3", &rest) == 0 &&
          ctui_wm_term_mux_focused(&mux) ==
              ctui_wm_term_mux_nth(ctui_wm_term_mux_active(&mux), 3) &&
          ctl(&mux, "pane 9", &rest) == 0,
      "pane 3 focused; past the last does nothing");
  /* quad's order: top left, bottom left, top right, bottom right */
  ctl(&mux, "pane 2", &rest);
  CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_focused(&mux);

  CTUI_TEST_ASSERT(ctl(&mux, "move-pane top", &rest) == 0 &&
                       ctui_wm_term_mux_focused(&mux) == pane &&
                       ctui_wm_term_mux_nth(ctui_wm_term_mux_active(&mux), 1) ==
                           pane &&
                       ctl(&mux, "move-pane up", &rest) == 1,
                   "move-pane top (kitty's word): it swaps upward; then "
                   "nothing above");
  CTUI_TEST_ASSERT(ctl(&mux, "focus right", &rest) == 0 &&
                       ctui_wm_term_mux_focused(&mux) != pane,
                   "focus right moves the focus");
  CTUI_TEST_ASSERT(
      ctl(&mux, "rename  my build  ", &rest) == 0 &&
          strcmp(ctui_wm_term_mux_active(&mux)->panes_name, "my build") == 0,
      "rename: the rest of the line, trimmed, spaces kept");
  CTUI_TEST_ASSERT(ctl(&mux, "group", &rest) == 0 &&
                       ctl(&mux, "rename-group work", &rest) == 0 &&
                       strcmp(mux.tabs[0]->groups[0].name, "work") == 0 &&
                       ctl(&mux, "fold", &rest) == 0 &&
                       mux.tabs[0]->groups[0].folded,
                   "group, rename-group, fold");
  CTUI_TEST_ASSERT(ctl(&mux, "tab 1", &rest) == 0 &&
                       ctui_wm_term_mux_active(&mux) == mux.tabs[0] &&
                       ctl(&mux, "tab 7", &rest) == 0 &&
                       ctui_wm_term_mux_active(&mux) == mux.tabs[0],
                   "tab 1; tab 7 does nothing");
  CTUI_TEST_ASSERT(ctl(&mux, "move-tab right", &rest) == 0 &&
                       mux.tabs[1]->id == 1 &&
                       ctl(&mux, "move-tab right", &rest) == 1,
                   "move-tab right within the group; then its end");
  CTUI_TEST_ASSERT(ctl(&mux, "ungroup", &rest) == 0 &&
                       ctl(&mux, "ungroup", &rest) == 1,
                   "ungroup; then in no group");
  asked = NULL;
  CTUI_TEST_ASSERT(ctl(&mux, "arrange-menu", &rest) == 0 && asked &&
                       strcmp(asked, "arrange-menu") == 0 &&
                       ctl(&mux, "rename", &rest) == 0 &&
                       strcmp(asked, "rename") == 0,
                   "arrange-menu, rename without a name: the screen asks");
  ctui_wm_term_mux_focus_tab(&mux, 2);
  spawned = 0;
  CTUI_TEST_ASSERT(
      ctl(&mux, "arrange halves", &rest) == 0 && spawned == 0 &&
          strcmp(ctui_wm_term_mux_active(&mux)->panes_layout, "halves") == 0,
      "arrange halves: the four panes kept, none made");
  CTUI_TEST_ASSERT(ctl(&mux, "unsplit", &rest) == 0 && mux.tab_count == 5 &&
                       ctl(&mux, "close-pane", &rest) == 0 &&
                       mux.tab_count == 4,
                   "unsplit to five tabs; close-pane closes a one-pane tab");
  CTUI_TEST_ASSERT(ctl(&mux, "bogus", &rest) == CTUI_WM_TERM_CTL_UNKNOWN &&
                       strcmp(rest, "unknown: bogus") == 0 &&
                       ctl(&mux, "", &rest) == CTUI_WM_TERM_CTL_UNKNOWN &&
                       ctl(&mux, "tab", &rest) == CTUI_WM_TERM_CTL_UNKNOWN,
                   "an unknown verb, nothing, a verb without its number");
  ctui_wm_term_mux_free(&mux);
}

static char spawned_line[64];

static int fake_spawn_line(void *ctx, CTUI_WM_TERM_PANE *pane,
                           const char *line) {
  (void)ctx;
  (void)pane;
  snprintf(spawned_line, sizeof spawned_line, "%s", line);

  return 0;
}

static int blanks;

static int fake_spawn_blank(void *ctx, CTUI_WM_TERM_PANE *pane) {
  (void)ctx;
  (void)pane;
  blanks++;

  return 0;
}

static int redials;

static int fake_redial(void *ctx, CTUI_WM_TERM_PANE *pane, char *why,
                       size_t cap) {
  (void)ctx;
  if (strcmp(pane->cwd, "/busy") == 0) {
    snprintf(why, cap, "a program is running in the pane");
    return -1;
  }

  redials++;
  return 0;
}

/* launch DIR<TAB>LINE: the launcher's shift+Enter into a new tab */
static void test_ctl_launch(void) {
  CTUI_WM_TERM_MUX mux;
  CTUI_BUF buf = {0};

  ctui_wm_term_mux_init(&mux, NULL);
  ctui_wm_term_mux_new_tab(&mux, "/w");
  CTUI_WM_TERM_CTL term_ctl = {
      .spawn = fake_spawn, .spawn_line = fake_spawn_line, .area = AREA};
  spawned = 0;
  int rc = ctui_wm_term_ctl(&mux, "launch /srv/my dir\thtop -d 5\n", &term_ctl,
                            &buf);

  CTUI_TEST_ASSERT(
      rc == 0 && mux.tab_count == 2 &&
          strcmp(ctui_wm_term_mux_focused(&mux)->cwd, "/srv/my dir") == 0 &&
          strcmp(spawned_line, "htop -d 5") == 0 && spawned == 0,
      "launch: a tab in the folder (spaces kept), the line run");
  rc = ctui_wm_term_ctl(&mux, "launch /tmp", &term_ctl, &buf);
  CTUI_TEST_ASSERT(rc == 0 && mux.tab_count == 3 && spawned == 1 &&
                       strcmp(ctui_wm_term_mux_focused(&mux)->cwd, "/tmp") == 0,
                   "launch DIR alone: a shell there");
  term_ctl.spawn_line = NULL;
  rc = ctui_wm_term_ctl(&mux, "launch /tmp\tls", &term_ctl, &buf);
  CTUI_TEST_ASSERT(rc == CTUI_WM_TERM_CTL_FAILED && mux.tab_count == 3,
                   "no way to run a line: refused, no tab");
  /* the dial on (notes/dial.md): new-tab opens it, launch DIR a shell */
  term_ctl.spawn_blank = fake_spawn_blank;
  spawned = blanks = 0;
  rc = ctui_wm_term_ctl(&mux, "new-tab", &term_ctl, &buf);
  CTUI_TEST_ASSERT(rc == 0 && mux.tab_count == 4 && blanks == 1 && spawned == 0,
                   "new-tab: the blank tab's program");
  rc = ctui_wm_term_ctl(&mux, "launch /tmp", &term_ctl, &buf);
  CTUI_TEST_ASSERT(rc == 0 && blanks == 1 && spawned == 1,
                   "launch DIR: still a shell there, no dial");
  /* `dial` (super+d): the focused pane's, through the hook */
  int tabs = mux.tab_count;

  buf.len = 0;
  rc = ctui_wm_term_ctl(&mux, "dial", &term_ctl, &buf);
  CTUI_TEST_ASSERT(rc == CTUI_WM_TERM_CTL_FAILED && strstr(buf.s, "no dial"),
                   "dial without the hook: refused (%s)", buf.s);
  term_ctl.redial = fake_redial;
  redials = 0;
  rc = ctui_wm_term_ctl(&mux, "dial", &term_ctl, &buf);
  CTUI_TEST_ASSERT(rc == 0 && redials == 1 && mux.tab_count == tabs,
                   "dial: the focused pane's, no new tab");
  ctui_wm_term_ctl(&mux, "launch /busy", &term_ctl, &buf);
  buf.len = 0;
  rc = ctui_wm_term_ctl(&mux, "dial", &term_ctl, &buf);
  CTUI_TEST_ASSERT(rc == CTUI_WM_TERM_CTL_FAILED && redials == 1 &&
                       strstr(buf.s, "running"),
                   "a busy pane: refused, said why (%s)", buf.s);
  /* `workspace PANE<TAB>LAYOUT<TAB>DIR<TAB>LINE...` (ctui-dial's) */
  term_ctl.spawn_line = fake_spawn_line;
  int pane = ctui_wm_term_mux_focused(&mux)->id;
  int panes_before = 0;
  CTUI_WM_TERM_PANE *panes[8];

  panes_before =
      ctui_wm_term_mux_panes(ctui_wm_term_mux_active(&mux), panes, 8);
  spawned = 0;
  spawned_line[0] = '\0';
  char line[128];

  snprintf(line, sizeof line, "workspace %d\thalves\t/srv/x\tctui-top", pane);
  rc = ctui_wm_term_ctl(&mux, line, &term_ctl, &buf);
  CTUI_TEST_ASSERT(
      rc == 0 &&
          ctui_wm_term_mux_panes(ctui_wm_term_mux_active(&mux), panes, 8) ==
              panes_before + 1 &&
          strcmp(spawned_line, "ctui-top") == 0 &&
          ctui_wm_term_mux_focused(&mux)->id == pane,
      "workspace: split, the new pane runs its line, the pane "
      "focused again (%d %d %s %d %d)",
      rc, ctui_wm_term_mux_panes(ctui_wm_term_mux_active(&mux), panes, 8),
      spawned_line, ctui_wm_term_mux_focused(&mux)->id, pane);
  CTUI_TEST_ASSERT(strcmp(panes[1]->cwd, "/srv/x") == 0,
                   "... in its folder (%s)",
                   panes[1]->cwd ? panes[1]->cwd : "-");
  snprintf(line, sizeof line, "workspace %d\tquad\t\t\t/t\t", pane);
  spawned = 0;
  rc = ctui_wm_term_ctl(&mux, line, &term_ctl, &buf);
  CTUI_TEST_ASSERT(rc == 0 && spawned == 3,
                   "quad: three more, empty lines are shells (%d)", spawned);
  buf.len = 0;
  rc = ctui_wm_term_ctl(&mux, "workspace 999\thalves", &term_ctl, &buf);
  CTUI_TEST_ASSERT(rc == CTUI_WM_TERM_CTL_FAILED &&
                       strstr(buf.s, "no such pane"),
                   "an unknown pane refused");
  snprintf(line, sizeof line, "workspace %d\ttiles", pane);
  buf.len = 0;
  rc = ctui_wm_term_ctl(&mux, line, &term_ctl, &buf);
  CTUI_TEST_ASSERT(rc == CTUI_WM_TERM_CTL_FAILED &&
                       strstr(buf.s, "no such layout"),
                   "an unknown layout refused");
  free(buf.s);
  ctui_wm_term_mux_free(&mux);
}

/* the ids the window list's clicks name (the tabs' state, `ls`) */
static void test_ctl_ids(void) {
  CTUI_WM_TERM_MUX mux;
  const char *rest;

  ctui_wm_term_mux_init(&mux, NULL);
  ctui_wm_term_mux_new_tab(&mux, "/w");
  ctl(&mux, "layout halves", &rest);
  CTUI_WM_TERM_PANE *second = ctui_wm_term_mux_nth(mux.tabs[0], 2);
  ctl(&mux, "new-tab", &rest);
  int tab2 = mux.tabs[1]->id;
  ctui_wm_term_mux_focus_tab(&mux, mux.tabs[0]->id);
  char line[32];

  snprintf(line, sizeof line, "tab-id %d", tab2);
  CTUI_TEST_ASSERT(second && ctl(&mux, line, &rest) == 0 &&
                       ctui_wm_term_mux_active(&mux)->id == tab2,
                   "tab-id: that tab");
  snprintf(line, sizeof line, "pane-id %d", second ? second->id : 0);
  CTUI_TEST_ASSERT(ctl(&mux, line, &rest) == 0 &&
                       ctui_wm_term_mux_active(&mux) == mux.tabs[0] &&
                       ctui_wm_term_mux_focused(&mux) == second,
                   "pane-id: that pane, its tab with it");
  CTUI_TEST_ASSERT(ctl(&mux, "pane-id 99", &rest) == 1 &&
                       ctl(&mux, "tab-id 99", &rest) == 1 &&
                       ctl(&mux, "group-id 42", &rest) == 1 &&
                       ctl(&mux, "pane-id", &rest) == CTUI_WM_TERM_CTL_UNKNOWN,
                   "an unknown id fails; no id is no verb");
  /* a third tab, then tabs 1 and 2 grouped (group joins the tab on the
   * left) with tab 2 used last in it; then tab 3, outside */
  ctl(&mux, "new-tab", &rest);
  int tab3 = ctui_wm_term_mux_active(&mux)->id;

  snprintf(line, sizeof line, "tab-id %d", tab2);
  ctl(&mux, line, &rest);
  ctl(&mux, "group", &rest);
  int group = ctui_wm_term_mux_active(&mux)->depth
                  ? ctui_wm_term_mux_active(&mux)->groups[0].id
                  : 0;

  ctui_wm_term_mux_focus_tab(&mux, tab3);
  snprintf(line, sizeof line, "group-id %d", group);
  CTUI_TEST_ASSERT(group && ctui_wm_term_mux_tab(&mux, tab3)->depth == 0 &&
                       ctl(&mux, line, &rest) == 0 &&
                       ctui_wm_term_mux_active(&mux)->id == tab2,
                   "group-id: its tab used last");
  ctui_wm_term_mux_free(&mux);
}

/* a zone's keys: chords parsed as ctui does, matched as events come */
static void test_keys(void) {
  CTUI_WM_TERM_KEYS keys = {0};
  CTUI_TEST_ASSERT(
      ctui_wm_term_keys_add(&keys, "super+a arrange-menu") == 0 &&
          ctui_wm_term_keys_add(&keys, "super+ctrl+2 tab 2") == 0 &&
          ctui_wm_term_keys_add(&keys, "super+shift+g ungroup") == 0 &&
          ctui_wm_term_keys_add(&keys, "hyper+a x") == -1 && keys.count == 3,
      "chords added; an unknown modifier refused");
  CTUI_KEYPRESS_EVENT_DATA data = {
      .type = CTUI_KEY_CHAR, .ch = 'a', .mods = CTUI_MOD_SUPER};
  CTUI_KEYPRESS_EVENT_DATA two = {.type = CTUI_KEY_CHAR,
                                  .ch = '2',
                                  .mods = CTUI_MOD_SUPER | CTUI_MOD_CTRL,
                                  .base = '2'};
  CTUI_KEYPRESS_EVENT_DATA event_data = {
      .type = CTUI_KEY_CHAR, .ch = 'G', .mods = CTUI_MOD_SUPER};
  CTUI_KEYPRESS_EVENT_DATA plain = {.type = CTUI_KEY_CHAR, .ch = 'a'};
  const char *value = ctui_wm_term_keys_find(&keys, &two);

  CTUI_TEST_ASSERT(value && strcmp(value, "tab 2") == 0 &&
                       ctui_wm_term_keys_find(&keys, &event_data) &&
                       !ctui_wm_term_keys_find(&keys, &plain),
                   "events matched as a window gives them (super+shift+g "
                   "its capital), a plain a not");
  CTUI_TEST_ASSERT(
      ctui_wm_term_keys_add(&keys, "super+a  layout quad") == 0 &&
          strcmp(ctui_wm_term_keys_find(&keys, &data), "layout quad") == 0 &&
          ctui_wm_term_keys_add(&keys, "super+a") == 0 &&
          !ctui_wm_term_keys_find(&keys, &data) && keys.count == 2,
      "a chord again replaces it; alone, unbinds it");
  ctui_wm_term_keys_free(&keys);
}

int main(void) {
  test_keys();
  test_tabs();
  test_split_layout();
  test_directions();
  test_presets();
  test_unsplit();
  test_groups();
  test_ctl();
  test_ctl_ids();
  test_ctl_launch();

  return ctui_test_summary();
}
