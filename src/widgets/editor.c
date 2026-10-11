/* The multi-line editor (editor.h): the text, its drawn rows, keys, the
 * mouse, undo */
#include "widgets/editor.h"

#include <stdlib.h>
#include <string.h>

#define TAB_SPACES 4
#define UNDO_MAX 200
#define MAX_DEFAULT (1u << 20)

struct CTUI_WM_EDITOR_UNDO {
  char *text;
  size_t len, cursor;
};

enum { RUN_NONE, RUN_TYPE, RUN_DELETE };

static size_t limit(const CTUI_WM_EDITOR *e) {
  return e->max ? e->max : MAX_DEFAULT;
}

void ctui_wm_editor_init(CTUI_WM_EDITOR *e, const CTUI_STYLE *style) {
  memset(e, 0, sizeof *e);
  e->style = style;
  e->goal = -1;
  e->width = 80;
  e->gen = 1;
}

static void stack_clear(struct CTUI_WM_EDITOR_UNDO *v, int *n) {
  for (int i = 0; i < *n; i++) {
    free(v[i].text);
  }
  *n = 0;
}

void ctui_wm_editor_free(CTUI_WM_EDITOR *e) {
  stack_clear(e->undo, &e->nundo);
  stack_clear(e->redo, &e->nredo);
  free(e->undo);
  free(e->redo);
  free(e->text);
  if (e->row != &e->row0) {
    free(e->row);
  }
  memset(e, 0, sizeof *e);
}

/* s (n bytes) as the editor takes text: CRs and control bytes but '\n'
 * dropped, tabs as spaces. A new string (its length in *out), or NULL */
static char *clean(const char *s, size_t n, size_t *out) {
  size_t tabs = 0;
  for (size_t i = 0; i < n; i++) {
    tabs += s[i] == '\t';
  }
  char *c = malloc(n + tabs * (TAB_SPACES - 1) + 1);
  if (!c) {
    return NULL;
  }
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char b = (unsigned char)s[i];
    if (b == '\t') {
      memset(c + o, ' ', TAB_SPACES);
      o += TAB_SPACES;
    } else if (b == '\n' || (b >= 0x20 && b != 0x7f)) {
      c[o++] = (char)b;
    }
  }
  c[o] = '\0';
  *out = o;
  return c;
}

static int reserve(CTUI_WM_EDITOR *e, size_t need) {
  if (need + 1 <= e->cap) {
    return 0;
  }
  size_t cap = e->cap ? e->cap : 256;
  while (cap < need + 1) {
    cap *= 2;
  }
  char *t = realloc(e->text, cap);
  if (!t) {
    return -1;
  }
  if (!e->text) { /* the first buffer: empty */
    t[0] = '\0';
    e->len = 0;
  }
  e->text = t;
  e->cap = cap;
  return 0;
}

static void touched(CTUI_WM_EDITOR *e) {
  e->gen++;
  e->changed = 1;
  e->follow = 1;
}

/* [a, b) replaced with s (n clean bytes): 0, or -1 (memory, the limit) */
static int splice(CTUI_WM_EDITOR *e, size_t a, size_t b, const char *s,
                  size_t n) {
  if (e->len - (b - a) + n > limit(e) || reserve(e, e->len - (b - a) + n)) {
    return -1;
  }
  memmove(e->text + a + n, e->text + b, e->len - b + 1);
  memcpy(e->text + a, s, n);
  e->len = e->len - (b - a) + n;
  touched(e);
  return 0;
}

/* --- undo --- */

static int push(struct CTUI_WM_EDITOR_UNDO **v, int *n, int *cap,
                struct CTUI_WM_EDITOR_UNDO u) {
  if (*n == UNDO_MAX) { /* the oldest goes */
    free((*v)[0].text);
    memmove(*v, *v + 1, (size_t)(*n - 1) * sizeof **v);
    (*n)--;
  }
  if (*n == *cap) {
    int c = *cap ? *cap * 2 : 16;
    struct CTUI_WM_EDITOR_UNDO *nv = realloc(*v, (size_t)c * sizeof *nv);
    if (!nv) {
      free(u.text);
      return -1;
    }
    *v = nv;
    *cap = c;
  }
  (*v)[(*n)++] = u;
  return 0;
}

