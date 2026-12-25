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

static size_t limit(const CTUI_WM_EDITOR *editor) {
  return editor->max ? editor->max : MAX_DEFAULT;
}

void ctui_wm_editor_init(CTUI_WM_EDITOR *editor, const CTUI_STYLE *style) {
  memset(editor, 0, sizeof *editor);
  editor->style = style;
  editor->goal = -1;
  editor->width = 80;
  editor->gen = 1;
}

static void stack_clear(struct CTUI_WM_EDITOR_UNDO *undo, int *count) {
  for (int i = 0; i < *count; i++) {
    free(undo[i].text);
  }

  *count = 0;
}

void ctui_wm_editor_free(CTUI_WM_EDITOR *editor) {
  stack_clear(editor->undo, &editor->nundo);
  stack_clear(editor->redo, &editor->nredo);
  free(editor->undo);
  free(editor->redo);
  free(editor->text);

  if (editor->row != &editor->row0) {
    free(editor->row);
  }

  memset(editor, 0, sizeof *editor);
}

/* `text` (`len` bytes) as the editor takes text: CRs and control bytes but '\n'
 * dropped, tabs as spaces. A new string (its length in *out), or NULL */
static char *clean(const char *text, size_t len, size_t *out) {
  size_t tabs = 0;
  for (size_t i = 0; i < len; i++) {
    tabs += text[i] == '\t';
  }

  char *buf = malloc(len + tabs * (TAB_SPACES - 1) + 1);
  if (!buf) {
    return NULL;
  }

  size_t off = 0;
  for (size_t i = 0; i < len; i++) {
    unsigned char byte = (unsigned char)text[i];
    if (byte == '\t') {
      memset(buf + off, ' ', TAB_SPACES);
      off += TAB_SPACES;
    }

    else if (byte == '\n' || (byte >= 0x20 && byte != 0x7f)) {
      buf[off++] = (char)byte;
    }
  }

  buf[off] = '\0';
  *out = off;
  return buf;
}

static int reserve(CTUI_WM_EDITOR *editor, size_t need) {
  if (need + 1 <= editor->cap) {
    return 0;
  }

  size_t cap = editor->cap ? editor->cap : 256;
  while (cap < need + 1) {
    cap *= 2;
  }

  char *buf = realloc(editor->text, cap);
  if (!buf) {
    return -1;
  }

  if (!editor->text) {
    /* the first buffer: empty */
    buf[0] = '\0';
    editor->len = 0;
  }

  editor->text = buf;
  editor->cap = cap;
  return 0;
}

static void touched(CTUI_WM_EDITOR *editor) {
  editor->gen++;
  editor->changed = 1;
  editor->follow = 1;
}

/* [a, b) replaced with `text` (`text_len` clean bytes): 0, or -1 (memory, the
 * limit) */
static int splice(CTUI_WM_EDITOR *editor, size_t a, size_t b, const char *text,
                  size_t text_len) {
  if (editor->len - (b - a) + text_len > limit(editor) ||
      reserve(editor, editor->len - (b - a) + text_len)) {
    return -1;
  }

  memmove(editor->text + a + text_len, editor->text + b, editor->len - b + 1);
  memcpy(editor->text + a, text, text_len);
  editor->len = editor->len - (b - a) + text_len;
  touched(editor);

  return 0;
}

/* --- undo --- */

static int push(struct CTUI_WM_EDITOR_UNDO **undo, int *count, int *cap,
                struct CTUI_WM_EDITOR_UNDO editor_undo) {
  if (*count == UNDO_MAX) {
    /* the oldest goes */
    free((*undo)[0].text);
    memmove(*undo, *undo + 1, (size_t)(*count - 1) * sizeof **undo);
    (*count)--;
  }

  if (*count == *cap) {
    int new_cap = *cap ? *cap * 2 : 16;
    struct CTUI_WM_EDITOR_UNDO *grown =
        realloc(*undo, (size_t)new_cap * sizeof *grown);

    if (!grown) {
      free(editor_undo.text);
      return -1;
    }

    *undo = grown;
    *cap = new_cap;
  }

  (*undo)[(*count)++] = editor_undo;
  return 0;
}

static struct CTUI_WM_EDITOR_UNDO snapshot(const CTUI_WM_EDITOR *editor) {
  struct CTUI_WM_EDITOR_UNDO undo = {malloc(editor->len + 1), editor->len,
                                     editor->cursor};
  if (undo.text) {
    memcpy(undo.text, ctui_wm_editor_text(editor), editor->len + 1);
  }

