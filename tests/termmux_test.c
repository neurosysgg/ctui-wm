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
static void free_data(void *d) {
  freed++;
  free(d);
}

static CTUI_WM_TERM_PANE *tagged(CTUI_WM_TERM_PANE *p) {
  p->data = malloc(1);
  return p;
}

/* the rectangle pane_id got in t laid out in area; w = -1 if none */
static CTUI_WM_TERM_RECT rect_of(const CTUI_WM_TERM_TAB *t,
                                 CTUI_WM_TERM_RECT area, int pane_id) {
  CTUI_WM_TERM_PLACE pl[32];
  int n = ctui_wm_term_mux_layout(t, area, pl, 32);
  for (int i = 0; i < n && i < 32; i++) {
    if (pl[i].pane && pl[i].pane->id == pane_id) {
      return pl[i].r;
    }
  }
  return (CTUI_WM_TERM_RECT){0, 0, -1, -1};
}

static int rect_is(CTUI_WM_TERM_RECT r, int x, int y, int w, int h) {
  if (r.x == x && r.y == y && r.w == w && r.h == h) {
    return 1;
  }
  printf("    got %d,%d %dx%d, want %d,%d %dx%d\n", r.x, r.y, r.w, r.h, x, y, w,
         h);
  return 0;
}

/* the tabs' ids in order, as "1 3 2" */
static const char *order(const CTUI_WM_TERM_MUX *m) {
  static char s[128];
  int o = 0;
  s[0] = '\0';
  for (int i = 0; i < m->tab_count && o < 120; i++) {
    o += snprintf(s + o, sizeof s - (size_t)o, "%s%d", i ? " " : "",
                  m->tabs[i]->id);
  }
  return s;
}

static const CTUI_WM_TERM_RECT AREA = {0, 0, 81, 25};

static void test_tabs(void) {
  CTUI_WM_TERM_MUX m;
  ctui_wm_term_mux_init(&m, free_data);
  freed = 0;
  CTUI_TEST_ASSERT(!ctui_wm_term_mux_active(&m) &&
                       !ctui_wm_term_mux_focused(&m),
                   "an empty mux has no tab and no pane");
  CTUI_WM_TERM_PANE *a = tagged(ctui_wm_term_mux_new_tab(&m, "/home"));
  CTUI_WM_TERM_PANE *b = tagged(ctui_wm_term_mux_new_tab(&m, NULL));
  CTUI_TEST_ASSERT(m.tab_count == 2 && a->id == 1 && b->id == 2 &&
                       ctui_wm_term_mux_focused(&m) == b &&
                       strcmp(a->cwd, "/home") == 0 && !b->cwd,
                   "two tabs: the new one active, its pane focused");
  ctui_wm_term_mux_set_title(a, "zsh");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_mux_tab_label(m.tabs[0]), "zsh") == 0 &&
                       strcmp(ctui_wm_term_mux_tab_label(m.tabs[1]), "") == 0,
                   "a single pane's tab is labelled by its title");
  ctui_wm_term_mux_rename_tab(m.tabs[0], "work");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_mux_tab_label(m.tabs[0]), "work") == 0,
                   "renamed, the name wins over the title");
  ctui_wm_term_mux_rename_tab(m.tabs[0], "");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_mux_tab_label(m.tabs[0]), "zsh") == 0,
                   "an empty name gives the title back");

  CTUI_TEST_ASSERT(ctui_wm_term_mux_focus_tab(&m, 1) == 0 &&
                       ctui_wm_term_mux_focused(&m) == a &&
                       ctui_wm_term_mux_focus_tab(&m, 9) == -1,
                   "focusing a tab focuses its pane; an unknown one fails");
  CTUI_WM_TERM_TAB *in;
  CTUI_TEST_ASSERT(ctui_wm_term_mux_pane(&m, 2, &in) == b && in == m.tabs[1] &&
                       !ctui_wm_term_mux_pane(&m, 7, &in) && !in,
                   "a pane is found with its tab");
  CTUI_WM_TERM_PANE *c = tagged(ctui_wm_term_mux_new_tab(&m, NULL));
  CTUI_TEST_ASSERT(strcmp(order(&m), "1 2 3") == 0,
                   "a tab outside any group goes at the end");
  (void)c;
  /* closing the active (last) tab: its left neighbour */
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close(&m, 3) == 0 && m.tab_count == 2 &&
                       ctui_wm_term_mux_active(&m)->id == 2 && freed == 1,
                   "a tab's last pane closed closes the tab, its data freed");
  ctui_wm_term_mux_focus_tab(&m, 1);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close_tab(&m, 1) == 0 &&
                       ctui_wm_term_mux_active(&m)->id == 2 && freed == 2,
                   "the first tab closed: the next is active");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close_tab(&m, 2) == 0 && m.active == -1 &&
                       freed == 3,
                   "the last tab closed: none active");
  ctui_wm_term_mux_free(&m);
}

