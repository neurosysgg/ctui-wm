/* ctui-term's multiplexer: the state of its tabs and panes (termmux.h) */
/* strdup is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "termmux.h"

#include <stdlib.h>
#include <string.h>

static char *dup_or_null(const char *text) {
  return text ? strdup(text) : NULL;
}

static CTUI_WM_MUX_GROUP *groups_dup(const CTUI_WM_MUX_GROUP *group,
                                     int depth) {
  CTUI_WM_MUX_GROUP *out = calloc((size_t)(depth ? depth : 1), sizeof *out);
  for (int level = 0; level < depth; level++) {
    out[level] = (CTUI_WM_MUX_GROUP){.id = group[level].id,
                                     .folded = group[level].folded,
                                     .name = dup_or_null(group[level].name)};
  }

  return out;
}

void ctui_wm_term_mux_init(CTUI_WM_TERM_MUX *mux, void (*free_data)(void *)) {
  memset(mux, 0, sizeof *mux);
  mux->active = -1;
  mux->free_data = free_data;
}

static void pane_free(CTUI_WM_TERM_MUX *mux, CTUI_WM_TERM_NODE *leaf) {
  if (mux->free_data && leaf->pane.data) {
    mux->free_data(leaf->pane.data);
  }

  free(leaf->pane.title);
  free(leaf->pane.cwd);
  free(leaf);
}

static void tree_free(CTUI_WM_TERM_MUX *mux, CTUI_WM_TERM_NODE *node) {
  if (!node) {
    return;
  }

  if (node->split == CTUI_WM_TERM_LEAF) {
    pane_free(mux, node);
    return;
  }

  tree_free(mux, node->kid[0]);
  tree_free(mux, node->kid[1]);
  free(node);
}

static void tab_free(CTUI_WM_TERM_MUX *mux, CTUI_WM_TERM_TAB *tab) {
  tree_free(mux, tab->root);
  ctui_wm_mux_groups_free(tab->groups, tab->depth);
  free(tab->panes_layout);
  free(tab->panes_name);
  free(tab->name);
  free(tab);
}

void ctui_wm_term_mux_free(CTUI_WM_TERM_MUX *mux) {
  for (int i = 0; i < mux->tab_count; i++) {
    tab_free(mux, mux->tabs[i]);
  }

  free(mux->tabs);
  ctui_wm_term_mux_init(mux, mux->free_data);
}

/* --- lookups --- */

CTUI_WM_TERM_TAB *ctui_wm_term_mux_active(const CTUI_WM_TERM_MUX *mux) {
  return mux->active >= 0 && mux->active < mux->tab_count
             ? mux->tabs[mux->active]
             : NULL;
}

int ctui_wm_term_mux_tab_index(const CTUI_WM_TERM_MUX *mux, int tab_id) {
  for (int i = 0; i < mux->tab_count; i++) {
    if (mux->tabs[i]->id == tab_id) {
      return i;
    }
  }

  return -1;
}

CTUI_WM_TERM_TAB *ctui_wm_term_mux_tab(const CTUI_WM_TERM_MUX *mux,
                                       int tab_id) {
  int i = ctui_wm_term_mux_tab_index(mux, tab_id);
  return i < 0 ? NULL : mux->tabs[i];
}

static CTUI_WM_TERM_NODE *leaf_of(CTUI_WM_TERM_NODE *node, int pane_id) {
  if (!node) {
    return NULL;
  }

  if (node->split == CTUI_WM_TERM_LEAF) {
    return node->pane.id == pane_id ? node : NULL;
  }

  CTUI_WM_TERM_NODE *term_node = leaf_of(node->kid[0], pane_id);
  return term_node ? term_node : leaf_of(node->kid[1], pane_id);
}

