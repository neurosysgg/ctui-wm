/* strdup(), strncasecmp() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "rules.h"

#include "look/lookconf.h"

#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <xkbcommon/xkbcommon.h>

/* what "wm" "keys" starts from; the config adds to and overrides it */
static const struct {
  const char *key, *action;
} DEFAULT_KEYS[] = {
    {"super", "launcher"},
    {"super+v", "clipboard"},
    {"super+return", "spawn kitty"},
    {"super+q", "close"},
    {"alt+tab", "switch"},
    {"alt+shift+tab", "switch-prev"},
    {"super+f", "fullscreen"},
    {"super+m", "maximize"},
    {"super+h", "minimize"},
    {"super+o", "output"},
    {"super+shift+e", "session"},
    {"super+escape", "lock"},
    {"super+shift+l", "layout"},
    {"super+shift+s", "screenshot"},
    {"alt+f3", "window-menu"},
    {"super+shift+Left", "move left"},
    {"super+shift+Right", "move right"},
    {"super+shift+Up", "move up"},
    {"super+shift+Down", "move down"},
    {"XF86AudioRaiseVolume", "spawn pactl set-sink-volume @DEFAULT_SINK@ +5%"},
    {"XF86AudioLowerVolume", "spawn pactl set-sink-volume @DEFAULT_SINK@ -5%"},
    {"XF86AudioMute", "spawn pactl set-sink-mute @DEFAULT_SINK@ toggle"},
    {"XF86AudioMicMute", "spawn pactl set-source-mute @DEFAULT_SOURCE@ toggle"},
    {"XF86AudioPlay", "media play-pause"},
    {"XF86AudioPause", "media pause"},
    {"XF86AudioStop", "media stop"},
    {"XF86AudioNext", "media next"},
    {"XF86AudioPrev", "media previous"},
};

static const struct {
  const char *name;
  uint32_t bit;
} MODS[] = {
    {"super", CTUI_WM_RWM_SUPER},  {"meta", CTUI_WM_RWM_SUPER},
    {"shift", CTUI_WM_RWM_SHIFT},  {"ctrl", CTUI_WM_RWM_CTRL},
    {"control", CTUI_WM_RWM_CTRL}, {"alt", CTUI_WM_RWM_ALT},
};

static const struct {
  const char *name;
  CTUI_WM_RWM_ACTION action;
  int has_arg;
} ACTIONS[] = {
    {"launcher", CTUI_WM_RWM_LAUNCHER, 0},
    {"clipboard", CTUI_WM_RWM_CLIPBOARD, 0},
    {"spawn", CTUI_WM_RWM_SPAWN, 1},
    {"close", CTUI_WM_RWM_CLOSE, 0},
    {"focus-next", CTUI_WM_RWM_FOCUS_NEXT, 0},
    {"focus-prev", CTUI_WM_RWM_FOCUS_PREV, 0},
    {"fullscreen", CTUI_WM_RWM_FULLSCREEN, 0},
    {"maximize", CTUI_WM_RWM_MAXIMIZE, 0},
    {"minimize", CTUI_WM_RWM_MINIMIZE, 0},
    {"zone", CTUI_WM_RWM_ZONE, 1},
    {"output", CTUI_WM_RWM_OUTPUT, 0},
    {"exit", CTUI_WM_RWM_EXIT, 0},
    {"layout", CTUI_WM_RWM_LAYOUT, 0},
    {"screenshot", CTUI_WM_RWM_SCREENSHOT, 0},
    {"session", CTUI_WM_RWM_SESSION, 0},
    {"lock", CTUI_WM_RWM_LOCK, 0},
    {"switch", CTUI_WM_RWM_SWITCH, 0},
    {"switch-prev", CTUI_WM_RWM_SWITCH_PREV, 0},
    {"media", CTUI_WM_RWM_MEDIA, 1},
    {"window-menu", CTUI_WM_RWM_WINDOW_MENU, 0},
    {"move", CTUI_WM_RWM_MOVE, 1},
    {"start", CTUI_WM_RWM_START, 0},
};

