/* ctui-settings' Zones page model: see zones.h */
#define _GNU_SOURCE /* strdup */
#include "zones.h"

#include "base/jsonedit.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const CTUI_WM_WIDGET_KIND ctui_wm_widget_kinds[] = {
    {"clock", "the time (strftime \"format\")", NULL, NULL},
    {"windowlist", "the open windows (needs \"windows\")", NULL, NULL},
    {"tasks", "a taskbar: pinned apps and windows", NULL, NULL},
    {"notifications", "the notification history", NULL, NULL},
    {"tray", "the system tray's icons", NULL, NULL},
    {"media", "the media player", NULL, NULL},
    {"volume", "audio devices and streams", NULL, NULL},
    {"network", "NetworkManager: wired, Wi-Fi", NULL, NULL},
    {"battery", "power profiles, brightness, batteries", NULL, NULL},
    {"bluetooth", "Bluetooth devices", NULL, NULL},
    {"devices", "removable drives", NULL, NULL},
    {"clipboard", "the clipboard history", NULL, NULL},
    {"weather", "open-meteo's forecast", "location",
     "Where: a place name (\"Springfield, US\" picks among namesakes)."},
    {"viz", "the audio visualizer (plugin)", NULL, NULL},
    {"wiz", "smart lights' controls (plugin, \"lights\")", NULL, NULL},
    {"label", "one line of text", "text", "The label's text."},
    {"text", "wrapped text", "text", "The text (\\n starts a line)."},
    {"art", "text art for empty space", "text",
     "The art, inline (\\n between lines); \"image\" or \"file\" by hand."},
    {"column", "widgets top to bottom", NULL, NULL},
    {"row", "widgets left to right", NULL, NULL},
};
const int ctui_wm_widget_kind_count =
    sizeof ctui_wm_widget_kinds / sizeof *ctui_wm_widget_kinds;

/* --- paths --- */

/* z's elements as a NULL-terminated path in out, plus extra ones */
static const char *const *ptrs(const CTUI_WM_ZPATH *z, const char **out,
                               const char *a, const char *b, const char *c) {
  int n = 0;
  for (; n < z->n; n++) {
    out[n] = z->el[n];
  }
  const char *more[] = {a, b, c};
  for (int i = 0; i < 3 && more[i]; i++) {
    out[n++] = more[i];
  }
  out[n] = NULL;
  return out;
}

void ctui_wm_zpath_push(CTUI_WM_ZPATH *z, const char *key, int item) {
  if (z->n >= CTUI_WM_ZPATH_MAX) {
    return;
  }
  if (key) {
    snprintf(z->el[z->n], sizeof z->el[0], "%s", key);
  } else {
    snprintf(z->el[z->n], sizeof z->el[0], "[%d]", item);
  }
  z->n++;
}

void ctui_wm_zpath_pop(CTUI_WM_ZPATH *z) {
  if (z->n > 0) {
    z->n--;
  }
}

void ctui_wm_zpath_content(CTUI_WM_ZPATH *z, const char *screen,
                           const char *zone) {
  z->n = 0;
  ctui_wm_zpath_push(z, "screens", 0);
  ctui_wm_zpath_push(z, screen, 0);
  ctui_wm_zpath_push(z, "zones", 0);
  ctui_wm_zpath_push(z, zone, 0);
  ctui_wm_zpath_push(z, "content", 0);
}

static const CTUI_WM_JSON *walk(const CTUI_WM_JSON *doc,
                                const CTUI_WM_ZPATH *z) {
  const CTUI_WM_JSON *v = doc;
  for (int i = 0; v && i < z->n; i++) {
    const char *e = z->el[i];
    if (e[0] == '[' && v->type == CTUI_WM_JSON_ARRAY) {
      int k = atoi(e + 1);
      v = k >= 0 && k < v->count ? &v->items[k] : NULL;
    } else {
      v = ctui_wm_json_get(v, e);
    }
  }
  return v;
}

/* --- summaries --- */

static int is_container(const CTUI_WM_JSON *w) {
  const char *kind = ctui_wm_json_str(ctui_wm_json_get(w, "widget"), "");
  const CTUI_WM_JSON *c = ctui_wm_json_get(w, "children");
  return (strcmp(kind, "row") == 0 || strcmp(kind, "column") == 0) && c &&
         c->type == CTUI_WM_JSON_ARRAY;
}

