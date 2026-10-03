#include "web/frames.h"

#include "markup/dom.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* a string kept in f's pool: its offset (0, "", when s is empty or
 * there's no memory) */
static uint32_t keep(CTUI_WM_FRAMES *f, const char *s) {
  if (!s || !*s || f->pool.len > UINT32_MAX / 2) {
    return 0;
  }
  size_t at = f->pool.len;
  ctui_wm_buf_add(&f->pool, s, strlen(s) + 1);
  return f->pool.len > at ? (uint32_t)at : 0;
}

/* a rows= / cols= list into f's lengths: how many */
static int lengths(const char *s, CTUI_WM_FRAME *f) {
  f->nsizes = 0;
  if (!s) {
    return 0;
  }
  while (*s && f->nsizes < CTUI_WM_FRAMES_SIZES) {
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') {
      s++;
    }
    const char *end = strchr(s, ',');
    size_t n = end ? (size_t)(end - s) : strlen(s);
    long v = 0;
    int digits = 0;
    size_t i = 0;
    for (; i < n && s[i] >= '0' && s[i] <= '9'; i++, digits++) {
      v = v < 100000 ? v * 10 + (s[i] - '0') : v;
    }
    /* a fraction (25.5%) counts as its whole part */
    for (; i < n && (s[i] == '.' || (s[i] >= '0' && s[i] <= '9')); i++) {
    }
    while (i < n && (s[i] == ' ' || s[i] == '\t')) {
      i++;
    }
    int k = f->nsizes;
    if (i < n && s[i] == '*') {
      f->unit[k] = CTUI_WM_FRAME_STAR;
      f->value[k] = digits ? (int)v : 1;
    } else if (i < n && s[i] == '%') {
      f->unit[k] = CTUI_WM_FRAME_PCT;
      f->value[k] = (int)(v > 100 ? 100 : v);
    } else {
      f->unit[k] = CTUI_WM_FRAME_PX;
      f->value[k] = (int)v;
    }
    f->nsizes++;
    if (!end) {
      break;
    }
    s = end + 1;
  }
  return f->nsizes;
}

/* "0", "no": no border */
static int no_border(const char *v) {
  return v && (!strcmp(v, "0") || !strcasecmp(v, "no"));
}

static int add(CTUI_WM_FRAMES *f, int kind, int parent) {
  if (f->n >= CTUI_WM_FRAMES_MAX) {
    return -1;
  }
  int i = f->n++;
  f->f[i] = (CTUI_WM_FRAME){.kind = (uint8_t)kind,
                            .parent = parent,
                            .first = -1,
                            .next = -1,
                            .border = parent >= 0 ? f->f[parent].border : 1};
  if (parent >= 0) {
    int *at = &f->f[parent].first;
    while (*at >= 0) {
      at = &f->f[*at].next;
    }
    *at = i;
  }
  return i;
}

