#ifndef CTUI_WM_RWM_RULES_H
#define CTUI_WM_RWM_RULES_H

#include "base/config.h"
#include "input.h"

#include "look/look.h"

#include <stdint.h>

/* The river window manager's pieces that need no compositor: the "wm"
 * config (keys and what they do, borders, padding), and where a window
 * goes. rwm.c and rwm_*.c run them against river. */

/* river_seat_v1's modifier bits (the protocol's enum) */
#define CTUI_WM_RWM_SHIFT 1u
#define CTUI_WM_RWM_CTRL 4u
#define CTUI_WM_RWM_ALT 8u
#define CTUI_WM_RWM_SUPER 64u

typedef enum {
  CTUI_WM_RWM_NONE,
  CTUI_WM_RWM_LAUNCHER,   /* ctui-wm's launcher popup */
  CTUI_WM_RWM_CLIPBOARD,  /* the clipboard popup */
  CTUI_WM_RWM_SPAWN,      /* "spawn CMD": sh -c CMD */
  CTUI_WM_RWM_CLOSE,      /* the focused window */
  CTUI_WM_RWM_FOCUS_NEXT, /* the next window down the stack, raised */
  CTUI_WM_RWM_FOCUS_PREV,
  CTUI_WM_RWM_FULLSCREEN, /* toggles */
  CTUI_WM_RWM_MAXIMIZE,   /* toggles filling its area / floating */
  CTUI_WM_RWM_MINIMIZE,
  CTUI_WM_RWM_ZONE,   /* "zone NAME": fill that zone of its screen */
  CTUI_WM_RWM_OUTPUT, /* the next output, keeping its mode */
  CTUI_WM_RWM_EXIT,   /* ends the session (river exits) */
  CTUI_WM_RWM_LAYOUT, /* the zone layout editor, on/off */
  CTUI_WM_RWM_SWITCH, /* Alt+Tab: through the windows, most recent
                         first, while the modifiers are held */
  CTUI_WM_RWM_SWITCH_PREV,
  CTUI_WM_RWM_SCREENSHOT,  /* select an area, capture it, the shot popup */
  CTUI_WM_RWM_SESSION,     /* the session menu: lock, log out, reboot, ... */
  CTUI_WM_RWM_LOCK,        /* the lock screen */
  CTUI_WM_RWM_MEDIA,       /* "media ACTION": play-pause, next, ... on the
                              current MPRIS player (the hub's "media") */
  CTUI_WM_RWM_WINDOW_MENU, /* the focused window's menu (as a right click
                              on its title bar) */
  CTUI_WM_RWM_MOVE,        /* "move left|right|up|down": the terminal zone
                              having the keyboard, its pane swaps with the
                              one that way; else the focused window goes to
                              the output that way */
  CTUI_WM_RWM_START,       /* the start menu (no key by default) */
} CTUI_WM_RWM_ACTION;

typedef struct {
  /* "super" alone: a tap of the key, no other key in between */
  int tap;
  uint32_t mods;
  uint32_t keysym;
  CTUI_WM_RWM_ACTION action;
  const char *arg; /* spawn's command, zone's name; points into the config */
} CTUI_WM_RWM_KEY;

/* "wm" "rules": what windows whose app_id matches get. -1 / NULL = the
 * rule doesn't say */
typedef struct {
  const char *app_id; /* a glob (fnmatch); points into the config */
  int frame;          /* 1 frame it even if it draws its own, 0 never */
  int floating;       /* 1 floats (centered, two thirds of its area), 0 tiles */
  const char *zone;   /* tiles into this zone of its screen */
  const char *output; /* opens on this output */
} CTUI_WM_RWM_RULE;

#define CTUI_WM_RWM_FRAMES_LOOK 2

typedef struct {
  CTUI_WM_RWM_KEY *keys;
  int key_count;
  CTUI_WM_RWM_RULE *rules;
  int rule_count;
  /* Super+middle drag sweeps a box, this command's window fills it (Plan
   * 9's rio); NULL = off. Points into the config or a default */
  const char *sweep;
  int border;                     /* px, 0 = none */
  uint8_t active[4], inactive[4]; /* RGBA */
  int padding;                    /* px around a window filling its area */
  /* title bars on windows that leave decorations to the WM: 0 none, 1
   * the lights, CTUI_WM_RWM_FRAMES_LOOK the look's caption */
  int frames;
  CTUI_LOOK look; /* the config's "look", for frames "look" */
  /* the pointer's xcursor theme and size ("cursor", "cursor_size"); NULL
   * = $XCURSOR_THEME / $XCURSOR_SIZE, else river's own */
  const char *cursor;
  int cursor_size;         /* 0 = $XCURSOR_SIZE, else 24 */
  CTUI_WM_RWM_INPUT input; /* "keyboard", "pointer", "touchpad" */
} CTUI_WM_RWM_RULES;

