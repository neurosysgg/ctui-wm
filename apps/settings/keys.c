/* ctui-settings' Keys page model: see keys.h */
#define _GNU_SOURCE /* strdup */
#include "keys.h"

#include "base/jsonedit.h"
#include "rules.h" /* the river plugin's: its defaults and its parsing */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int same_key(const char *a, const char *b) {
  CTUI_WM_RWM_KEY ka = {0}, kb = {0};
  if (ctui_wm_rwm_key_parse(a, &ka) != 0 ||
      ctui_wm_rwm_key_parse(b, &kb) != 0) {
    return strcmp(a, b) == 0;
  }
  return ctui_wm_rwm_key_same(&ka, &kb);
}

static const CTUI_WM_JSON *keys_of(const CTUI_WM_JSON *doc) {
  const CTUI_WM_JSON *k = ctui_wm_json_get(ctui_wm_json_get(doc, "wm"), "keys");
  return k && k->type == CTUI_WM_JSON_OBJECT ? k : NULL;
}

static CTUI_WM_KEYS_ITEM *grow(CTUI_WM_KEYS *k) {
  CTUI_WM_KEYS_ITEM *n =
      realloc(k->items, (size_t)(k->count + 1) * sizeof *k->items);
  if (!n) {
    return NULL;
  }
  k->items = n;
  CTUI_WM_KEYS_ITEM *it = &k->items[k->count++];
  memset(it, 0, sizeof *it);
  return it;
}

int ctui_wm_keys_load(const CTUI_WM_JSON *doc, CTUI_WM_KEYS *out) {
  *out = (CTUI_WM_KEYS){0};
  const char *key, *action;
  for (int i = 0; ctui_wm_rwm_default_key(i, &key, &action) == 0; i++) {
    CTUI_WM_KEYS_ITEM *it = grow(out);
    if (!it) {
      return -1;
    }
    snprintf(it->key, sizeof it->key, "%s", key);
    snprintf(it->action, sizeof it->action, "%s", action);
    snprintf(it->dflt, sizeof it->dflt, "%s", action);
  }
  const CTUI_WM_JSON *keys = keys_of(doc);
  for (int j = 0; keys && j < keys->count; j++) {
    const char *spec = keys->keys[j];
    const char *act = ctui_wm_json_str(&keys->items[j], NULL);
    int i = ctui_wm_keys_find(out, spec);
    CTUI_WM_KEYS_ITEM *it = i >= 0 ? &out->items[i] : grow(out);
    if (!it) {
      return -1;
    }
    snprintf(it->key, sizeof it->key, "%s", spec);
    snprintf(it->action, sizeof it->action, "%s", act ? act : "");
    it->from = !it->dflt[0]                        ? CTUI_WM_KEYS_ADDED
               : !it->action[0]                    ? CTUI_WM_KEYS_UNBOUND
               : strcmp(it->action, it->dflt) != 0 ? CTUI_WM_KEYS_CHANGED
                                                   : CTUI_WM_KEYS_DEFAULT;
    char err[8];
    it->bad = !act || ctui_wm_keys_check_key(spec, err, sizeof err) != 0 ||
              (act[0] && ctui_wm_keys_check_action(act, err, sizeof err) != 0);
  }
  return 0;
}

void ctui_wm_keys_free(CTUI_WM_KEYS *k) {
  free(k->items);
  *k = (CTUI_WM_KEYS){0};
}

int ctui_wm_keys_find(const CTUI_WM_KEYS *k, const char *spec) {
  for (int i = 0; i < k->count; i++) {
    if (same_key(k->items[i].key, spec)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_keys_check_key(const char *spec, char *err, size_t cap) {
  CTUI_WM_RWM_KEY k = {0};
  if (!spec[0] || ctui_wm_rwm_key_parse(spec, &k) != 0) {
    snprintf(err, cap,
             "no such key \"%s\": mod+mod+key, mods super ctrl alt shift, "
             "keys by xkb's names (q, return, f1)",
             spec);
    return -1;
  }
  return 0;
}

int ctui_wm_keys_check_action(const char *action, char *err, size_t cap) {
  CTUI_WM_RWM_KEY k = {0};
  if (ctui_wm_rwm_action_parse(action, &k) != 0) {
    snprintf(err, cap, "no such action \"%s\"", action);
    return -1;
  }
  return 0;
}

char *ctui_wm_keys_write(const char *text, const char *spec, const char *action,
                         char *err, size_t cap) {
  if (ctui_wm_keys_check_key(spec, err, cap) != 0 ||
      (action && action[0] &&
       ctui_wm_keys_check_action(action, err, cap) != 0)) {
    return NULL;
  }
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, err, cap);
  if (!doc) {
    return NULL;
  }
  /* the default: what "back to it" and "the same as it" write nothing */
  const char *key, *dflt = NULL;
  for (int i = 0; ctui_wm_rwm_default_key(i, &key, &dflt) == 0; i++) {
    if (same_key(key, spec)) {
      break;
    }
    dflt = NULL;
  }
  int drop =
      !action || (dflt && strcmp(action, dflt) == 0) || (!dflt && !action[0]);
  /* the config's members for this key, as it spells them (one, unless it
   * says the same key twice) */
  const CTUI_WM_JSON *keys = keys_of(doc);
  char *names[16];
  int n = 0;
  for (int j = 0; keys && j < keys->count && n < 16; j++) {
    if (same_key(keys->keys[j], spec)) {
      names[n++] = strdup(keys->keys[j]);
    }
  }
  ctui_wm_json_free(doc);
  char *cur = strdup(text);
  /* the first kept (set in place) unless it all goes */
  for (int j = drop ? 0 : 1; cur && j < n; j++) {
    const char *path[] = {"wm", "keys", names[j], NULL};
    char *next = ctui_wm_jsonedit_remove(cur, path, err, cap);
    free(cur);
    cur = next;
  }
  if (cur && !drop) {
    const char *path[] = {"wm", "keys", n ? names[0] : spec, NULL};
    CTUI_WM_JSON v = {.type = CTUI_WM_JSON_STRING, .string = (char *)action};
    char *next = ctui_wm_jsonedit_set(cur, path, &v, err, cap);
    free(cur);
    cur = next;
  }
  for (int j = 0; j < n; j++) {
    free(names[j]);
  }
  return cur;
}

void ctui_wm_keys_actions(char *out, size_t cap) {
  size_t len = 0;
  out[0] = '\0';
  int arg;
  const char *name;
  for (int i = 0; (name = ctui_wm_rwm_action_name(i, &arg)) && len < cap; i++) {
    len += (size_t)snprintf(out + len, cap - len, "%s%s%s", i ? ", " : "", name,
                            !arg                        ? ""
                            : strcmp(name, "zone") == 0 ? " NAME"
                            : strcmp(name, "media") == 0
                                ? " play-pause|next|previous|..."
                            : strcmp(name, "move") == 0 ? " left|right|up|down"
                                                        : " CMD");
  }
}
