#include "web/frames.h"

#include "markup/dom.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* a string kept in `frames`'s pool: its offset (0, "", when `text` is empty or
 * there's no memory) */
static uint32_t keep(CTUI_WM_FRAMES *frames, const char *text) {
  if (!text || !*text || frames->pool.len > UINT32_MAX / 2) {
    return 0;
  }

  size_t at = frames->pool.len;
  ctui_buf_add(&frames->pool, text, strlen(text) + 1);
  return frames->pool.len > at ? (uint32_t)at : 0;
}

/* a rows= / cols= list into `frame`'s lengths: how many */
static int lengths(const char *text, CTUI_WM_FRAME *frame) {
  frame->nsizes = 0;
  if (!text) {
    return 0;
  }

  while (*text && frame->nsizes < CTUI_WM_FRAMES_SIZES) {
    while (*text == ' ' || *text == '\t' || *text == '\n' || *text == '\r') {
      text++;
    }

    const char *end = strchr(text, ',');
    size_t len = end ? (size_t)(end - text) : strlen(text);
    long number = 0;
    int digits = 0;
    size_t i = 0;

    for (; i < len && text[i] >= '0' && text[i] <= '9'; i++, digits++) {
      number = number < 100000 ? number * 10 + (text[i] - '0') : number;
    }

    /* a fraction (25.5%) counts as its whole part */
    for (; i < len && (text[i] == '.' || (text[i] >= '0' && text[i] <= '9'));
         i++) {
    }

    while (i < len && (text[i] == ' ' || text[i] == '\t')) {
      i++;
    }

    int slot = frame->nsizes;
    if (i < len && text[i] == '*') {
      frame->unit[slot] = CTUI_WM_FRAME_STAR;
      frame->value[slot] = digits ? (int)number : 1;
    }

    else if (i < len && text[i] == '%') {
      frame->unit[slot] = CTUI_WM_FRAME_PCT;
      frame->value[slot] = (int)(number > 100 ? 100 : number);
    }

    else {
      frame->unit[slot] = CTUI_WM_FRAME_PX;
      frame->value[slot] = (int)number;
    }

    frame->nsizes++;
    if (!end) {
      break;
    }

    text = end + 1;
  }

  return frame->nsizes;
}

/* "0", "no": no border */
static int no_border(const char *value) {
  return value && (!strcmp(value, "0") || !strcasecmp(value, "no"));
}

static int add(CTUI_WM_FRAMES *frames, int kind, int parent) {
  if (frames->n >= CTUI_WM_FRAMES_MAX) {
    return -1;
  }

  int i = frames->n++;
  frames->f[i] =
      (CTUI_WM_FRAME){.kind = (uint8_t)kind,
                      .parent = parent,
                      .first = -1,
                      .next = -1,
                      .border = parent >= 0 ? frames->f[parent].border : 1};

  if (parent >= 0) {
    int *at = &frames->f[parent].first;
    while (*at >= 0) {
      at = &frames->f[*at].next;
    }

    *at = i;
  }

  return i;
}