  return undo;
}

/* the state before an edit of kind run kept for undo, unless it goes on
 * the edit before it (typing on, deleting on) */
static void save(CTUI_WM_EDITOR *editor, int run) {
  if (run != RUN_NONE && run == editor->run) {
    return;
  }

  struct CTUI_WM_EDITOR_UNDO editor_undo = snapshot(editor);
  if (editor_undo.text) {
    push(&editor->undo, &editor->nundo, &editor->undo_cap, editor_undo);
  }

  stack_clear(editor->redo, &editor->nredo);
  editor->run = run;
}

static void restore(CTUI_WM_EDITOR *editor, struct CTUI_WM_EDITOR_UNDO undo) {
  free(editor->text);
  editor->text = undo.text;
  editor->len = undo.len;
  editor->cap = undo.len + 1;
  editor->cursor = editor->anchor =
      undo.cursor <= undo.len ? undo.cursor : undo.len;
  editor->goal = -1;
  editor->run = RUN_NONE;
  touched(editor);
}

static int step(CTUI_WM_EDITOR *editor, struct CTUI_WM_EDITOR_UNDO **from,
                int *field_count, struct CTUI_WM_EDITOR_UNDO **to,
                int *type_count, int *tcap) {
  if (*field_count == 0) {
    return 0;
  }

  struct CTUI_WM_EDITOR_UNDO now = snapshot(editor);
  if (!now.text || push(to, type_count, tcap, now) != 0) {
    return 0;
  }

  restore(editor, (*from)[--*field_count]);
  return 1;
}

int ctui_wm_editor_undo(CTUI_WM_EDITOR *editor) {
  return step(editor, &editor->undo, &editor->nundo, &editor->redo,
              &editor->nredo, &editor->redo_cap);
}

int ctui_wm_editor_redo(CTUI_WM_EDITOR *editor) {
  return step(editor, &editor->redo, &editor->nredo, &editor->undo,
              &editor->nundo, &editor->undo_cap);
}

int ctui_wm_editor_set(CTUI_WM_EDITOR *editor, const char *text,
                       size_t cursor) {
  size_t size;
  char *cur = clean(text, strlen(text), &size);

  if (!cur || size > limit(editor)) {
    free(cur);
    return -1;
  }

  free(editor->text);
  editor->text = cur;
  editor->len = size;
  editor->cap = size + 1;
  editor->cursor = editor->anchor = cursor <= size ? cursor : size;
  editor->goal = -1;
  editor->top = 0;
  editor->run = RUN_NONE;
  stack_clear(editor->undo, &editor->nundo);
  stack_clear(editor->redo, &editor->nredo);
  touched(editor);

  return 0;
}

/* --- the drawn rows --- */

static size_t cluster(const CTUI_WM_EDITOR *editor, size_t i, int *w) {
  int cell_w = 0;
  size_t cluster_len =
      ctui_utf8_cluster(editor->text + i, editor->len - i, NULL, &cell_w);

  if (w) {
    *w = cell_w;
  }

  return cluster_len ? cluster_len : 1;
}

static int span_width(const CTUI_WM_EDITOR *editor, size_t a, size_t b) {
  int cols = 0;
  while (a < b) {
    int w;
    a += cluster(editor, a, &w);
    cols += w;
  }

  return cols;
}

static void add_row(CTUI_WM_EDITOR *editor, size_t at) {
  if (editor->row == &editor->row0) {
    editor->row = NULL;
    editor->rows_cap = 0;
  }

  if (!editor->row || editor->nrows == editor->rows_cap) {
    int new_cap = editor->row && editor->rows_cap ? editor->rows_cap * 2 : 64;
    size_t *grown = realloc(editor->row, (size_t)new_cap * sizeof *grown);

    if (!grown) {
      return; /* the rows so far: a draw short of the rest */
    }

    editor->row = grown;
    editor->rows_cap = new_cap;
  }

  editor->row[editor->nrows++] = at;
}

