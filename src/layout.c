#include "layout.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- handles --- */

int ctui_wm_layout_side_pos(const CTUI_WM_LZONE *z, CTUI_WM_LSIDE side) {
  switch (side) {
  case CTUI_WM_LSIDE_LEFT:
    return z->x;
  case CTUI_WM_LSIDE_RIGHT:
    return z->x + z->w;
  case CTUI_WM_LSIDE_TOP:
    return z->y;
  case CTUI_WM_LSIDE_BOTTOM:
    return z->y + z->h;
  }
  return 0;
}

static int side_vertical(CTUI_WM_LSIDE s) {
  return s == CTUI_WM_LSIDE_LEFT || s == CTUI_WM_LSIDE_RIGHT;
}

/* the extent of a side along its line, [*lo, *hi) */
static void side_span(const CTUI_WM_LZONE *z, CTUI_WM_LSIDE s, int *lo,
                      int *hi) {
  *lo = side_vertical(s) ? z->y : z->x;
  *hi = *lo + (side_vertical(s) ? z->h : z->w);
}

/* the sides a zone can be resized by: all four of a free rect, the inner
 * one of an edge strip */
static int zone_sides(const CTUI_WM_LZONE *z, CTUI_WM_LSIDE out[4]) {
  switch (z->edge) {
  case CTUI_WM_EDGE_TOP:
    out[0] = CTUI_WM_LSIDE_BOTTOM;
    return 1;
  case CTUI_WM_EDGE_BOTTOM:
    out[0] = CTUI_WM_LSIDE_TOP;
    return 1;
  case CTUI_WM_EDGE_LEFT:
    out[0] = CTUI_WM_LSIDE_RIGHT;
    return 1;
  case CTUI_WM_EDGE_RIGHT:
    out[0] = CTUI_WM_LSIDE_LEFT;
    return 1;
  case CTUI_WM_EDGE_NONE:
    break;
  }
  out[0] = CTUI_WM_LSIDE_LEFT;
  out[1] = CTUI_WM_LSIDE_RIGHT;
  out[2] = CTUI_WM_LSIDE_TOP;
  out[3] = CTUI_WM_LSIDE_BOTTOM;
  return 4;
}

typedef struct {
  int zone;
  CTUI_WM_LSIDE side;
  int group;
} SIDE;

static int find(SIDE *s, int i) {
  while (s[i].group != i) {
    s[i].group = s[s[i].group].group;
    i = s[i].group;
  }
  return i;
}

/* a's side faces b's across 0..gap px: a right/bottom, b left/top, and
 * they overlap along the line */
static int facing(const CTUI_WM_LZONE *zones, const SIDE *a, const SIDE *b,
                  int gap) {
  int pair =
      (a->side == CTUI_WM_LSIDE_RIGHT && b->side == CTUI_WM_LSIDE_LEFT) ||
      (a->side == CTUI_WM_LSIDE_BOTTOM && b->side == CTUI_WM_LSIDE_TOP);
  if (!pair || a->zone == b->zone) {
    return 0;
  }
  const CTUI_WM_LZONE *za = &zones[a->zone], *zb = &zones[b->zone];
  int g = ctui_wm_layout_side_pos(zb, b->side) -
          ctui_wm_layout_side_pos(za, a->side);
  int alo, ahi, blo, bhi;
  side_span(za, a->side, &alo, &ahi);
  side_span(zb, b->side, &blo, &bhi);
  int lo = alo > blo ? alo : blo, hi = ahi < bhi ? ahi : bhi;
  return g >= 0 && g <= gap && hi > lo;
}