static void test_split_layout(void) {
  CTUI_WM_TERM_MUX m;
  ctui_wm_term_mux_init(&m, free_data);
  freed = 0;
  CTUI_WM_TERM_PANE *a = tagged(ctui_wm_term_mux_new_tab(&m, "/src"));
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(&m);
  CTUI_TEST_ASSERT(rect_is(rect_of(t, AREA, a->id), 0, 0, 81, 25),
                   "one pane fills the area");
  CTUI_WM_TERM_PANE *b =
      tagged(ctui_wm_term_mux_split(&m, a->id, CTUI_WM_TERM_SIDE, 0.5));
  CTUI_TEST_ASSERT(b && strcmp(b->cwd, "/src") == 0 && t->focus == a->id,
                   "a split: the new pane in the same directory, the focus "
                   "kept");
  CTUI_TEST_ASSERT(rect_is(rect_of(t, AREA, a->id), 0, 0, 40, 25) &&
                       rect_is(rect_of(t, AREA, b->id), 41, 0, 40, 25),
                   "side by side: 40 | border | 40");
  CTUI_WM_TERM_PLACE pl[8];
  int n = ctui_wm_term_mux_layout(t, AREA, pl, 8);
  CTUI_TEST_ASSERT(n == 3 && !pl[1].pane && pl[1].split == CTUI_WM_TERM_SIDE &&
                       rect_is(pl[1].r, 40, 0, 1, 25),
                   "the border between them is a column");
  CTUI_WM_TERM_PANE *c =
      tagged(ctui_wm_term_mux_split(&m, b->id, CTUI_WM_TERM_STACK, 0.5));
  CTUI_TEST_ASSERT(rect_is(rect_of(t, AREA, b->id), 41, 0, 40, 12) &&
                       rect_is(rect_of(t, AREA, c->id), 41, 13, 40, 12),
                   "the right one stacked: 12 / border / 12");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_panes(t, NULL, 0) == 3 &&
                       ctui_wm_term_mux_nth(t, 1) == a &&
                       ctui_wm_term_mux_nth(t, 3) == c &&
                       !ctui_wm_term_mux_nth(t, 4),
                   "the panes in order: left, then top right, bottom right");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_mux_tab_label(t), "Split") == 0,
                   "a split tab without a preset is labelled Split");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_at(t, AREA, 10, 5) == a &&
                       ctui_wm_term_mux_at(t, AREA, 60, 20) == c &&
                       !ctui_wm_term_mux_at(t, AREA, 40, 5),
                   "a cell's pane; none on a border");
  CTUI_WM_TERM_PANE *d =
      tagged(ctui_wm_term_mux_split(&m, a->id, CTUI_WM_TERM_SIDE, 0.25));
  CTUI_TEST_ASSERT(rect_is(rect_of(t, AREA, a->id), 0, 0, 29, 25) &&
                       rect_is(rect_of(t, AREA, d->id), 30, 0, 10, 25),
                   "a quarter share: 29 | 10 of the left half's 40");

  /* a tiny area: no room for a border, the bigger share takes it */
  CTUI_WM_TERM_RECT tiny = {0, 0, 2, 25};
  CTUI_TEST_ASSERT(rect_is(rect_of(t, tiny, a->id), 0, 0, 2, 25) &&
                       rect_of(t, tiny, b->id).w == -1,
                   "2 columns: one pane shown, the other left out");

  /* closing: the sibling takes the parent's place, the focus moves to the
   * pane focused last */
  ctui_wm_term_mux_focus(&m, c->id);
  ctui_wm_term_mux_focus(&m, d->id);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close(&m, d->id) == 0 && freed == 1 &&
                       t->focus == c->id,
                   "the focused pane closed: the one focused before it");
  CTUI_TEST_ASSERT(rect_is(rect_of(t, AREA, a->id), 0, 0, 40, 25),
                   "its sibling has its space back");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close(&m, b->id) == 0 &&
                       rect_is(rect_of(t, AREA, c->id), 41, 0, 40, 25),
                   "the top right closed: the bottom right fills the column");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_close(&m, 99) == -1, "no such pane");
  ctui_wm_term_mux_free(&m);
  CTUI_TEST_ASSERT(freed == 4, "freeing the mux frees every pane's data");
}