/* a value in a line: strings bare, the rest as the config writes it */
static void inline_value(const CTUI_WM_JSON *v, char *out, size_t cap) {
  if (v->type == CTUI_WM_JSON_STRING) {
    snprintf(out, cap, "%s", v->string);
    return;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_jsonedit_write(&b, v, "");
  snprintf(out, cap, "%s", b.s ? b.s : "");
  for (char *c = out; *c; c++) {
    *c = *c == '\n' ? ' ' : *c;
  }
  free(b.s);
}

static void append(char *out, size_t cap, size_t *len, const char *fmt,
                   const char *a, const char *b) {
  if (*len < cap) {
    int w = snprintf(out + *len, cap - *len, fmt, a, b);
    *len += w > 0 ? (size_t)w : 0;
  }
  if (*len >= cap) {
    *len = cap;
  }
}

static void holds(const CTUI_WM_JSON *content, char *out, size_t cap) {
  const char *kind =
      ctui_wm_json_str(ctui_wm_json_get(content, "widget"), "?");
  size_t len = 0;
  out[0] = '\0';
  append(out, cap, &len, "%s%s", kind, "");
  if (!is_container(content)) {
    return;
  }
  const CTUI_WM_JSON *c = ctui_wm_json_get(content, "children");
  for (int i = 0; i < c->count; i++) {
    append(out, cap, &len, "%s%s", i ? ", " : ": ",
           ctui_wm_json_str(ctui_wm_json_get(&c->items[i], "widget"), "?"));
  }
}

static void where(const CTUI_WM_JSON *rect, char *out, size_t cap, int *edge) {
  const char *e = ctui_wm_json_str(ctui_wm_json_get(rect, "edge"), NULL);
  char a[32], b[32], c[32], d[32];
  *edge = e != NULL;
  const char *keys[4] = {"x", "y", "w", "h"};
  char *vals[4] = {a, b, c, d};
  if (e) {
    const CTUI_WM_JSON *len = ctui_wm_json_get(
        rect, strcmp(e, "left") == 0 || strcmp(e, "right") == 0 ? "width"
                                                                : "height");
    if (len) {
      inline_value(len, a, sizeof a);
    } else {
      snprintf(a, sizeof a, "?");
    }
    snprintf(out, cap, "%s edge, %s", e, a);
    return;
  }
  for (int i = 0; i < 4; i++) {
    const CTUI_WM_JSON *v = ctui_wm_json_get(rect, keys[i]);
    if (v) {
      inline_value(v, vals[i], 32);
    } else {
      snprintf(vals[i], 32, "?");
    }
  }
  snprintf(out, cap, "%s, %s, %s × %s", a, b, c, d);
}

int ctui_wm_zones_load(const CTUI_WM_JSON *doc, CTUI_WM_ZONE_LIST *out) {
  *out = (CTUI_WM_ZONE_LIST){0};
  const CTUI_WM_JSON *sc = ctui_wm_json_get(doc, "screens");
  for (int i = 0; sc && sc->type == CTUI_WM_JSON_OBJECT && i < sc->count;
       i++) {
    const CTUI_WM_JSON *zs = ctui_wm_json_get(&sc->items[i], "zones");
    for (int j = 0; zs && zs->type == CTUI_WM_JSON_OBJECT && j < zs->count;
         j++) {
      CTUI_WM_ZONE_ITEM *n =
          realloc(out->items, (size_t)(out->count + 1) * sizeof *out->items);
      if (!n) {
        return -1;
      }
      out->items = n;
      CTUI_WM_ZONE_ITEM *it = &out->items[out->count++];
      memset(it, 0, sizeof *it);
      const CTUI_WM_JSON *z = &zs->items[j];
      const CTUI_WM_JSON *content = ctui_wm_json_get(z, "content");
      snprintf(it->screen, sizeof it->screen, "%s", sc->keys[i]);
      snprintf(it->zone, sizeof it->zone, "%s", zs->keys[j]);
      where(ctui_wm_json_get(z, "rect"), it->where, sizeof it->where,
            &it->edge);
      holds(content, it->holds, sizeof it->holds);
      it->container = is_container(content);
      it->terminal = strcmp(ctui_wm_json_str(ctui_wm_json_get(content,
                                                               "widget"),
                                             ""),
                            "terminal") == 0;
    }
  }
  return 0;
}

void ctui_wm_zones_free(CTUI_WM_ZONE_LIST *l) {
  free(l->items);
  *l = (CTUI_WM_ZONE_LIST){0};
}

/* --- a zone's widgets --- */

static void widget_item(const CTUI_WM_JSON *w, CTUI_WM_WIDGET_ITEM *it) {
  memset(it, 0, sizeof *it);
  snprintf(it->widget, sizeof it->widget, "%s",
           ctui_wm_json_str(ctui_wm_json_get(w, "widget"), "?"));
  const CTUI_WM_JSON *size = ctui_wm_json_get(w, "size");
  if (size) {
    inline_value(size, it->size, sizeof it->size);
  }
  it->container = is_container(w);
  size_t len = 0;
  for (int i = 0; w->type == CTUI_WM_JSON_OBJECT && i < w->count; i++) {
    const char *k = w->keys[i];
    if (strcmp(k, "widget") == 0 || strcmp(k, "size") == 0) {
      continue;
    }
    char v[160];
    if (strcmp(k, "children") == 0 && it->container) {
      snprintf(v, sizeof v, "%d widgets (enter)", w->items[i].count);
    } else {
      inline_value(&w->items[i], v, sizeof v);
    }
    append(it->options, sizeof it->options, &len, len ? ", %s" : "%s", k,
           "");
    append(it->options, sizeof it->options, &len, ": %s%s", v, "");
  }
}

int ctui_wm_widgets_load(const CTUI_WM_JSON *doc, const CTUI_WM_ZPATH *at,
                         CTUI_WM_WIDGET_LIST *out) {
  *out = (CTUI_WM_WIDGET_LIST){0};
  const CTUI_WM_JSON *w = walk(doc, at);
  if (!w || w->type != CTUI_WM_JSON_OBJECT) {
    return -1;
  }
  snprintf(out->kind, sizeof out->kind, "%s",
           ctui_wm_json_str(ctui_wm_json_get(w, "widget"), "?"));
  out->container = is_container(w);
  const CTUI_WM_JSON *c = out->container ? ctui_wm_json_get(w, "children")
                                         : NULL;
  int n = c ? c->count : 1;
  out->items = calloc((size_t)n + 1, sizeof *out->items);
  if (!out->items) {
    return -1;
  }
  for (int i = 0; i < n; i++) {
    widget_item(c ? &c->items[i] : w, &out->items[i]);
  }
  out->count = n;
  return 0;
}

void ctui_wm_widgets_free(CTUI_WM_WIDGET_LIST *l) {
  free(l->items);
  *l = (CTUI_WM_WIDGET_LIST){0};
}

char *ctui_wm_widgets_insert(const char *text, const CTUI_WM_ZPATH *at,
                             int i, const CTUI_WM_JSON *widget, char *err,
                             size_t cap) {
  const char *p[CTUI_WM_ZPATH_MAX + 4];
  return ctui_wm_jsonedit_insert(text, ptrs(at, p, "children", NULL, NULL),
                                 i, widget, err, cap);
}

char *ctui_wm_widgets_remove(const char *text, const CTUI_WM_ZPATH *at,
                             int i, char *err, size_t cap) {
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, err, cap);
  const CTUI_WM_JSON *w = doc ? walk(doc, at) : NULL;
  const CTUI_WM_JSON *c = w ? ctui_wm_json_get(w, "children") : NULL;
  int count = c && c->type == CTUI_WM_JSON_ARRAY ? c->count : 0;
  ctui_wm_json_free(doc);
  if (count <= 1) {
    snprintf(err, cap, "a row or column needs a widget in it");
    return NULL;
  }
  char idx[16];
  snprintf(idx, sizeof idx, "[%d]", i);
  const char *p[CTUI_WM_ZPATH_MAX + 4];
  return ctui_wm_jsonedit_remove(text, ptrs(at, p, "children", idx, NULL),
                                 err, cap);
}