int ctui_wm_layout_handles(const CTUI_WM_LZONE *zones, int n, int gap,
                           CTUI_WM_LHANDLE *out, int max) {
  SIDE *s = calloc((size_t)(n ? n : 1) * 4, sizeof(*s));
  int count = 0;
  for (int i = 0; i < n; i++) {
    CTUI_WM_LSIDE sides[4];
    int k = zone_sides(&zones[i], sides);
    for (int j = 0; j < k; j++) {
      s[count] = (SIDE){i, sides[j], count};
      count++;
    }
  }
  for (int i = 0; i < count; i++) {
    for (int j = 0; j < count; j++) {
      if (facing(zones, &s[i], &s[j], gap)) {
        s[find(s, j)].group = find(s, i);
      }
    }
  }
  int handles = 0;
  for (int i = 0; i < count; i++) {
    if (find(s, i) != i || handles >= max) {
      continue;
    }
    CTUI_WM_LHANDLE *h = &out[handles++];
    memset(h, 0, sizeof *h);
    h->vertical = side_vertical(s[i].side);
    int pmin = 0, pmax = 0;
    for (int j = 0; j < count; j++) {
      if (find(s, j) != i || h->count >= CTUI_WM_LAYOUT_MAX_MEMBERS) {
        continue;
      }
      const CTUI_WM_LZONE *z = &zones[s[j].zone];
      int pos = ctui_wm_layout_side_pos(z, s[j].side), lo, hi;
      side_span(z, s[j].side, &lo, &hi);
      if (!h->count) {
        pmin = pmax = pos;
        h->lo = lo, h->hi = hi;
      }
      pmin = pos < pmin ? pos : pmin;
      pmax = pos > pmax ? pos : pmax;
      h->lo = lo < h->lo ? lo : h->lo;
      h->hi = hi > h->hi ? hi : h->hi;
      h->m[h->count].zone = s[j].zone;
      h->m[h->count].side = s[j].side;
      h->count++;
    }
    h->pos = (pmin + pmax) / 2;
  }
  free(s);
  return handles;
}

int ctui_wm_layout_move(CTUI_WM_LZONE *zones, int n, const CTUI_WM_LHANDLE *h,
                        int delta, int out_w, int out_h, int min) {
  int lo = -1000000, hi = 1000000;
  for (int i = 0; i < h->count; i++) {
    if (h->m[i].zone < 0 || h->m[i].zone >= n) {
      return 0;
    }
    const CTUI_WM_LZONE *z = &zones[h->m[i].zone];
    int a, b; /* this member's range for delta */
    switch (h->m[i].side) {
    case CTUI_WM_LSIDE_LEFT:
      a = -z->x, b = z->w - min;
      break;
    case CTUI_WM_LSIDE_RIGHT:
      a = min - z->w, b = out_w - z->x - z->w;
      break;
    case CTUI_WM_LSIDE_TOP:
      a = -z->y, b = z->h - min;
      break;
    default:
      a = min - z->h, b = out_h - z->y - z->h;
      break;
    }
    /* one smaller than min already doesn't have to grow, just not shrink */
    a = a < 0 ? a : 0;
    b = b > 0 ? b : 0;
    lo = a > lo ? a : lo;
    hi = b < hi ? b : hi;
  }
  if (lo > hi) {
    return 0;
  }
  delta = delta < lo ? lo : delta > hi ? hi : delta;
  for (int i = 0; i < h->count; i++) {
    CTUI_WM_LZONE *z = &zones[h->m[i].zone];
    switch (h->m[i].side) {
    case CTUI_WM_LSIDE_LEFT:
      z->x += delta, z->w -= delta;
      break;
    case CTUI_WM_LSIDE_RIGHT:
      z->w += delta;
      break;
    case CTUI_WM_LSIDE_TOP:
      z->y += delta, z->h -= delta;
      break;
    case CTUI_WM_LSIDE_BOTTOM:
      z->h += delta;
      break;
    }
  }
  return delta;
}

int ctui_wm_layout_zones(const CTUI_WM_CONFIG *cfg, const char *screen,
                         int out_w, int out_h, CTUI_WM_LZONE *out, int max) {
  int n = 0;
  for (int s = 0; s < cfg->screen_count; s++) {
    const CTUI_WM_SCREEN *scr = &cfg->screens[s];
    if (strcmp(scr->name, screen) != 0) {
      continue;
    }
    for (int z = 0; z < scr->zone_count && n < max; z++) {
      if (scr->zones[z].backdrop) {
        continue;
      }
      CTUI_WM_RECT r = ctui_wm_zone_rect(&scr->zones[z], out_w, out_h);
      CTUI_WM_LZONE *lz = &out[n++];
      memset(lz, 0, sizeof *lz);
      snprintf(lz->name, sizeof lz->name, "%s", scr->zones[z].name);
      lz->edge = scr->zones[z].edge;
      lz->x = r.x, lz->y = r.y, lz->w = r.w, lz->h = r.h;
    }
  }
  return n;
}

/* --- the hub message --- */

static const char *EDGE_NAMES[] = {"none", "top", "bottom", "left", "right"};