/* the set e (a <frameset>) under parent: its index, -1 if none fit */
static int set_of(const CTUI_WM_DOM *d, int e, CTUI_WM_FRAMES *f, int parent,
                  int depth) {
  int s = add(f, CTUI_WM_FRAME_SET, parent);
  if (s < 0) {
    return -1;
  }
  CTUI_WM_FRAME *set = &f->f[s];
  if (no_border(ctui_wm_dom_attr(d, e, "frameborder")) ||
      no_border(ctui_wm_dom_attr(d, e, "border"))) {
    set->border = 0;
  }
  const char *rows = ctui_wm_dom_attr(d, e, "rows");
  const char *cols = ctui_wm_dom_attr(d, e, "cols");
  /* both: a grid -- rows here, each a set of the columns */
  CTUI_WM_FRAME grid = {0};
  int ncols = rows && cols ? lengths(cols, &grid) : 0;
  set->cols = !rows && cols;
  if (!lengths(rows ? rows : cols, set)) {
    set->unit[0] = CTUI_WM_FRAME_STAR;
    set->value[0] = 1;
    set->nsizes = 1;
  }
  int nrows = set->nsizes, row = -1, in_row = 0, kids = 0;
  for (int c = d->nodes[e].first; c >= 0; c = d->nodes[c].next) {
    const char *nm = ctui_wm_dom_name(d, c);
    int is_set = !strcmp(nm, "frameset");
    if (!is_set && strcmp(nm, "frame")) {
      continue;
    }
    int under = s;
    if (ncols) {
      if (row < 0 || in_row == ncols) {
        if (kids == nrows) {
          break;
        }
        row = add(f, CTUI_WM_FRAME_SET, s);
        if (row < 0) {
          break;
        }
        f->f[row].cols = 1;
        f->f[row].nsizes = ncols;
        memcpy(f->f[row].unit, grid.unit, sizeof grid.unit);
        memcpy(f->f[row].value, grid.value, sizeof grid.value);
        in_row = 0;
        kids++;
      }
      under = row;
      in_row++;
    } else if (kids++ == nrows) {
      break;
    }
    if (is_set) {
      if (depth + 1 >= CTUI_WM_FRAMES_DEPTH ||
          set_of(d, c, f, under, depth + 1) < 0) {
        break;
      }
      continue;
    }
    int k = add(f, CTUI_WM_FRAME_PANE, under);
    if (k < 0) {
      break;
    }
    f->f[k].border = no_border(ctui_wm_dom_attr(d, c, "frameborder"))
                         ? 0
                         : f->f[under].border;
    f->f[k].name = keep(f, ctui_wm_dom_attr(d, c, "name"));
    f->f[k].src = keep(f, ctui_wm_dom_attr(d, c, "src"));
    f->f[k].title = keep(f, ctui_wm_dom_attr(d, c, "title"));
    f->panes++;
  }
  return s;
}

int ctui_wm_frames_parse(const char *html, size_t len, CTUI_WM_FRAMES *out) {
  memset(out, 0, sizeof *out);
  ctui_wm_buf_add(&out->pool, "", 1);
  CTUI_WM_DOM *d = ctui_wm_dom_parse(html, len);
  if (!d) {
    return 0;
  }
  /* the first frameset or body, not looking inside <noframes> (nor
   * <head>, where nothing is drawn) */
  int top = -1;
  for (int e = ctui_wm_dom_next(d, 0, 0, 0); e >= 0;) {
    const char *nm = ctui_wm_dom_name(d, e);
    if (!strcmp(nm, "frameset")) {
      top = e;
      break;
    }
    if (!strcmp(nm, "body")) {
      break;
    }
    e = ctui_wm_dom_next(d, e, 0,
                         !strcmp(nm, "noframes") || !strcmp(nm, "head"));
  }
  if (top >= 0) {
    set_of(d, top, out, -1, 0);
  }
  ctui_wm_dom_free(d);
  return out->panes > 0;
}

void ctui_wm_frames_free(CTUI_WM_FRAMES *f) {
  free(f->pool.s);
  memset(f, 0, sizeof *f);
}

/* k lengths of set s in room cells, into out: px first, percentages,
 * then the shares of what's left; too much, all scaled down; none
 * shared and too little, all scaled up */