static void layout(CTUI_WM_EDITOR *editor) {
  if (editor->row && editor->rows_gen == editor->gen &&
      editor->rows_width == editor->width) {
    return;
  }

  int w = editor->width > 0 ? editor->width : 1;
  editor->nrows = 0;
  add_row(editor, 0);
  const char *text = ctui_wm_editor_text(editor);
  size_t i = 0;
  size_t start = 0;
  size_t brk = 0;
  int col = 0;

  while (i < editor->len) {
    if (text[i] == '\n') {
      i++;
      add_row(editor, i);
      start = i;
      brk = 0;
      col = 0;
      continue;
    }

    int cell_w;
    size_t cluster_len = cluster(editor, i, &cell_w);

    if (text[i] == ' ') {
      /* blanks hang past the edge; a break may follow */
      i += cluster_len;
      col += cell_w;
      brk = i;
      continue;
    }

    if (col > 0 && col + cell_w > w) {
      size_t at = brk > start ? brk : i;
      add_row(editor, at);
      start = at;
      brk = 0;
      col = span_width(editor, at, i);
      continue;
    }

    col += cell_w;
    i += cluster_len;
  }

  if (editor->nrows == 0) {
    /* out of memory at the first: one row */
    free(editor->row);
    editor->row0 = 0;
    editor->row = &editor->row0;
    editor->rows_cap = 0;
    editor->nrows = 1;
  }

  editor->rows_gen = editor->gen;
  editor->rows_width = editor->width;
}

/* the drawn row pos is on */
static int row_of(CTUI_WM_EDITOR *editor, size_t pos) {
  layout(editor);
  int lo = 0;
  int hi = editor->nrows - 1;

  while (lo < hi) {
    int mid = (lo + hi + 1) / 2;
    if (editor->row[mid] <= pos) {
      lo = mid;
    }

    else {
      hi = mid - 1;
    }
  }

  return lo;
}

/* where the glyph before pos starts */
static size_t prev_boundary(CTUI_WM_EDITOR *editor, size_t pos) {
  if (pos == 0) {
    return 0;
  }

  if (editor->text[pos - 1] == '\n') {
    return pos - 1;
  }

  size_t i = editor->row[row_of(editor, pos - 1)];
  size_t last = i;

  while (i < pos) {
    last = i;
    i += cluster(editor, i, NULL);
  }

  return last;
}

static size_t next_boundary(CTUI_WM_EDITOR *editor, size_t pos) {
  if (pos >= editor->len) {
    return editor->len;
  }

  return editor->text[pos] == '\n' ? pos + 1 : pos + cluster(editor, pos, NULL);
}

/* the furthest the cursor goes on row `row_at`: before its '\n', before the
 * last glyph of a wrapped one (its end is the next row's start), the end */
static size_t row_end(CTUI_WM_EDITOR *editor, int row_at) {
  layout(editor);
  if (row_at >= editor->nrows - 1) {
    return editor->len;
  }

  size_t next = editor->row[row_at + 1];
  if (next > 0 && editor->text[next - 1] == '\n') {
    return next - 1;
  }

  size_t pos = prev_boundary(editor, next);
  return pos > editor->row[row_at] ? pos : editor->row[row_at];
}

static int col_of(CTUI_WM_EDITOR *editor, size_t pos) {
  return span_width(editor, editor->row[row_of(editor, pos)], pos);
}

/* the place on row `row_at` nearest col (before a glyph col falls inside) */
static size_t pos_at(CTUI_WM_EDITOR *editor, int row_at, int col) {
  layout(editor);
  row_at = row_at < 0                ? 0
           : row_at >= editor->nrows ? editor->nrows - 1
                                     : row_at;
  size_t i = editor->row[row_at];
  size_t end = row_end(editor, row_at);
  int col_at = 0;

  while (i < end) {
    int w;
    size_t cluster_len = cluster(editor, i, &w);

    if (col_at + w > col) {
      break;
    }

    col_at += w;
    i += cluster_len;
  }

  return i;
}

void ctui_wm_editor_where(CTUI_WM_EDITOR *editor, int *row, int *col) {
  *row = row_of(editor, editor->cursor);
  *col = col_of(editor, editor->cursor);
}

/* --- editing --- */

static int blank(char ch) { return ch == ' ' || ch == '\n'; }

static size_t next_word(const CTUI_WM_EDITOR *editor, size_t pos) {
  while (pos < editor->len && blank(editor->text[pos])) {
    pos++;
  }

  while (pos < editor->len && !blank(editor->text[pos])) {
    pos++;
  }

  return pos;
}

static size_t prev_word(const CTUI_WM_EDITOR *editor, size_t pos) {
  while (pos > 0 && blank(editor->text[pos - 1])) {
    pos--;
  }

  while (pos > 0 && !blank(editor->text[pos - 1])) {
    pos--;
  }

  return pos;
}