char *ctui_wm_widgets_swap(const char *text, const CTUI_WM_ZPATH *at, int i,
                           char *err, size_t cap) {
  const char *p[CTUI_WM_ZPATH_MAX + 4];
  return ctui_wm_jsonedit_swap(text, ptrs(at, p, "children", NULL, NULL), i,
                               err, cap);
}

int ctui_wm_widgets_check_size(const char *size, char *err, size_t cap) {
  if (!size[0]) {
    return 0;
  }
  char *end;
  double v = strtod(size, &end);
  int ok = end != size && v >= 0 &&
           (!*end || strcmp(end, "%") == 0 || strcmp(end, "px") == 0) &&
           !isspace((unsigned char)size[0]);
  if (!ok) {
    snprintf(err, cap, "a size is cells (8) or a share (\"45%%\")");
    return -1;
  }
  return 0;
}

char *ctui_wm_widgets_size(const char *text, const CTUI_WM_ZPATH *at, int i,
                           const char *size, char *err, size_t cap) {
  if (ctui_wm_widgets_check_size(size, err, cap) != 0) {
    return NULL;
  }
  char idx[16];
  snprintf(idx, sizeof idx, "[%d]", i);
  const char *p[CTUI_WM_ZPATH_MAX + 4];
  ptrs(at, p, "children", idx, "size");
  if (!size[0]) {
    return ctui_wm_jsonedit_remove(text, p, err, cap);
  }
  char *end;
  double v = strtod(size, &end);
  CTUI_WM_JSON val = *end ? (CTUI_WM_JSON){.type = CTUI_WM_JSON_STRING,
                                           .string = (char *)size}
                          : (CTUI_WM_JSON){.type = CTUI_WM_JSON_NUMBER,
                                           .number = v};
  return ctui_wm_jsonedit_set(text, p, &val, err, cap);
}

