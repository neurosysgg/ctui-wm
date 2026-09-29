#include "look/lookconf.h"

#include "base/config.h"

#include <stdio.h>
#include <string.h>

typedef struct {
  const char *key;
  size_t off;
  int lo, hi; /* hi 1 and lo 0 with boolean set: true/false */
  int boolean;
} FIELD;

static const FIELD FIELDS[] = {
    {"bevel", offsetof(CTUI_WM_LOOK, bevel), 0, 2, 0},
    {"groove", offsetof(CTUI_WM_LOOK, groove), 0, 2, 0},
    {"thumb", offsetof(CTUI_WM_LOOK, thumb), 0, 64, 0},
    {"chunk", offsetof(CTUI_WM_LOOK, chunk), 0, 64, 0},
    {"gap", offsetof(CTUI_WM_LOOK, gap), 0, 16, 0},
    {"corner", offsetof(CTUI_WM_LOOK, corner), 0, 4, 0},
    {"outline", offsetof(CTUI_WM_LOOK, outline), 0, 1, 1},
    {"panel", offsetof(CTUI_WM_LOOK, panel), 0, 1, 1},
};

static int base_of(const char *name, CTUI_WM_LOOK *out, char *err,
                   size_t err_cap) {
  if (ctui_wm_look_builtin(name, out) == 0) {
    return 0;
  }
  int n = snprintf(err, err_cap, "look: no look \"%s\" (", name);
  for (int i = 0; ctui_wm_look_names[i] && n >= 0 && (size_t)n < err_cap;
       i++) {
    n += snprintf(err + n, err_cap - (size_t)n, "%s%s", i ? ", " : "",
                  ctui_wm_look_names[i]);
  }
  if (n >= 0 && (size_t)n < err_cap) {
    snprintf(err + n, err_cap - (size_t)n, ")");
  }
  return -1;
}

static int colors(const CTUI_WM_JSON *c, CTUI_WM_LOOK *l, char *err,
                  size_t err_cap) {
  if (c->type != CTUI_WM_JSON_OBJECT) {
    snprintf(err, err_cap, "look: \"colors\" must be an object");
    return -1;
  }
  for (int i = 0; i < c->count; i++) {
    int r = ctui_wm_look_role(c->keys[i]);
    if (r < 0) {
      snprintf(err, err_cap, "look: no colour role \"%s\"", c->keys[i]);
      return -1;
    }
    const char *s = ctui_wm_json_str(&c->items[i], NULL);
    if (!s || ctui_wm_parse_rgb(s, l->color[r]) != 0) {
      snprintf(err, err_cap, "look: colors: \"%s\" is \"#rrggbb\"",
               c->keys[i]);
      return -1;
    }
  }
  return 0;
}

static int field(const CTUI_WM_JSON *v, const char *key, CTUI_WM_LOOK *l,
                 char *err, size_t err_cap) {
  for (size_t i = 0; i < sizeof FIELDS / sizeof *FIELDS; i++) {
    const FIELD *f = &FIELDS[i];
    if (strcmp(f->key, key) != 0) {
      continue;
    }
    int *dst = (int *)((char *)l + f->off);
    if (f->boolean) {
      if (v->type != CTUI_WM_JSON_BOOL) {
        snprintf(err, err_cap, "look: \"%s\" is true or false", key);
        return -1;
      }
      *dst = v->boolean;
      return 0;
    }
    if (v->type != CTUI_WM_JSON_NUMBER || v->number != (double)(int)v->number ||
        v->number < f->lo || v->number > f->hi) {
      snprintf(err, err_cap, "look: \"%s\" is a whole number from %d to %d",
               key, f->lo, f->hi);
      return -1;
    }
    *dst = (int)v->number;
    return 0;
  }
  snprintf(err, err_cap, "look: unknown setting \"%s\"", key);
  return -1;
}

int ctui_wm_look_parse(const CTUI_WM_JSON *v, CTUI_WM_LOOK *out, char *err,
                       size_t err_cap) {
  if (!v || v->type == CTUI_WM_JSON_NULL ||
      (v->type == CTUI_WM_JSON_BOOL && !v->boolean)) {
    return 0;
  }
  CTUI_WM_LOOK l;
  if (v->type == CTUI_WM_JSON_STRING) {
    if (base_of(v->string, &l, err, err_cap) != 0) {
      return -1;
    }
    *out = l;
    return 1;
  }
  if (v->type != CTUI_WM_JSON_OBJECT) {
    snprintf(err, err_cap,
             "\"look\" is a look's name or an object (\"base\", \"colors\", "
             "...)");
    return -1;
  }
  const CTUI_WM_JSON *base = ctui_wm_json_get(v, "base");
  if (base && base->type != CTUI_WM_JSON_STRING) {
    snprintf(err, err_cap, "look: \"base\" is a look's name");
    return -1;
  }
  if (base_of(base ? base->string : ctui_wm_look_names[0], &l, err, err_cap) !=
      0) {
    return -1;
  }
  for (int i = 0; i < v->count; i++) {
    const char *k = v->keys[i];
    int r = strcmp(k, "base") == 0     ? 0
            : strcmp(k, "colors") == 0 ? colors(&v->items[i], &l, err, err_cap)
                                       : field(&v->items[i], k, &l, err,
                                               err_cap);
    if (r != 0) {
      return -1;
    }
  }
  *out = l;
  return 1;
}