/* the set `elem` (a <frameset>) under parent: its index, -1 if none fit */
static int set_of(const CMARKUP_DOM *dom, int elem, CTUI_WM_FRAMES *frames,
                  int parent, int depth) {
  int set_at = add(frames, CTUI_WM_FRAME_SET, parent);
  if (set_at < 0) {
    return -1;
  }

  CTUI_WM_FRAME *set = &frames->f[set_at];
  if (no_border(cmarkup_dom_attr(dom, elem, "frameborder")) ||
      no_border(cmarkup_dom_attr(dom, elem, "border"))) {
    set->border = 0;
  }

  const char *rows = cmarkup_dom_attr(dom, elem, "rows");
  const char *cols = cmarkup_dom_attr(dom, elem, "cols");
  /* both: a grid -- rows here, each a set of the columns */
  CTUI_WM_FRAME grid = {0};
  int ncols = rows && cols ? lengths(cols, &grid) : 0;

  set->cols = !rows && cols;
  if (!lengths(rows ? rows : cols, set)) {
    set->unit[0] = CTUI_WM_FRAME_STAR;
    set->value[0] = 1;
    set->nsizes = 1;
  }

  int nrows = set->nsizes;
  int row = -1;
  int in_row = 0;
  int kids = 0;

  for (int c = dom->nodes[elem].first; c >= 0; c = dom->nodes[c].next) {
    const char *name = cmarkup_dom_name(dom, c);
    int is_set = !strcmp(name, "frameset");

    if (!is_set && strcmp(name, "frame")) {
      continue;
    }

    int under = set_at;
    if (ncols) {
      if (row < 0 || in_row == ncols) {
        if (kids == nrows) {
          break;
        }

        row = add(frames, CTUI_WM_FRAME_SET, set_at);
        if (row < 0) {
          break;
        }

        frames->f[row].cols = 1;
        frames->f[row].nsizes = ncols;
        memcpy(frames->f[row].unit, grid.unit, sizeof grid.unit);
        memcpy(frames->f[row].value, grid.value, sizeof grid.value);
        in_row = 0;
        kids++;
      }

      under = row;
      in_row++;
    }

    else if (kids++ == nrows) {
      break;
    }

    if (is_set) {
      if (depth + 1 >= CTUI_WM_FRAMES_DEPTH ||
          set_of(dom, c, frames, under, depth + 1) < 0) {
        break;
      }

      continue;
    }

    int slot = add(frames, CTUI_WM_FRAME_PANE, under);
    if (slot < 0) {
      break;
    }

    frames->f[slot].border = no_border(cmarkup_dom_attr(dom, c, "frameborder"))
                                 ? 0
                                 : frames->f[under].border;
    frames->f[slot].name = keep(frames, cmarkup_dom_attr(dom, c, "name"));
    frames->f[slot].src = keep(frames, cmarkup_dom_attr(dom, c, "src"));
    frames->f[slot].title = keep(frames, cmarkup_dom_attr(dom, c, "title"));
    frames->panes++;
  }

  return set_at;
}

int ctui_wm_frames_parse(const char *html, size_t len, CTUI_WM_FRAMES *out) {
  memset(out, 0, sizeof *out);
  ctui_buf_add(&out->pool, "", 1);
  CMARKUP_DOM *dom = cmarkup_dom_parse(html, len);

  if (!dom) {
    return 0;
  }

  /* the first frameset or body, not looking inside <noframes> (nor
   * <head>, where nothing is drawn) */
  int top = -1;
  for (int elem = cmarkup_dom_next(dom, 0, 0, 0); elem >= 0;) {
    const char *name = cmarkup_dom_name(dom, elem);
    if (!strcmp(name, "frameset")) {
      top = elem;
      break;
    }

    if (!strcmp(name, "body")) {
      break;
    }

    elem = cmarkup_dom_next(dom, elem, 0,
                            !strcmp(name, "noframes") || !strcmp(name, "head"));
  }

  if (top >= 0) {
    set_of(dom, top, out, -1, 0);
  }

  cmarkup_dom_free(dom);
  return out->panes > 0;
}

void ctui_wm_frames_free(CTUI_WM_FRAMES *frames) {
  free(frames->pool.s);
  memset(frames, 0, sizeof *frames);
}

/* `count` lengths of set `frame` in room cells, into out: px first,
 * percentages, then the shares of what's left; too much, all scaled down;
 * none shared and too little, all scaled up */
