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

static int side_vertical(CTUI_WM_LSIDE lside) {
  return lside == CTUI_WM_LSIDE_LEFT || lside == CTUI_WM_LSIDE_RIGHT;
}

/* the extent of a side along its line, [*lo, *hi) */
static void side_span(const CTUI_WM_LZONE *z, CTUI_WM_LSIDE lside, int *lo,
                      int *hi) {
  *lo = side_vertical(lside) ? z->y : z->x;
  *hi = *lo + (side_vertical(lside) ? z->h : z->w);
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

static int find(SIDE *side, int i) {
  while (side[i].group != i) {
    side[i].group = side[side[i].group].group;
    i = side[i].group;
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

  const CTUI_WM_LZONE *a_zone = &zones[a->zone];
  const CTUI_WM_LZONE *b_zone = &zones[b->zone];
  int between = ctui_wm_layout_side_pos(b_zone, b->side) -
                ctui_wm_layout_side_pos(a_zone, a->side);
  int alo;
  int ahi;
  int blo;
  int bhi;

  side_span(a_zone, a->side, &alo, &ahi);
  side_span(b_zone, b->side, &blo, &bhi);
  int lo = alo > blo ? alo : blo;
  int hi = ahi < bhi ? ahi : bhi;

  return between >= 0 && between <= gap && hi > lo;
}

int ctui_wm_layout_handles(const CTUI_WM_LZONE *zones, int total, int gap,
                           CTUI_WM_LHANDLE *out, int max) {
  SIDE *all_sides = calloc((size_t)(total ? total : 1) * 4, sizeof(*all_sides));
  int count = 0;

  for (int i = 0; i < total; i++) {
    CTUI_WM_LSIDE sides[4];
    int side_count = zone_sides(&zones[i], sides);

    for (int j = 0; j < side_count; j++) {
      all_sides[count] = (SIDE){i, sides[j], count};
      count++;
    }
  }

  for (int i = 0; i < count; i++) {
    for (int j = 0; j < count; j++) {
      if (facing(zones, &all_sides[i], &all_sides[j], gap)) {
        all_sides[find(all_sides, j)].group = find(all_sides, i);
      }
    }
  }

  int handles = 0;
  for (int i = 0; i < count; i++) {
    if (find(all_sides, i) != i || handles >= max) {
      continue;
    }

    CTUI_WM_LHANDLE *h = &out[handles++];
    memset(h, 0, sizeof *h);
    h->vertical = side_vertical(all_sides[i].side);
    int pmin = 0;
    int pmax = 0;

    for (int j = 0; j < count; j++) {
      if (find(all_sides, j) != i || h->count >= CTUI_WM_LAYOUT_MAX_MEMBERS) {
        continue;
      }

      const CTUI_WM_LZONE *z = &zones[all_sides[j].zone];
      int pos = ctui_wm_layout_side_pos(z, all_sides[j].side);
      int lo;
      int hi;
      side_span(z, all_sides[j].side, &lo, &hi);

      if (!h->count) {
        pmin = pmax = pos;
        h->lo = lo;
        h->hi = hi;
      }

      pmin = pos < pmin ? pos : pmin;
      pmax = pos > pmax ? pos : pmax;
      h->lo = lo < h->lo ? lo : h->lo;
      h->hi = hi > h->hi ? hi : h->hi;
      h->m[h->count].zone = all_sides[j].zone;
      h->m[h->count].side = all_sides[j].side;
      h->count++;
    }

    h->pos = (pmin + pmax) / 2;
  }

  free(all_sides);
  return handles;
}

int ctui_wm_layout_move(CTUI_WM_LZONE *zones, int total,
                        const CTUI_WM_LHANDLE *h, int delta, int out_w,
                        int out_h, int min) {
  int lo = -1000000;
  int hi = 1000000;

  for (int i = 0; i < h->count; i++) {
    if (h->m[i].zone < 0 || h->m[i].zone >= total) {
      return 0;
    }

    const CTUI_WM_LZONE *z = &zones[h->m[i].zone];
    /* this member's range for delta */
    int a;
    int b;

    switch (h->m[i].side) {
    case CTUI_WM_LSIDE_LEFT:
      a = -z->x;
      b = z->w - min;
      break;
    case CTUI_WM_LSIDE_RIGHT:
      a = min - z->w;
      b = out_w - z->x - z->w;
      break;
    case CTUI_WM_LSIDE_TOP:
      a = -z->y;
      b = z->h - min;
      break;
    default:
      a = min - z->h;
      b = out_h - z->y - z->h;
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
      z->x += delta;
      z->w -= delta;
      break;
    case CTUI_WM_LSIDE_RIGHT:
      z->w += delta;
      break;
    case CTUI_WM_LSIDE_TOP:
      z->y += delta;
      z->h -= delta;
      break;
    case CTUI_WM_LSIDE_BOTTOM:
      z->h += delta;
      break;
    }
  }

  return delta;
}

int ctui_wm_layout_zones(const CTUI_WM_CONFIG *config, const char *screen,
                         int out_w, int out_h, CTUI_WM_LZONE *out, int max) {
  int count = 0;
  for (int screen_at = 0; screen_at < config->screen_count; screen_at++) {
    const CTUI_WM_SCREEN *screen_conf = &config->screens[screen_at];
    if (strcmp(screen_conf->name, screen) != 0) {
      continue;
    }

    for (int z = 0; z < screen_conf->zone_count && count < max; z++) {
      if (screen_conf->zones[z].backdrop) {
        continue;
      }

      CTUI_WM_RECT rect =
          ctui_wm_zone_rect(&screen_conf->zones[z], out_w, out_h);
      CTUI_WM_LZONE *zone = &out[count++];

      memset(zone, 0, sizeof *zone);
      snprintf(zone->name, sizeof zone->name, "%s", screen_conf->zones[z].name);
      zone->edge = screen_conf->zones[z].edge;
      zone->x = rect.x;
      zone->y = rect.y;
      zone->w = rect.w;
      zone->h = rect.h;
    }
  }

  return count;
}

/* --- the hub message --- */

static const char *EDGE_NAMES[] = {"none", "top", "bottom", "left", "right"};

void ctui_wm_layout_state_write(CTUI_BUF *buf, const CTUI_WM_LAYOUT_STATE *st) {
  ctui_buf_printf(buf, "{\"layout\":{\"screen\":");
  ctui_json_quote(buf, st->screen);
  ctui_buf_printf(buf,
                  ",\"w\":%d,\"h\":%d,\"scale\":%g,\"unsaved\":%s,"
                  "\"zones\":[",
                  st->w, st->h, st->scale, st->unsaved ? "true" : "false");

  for (int i = 0; i < st->count; i++) {
    const CTUI_WM_LZONE *z = &st->zones[i];
    ctui_buf_printf(buf, "%s{\"name\":", i ? "," : "");
    ctui_json_quote(buf, z->name);
    ctui_buf_printf(buf,
                    ",\"edge\":\"%s\",\"x\":%d,\"y\":%d,\"w\":%d,"
                    "\"h\":%d}",
                    EDGE_NAMES[z->edge], z->x, z->y, z->w, z->h);
  }

  ctui_buf_add(buf, "]}}", 3);
}

int ctui_wm_layout_state_read(const CTUI_JSON *msg, CTUI_WM_LAYOUT_STATE *st) {
  const CTUI_JSON *list = ctui_json_get(msg, "layout");
  if (!list || list->type != CTUI_JSON_OBJECT) {
    return -1;
  }

  memset(st, 0, sizeof *st);
  snprintf(st->screen, sizeof st->screen, "%s",
           ctui_json_str(ctui_json_get(list, "screen"), ""));
  st->w = ctui_json_int(ctui_json_get(list, "w"), 0);
  st->h = ctui_json_int(ctui_json_get(list, "h"), 0);
  st->scale = ctui_json_num(ctui_json_get(list, "scale"), 1);
  st->unsaved = ctui_json_bool(ctui_json_get(list, "unsaved"), 0);
  const CTUI_JSON *zones_json = ctui_json_get(list, "zones");

  for (int i = 0; zones_json && zones_json->type == CTUI_JSON_ARRAY &&
                  i < zones_json->count && st->count < CTUI_WM_LAYOUT_MAX_ZONES;
       i++) {
    const CTUI_JSON *value = &zones_json->items[i];
    CTUI_WM_LZONE *z = &st->zones[st->count++];
    snprintf(z->name, sizeof z->name, "%s",
             ctui_json_str(ctui_json_get(value, "name"), ""));
    const char *edge = ctui_json_str(ctui_json_get(value, "edge"), "none");

    for (int entry_at = 0; entry_at < 5; entry_at++) {
      if (strcmp(edge, EDGE_NAMES[entry_at]) == 0) {
        z->edge = (CTUI_WM_EDGE)entry_at;
      }
    }

    z->x = ctui_json_int(ctui_json_get(value, "x"), 0);
    z->y = ctui_json_int(ctui_json_get(value, "y"), 0);
    z->w = ctui_json_int(ctui_json_get(value, "w"), 0);
    z->h = ctui_json_int(ctui_json_get(value, "h"), 0);
  }

  return 0;
}

/* --- writing it back --- */

typedef struct {
  size_t start, end;
  char text[48];
} EDIT;

static int resolve(CTUI_WM_LEN len, int whole) {
  return (int)lround(len.percent ? len.value * whole / 100.0 : len.value);
}

/* px as a value written like `value` was; 0, or -1 if `value` can't be read */
static int format_like(const CTUI_JSON *value, int px, int whole, char *out,
                       size_t cap) {
  CTUI_WM_LEN len;
  if (ctui_wm_len_parse(value, &len) != 0) {
    return -1;
  }

  if (value->type == CTUI_JSON_NUMBER) {
    snprintf(out, cap, "%d", px);
    return 0;
  }

  if (!len.percent) {
    size_t text_len = strlen(value->string);
    int unit = text_len >= 2 && strcmp(value->string + text_len - 2, "px") == 0;

    snprintf(out, cap, "\"%d%s\"", px, unit ? "px" : "");
    return 0;
  }

  /* the fewest decimals that still come out as px */
  for (int digits = 0; digits <= 6; digits++) {
    double scale = pow(10, digits);
    double percent = round(px * 100.0 / whole * scale) / scale;

    if (resolve((CTUI_WM_LEN){.value = percent, .percent = 1}, whole) == px ||
        digits == 6) {
      snprintf(out, cap, "\"%.*f%%\"", digits, percent);
      return 0;
    }
  }

  return -1;
}

static int edit_cmp(const void *a, const void *b) {
  const EDIT *x = a;
  const EDIT *y = b;
  return x->start < y->start ? 1 : x->start > y->start ? -1 : 0;
}

/* one rect key: an edit if its value resolves to something else than px */
static int want(const CTUI_JSON *rect, const char *key, int px, int whole,
                EDIT *edits, int *count, int max, char *err, size_t cap,
                const char *zone) {
  const CTUI_JSON *value = ctui_json_get(rect, key);
  CTUI_WM_LEN len;

  if (!value || ctui_wm_len_parse(value, &len) != 0) {
    snprintf(err, cap, "zone \"%s\": no valid rect.%s", zone, key);
    return -1;
  }

  if (resolve(len, whole) == px) {
    return 0;
  }

  if (*count >= max) {
    snprintf(err, cap, "too many changes");
    return -1;
  }

  EDIT *edit = &edits[(*count)++];
  edit->start = value->start;
  edit->end = value->end;

  return format_like(value, px, whole, edit->text, sizeof edit->text);
}

char *ctui_wm_layout_rewrite(const char *text, const char *screen,
                             const CTUI_WM_LZONE *zones, int zone_count,
                             int out_w, int out_h, char *err, size_t err_cap) {
  char perr[256];
  CTUI_JSON *doc = ctui_json_parse(text, perr, sizeof perr);

  if (!doc) {
    snprintf(err, err_cap, "%s", perr);
    return NULL;
  }

  const CTUI_JSON *scr = ctui_json_get(ctui_json_get(doc, "screens"), screen);
  const CTUI_JSON *zones_json = ctui_json_get(scr, "zones");
  int max = zone_count * 4 + 1;
  int count = 0;
  int rc = 0;
  EDIT *edits = calloc((size_t)max, sizeof(*edits));

  if (!zones_json) {
    snprintf(err, err_cap, "no screen \"%s\" with \"zones\"", screen);
    rc = -1;
  }

  for (int i = 0; rc == 0 && i < zone_count; i++) {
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

    const CTUI_JSON *rect =
        ctui_json_get(ctui_json_get(zones_json, z->name), "rect");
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

  ctui_json_free(doc);
  if (rc != 0) {
    free(edits);
    return NULL;
  }

  /* filled back to front, the edits sorted last first */
  qsort(edits, (size_t)count, sizeof(*edits), edit_cmp);
  size_t tail = strlen(text);
  size_t total = tail;

  for (int i = 0; i < count; i++) {
    if (edits[i].end > (i ? edits[i - 1].start : tail)) {
      snprintf(err, err_cap, "two changes to one value");
      free(edits);
      return NULL;
    }

    total = total - (edits[i].end - edits[i].start) + strlen(edits[i].text);
  }

  char *buf = malloc(total + 1);
  size_t w = total;

  buf[w] = '\0';
  for (int i = 0; i < count; i++) {
    size_t keep = tail - edits[i].end;
    w -= keep;
    memcpy(buf + w, text + edits[i].end, keep);
    size_t len = strlen(edits[i].text);

    w -= len;
    memcpy(buf + w, edits[i].text, len);
    tail = edits[i].start;
  }

  memcpy(buf, text, tail);
  free(edits);
  return buf;
}