/* --- a widget's own settings --- */

/* the widget object: at itself, or child i of it */
static const CTUI_WM_JSON *widget_at(const CTUI_WM_JSON *doc,
                                     const CTUI_WM_ZPATH *at, int container,
                                     int i) {
  const CTUI_WM_JSON *w = walk(doc, at);
  if (w && container) {
    const CTUI_WM_JSON *c = ctui_wm_json_get(w, "children");
    w = c && c->type == CTUI_WM_JSON_ARRAY && i >= 0 && i < c->count
            ? &c->items[i]
            : NULL;
  }
  return w && w->type == CTUI_WM_JSON_OBJECT ? w : NULL;
}

int ctui_wm_widget_opts(const CTUI_WM_JSON *doc, const CTUI_WM_ZPATH *at,
                        int container, int i, CTUI_WM_WIDGET_OPT *out,
                        int max) {
  const CTUI_WM_JSON *w = widget_at(doc, at, container, i);
  if (!w) {
    return -1;
  }
  int n = 0;
  for (int k = 0; k < w->count && n < max; k++) {
    const char *key = w->keys[k];
    if (!strcmp(key, "widget") || !strcmp(key, "children") ||
        !strcmp(key, "size")) {
      continue;
    }
    CTUI_WM_WIDGET_OPT *o = &out[n++];
    snprintf(o->key, sizeof o->key, "%s", key);
    o->is_string = w->items[k].type == CTUI_WM_JSON_STRING;
    if (o->is_string) {
      snprintf(o->value, sizeof o->value, "%s", w->items[k].string);
    } else {
      CTUI_WM_BUF b = {0};
      ctui_wm_json_write(&b, &w->items[k]);
      snprintf(o->value, sizeof o->value, "%s", b.s ? b.s : "");
      free(b.s);
    }
  }
  return n;
}

char *ctui_wm_widget_opt_set(const char *text, const CTUI_WM_ZPATH *at,
                             int container, int i, const char *key,
                             const char *value, int is_string, char *err,
                             size_t cap) {
  if (!key[0] || !strcmp(key, "widget") || !strcmp(key, "children")) {
    snprintf(err, cap, "not a setting of its own: \"%s\"", key);
    return NULL;
  }
  char idx[16];
  snprintf(idx, sizeof idx, "[%d]", i);
  const char *p[CTUI_WM_ZPATH_MAX + 4];
  if (container) {
    ptrs(at, p, "children", idx, key);
  } else {
    ptrs(at, p, key, NULL, NULL);
  }
  if (!value[0]) {
    return ctui_wm_jsonedit_remove(text, p, err, cap);
  }
  CTUI_WM_JSON str = {.type = CTUI_WM_JSON_STRING, .string = (char *)value};
  if (is_string == 1) {
    return ctui_wm_jsonedit_set(text, p, &str, err, cap);
  }
  char why[128];
  CTUI_WM_JSON *v = ctui_wm_json_parse(value, why, sizeof why);
  if (!v && is_string == 0) {
    snprintf(err, cap, "%s: not JSON (%s)", key, why);
    return NULL;
  }
  char *out = ctui_wm_jsonedit_set(text, p, v ? v : &str, err, cap);
  ctui_wm_json_free(v);
  return out;
}