/* what "media ACTION" takes: the MPRIS calls the hub's "media" command
 * makes (services/media.c) */
static const char *const MEDIA_ACTIONS[] = {
    "play-pause", "play", "pause", "stop", "next", "previous", "raise"};

int ctui_wm_rwm_key_parse(const char *spec, CTUI_WM_RWM_KEY *out) {
  uint32_t mods = 0;
  const char *cur = spec;

  for (;;) {
    const char *plus = strchr(cur, '+');
    if (!plus || plus == cur) {
      break; /* the last part is the key ("super++" binds plus) */
    }

    size_t len = (size_t)(plus - cur);
    size_t i = 0;

    while (i < sizeof MODS / sizeof *MODS &&
           !(strlen(MODS[i].name) == len &&
             strncasecmp(cur, MODS[i].name, len) == 0)) {
      i++;
    }

    if (i == sizeof MODS / sizeof *MODS) {
      return -1;
    }

    mods |= MODS[i].bit;
    cur = plus + 1;
  }

  if (!*cur) {
    return -1;
  }

  out->tap = 0;
  if (mods == 0 &&
      (strcasecmp(cur, "super") == 0 || strcasecmp(cur, "meta") == 0)) {
    out->tap = 1;
    out->mods = 0;
    out->keysym = XKB_KEY_Super_L;

    return 0;
  }

  /* exact first: case-insensitive would turn "a" into "A" */
  xkb_keysym_t sym = xkb_keysym_from_name(cur, XKB_KEYSYM_NO_FLAGS);
  if (sym == XKB_KEY_NoSymbol) {
    sym = xkb_keysym_from_name(cur, XKB_KEYSYM_CASE_INSENSITIVE);
  }

  if (sym == XKB_KEY_NoSymbol) {
    return -1;
  }

  out->mods = mods;
  out->keysym = sym;
  return 0;
}

int ctui_wm_rwm_action_parse(const char *text, CTUI_WM_RWM_KEY *out) {
  size_t len = strcspn(text, " ");
  const char *arg = text + len;

  while (*arg == ' ') {
    arg++;
  }

  for (size_t i = 0; i < sizeof ACTIONS / sizeof *ACTIONS; i++) {
    if (strlen(ACTIONS[i].name) == len &&
        strncmp(text, ACTIONS[i].name, len) == 0) {
      if (ACTIONS[i].has_arg != (*arg != '\0')) {
        return -1;
      }

      int dx;
      int dy;

      if (ACTIONS[i].action == CTUI_WM_RWM_MOVE &&
          ctui_wm_rwm_move_dir(arg, &dx, &dy) != 0) {
        return -1;
      }

      if (ACTIONS[i].action == CTUI_WM_RWM_MEDIA) {
        size_t j = 0;
        while (j < sizeof MEDIA_ACTIONS / sizeof *MEDIA_ACTIONS &&
               strcmp(arg, MEDIA_ACTIONS[j]) != 0) {
          j++;
        }

        if (j == sizeof MEDIA_ACTIONS / sizeof *MEDIA_ACTIONS) {
          return -1;
        }
      }

      out->action = ACTIONS[i].action;
      out->arg = ACTIONS[i].has_arg ? arg : NULL;
      return 0;
    }
  }

  return -1;
}

int ctui_wm_rwm_move_dir(const char *arg, int *dx, int *dy) {
  static const struct {
    const char *name;
    int dx, dy;
  } DIRS[] = {{"left", -1, 0}, {"right", 1, 0}, {"up", 0, -1}, {"down", 0, 1}};
  for (size_t i = 0; arg && i < sizeof DIRS / sizeof *DIRS; i++) {
    if (strcmp(arg, DIRS[i].name) == 0) {
      *dx = DIRS[i].dx;
      *dy = DIRS[i].dy;
      return 0;
    }
  }

  return -1;
}

