/* ctui-settings' Window rules page model: see wmrules.h */
#define _GNU_SOURCE /* strdup */
#include "wmrules.h"

#include "jsonedit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int tri(const CTUI_WM_JSON *v) {
  return !v || v->type != CTUI_WM_JSON_BOOL ? -1 : v->boolean;
}

int ctui_wm_rules_load(const CTUI_WM_JSON *doc, CTUI_WM_RULE_LIST *out) {
  *out = (CTUI_WM_RULE_LIST){0};
  const CTUI_WM_JSON *r =
      ctui_wm_json_get(ctui_wm_json_get(doc, "wm"), "rules");
  if (!r || r->type != CTUI_WM_JSON_ARRAY) {
    return 0;
  }
  for (int i = 0; i < r->count; i++) {
    const CTUI_WM_JSON *o = &r->items[i];
    if (o->type != CTUI_WM_JSON_OBJECT) {
      continue;
    }
    int k = ctui_wm_rules_add(out);
    if (k < 0) {
      return -1;
    }
    CTUI_WM_RULE_ITEM *it = &out->items[k];
    snprintf(it->app_id, sizeof it->app_id, "%s",
             ctui_wm_json_str(ctui_wm_json_get(o, "app_id"), ""));
    it->frame = tri(ctui_wm_json_get(o, "frame"));
    it->floating = tri(ctui_wm_json_get(o, "float"));
    snprintf(it->zone, sizeof it->zone, "%s",
             ctui_wm_json_str(ctui_wm_json_get(o, "zone"), ""));
    snprintf(it->output, sizeof it->output, "%s",
             ctui_wm_json_str(ctui_wm_json_get(o, "output"), ""));
  }
  return 0;
}

void ctui_wm_rules_free(CTUI_WM_RULE_LIST *l) {
  free(l->items);
  *l = (CTUI_WM_RULE_LIST){0};
}

int ctui_wm_rules_add(CTUI_WM_RULE_LIST *l) {
  CTUI_WM_RULE_ITEM *n =
      realloc(l->items, (size_t)(l->count + 1) * sizeof *l->items);
  if (!n) {
    return -1;
  }
  l->items = n;
  l->items[l->count] = (CTUI_WM_RULE_ITEM){.frame = -1, .floating = -1};
  return l->count++;
}

void ctui_wm_rules_remove(CTUI_WM_RULE_LIST *l, int i) {
  if (i < 0 || i >= l->count) {
    return;
  }
  memmove(&l->items[i], &l->items[i + 1],
          (size_t)(l->count - i - 1) * sizeof *l->items);
  l->count--;
}

int ctui_wm_rules_move(CTUI_WM_RULE_LIST *l, int i, int by) {
  int j = i + by;
  if (i < 0 || i >= l->count || j < 0 || j >= l->count) {
    return i;
  }
  CTUI_WM_RULE_ITEM t = l->items[i];
  l->items[i] = l->items[j];
  l->items[j] = t;
  return j;
}

char *ctui_wm_rules_write(const char *text, const CTUI_WM_RULE_LIST *l,
                          char *err, size_t cap) {
  const char *path[] = {"wm", "rules", NULL};
  if (l->count == 0) {
    return ctui_wm_jsonedit_remove(text, path, err, cap);
  }
  /* the tree by hand: at most 5 members a rule, in the docs' order */
  CTUI_WM_JSON *objs = calloc((size_t)l->count, sizeof *objs);
  CTUI_WM_JSON *vals = calloc((size_t)l->count * 5, sizeof *vals);
  char **keys = calloc((size_t)l->count * 5, sizeof *keys);
  char *out = NULL;
  if (objs && vals && keys) {
    for (int i = 0; i < l->count; i++) {
      const CTUI_WM_RULE_ITEM *r = &l->items[i];
      CTUI_WM_JSON *v = &vals[i * 5];
      char **k = &keys[i * 5];
      int n = 0;
      k[n] = "app_id";
      v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_STRING,
                              .string = (char *)r->app_id};
      if (r->frame >= 0) {
        k[n] = "frame";
        v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_BOOL,
                                .boolean = r->frame};
      }
      if (r->floating >= 0) {
        k[n] = "float";
        v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_BOOL,
                                .boolean = r->floating};
      }
      if (r->zone[0]) {
        k[n] = "zone";
        v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_STRING,
                                .string = (char *)r->zone};
      }
      if (r->output[0]) {
        k[n] = "output";
        v[n++] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_STRING,
                                .string = (char *)r->output};
      }
      objs[i] = (CTUI_WM_JSON){.type = CTUI_WM_JSON_OBJECT, .items = v,
                               .keys = k, .count = n};
    }
    CTUI_WM_JSON arr = {.type = CTUI_WM_JSON_ARRAY, .items = objs,
                        .count = l->count};
    out = ctui_wm_jsonedit_set(text, path, &arr, err, cap);
  } else {
    snprintf(err, cap, "out of memory");
  }
  free(objs);
  free(vals);
  free(keys);
  return out;
}

void ctui_wm_rules_describe(const CTUI_WM_RULE_ITEM *r, char *out,
                            size_t cap) {
  size_t len = 0;
  out[0] = '\0';
#define ADD(...)                                                             \
  do {                                                                       \
    if (len < cap) {                                                         \
      len += (size_t)snprintf(out + len, cap - len, "%s", len ? ", " : "");  \
    }                                                                        \
    if (len < cap) {                                                         \
      len += (size_t)snprintf(out + len, cap - len, __VA_ARGS__);            \
    }                                                                        \
  } while (0)
  if (r->frame >= 0) {
    ADD("%s", r->frame ? "framed" : "no frame");
  }
  if (r->floating >= 0) {
    ADD("%s", r->floating ? "floats" : "tiled");
  }
  if (r->zone[0]) {
    ADD("zone %s", r->zone);
  }
  if (r->output[0]) {
    ADD("on %s", r->output);
  }
#undef ADD
}
