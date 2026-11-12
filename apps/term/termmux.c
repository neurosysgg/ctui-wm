/* ctui-term's multiplexer: the state of its tabs and panes (termmux.h) */
/* strdup is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "termmux.h"

#include <stdlib.h>
#include <string.h>

static char *dup_or_null(const char *s) { return s ? strdup(s) : NULL; }

static CTUI_WM_MUX_GROUP *groups_dup(const CTUI_WM_MUX_GROUP *g, int depth) {
  CTUI_WM_MUX_GROUP *out = calloc((size_t)(depth ? depth : 1), sizeof *out);
  for (int d = 0; d < depth; d++) {
    out[d] = (CTUI_WM_MUX_GROUP){
        .id = g[d].id, .folded = g[d].folded, .name = dup_or_null(g[d].name)};
  }
  return out;
}

void ctui_wm_term_mux_init(CTUI_WM_TERM_MUX *m, void (*free_data)(void *)) {
  memset(m, 0, sizeof *m);
  m->active = -1;
  m->free_data = free_data;
}

static void pane_free(CTUI_WM_TERM_MUX *m, CTUI_WM_TERM_NODE *leaf) {
  if (m->free_data && leaf->pane.data) {
    m->free_data(leaf->pane.data);
  }
  free(leaf->pane.title);
  free(leaf->pane.cwd);
  free(leaf);
}

static void tree_free(CTUI_WM_TERM_MUX *m, CTUI_WM_TERM_NODE *n) {
  if (!n) {
    return;
  }
  if (n->split == CTUI_WM_TERM_LEAF) {
    pane_free(m, n);
    return;
  }
  tree_free(m, n->kid[0]);
  tree_free(m, n->kid[1]);
  free(n);
}

static void tab_free(CTUI_WM_TERM_MUX *m, CTUI_WM_TERM_TAB *t) {
  tree_free(m, t->root);
  ctui_wm_mux_groups_free(t->groups, t->depth);
  free(t->panes_layout);
  free(t->panes_name);
  free(t->name);
  free(t);
}

void ctui_wm_term_mux_free(CTUI_WM_TERM_MUX *m) {
  for (int i = 0; i < m->tab_count; i++) {
    tab_free(m, m->tabs[i]);
  }
  free(m->tabs);
  ctui_wm_term_mux_init(m, m->free_data);
}

/* --- lookups --- */

CTUI_WM_TERM_TAB *ctui_wm_term_mux_active(const CTUI_WM_TERM_MUX *m) {
  return m->active >= 0 && m->active < m->tab_count ? m->tabs[m->active] : NULL;
}

int ctui_wm_term_mux_tab_index(const CTUI_WM_TERM_MUX *m, int tab_id) {
  for (int i = 0; i < m->tab_count; i++) {
    if (m->tabs[i]->id == tab_id) {
      return i;
    }
  }
  return -1;
}

CTUI_WM_TERM_TAB *ctui_wm_term_mux_tab(const CTUI_WM_TERM_MUX *m, int tab_id) {
  int i = ctui_wm_term_mux_tab_index(m, tab_id);
  return i < 0 ? NULL : m->tabs[i];
}

static CTUI_WM_TERM_NODE *leaf_of(CTUI_WM_TERM_NODE *n, int pane_id) {
  if (!n) {
    return NULL;
  }
  if (n->split == CTUI_WM_TERM_LEAF) {
    return n->pane.id == pane_id ? n : NULL;
  }
  CTUI_WM_TERM_NODE *l = leaf_of(n->kid[0], pane_id);
  return l ? l : leaf_of(n->kid[1], pane_id);
}