/* --- zones and screens --- */

int ctui_wm_zone_check_name(const char *name, char *err, size_t cap) {
  if (!name[0] || name[0] == '.' || strchr(name, '/') || strlen(name) > 60) {
    snprintf(err, cap, "a name without \"/\", not starting with \".\"");
    return -1;
  }
  return 0;
}

char *ctui_wm_zone_new(const char *text, const CTUI_WM_JSON *doc,
                       const char *screen, const char *zone,
                       const CTUI_WM_JSON *content, char *err, size_t cap) {
  if (ctui_wm_zone_check_name(zone, err, cap) != 0) {
    return NULL;
  }
  const CTUI_WM_JSON *zones = ctui_wm_json_get(
      ctui_wm_json_get(ctui_wm_json_get(doc, "screens"), screen), "zones");
  if (ctui_wm_json_get(zones, zone)) {
    snprintf(err, cap, "%s has a zone called %s", screen, zone);
    return NULL;
  }
  /* {"rect": {"x": "40%", "y": "40%", "w": "20%", "h": "20%"},
   *  "content": content} */
  static const char *const RK[] = {"x", "y", "w", "h"};
  static const char *const RV[] = {"40%", "40%", "20%", "20%"};
  CTUI_WM_JSON rv[4];
  char *rk[4];
  for (int k = 0; k < 4; k++) {
    rk[k] = (char *)RK[k];
    rv[k] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_STRING, .string = (char *)RV[k]};
  }
  CTUI_WM_JSON zv[2] = {
      {.type = CTUI_WM_JSON_OBJECT, .count = 4, .items = rv, .keys = rk},
      *content};
  char *zk[2] = {"rect", "content"};
  CTUI_WM_JSON z = {.type = CTUI_WM_JSON_OBJECT, .count = 2, .items = zv,
                    .keys = zk};
  const char *p[] = {"screens", screen, "zones", zone, NULL};
  return ctui_wm_jsonedit_set(text, p, &z, err, cap);
}

char *ctui_wm_zone_delete(const char *text, const char *screen,
                          const char *zone, char *err, size_t cap) {
  const char *p[] = {"screens", screen, "zones", zone, NULL};
  return ctui_wm_jsonedit_remove(text, p, err, cap);
}

char *ctui_wm_screen_new(const char *text, const CTUI_WM_JSON *doc,
                         const char *screen, char *err, size_t cap) {
  if (ctui_wm_zone_check_name(screen, err, cap) != 0) {
    return NULL;
  }
  if (ctui_wm_json_get(ctui_wm_json_get(doc, "screens"), screen)) {
    snprintf(err, cap, "%s is set up already", screen);
    return NULL;
  }
  /* {"zones": {"top": {"rect": {"edge": "top", "height": "28px"},
   *                    "content": {"widget": "clock"}}}} */
  CTUI_WM_JSON rv[2] = {{.type = CTUI_WM_JSON_STRING, .string = "top"},
                        {.type = CTUI_WM_JSON_STRING, .string = "28px"}};
  char *rk[2] = {"edge", "height"};
  CTUI_WM_JSON clock = {.type = CTUI_WM_JSON_STRING, .string = "clock"};
  char *ck[1] = {"widget"};
  CTUI_WM_JSON tv[2] = {
      {.type = CTUI_WM_JSON_OBJECT, .count = 2, .items = rv, .keys = rk},
      {.type = CTUI_WM_JSON_OBJECT, .count = 1, .items = &clock, .keys = ck}};
  char *tk[2] = {"rect", "content"};
  CTUI_WM_JSON top = {.type = CTUI_WM_JSON_OBJECT, .count = 2, .items = tv,
                      .keys = tk};
  char *zsk[1] = {"top"};
  CTUI_WM_JSON zones = {.type = CTUI_WM_JSON_OBJECT, .count = 1, .items = &top,
                        .keys = zsk};
  char *sk[1] = {"zones"};
  CTUI_WM_JSON scr = {.type = CTUI_WM_JSON_OBJECT, .count = 1, .items = &zones,
                      .keys = sk};
  const char *p[] = {"screens", screen, NULL};
  return ctui_wm_jsonedit_set(text, p, &scr, err, cap);
}

char *ctui_wm_screen_delete(const char *text, const char *screen, char *err,
                            size_t cap) {
  const char *p[] = {"screens", screen, NULL};
  return ctui_wm_jsonedit_remove(text, p, err, cap);
}