static void test_directions(void) {
  CTUI_WM_TERM_MUX m;
  ctui_wm_term_mux_init(&m, free_data);
  /* quad: a | b over c | d */
  CTUI_WM_TERM_PANE *a = ctui_wm_term_mux_new_tab(&m, NULL), *made[3];
  CTUI_TEST_ASSERT(ctui_wm_term_mux_preset(&m, "quad", made) == 3,
                   "quad makes three panes");
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(&m);
  CTUI_WM_TERM_PANE *b = made[0], *c = made[1], *d = made[2];
  CTUI_TEST_ASSERT(rect_is(rect_of(t, AREA, a->id), 0, 0, 40, 12) &&
                       rect_is(rect_of(t, AREA, c->id), 0, 13, 40, 12) &&
                       rect_is(rect_of(t, AREA, b->id), 41, 0, 40, 12) &&
                       rect_is(rect_of(t, AREA, d->id), 41, 13, 40, 12),
                   "quad: four quarters");
  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_neighbour(&m, AREA, CTUI_WM_TERM_RIGHT) == b &&
          ctui_wm_term_mux_neighbour(&m, AREA, CTUI_WM_TERM_DOWN) == c &&
          !ctui_wm_term_mux_neighbour(&m, AREA, CTUI_WM_TERM_LEFT) &&
          !ctui_wm_term_mux_neighbour(&m, AREA, CTUI_WM_TERM_UP),
      "from the top left: right and down, nothing left or up");
  CTUI_TEST_ASSERT(
      ctui_wm_term_mux_focus_dir(&m, AREA, CTUI_WM_TERM_RIGHT) == 0 &&
          ctui_wm_term_mux_focus_dir(&m, AREA, CTUI_WM_TERM_DOWN) == 0 &&
          ctui_wm_term_mux_focused(&m) == d &&
          ctui_wm_term_mux_focus_dir(&m, AREA, CTUI_WM_TERM_DOWN) == -1,
      "right, then down: the bottom right; down again: the edge");

  /* a tall pane beside two: going left from either reaches it, going
   * right from it picks the one focused last */
  CTUI_WM_TERM_MUX m2;
  ctui_wm_term_mux_init(&m2, NULL);
  CTUI_WM_TERM_PANE *l = ctui_wm_term_mux_new_tab(&m2, NULL);
  CTUI_WM_TERM_PANE *r1 =
      ctui_wm_term_mux_split(&m2, l->id, CTUI_WM_TERM_SIDE, 0.5);
  CTUI_WM_TERM_PANE *r2 =
      ctui_wm_term_mux_split(&m2, r1->id, CTUI_WM_TERM_STACK, 0.5);
  ctui_wm_term_mux_focus(&m2, r2->id);
  ctui_wm_term_mux_focus(&m2, l->id);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_neighbour(&m2, AREA, CTUI_WM_TERM_RIGHT) ==
                       r2,
                   "an even overlap: the pane focused last");
  ctui_wm_term_mux_focus(&m2, r1->id);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_neighbour(&m2, AREA, CTUI_WM_TERM_LEFT) ==
                       l,
                   "left from the top right: the tall pane");

  /* moving a pane: it trades places, the focus with it (r1 was focused
   * after r2 now) */
  ctui_wm_term_mux_focus(&m2, l->id);
  CTUI_WM_TERM_TAB *t2 = ctui_wm_term_mux_active(&m2);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_pane(&m2, AREA, CTUI_WM_TERM_RIGHT) ==
                           0 &&
                       t2->focus == l->id &&
                       rect_is(rect_of(t2, AREA, l->id), 41, 0, 40, 12) &&
                       rect_is(rect_of(t2, AREA, r1->id), 0, 0, 40, 25),
                   "moved right: it swaps with the top right (focused last)");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_pane(&m2, AREA, CTUI_WM_TERM_DOWN) ==
                           0 &&
                       rect_is(rect_of(t2, AREA, l->id), 41, 13, 40, 12) &&
                       rect_is(rect_of(t2, AREA, r2->id), 41, 0, 40, 12),
                   "then down: siblings swap");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_pane(&m2, AREA, CTUI_WM_TERM_DOWN) ==
                       -1,
                   "nothing below: no move");

  /* growing: the border on that side moves */
  CTUI_TEST_ASSERT(ctui_wm_term_mux_grow(&m2, CTUI_WM_TERM_UP, 0.2) == 0 &&
                       rect_is(rect_of(t2, AREA, l->id), 41, 8, 40, 17),
                   "grown up by a fifth of the column");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_grow(&m2, CTUI_WM_TERM_LEFT, 0.1) == 0 &&
                       rect_is(rect_of(t2, AREA, l->id), 33, 8, 48, 17),
                   "grown left: the side split's border moves");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_grow(&m2, CTUI_WM_TERM_RIGHT, 0.1) == -1 &&
                       ctui_wm_term_mux_grow(&m2, CTUI_WM_TERM_DOWN, 0.1) == -1,
                   "no border on the right or below: nothing to move");
  ctui_wm_term_mux_grow(&m2, CTUI_WM_TERM_LEFT, 5);
  CTUI_TEST_ASSERT(rect_of(t2, AREA, r2->id).w >= 1,
                   "growing stops short of squeezing a pane out");
  ctui_wm_term_mux_free(&m2);
  ctui_wm_term_mux_free(&m);
}