void ctui_wm_layout_state_write(CTUI_WM_BUF *b,
                                const CTUI_WM_LAYOUT_STATE *st) {
  ctui_wm_buf_printf(b, "{\"layout\":{\"screen\":");
  ctui_wm_json_quote(b, st->screen);
  ctui_wm_buf_printf(b,
                     ",\"w\":%d,\"h\":%d,\"scale\":%g,\"unsaved\":%s,"
                     "\"zones\":[",
                     st->w, st->h, st->scale, st->unsaved ? "true" : "false");
  for (int i = 0; i < st->count; i++) {
    const CTUI_WM_LZONE *z = &st->zones[i];
    ctui_wm_buf_printf(b, "%s{\"name\":", i ? "," : "");
    ctui_wm_json_quote(b, z->name);
    ctui_wm_buf_printf(b,
                       ",\"edge\":\"%s\",\"x\":%d,\"y\":%d,\"w\":%d,"
                       "\"h\":%d}",
                       EDGE_NAMES[z->edge], z->x, z->y, z->w, z->h);
  }
  ctui_wm_buf_add(b, "]}}", 3);
}

int ctui_wm_layout_state_read(const CTUI_WM_JSON *msg,
                              CTUI_WM_LAYOUT_STATE *st) {
  const CTUI_WM_JSON *l = ctui_wm_json_get(msg, "layout");
  if (!l || l->type != CTUI_WM_JSON_OBJECT) {
    return -1;
  }
  memset(st, 0, sizeof *st);
  snprintf(st->screen, sizeof st->screen, "%s",
           ctui_wm_json_str(ctui_wm_json_get(l, "screen"), ""));
  st->w = ctui_wm_json_int(ctui_wm_json_get(l, "w"), 0);
  st->h = ctui_wm_json_int(ctui_wm_json_get(l, "h"), 0);
  st->scale = ctui_wm_json_num(ctui_wm_json_get(l, "scale"), 1);
  st->unsaved = ctui_wm_json_bool(ctui_wm_json_get(l, "unsaved"), 0);
  const CTUI_WM_JSON *zs = ctui_wm_json_get(l, "zones");
  for (int i = 0; zs && zs->type == CTUI_WM_JSON_ARRAY && i < zs->count &&
                  st->count < CTUI_WM_LAYOUT_MAX_ZONES;
       i++) {
    const CTUI_WM_JSON *v = &zs->items[i];
    CTUI_WM_LZONE *z = &st->zones[st->count++];
    snprintf(z->name, sizeof z->name, "%s",
             ctui_wm_json_str(ctui_wm_json_get(v, "name"), ""));
    const char *edge = ctui_wm_json_str(ctui_wm_json_get(v, "edge"), "none");
    for (int e = 0; e < 5; e++) {
      if (strcmp(edge, EDGE_NAMES[e]) == 0) {
        z->edge = (CTUI_WM_EDGE)e;
      }
    }
    z->x = ctui_wm_json_int(ctui_wm_json_get(v, "x"), 0);
    z->y = ctui_wm_json_int(ctui_wm_json_get(v, "y"), 0);
    z->w = ctui_wm_json_int(ctui_wm_json_get(v, "w"), 0);
    z->h = ctui_wm_json_int(ctui_wm_json_get(v, "h"), 0);
  }
  return 0;
}

/* --- writing it back --- */

typedef struct {
  size_t start, end;
  char text[48];
} EDIT;

static int resolve(CTUI_WM_LEN len, int of) {
  return (int)lround(len.percent ? len.value * of / 100.0 : len.value);
}

/* px as a value written like v was; 0, or -1 if v can't be read */
static int format_like(const CTUI_WM_JSON *v, int px, int of, char *out,
                       size_t cap) {
  CTUI_WM_LEN len;
  if (ctui_wm_len_parse(v, &len) != 0) {
    return -1;
  }
  if (v->type == CTUI_WM_JSON_NUMBER) {
    snprintf(out, cap, "%d", px);
    return 0;
  }
  if (!len.percent) {
    size_t n = strlen(v->string);
    int unit = n >= 2 && strcmp(v->string + n - 2, "px") == 0;
    snprintf(out, cap, "\"%d%s\"", px, unit ? "px" : "");
    return 0;
  }
  /* the fewest decimals that still come out as px */
  for (int d = 0; d <= 6; d++) {
    double scale = pow(10, d);
    double p = round(px * 100.0 / of * scale) / scale;
    if (resolve((CTUI_WM_LEN){.value = p, .percent = 1}, of) == px || d == 6) {
      snprintf(out, cap, "\"%.*f%%\"", d, p);
      return 0;
    }
  }
  return -1;
}

static int edit_cmp(const void *a, const void *b) {
  const EDIT *x = a, *y = b;
  return x->start < y->start ? 1 : x->start > y->start ? -1 : 0;
}

