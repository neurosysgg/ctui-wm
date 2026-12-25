/* ctui-settings' Window rules page model: see wmrules.h */
#define _GNU_SOURCE /* strdup */
#include "wmrules.h"

#include "base/jsonedit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int tri(const CTUI_JSON *value) {
  return !value || value->type != CTUI_JSON_BOOL ? -1 : value->boolean;
}

int ctui_wm_rules_load(const CTUI_JSON *doc, CTUI_WM_RULE_LIST *out) {
  *out = (CTUI_WM_RULE_LIST){0};
  const CTUI_JSON *rules_json =
      ctui_json_get(ctui_json_get(doc, "wm"), "rules");

  if (!rules_json || rules_json->type != CTUI_JSON_ARRAY) {
    return 0;
  }

  for (int i = 0; i < rules_json->count; i++) {
    const CTUI_JSON *object = &rules_json->items[i];
    if (object->type != CTUI_JSON_OBJECT) {
      continue;
    }

    int slot = ctui_wm_rules_add(out);
    if (slot < 0) {
      return -1;
    }

    CTUI_WM_RULE_ITEM *item = &out->items[slot];
    snprintf(item->app_id, sizeof item->app_id, "%s",
             ctui_json_str(ctui_json_get(object, "app_id"), ""));
    item->frame = tri(ctui_json_get(object, "frame"));
    item->floating = tri(ctui_json_get(object, "float"));
    snprintf(item->zone, sizeof item->zone, "%s",
             ctui_json_str(ctui_json_get(object, "zone"), ""));
    snprintf(item->output, sizeof item->output, "%s",
             ctui_json_str(ctui_json_get(object, "output"), ""));
  }

  return 0;
}

void ctui_wm_rules_free(CTUI_WM_RULE_LIST *list) {
  free(list->items);
  *list = (CTUI_WM_RULE_LIST){0};
}

int ctui_wm_rules_add(CTUI_WM_RULE_LIST *list) {
  CTUI_WM_RULE_ITEM *item =
      realloc(list->items, (size_t)(list->count + 1) * sizeof *list->items);
  if (!item) {
    return -1;
  }

  list->items = item;
  list->items[list->count] = (CTUI_WM_RULE_ITEM){.frame = -1, .floating = -1};
  return list->count++;
}

void ctui_wm_rules_remove(CTUI_WM_RULE_LIST *list, int i) {
  if (i < 0 || i >= list->count) {
    return;
  }

  memmove(&list->items[i], &list->items[i + 1],
          (size_t)(list->count - i - 1) * sizeof *list->items);
  list->count--;
}

int ctui_wm_rules_move(CTUI_WM_RULE_LIST *list, int i, int by) {
  int j = i + by;
  if (i < 0 || i >= list->count || j < 0 || j >= list->count) {
    return i;
  }

  CTUI_WM_RULE_ITEM item = list->items[i];
  list->items[i] = list->items[j];
  list->items[j] = item;

  return j;
}

/* rule `item` as a JSON object in `object` (vals, keys: 5 slots each,
 * pointing into `item`), the members in the docs' order */
static void rule_json(const CTUI_WM_RULE_ITEM *item, CTUI_JSON *object,
                      CTUI_JSON *value, char **keys) {
  int total = 0;
  keys[total] = "app_id";
  value[total++] =
      (CTUI_JSON){.type = CTUI_JSON_STRING, .string = (char *)item->app_id};

  if (item->frame >= 0) {
    keys[total] = "frame";
    value[total++] =
        (CTUI_JSON){.type = CTUI_JSON_BOOL, .boolean = item->frame};
  }

  if (item->floating >= 0) {
    keys[total] = "float";
    value[total++] =
        (CTUI_JSON){.type = CTUI_JSON_BOOL, .boolean = item->floating};
  }

  if (item->zone[0]) {
    keys[total] = "zone";
    value[total++] =
        (CTUI_JSON){.type = CTUI_JSON_STRING, .string = (char *)item->zone};
  }

  if (item->output[0]) {
    keys[total] = "output";
    value[total++] =
        (CTUI_JSON){.type = CTUI_JSON_STRING, .string = (char *)item->output};
  }

  *object = (CTUI_JSON){
      .type = CTUI_JSON_OBJECT, .items = value, .keys = keys, .count = total};
}

