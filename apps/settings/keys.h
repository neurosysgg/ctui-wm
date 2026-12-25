#ifndef CTUI_WM_SETTINGS_KEYS_H
#define CTUI_WM_SETTINGS_KEYS_H

#include "json/json.h"

#include <stddef.h>

/* ctui-settings' Keys page: the window manager's bindings as it will have
 * them, its defaults (plugins/river/rules.c) with the config's "wm"
 * "keys" over them, and each change written into "keys" in place. */

typedef enum {
  CTUI_WM_KEYS_DEFAULT, /* the window manager's, untouched */
  CTUI_WM_KEYS_CHANGED, /* a default the config binds to something else */
  CTUI_WM_KEYS_UNBOUND, /* a default the config unbinds ("") */
  CTUI_WM_KEYS_ADDED,   /* the config's own */
} CTUI_WM_KEYS_FROM;

typedef struct {
  char key[64];     /* as the config spells it, else the default's */
  char action[256]; /* what it does now; "" = nothing */
  char dflt[256];   /* the default's action; "" = not a default key */
  CTUI_WM_KEYS_FROM from;
  int bad; /* the config's key or action is one the WM refuses */
} CTUI_WM_KEYS_ITEM;

typedef struct {
  CTUI_WM_KEYS_ITEM *items;
  int count;
} CTUI_WM_KEYS;

/* the bindings doc (a parsed config, may be NULL) gives: the defaults in
 * their order, then the config's own in its. 0, or -1 (out of memory) */
int ctui_wm_keys_load(const CTUI_JSON *doc, CTUI_WM_KEYS *out);
void ctui_wm_keys_free(CTUI_WM_KEYS *keys);

/* the item that is key spec ("Super+Q" is "super+q"), or -1 */
int ctui_wm_keys_find(const CTUI_WM_KEYS *keys, const char *spec);

/* spec's key checked: 0, or -1 with why in err */
int ctui_wm_keys_check_key(const char *spec, char *err, size_t cap);
/* an action checked ("spawn foot"): 0, or -1 with why in err */
int ctui_wm_keys_check_action(const char *action, char *err, size_t cap);

/* text (the config) with key spec bound to action: "" unbinds it, NULL
 * goes back to the default (the config's binding goes). A binding the
 * same as the default's is written as no binding at all. The config's
 * spelling of the key is kept. A new string, or NULL with why in err */
char *ctui_wm_keys_write(const char *text, const char *spec, const char *action,
                         char *err, size_t cap);

/* the actions to pick from, as a help line ("launcher, clipboard, spawn
 * CMD, ...") */
void ctui_wm_keys_actions(char *out, size_t cap);

#endif