static struct CTUI_WM_EDITOR_UNDO snapshot(const CTUI_WM_EDITOR *e) {
  struct CTUI_WM_EDITOR_UNDO u = {malloc(e->len + 1), e->len, e->cursor};
  if (u.text) {
    memcpy(u.text, ctui_wm_editor_text(e), e->len + 1);
  }
  return u;
}

/* the state before an edit of kind run kept for undo, unless it goes on
 * the edit before it (typing on, deleting on) */
static void save(CTUI_WM_EDITOR *e, int run) {
  if (run != RUN_NONE && run == e->run) {
    return;
  }
  struct CTUI_WM_EDITOR_UNDO u = snapshot(e);
  if (u.text) {
    push(&e->undo, &e->nundo, &e->undo_cap, u);
  }
  stack_clear(e->redo, &e->nredo);
  e->run = run;
}

static void restore(CTUI_WM_EDITOR *e, struct CTUI_WM_EDITOR_UNDO u) {
  free(e->text);
  e->text = u.text;
  e->len = u.len;
  e->cap = u.len + 1;
  e->cursor = e->anchor = u.cursor <= u.len ? u.cursor : u.len;
  e->goal = -1;
  e->run = RUN_NONE;
  touched(e);
}

static int step(CTUI_WM_EDITOR *e, struct CTUI_WM_EDITOR_UNDO **from, int *nf,
                struct CTUI_WM_EDITOR_UNDO **to, int *nt, int *tcap) {
  if (*nf == 0) {
    return 0;
  }
  struct CTUI_WM_EDITOR_UNDO now = snapshot(e);
  if (!now.text || push(to, nt, tcap, now) != 0) {
    return 0;
  }
  restore(e, (*from)[--*nf]);
  return 1;
}

int ctui_wm_editor_undo(CTUI_WM_EDITOR *e) {
  return step(e, &e->undo, &e->nundo, &e->redo, &e->nredo, &e->redo_cap);
}

int ctui_wm_editor_redo(CTUI_WM_EDITOR *e) {
  return step(e, &e->redo, &e->nredo, &e->undo, &e->nundo, &e->undo_cap);
}

int ctui_wm_editor_set(CTUI_WM_EDITOR *e, const char *text, size_t cursor) {
  size_t n;
  char *c = clean(text, strlen(text), &n);
  if (!c || n > limit(e)) {
    free(c);
    return -1;
  }
  free(e->text);
  e->text = c;
  e->len = n;
  e->cap = n + 1;
  e->cursor = e->anchor = cursor <= n ? cursor : n;
  e->goal = -1;
  e->top = 0;
  e->run = RUN_NONE;
  stack_clear(e->undo, &e->nundo);
  stack_clear(e->redo, &e->nredo);
  touched(e);
  return 0;
}

/* --- the drawn rows --- */

static size_t cluster(const CTUI_WM_EDITOR *e, size_t i, int *w) {
  int cw = 0;
  size_t k = ctui_utf8_cluster(e->text + i, e->len - i, NULL, &cw);
  if (w) {
    *w = cw;
  }
  return k ? k : 1;
}

static int span_width(const CTUI_WM_EDITOR *e, size_t a, size_t b) {
  int c = 0;
  while (a < b) {
    int w;
    a += cluster(e, a, &w);
    c += w;
  }
  return c;
}

static void add_row(CTUI_WM_EDITOR *e, size_t at) {
  if (e->row == &e->row0) {
    e->row = NULL;
    e->rows_cap = 0;
  }
  if (!e->row || e->nrows == e->rows_cap) {
    int c = e->row && e->rows_cap ? e->rows_cap * 2 : 64;
    size_t *r = realloc(e->row, (size_t)c * sizeof *r);
    if (!r) {
      return; /* the rows so far: a draw short of the rest */
    }
    e->row = r;
    e->rows_cap = c;
  }
  e->row[e->nrows++] = at;
}