typedef struct {
  int x, y, w, h;
} CTUI_WM_RWM_BOX;

/* "super+shift+q" -> mods and a keysym (xkbcommon's names, any case);
 * "super" alone is a tap. 0, or -1 if it names no key */
int ctui_wm_rwm_key_parse(const char *spec, CTUI_WM_RWM_KEY *out);
/* "spawn kitty", "zone main", "close", ... -> action and arg (pointing
 * into text); -1 if unknown or missing its argument */
int ctui_wm_rwm_action_parse(const char *text, CTUI_WM_RWM_KEY *out);

/* the i-th default binding ("super+q", "close"): 0, or -1 past the last */
int ctui_wm_rwm_default_key(int i, const char **key, const char **action);

/* the box (an output) among boxes[0..count) lying from boxes[from] towards
 * (dx, dy) (one of them -1 or 1, the other 0): its middle past from's that
 * way, one sharing a stretch of from's edge first, then the nearest; -1 if
 * none */
int ctui_wm_rwm_box_toward(const CTUI_WM_RWM_BOX *boxes, int count, int from,
                           int dx, int dy);
/* "move"'s direction: dx/dy of "left", "right", "up", "down"; -1 if it's
 * none of them */
int ctui_wm_rwm_move_dir(const char *arg, int *dx, int *dy);
/* the i-th action's name ("spawn"), has_arg set if it takes one (may be
 * NULL); NULL past the last */
const char *ctui_wm_rwm_action_name(int i, int *has_arg);
/* 1 if a and b are the same key (as parsed: "Super+Q" is "super+q") */
int ctui_wm_rwm_key_same(const CTUI_WM_RWM_KEY *a, const CTUI_WM_RWM_KEY *b);

/* cfg's "wm" object (or none) over the defaults: its "keys" add to and
 * override the default keys ("" unbinds one). 0, or -1 with why in err
 * (a bad key or action names itself); out is set up either way and needs
 * ctui_wm_rwm_rules_free() */
int ctui_wm_rwm_rules_load(const CTUI_WM_CONFIG *config, CTUI_WM_RWM_RULES *out,
                           char *err, size_t err_cap);
void ctui_wm_rwm_rules_free(CTUI_WM_RWM_RULES *rwm_rules);

/* what the rules matching app_id say, key by key: the first rule that has
 * a key wins it. app_id in out is NULL */
void ctui_wm_rwm_rule_match(const CTUI_WM_RWM_RULES *rwm_rules,
                            const char *app_id, CTUI_WM_RWM_RULE *out);

/* the swept box from a drag starting at x, y by dx, dy: any direction */
CTUI_WM_RWM_BOX ctui_wm_rwm_sweep_box(int x, int y, int dx, int dy);

/* the area windows fill on screen (an output at out, in the layout's
 * coordinates): its zone with "windows": true if it has one, else what
 * the layer surfaces leave free (free, when known: has_free), else the
 * whole output */
CTUI_WM_RWM_BOX ctui_wm_rwm_area(const CTUI_WM_CONFIG *config,
                                 const char *screen, CTUI_WM_RWM_BOX out,
                                 CTUI_WM_RWM_BOX free, int has_free);
/* zone name of screen as a box in the layout (out as above); -1 if the
 * screen has no such zone */
int ctui_wm_rwm_zone_box(const CTUI_WM_CONFIG *config, const char *screen,
                         const char *zone, CTUI_WM_RWM_BOX out,
                         CTUI_WM_RWM_BOX *box);

/* a w x h window centered on within, kept inside it where it fits */
CTUI_WM_RWM_BOX ctui_wm_rwm_center(CTUI_WM_RWM_BOX within, int w, int h);
/* `a` less padding on every side (never below 1x1) */
CTUI_WM_RWM_BOX ctui_wm_rwm_inset(CTUI_WM_RWM_BOX a, int padding);

/* the size a floating window gets when it leaves its area without one of
 * its own: two thirds of the area, within the window's min/max (0 = no
 * limit) */
void ctui_wm_rwm_float_size(CTUI_WM_RWM_BOX area, int min_w, int min_h,
                            int max_w, int max_h, int *w, int *h);

#endif