char *ctui_wm_rules_write(const char *text, const CTUI_WM_RULE_LIST *list,
                          char *err, size_t cap) {
  const char *path[] = {"wm", "rules", NULL};
  if (list->count == 0) {
    return ctui_wm_jsonedit_remove(text, path, err, cap);
  }

  CTUI_JSON *objs = calloc((size_t)list->count, sizeof *objs);
  CTUI_JSON *vals = calloc((size_t)list->count * 5, sizeof *vals);
  char **keys = calloc((size_t)list->count * 5, sizeof *keys);
  char *out = NULL;

  if (objs && vals && keys) {
    for (int i = 0; i < list->count; i++) {
      rule_json(&list->items[i], &objs[i], &vals[i * 5], &keys[i * 5]);
    }

    CTUI_JSON arr = {
        .type = CTUI_JSON_ARRAY, .items = objs, .count = list->count};
    out = ctui_wm_jsonedit_set(text, path, &arr, err, cap);
  }

  else {
    snprintf(err, cap, "out of memory");
  }

  free(objs);
  free(vals);
  free(keys);

  return out;
}

char *ctui_wm_rules_edit(const char *text, const CTUI_WM_RULE_LIST *list,
                         CTUI_WM_RULES_OP op, int i, char *err, size_t cap) {
  const char *path[] = {"wm", "rules", NULL};
  CTUI_JSON *doc = ctui_json_parse(text, err, cap);
  const CTUI_JSON *arr =
      doc ? ctui_json_get(ctui_json_get(doc, "wm"), "rules") : NULL;
  /* the config's list as `list` was before the change: else written whole */
  int before =
      list->count + (op == CTUI_WM_RULES_REMOVE) - (op == CTUI_WM_RULES_ADD);
  int items = arr && arr->type == CTUI_JSON_ARRAY ? arr->count : -1;
  int objects = items >= 0;

  for (int keys = 0; keys < items; keys++) {
    objects &= arr->items[keys].type == CTUI_JSON_OBJECT;
  }

  ctui_json_free(doc);
  if (!objects || items != before || list->count == 0) {
    return ctui_wm_rules_write(text, list, err, cap);
  }

  CTUI_JSON object;
  CTUI_JSON values[5];
  char *keys[5];
  char idx[16];
  snprintf(idx, sizeof idx, "[%d]", i);
  const char *item[] = {"wm", "rules", idx, NULL};

  switch (op) {
  case CTUI_WM_RULES_SET:
    rule_json(&list->items[i], &object, values, keys);
    return ctui_wm_jsonedit_set(text, item, &object, err, cap);
  case CTUI_WM_RULES_ADD:
    rule_json(&list->items[i], &object, values, keys);
    return ctui_wm_jsonedit_insert(text, path, i, &object, err, cap);
  case CTUI_WM_RULES_REMOVE:
    return ctui_wm_jsonedit_remove(text, item, err, cap);
  case CTUI_WM_RULES_SWAP:
    return ctui_wm_jsonedit_swap(text, path, i, err, cap);
  }

  return NULL;
}

void ctui_wm_rules_describe(const CTUI_WM_RULE_ITEM *item, char *out,
                            size_t cap) {
  size_t len = 0;
  out[0] = '\0';
#define ADD(...)                                                               \
  do {                                                                         \
    if (len < cap) {                                                           \
      len += (size_t)snprintf(out + len, cap - len, "%s", len ? ", " : "");    \
    }                                                                          \
    if (len < cap) {                                                           \
      len += (size_t)snprintf(out + len, cap - len, __VA_ARGS__);              \
    }                                                                          \
  } while (0)
  if (item->frame >= 0) {
    ADD("%s", item->frame ? "framed" : "no frame");
  }

  if (item->floating >= 0) {
    ADD("%s", item->floating ? "floats" : "tiled");
  }

  if (item->zone[0]) {
    ADD("zone %s", item->zone);
  }

  if (item->output[0]) {
    ADD("on %s", item->output);
  }
#undef ADD
}
