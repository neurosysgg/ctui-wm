#ifndef CTUI_WM_SETTINGS_XKB_H
#define CTUI_WM_SETTINGS_XKB_H

#include <stddef.h>

/* The keyboard layouts, variants and options xkb knows, from its rules
 * list (evdev.lst, the one river's keymaps are built with), so the input
 * page can name what a code means ("de" = German), check what's typed
 * before it's saved (a keymap that doesn't compile is refused by the WM
 * and the whole "wm" section with it), and offer a list to pick from. */
typedef struct {
  char *name; /* "de", "nodeadkeys", "caps:escape" */
  char *desc; /* "German", "German (no dead keys)", "Make Caps Lock ..." */
  /* a variant's layout ("de"); an option's group ("Caps Lock behavior") */
  char *of;
} CTUI_WM_XKB_ITEM;

typedef struct {
  CTUI_WM_XKB_ITEM *layouts, *variants, *options;
  int n_layouts, n_variants, n_options;
} CTUI_WM_XKB;

/* the rules list at path (NULL: xkb's evdev.lst, $XKB_CONFIG_ROOT or
 * /usr/share/X11/xkb): 0, or -1 if it can't be read (x left empty) */
int ctui_wm_xkb_load(CTUI_WM_XKB *x, const char *path);
void ctui_wm_xkb_free(CTUI_WM_XKB *x);

/* a variant's lookup needs its layout; layouts and options take NULL */
const CTUI_WM_XKB_ITEM *ctui_wm_xkb_find(const CTUI_WM_XKB_ITEM *items,
                                         int count, const char *name,
                                         const char *parent_name);

/* the keyboard settings as the config writes them ("us,de", ",nodeadkeys",
 * "caps:escape,compose:ralt") checked against the list: 0 with what they
 * mean in desc ("English (US), German"), or -1 with the problem in desc
 * ("no layout \"xx\""). Empty is fine (the default). A variant list goes
 * with the layout list: its n-th item is the n-th layout's. */
int ctui_wm_xkb_describe_layout(const CTUI_WM_XKB *x, const char *layouts,
                                char *desc, size_t cap);
int ctui_wm_xkb_describe_variant(const CTUI_WM_XKB *x, const char *layouts,
                                 const char *variants, char *desc, size_t cap);
int ctui_wm_xkb_describe_options(const CTUI_WM_XKB *x, const char *options,
                                 char *desc, size_t cap);

#endif