static void sel(const CTUI_WM_EDITOR *editor, size_t *a, size_t *b) {
  *a = editor->cursor < editor->anchor ? editor->cursor : editor->anchor;
  *b = editor->cursor < editor->anchor ? editor->anchor : editor->cursor;
}

/* [a, b) deleted as an edit of kind run */
static int cut(CTUI_WM_EDITOR *editor, size_t a, size_t b, int run) {
  if (a >= b) {
    return 0;
  }

  save(editor, run);
  splice(editor, a, b, "", 0);
  editor->cursor = editor->anchor = a;
  editor->goal = -1;

  return 1;
}

int ctui_wm_editor_delete_selection(CTUI_WM_EDITOR *editor) {
  size_t a;
  size_t b;
  sel(editor, &a, &b);

  return cut(editor, a, b, RUN_NONE);
}

char *ctui_wm_editor_selection(const CTUI_WM_EDITOR *editor, size_t *len) {
  size_t a;
  size_t b;
  sel(editor, &a, &b);

  if (a == b) {
    return NULL;
  }

  char *text = malloc(b - a + 1);
  if (text) {
    memcpy(text, editor->text + a, b - a);
    text[b - a] = '\0';
    *len = b - a;
  }

  return text;
}

/* `text` (clean, `text_len` bytes) over the selection or at the cursor as
 * run */
static int put(CTUI_WM_EDITOR *editor, const char *text, size_t text_len,
               int run) {
  size_t a;
  size_t b;
  sel(editor, &a, &b);

  if (a != b) {
    run = RUN_NONE; /* replacing a selection is an undo step of its own */
  }

  if (editor->len - (b - a) + text_len > limit(editor)) {
    return 0;
  }

  save(editor, run);
  if (splice(editor, a, b, text, text_len) != 0) {
    return 0;
  }

  editor->cursor = editor->anchor = a + text_len;
  editor->goal = -1;
  return 1;
}

int ctui_wm_editor_insert(CTUI_WM_EDITOR *editor, const char *text,
                          size_t len) {
  size_t clean_len;
  char *cur = clean(text, len, &clean_len);

  if (!cur) {
    return 0;
  }

  int rc = clean_len || editor->cursor != editor->anchor
               ? put(editor, cur, clean_len, RUN_NONE)
               : 0;
  free(cur);
  editor->run = RUN_NONE;

  return rc;
}

/* the cursor to pos, the selection kept (extend) or dropped */
static int move(CTUI_WM_EDITOR *editor, size_t pos, int extend, int keep_goal) {
  editor->cursor = pos;
  if (!extend) {
    editor->anchor = pos;
  }

  if (!keep_goal) {
    editor->goal = -1;
  }

  editor->run = RUN_NONE;
  editor->follow = 1;
  return 1;
}

static int vertical(CTUI_WM_EDITOR *editor, int by, int extend) {
  int result = row_of(editor, editor->cursor);
  if (editor->goal < 0) {
    editor->goal = col_of(editor, editor->cursor);
  }

  int to = result + by;
  if (to < 0) {
    return move(editor, 0, extend, 1);
  }

  if (to >= editor->nrows) {
    return move(editor, editor->len, extend, 1);
  }

  return move(editor, pos_at(editor, to, editor->goal), extend, 1);
}

static int char_key(CTUI_WM_EDITOR *editor,
                    const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  uint32_t ch = keypress->ch;
  int ctrl = keypress->mods & CTUI_MOD_CTRL;
  size_t a;
  size_t b;
  sel(editor, &a, &b);

  switch (ch) {
  case 0x7f:
  case 0x08:
    if (a != b) {
      return cut(editor, a, b, RUN_NONE);
    }

    return cut(editor,
               keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT)
                   ? prev_word(editor, editor->cursor)
                   : prev_boundary(editor, editor->cursor),
               editor->cursor, RUN_DELETE);
  case 0x17: /* ctrl+w */
    return a != b ? cut(editor, a, b, RUN_NONE)
                  : cut(editor, prev_word(editor, editor->cursor),
                        editor->cursor, RUN_NONE);
  case 0x0b: { /* ctrl+k: to the line's end, or the line break */
    const char *newline = memchr(editor->text + editor->cursor, '\n',
                                 editor->len - editor->cursor);
    size_t end = newline ? (size_t)(newline - editor->text) : editor->len;
    return cut(editor, editor->cursor,
               end > editor->cursor ? end : end + (newline != NULL), RUN_NONE);
  }

  case 0x01: /* ctrl+a */
    editor->anchor = 0;
    editor->cursor = editor->len;
    editor->run = RUN_NONE;
    return 1;
  case 0x1a: /* ctrl+z, ctrl+shift+z */
    return keypress->mods & CTUI_MOD_SHIFT ? ctui_wm_editor_redo(editor)
                                           : ctui_wm_editor_undo(editor);
  case 0x19: /* ctrl+y */
    return ctui_wm_editor_redo(editor);
  default:
    break;
  }

  if (ch < 0x20 || ch == 0x7f || ctrl || (keypress->mods & CTUI_MOD_ALT)) {
    return 0;
  }

  char url[8];
  size_t char_len = (size_t)ctui_utf8_encode(ch, url);
  return put(editor, url, char_len, ch == ' ' ? RUN_NONE : RUN_TYPE);
}

