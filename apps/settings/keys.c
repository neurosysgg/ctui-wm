/* ctui-settings' Keys page model: see keys.h */
#define _GNU_SOURCE /* strdup */
#include "keys.h"

#include "base/jsonedit.h"
#include "rules.h" /* the river plugin's: its defaults and its parsing */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int same_key(const char *a, const char *b) {
  CTUI_WM_RWM_KEY a_key = {0};
  CTUI_WM_RWM_KEY kb = {0};

  if (ctui_wm_rwm_key_parse(a, &a_key) != 0 ||
      ctui_wm_rwm_key_parse(b, &kb) != 0) {
    return strcmp(a, b) == 0;
  }

  return ctui_wm_rwm_key_same(&a_key, &kb);
}

static const CTUI_JSON *keys_of(const CTUI_JSON *doc) {
  const CTUI_JSON *key = ctui_json_get(ctui_json_get(doc, "wm"), "keys");
  return key && key->type == CTUI_JSON_OBJECT ? key : NULL;
}

static CTUI_WM_KEYS_ITEM *grow(CTUI_WM_KEYS *keys) {
  CTUI_WM_KEYS_ITEM *item =
      realloc(keys->items, (size_t)(keys->count + 1) * sizeof *keys->items);
  if (!item) {
    return NULL;
  }

  keys->items = item;
  CTUI_WM_KEYS_ITEM *keys_item = &keys->items[keys->count++];

  memset(keys_item, 0, sizeof *keys_item);
  return keys_item;
}

int ctui_wm_keys_load(const CTUI_JSON *doc, CTUI_WM_KEYS *out) {
  *out = (CTUI_WM_KEYS){0};
  const char *key;
  const char *action;

  for (int i = 0; ctui_wm_rwm_default_key(i, &key, &action) == 0; i++) {
    CTUI_WM_KEYS_ITEM *item = grow(out);
    if (!item) {
      return -1;
    }

    snprintf(item->key, sizeof item->key, "%s", key);
    snprintf(item->action, sizeof item->action, "%s", action);
    snprintf(item->dflt, sizeof item->dflt, "%s", action);
  }

  const CTUI_JSON *keys = keys_of(doc);
  for (int j = 0; keys && j < keys->count; j++) {
    const char *spec = keys->keys[j];
    const char *act = ctui_json_str(&keys->items[j], NULL);
    int i = ctui_wm_keys_find(out, spec);
    CTUI_WM_KEYS_ITEM *keys_item = i >= 0 ? &out->items[i] : grow(out);

    if (!keys_item) {
      return -1;
    }

    snprintf(keys_item->key, sizeof keys_item->key, "%s", spec);
    snprintf(keys_item->action, sizeof keys_item->action, "%s", act ? act : "");
    keys_item->from = !keys_item->dflt[0]     ? CTUI_WM_KEYS_ADDED
                      : !keys_item->action[0] ? CTUI_WM_KEYS_UNBOUND
                      : strcmp(keys_item->action, keys_item->dflt) != 0
                          ? CTUI_WM_KEYS_CHANGED
                          : CTUI_WM_KEYS_DEFAULT;
    char err[8];

    keys_item->bad =
        !act || ctui_wm_keys_check_key(spec, err, sizeof err) != 0 ||
        (act[0] && ctui_wm_keys_check_action(act, err, sizeof err) != 0);
  }

  return 0;
}

void ctui_wm_keys_free(CTUI_WM_KEYS *keys) {
  free(keys->items);
  *keys = (CTUI_WM_KEYS){0};
}

int ctui_wm_keys_find(const CTUI_WM_KEYS *keys, const char *spec) {
  for (int i = 0; i < keys->count; i++) {
    if (same_key(keys->items[i].key, spec)) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_keys_check_key(const char *spec, char *err, size_t cap) {
  CTUI_WM_RWM_KEY key = {0};
  if (!spec[0] || ctui_wm_rwm_key_parse(spec, &key) != 0) {
    snprintf(err, cap,
             "no such key \"%s\": mod+mod+key, mods super ctrl alt shift, "
             "keys by xkb's names (q, return, f1)",
             spec);
    return -1;
  }

  return 0;
}

int ctui_wm_keys_check_action(const char *action, char *err, size_t cap) {
  CTUI_WM_RWM_KEY key = {0};
  if (ctui_wm_rwm_action_parse(action, &key) != 0) {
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

  CTUI_JSON *doc = ctui_json_parse(text, err, cap);
  if (!doc) {
    return NULL;
  }

  /* the default: what "back to it" and "the same as it" write nothing */
  const char *key;
  const char *dflt = NULL;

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
  const CTUI_JSON *keys = keys_of(doc);
  char *names[16];
  int total = 0;

  for (int j = 0; keys && j < keys->count && total < 16; j++) {
    if (same_key(keys->keys[j], spec)) {
      names[total++] = strdup(keys->keys[j]);
    }
  }

  ctui_json_free(doc);
  char *cur = strdup(text);

  /* the first kept (set in place) unless it all goes */
  for (int j = drop ? 0 : 1; cur && j < total; j++) {
    const char *path[] = {"wm", "keys", names[j], NULL};
    char *next = ctui_wm_jsonedit_remove(cur, path, err, cap);

    free(cur);
    cur = next;
  }

  if (cur && !drop) {
    const char *path[] = {"wm", "keys", total ? names[0] : spec, NULL};
    CTUI_JSON value = {.type = CTUI_JSON_STRING, .string = (char *)action};
    char *next = ctui_wm_jsonedit_set(cur, path, &value, err, cap);

    free(cur);
    cur = next;
  }

  for (int j = 0; j < total; j++) {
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