static void layout(CTUI_WM_EDITOR *e) {
  if (e->row && e->rows_gen == e->gen && e->rows_width == e->width) {
    return;
  }
  int w = e->width > 0 ? e->width : 1;
  e->nrows = 0;
  add_row(e, 0);
  const char *t = ctui_wm_editor_text(e);
  size_t i = 0, start = 0, brk = 0;
  int col = 0;
  while (i < e->len) {
    if (t[i] == '\n') {
      i++;
      add_row(e, i);
      start = i;
      brk = 0;
      col = 0;
      continue;
    }
    int cw;
    size_t k = cluster(e, i, &cw);
    if (t[i] == ' ') { /* blanks hang past the edge; a break may follow */
      i += k;
      col += cw;
      brk = i;
      continue;
    }
    if (col > 0 && col + cw > w) {
      size_t at = brk > start ? brk : i;
      add_row(e, at);
      start = at;
      brk = 0;
      col = span_width(e, at, i);
      continue;
    }
    col += cw;
    i += k;
  }
  if (e->nrows == 0) { /* out of memory at the first: one row */
    free(e->row);
    e->row0 = 0;
    e->row = &e->row0;
    e->rows_cap = 0;
    e->nrows = 1;
  }
  e->rows_gen = e->gen;
  e->rows_width = e->width;
}