int ctui_wm_editor_key(CTUI_WM_EDITOR *editor,
                       const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (!editor->text && reserve(editor, 0) != 0) {
    return 0;
  }

  layout(editor);
  int shift = keypress->mods & CTUI_MOD_SHIFT;
  int ctrl = keypress->mods & CTUI_MOD_CTRL;
  int page = editor->page > 1 ? editor->page - 1 : 1;
  size_t a;
  size_t b;
  sel(editor, &a, &b);

  switch (keypress->type) {
  case CTUI_KEY_LEFT:
    if (a != b && !shift) {
      return move(editor, a, 0, 0);
    }

    return move(editor,
                ctrl ? prev_word(editor, editor->cursor)
                     : prev_boundary(editor, editor->cursor),
                shift, 0);
  case CTUI_KEY_RIGHT:
    if (a != b && !shift) {
      return move(editor, b, 0, 0);
    }

    return move(editor,
                ctrl ? next_word(editor, editor->cursor)
                     : next_boundary(editor, editor->cursor),
                shift, 0);
  case CTUI_KEY_UP:
    return vertical(editor, -1, shift);
  case CTUI_KEY_DOWN:
    return vertical(editor, 1, shift);
  case CTUI_KEY_PGUP:
    editor->top = editor->top > page ? editor->top - page : 0;
    return vertical(editor, -page, shift);
  case CTUI_KEY_PGDN:
    editor->top += page;
    return vertical(editor, page, shift);
  case CTUI_KEY_HOME:
    return move(editor, ctrl ? 0 : editor->row[row_of(editor, editor->cursor)],
                shift, 0);
  case CTUI_KEY_END:
    return move(editor,
                ctrl ? editor->len
                     : row_end(editor, row_of(editor, editor->cursor)),
                shift, 0);
  case CTUI_KEY_DELETE:
    if (a != b) {
      return cut(editor, a, b, RUN_NONE);
    }

    return cut(editor, editor->cursor,
               ctrl ? next_word(editor, editor->cursor)
                    : next_boundary(editor, editor->cursor),
               RUN_NONE);
  case CTUI_KEY_ENTER:
    if (ctrl || (keypress->mods & CTUI_MOD_ALT)) {
      return 0; /* the caller's (send, say) */
    }

    return put(editor, "\n", 1, RUN_NONE);
  case CTUI_KEY_CHAR:
    return char_key(editor, keypress);
  default:
    return 0;
  }
}

/* --- the mouse and drawing --- */

static void clamp_top(CTUI_WM_EDITOR *editor) {
  int max = editor->nrows - (editor->page > 0 ? editor->page : 1);
  editor->top = editor->top > max ? max : editor->top;
  editor->top = editor->top < 0 ? 0 : editor->top;
}