int ctui_wm_rwm_box_toward(const CTUI_WM_RWM_BOX *boxes, int count, int from,
                           int dx, int dy) {
  const CTUI_WM_RWM_BOX *boxe = &boxes[from];
  int best = -1;
  long best_touch = 0;
  long best_dist = 0;

  for (int i = 0; i < count; i++) {
    const CTUI_WM_RWM_BOX *box = &boxes[i];
    /* doubled middles: no halves */
    long along = dx ? (long)(2 * box->x + box->w) - (2 * boxe->x + boxe->w)
                    : (long)(2 * box->y + box->h) - (2 * boxe->y + boxe->h);

    along *= dx ? dx : dy;
    if (i == from || along <= 0) {
      continue;
    }

    /* sharing a stretch of the edge between them: the one right there */
    int lo = dx ? (box->y > boxe->y ? box->y : boxe->y)
                : (box->x > boxe->x ? box->x : boxe->x);
    int hi = dx ? (box->y + box->h < boxe->y + boxe->h ? box->y + box->h
                                                       : boxe->y + boxe->h)
                : (box->x + box->w < boxe->x + boxe->w ? box->x + box->w
                                                       : boxe->x + boxe->w);
    long touch = hi > lo;
    long across = dx ? (long)(2 * box->y + box->h) - (2 * boxe->y + boxe->h)
                     : (long)(2 * box->x + box->w) - (2 * boxe->x + boxe->w);
    long dist = along + (across < 0 ? -across : across);

    if (best < 0 || touch > best_touch ||
        (touch == best_touch && dist < best_dist)) {
      best = i;
      best_touch = touch;
      best_dist = dist;
    }
  }

  return best;
}

int ctui_wm_rwm_default_key(int i, const char **key, const char **action) {
  if (i < 0 || (size_t)i >= sizeof DEFAULT_KEYS / sizeof *DEFAULT_KEYS) {
    return -1;
  }

  *key = DEFAULT_KEYS[i].key;
  *action = DEFAULT_KEYS[i].action;
  return 0;
}

const char *ctui_wm_rwm_action_name(int i, int *has_arg) {
  if (i < 0 || (size_t)i >= sizeof ACTIONS / sizeof *ACTIONS) {
    return NULL;
  }

  if (has_arg) {
    *has_arg = ACTIONS[i].has_arg;
  }

  return ACTIONS[i].name;
}

int ctui_wm_rwm_key_same(const CTUI_WM_RWM_KEY *a, const CTUI_WM_RWM_KEY *b) {
  return a->tap == b->tap && a->mods == b->mods && a->keysym == b->keysym;
}

/* key bound to action (NULL/"" = unbound) in `rules`, replacing a binding of
 * the same key */
static int bind_key(CTUI_WM_RWM_RULES *rules, const char *spec,
                    const char *action, char *err, size_t err_cap) {
  CTUI_WM_RWM_KEY key = {0};
  if (ctui_wm_rwm_key_parse(spec, &key) != 0) {
    snprintf(err, err_cap, "\"wm\" \"keys\": no such key \"%s\"", spec);
    return -1;
  }

  if (action && *action && ctui_wm_rwm_action_parse(action, &key) != 0) {
    snprintf(err, err_cap, "\"wm\" \"keys\" \"%s\": unknown action \"%s\"",
             spec, action);
    return -1;
  }

  for (int i = 0; i < rules->key_count; i++) {
    CTUI_WM_RWM_KEY *rwm_key = &rules->keys[i];
    if (ctui_wm_rwm_key_same(rwm_key, &key)) {
      *rwm_key = rules->keys[--rules->key_count];
      break;
    }
  }

  if (!action || !*action) {
    return 0;
  }

  CTUI_WM_RWM_KEY *grown = realloc(rules->keys, (size_t)(rules->key_count + 1) *
                                                    sizeof *rules->keys);
  if (!grown) {
    return -1;
  }

  rules->keys = grown;
  rules->keys[rules->key_count++] = key;
  return 0;
}