static void test_presets(void) {
  CTUI_WM_TERM_MUX m;
  ctui_wm_term_mux_init(&m, NULL);
  CTUI_WM_TERM_PANE *a = ctui_wm_term_mux_new_tab(&m, NULL), *made[8];
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(&m);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_preset(&m, "55/27.5", made) == 1 &&
                       rect_is(rect_of(t, AREA, a->id), 0, 0, 53, 25) &&
                       rect_is(rect_of(t, AREA, made[0]->id), 54, 0, 27, 25),
                   "55/27.5: two thirds | a third");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_preset(&m, "thirds", made) == -1,
                   "an unknown preset");

  /* arrange: the focused pane first; three panes as halves stack the two
   * others in the right half, evenly */
  CTUI_WM_TERM_PANE *b = made[0];
  CTUI_WM_TERM_PANE *c =
      ctui_wm_term_mux_split(&m, b->id, CTUI_WM_TERM_SIDE, 0.5);
  ctui_wm_term_mux_focus(&m, c->id);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_arrange(&m, "halves", made, 8) == 0 &&
                       strcmp(t->panes_layout, "halves") == 0 &&
                       strcmp(ctui_wm_term_mux_tab_label(t), "Halves") == 0,
                   "three panes as halves: none made, the header says so");
  CTUI_TEST_ASSERT(rect_is(rect_of(t, AREA, c->id), 0, 0, 40, 25) &&
                       rect_is(rect_of(t, AREA, a->id), 41, 0, 40, 12) &&
                       rect_is(rect_of(t, AREA, b->id), 41, 13, 40, 12),
                   "the focused pane left, the others on the right in order");

  /* five as stack: the anchor on top, four sharing the bottom evenly */
  CTUI_WM_TERM_PANE *d =
      ctui_wm_term_mux_split(&m, b->id, CTUI_WM_TERM_SIDE, 0.5);
  CTUI_WM_TERM_PANE *e =
      ctui_wm_term_mux_split(&m, d->id, CTUI_WM_TERM_SIDE, 0.5);
  CTUI_WM_TERM_RECT tall = {0, 0, 80, 101};
  CTUI_TEST_ASSERT(ctui_wm_term_mux_arrange(&m, "stack", made, 8) == 0 &&
                       rect_is(rect_of(t, tall, c->id), 0, 0, 80, 50),
                   "five as stack: the anchor has the top half");
  int h[4];
  CTUI_WM_TERM_PANE *rest[4] = {a, b, d, e};
  for (int i = 0; i < 4; i++) {
    h[i] = rect_of(t, tall, rest[i]->id).h;
  }
  CTUI_TEST_ASSERT(h[0] >= 11 && h[0] <= 12 && h[1] >= 11 && h[1] <= 12 &&
                       h[2] >= 11 && h[2] <= 12 && h[3] >= 11 && h[3] <= 12 &&
                       rect_of(t, tall, a->id).y < rect_of(t, tall, e->id).y,
                   "the four others share the bottom evenly, in order");

  /* one pane as quad: three new ones */
  CTUI_WM_TERM_MUX m1;
  ctui_wm_term_mux_init(&m1, NULL);
  CTUI_WM_TERM_PANE *only = ctui_wm_term_mux_new_tab(&m1, "/w");
  CTUI_WM_TERM_TAB *t1 = ctui_wm_term_mux_active(&m1);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_arrange(&m1, "quad", made, 8) == 3 &&
                       strcmp(made[0]->cwd, "/w") == 0 &&
                       rect_is(rect_of(t1, AREA, only->id), 0, 0, 40, 12) &&
                       rect_is(rect_of(t1, AREA, made[2]->id), 41, 13, 40, 12),
                   "one pane as quad: three new panes in its directory");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_arrange(&m1, "nope", made, 8) == -1 &&
                       ctui_wm_term_mux_panes(t1, NULL, 0) == 4,
                   "an unknown preset changes nothing");
  ctui_wm_term_mux_arrange(&m1, "55/27.5", made, 8);
  CTUI_TEST_ASSERT(rect_is(rect_of(t1, AREA, only->id), 0, 0, 53, 25),
                   "re-arranged as 55/27.5: the anchor keeps two thirds");
  ctui_wm_term_mux_free(&m1);
  ctui_wm_term_mux_free(&m);
}

static void test_unsplit(void) {
  CTUI_WM_TERM_MUX m;
  ctui_wm_term_mux_init(&m, free_data);
  freed = 0;
  tagged(ctui_wm_term_mux_new_tab(&m, NULL));
  CTUI_WM_TERM_PANE *a = tagged(ctui_wm_term_mux_new_tab(&m, NULL));
  CTUI_WM_TERM_PANE *b =
      tagged(ctui_wm_term_mux_split(&m, a->id, CTUI_WM_TERM_SIDE, 0.5));
  CTUI_WM_TERM_PANE *c =
      tagged(ctui_wm_term_mux_split(&m, b->id, CTUI_WM_TERM_STACK, 0.5));
  tagged(ctui_wm_term_mux_new_tab(&m, NULL));
  ctui_wm_term_mux_focus(&m, c->id);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_group_left(&m) == 0,
                   "tab 2 grouped with tab 1");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_unsplit(&m, 2) == 0 && m.tab_count == 5 &&
                       strcmp(order(&m), "1 2 4 5 3") == 0,
                   "unsplit: a tab for each later pane, right after it");
  CTUI_WM_TERM_TAB *t2 = ctui_wm_term_mux_tab(&m, 2);
  CTUI_WM_TERM_TAB *t4 = ctui_wm_term_mux_tab(&m, 4);
  CTUI_WM_TERM_TAB *t5 = ctui_wm_term_mux_tab(&m, 5);
  CTUI_TEST_ASSERT(t2->root->split == CTUI_WM_TERM_LEAF &&
                       t4->root->pane.id == b->id &&
                       t5->root->pane.id == c->id && t4->depth == 1 &&
                       t5->depth == 1 && t4->groups[0].id == t2->groups[0].id,
                   "the panes in order, in the tab's group");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_active(&m) == t2 && t2->focus == a->id &&
                       freed == 0,
                   "the tab stays active with its first pane; no data freed");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_unsplit(&m, 2) == -1,
                   "one pane: nothing to unsplit");
  ctui_wm_term_mux_free(&m);
  CTUI_TEST_ASSERT(freed == 5, "every pane's data freed once");
}