/* pane_id's leaf and its tab's index (*ti), NULL if absent */
static CTUI_WM_TERM_NODE *find_leaf(const CTUI_WM_TERM_MUX *m, int pane_id,
                                    int *ti) {
  for (int i = 0; i < m->tab_count; i++) {
    CTUI_WM_TERM_NODE *l = leaf_of(m->tabs[i]->root, pane_id);
    if (l) {
      if (ti) {
        *ti = i;
      }
      return l;
    }
  }
  return NULL;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_pane(const CTUI_WM_TERM_MUX *m, int pane_id,
                                         CTUI_WM_TERM_TAB **tab) {
  int ti;
  CTUI_WM_TERM_NODE *l = find_leaf(m, pane_id, &ti);
  if (tab) {
    *tab = l ? m->tabs[ti] : NULL;
  }
  return l ? &l->pane : NULL;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_focused(const CTUI_WM_TERM_MUX *m) {
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(m);
  CTUI_WM_TERM_NODE *l = t ? leaf_of(t->root, t->focus) : NULL;
  return l ? &l->pane : NULL;
}

static int collect(CTUI_WM_TERM_NODE *n, CTUI_WM_TERM_NODE **out, int cap,
                   int at) {
  if (n->split == CTUI_WM_TERM_LEAF) {
    if (out && at < cap) {
      out[at] = n;
    }
    return at + 1;
  }
  at = collect(n->kid[0], out, cap, at);
  return collect(n->kid[1], out, cap, at);
}

int ctui_wm_term_mux_panes(const CTUI_WM_TERM_TAB *t, CTUI_WM_TERM_PANE **out,
                           int cap) {
  int n = collect(t->root, NULL, 0, 0);
  if (out && cap > 0) {
    CTUI_WM_TERM_NODE **leaves = malloc((size_t)n * sizeof *leaves);
    collect(t->root, leaves, n, 0);
    for (int i = 0; i < n && i < cap; i++) {
      out[i] = &leaves[i]->pane;
    }
    free(leaves);
  }
  return n;
}

static CTUI_WM_TERM_NODE *nth_leaf(CTUI_WM_TERM_NODE *n, int *left) {
  if (n->split == CTUI_WM_TERM_LEAF) {
    return --*left == 0 ? n : NULL;
  }
  CTUI_WM_TERM_NODE *l = nth_leaf(n->kid[0], left);
  return l ? l : nth_leaf(n->kid[1], left);
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_nth(const CTUI_WM_TERM_TAB *t, int n) {
  if (n < 1) {
    return NULL;
  }
  CTUI_WM_TERM_NODE *l = nth_leaf(t->root, &n);
  return l ? &l->pane : NULL;
}

const char *ctui_wm_term_mux_tab_label(const CTUI_WM_TERM_TAB *t) {
  if (t->root->split != CTUI_WM_TERM_LEAF) {
    return t->panes_name && *t->panes_name
               ? t->panes_name
               : ctui_wm_mux_layout_label(t->panes_layout);
  }
  if (t->name && *t->name) {
    return t->name;
  }
  return t->root->pane.title ? t->root->pane.title : "";
}

/* --- focus --- */

static void touch(CTUI_WM_TERM_MUX *m, int ti, CTUI_WM_TERM_NODE *leaf) {
  CTUI_WM_TERM_TAB *t = m->tabs[ti];
  m->active = ti;
  t->seen = ++m->serial;
  if (leaf) {
    t->focus = leaf->pane.id;
    leaf->pane.seen = m->serial;
  }
}

int ctui_wm_term_mux_focus_tab(CTUI_WM_TERM_MUX *m, int tab_id) {
  int ti = ctui_wm_term_mux_tab_index(m, tab_id);
  if (ti < 0) {
    return -1;
  }
  touch(m, ti, leaf_of(m->tabs[ti]->root, m->tabs[ti]->focus));
  return 0;
}

int ctui_wm_term_mux_focus(CTUI_WM_TERM_MUX *m, int pane_id) {
  int ti;
  CTUI_WM_TERM_NODE *l = find_leaf(m, pane_id, &ti);
  if (!l) {
    return -1;
  }
  touch(m, ti, l);
  return 0;
}

/* t's pane focused last (seen), skipping `not` */
static CTUI_WM_TERM_NODE *last_seen(CTUI_WM_TERM_NODE *n,
                                    const CTUI_WM_TERM_NODE *not) {
  if (n->split == CTUI_WM_TERM_LEAF) {
    return n == not ? NULL : n;
  }
  CTUI_WM_TERM_NODE *a = last_seen(n->kid[0], not);
  CTUI_WM_TERM_NODE *b = last_seen(n->kid[1], not);
  if (!a || !b) {
    return a ? a : b;
  }
  return b->pane.seen > a->pane.seen ? b : a;
}

/* --- tabs and panes --- */

static CTUI_WM_TERM_NODE *leaf_new(CTUI_WM_TERM_MUX *m, const char *cwd) {
  CTUI_WM_TERM_NODE *l = calloc(1, sizeof *l);
  l->pane.id = ++m->next_pane;
  l->pane.cwd = dup_or_null(cwd);
  return l;
}

/* a tab around root inserted at index at; not made active */
static CTUI_WM_TERM_TAB *tab_insert(CTUI_WM_TERM_MUX *m, int at,
                                    CTUI_WM_TERM_NODE *root) {
  if (m->tab_count == m->tab_cap) {
    m->tab_cap = m->tab_cap ? m->tab_cap * 2 : 8;
    m->tabs = realloc(m->tabs, (size_t)m->tab_cap * sizeof *m->tabs);
  }
  CTUI_WM_TERM_TAB *t = calloc(1, sizeof *t);
  t->id = ++m->next_tab;
  t->root = root;
  root->up = NULL;
  t->focus = collect(root, NULL, 0, 0) ? last_seen(root, NULL)->pane.id : 0;
  t->panes_layout = strdup("");
  t->panes_name = strdup("");
  memmove(&m->tabs[at + 1], &m->tabs[at],
          (size_t)(m->tab_count - at) * sizeof *m->tabs);
  m->tabs[at] = t;
  m->tab_count++;
  if (m->active >= at) {
    m->active++;
  }
  return t;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_new_tab(CTUI_WM_TERM_MUX *m,
                                            const char *cwd) {
  CTUI_WM_TERM_TAB *a = ctui_wm_term_mux_active(m);
  int at = a && a->depth ? m->active + 1 : m->tab_count;
  CTUI_WM_TERM_NODE *l = leaf_new(m, cwd);
  CTUI_WM_TERM_TAB *t = tab_insert(m, at, l);
  if (a && a->depth) {
    t->groups = groups_dup(a->groups, a->depth);
    t->depth = a->depth;
  }
  touch(m, at, l);
  return &l->pane;
}

/* n's place in its parent (or the tab's root) taken by with */
static void replace(CTUI_WM_TERM_TAB *t, CTUI_WM_TERM_NODE *n,
                    CTUI_WM_TERM_NODE *with) {
  CTUI_WM_TERM_NODE *up = n->up;
  if (!up) {
    t->root = with;
  } else {
    up->kid[up->kid[0] == n ? 0 : 1] = with;
  }
  with->up = up;
}

/* leaf split: an inner node in its place, the leaf its kid[0] and nl its
 * kid[1], which gets share */
static void split_leaf(CTUI_WM_TERM_TAB *t, CTUI_WM_TERM_NODE *leaf,
                       CTUI_WM_TERM_NODE *nl, int split, double share) {
  CTUI_WM_TERM_NODE *in = calloc(1, sizeof *in);
  in->split = split;
  in->bias = 1.0 - share;
  replace(t, leaf, in);
  in->kid[0] = leaf;
  in->kid[1] = nl;
  leaf->up = nl->up = in;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_split(CTUI_WM_TERM_MUX *m, int pane_id,
                                          int split, double share) {
  int ti;
  CTUI_WM_TERM_NODE *leaf = find_leaf(m, pane_id, &ti);
  if (!leaf || (split != CTUI_WM_TERM_SIDE && split != CTUI_WM_TERM_STACK)) {
    return NULL;
  }
  share = share <= 0 || share >= 1 ? 0.5 : share;
  CTUI_WM_TERM_NODE *nl = leaf_new(m, leaf->pane.cwd);
  split_leaf(m->tabs[ti], leaf, nl, split, share);
  return &nl->pane;
}

/* leaf out of t's tree (t has another pane): its sibling takes the
 * parent's place, the parent is freed */
static void detach(CTUI_WM_TERM_TAB *t, CTUI_WM_TERM_NODE *leaf) {
  CTUI_WM_TERM_NODE *up = leaf->up;
  CTUI_WM_TERM_NODE *sib = up->kid[up->kid[0] == leaf ? 1 : 0];
  replace(t, up, sib);
  free(up);
  leaf->up = NULL;
}

int ctui_wm_term_mux_close(CTUI_WM_TERM_MUX *m, int pane_id) {
  int ti;
  CTUI_WM_TERM_NODE *leaf = find_leaf(m, pane_id, &ti);
  if (!leaf) {
    return -1;
  }
  CTUI_WM_TERM_TAB *t = m->tabs[ti];
  if (!leaf->up) {
    return ctui_wm_term_mux_close_tab(m, t->id);
  }
  detach(t, leaf);
  if (t->focus == pane_id) {
    CTUI_WM_TERM_NODE *next = last_seen(t->root, NULL);
    t->focus = next->pane.id;
    if (m->active == ti) {
      next->pane.seen = ++m->serial;
    }
  }
  pane_free(m, leaf);
  return 0;
}

int ctui_wm_term_mux_close_tab(CTUI_WM_TERM_MUX *m, int tab_id) {
  int ti = ctui_wm_term_mux_tab_index(m, tab_id);
  if (ti < 0) {
    return -1;
  }
  tab_free(m, m->tabs[ti]);
  memmove(&m->tabs[ti], &m->tabs[ti + 1],
          (size_t)(m->tab_count - ti - 1) * sizeof *m->tabs);
  m->tab_count--;
  if (!m->tab_count) {
    m->active = -1;
  } else if (m->active == ti) {
    int ni = ti ? ti - 1 : 0;
    touch(m, ni, leaf_of(m->tabs[ni]->root, m->tabs[ni]->focus));
  } else if (m->active > ti) {
    m->active--;
  }
  return 0;
}

/* --- geometry --- */

typedef struct {
  CTUI_WM_TERM_PLACE *out;
  int cap, n;
} PLACES;

static void emit(PLACES *p, CTUI_WM_TERM_PANE *pane, int split,
                 CTUI_WM_TERM_RECT r) {
  if (r.w <= 0 || r.h <= 0) {
    return;
  }
  if (p->n < p->cap) {
    p->out[p->n] = (CTUI_WM_TERM_PLACE){.pane = pane, .split = split, .r = r};
  }
  p->n++;
}

static void place(PLACES *p, CTUI_WM_TERM_NODE *n, CTUI_WM_TERM_RECT r) {
  if (n->split == CTUI_WM_TERM_LEAF) {
    emit(p, &n->pane, 0, r);
    return;
  }
  int side = n->split == CTUI_WM_TERM_SIDE;
  int len = side ? r.w : r.h;
  CTUI_WM_TERM_RECT a = r, b = r, line = r;
  if (len < 3) {
    /* no room for a border: the bigger share takes it all */
    place(p, n->kid[n->bias >= 0.5 ? 0 : 1], r);
    return;
  }
  int avail = len - 1;
  int first = (int)(n->bias * avail + 0.5);
  first = first < 1 ? 1 : first > avail - 1 ? avail - 1 : first;
  if (side) {
    a.w = first;
    line.x = r.x + first;
    line.w = 1;
    b.x = line.x + 1;
    b.w = avail - first;
  } else {
    a.h = first;
    line.y = r.y + first;
    line.h = 1;
    b.y = line.y + 1;
    b.h = avail - first;
  }
  place(p, n->kid[0], a);
  emit(p, NULL, n->split, line);
  place(p, n->kid[1], b);
}

int ctui_wm_term_mux_layout(const CTUI_WM_TERM_TAB *t, CTUI_WM_TERM_RECT area,
                            CTUI_WM_TERM_PLACE *out, int cap) {
  PLACES p = {.out = out, .cap = out ? cap : 0};
  place(&p, t->root, area);
  return p.n;
}

/* t laid out, malloc'd; the count into *n */
static CTUI_WM_TERM_PLACE *layout_all(const CTUI_WM_TERM_TAB *t,
                                      CTUI_WM_TERM_RECT area, int *n) {
  *n = ctui_wm_term_mux_layout(t, area, NULL, 0);
  CTUI_WM_TERM_PLACE *pl = malloc((size_t)(*n ? *n : 1) * sizeof *pl);
  ctui_wm_term_mux_layout(t, area, pl, *n);
  return pl;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_at(const CTUI_WM_TERM_TAB *t,
                                       CTUI_WM_TERM_RECT area, int x, int y) {
  int n;
  CTUI_WM_TERM_PLACE *pl = layout_all(t, area, &n);
  CTUI_WM_TERM_PANE *hit = NULL;
  for (int i = 0; i < n && !hit; i++) {
    const CTUI_WM_TERM_RECT *r = &pl[i].r;
    if (x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h) {
      hit = pl[i].pane;
    }
  }
  free(pl);
  return hit;
}

static int overlap(int a0, int a1, int b0, int b1) {
  int lo = a0 > b0 ? a0 : b0, hi = a1 < b1 ? a1 : b1;
  return hi - lo;
}

CTUI_WM_TERM_PANE *ctui_wm_term_mux_neighbour(const CTUI_WM_TERM_MUX *m,
                                              CTUI_WM_TERM_RECT area,
                                              CTUI_WM_TERM_DIR dir) {
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(m);
  if (!t) {
    return NULL;
  }
  int n;
  CTUI_WM_TERM_PLACE *pl = layout_all(t, area, &n);
  const CTUI_WM_TERM_RECT *f = NULL;
  for (int i = 0; i < n; i++) {
    f = pl[i].pane && pl[i].pane->id == t->focus ? &pl[i].r : f;
  }
  CTUI_WM_TERM_PANE *best = NULL;
  int best_over = 0;
  for (int i = 0; f && i < n; i++) {
    const CTUI_WM_TERM_RECT *r = &pl[i].r;
    if (!pl[i].pane || r == f) {
      continue;
    }
    /* across the one-cell border on that side */
    int beside = 0, over = 0;
    switch (dir) {
    case CTUI_WM_TERM_LEFT:
      beside = r->x + r->w + 1 == f->x;
      over = overlap(r->y, r->y + r->h, f->y, f->y + f->h);
      break;
    case CTUI_WM_TERM_RIGHT:
      beside = f->x + f->w + 1 == r->x;
      over = overlap(r->y, r->y + r->h, f->y, f->y + f->h);
      break;
    case CTUI_WM_TERM_UP:
      beside = r->y + r->h + 1 == f->y;
      over = overlap(r->x, r->x + r->w, f->x, f->x + f->w);
      break;
    case CTUI_WM_TERM_DOWN:
      beside = f->y + f->h + 1 == r->y;
      over = overlap(r->x, r->x + r->w, f->x, f->x + f->w);
      break;
    }
    if (!beside || over <= 0) {
      continue;
    }
    if (!best || over > best_over ||
        (over == best_over && pl[i].pane->seen > best->seen)) {
      best = pl[i].pane;
      best_over = over;
    }
  }
  free(pl);
  return best;
}

int ctui_wm_term_mux_focus_dir(CTUI_WM_TERM_MUX *m, CTUI_WM_TERM_RECT area,
                               CTUI_WM_TERM_DIR dir) {
  CTUI_WM_TERM_PANE *p = ctui_wm_term_mux_neighbour(m, area, dir);
  return p ? ctui_wm_term_mux_focus(m, p->id) : -1;
}

int ctui_wm_term_mux_move_pane(CTUI_WM_TERM_MUX *m, CTUI_WM_TERM_RECT area,
                               CTUI_WM_TERM_DIR dir) {
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(m);
  CTUI_WM_TERM_PANE *p = ctui_wm_term_mux_neighbour(m, area, dir);
  if (!p) {
    return -1;
  }
  /* the two leaves trade places in the tree (pointers to them hold) */
  CTUI_WM_TERM_NODE *a = leaf_of(t->root, t->focus);
  CTUI_WM_TERM_NODE *b = leaf_of(t->root, p->id);
  CTUI_WM_TERM_NODE *ua = a->up, *ub = b->up;
  int ia = ua->kid[0] == a ? 0 : 1, ib = ub->kid[0] == b ? 0 : 1;
  ua->kid[ia] = b;
  ub->kid[ib] = a;
  a->up = ub;
  b->up = ua;
  return 0;
}

int ctui_wm_term_mux_grow(CTUI_WM_TERM_MUX *m, CTUI_WM_TERM_DIR dir,
                          double delta) {
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(m);
  CTUI_WM_TERM_NODE *n = t ? leaf_of(t->root, t->focus) : NULL;
  int split = dir == CTUI_WM_TERM_LEFT || dir == CTUI_WM_TERM_RIGHT
                  ? CTUI_WM_TERM_SIDE
                  : CTUI_WM_TERM_STACK;
  /* towards right / down: the border after us, so we're in kid[0] */
  int kid = dir == CTUI_WM_TERM_RIGHT || dir == CTUI_WM_TERM_DOWN ? 0 : 1;
  for (; n && n->up; n = n->up) {
    CTUI_WM_TERM_NODE *up = n->up;
    if (up->split == split && up->kid[kid] == n) {
      double b = up->bias + (kid == 0 ? delta : -delta);
      up->bias = b < 0.05 ? 0.05 : b > 0.95 ? 0.95 : b;
      return 0;
    }
  }
  return -1;
}

/* --- presets --- */

int ctui_wm_term_mux_preset(CTUI_WM_TERM_MUX *m, const char *name,
                            CTUI_WM_TERM_PANE **made) {
  CTUI_WM_TERM_PANE *f = ctui_wm_term_mux_focused(m);
  if (!f) {
    return -1;
  }
  int id = f->id;
  if (strcmp(name, "halves") == 0) {
    made[0] = ctui_wm_term_mux_split(m, id, CTUI_WM_TERM_SIDE, 0.5);
    return 1;
  }
  if (strcmp(name, "stack") == 0) {
    made[0] = ctui_wm_term_mux_split(m, id, CTUI_WM_TERM_STACK, 0.5);
    return 1;
  }
  if (strcmp(name, "55/27.5") == 0) {
    made[0] = ctui_wm_term_mux_split(m, id, CTUI_WM_TERM_SIDE, 1.0 / 3);
    return 1;
  }
  if (strcmp(name, "quad") == 0) {
    made[0] = ctui_wm_term_mux_split(m, id, CTUI_WM_TERM_SIDE, 0.5);
    made[1] = ctui_wm_term_mux_split(m, id, CTUI_WM_TERM_STACK, 0.5);
    made[2] = ctui_wm_term_mux_split(m, made[0]->id, CTUI_WM_TERM_STACK, 0.5);
    return 3;
  }
  return -1;
}

static void free_inner(CTUI_WM_TERM_NODE *n) {
  if (n->split == CTUI_WM_TERM_LEAF) {
    n->up = NULL;
    return;
  }
  free_inner(n->kid[0]);
  free_inner(n->kid[1]);
  free(n);
}

int ctui_wm_term_mux_arrange(CTUI_WM_TERM_MUX *m, const char *name,
                             CTUI_WM_TERM_PANE **made, int cap) {
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(m);
  if (!t) {
    return -1;
  }
  int n = collect(t->root, NULL, 0, 0);
  /* at most 4 cells of the preset's own (quad) */
  int total = n > 4 ? n : 4;
  CTUI_WM_MUX_CELL *cells = malloc((size_t)total * sizeof *cells);
  double bias;
  total = ctui_wm_mux_arrange_plan(name, n, cells, total, &bias);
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
  collect(t->root, leaf, n, 0);
  for (int i = 0; i < n; i++) {
    if (leaf[i]->pane.id == t->focus) {
      CTUI_WM_TERM_NODE *f = leaf[i];
      memmove(&leaf[1], &leaf[0], (size_t)i * sizeof *leaf);
      leaf[0] = f;
      break;
    }
  }
  free_inner(t->root);
  int made_n = 0;
  for (int i = n; i < total; i++) {
    leaf[i] = leaf_new(m, leaf[0]->pane.cwd);
    if (made && made_n < cap) {
      made[made_n] = &leaf[i]->pane;
    }
    made_n++;
  }
  t->root = leaf[0];
  int first_of_anchor = 1;
  /* past the preset's cells: one above the other in its last, evenly --
   * the chain's k-th split keeps 1/(stack - k) for its upper part */
  int stack = total - own + 1;
  for (int i = 1; i < total; i++) {
    int p = cells[i].parent;
    double share = 0.5;
    if (p == 0 && first_of_anchor) {
      share = bias > 0 ? 1.0 - bias / 100 : 0.5;
      first_of_anchor = 0;
    }
    if (i >= own) {
      int k = p - (own - 1);
      share = 1.0 - 1.0 / (stack - k);
    }
    split_leaf(t, leaf[p], leaf[i],
               cells[i].horizontal ? CTUI_WM_TERM_SIDE : CTUI_WM_TERM_STACK,
               share);
  }
  free(leaf);
  free(cells);
  free(t->panes_layout);
  t->panes_layout = strdup(name);
  return made_n;
}

int ctui_wm_term_mux_unsplit(CTUI_WM_TERM_MUX *m, int tab_id) {
  int ti = ctui_wm_term_mux_tab_index(m, tab_id);
  if (ti < 0 || m->tabs[ti]->root->split == CTUI_WM_TERM_LEAF) {
    return -1;
  }
  CTUI_WM_TERM_TAB *t = m->tabs[ti];
  int n = collect(t->root, NULL, 0, 0);
  CTUI_WM_TERM_NODE **leaf = malloc((size_t)n * sizeof *leaf);
  collect(t->root, leaf, n, 0);
  for (int i = 1; i < n; i++) {
    detach(t, leaf[i]);
    CTUI_WM_TERM_TAB *nt = tab_insert(m, ti + i, leaf[i]);
    nt->groups = groups_dup(t->groups, t->depth);
    nt->depth = t->depth;
    nt->seen = leaf[i]->pane.seen;
  }
  free(leaf);
  /* the first pane stays: the focus with it */
  t->focus = t->root->pane.id;
  touch(m, ti, t->root);
  return 0;
}

/* --- the header and names --- */

static void set_str(char **at, const char *s) {
  char *v = strdup(s ? s : "");
  free(*at);
  *at = v;
}

void ctui_wm_term_mux_set_panes(CTUI_WM_TERM_TAB *t, const char *layout,
                                int folded, const char *name) {
  if (layout) {
    set_str(&t->panes_layout, layout);
  }
  if (name) {
    set_str(&t->panes_name, name);
  }
  t->panes_folded = folded < 0 ? !t->panes_folded : folded;
}

void ctui_wm_term_mux_rename_tab(CTUI_WM_TERM_TAB *t, const char *name) {
  if (t->root->split != CTUI_WM_TERM_LEAF) {
    set_str(&t->panes_name, name);
    return;
  }
  free(t->name);
  t->name = name && *name ? strdup(name) : NULL;
}

void ctui_wm_term_mux_set_title(CTUI_WM_TERM_PANE *p, const char *title) {
  char *v = dup_or_null(title);
  free(p->title);
  p->title = v;
}

/* --- groups --- */

void ctui_wm_term_mux_view(const CTUI_WM_TERM_MUX *m, CTUI_WM_MUX *out) {
  memset(out, 0, sizeof *out);
  out->tab_count = m->tab_count;
  out->tabs =
      calloc((size_t)(m->tab_count ? m->tab_count : 1), sizeof *out->tabs);
  out->focused = 1;
  for (int i = 0; i < m->tab_count; i++) {
    const CTUI_WM_TERM_TAB *t = m->tabs[i];
    CTUI_WM_MUX_TAB *v = &out->tabs[i];
    int n = collect(t->root, NULL, 0, 0);
    CTUI_WM_TERM_NODE **leaf = malloc((size_t)n * sizeof *leaf);
    collect(t->root, leaf, n, 0);
    v->id = t->id;
    v->is_active = i == m->active;
    v->title = strdup(ctui_wm_term_mux_tab_label(t));
    /* the strip is ctui-term's own: every tab has one, where it belongs
     * (the planners only act on tabs with a strip) */
    v->strip = -1;
    v->strips = 1;
    v->strip_top = 1;
    v->last = t->focus;
    v->windows = calloc((size_t)n, sizeof *v->windows);
    v->window_count = n;
    for (int j = 0; j < n; j++) {
      const CTUI_WM_TERM_PANE *p = &leaf[j]->pane;
      v->windows[j] =
          (CTUI_WM_MUX_WINDOW){.id = p->id,
                               .is_focused = v->is_active && p->id == t->focus,
                               .title = strdup(p->title ? p->title : ""),
                               .cwd = dup_or_null(p->cwd)};
    }
    free(leaf);
    v->groups = groups_dup(t->groups, t->depth);
    v->depth = t->depth;
    v->panes = n;
    v->focused_at = t->seen;
    v->panes_folded = t->panes_folded;
    v->panes_layout = strdup(t->panes_layout);
    v->panes_name = strdup(t->panes_name);
  }
}

/* tabs [a0, b1) rotated so [a1, b1) comes first; the active tab kept */
static void rotate(CTUI_WM_TERM_MUX *m, int a0, int a1, int b1) {
  CTUI_WM_TERM_TAB *act = ctui_wm_term_mux_active(m);
  int la = a1 - a0, lb = b1 - a1;
  CTUI_WM_TERM_TAB **tmp = malloc((size_t)la * sizeof *tmp);
  memcpy(tmp, &m->tabs[a0], (size_t)la * sizeof *tmp);
  memmove(&m->tabs[a0], &m->tabs[a1], (size_t)lb * sizeof *tmp);
  memcpy(&m->tabs[a0 + lb], tmp, (size_t)la * sizeof *tmp);
  free(tmp);
  m->active = act ? ctui_wm_term_mux_tab_index(m, act->id) : -1;
}

int ctui_wm_term_mux_regroup(CTUI_WM_TERM_MUX *m,
                             const CTUI_WM_MUX_REGROUP *r) {
  if (r->count != m->tab_count) {
    return -1;
  }
  for (int i = 0; i < r->count; i++) {
    CTUI_WM_TERM_TAB *t = m->tabs[i];
    ctui_wm_mux_groups_free(t->groups, t->depth);
    t->groups = groups_dup(r->paths[i], r->depths[i]);
    t->depth = r->depths[i];
  }
  int a = m->active;
  if (r->move > 0 && a >= 0 && a + r->move < m->tab_count) {
    rotate(m, a, a + 1, a + 1 + r->move);
  }
  return 0;
}

int ctui_wm_term_mux_move_runs(CTUI_WM_TERM_MUX *m, int a0, int a1, int b1) {
  if (a0 < 0 || a0 >= a1 || a1 >= b1 || b1 > m->tab_count) {
    return -1;
  }
  rotate(m, a0, a1, b1);
  return 0;
}

typedef int (*PLANNER)(const CTUI_WM_MUX *mux, int id, int arg,
                       const char *name, CTUI_WM_MUX_REGROUP *r);

/* a plan on a view, written back */
static int plan_and_apply(CTUI_WM_TERM_MUX *m, PLANNER plan, int id, int arg,
                          const char *name) {
  CTUI_WM_MUX v;
  CTUI_WM_MUX_REGROUP r;
  ctui_wm_term_mux_view(m, &v);
  int rc = plan(&v, id, arg, name, &r);
  ctui_wm_mux_free(&v);
  if (rc != 0) {
    return -1;
  }
  rc = ctui_wm_term_mux_regroup(m, &r);
  ctui_wm_mux_regroup_free(&r);
  return rc;
}

static int p_group_left(const CTUI_WM_MUX *v, int id, int arg, const char *name,
                        CTUI_WM_MUX_REGROUP *r) {
  (void)id;
  (void)arg;
  (void)name;
  return ctui_wm_mux_plan_group_left(v, r);
}

static int p_ungroup(const CTUI_WM_MUX *v, int id, int arg, const char *name,
                     CTUI_WM_MUX_REGROUP *r) {
  (void)id;
  (void)arg;
  (void)name;
  return ctui_wm_mux_plan_ungroup(v, r);
}

static int p_fold(const CTUI_WM_MUX *v, int id, int arg, const char *name,
                  CTUI_WM_MUX_REGROUP *r) {
  (void)name;
  return ctui_wm_mux_plan_fold(v, id, arg, r);
}

static int p_dissolve(const CTUI_WM_MUX *v, int id, int arg, const char *name,
                      CTUI_WM_MUX_REGROUP *r) {
  (void)arg;
  (void)name;
  return ctui_wm_mux_plan_dissolve(v, id, r);
}

static int p_rename(const CTUI_WM_MUX *v, int id, int arg, const char *name,
                    CTUI_WM_MUX_REGROUP *r) {
  (void)arg;
  return ctui_wm_mux_plan_rename(v, id, name, r);
}

int ctui_wm_term_mux_group_left(CTUI_WM_TERM_MUX *m) {
  return plan_and_apply(m, p_group_left, 0, 0, NULL);
}

int ctui_wm_term_mux_ungroup(CTUI_WM_TERM_MUX *m) {
  return plan_and_apply(m, p_ungroup, 0, 0, NULL);
}

int ctui_wm_term_mux_fold(CTUI_WM_TERM_MUX *m, int group_id, int fold) {
  return plan_and_apply(m, p_fold, group_id, fold, NULL);
}

int ctui_wm_term_mux_dissolve(CTUI_WM_TERM_MUX *m, int group_id) {
  return plan_and_apply(m, p_dissolve, group_id, 0, NULL);
}

int ctui_wm_term_mux_rename_group(CTUI_WM_TERM_MUX *m, int group_id,
                                  const char *name) {
  return plan_and_apply(m, p_rename, group_id, 0, name);
}

int ctui_wm_term_mux_move_group(CTUI_WM_TERM_MUX *m, int group_id, int dir) {
  CTUI_WM_MUX v;
  int a0, a1, b1;
  ctui_wm_term_mux_view(m, &v);
  int rc = ctui_wm_mux_plan_move_group(&v, group_id, dir, &a0, &a1, &b1);
  ctui_wm_mux_free(&v);
  return rc != 0 ? -1 : ctui_wm_term_mux_move_runs(m, a0, a1, b1);
}

int ctui_wm_term_mux_move_tab(CTUI_WM_TERM_MUX *m, int tab_id, int dir) {
  CTUI_WM_MUX v;
  int a0, a1, b1;
  ctui_wm_term_mux_view(m, &v);
  int rc = ctui_wm_mux_plan_move_tab(&v, tab_id, dir, &a0, &a1, &b1);
  ctui_wm_mux_free(&v);
  return rc != 0 ? -1 : ctui_wm_term_mux_move_runs(m, a0, a1, b1);
}

int ctui_wm_term_mux_goto_group(CTUI_WM_TERM_MUX *m, int group_id) {
  CTUI_WM_MUX v;
  ctui_wm_term_mux_view(m, &v);
  const CTUI_WM_MUX_TAB *t = ctui_wm_mux_group_target(&v, group_id);
  int id = t ? t->id : 0;
  ctui_wm_mux_free(&v);
  return id ? ctui_wm_term_mux_focus_tab(m, id) : -1;
}