static int parse_rgb(const char *text, uint8_t out[4]) {
  unsigned rgb;
  if (!text || text[0] != '#' || strlen(text) != 7 ||
      sscanf(text + 1, "%6x", &rgb) != 1) {
    return -1;
  }

  out[0] = (uint8_t)(rgb >> 16);
  out[1] = (uint8_t)(rgb >> 8);
  out[2] = (uint8_t)rgb;
  out[3] = 0xff;

  return 0;
}

int ctui_wm_rwm_rules_load(const CTUI_WM_CONFIG *config, CTUI_WM_RWM_RULES *out,
                           char *err, size_t err_cap) {
  memset(out, 0, sizeof *out);
  out->border = 2;
  out->frames = 1;
  out->sweep = "kitty";
  parse_rgb("#88c0d0", out->active);
  parse_rgb("#3b4252", out->inactive);

  for (size_t i = 0; i < sizeof DEFAULT_KEYS / sizeof *DEFAULT_KEYS; i++) {
    bind_key(out, DEFAULT_KEYS[i].key, DEFAULT_KEYS[i].action, err, err_cap);
  }

  const CTUI_JSON *wm_json = config ? config->wm : NULL;
  if (ctui_wm_rwm_input_load(wm_json, &out->input, err, err_cap) != 0) {
    return -1;
  }

  if (!wm_json) {
    return 0;
  }

  out->border = ctui_json_int(ctui_json_get(wm_json, "border"), 2);
  out->padding = ctui_json_int(ctui_json_get(wm_json, "padding"), 0);
  const CTUI_JSON *frames = ctui_json_get(wm_json, "frames");
  const char *style = ctui_json_str(frames, NULL);

  if (style && strcmp(style, "look") == 0) {
    /* the config's look; without one (or a broken one) the lights */
    char why[128] = "";
    int got = config->look
                  ? ctui_look_parse(config->look, &out->look, why, sizeof why)
                  : 0;

    out->frames = got == 1 ? CTUI_WM_RWM_FRAMES_LOOK : 1;
    if (got != 1) {
      ctui_logf(E_WRN,
                "[CTUI_WM:RIVER] - \"frames\": \"look\" without a look%s%s: "
                "the lights instead\n",
                *why ? ": " : "", why);
    }
  }

  else if (style) {
    snprintf(err, err_cap, "\"wm\" \"frames\" is true, false or \"look\"");
    return -1;
  }

  else {
    out->frames = ctui_json_bool(frames, 1);
  }

  const CTUI_JSON *sweep = ctui_json_get(wm_json, "sweep");
  if (sweep) {
    const char *cmd = ctui_json_str(sweep, NULL);
    if (!cmd) {
      snprintf(err, err_cap, "\"wm\" \"sweep\" must be a command (\"\" = off)");
      return -1;
    }

    out->sweep = *cmd ? cmd : NULL;
  }

  const CTUI_JSON *cursor = ctui_json_get(wm_json, "cursor");
  const CTUI_JSON *cursor_size = ctui_json_get(wm_json, "cursor_size");

  if (cursor) {
    out->cursor = ctui_json_str(cursor, NULL);
    if (!out->cursor || !*out->cursor) {
      snprintf(err, err_cap, "\"wm\" \"cursor\" must be a theme's name");
      return -1;
    }
  }

  if (cursor_size) {
    out->cursor_size = ctui_json_int(cursor_size, 0);
    if (cursor_size->type != CTUI_JSON_NUMBER || out->cursor_size < 8 ||
        out->cursor_size > 256) {
      snprintf(err, err_cap, "\"wm\" \"cursor_size\" is px, 8 to 256");
      return -1;
    }
  }

  if (out->border < 0 || out->padding < 0) {
    snprintf(err, err_cap, "\"wm\": \"border\" and \"padding\" are px >= 0");
    return -1;
  }

  const char *colors[] = {"active", "inactive"};
  uint8_t *rgba[] = {out->active, out->inactive};

  for (int i = 0; i < 2; i++) {
    const CTUI_JSON *child = ctui_json_get(wm_json, colors[i]);
    if (child && parse_rgb(ctui_json_str(child, NULL), rgba[i]) != 0) {
      snprintf(err, err_cap, "\"wm\" \"%s\" must be \"#rrggbb\"", colors[i]);
      return -1;
    }
  }

  const CTUI_JSON *keys = ctui_json_get(wm_json, "keys");
  if (keys && keys->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"wm\" \"keys\" must be an object");
    return -1;
  }

  for (size_t i = 0; keys && i < (size_t)keys->count; i++) {
    const char *action = ctui_json_str(&keys->items[i], NULL);
    if (!action) {
      snprintf(err, err_cap, "\"wm\" \"keys\" \"%s\" must be a string",
               keys->keys[i]);
      return -1;
    }

    if (bind_key(out, keys->keys[i], action, err, err_cap) != 0) {
      return -1;
    }
  }

  const CTUI_JSON *rules = ctui_json_get(wm_json, "rules");
  if (rules && rules->type != CTUI_JSON_ARRAY) {
    snprintf(err, err_cap, "\"wm\" \"rules\" must be a list");
    return -1;
  }

  if (rules && rules->count > 0) {
    out->rules = calloc((size_t)rules->count, sizeof *out->rules);
    if (!out->rules) {
      return -1;
    }
  }

  for (int i = 0; rules && i < rules->count; i++) {
    const CTUI_JSON *object = &rules->items[i];
    const char *app_id = ctui_json_str(ctui_json_get(object, "app_id"), NULL);

    if (object->type != CTUI_JSON_OBJECT || !app_id || !*app_id) {
      snprintf(err, err_cap, "\"wm\" \"rules\" %d: needs an \"app_id\"", i + 1);
      return -1;
    }

    CTUI_WM_RWM_RULE *rule = &out->rules[out->rule_count++];
    *rule = (CTUI_WM_RWM_RULE){app_id, -1, -1, NULL, NULL};
    const CTUI_JSON *frame = ctui_json_get(object, "frame");
    const CTUI_JSON *float_json = ctui_json_get(object, "float");
    const CTUI_JSON *zone = ctui_json_get(object, "zone");
    const CTUI_JSON *output = ctui_json_get(object, "output");

    rule->frame = frame ? ctui_json_bool(frame, 0) : -1;
    rule->floating = float_json ? ctui_json_bool(float_json, 0) : -1;
    rule->zone = zone ? ctui_json_str(zone, NULL) : NULL;
    rule->output = output ? ctui_json_str(output, NULL) : NULL;

    if ((zone && (!rule->zone || !*rule->zone)) ||
        (output && (!rule->output || !*rule->output))) {
      snprintf(err, err_cap,
               "\"wm\" \"rules\" %d: \"zone\" and \"output\" are names", i + 1);
      return -1;
    }
  }

  return 0;
}