static void test_groups(void) {
  CTUI_WM_TERM_MUX m;
  ctui_wm_term_mux_init(&m, NULL);
  for (int i = 0; i < 4; i++) {
    ctui_wm_term_mux_new_tab(&m, NULL);
  }
  ctui_wm_term_mux_focus_tab(&m, 1);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_group_left(&m) == -1,
                   "the first tab has no left neighbour to join");
  ctui_wm_term_mux_focus_tab(&m, 2);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_group_left(&m) == 0 &&
                       m.tabs[0]->depth == 1 && m.tabs[1]->depth == 1 &&
                       strcmp(m.tabs[0]->groups[0].name, "Group 1") == 0,
                   "group left: tabs 1 and 2 in a new Group 1");
  int g = m.tabs[0]->groups[0].id;
  ctui_wm_term_mux_new_tab(&m, NULL);
  CTUI_TEST_ASSERT(strcmp(order(&m), "1 2 5 3 4") == 0 &&
                       m.tabs[2]->depth == 1 && m.tabs[2]->groups[0].id == g,
                   "a new tab in a group goes right after, into the group");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_fold(&m, g, -1) == 0 &&
                       m.tabs[0]->groups[0].folded &&
                       m.tabs[2]->groups[0].folded,
                   "folded: every member says so");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_rename_group(&m, g, "work") == 0 &&
                       strcmp(m.tabs[1]->groups[0].name, "work") == 0 &&
                       ctui_wm_term_mux_rename_group(&m, g, "") == -1,
                   "renamed; an empty name refused");

  /* the summary the window list shows: the folded group's header, the
   * active tab in it, the rest hidden */
  CTUI_WM_MUX v;
  CTUI_BUF js = {0};
  ctui_wm_term_mux_view(&m, &v);
  ctui_wm_mux_summary(&v, &js);
  ctui_wm_mux_free(&v);
  CTUI_TEST_ASSERT(js.s &&
                       strstr(js.s, "{\"group\":1,\"name\":\"work\","
                                    "\"depth\":0,\"folded\":true,"
                                    "\"count\":3}") &&
                       strstr(js.s, "{\"tab\":5,") &&
                       !strstr(js.s, "\"tab\":1,") &&
                       strstr(js.s, "{\"tab\":3,"),
                   "the summary over the view: the folded group, the active "
                   "tab, the ones outside");
  free(js.s);
  ctui_wm_term_mux_fold(&m, g, 0);

  /* moves: a tab past its neighbour stays in its group; a group past a
   * tab */
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_tab(&m, 5, -1) == 0 &&
                       strcmp(order(&m), "1 5 2 3 4") == 0 &&
                       ctui_wm_term_mux_active(&m)->id == 5,
                   "tab 5 one place left, still active");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_tab(&m, 2, 1) == -1,
                   "the group's last tab can't leave it by moving");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_group(&m, g, 1) == 0 &&
                       strcmp(order(&m), "3 1 5 2 4") == 0,
                   "the group moved past tab 3");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_move_group(&m, g, -1) == 0 &&
                       strcmp(order(&m), "1 5 2 3 4") == 0 &&
                       ctui_wm_term_mux_move_group(&m, g, -1) == -1,
                   "and back; it's first then");

  /* going to the group: its tab used last */
  ctui_wm_term_mux_focus_tab(&m, 2);
  ctui_wm_term_mux_focus_tab(&m, 4);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_goto_group(&m, g) == 0 &&
                       ctui_wm_term_mux_active(&m)->id == 2,
                   "going to the group lands on its tab used last");

  /* ungroup from the middle: past the group's end */
  ctui_wm_term_mux_focus_tab(&m, 5);
  CTUI_TEST_ASSERT(ctui_wm_term_mux_ungroup(&m) == 0 &&
                       strcmp(order(&m), "1 2 5 3 4") == 0 &&
                       ctui_wm_term_mux_active(&m)->id == 5 &&
                       ctui_wm_term_mux_active(&m)->depth == 0,
                   "ungrouped from the middle: it leaves past the group");
  CTUI_TEST_ASSERT(ctui_wm_term_mux_dissolve(&m, g) == 0 &&
                       m.tabs[0]->depth == 0 && m.tabs[1]->depth == 0 &&
                       ctui_wm_term_mux_dissolve(&m, g) == -1,
                   "dissolved: nobody's in it, a second time fails");

  /* the summary of a split tab: its panes one level deeper */
  ctui_wm_term_mux_focus_tab(&m, 3);
  CTUI_WM_TERM_PANE *f = ctui_wm_term_mux_focused(&m);
  ctui_wm_term_mux_set_title(f, "vim");
  CTUI_WM_TERM_PANE *s =
      ctui_wm_term_mux_split(&m, f->id, CTUI_WM_TERM_SIDE, 0.5);
  ctui_wm_term_mux_set_title(s, "zsh");
  ctui_wm_term_mux_set_panes(ctui_wm_term_mux_active(&m), NULL, 0, "edit");
  js = (CTUI_BUF){0};
  ctui_wm_term_mux_view(&m, &v);
  ctui_wm_mux_summary(&v, &js);
  ctui_wm_mux_free(&v);
  char want[160];
  snprintf(want, sizeof want,
           "{\"tab\":3,\"title\":\"edit\",\"depth\":0,\"panes\":2,"
           "\"folded\":false,\"active\":true},{\"tab\":3,\"window\":%d,"
           "\"title\":\"vim\",\"depth\":1,\"active\":true}",
           f->id);
  CTUI_TEST_ASSERT(js.s && strstr(js.s, want) && strstr(js.s, "\"zsh\""),
                   "a split tab's header and its panes in the summary");
  free(js.s);
  ctui_wm_term_mux_free(&m);
}

