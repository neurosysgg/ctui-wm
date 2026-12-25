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
    {"vpn", "Mullvad and WireGuard: tunnels, where they exit", NULL, NULL},
    {"clipboard", "the clipboard history", NULL, NULL},
    {"sysmon", "CPU, memory, GPU, network at a glance", NULL, NULL},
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
                               const char *a, const char *b, const char *cur) {
  int count = 0;
  for (; count < z->n; count++) {
    out[count] = z->el[count];
  }

  const char *more[] = {a, b, cur};
  for (int i = 0; i < 3 && more[i]; i++) {
    out[count++] = more[i];
  }

  out[count] = NULL;
  return out;
}

void ctui_wm_zpath_push(CTUI_WM_ZPATH *z, const char *key, int item) {
  if (z->n >= CTUI_WM_ZPATH_MAX) {
    return;
  }

  if (key) {
    snprintf(z->el[z->n], sizeof z->el[0], "%s", key);
  }

  else {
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

static const CTUI_JSON *walk(const CTUI_JSON *doc, const CTUI_WM_ZPATH *z) {
  const CTUI_JSON *value = doc;
  for (int i = 0; value && i < z->n; i++) {
    const char *end = z->el[i];
    if (end[0] == '[' && value->type == CTUI_JSON_ARRAY) {
      int number = atoi(end + 1);
      value =
          number >= 0 && number < value->count ? &value->items[number] : NULL;
    }

    else {
      value = ctui_json_get(value, end);
    }
  }

  return value;
}

/* --- summaries --- */

static int is_container(const CTUI_JSON *w) {
  const char *kind = ctui_json_str(ctui_json_get(w, "widget"), "");
  const CTUI_JSON *child = ctui_json_get(w, "children");
  return (strcmp(kind, "row") == 0 || strcmp(kind, "column") == 0) && child &&
         child->type == CTUI_JSON_ARRAY;
}

/* a value in a line: strings bare, the rest as the config writes it */
static void inline_value(const CTUI_JSON *value, char *out, size_t cap) {
  if (value->type == CTUI_JSON_STRING) {
    snprintf(out, cap, "%s", value->string);
    return;
  }

  CTUI_BUF buf = {0};
  ctui_wm_jsonedit_write(&buf, value, "");
  snprintf(out, cap, "%s", buf.s ? buf.s : "");

  for (char *c = out; *c; c++) {
    *c = *c == '\n' ? ' ' : *c;
  }

  free(buf.s);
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

static void holds(const CTUI_JSON *content, char *out, size_t cap) {
  const char *kind = ctui_json_str(ctui_json_get(content, "widget"), "?");
  size_t len = 0;

  out[0] = '\0';
  append(out, cap, &len, "%s%s", kind, "");

  if (!is_container(content)) {
    return;
  }

  const CTUI_JSON *child = ctui_json_get(content, "children");
  for (int i = 0; i < child->count; i++) {
    append(out, cap, &len, "%s%s", i ? ", " : ": ",
           ctui_json_str(ctui_json_get(&child->items[i], "widget"), "?"));
  }
}

static void where(const CTUI_JSON *rect, char *out, size_t cap, int *edge) {
  const char *end = ctui_json_str(ctui_json_get(rect, "edge"), NULL);
  /* (vals[] below) */
  char a[32] = "";
  char b[32] = "";
  char cur[32] = "";
  char desc[32] = "";
  *edge = end != NULL;
  const char *keys[4] = {"x", "y", "w", "h"};
  char *vals[4] = {a, b, cur, desc};

  if (end) {
    const CTUI_JSON *len = ctui_json_get(
        rect, strcmp(end, "left") == 0 || strcmp(end, "right") == 0 ? "width"
                                                                    : "height");
    if (len) {
      inline_value(len, a, sizeof a);
    }

    else {
      snprintf(a, sizeof a, "?");
    }

    snprintf(out, cap, "%s edge, %s", end, a);
    return;
  }

  for (int i = 0; i < 4; i++) {
    const CTUI_JSON *value = ctui_json_get(rect, keys[i]);
    if (value) {
      inline_value(value, vals[i], 32);
    }

    else {
      snprintf(vals[i], 32, "?");
    }
  }

  snprintf(out, cap, "%s, %s, %s × %s", a, b, cur, desc);
}

int ctui_wm_zones_load(const CTUI_JSON *doc, CTUI_WM_ZONE_LIST *out) {
  *out = (CTUI_WM_ZONE_LIST){0};
  const CTUI_JSON *screen = ctui_json_get(doc, "screens");

  for (int i = 0;
       screen && screen->type == CTUI_JSON_OBJECT && i < screen->count; i++) {
    const CTUI_JSON *zones = ctui_json_get(&screen->items[i], "zones");
    for (int j = 0;
         zones && zones->type == CTUI_JSON_OBJECT && j < zones->count; j++) {
      CTUI_WM_ZONE_ITEM *item =
          realloc(out->items, (size_t)(out->count + 1) * sizeof *out->items);
      if (!item) {
        return -1;
      }

      out->items = item;
      CTUI_WM_ZONE_ITEM *zone_item = &out->items[out->count++];
      memset(zone_item, 0, sizeof *zone_item);
      const CTUI_JSON *z = &zones->items[j];
      const CTUI_JSON *content = ctui_json_get(z, "content");

      snprintf(zone_item->screen, sizeof zone_item->screen, "%s",
               screen->keys[i]);
      snprintf(zone_item->zone, sizeof zone_item->zone, "%s", zones->keys[j]);
      where(ctui_json_get(z, "rect"), zone_item->where, sizeof zone_item->where,
            &zone_item->edge);
      holds(content, zone_item->holds, sizeof zone_item->holds);
      zone_item->container = is_container(content);
      zone_item->terminal =
          strcmp(ctui_json_str(ctui_json_get(content, "widget"), ""),
                 "terminal") == 0;
    }
  }

  return 0;
}

void ctui_wm_zones_free(CTUI_WM_ZONE_LIST *list) {
  free(list->items);
  *list = (CTUI_WM_ZONE_LIST){0};
}

/* --- a zone's widgets --- */

static void widget_item(const CTUI_JSON *w, CTUI_WM_WIDGET_ITEM *item) {
  memset(item, 0, sizeof *item);
  snprintf(item->widget, sizeof item->widget, "%s",
           ctui_json_str(ctui_json_get(w, "widget"), "?"));
  const CTUI_JSON *size = ctui_json_get(w, "size");

  if (size) {
    inline_value(size, item->size, sizeof item->size);
  }

  item->container = is_container(w);
  size_t len = 0;

  for (int i = 0; w->type == CTUI_JSON_OBJECT && i < w->count; i++) {
    const char *key = w->keys[i];
    if (strcmp(key, "widget") == 0 || strcmp(key, "size") == 0) {
      continue;
    }

    char value[160];
    if (strcmp(key, "children") == 0 && item->container) {
      snprintf(value, sizeof value, "%d widgets (enter)", w->items[i].count);
    }

    else {
      inline_value(&w->items[i], value, sizeof value);
    }

    append(item->options, sizeof item->options, &len, len ? ", %s" : "%s", key,
           "");
    append(item->options, sizeof item->options, &len, ": %s%s", value, "");
  }
}

int ctui_wm_widgets_load(const CTUI_JSON *doc, const CTUI_WM_ZPATH *at,
                         CTUI_WM_WIDGET_LIST *out) {
  *out = (CTUI_WM_WIDGET_LIST){0};
  const CTUI_JSON *w = walk(doc, at);

  if (!w || w->type != CTUI_JSON_OBJECT) {
    return -1;
  }

  snprintf(out->kind, sizeof out->kind, "%s",
           ctui_json_str(ctui_json_get(w, "widget"), "?"));
  out->container = is_container(w);
  const CTUI_JSON *child = out->container ? ctui_json_get(w, "children") : NULL;
  int total = child ? child->count : 1;

  out->items = calloc((size_t)total + 1, sizeof *out->items);
  if (!out->items) {
    return -1;
  }

  for (int i = 0; i < total; i++) {
    widget_item(child ? &child->items[i] : w, &out->items[i]);
  }

  out->count = total;
  return 0;
}

void ctui_wm_widgets_free(CTUI_WM_WIDGET_LIST *list) {
  free(list->items);
  *list = (CTUI_WM_WIDGET_LIST){0};
}

char *ctui_wm_widgets_insert(const char *text, const CTUI_WM_ZPATH *at, int i,
                             const CTUI_JSON *widget, char *err, size_t cap) {
  const char *json_path[CTUI_WM_ZPATH_MAX + 4];
  return ctui_wm_jsonedit_insert(
      text, ptrs(at, json_path, "children", NULL, NULL), i, widget, err, cap);
}

char *ctui_wm_widgets_remove(const char *text, const CTUI_WM_ZPATH *at, int i,
                             char *err, size_t cap) {
  CTUI_JSON *doc = ctui_json_parse(text, err, cap);
  const CTUI_JSON *w = doc ? walk(doc, at) : NULL;
  const CTUI_JSON *child = w ? ctui_json_get(w, "children") : NULL;
  int count = child && child->type == CTUI_JSON_ARRAY ? child->count : 0;

  ctui_json_free(doc);
  if (count <= 1) {
    snprintf(err, cap, "a row or column needs a widget in it");
    return NULL;
  }

  char idx[16];
  snprintf(idx, sizeof idx, "[%d]", i);
  const char *json_path[CTUI_WM_ZPATH_MAX + 4];

  return ctui_wm_jsonedit_remove(
      text, ptrs(at, json_path, "children", idx, NULL), err, cap);
}

char *ctui_wm_widgets_swap(const char *text, const CTUI_WM_ZPATH *at, int i,
                           char *err, size_t cap) {
  const char *json_path[CTUI_WM_ZPATH_MAX + 4];
  return ctui_wm_jsonedit_swap(
      text, ptrs(at, json_path, "children", NULL, NULL), i, err, cap);
}

int ctui_wm_widgets_check_size(const char *size, char *err, size_t cap) {
  if (!size[0]) {
    return 0;
  }

  char *end;
  double number = strtod(size, &end);
  int ok = end != size && number >= 0 &&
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
  const char *json_path[CTUI_WM_ZPATH_MAX + 4];

  ptrs(at, json_path, "children", idx, "size");
  if (!size[0]) {
    return ctui_wm_jsonedit_remove(text, json_path, err, cap);
  }

  char *end;
  double value = strtod(size, &end);
  CTUI_JSON val =
      *end ? (CTUI_JSON){.type = CTUI_JSON_STRING, .string = (char *)size}
           : (CTUI_JSON){.type = CTUI_JSON_NUMBER, .number = value};

  return ctui_wm_jsonedit_set(text, json_path, &val, err, cap);
}

/* --- a widget's own settings --- */

/* the widget object: at itself, or child i of it */
static const CTUI_JSON *widget_at(const CTUI_JSON *doc, const CTUI_WM_ZPATH *at,
                                  int container, int i) {
  const CTUI_JSON *w = walk(doc, at);
  if (w && container) {
    const CTUI_JSON *child = ctui_json_get(w, "children");
    w = child && child->type == CTUI_JSON_ARRAY && i >= 0 && i < child->count
            ? &child->items[i]
            : NULL;
  }

  return w && w->type == CTUI_JSON_OBJECT ? w : NULL;
}

int ctui_wm_widget_opts(const CTUI_JSON *doc, const CTUI_WM_ZPATH *at,
                        int container, int i, CTUI_WM_WIDGET_OPT *out,
                        int max) {
  const CTUI_JSON *w = widget_at(doc, at, container, i);
  if (!w) {
    return -1;
  }

  int total = 0;
  for (int k = 0; k < w->count && total < max; k++) {
    const char *key = w->keys[k];
    if (!strcmp(key, "widget") || !strcmp(key, "children") ||
        !strcmp(key, "size")) {
      continue;
    }

    CTUI_WM_WIDGET_OPT *opt = &out[total++];
    snprintf(opt->key, sizeof opt->key, "%s", key);
    opt->is_string = w->items[k].type == CTUI_JSON_STRING;

    if (opt->is_string) {
      snprintf(opt->value, sizeof opt->value, "%s", w->items[k].string);
    }

    else {
      CTUI_BUF buf = {0};
      ctui_json_write(&buf, &w->items[k]);
      snprintf(opt->value, sizeof opt->value, "%s", buf.s ? buf.s : "");
      free(buf.s);
    }
  }

  return total;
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
  const char *json_path[CTUI_WM_ZPATH_MAX + 4];

  if (container) {
    ptrs(at, json_path, "children", idx, key);
  }

  else {
    ptrs(at, json_path, key, NULL, NULL);
  }

  if (!value[0]) {
    return ctui_wm_jsonedit_remove(text, json_path, err, cap);
  }

  CTUI_JSON str = {.type = CTUI_JSON_STRING, .string = (char *)value};
  if (is_string == 1) {
    return ctui_wm_jsonedit_set(text, json_path, &str, err, cap);
  }

  char why[128];
  CTUI_JSON *val = ctui_json_parse(value, why, sizeof why);

  if (!val && is_string == 0) {
    snprintf(err, cap, "%s: not JSON (%s)", key, why);
    return NULL;
  }

  char *out = ctui_wm_jsonedit_set(text, json_path, val ? val : &str, err, cap);
  ctui_json_free(val);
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

char *ctui_wm_zone_new(const char *text, const CTUI_JSON *doc,
                       const char *screen, const char *zone,
                       const CTUI_JSON *content, char *err, size_t cap) {
  if (ctui_wm_zone_check_name(zone, err, cap) != 0) {
    return NULL;
  }

  const CTUI_JSON *zones = ctui_json_get(
      ctui_json_get(ctui_json_get(doc, "screens"), screen), "zones");
  if (ctui_json_get(zones, zone)) {
    snprintf(err, cap, "%s has a zone called %s", screen, zone);
    return NULL;
  }

  /* {"rect": {"x": "40%", "y": "40%", "w": "20%", "h": "20%"},
   *  "content": content} */
  static const char *const RECT_KEYS[] = {"x", "y", "w", "h"};
  static const char *const RECT_VALUES[] = {"40%", "40%", "20%", "20%"};
  CTUI_JSON rect_values[4];
  char *rect_keys[4];

  for (int k = 0; k < 4; k++) {
    rect_keys[k] = (char *)RECT_KEYS[k];
    rect_values[k] =
        (CTUI_JSON){.type = CTUI_JSON_STRING, .string = (char *)RECT_VALUES[k]};
  }

  CTUI_JSON zone_values[2] = {{.type = CTUI_JSON_OBJECT,
                               .count = 4,
                               .items = rect_values,
                               .keys = rect_keys},
                              *content};
  char *zone_keys[2] = {"rect", "content"};
  CTUI_JSON z = {.type = CTUI_JSON_OBJECT,
                 .count = 2,
                 .items = zone_values,
                 .keys = zone_keys};
  const char *json_path[] = {"screens", screen, "zones", zone, NULL};

  return ctui_wm_jsonedit_set(text, json_path, &z, err, cap);
}

char *ctui_wm_zone_delete(const char *text, const char *screen,
                          const char *zone, char *err, size_t cap) {
  const char *json_path[] = {"screens", screen, "zones", zone, NULL};
  return ctui_wm_jsonedit_remove(text, json_path, err, cap);
}

char *ctui_wm_screen_new(const char *text, const CTUI_JSON *doc,
                         const char *screen, char *err, size_t cap) {
  if (ctui_wm_zone_check_name(screen, err, cap) != 0) {
    return NULL;
  }

  if (ctui_json_get(ctui_json_get(doc, "screens"), screen)) {
    snprintf(err, cap, "%s is set up already", screen);
    return NULL;
  }

  /* {"zones": {"top": {"rect": {"edge": "top", "height": "28px"},
   *                    "content": {"widget": "clock"}}}} */
  CTUI_JSON rect_values[2] = {{.type = CTUI_JSON_STRING, .string = "top"},
                              {.type = CTUI_JSON_STRING, .string = "28px"}};
  char *rect_keys[2] = {"edge", "height"};
  CTUI_JSON clock = {.type = CTUI_JSON_STRING, .string = "clock"};
  char *content_keys[1] = {"widget"};
  CTUI_JSON topbar_values[2] = {{.type = CTUI_JSON_OBJECT,
                                 .count = 2,
                                 .items = rect_values,
                                 .keys = rect_keys},
                                {.type = CTUI_JSON_OBJECT,
                                 .count = 1,
                                 .items = &clock,
                                 .keys = content_keys}};
  char *topbar_keys[2] = {"rect", "content"};
  CTUI_JSON top = {.type = CTUI_JSON_OBJECT,
                   .count = 2,
                   .items = topbar_values,
                   .keys = topbar_keys};
  char *zsk[1] = {"top"};
  CTUI_JSON zones = {
      .type = CTUI_JSON_OBJECT, .count = 1, .items = &top, .keys = zsk};
  char *screen_keys[1] = {"zones"};
  CTUI_JSON scr = {.type = CTUI_JSON_OBJECT,
                   .count = 1,
                   .items = &zones,
                   .keys = screen_keys};
  const char *json_path[] = {"screens", screen, NULL};

  return ctui_wm_jsonedit_set(text, json_path, &scr, err, cap);
}

char *ctui_wm_screen_delete(const char *text, const char *screen, char *err,
                            size_t cap) {
  const char *json_path[] = {"screens", screen, NULL};
  return ctui_wm_jsonedit_remove(text, json_path, err, cap);
}