/* the drawn row pos is on */
static int row_of(CTUI_WM_EDITOR *e, size_t pos) {
  layout(e);
  int lo = 0, hi = e->nrows - 1;
  while (lo < hi) {
    int mid = (lo + hi + 1) / 2;
    if (e->row[mid] <= pos) {
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }
  return lo;
}

/* where the glyph before pos starts */
static size_t prev_boundary(CTUI_WM_EDITOR *e, size_t pos) {
  if (pos == 0) {
    return 0;
  }
  if (e->text[pos - 1] == '\n') {
    return pos - 1;
  }
  size_t i = e->row[row_of(e, pos - 1)], last = i;
  while (i < pos) {
    last = i;
    i += cluster(e, i, NULL);
  }
  return last;
}

static size_t next_boundary(CTUI_WM_EDITOR *e, size_t pos) {
  if (pos >= e->len) {
    return e->len;
  }
  return e->text[pos] == '\n' ? pos + 1 : pos + cluster(e, pos, NULL);
}

/* the furthest the cursor goes on row r: before its '\n', before the last
 * glyph of a wrapped one (its end is the next row's start), the end */
static size_t row_end(CTUI_WM_EDITOR *e, int r) {
  layout(e);
  if (r >= e->nrows - 1) {
    return e->len;
  }
  size_t next = e->row[r + 1];
  if (next > 0 && e->text[next - 1] == '\n') {
    return next - 1;
  }
  size_t p = prev_boundary(e, next);
  return p > e->row[r] ? p : e->row[r];
}

static int col_of(CTUI_WM_EDITOR *e, size_t pos) {
  return span_width(e, e->row[row_of(e, pos)], pos);
}

/* the place on row r nearest col (before a glyph col falls inside) */
static size_t pos_at(CTUI_WM_EDITOR *e, int r, int col) {
  layout(e);
  r = r < 0 ? 0 : r >= e->nrows ? e->nrows - 1 : r;
  size_t i = e->row[r], end = row_end(e, r);
  int c = 0;
  while (i < end) {
    int w;
    size_t k = cluster(e, i, &w);
    if (c + w > col) {
      break;
    }
    c += w;
    i += k;
  }
  return i;
}

void ctui_wm_editor_where(CTUI_WM_EDITOR *e, int *row, int *col) {
  *row = row_of(e, e->cursor);
  *col = col_of(e, e->cursor);
}

/* --- editing --- */

static int blank(char c) { return c == ' ' || c == '\n'; }

static size_t next_word(const CTUI_WM_EDITOR *e, size_t p) {
  while (p < e->len && blank(e->text[p])) {
    p++;
  }
  while (p < e->len && !blank(e->text[p])) {
    p++;
  }
  return p;
}

static size_t prev_word(const CTUI_WM_EDITOR *e, size_t p) {
  while (p > 0 && blank(e->text[p - 1])) {
    p--;
  }
  while (p > 0 && !blank(e->text[p - 1])) {
    p--;
  }
  return p;
}

static void sel(const CTUI_WM_EDITOR *e, size_t *a, size_t *b) {
  *a = e->cursor < e->anchor ? e->cursor : e->anchor;
  *b = e->cursor < e->anchor ? e->anchor : e->cursor;
}

/* [a, b) deleted as an edit of kind run */
static int cut(CTUI_WM_EDITOR *e, size_t a, size_t b, int run) {
  if (a >= b) {
    return 0;
  }
  save(e, run);
  splice(e, a, b, "", 0);
  e->cursor = e->anchor = a;
  e->goal = -1;
  return 1;
}

int ctui_wm_editor_delete_selection(CTUI_WM_EDITOR *e) {
  size_t a, b;
  sel(e, &a, &b);
  return cut(e, a, b, RUN_NONE);
}

char *ctui_wm_editor_selection(const CTUI_WM_EDITOR *e, size_t *n) {
  size_t a, b;
  sel(e, &a, &b);
  if (a == b) {
    return NULL;
  }
  char *s = malloc(b - a + 1);
  if (s) {
    memcpy(s, e->text + a, b - a);
    s[b - a] = '\0';
    *n = b - a;
  }
  return s;
}

/* s (clean, n bytes) over the selection or at the cursor as run */
static int put(CTUI_WM_EDITOR *e, const char *s, size_t n, int run) {
  size_t a, b;
  sel(e, &a, &b);
  if (a != b) {
    run = RUN_NONE; /* replacing a selection is an undo step of its own */
  }
  if (e->len - (b - a) + n > limit(e)) {
    return 0;
  }
  save(e, run);
  if (splice(e, a, b, s, n) != 0) {
    return 0;
  }
  e->cursor = e->anchor = a + n;
  e->goal = -1;
  return 1;
}

int ctui_wm_editor_insert(CTUI_WM_EDITOR *e, const char *s, size_t n) {
  size_t cn;
  char *c = clean(s, n, &cn);
  if (!c) {
    return 0;
  }
  int r = cn || e->cursor != e->anchor ? put(e, c, cn, RUN_NONE) : 0;
  free(c);
  e->run = RUN_NONE;
  return r;
}

/* the cursor to pos, the selection kept (extend) or dropped */
static int move(CTUI_WM_EDITOR *e, size_t pos, int extend, int keep_goal) {
  e->cursor = pos;
  if (!extend) {
    e->anchor = pos;
  }
  if (!keep_goal) {
    e->goal = -1;
  }
  e->run = RUN_NONE;
  e->follow = 1;
  return 1;
}

static int vertical(CTUI_WM_EDITOR *e, int by, int extend) {
  int r = row_of(e, e->cursor);
  if (e->goal < 0) {
    e->goal = col_of(e, e->cursor);
  }
  int to = r + by;
  if (to < 0) {
    return move(e, 0, extend, 1);
  }
  if (to >= e->nrows) {
    return move(e, e->len, extend, 1);
  }
  return move(e, pos_at(e, to, e->goal), extend, 1);
}

static int char_key(CTUI_WM_EDITOR *e, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  uint32_t ch = kp->ch;
  int ctrl = kp->mods & CTUI_MOD_CTRL;
  size_t a, b;
  sel(e, &a, &b);
  switch (ch) {
  case 0x7f:
  case 0x08:
    if (a != b) {
      return cut(e, a, b, RUN_NONE);
    }
    return cut(e,
               kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT)
                   ? prev_word(e, e->cursor)
                   : prev_boundary(e, e->cursor),
               e->cursor, RUN_DELETE);
  case 0x17: /* ctrl+w */
    return a != b ? cut(e, a, b, RUN_NONE)
                  : cut(e, prev_word(e, e->cursor), e->cursor, RUN_NONE);
  case 0x0b: { /* ctrl+k: to the line's end, or the line break */
    const char *nl = memchr(e->text + e->cursor, '\n', e->len - e->cursor);
    size_t end = nl ? (size_t)(nl - e->text) : e->len;
    return cut(e, e->cursor, end > e->cursor ? end : end + (nl != NULL),
               RUN_NONE);
  }
  case 0x01: /* ctrl+a */
    e->anchor = 0;
    e->cursor = e->len;
    e->run = RUN_NONE;
    return 1;
  case 0x1a: /* ctrl+z, ctrl+shift+z */
    return kp->mods & CTUI_MOD_SHIFT ? ctui_wm_editor_redo(e)
                                     : ctui_wm_editor_undo(e);
  case 0x19: /* ctrl+y */
    return ctui_wm_editor_redo(e);
  default:
    break;
  }
  if (ch < 0x20 || ch == 0x7f || ctrl || (kp->mods & CTUI_MOD_ALT)) {
    return 0;
  }
  char u[8];
  size_t n = (size_t)ctui_utf8_encode(ch, u);
  return put(e, u, n, ch == ' ' ? RUN_NONE : RUN_TYPE);
}