void ctui_wm_rwm_rule_match(const CTUI_WM_RWM_RULES *rwm_rules,
                            const char *app_id, CTUI_WM_RWM_RULE *out) {
  *out = (CTUI_WM_RWM_RULE){NULL, -1, -1, NULL, NULL};
  for (int i = 0; app_id && i < rwm_rules->rule_count; i++) {
    const CTUI_WM_RWM_RULE *rule = &rwm_rules->rules[i];
    if (fnmatch(rule->app_id, app_id, 0) != 0) {
      continue;
    }

    out->frame = out->frame >= 0 ? out->frame : rule->frame;
    out->floating = out->floating >= 0 ? out->floating : rule->floating;
    out->zone = out->zone ? out->zone : rule->zone;
    out->output = out->output ? out->output : rule->output;
  }
}

CTUI_WM_RWM_BOX ctui_wm_rwm_sweep_box(int x, int y, int dx, int dy) {
  return (CTUI_WM_RWM_BOX){dx < 0 ? x + dx : x, dy < 0 ? y + dy : y,
                           dx < 0 ? -dx : dx, dy < 0 ? -dy : dy};
}

void ctui_wm_rwm_rules_free(CTUI_WM_RWM_RULES *rwm_rules) {
  free(rwm_rules->keys);
  free(rwm_rules->rules);
  memset(rwm_rules, 0, sizeof *rwm_rules);
}