/* one rect key: an edit if its value resolves to something else than px */
static int want(const CTUI_WM_JSON *rect, const char *key, int px, int of,
                EDIT *edits, int *count, int max, char *err, size_t cap,
                const char *zone) {
  const CTUI_WM_JSON *v = ctui_wm_json_get(rect, key);
  CTUI_WM_LEN len;
  if (!v || ctui_wm_len_parse(v, &len) != 0) {
    snprintf(err, cap, "zone \"%s\": no valid rect.%s", zone, key);
    return -1;
  }
  if (resolve(len, of) == px) {
    return 0;
  }
  if (*count >= max) {
    snprintf(err, cap, "too many changes");
    return -1;
  }
  EDIT *e = &edits[(*count)++];
  e->start = v->start;
  e->end = v->end;
  return format_like(v, px, of, e->text, sizeof e->text);
}

char *ctui_wm_layout_rewrite(const char *text, const char *screen,
                             const CTUI_WM_LZONE *zones, int n, int out_w,
                             int out_h, char *err, size_t err_cap) {
  char perr[256];
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, perr, sizeof perr);
  if (!doc) {
    snprintf(err, err_cap, "%s", perr);
    return NULL;
  }
  const CTUI_WM_JSON *scr =
      ctui_wm_json_get(ctui_wm_json_get(doc, "screens"), screen);
  const CTUI_WM_JSON *zs = ctui_wm_json_get(scr, "zones");
  int max = n * 4 + 1, count = 0, rc = 0;
  EDIT *edits = calloc((size_t)max, sizeof(*edits));
  if (!zs) {
    snprintf(err, err_cap, "no screen \"%s\" with \"zones\"", screen);
    rc = -1;
  }
  for (int i = 0; rc == 0 && i < n; i++) {
    const CTUI_WM_LZONE *z = &zones[i];
    for (int j = 0; j < i; j++) {
      if (strcmp(zones[j].name, z->name) == 0) {
        snprintf(err, err_cap, "zone \"%s/%s\" given twice", screen, z->name);
        rc = -1;
      }
    }
    if (rc != 0) {
      break;
    }
    const CTUI_WM_JSON *rect =
        ctui_wm_json_get(ctui_wm_json_get(zs, z->name), "rect");
    if (!rect) {
      snprintf(err, err_cap, "no zone \"%s/%s\" with a \"rect\"", screen,
               z->name);
      rc = -1;
      break;
    }
    switch (z->edge) {
    case CTUI_WM_EDGE_TOP:
    case CTUI_WM_EDGE_BOTTOM:
      rc = want(rect, "height", z->h, out_h, edits, &count, max, err, err_cap,
                z->name);
      break;
    case CTUI_WM_EDGE_LEFT:
    case CTUI_WM_EDGE_RIGHT:
      rc = want(rect, "width", z->w, out_w, edits, &count, max, err, err_cap,
                z->name);
      break;
    case CTUI_WM_EDGE_NONE:
      rc = want(rect, "x", z->x, out_w, edits, &count, max, err, err_cap,
                z->name);
      rc = rc ? rc
              : want(rect, "y", z->y, out_h, edits, &count, max, err, err_cap,
                     z->name);
      rc = rc ? rc
              : want(rect, "w", z->w, out_w, edits, &count, max, err, err_cap,
                     z->name);
      rc = rc ? rc
              : want(rect, "h", z->h, out_h, edits, &count, max, err, err_cap,
                     z->name);
      break;
    }
  }
  ctui_wm_json_free(doc);
  if (rc != 0) {
    free(edits);
    return NULL;
  }
  /* filled back to front, the edits sorted last first */
  qsort(edits, (size_t)count, sizeof(*edits), edit_cmp);
  size_t tail = strlen(text), total = tail;
  for (int i = 0; i < count; i++) {
    if (edits[i].end > (i ? edits[i - 1].start : tail)) {
      snprintf(err, err_cap, "two changes to one value");
      free(edits);
      return NULL;
    }
    total = total - (edits[i].end - edits[i].start) + strlen(edits[i].text);
  }
  char *res = malloc(total + 1);
  size_t w = total;
  res[w] = '\0';
  for (int i = 0; i < count; i++) {
    size_t keep = tail - edits[i].end;
    w -= keep;
    memcpy(res + w, text + edits[i].end, keep);
    size_t tl = strlen(edits[i].text);
    w -= tl;
    memcpy(res + w, edits[i].text, tl);
    tail = edits[i].start;
  }
  memcpy(res, text, tail);
  free(edits);
  return res;
}