int ctui_wm_editor_mouse(CTUI_WM_EDITOR *editor, const CTUI_WIDGET *self,
                         const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (!editor->text && reserve(editor, 0) != 0) {
    return 0;
  }

  layout(editor);
  if (editor->bar_shown) {
    int to =
        ctui_scrollbar_mouse(&editor->bar, self, 0, self->w - 1, editor->page,
                             editor->nrows, editor->page, editor->top, mouse);
    if (to >= 0) {
      editor->top = to;
      clamp_top(editor);
      editor->follow = 0;

      return 1;
    }
  }

  int row_at = editor->top + mouse->row - self->y;
  int col_at = mouse->col - self->x;

  if (editor->dragging && mouse->action == CTUI_MOUSE_MOTION &&
      mouse->button < 0) {
    editor->dragging = 0; /* its release went somewhere else */
  }

  if (ctui_widget_contains(self, mouse->row, mouse->col) &&
      mouse->col < self->x + self->w - (editor->bar_shown ? 1 : 0)) {
    ctui_pointer_shape("text");
  }

  if (editor->dragging) {
    if (mouse->action == CTUI_MOUSE_MOTION) {
      if (mouse->row < self->y && editor->top > 0) {
        editor->top--;
      }

      else if (mouse->row >= self->y + self->h &&
               editor->top + editor->page < editor->nrows) {
        editor->top++;
      }

      editor->cursor = pos_at(editor, row_at, col_at);
      editor->goal = -1;
      return 1;
    }

    if (mouse->action == CTUI_MOUSE_RELEASE) {
      editor->dragging = 0;
      return 0;
    }
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    editor->top += mouse->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
    clamp_top(editor);
    editor->follow = 0;

    return 1;
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 0;
  }

  move(editor, pos_at(editor, row_at, col_at),
       (mouse->mods & CTUI_MOD_SHIFT) != 0, 0);
  editor->dragging = 1;
  return 1;
}

void ctui_wm_editor_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_EDITOR *editor = self->widget_data;
  const CTUI_STYLE *style = ctui_style_of(editor->style);

  if (self->w <= 0 || self->h <= 0 ||
      (!editor->text && reserve(editor, 0) != 0)) {
    return;
  }

  editor->page = self->h;
  /* the bar's column first, the rows at what's left */
  editor->width = self->w;
  layout(editor);
  editor->bar_shown =
      self->w > 1 && ctui_scrollbar_wanted(style, editor->nrows, self->h);

  if (editor->bar_shown) {
    editor->width = self->w - 1;
    layout(editor);
  }

  int corner = row_of(editor, editor->cursor);
  if (editor->follow) {
    if (corner < editor->top) {
      editor->top = corner;
    }

    else if (corner >= editor->top + self->h) {
      editor->top = corner - self->h + 1;
    }

    editor->follow = 0;
  }

  clamp_top(editor);
  if (editor->len == 0 && editor->placeholder && !editor->focused) {
    ctui_widget_puts_cut(self, comp, 0, 0, editor->placeholder, editor->width,
                         style->dim_fg, style->bg);
  }

  size_t a;
  size_t b;
  sel(editor, &a, &b);

  for (int y = 0; y < self->h && editor->top + y < editor->nrows; y++) {
    int row_at = editor->top + y;
    size_t i = editor->row[row_at];
    size_t end =
        row_at + 1 < editor->nrows ? editor->row[row_at + 1] : editor->len;
    int x = 0;

    while (i < end && editor->text[i] != '\n') {
      uint32_t ch;
      int w = 0;
      size_t cluster_len =
          ctui_utf8_cluster(editor->text + i, editor->len - i, &ch, &w);

      cluster_len = cluster_len ? cluster_len : 1;
      if (x + w > editor->width) {
        break; /* a hanging blank past the edge */
      }

      int here = editor->focused && i == editor->cursor;
      int in = i >= a && i < b;

      if (w > 0) {
        ctui_widget_putc(self, comp, y, x, ch,
                         here ? style->bg
                         : in ? style->sel_fg
                              : style->fg,
                         here ? style->fg
                         : in ? style->sel_bg
                              : style->bg);
      }

      x += w;
      i += cluster_len;
    }

    /* the cursor past the row's last glyph (a line's end, the text's) or
     * on its '\n' (a selected line break shows as one cell) */
    if (x < editor->width) {
      int here = editor->focused && editor->cursor >= i &&
                 editor->cursor <= end &&
                 row_of(editor, editor->cursor) == row_at;
      int in = i < editor->len && editor->text[i] == '\n' && i >= a && i < b;

      if (here || in) {
        ctui_widget_putc(self, comp, y, x, ' ',
                         here ? style->bg : style->sel_fg,
                         here ? style->fg : style->sel_bg);
      }
    }

    else if (editor->focused && corner == row_at && editor->cursor >= i) {
      /* on a hanging blank: shown on the last column */
      ctui_widget_putc(self, comp, y, editor->width - 1, ' ', style->bg,
                       style->fg);
    }
  }

  if (editor->bar_shown) {
    ctui_scrollbar_render(self, comp, style, 0, self->w - 1, self->h,
                          editor->nrows, self->h, editor->top);
  }
}