static const CTUI_WM_SCREEN *find_screen(const CTUI_WM_CONFIG *config,
                                         const char *screen) {
  for (int i = 0; config && screen && i < config->screen_count; i++) {
    if (strcmp(config->screens[i].name, screen) == 0) {
      return &config->screens[i];
    }
  }

  return NULL;
}

static CTUI_WM_RWM_BOX zone_box(const CTUI_WM_ZONE *z, CTUI_WM_RWM_BOX out) {
  CTUI_WM_RECT rect = ctui_wm_zone_rect(z, out.w, out.h);
  return (CTUI_WM_RWM_BOX){out.x + rect.x, out.y + rect.y, rect.w, rect.h};
}

CTUI_WM_RWM_BOX ctui_wm_rwm_area(const CTUI_WM_CONFIG *config,
                                 const char *screen, CTUI_WM_RWM_BOX out,
                                 CTUI_WM_RWM_BOX free, int has_free) {
  const CTUI_WM_SCREEN *screen_conf = find_screen(config, screen);
  for (int i = 0; screen_conf && i < screen_conf->zone_count; i++) {
    if (screen_conf->zones[i].windows) {
      return zone_box(&screen_conf->zones[i], out);
    }
  }

  return has_free && free.w > 0 && free.h > 0 ? free : out;
}

int ctui_wm_rwm_zone_box(const CTUI_WM_CONFIG *config, const char *screen,
                         const char *zone, CTUI_WM_RWM_BOX out,
                         CTUI_WM_RWM_BOX *box) {
  const CTUI_WM_SCREEN *screen_conf = find_screen(config, screen);
  for (int i = 0; screen_conf && i < screen_conf->zone_count; i++) {
    if (strcmp(screen_conf->zones[i].name, zone) == 0) {
      *box = zone_box(&screen_conf->zones[i], out);
      return 0;
    }
  }

  return -1;
}

CTUI_WM_RWM_BOX ctui_wm_rwm_center(CTUI_WM_RWM_BOX within, int w, int h) {
  CTUI_WM_RWM_BOX box = {within.x + (within.w - w) / 2,
                         within.y + (within.h - h) / 2, w, h};
  if (w <= within.w && box.x < within.x) {
    box.x = within.x;
  }

  if (w > within.w) {
    box.x = within.x; /* its left edge (the title bar's close button side) */
  }

  if (h > within.h) {
    box.y = within.y; /* its title bar on screen */
  }

  return box;
}

CTUI_WM_RWM_BOX ctui_wm_rwm_inset(CTUI_WM_RWM_BOX a, int padding) {
  CTUI_WM_RWM_BOX b = {a.x + padding, a.y + padding, a.w - 2 * padding,
                       a.h - 2 * padding};
  if (b.w < 1) {
    b.w = 1;
  }

  if (b.h < 1) {
    b.h = 1;
  }

  return b;
}

static int clamp_dim(int value, int min, int max) {
  if (max > 0 && value > max) {
    value = max;
  }

  if (min > 0 && value < min) {
    value = min;
  }

  return value;
}

void ctui_wm_rwm_float_size(CTUI_WM_RWM_BOX area, int min_w, int min_h,
                            int max_w, int max_h, int *w, int *h) {
  *w = clamp_dim(area.w * 2 / 3, min_w, max_w);
  *h = clamp_dim(area.h * 2 / 3, min_h, max_h);
}