int ctui_wm_editor_key(CTUI_WM_EDITOR *e, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (!e->text && reserve(e, 0) != 0) {
    return 0;
  }
  layout(e);
  int shift = kp->mods & CTUI_MOD_SHIFT;
  int ctrl = kp->mods & CTUI_MOD_CTRL;
  int page = e->page > 1 ? e->page - 1 : 1;
  size_t a, b;
  sel(e, &a, &b);
  switch (kp->type) {
  case CTUI_KEY_LEFT:
    if (a != b && !shift) {
      return move(e, a, 0, 0);
    }
    return move(e, ctrl ? prev_word(e, e->cursor) : prev_boundary(e, e->cursor),
                shift, 0);
  case CTUI_KEY_RIGHT:
    if (a != b && !shift) {
      return move(e, b, 0, 0);
    }
    return move(e, ctrl ? next_word(e, e->cursor) : next_boundary(e, e->cursor),
                shift, 0);
  case CTUI_KEY_UP:
    return vertical(e, -1, shift);
  case CTUI_KEY_DOWN:
    return vertical(e, 1, shift);
  case CTUI_KEY_PGUP:
    e->top = e->top > page ? e->top - page : 0;
    return vertical(e, -page, shift);
  case CTUI_KEY_PGDN:
    e->top += page;
    return vertical(e, page, shift);
  case CTUI_KEY_HOME:
    return move(e, ctrl ? 0 : e->row[row_of(e, e->cursor)], shift, 0);
  case CTUI_KEY_END:
    return move(e, ctrl ? e->len : row_end(e, row_of(e, e->cursor)), shift, 0);
  case CTUI_KEY_DELETE:
    if (a != b) {
      return cut(e, a, b, RUN_NONE);
    }
    return cut(e, e->cursor,
               ctrl ? next_word(e, e->cursor) : next_boundary(e, e->cursor),
               RUN_NONE);
  case CTUI_KEY_ENTER:
    if (ctrl || (kp->mods & CTUI_MOD_ALT)) {
      return 0; /* the caller's (send, say) */
    }
    return put(e, "\n", 1, RUN_NONE);
  case CTUI_KEY_CHAR:
    return char_key(e, kp);
  default:
    return 0;
  }
}

/* --- the mouse and drawing --- */

static void clamp_top(CTUI_WM_EDITOR *e) {
  int max = e->nrows - (e->page > 0 ? e->page : 1);
  e->top = e->top > max ? max : e->top;
  e->top = e->top < 0 ? 0 : e->top;
}