static int spawned;
static int fake_spawn(void *ctx, CTUI_WM_TERM_PANE *p) {
  (void)ctx;
  (void)p;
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
static int ctl(CTUI_WM_TERM_MUX *m, const char *line, const char **reply) {
  static char out[1024];
  CTUI_WM_TERM_CTL c = {.spawn = fake_spawn, .ask = fake_ask, .area = AREA};
  CTUI_BUF b = {0};
  int rc = ctui_wm_term_ctl(m, line, &c, &b);
  snprintf(out, sizeof out, "%s", b.s ? b.s : "");
  free(b.s);
  *reply = out;
  return rc;
}

static void test_ctl(void) {
  CTUI_WM_TERM_MUX m;
  const char *r;
  ctui_wm_term_mux_init(&m, NULL);
  ctui_wm_term_mux_new_tab(&m, "/w");
  spawned = 0;
  CTUI_TEST_ASSERT(ctl(&m, "ls\n", &r) == CTUI_WM_TERM_CTL_OK &&
                       strncmp(r, "[{\"tab\":1,", 10) == 0,
                   "ls: the window list's JSON");
  CTUI_TEST_ASSERT(ctl(&m, "new-tab", &r) == 0 && strcmp(r, "ok") == 0 &&
                       m.tab_count == 2 && spawned == 1 &&
                       strcmp(ctui_wm_term_mux_focused(&m)->cwd, "/w") == 0,
                   "new-tab: a shell started, in the focused pane's "
                   "directory");
  CTUI_TEST_ASSERT(ctl(&m, "layout quad", &r) == 0 && spawned == 4 &&
                       ctl(&m, "layout thirds", &r) == 1 &&
                       strstr(r, "no such layout"),
                   "layout quad: three shells; an unknown layout fails");
  CTUI_TEST_ASSERT(
      ctl(&m, "pane 3", &r) == 0 &&
          ctui_wm_term_mux_focused(&m) ==
              ctui_wm_term_mux_nth(ctui_wm_term_mux_active(&m), 3) &&
          ctl(&m, "pane 9", &r) == 0,
      "pane 3 focused; past the last does nothing");
  /* quad's order: top left, bottom left, top right, bottom right */
  ctl(&m, "pane 2", &r);
  CTUI_WM_TERM_PANE *f = ctui_wm_term_mux_focused(&m);
  CTUI_TEST_ASSERT(
      ctl(&m, "move-pane top", &r) == 0 && ctui_wm_term_mux_focused(&m) == f &&
          ctui_wm_term_mux_nth(ctui_wm_term_mux_active(&m), 1) == f &&
          ctl(&m, "move-pane up", &r) == 1,
      "move-pane top (kitty's word): it swaps upward; then "
      "nothing above");
  CTUI_TEST_ASSERT(ctl(&m, "focus right", &r) == 0 &&
                       ctui_wm_term_mux_focused(&m) != f,
                   "focus right moves the focus");
  CTUI_TEST_ASSERT(
      ctl(&m, "rename  my build  ", &r) == 0 &&
          strcmp(ctui_wm_term_mux_active(&m)->panes_name, "my build") == 0,
      "rename: the rest of the line, trimmed, spaces kept");
  CTUI_TEST_ASSERT(ctl(&m, "group", &r) == 0 &&
                       ctl(&m, "rename-group work", &r) == 0 &&
                       strcmp(m.tabs[0]->groups[0].name, "work") == 0 &&
                       ctl(&m, "fold", &r) == 0 && m.tabs[0]->groups[0].folded,
                   "group, rename-group, fold");
  CTUI_TEST_ASSERT(
      ctl(&m, "tab 1", &r) == 0 && ctui_wm_term_mux_active(&m) == m.tabs[0] &&
          ctl(&m, "tab 7", &r) == 0 && ctui_wm_term_mux_active(&m) == m.tabs[0],
      "tab 1; tab 7 does nothing");
  CTUI_TEST_ASSERT(ctl(&m, "move-tab right", &r) == 0 && m.tabs[1]->id == 1 &&
                       ctl(&m, "move-tab right", &r) == 1,
                   "move-tab right within the group; then its end");
  CTUI_TEST_ASSERT(ctl(&m, "ungroup", &r) == 0 && ctl(&m, "ungroup", &r) == 1,
                   "ungroup; then in no group");
  asked = NULL;
  CTUI_TEST_ASSERT(ctl(&m, "arrange-menu", &r) == 0 && asked &&
                       strcmp(asked, "arrange-menu") == 0 &&
                       ctl(&m, "rename", &r) == 0 &&
                       strcmp(asked, "rename") == 0,
                   "arrange-menu, rename without a name: the screen asks");
  ctui_wm_term_mux_focus_tab(&m, 2);
  spawned = 0;
  CTUI_TEST_ASSERT(
      ctl(&m, "arrange halves", &r) == 0 && spawned == 0 &&
          strcmp(ctui_wm_term_mux_active(&m)->panes_layout, "halves") == 0,
      "arrange halves: the four panes kept, none made");
  CTUI_TEST_ASSERT(ctl(&m, "unsplit", &r) == 0 && m.tab_count == 5 &&
                       ctl(&m, "close-pane", &r) == 0 && m.tab_count == 4,
                   "unsplit to five tabs; close-pane closes a one-pane tab");
  CTUI_TEST_ASSERT(ctl(&m, "bogus", &r) == CTUI_WM_TERM_CTL_UNKNOWN &&
                       strcmp(r, "unknown: bogus") == 0 &&
                       ctl(&m, "", &r) == CTUI_WM_TERM_CTL_UNKNOWN &&
                       ctl(&m, "tab", &r) == CTUI_WM_TERM_CTL_UNKNOWN,
                   "an unknown verb, nothing, a verb without its number");
  ctui_wm_term_mux_free(&m);
}

static char spawned_line[64];

static int fake_spawn_line(void *ctx, CTUI_WM_TERM_PANE *p, const char *line) {
  (void)ctx;
  (void)p;
  snprintf(spawned_line, sizeof spawned_line, "%s", line);
  return 0;
}

static int blanks;

static int fake_spawn_blank(void *ctx, CTUI_WM_TERM_PANE *p) {
  (void)ctx;
  (void)p;
  blanks++;
  return 0;
}

static int redials;

static int fake_redial(void *ctx, CTUI_WM_TERM_PANE *p, char *why, size_t cap) {
  (void)ctx;
  if (strcmp(p->cwd, "/busy") == 0) {
    snprintf(why, cap, "a program is running in the pane");
    return -1;
  }
  redials++;
  return 0;
}

/* launch DIR<TAB>LINE: the launcher's shift+Enter into a new tab */
static void test_ctl_launch(void) {
  CTUI_WM_TERM_MUX m;
  CTUI_BUF b = {0};
  ctui_wm_term_mux_init(&m, NULL);
  ctui_wm_term_mux_new_tab(&m, "/w");
  CTUI_WM_TERM_CTL c = {
      .spawn = fake_spawn, .spawn_line = fake_spawn_line, .area = AREA};
  spawned = 0;
  int rc = ctui_wm_term_ctl(&m, "launch /srv/my dir\thtop -d 5\n", &c, &b);
  CTUI_TEST_ASSERT(
      rc == 0 && m.tab_count == 2 &&
          strcmp(ctui_wm_term_mux_focused(&m)->cwd, "/srv/my dir") == 0 &&
          strcmp(spawned_line, "htop -d 5") == 0 && spawned == 0,
      "launch: a tab in the folder (spaces kept), the line run");
  rc = ctui_wm_term_ctl(&m, "launch /tmp", &c, &b);
  CTUI_TEST_ASSERT(rc == 0 && m.tab_count == 3 && spawned == 1 &&
                       strcmp(ctui_wm_term_mux_focused(&m)->cwd, "/tmp") == 0,
                   "launch DIR alone: a shell there");
  c.spawn_line = NULL;
  rc = ctui_wm_term_ctl(&m, "launch /tmp\tls", &c, &b);
  CTUI_TEST_ASSERT(rc == CTUI_WM_TERM_CTL_FAILED && m.tab_count == 3,
                   "no way to run a line: refused, no tab");
  /* the dial on (notes/dial.md): new-tab opens it, launch DIR a shell */
  c.spawn_blank = fake_spawn_blank;
  spawned = blanks = 0;
  rc = ctui_wm_term_ctl(&m, "new-tab", &c, &b);
  CTUI_TEST_ASSERT(rc == 0 && m.tab_count == 4 && blanks == 1 && spawned == 0,
                   "new-tab: the blank tab's program");
  rc = ctui_wm_term_ctl(&m, "launch /tmp", &c, &b);
  CTUI_TEST_ASSERT(rc == 0 && blanks == 1 && spawned == 1,
                   "launch DIR: still a shell there, no dial");
  /* `dial` (super+d): the focused pane's, through the hook */
  int tabs = m.tab_count;
  b.len = 0;
  rc = ctui_wm_term_ctl(&m, "dial", &c, &b);
  CTUI_TEST_ASSERT(rc == CTUI_WM_TERM_CTL_FAILED && strstr(b.s, "no dial"),
                   "dial without the hook: refused (%s)", b.s);
  c.redial = fake_redial;
  redials = 0;
  rc = ctui_wm_term_ctl(&m, "dial", &c, &b);
  CTUI_TEST_ASSERT(rc == 0 && redials == 1 && m.tab_count == tabs,
                   "dial: the focused pane's, no new tab");
  ctui_wm_term_ctl(&m, "launch /busy", &c, &b);
  b.len = 0;
  rc = ctui_wm_term_ctl(&m, "dial", &c, &b);
  CTUI_TEST_ASSERT(rc == CTUI_WM_TERM_CTL_FAILED && redials == 1 &&
                       strstr(b.s, "running"),
                   "a busy pane: refused, said why (%s)", b.s);
  /* `workspace PANE<TAB>LAYOUT<TAB>DIR<TAB>LINE...` (ctui-dial's) */
  c.spawn_line = fake_spawn_line;
  int pane = ctui_wm_term_mux_focused(&m)->id;
  int panes_before = 0;
  CTUI_WM_TERM_PANE *ps[8];
  panes_before = ctui_wm_term_mux_panes(ctui_wm_term_mux_active(&m), ps, 8);
  spawned = 0;
  spawned_line[0] = '\0';
  char line[128];
  snprintf(line, sizeof line, "workspace %d\thalves\t/srv/x\tctui-top", pane);
  rc = ctui_wm_term_ctl(&m, line, &c, &b);
  CTUI_TEST_ASSERT(rc == 0 &&
                       ctui_wm_term_mux_panes(ctui_wm_term_mux_active(&m), ps,
                                              8) == panes_before + 1 &&
                       strcmp(spawned_line, "ctui-top") == 0 &&
                       ctui_wm_term_mux_focused(&m)->id == pane,
                   "workspace: split, the new pane runs its line, the pane "
                   "focused again (%d %d %s %d %d)",
                   rc,
                   ctui_wm_term_mux_panes(ctui_wm_term_mux_active(&m), ps, 8),
                   spawned_line, ctui_wm_term_mux_focused(&m)->id, pane);
  CTUI_TEST_ASSERT(strcmp(ps[1]->cwd, "/srv/x") == 0, "... in its folder (%s)",
                   ps[1]->cwd ? ps[1]->cwd : "-");
  snprintf(line, sizeof line, "workspace %d\tquad\t\t\t/t\t", pane);
  spawned = 0;
  rc = ctui_wm_term_ctl(&m, line, &c, &b);
  CTUI_TEST_ASSERT(rc == 0 && spawned == 3,
                   "quad: three more, empty lines are shells (%d)", spawned);
  b.len = 0;
  rc = ctui_wm_term_ctl(&m, "workspace 999\thalves", &c, &b);
  CTUI_TEST_ASSERT(rc == CTUI_WM_TERM_CTL_FAILED && strstr(b.s, "no such pane"),
                   "an unknown pane refused");
  snprintf(line, sizeof line, "workspace %d\ttiles", pane);
  b.len = 0;
  rc = ctui_wm_term_ctl(&m, line, &c, &b);
  CTUI_TEST_ASSERT(rc == CTUI_WM_TERM_CTL_FAILED &&
                       strstr(b.s, "no such layout"),
                   "an unknown layout refused");
  free(b.s);
  ctui_wm_term_mux_free(&m);
}

/* the ids the window list's clicks name (the tabs' state, `ls`) */
static void test_ctl_ids(void) {
  CTUI_WM_TERM_MUX m;
  const char *r;
  ctui_wm_term_mux_init(&m, NULL);
  ctui_wm_term_mux_new_tab(&m, "/w");
  ctl(&m, "layout halves", &r);
  CTUI_WM_TERM_PANE *second = ctui_wm_term_mux_nth(m.tabs[0], 2);
  ctl(&m, "new-tab", &r);
  int tab2 = m.tabs[1]->id;
  ctui_wm_term_mux_focus_tab(&m, m.tabs[0]->id);
  char line[32];
  snprintf(line, sizeof line, "tab-id %d", tab2);
  CTUI_TEST_ASSERT(second && ctl(&m, line, &r) == 0 &&
                       ctui_wm_term_mux_active(&m)->id == tab2,
                   "tab-id: that tab");
  snprintf(line, sizeof line, "pane-id %d", second ? second->id : 0);
  CTUI_TEST_ASSERT(ctl(&m, line, &r) == 0 &&
                       ctui_wm_term_mux_active(&m) == m.tabs[0] &&
                       ctui_wm_term_mux_focused(&m) == second,
                   "pane-id: that pane, its tab with it");
  CTUI_TEST_ASSERT(ctl(&m, "pane-id 99", &r) == 1 &&
                       ctl(&m, "tab-id 99", &r) == 1 &&
                       ctl(&m, "group-id 42", &r) == 1 &&
                       ctl(&m, "pane-id", &r) == CTUI_WM_TERM_CTL_UNKNOWN,
                   "an unknown id fails; no id is no verb");
  /* a third tab, then tabs 1 and 2 grouped (group joins the tab on the
   * left) with tab 2 used last in it; then tab 3, outside */
  ctl(&m, "new-tab", &r);
  int tab3 = ctui_wm_term_mux_active(&m)->id;
  snprintf(line, sizeof line, "tab-id %d", tab2);
  ctl(&m, line, &r);
  ctl(&m, "group", &r);
  int group = ctui_wm_term_mux_active(&m)->depth
                  ? ctui_wm_term_mux_active(&m)->groups[0].id
                  : 0;
  ctui_wm_term_mux_focus_tab(&m, tab3);
  snprintf(line, sizeof line, "group-id %d", group);
  CTUI_TEST_ASSERT(group && ctui_wm_term_mux_tab(&m, tab3)->depth == 0 &&
                       ctl(&m, line, &r) == 0 &&
                       ctui_wm_term_mux_active(&m)->id == tab2,
                   "group-id: its tab used last");
  ctui_wm_term_mux_free(&m);
}

/* a zone's keys: chords parsed as ctui does, matched as events come */
static void test_keys(void) {
  CTUI_WM_TERM_KEYS ks = {0};
  CTUI_TEST_ASSERT(
      ctui_wm_term_keys_add(&ks, "super+a arrange-menu") == 0 &&
          ctui_wm_term_keys_add(&ks, "super+ctrl+2 tab 2") == 0 &&
          ctui_wm_term_keys_add(&ks, "super+shift+g ungroup") == 0 &&
          ctui_wm_term_keys_add(&ks, "hyper+a x") == -1 && ks.count == 3,
      "chords added; an unknown modifier refused");
  CTUI_KEYPRESS_EVENT_DATA a = {.type = CTUI_KEY_CHAR,
                                .ch = 'a',
                                .mods = CTUI_MOD_SUPER},
                           two = {.type = CTUI_KEY_CHAR,
                                  .ch = '2',
                                  .mods = CTUI_MOD_SUPER | CTUI_MOD_CTRL,
                                  .base = '2'},
                           g = {.type = CTUI_KEY_CHAR,
                                .ch = 'G',
                                .mods = CTUI_MOD_SUPER},
                           plain = {.type = CTUI_KEY_CHAR, .ch = 'a'};
  const char *v = ctui_wm_term_keys_find(&ks, &two);
  CTUI_TEST_ASSERT(v && strcmp(v, "tab 2") == 0 &&
                       ctui_wm_term_keys_find(&ks, &g) &&
                       !ctui_wm_term_keys_find(&ks, &plain),
                   "events matched as a window gives them (super+shift+g "
                   "its capital), a plain a not");
  CTUI_TEST_ASSERT(ctui_wm_term_keys_add(&ks, "super+a  layout quad") == 0 &&
                       strcmp(ctui_wm_term_keys_find(&ks, &a), "layout quad") ==
                           0 &&
                       ctui_wm_term_keys_add(&ks, "super+a") == 0 &&
                       !ctui_wm_term_keys_find(&ks, &a) && ks.count == 2,
                   "a chord again replaces it; alone, unbinds it");
  ctui_wm_term_keys_free(&ks);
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