static void sizes(const CTUI_WM_FRAME *frame, int count, int room, int across,
                  int *out) {
  long fixed = 0;
  long weight = 0;
  int stars = 0;

  for (int i = 0; i < count; i++) {
    int number = frame->value[i];
    out[i] = frame->unit[i] == CTUI_WM_FRAME_PX
                 ? (across ? (number + 4) / 8 : (number + 8) / 16)
             : frame->unit[i] == CTUI_WM_FRAME_PCT
                 ? (int)((long)room * number / 100)
                 : 0;

    if (frame->unit[i] == CTUI_WM_FRAME_STAR) {
      weight += number;
      stars++;
    }

    else {
      fixed += out[i];
    }
  }

  if (fixed > room || (!stars && fixed != room)) {
    /* scaled to the room, the rest of the rounding to the last */
    long given = 0;
    int last = -1;

    for (int i = 0; i < count; i++) {
      if (frame->unit[i] != CTUI_WM_FRAME_STAR) {
        out[i] = fixed > 0 ? (int)((long)out[i] * room / fixed)
                           : room / (count - stars);
        given += out[i];
        last = i;
      }
    }

    if (last >= 0) {
      out[last] += (int)(room - given);
    }

    return;
  }

  long left = room - fixed;
  long given = 0;
  int last = -1;

  for (int i = 0; i < count; i++) {
    if (frame->unit[i] == CTUI_WM_FRAME_STAR) {
      out[i] = weight > 0 ? (int)(left * frame->value[i] / weight)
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

static void place(PLACE *place_ctx, int i, int x, int y, int w, int h) {
  const CTUI_WM_FRAME *frame = &place_ctx->f->f[i];
  if (frame->kind == CTUI_WM_FRAME_PANE) {
    if (place_ctx->n < place_ctx->cap) {
      place_ctx->out[place_ctx->n++] = (CTUI_WM_FRAME_PANE_AT){i, x, y, w, h};
    }

    return;
  }

  int kid[CTUI_WM_FRAMES_SIZES];
  int kid_at = 0;

  for (int c = frame->first; c >= 0 && kid_at < CTUI_WM_FRAMES_SIZES;
       c = place_ctx->f->f[c].next) {
    kid[kid_at++] = c;
  }

  if (kid_at == 0) {
    return;
  }

  /* a cell between two neighbours unless one of them has no border */
  int line[CTUI_WM_FRAMES_SIZES] = {0};
  int lines = 0;
  int room = frame->cols ? w : h;

  for (int c = 0; c + 1 < kid_at; c++) {
    line[c] =
        place_ctx->f->f[kid[c]].border && place_ctx->f->f[kid[c + 1]].border;
    lines += line[c];
  }

  if (lines >= room - kid_at) {
    lines = 0; /* too narrow for them: none */
    memset(line, 0, sizeof line);
  }

  int len[CTUI_WM_FRAMES_SIZES];
  int left = room - lines;

  sizes(frame, kid_at, left > 0 ? left : 0, frame->cols, len);
  /* every one a cell at least, from the largest, while there's room */
  for (int c = 0; c < kid_at; c++) {
    while (len[c] < 1) {
      int big = 0;
      for (int j = 1; j < kid_at; j++) {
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
  for (int c = 0; c < kid_at; c++) {
    int cell_len = len[c] > 0 ? len[c] : 0;
    if (frame->cols) {
      place(place_ctx, kid[c], x + at, y, cell_len, h);
    }

    else {
      place(place_ctx, kid[c], x, y + at, w, cell_len);
    }

    at += cell_len + line[c];
  }
}

int ctui_wm_frames_place(const CTUI_WM_FRAMES *frames, int w, int h,
                         CTUI_WM_FRAME_PANE_AT *out, int cap) {
  PLACE place_ctx = {.f = frames, .out = out, .cap = cap};
  if (frames->n > 0) {
    place(&place_ctx, 0, 0, 0, w > 0 ? w : 0, h > 0 ? h : 0);
  }

  return place_ctx.n;
}

int ctui_wm_frames_named(const CTUI_WM_FRAMES *frames, const char *name) {
  if (!name || !*name) {
    return -1;
  }

  for (int i = 0; i < frames->n; i++) {
    if (frames->f[i].kind == CTUI_WM_FRAME_PANE && frames->f[i].name &&
        !strcmp(ctui_wm_frames_str(frames, frames->f[i].name), name)) {
      return i;
    }
  }

  return -1;
}