/* pane_id's leaf and its tab's index (*title_at), NULL if absent */
static CTUI_WM_TERM_NODE *find_leaf(const CTUI_WM_TERM_MUX *mux, int pane_id,
                                    int *title_at) {
  for (int i = 0; i < mux->tab_count; i++) {
    CTUI_WM_TERM_NODE *node = leaf_of(mux->tabs[i]->root, pane_id);
    if (node) {
      if (title_at) {
        *title_at = i;
      }

      return node;
    }
  }

  return NULL;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_pane(const CTUI_WM_TERM_MUX *mux,
                                         int pane_id, CTUI_WM_TERM_TAB **tab) {
  int title_len;
  CTUI_WM_TERM_NODE *node = find_leaf(mux, pane_id, &title_len);

  if (tab) {
    *tab = node ? mux->tabs[title_len] : NULL;
  }

  return node ? &node->pane : NULL;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_focused(const CTUI_WM_TERM_MUX *mux) {
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(mux);
  CTUI_WM_TERM_NODE *node = tab ? leaf_of(tab->root, tab->focus) : NULL;
  return node ? &node->pane : NULL;
}

static int collect(CTUI_WM_TERM_NODE *node, CTUI_WM_TERM_NODE **out, int cap,
                   int at) {
  if (node->split == CTUI_WM_TERM_LEAF) {
    if (out && at < cap) {
      out[at] = node;
    }

    return at + 1;
  }

  at = collect(node->kid[0], out, cap, at);
  return collect(node->kid[1], out, cap, at);
}

int ctui_wm_term_mux_panes(const CTUI_WM_TERM_TAB *tab, CTUI_WM_TERM_PANE **out,
                           int cap) {
  int count = collect(tab->root, NULL, 0, 0);
  if (out && cap > 0) {
    CTUI_WM_TERM_NODE **leaves = malloc((size_t)count * sizeof *leaves);
    collect(tab->root, leaves, count, 0);

    for (int i = 0; i < count && i < cap; i++) {
      out[i] = &leaves[i]->pane;
    }

    free(leaves);
  }

  return count;
}

static CTUI_WM_TERM_NODE *nth_leaf(CTUI_WM_TERM_NODE *node, int *left) {
  if (node->split == CTUI_WM_TERM_LEAF) {
    return --*left == 0 ? node : NULL;
  }

  CTUI_WM_TERM_NODE *term_node = nth_leaf(node->kid[0], left);
  return term_node ? term_node : nth_leaf(node->kid[1], left);
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_nth(const CTUI_WM_TERM_TAB *tab, int nth) {
  if (nth < 1) {
    return NULL;
  }

  CTUI_WM_TERM_NODE *node = nth_leaf(tab->root, &nth);
  return node ? &node->pane : NULL;
}

const char *ctui_wm_term_mux_tab_label(const CTUI_WM_TERM_TAB *tab) {
  if (tab->root->split != CTUI_WM_TERM_LEAF) {
    return tab->panes_name && *tab->panes_name
               ? tab->panes_name
               : ctui_wm_mux_layout_label(tab->panes_layout);
  }

  if (tab->name && *tab->name) {
    return tab->name;
  }

  return tab->root->pane.title ? tab->root->pane.title : "";
}

/* --- focus --- */

static void touch(CTUI_WM_TERM_MUX *mux, int title_len,
                  CTUI_WM_TERM_NODE *leaf) {
  CTUI_WM_TERM_TAB *tab = mux->tabs[title_len];
  mux->active = title_len;
  tab->seen = ++mux->serial;

  if (leaf) {
    tab->focus = leaf->pane.id;
    leaf->pane.seen = mux->serial;
  }
}

int ctui_wm_term_mux_focus_tab(CTUI_WM_TERM_MUX *mux, int tab_id) {
  int title_len = ctui_wm_term_mux_tab_index(mux, tab_id);
  if (title_len < 0) {
    return -1;
  }

  touch(mux, title_len,
        leaf_of(mux->tabs[title_len]->root, mux->tabs[title_len]->focus));
  return 0;
}

int ctui_wm_term_mux_focus(CTUI_WM_TERM_MUX *mux, int pane_id) {
  int title_len;
  CTUI_WM_TERM_NODE *node = find_leaf(mux, pane_id, &title_len);

  if (!node) {
    return -1;
  }

  touch(mux, title_len, node);
  return 0;
}

/* t's pane focused last (seen), skipping `not` */
static CTUI_WM_TERM_NODE *last_seen(CTUI_WM_TERM_NODE *node,
                                    const CTUI_WM_TERM_NODE *not) {
  if (node->split == CTUI_WM_TERM_LEAF) {
    return node == not ? NULL : node;
  }

  CTUI_WM_TERM_NODE *a = last_seen(node->kid[0], not);
  CTUI_WM_TERM_NODE *b = last_seen(node->kid[1], not);

  if (!a || !b) {
    return a ? a : b;
  }

  return b->pane.seen > a->pane.seen ? b : a;
}

/* --- tabs and panes --- */

static CTUI_WM_TERM_NODE *leaf_new(CTUI_WM_TERM_MUX *mux, const char *cwd) {
  CTUI_WM_TERM_NODE *node = calloc(1, sizeof *node);
  node->pane.id = ++mux->next_pane;
  node->pane.cwd = dup_or_null(cwd);

  return node;
}

/* a tab around root inserted at index at; not made active */
static CTUI_WM_TERM_TAB *tab_insert(CTUI_WM_TERM_MUX *mux, int at,
                                    CTUI_WM_TERM_NODE *root) {
  if (mux->tab_count == mux->tab_cap) {
    mux->tab_cap = mux->tab_cap ? mux->tab_cap * 2 : 8;
    mux->tabs = realloc(mux->tabs, (size_t)mux->tab_cap * sizeof *mux->tabs);
  }

  CTUI_WM_TERM_TAB *tab = calloc(1, sizeof *tab);
  tab->id = ++mux->next_tab;
  tab->root = root;
  root->up = NULL;
  tab->focus = collect(root, NULL, 0, 0) ? last_seen(root, NULL)->pane.id : 0;
  tab->panes_layout = strdup("");
  tab->panes_name = strdup("");
  memmove(&mux->tabs[at + 1], &mux->tabs[at],
          (size_t)(mux->tab_count - at) * sizeof *mux->tabs);
  mux->tabs[at] = tab;
  mux->tab_count++;

  if (mux->active >= at) {
    mux->active++;
  }

  return tab;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_new_tab(CTUI_WM_TERM_MUX *mux,
                                            const char *cwd) {
  CTUI_WM_TERM_TAB *term_tab = ctui_wm_term_mux_active(mux);
  int at = term_tab && term_tab->depth ? mux->active + 1 : mux->tab_count;
  CTUI_WM_TERM_NODE *node = leaf_new(mux, cwd);
  CTUI_WM_TERM_TAB *tab = tab_insert(mux, at, node);

  if (term_tab && term_tab->depth) {
    tab->groups = groups_dup(term_tab->groups, term_tab->depth);
    tab->depth = term_tab->depth;
  }

  touch(mux, at, node);
  return &node->pane;
}

/* `node`'s place in its parent (or the tab's root) taken by with */
static void replace(CTUI_WM_TERM_TAB *tab, CTUI_WM_TERM_NODE *node,
                    CTUI_WM_TERM_NODE *with) {
  CTUI_WM_TERM_NODE *up = node->up;
  if (!up) {
    tab->root = with;
  }

  else {
    up->kid[up->kid[0] == node ? 0 : 1] = with;
  }

  with->up = up;
}

/* leaf split: an inner node in its place, the leaf its kid[0] and nl its
 * kid[1], which gets share */
static void split_leaf(CTUI_WM_TERM_TAB *tab, CTUI_WM_TERM_NODE *leaf,
                       CTUI_WM_TERM_NODE *nl, int split, double share) {
  CTUI_WM_TERM_NODE *in = calloc(1, sizeof *in);
  in->split = split;
  in->bias = 1.0 - share;
  replace(tab, leaf, in);
  in->kid[0] = leaf;
  in->kid[1] = nl;
  leaf->up = nl->up = in;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_split(CTUI_WM_TERM_MUX *mux, int pane_id,
                                          int split, double share) {
  int title_len;
  CTUI_WM_TERM_NODE *leaf = find_leaf(mux, pane_id, &title_len);

  if (!leaf || (split != CTUI_WM_TERM_SIDE && split != CTUI_WM_TERM_STACK)) {
    return NULL;
  }

  share = share <= 0 || share >= 1 ? 0.5 : share;
  CTUI_WM_TERM_NODE *nl = leaf_new(mux, leaf->pane.cwd);

  split_leaf(mux->tabs[title_len], leaf, nl, split, share);
  return &nl->pane;
}

/* leaf out of `tab`'s tree (`tab` has another pane): its sibling takes the
 * parent's place, the parent is freed */
static void detach(CTUI_WM_TERM_TAB *tab, CTUI_WM_TERM_NODE *leaf) {
  CTUI_WM_TERM_NODE *up = leaf->up;
  CTUI_WM_TERM_NODE *sib = up->kid[up->kid[0] == leaf ? 1 : 0];

  replace(tab, up, sib);
  free(up);
  leaf->up = NULL;
}

int ctui_wm_term_mux_close(CTUI_WM_TERM_MUX *mux, int pane_id) {
  int title_len;
  CTUI_WM_TERM_NODE *leaf = find_leaf(mux, pane_id, &title_len);

  if (!leaf) {
    return -1;
  }

  CTUI_WM_TERM_TAB *tab = mux->tabs[title_len];
  if (!leaf->up) {
    return ctui_wm_term_mux_close_tab(mux, tab->id);
  }

  detach(tab, leaf);
  if (tab->focus == pane_id) {
    CTUI_WM_TERM_NODE *next = last_seen(tab->root, NULL);
    tab->focus = next->pane.id;

    if (mux->active == title_len) {
      next->pane.seen = ++mux->serial;
    }
  }

  pane_free(mux, leaf);
  return 0;
}

int ctui_wm_term_mux_close_tab(CTUI_WM_TERM_MUX *mux, int tab_id) {
  int title_len = ctui_wm_term_mux_tab_index(mux, tab_id);
  if (title_len < 0) {
    return -1;
  }

  tab_free(mux, mux->tabs[title_len]);
  memmove(&mux->tabs[title_len], &mux->tabs[title_len + 1],
          (size_t)(mux->tab_count - title_len - 1) * sizeof *mux->tabs);
  mux->tab_count--;

  if (!mux->tab_count) {
    mux->active = -1;
  }

  else if (mux->active == title_len) {
    int next_at = title_len ? title_len - 1 : 0;
    touch(mux, next_at,
          leaf_of(mux->tabs[next_at]->root, mux->tabs[next_at]->focus));
  }

  else if (mux->active > title_len) {
    mux->active--;
  }

  return 0;
}

/* --- geometry --- */

typedef struct {
  CTUI_WM_TERM_PLACE *out;
  int cap, n;
} PLACES;

static void emit(PLACES *places, CTUI_WM_TERM_PANE *pane, int split,
                 CTUI_WM_TERM_RECT rect) {
  if (rect.w <= 0 || rect.h <= 0) {
    return;
  }

  if (places->n < places->cap) {
    places->out[places->n] =
        (CTUI_WM_TERM_PLACE){.pane = pane, .split = split, .r = rect};
  }

  places->n++;
}

static void place(PLACES *places, CTUI_WM_TERM_NODE *node,
                  CTUI_WM_TERM_RECT rect) {
  if (node->split == CTUI_WM_TERM_LEAF) {
    emit(places, &node->pane, 0, rect);
    return;
  }

  int side = node->split == CTUI_WM_TERM_SIDE;
  int len = side ? rect.w : rect.h;
  CTUI_WM_TERM_RECT a = rect;
  CTUI_WM_TERM_RECT b = rect;
  CTUI_WM_TERM_RECT line = rect;

  if (len < 3) {
    /* no room for a border: the bigger share takes it all */
    place(places, node->kid[node->bias >= 0.5 ? 0 : 1], rect);
    return;
  }

  int avail = len - 1;
  int first = (int)(node->bias * avail + 0.5);

  first = first < 1 ? 1 : first > avail - 1 ? avail - 1 : first;
  if (side) {
    a.w = first;
    line.x = rect.x + first;
    line.w = 1;
    b.x = line.x + 1;
    b.w = avail - first;
  }

  else {
    a.h = first;
    line.y = rect.y + first;
    line.h = 1;
    b.y = line.y + 1;
    b.h = avail - first;
  }

  place(places, node->kid[0], a);
  emit(places, NULL, node->split, line);
  place(places, node->kid[1], b);
}

int ctui_wm_term_mux_layout(const CTUI_WM_TERM_TAB *tab, CTUI_WM_TERM_RECT area,
                            CTUI_WM_TERM_PLACE *out, int cap) {
  PLACES places = {.out = out, .cap = out ? cap : 0};
  place(&places, tab->root, area);
  return places.n;
}

/* `tab` laid out, malloc'd; the count into *count */
static CTUI_WM_TERM_PLACE *layout_all(const CTUI_WM_TERM_TAB *tab,
                                      CTUI_WM_TERM_RECT area, int *count) {
  *count = ctui_wm_term_mux_layout(tab, area, NULL, 0);
  CTUI_WM_TERM_PLACE *term_place =
      malloc((size_t)(*count ? *count : 1) * sizeof *term_place);

  ctui_wm_term_mux_layout(tab, area, term_place, *count);
  return term_place;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_at(const CTUI_WM_TERM_TAB *tab,
                                       CTUI_WM_TERM_RECT area, int x, int y) {
  int count;
  CTUI_WM_TERM_PLACE *term_place = layout_all(tab, area, &count);
  CTUI_WM_TERM_PANE *hit = NULL;

  for (int i = 0; i < count && !hit; i++) {
    const CTUI_WM_TERM_RECT *rect = &term_place[i].r;
    if (x >= rect->x && x < rect->x + rect->w && y >= rect->y &&
        y < rect->y + rect->h) {
      hit = term_place[i].pane;
    }
  }

  free(term_place);
  return hit;
}

static int overlap(int a0, int a1, int b0, int b1) {
  int lo = a0 > b0 ? a0 : b0;
  int hi = a1 < b1 ? a1 : b1;
  return hi - lo;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_neighbour(const CTUI_WM_TERM_MUX *mux,
                                              CTUI_WM_TERM_RECT area,
                                              CTUI_WM_TERM_DIR dir) {
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(mux);
  if (!tab) {
    return NULL;
  }

  int count;
  CTUI_WM_TERM_PLACE *term_place = layout_all(tab, area, &count);
  const CTUI_WM_TERM_RECT *rect = NULL;

  for (int i = 0; i < count; i++) {
    rect = term_place[i].pane && term_place[i].pane->id == tab->focus
               ? &term_place[i].r
               : rect;
  }

  CTUI_WM_TERM_PANE *best = NULL;
  int best_over = 0;

  for (int i = 0; rect && i < count; i++) {
    const CTUI_WM_TERM_RECT *term_rect = &term_place[i].r;
    if (!term_place[i].pane || term_rect == rect) {
      continue;
    }

    /* across the one-cell border on that side */
    int beside = 0;
    int over = 0;

    switch (dir) {
    case CTUI_WM_TERM_LEFT:
      beside = term_rect->x + term_rect->w + 1 == rect->x;
      over = overlap(term_rect->y, term_rect->y + term_rect->h, rect->y,
                     rect->y + rect->h);
      break;
    case CTUI_WM_TERM_RIGHT:
      beside = rect->x + rect->w + 1 == term_rect->x;
      over = overlap(term_rect->y, term_rect->y + term_rect->h, rect->y,
                     rect->y + rect->h);
      break;
    case CTUI_WM_TERM_UP:
      beside = term_rect->y + term_rect->h + 1 == rect->y;
      over = overlap(term_rect->x, term_rect->x + term_rect->w, rect->x,
                     rect->x + rect->w);
      break;
    case CTUI_WM_TERM_DOWN:
      beside = rect->y + rect->h + 1 == term_rect->y;
      over = overlap(term_rect->x, term_rect->x + term_rect->w, rect->x,
                     rect->x + rect->w);
      break;
    }

    if (!beside || over <= 0) {
      continue;
    }

    if (!best || over > best_over ||
        (over == best_over && term_place[i].pane->seen > best->seen)) {
      best = term_place[i].pane;
      best_over = over;
    }
  }

  free(term_place);
  return best;
}

int ctui_wm_term_mux_focus_dir(CTUI_WM_TERM_MUX *mux, CTUI_WM_TERM_RECT area,
                               CTUI_WM_TERM_DIR dir) {
  CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_neighbour(mux, area, dir);
  return pane ? ctui_wm_term_mux_focus(mux, pane->id) : -1;
}

int ctui_wm_term_mux_move_pane(CTUI_WM_TERM_MUX *mux, CTUI_WM_TERM_RECT area,
                               CTUI_WM_TERM_DIR dir) {
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(mux);
  CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_neighbour(mux, area, dir);

  if (!pane) {
    return -1;
  }

  /* the two leaves trade places in the tree (pointers to them hold) */
  CTUI_WM_TERM_NODE *a = leaf_of(tab->root, tab->focus);
  CTUI_WM_TERM_NODE *b = leaf_of(tab->root, pane->id);
  CTUI_WM_TERM_NODE *a_up = a->up;
  CTUI_WM_TERM_NODE *b_up = b->up;
  int a_side = a_up->kid[0] == a ? 0 : 1;
  int b_side = b_up->kid[0] == b ? 0 : 1;

  a_up->kid[a_side] = b;
  b_up->kid[b_side] = a;
  a->up = b_up;
  b->up = a_up;

  return 0;
}

int ctui_wm_term_mux_grow(CTUI_WM_TERM_MUX *mux, CTUI_WM_TERM_DIR dir,
                          double delta) {
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(mux);
  CTUI_WM_TERM_NODE *node = tab ? leaf_of(tab->root, tab->focus) : NULL;
  int split = dir == CTUI_WM_TERM_LEFT || dir == CTUI_WM_TERM_RIGHT
                  ? CTUI_WM_TERM_SIDE
                  : CTUI_WM_TERM_STACK;
  /* towards right / down: the border after us, so we're in kid[0] */
  int kid = dir == CTUI_WM_TERM_RIGHT || dir == CTUI_WM_TERM_DOWN ? 0 : 1;

  for (; node && node->up; node = node->up) {
    CTUI_WM_TERM_NODE *up = node->up;
    if (up->split == split && up->kid[kid] == node) {
      double bias = up->bias + (kid == 0 ? delta : -delta);
      up->bias = bias < 0.05 ? 0.05 : bias > 0.95 ? 0.95 : bias;
      return 0;
    }
  }

  return -1;
}

/* --- presets --- */

int ctui_wm_term_mux_preset(CTUI_WM_TERM_MUX *mux, const char *name,
                            CTUI_WM_TERM_PANE **made) {
  CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_focused(mux);
  if (!pane) {
    return -1;
  }

  int id = pane->id;
  if (strcmp(name, "halves") == 0) {
    made[0] = ctui_wm_term_mux_split(mux, id, CTUI_WM_TERM_SIDE, 0.5);
    return 1;
  }

  if (strcmp(name, "stack") == 0) {
    made[0] = ctui_wm_term_mux_split(mux, id, CTUI_WM_TERM_STACK, 0.5);
    return 1;
  }

  if (strcmp(name, "55/27.5") == 0) {
    made[0] = ctui_wm_term_mux_split(mux, id, CTUI_WM_TERM_SIDE, 1.0 / 3);
    return 1;
  }

  if (strcmp(name, "quad") == 0) {
    made[0] = ctui_wm_term_mux_split(mux, id, CTUI_WM_TERM_SIDE, 0.5);
    made[1] = ctui_wm_term_mux_split(mux, id, CTUI_WM_TERM_STACK, 0.5);
    made[2] = ctui_wm_term_mux_split(mux, made[0]->id, CTUI_WM_TERM_STACK, 0.5);

    return 3;
  }

  return -1;
}

static void free_inner(CTUI_WM_TERM_NODE *node) {
  if (node->split == CTUI_WM_TERM_LEAF) {
    node->up = NULL;
    return;
  }

  free_inner(node->kid[0]);
  free_inner(node->kid[1]);
  free(node);
}

int ctui_wm_term_mux_arrange(CTUI_WM_TERM_MUX *mux, const char *name,
                             CTUI_WM_TERM_PANE **made, int cap) {
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(mux);
  if (!tab) {
    return -1;
  }

  int count = collect(tab->root, NULL, 0, 0);
  /* at most 4 cells of the preset's own (quad) */
  int total = count > 4 ? count : 4;
  CTUI_WM_MUX_CELL *cells = malloc((size_t)total * sizeof *cells);
  double bias;
  total = ctui_wm_mux_arrange_plan(name, count, cells, total, &bias);

  if (total < 0) {
    free(cells);
    return -1;
  }

  /* the preset's own cells: what it plans for a single pane */
  CTUI_WM_MUX_CELL one[4];
  double unused;
  int own = ctui_wm_mux_arrange_plan(name, 1, one, 4, &unused);

  /* the focused pane first, the rest in the tree's order */
  CTUI_WM_TERM_NODE **leaf = malloc((size_t)total * sizeof *leaf);
  collect(tab->root, leaf, count, 0);

  for (int i = 0; i < count; i++) {
    if (leaf[i]->pane.id == tab->focus) {
      CTUI_WM_TERM_NODE *node = leaf[i];
      memmove(&leaf[1], &leaf[0], (size_t)i * sizeof *leaf);
      leaf[0] = node;
      break;
    }
  }

  free_inner(tab->root);
  int made_n = 0;

  for (int i = count; i < total; i++) {
    leaf[i] = leaf_new(mux, leaf[0]->pane.cwd);
    if (made && made_n < cap) {
      made[made_n] = &leaf[i]->pane;
    }

    made_n++;
  }

  tab->root = leaf[0];
  int first_of_anchor = 1;
  /* past the preset's cells: one above the other in its last, evenly -- the
   * chain's `kid_at`-th split keeps 1/(stack - kid_at) for its upper part */
  int stack = total - own + 1;

  for (int i = 1; i < total; i++) {
    int parent = cells[i].parent;
    double share = 0.5;

    if (parent == 0 && first_of_anchor) {
      share = bias > 0 ? 1.0 - bias / 100 : 0.5;
      first_of_anchor = 0;
    }

    if (i >= own) {
      int kid_at = parent - (own - 1);
      share = 1.0 - 1.0 / (stack - kid_at);
    }

    split_leaf(tab, leaf[parent], leaf[i],
               cells[i].horizontal ? CTUI_WM_TERM_SIDE : CTUI_WM_TERM_STACK,
               share);
  }

  free(leaf);
  free(cells);
  free(tab->panes_layout);
  tab->panes_layout = strdup(name);

  return made_n;
}

int ctui_wm_term_mux_unsplit(CTUI_WM_TERM_MUX *mux, int tab_id) {
  int title_len = ctui_wm_term_mux_tab_index(mux, tab_id);
  if (title_len < 0 || mux->tabs[title_len]->root->split == CTUI_WM_TERM_LEAF) {
    return -1;
  }

  CTUI_WM_TERM_TAB *tab = mux->tabs[title_len];
  int count = collect(tab->root, NULL, 0, 0);
  CTUI_WM_TERM_NODE **leaf = malloc((size_t)count * sizeof *leaf);

  collect(tab->root, leaf, count, 0);
  for (int i = 1; i < count; i++) {
    detach(tab, leaf[i]);
    CTUI_WM_TERM_TAB *new_tab = tab_insert(mux, title_len + i, leaf[i]);

    new_tab->groups = groups_dup(tab->groups, tab->depth);
    new_tab->depth = tab->depth;
    new_tab->seen = leaf[i]->pane.seen;
  }

  free(leaf);
  /* the first pane stays: the focus with it */
  tab->focus = tab->root->pane.id;
  touch(mux, title_len, tab->root);

  return 0;
}

/* --- the header and names --- */

static void set_str(char **at, const char *text) {
  char *copy = strdup(text ? text : "");
  free(*at);
  *at = copy;
}

void ctui_wm_term_mux_set_panes(CTUI_WM_TERM_TAB *tab, const char *layout,
                                int folded, const char *name) {
  if (layout) {
    set_str(&tab->panes_layout, layout);
  }

  if (name) {
    set_str(&tab->panes_name, name);
  }

  tab->panes_folded = folded < 0 ? !tab->panes_folded : folded;
}

void ctui_wm_term_mux_rename_tab(CTUI_WM_TERM_TAB *tab, const char *name) {
  if (tab->root->split != CTUI_WM_TERM_LEAF) {
    set_str(&tab->panes_name, name);
    return;
  }

  free(tab->name);
  tab->name = name && *name ? strdup(name) : NULL;
}

void ctui_wm_term_mux_set_title(CTUI_WM_TERM_PANE *pane, const char *title) {
  char *value = dup_or_null(title);
  free(pane->title);
  pane->title = value;
}

/* --- groups --- */

void ctui_wm_term_mux_view(const CTUI_WM_TERM_MUX *mux, CTUI_WM_MUX *out) {
  memset(out, 0, sizeof *out);
  out->tab_count = mux->tab_count;
  out->tabs =
      calloc((size_t)(mux->tab_count ? mux->tab_count : 1), sizeof *out->tabs);
  out->focused = 1;

  for (int i = 0; i < mux->tab_count; i++) {
    const CTUI_WM_TERM_TAB *tab = mux->tabs[i];
    CTUI_WM_MUX_TAB *mux_tab = &out->tabs[i];
    int count = collect(tab->root, NULL, 0, 0);
    CTUI_WM_TERM_NODE **leaf = malloc((size_t)count * sizeof *leaf);

    collect(tab->root, leaf, count, 0);
    mux_tab->id = tab->id;
    mux_tab->is_active = i == mux->active;
    mux_tab->title = strdup(ctui_wm_term_mux_tab_label(tab));
    /* the strip is ctui-term's own: every tab has one, where it belongs
     * (the planners only act on tabs with a strip) */
    mux_tab->strip = -1;
    mux_tab->strips = 1;
    mux_tab->strip_top = 1;
    mux_tab->last = tab->focus;
    mux_tab->windows = calloc((size_t)count, sizeof *mux_tab->windows);
    mux_tab->window_count = count;

    for (int j = 0; j < count; j++) {
      const CTUI_WM_TERM_PANE *pane = &leaf[j]->pane;
      mux_tab->windows[j] = (CTUI_WM_MUX_WINDOW){
          .id = pane->id,
          .is_focused = mux_tab->is_active && pane->id == tab->focus,
          .title = strdup(pane->title ? pane->title : ""),
          .cwd = dup_or_null(pane->cwd)};
    }

    free(leaf);
    mux_tab->groups = groups_dup(tab->groups, tab->depth);
    mux_tab->depth = tab->depth;
    mux_tab->panes = count;
    mux_tab->focused_at = tab->seen;
    mux_tab->panes_folded = tab->panes_folded;
    mux_tab->panes_layout = strdup(tab->panes_layout);
    mux_tab->panes_name = strdup(tab->panes_name);
  }
}

/* tabs [a0, b1) rotated so [a1, b1) comes first; the active tab kept */
static void rotate(CTUI_WM_TERM_MUX *mux, int a0, int a1, int b1) {
  CTUI_WM_TERM_TAB *act = ctui_wm_term_mux_active(mux);
  int len_a = a1 - a0;
  int len_b = b1 - a1;
  CTUI_WM_TERM_TAB **tmp = malloc((size_t)len_a * sizeof *tmp);

  memcpy(tmp, &mux->tabs[a0], (size_t)len_a * sizeof *tmp);
  memmove(&mux->tabs[a0], &mux->tabs[a1], (size_t)len_b * sizeof *tmp);
  memcpy(&mux->tabs[a0 + len_b], tmp, (size_t)len_a * sizeof *tmp);
  free(tmp);
  mux->active = act ? ctui_wm_term_mux_tab_index(mux, act->id) : -1;
}

int ctui_wm_term_mux_regroup(CTUI_WM_TERM_MUX *mux,
                             const CTUI_WM_MUX_REGROUP *regroup) {
  if (regroup->count != mux->tab_count) {
    return -1;
  }

  for (int i = 0; i < regroup->count; i++) {
    CTUI_WM_TERM_TAB *tab = mux->tabs[i];
    ctui_wm_mux_groups_free(tab->groups, tab->depth);
    tab->groups = groups_dup(regroup->paths[i], regroup->depths[i]);
    tab->depth = regroup->depths[i];
  }

  int active_at = mux->active;
  if (regroup->move > 0 && active_at >= 0 &&
      active_at + regroup->move < mux->tab_count) {
    rotate(mux, active_at, active_at + 1, active_at + 1 + regroup->move);
  }

  return 0;
}

int ctui_wm_term_mux_move_runs(CTUI_WM_TERM_MUX *mux, int a0, int a1, int b1) {
  if (a0 < 0 || a0 >= a1 || a1 >= b1 || b1 > mux->tab_count) {
    return -1;
  }

  rotate(mux, a0, a1, b1);
  return 0;
}

typedef int (*PLANNER)(const CTUI_WM_MUX *mux, int id, int arg,
                       const char *name, CTUI_WM_MUX_REGROUP *regroup);

/* a plan on a view, written back */
static int plan_and_apply(CTUI_WM_TERM_MUX *mux, PLANNER plan, int id, int arg,
                          const char *name) {
  CTUI_WM_MUX view;
  CTUI_WM_MUX_REGROUP regroup;
  ctui_wm_term_mux_view(mux, &view);
  int rc = plan(&view, id, arg, name, &regroup);

  ctui_wm_mux_free(&view);
  if (rc != 0) {
    return -1;
  }

  rc = ctui_wm_term_mux_regroup(mux, &regroup);
  ctui_wm_mux_regroup_free(&regroup);
  return rc;
}

static int p_group_left(const CTUI_WM_MUX *mux, int id, int arg,
                        const char *name, CTUI_WM_MUX_REGROUP *regroup) {
  (void)id;
  (void)arg;
  (void)name;

  return ctui_wm_mux_plan_group_left(mux, regroup);
}

static int p_ungroup(const CTUI_WM_MUX *mux, int id, int arg, const char *name,
                     CTUI_WM_MUX_REGROUP *regroup) {
  (void)id;
  (void)arg;
  (void)name;

  return ctui_wm_mux_plan_ungroup(mux, regroup);
}

static int p_fold(const CTUI_WM_MUX *mux, int id, int arg, const char *name,
                  CTUI_WM_MUX_REGROUP *regroup) {
  (void)name;
  return ctui_wm_mux_plan_fold(mux, id, arg, regroup);
}

static int p_dissolve(const CTUI_WM_MUX *mux, int id, int arg, const char *name,
                      CTUI_WM_MUX_REGROUP *regroup) {
  (void)arg;
  (void)name;
  return ctui_wm_mux_plan_dissolve(mux, id, regroup);
}

static int p_rename(const CTUI_WM_MUX *mux, int id, int arg, const char *name,
                    CTUI_WM_MUX_REGROUP *regroup) {
  (void)arg;
  return ctui_wm_mux_plan_rename(mux, id, name, regroup);
}

int ctui_wm_term_mux_group_left(CTUI_WM_TERM_MUX *mux) {
  return plan_and_apply(mux, p_group_left, 0, 0, NULL);
}

int ctui_wm_term_mux_ungroup(CTUI_WM_TERM_MUX *mux) {
  return plan_and_apply(mux, p_ungroup, 0, 0, NULL);
}

int ctui_wm_term_mux_fold(CTUI_WM_TERM_MUX *mux, int group_id, int fold) {
  return plan_and_apply(mux, p_fold, group_id, fold, NULL);
}

int ctui_wm_term_mux_dissolve(CTUI_WM_TERM_MUX *mux, int group_id) {
  return plan_and_apply(mux, p_dissolve, group_id, 0, NULL);
}

int ctui_wm_term_mux_rename_group(CTUI_WM_TERM_MUX *mux, int group_id,
                                  const char *name) {
  return plan_and_apply(mux, p_rename, group_id, 0, name);
}

int ctui_wm_term_mux_move_group(CTUI_WM_TERM_MUX *mux, int group_id, int dir) {
  CTUI_WM_MUX view;
  int a0;
  int a1;
  int b1;
  ctui_wm_term_mux_view(mux, &view);
  int rc = ctui_wm_mux_plan_move_group(&view, group_id, dir, &a0, &a1, &b1);

  ctui_wm_mux_free(&view);
  return rc != 0 ? -1 : ctui_wm_term_mux_move_runs(mux, a0, a1, b1);
}

int ctui_wm_term_mux_move_tab(CTUI_WM_TERM_MUX *mux, int tab_id, int dir) {
  CTUI_WM_MUX view;
  int a0;
  int a1;
  int b1;
  ctui_wm_term_mux_view(mux, &view);
  int rc = ctui_wm_mux_plan_move_tab(&view, tab_id, dir, &a0, &a1, &b1);

  ctui_wm_mux_free(&view);
  return rc != 0 ? -1 : ctui_wm_term_mux_move_runs(mux, a0, a1, b1);
}

int ctui_wm_term_mux_goto_group(CTUI_WM_TERM_MUX *mux, int group_id) {
  CTUI_WM_MUX view;
  ctui_wm_term_mux_view(mux, &view);

  const CTUI_WM_MUX_TAB *tab = ctui_wm_mux_group_target(&view, group_id);
  int id = tab ? tab->id : 0;

  ctui_wm_mux_free(&view);
  return id ? ctui_wm_term_mux_focus_tab(mux, id) : -1;
}