int ctui_wm_editor_mouse(CTUI_WM_EDITOR *e, const CTUI_WIDGET *self,
                         const CTUI_MOUSE_EVENT_DATA *m) {
  if (!e->text && reserve(e, 0) != 0) {
    return 0;
  }
  layout(e);
  if (e->bar_shown) {
    int to = ctui_scrollbar_mouse(&e->bar, self, 0, self->w - 1, e->page,
                                  e->nrows, e->page, e->top, m);
    if (to >= 0) {
      e->top = to;
      clamp_top(e);
      e->follow = 0;
      return 1;
    }
  }
  int r = e->top + m->row - self->y;
  int c = m->col - self->x;
  if (e->dragging && m->action == CTUI_MOUSE_MOTION && m->button < 0) {
    e->dragging = 0; /* its release went somewhere else */
  }
  if (ctui_widget_contains(self, m->row, m->col) &&
      m->col < self->x + self->w - (e->bar_shown ? 1 : 0)) {
    ctui_pointer_shape("text");
  }
  if (e->dragging) {
    if (m->action == CTUI_MOUSE_MOTION) {
      if (m->row < self->y && e->top > 0) {
        e->top--;
      } else if (m->row >= self->y + self->h && e->top + e->page < e->nrows) {
        e->top++;
      }
      e->cursor = pos_at(e, r, c);
      e->goal = -1;
      return 1;
    }
    if (m->action == CTUI_MOUSE_RELEASE) {
      e->dragging = 0;
      return 0;
    }
  }
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    e->top += m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
    clamp_top(e);
    e->follow = 0;
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  move(e, pos_at(e, r, c), (m->mods & CTUI_MOD_SHIFT) != 0, 0);
  e->dragging = 1;
  return 1;
}

void ctui_wm_editor_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_EDITOR *e = self->widget_data;
  const CTUI_STYLE *st = ctui_style_of(e->style);
  if (self->w <= 0 || self->h <= 0 || (!e->text && reserve(e, 0) != 0)) {
    return;
  }
  e->page = self->h;
  /* the bar's column first, the rows at what's left */
  e->width = self->w;
  layout(e);
  e->bar_shown = self->w > 1 && ctui_scrollbar_wanted(st, e->nrows, self->h);
  if (e->bar_shown) {
    e->width = self->w - 1;
    layout(e);
  }
  int cr = row_of(e, e->cursor);
  if (e->follow) {
    if (cr < e->top) {
      e->top = cr;
    } else if (cr >= e->top + self->h) {
      e->top = cr - self->h + 1;
    }
    e->follow = 0;
  }
  clamp_top(e);
  if (e->len == 0 && e->placeholder && !e->focused) {
    ctui_widget_puts_cut(self, comp, 0, 0, e->placeholder, e->width, st->dim_fg,
                         st->bg);
  }
  size_t a, b;
  sel(e, &a, &b);
  for (int y = 0; y < self->h && e->top + y < e->nrows; y++) {
    int r = e->top + y;
    size_t i = e->row[r];
    size_t end = r + 1 < e->nrows ? e->row[r + 1] : e->len;
    int x = 0;
    while (i < end && e->text[i] != '\n') {
      uint32_t ch;
      int w = 0;
      size_t k = ctui_utf8_cluster(e->text + i, e->len - i, &ch, &w);
      k = k ? k : 1;
      if (x + w > e->width) {
        break; /* a hanging blank past the edge */
      }
      int here = e->focused && i == e->cursor;
      int in = i >= a && i < b;
      if (w > 0) {
        ctui_widget_putc(self, comp, y, x, ch,
                         here ? st->bg
                         : in ? st->sel_fg
                              : st->fg,
                         here ? st->fg
                         : in ? st->sel_bg
                              : st->bg);
      }
      x += w;
      i += k;
    }
    /* the cursor past the row's last glyph (a line's end, the text's) or
     * on its '\n' (a selected line break shows as one cell) */
    if (x < e->width) {
      int here = e->focused && e->cursor >= i && e->cursor <= end &&
                 row_of(e, e->cursor) == r;
      int in = i < e->len && e->text[i] == '\n' && i >= a && i < b;
      if (here || in) {
        ctui_widget_putc(self, comp, y, x, ' ', here ? st->bg : st->sel_fg,
                         here ? st->fg : st->sel_bg);
      }
    } else if (e->focused && cr == r && e->cursor >= i) {
      /* on a hanging blank: shown on the last column */
      ctui_widget_putc(self, comp, y, e->width - 1, ' ', st->bg, st->fg);
    }
  }
  if (e->bar_shown) {
    ctui_scrollbar_render(self, comp, st, 0, self->w - 1, self->h, e->nrows,
                          self->h, e->top);
  }
}