static void sizes(const CTUI_WM_FRAME *s, int k, int room, int across,
                  int *out) {
  long fixed = 0, weight = 0;
  int stars = 0;
  for (int i = 0; i < k; i++) {
    int v = s->value[i];
    out[i] = s->unit[i] == CTUI_WM_FRAME_PX
                 ? (across ? (v + 4) / 8 : (v + 8) / 16)
             : s->unit[i] == CTUI_WM_FRAME_PCT ? (int)((long)room * v / 100)
                                               : 0;
    if (s->unit[i] == CTUI_WM_FRAME_STAR) {
      weight += v;
      stars++;
    } else {
      fixed += out[i];
    }
  }
  if (fixed > room || (!stars && fixed != room)) {
    /* scaled to the room, the rest of the rounding to the last */
    long given = 0;
    int last = -1;
    for (int i = 0; i < k; i++) {
      if (s->unit[i] != CTUI_WM_FRAME_STAR) {
        out[i] = fixed > 0 ? (int)((long)out[i] * room / fixed)
                           : room / (k - stars);
        given += out[i];
        last = i;
      }
    }
    if (last >= 0) {
      out[last] += (int)(room - given);
    }
    return;
  }
  long left = room - fixed, given = 0;
  int last = -1;
  for (int i = 0; i < k; i++) {
    if (s->unit[i] == CTUI_WM_FRAME_STAR) {
      out[i] = weight > 0 ? (int)(left * s->value[i] / weight)
                          : (int)(left / stars);
      given += out[i];
      last = i;
    }
  }
  if (last >= 0) {
    out[last] += (int)(left - given);
  }
}

typedef struct {
  const CTUI_WM_FRAMES *f;
  CTUI_WM_FRAME_PANE_AT *out;
  int n, cap;
} PLACE;

static void place(PLACE *p, int i, int x, int y, int w, int h) {
  const CTUI_WM_FRAME *e = &p->f->f[i];
  if (e->kind == CTUI_WM_FRAME_PANE) {
    if (p->n < p->cap) {
      p->out[p->n++] = (CTUI_WM_FRAME_PANE_AT){i, x, y, w, h};
    }
    return;
  }
  int kid[CTUI_WM_FRAMES_SIZES], k = 0;
  for (int c = e->first; c >= 0 && k < CTUI_WM_FRAMES_SIZES; c = p->f->f[c].next) {
    kid[k++] = c;
  }
  if (k == 0) {
    return;
  }
  /* a cell between two neighbours unless one of them has no border */
  int line[CTUI_WM_FRAMES_SIZES] = {0}, lines = 0;
  int room = e->cols ? w : h;
  for (int c = 0; c + 1 < k; c++) {
    line[c] = p->f->f[kid[c]].border && p->f->f[kid[c + 1]].border;
    lines += line[c];
  }
  if (lines >= room - k) {
    lines = 0; /* too narrow for them: none */
    memset(line, 0, sizeof line);
  }
  int len[CTUI_WM_FRAMES_SIZES];
  int left = room - lines;
  sizes(e, k, left > 0 ? left : 0, e->cols, len);
  /* every one a cell at least, from the largest, while there's room */
  for (int c = 0; c < k; c++) {
    while (len[c] < 1) {
      int big = 0;
      for (int j = 1; j < k; j++) {
        big = len[j] > len[big] ? j : big;
      }
      if (len[big] <= 1) {
        break;
      }
      len[big]--;
      len[c]++;
    }
  }
  int at = 0;
  for (int c = 0; c < k; c++) {
    int l = len[c] > 0 ? len[c] : 0;
    if (e->cols) {
      place(p, kid[c], x + at, y, l, h);
    } else {
      place(p, kid[c], x, y + at, w, l);
    }
    at += l + line[c];
  }
}

int ctui_wm_frames_place(const CTUI_WM_FRAMES *f, int w, int h,
                         CTUI_WM_FRAME_PANE_AT *out, int cap) {
  PLACE p = {.f = f, .out = out, .cap = cap};
  if (f->n > 0) {
    place(&p, 0, 0, 0, w > 0 ? w : 0, h > 0 ? h : 0);
  }
  return p.n;
}

int ctui_wm_frames_named(const CTUI_WM_FRAMES *f, const char *name) {
  if (!name || !*name) {
    return -1;
  }
  for (int i = 0; i < f->n; i++) {
    if (f->f[i].kind == CTUI_WM_FRAME_PANE && f->f[i].name &&
        !strcmp(ctui_wm_frames_str(f, f->f[i].name), name)) {
      return i;
    }
  }
  return -1;
}
