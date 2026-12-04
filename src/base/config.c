/* lstat is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "base/config.h"

#include "base/fileread.h"

#include "ctui.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int ctui_wm_parse_rgb(const char *s, unsigned char rgb[3]) {
  unsigned v;
  int end = 0;
  if (!s || sscanf(s, "#%6x%n", &v, &end) != 1 || end != 7 || s[7]) {
    return -1;
  }
  rgb[0] = (unsigned char)(v >> 16);
  rgb[1] = (unsigned char)(v >> 8);
  rgb[2] = (unsigned char)v;
  return 0;
}

int ctui_wm_color_name(const char *name, unsigned char *out) {
  static const struct {
    const char *name;
    unsigned char color;
  } colors[] = {{"default", CTUI_COLOR_DEFAULT}, {"black", CTUI_COLOR_BLACK},
                {"red", CTUI_COLOR_RED},         {"green", CTUI_COLOR_GREEN},
                {"yellow", CTUI_COLOR_YELLOW},   {"blue", CTUI_COLOR_BLUE},
                {"magenta", CTUI_COLOR_MAGENTA}, {"cyan", CTUI_COLOR_CYAN},
                {"white", CTUI_COLOR_WHITE}};
  for (size_t i = 0; name && i < sizeof colors / sizeof *colors; i++) {
    if (strcmp(name, colors[i].name) == 0) {
      *out = colors[i].color;
      return 0;
    }
  }
  return -1;
}

/* The paths below come back in a buffer of their own (static): each is
 * the environment's, the same at every call, and ~70 callers use them
 * inline -- a caller's buffer each would buy nothing */

const char *ctui_wm_config_default_path(void) {
  static char path[4096];
  const char *env = getenv("CTUI_WM_CONFIG");
  if (env && *env) {
    snprintf(path, sizeof path, "%s", env);
    return path;
  }
  const char *xdg = getenv("XDG_CONFIG_HOME");
  if (xdg && *xdg) {
    snprintf(path, sizeof path, "%s/ctui-wm/config.json", xdg);
  } else {
    const char *home = getenv("HOME");
    snprintf(path, sizeof path, "%s/.config/ctui-wm/config.json",
             home ? home : ".");
  }
  return path;
}

const char *ctui_wm_runtime_dir(void) {
  static char path[4096];
  const char *rt = getenv("XDG_RUNTIME_DIR");
  if (rt && *rt) {
    snprintf(path, sizeof path, "%s/ctui-wm", rt);
  } else {
    snprintf(path, sizeof path, "/tmp/ctui-wm-%u", (unsigned)getuid());
  }
  return path;
}

int ctui_wm_runtime_dir_trusted(char *err, size_t err_cap) {
  const char *dir = ctui_wm_runtime_dir();
  struct stat st;
  mkdir(dir, 0700);
  if (lstat(dir, &st) != 0) {
    snprintf(err, err_cap, "%s: can't create it", dir);
    return -1;
  }
  if (!S_ISDIR(st.st_mode) || st.st_uid != getuid() ||
      (st.st_mode & 077) != 0) {
    snprintf(err, err_cap,
             "%s isn't a directory of ours (mode 0700): someone else's, or "
             "a link",
             dir);
    return -1;
  }
  return 0;
}

const char *ctui_wm_zone_socket(const char *screen, const char *zone) {
  static char path[4096 + 256];
  snprintf(path, sizeof path, "%s/%s.%s.sock", ctui_wm_runtime_dir(), screen,
           zone);
  return path;
}

const char *ctui_wm_zone_box_path(const char *screen, const char *zone) {
  static char path[4096 + 256];
  snprintf(path, sizeof path, "%s/%s.%s.box", ctui_wm_runtime_dir(), screen,
           zone);
  return path;
}

const char *ctui_wm_hub_socket(void) {
  static char path[4096 + 16];
  snprintf(path, sizeof path, "%s/hub.sock", ctui_wm_runtime_dir());
  return path;
}

int ctui_wm_len_parse(const CTUI_JSON *v, CTUI_WM_LEN *out) {
  if (!v) {
    return -1;
  }
  if (v->type == CTUI_JSON_NUMBER) {
    *out = (CTUI_WM_LEN){.value = v->number};
    return v->number >= 0 ? 0 : -1;
  }
  if (v->type != CTUI_JSON_STRING) {
    return -1;
  }
  char *end;
  double value = strtod(v->string, &end);
  if (end == v->string || value < 0) {
    return -1;
  }
  if (strcmp(end, "%") == 0) {
    *out = (CTUI_WM_LEN){.value = value, .percent = 1};
    return value <= 100 ? 0 : -1;
  }
  if (*end == '\0' || strcmp(end, "px") == 0) {
    *out = (CTUI_WM_LEN){.value = value};
    return 0;
  }
  return -1;
}

static int one_of(const char *s, const char *const *list, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (strcmp(s, list[i]) == 0) {
      return 1;
    }
  }
  return 0;
}

static int valid_layer(const char *layer) {
  static const char *const layers[] = {"background", "bottom", "top",
                                       "overlay"};
  return one_of(layer, layers, sizeof layers / sizeof *layers);
}

static int valid_type(const char *type) {
  static const char *const types[] = {"desktop", "dock", "normal"};
  return one_of(type, types, sizeof types / sizeof *types);
}

const char *ctui_wm_zone_namespace(const char *screen, const CTUI_WM_ZONE *z,
                                   char *buf) {
  if (strcmp(z->type, "normal") != 0) {
    return z->type;
  }
  snprintf(buf, CTUI_WM_ZONE_NAMESPACE_CAP, "ctui-wm.%s.%s", screen, z->name);
  return buf;
}

/* err gets "screen/zone: reason"; returns -1 so callers can
 * `return zone_err(...)` */
static int zone_err(char *err, size_t cap, const char *screen, const char *zone,
                    const char *what) {
  snprintf(err, cap, "%s/%s: %s", screen, zone, what);
  return -1;
}

/* z->padding into z->pad: 0, or -1 if it's neither a number nor an object
 * of the four sides (each 0-100 pt) */
static int load_padding(CTUI_WM_ZONE *z) {
  static const char *const SIDES[] = {"top", "right", "bottom", "left"};
  const CTUI_JSON *v = z->padding;
  memset(z->pad, 0, sizeof z->pad);
  if (!v) {
    return 0;
  }
  if (v->type == CTUI_JSON_NUMBER) {
    for (int i = 0; i < 4; i++) {
      z->pad[i] = v->number;
    }
  } else if (v->type == CTUI_JSON_OBJECT) {
    for (int k = 0; k < v->count; k++) {
      int i = 0;
      while (i < 4 && strcmp(v->keys[k], SIDES[i]) != 0) {
        i++;
      }
      if (i == 4 || v->items[k].type != CTUI_JSON_NUMBER) {
        return -1;
      }
      z->pad[i] = v->items[k].number;
    }
  } else {
    return -1;
  }
  for (int i = 0; i < 4; i++) {
    if (!(z->pad[i] >= 0 && z->pad[i] <= 100)) {
      return -1;
    }
  }
  return 0;
}

static int load_zone(CTUI_WM_ZONE *z, const char *screen, const char *name,
                     const CTUI_JSON *v, char *err, size_t cap) {
  *z = (CTUI_WM_ZONE){.name = name};
  if (v->type != CTUI_JSON_OBJECT) {
    return zone_err(err, cap, screen, name, "zone must be an object");
  }

  const CTUI_JSON *rect = ctui_json_get(v, "rect");
  if (!rect || rect->type != CTUI_JSON_OBJECT) {
    return zone_err(err, cap, screen, name, "missing \"rect\" object");
  }
  const char *edge = ctui_json_str(ctui_json_get(rect, "edge"), NULL);
  if (edge) {
    static const struct {
      const char *name;
      CTUI_WM_EDGE edge;
      const char *size_key;
    } edges[] = {{"top", CTUI_WM_EDGE_TOP, "height"},
                 {"bottom", CTUI_WM_EDGE_BOTTOM, "height"},
                 {"left", CTUI_WM_EDGE_LEFT, "width"},
                 {"right", CTUI_WM_EDGE_RIGHT, "width"}};
    size_t i = 0;
    while (i < sizeof edges / sizeof *edges && strcmp(edge, edges[i].name)) {
      i++;
    }
    if (i == sizeof edges / sizeof *edges) {
      return zone_err(err, cap, screen, name,
                      "rect.edge must be top, bottom, left or right");
    }
    z->edge = edges[i].edge;
    CTUI_WM_LEN *len = edges[i].size_key[0] == 'h' ? &z->h : &z->w;
    if (ctui_wm_len_parse(ctui_json_get(rect, edges[i].size_key), len)) {
      char what[96];
      snprintf(what, sizeof what, "edge \"%s\" needs a valid rect.%s", edge,
               edges[i].size_key);
      return zone_err(err, cap, screen, name, what);
    }
  } else {
    static const char *keys[] = {"x", "y", "w", "h"};
    CTUI_WM_LEN *lens[] = {&z->x, &z->y, &z->w, &z->h};
    for (int i = 0; i < 4; i++) {
      if (ctui_wm_len_parse(ctui_json_get(rect, keys[i]), lens[i])) {
        char what[64];
        snprintf(what, sizeof what,
                 "rect.%s missing or malformed (use \"12px\" or \"34%%\")",
                 keys[i]);
        return zone_err(err, cap, screen, name, what);
      }
    }
  }

  z->layer = ctui_json_str(ctui_json_get(v, "layer"), "bottom");
  if (!valid_layer(z->layer)) {
    return zone_err(err, cap, screen, name,
                    "layer must be background, bottom, top or overlay");
  }
  int below =
      strcmp(z->layer, "background") == 0 || strcmp(z->layer, "bottom") == 0;
  z->type = ctui_json_str(ctui_json_get(v, "type"), below ? "desktop" : "dock");
  if (!valid_type(z->type)) {
    return zone_err(err, cap, screen, name,
                    "type must be desktop, dock or normal");
  }
  z->reserve = ctui_json_bool(ctui_json_get(v, "reserve"), 0);
  if (z->reserve && z->edge == CTUI_WM_EDGE_NONE) {
    return zone_err(err, cap, screen, name,
                    "reserve needs an edge-anchored rect (rect.edge) -- "
                    "layer-shell can only reserve space along an edge");
  }

  z->windows = ctui_json_bool(ctui_json_get(v, "windows"), 0);

  z->content = ctui_json_get(v, "content");
  if (!z->content ||
      !ctui_json_str(ctui_json_get(z->content, "widget"), NULL)) {
    return zone_err(err, cap, screen, name,
                    "missing \"content\" with a \"widget\" name");
  }
  z->kitty = ctui_json_get(v, "kitty");
  if (z->kitty && z->kitty->type != CTUI_JSON_OBJECT) {
    return zone_err(err, cap, screen, name,
                    "\"kitty\" must be an object of option overrides");
  }
  z->padding = ctui_json_get(v, "padding");
  if (load_padding(z) != 0) {
    return zone_err(err, cap, screen, name,
                    "\"padding\" is a number of pt (0 to 100), or {\"top\", "
                    "\"right\", \"bottom\", \"left\"} of them");
  }
  int terminal = strcmp(ctui_json_str(ctui_json_get(z->content, "widget"), ""),
                        "terminal") == 0;
  z->shared = ctui_json_bool(ctui_json_get(v, "shared"), !terminal);
  z->face = !terminal && ctui_json_bool(ctui_json_get(v, "face"),
                                        z->edge != CTUI_WM_EDGE_NONE);
  if (z->shared && terminal) {
    return zone_err(err, cap, screen, name,
                    "a terminal zone can't be \"shared\" -- it needs a kitty "
                    "of its own (its tabs, layouts and keys)");
  }
  /* a shared zone is ctui-host's by default (session 337: the host
   * verified on both screens); a zone of its own stays kitty's. A
   * terminal is kitty's unless it says "ctui": ctui-term on a surface of
   * ctui-host's (notes/terminal.md t2e) */
  const char *renderer =
      ctui_json_str(ctui_json_get(v, "renderer"), z->shared ? "ctui" : "kitty");
  z->ctui = strcmp(renderer, "ctui") == 0;
  z->terminal = terminal;
  if (!z->ctui && strcmp(renderer, "kitty") != 0) {
    return zone_err(err, cap, screen, name,
                    "\"renderer\" is \"kitty\" or \"ctui\"");
  }
  if (z->ctui && !z->shared && !terminal) {
    return zone_err(err, cap, screen, name,
                    "\"renderer\": \"ctui\" is for a shared zone or a "
                    "terminal (its surface is ctui-host's, there's no kitty "
                    "of its own)");
  }
  if (z->ctui && terminal && z->kitty) {
    return zone_err(err, cap, screen, name,
                    "a \"renderer\": \"ctui\" terminal has no kitty to take "
                    "\"kitty\" options");
  }
  return 0;
}

/* a screen's "backdrop" object -> one more zone, "backdrop": the whole
 * output, below every other zone */
static int load_backdrop(CTUI_WM_SCREEN *scr, const CTUI_JSON *v, char *err,
                         size_t cap) {
  if (!v) {
    return 0;
  }
  if (v->type != CTUI_JSON_OBJECT) {
    snprintf(err, cap, "%s: \"backdrop\" must be an object", scr->name);
    return -1;
  }
  for (int z = 0; z < scr->zone_count; z++) {
    if (strcmp(scr->zones[z].name, "backdrop") == 0) {
      return zone_err(err, cap, scr->name, "backdrop",
                      "the name is taken by the screen's \"backdrop\"");
    }
  }
  scr->zones =
      realloc(scr->zones, (size_t)(scr->zone_count + 1) * sizeof(*scr->zones));
  scr->zones[scr->zone_count++] =
      (CTUI_WM_ZONE){.name = "backdrop",
                     .x = {0, 1},
                     .y = {0, 1},
                     .w = {100, 1},
                     .h = {100, 1},
                     .layer = "background",
                     .type = "desktop",
                     .content = v,
                     .kitty = ctui_json_get(v, "kitty"),
                     .backdrop = 1,
                     .face = ctui_json_bool(ctui_json_get(v, "face"), 1),
                     .shared = ctui_json_bool(ctui_json_get(v, "shared"), 1)};
  CTUI_WM_ZONE *bz = &scr->zones[scr->zone_count - 1];
  if (bz->kitty && bz->kitty->type != CTUI_JSON_OBJECT) {
    return zone_err(err, cap, scr->name, "backdrop",
                    "\"kitty\" must be an object of option overrides");
  }
  /* ctui-host's, as a shared zone is (session 355: pixel for pixel
   * kitty's, in a look and without, scaled too); kitty's when it says so
   * or isn't shared */
  const char *renderer = ctui_json_str(ctui_json_get(v, "renderer"),
                                       bz->shared ? "ctui" : "kitty");
  bz->ctui = strcmp(renderer, "ctui") == 0;
  if (!bz->ctui && strcmp(renderer, "kitty") != 0) {
    return zone_err(err, cap, scr->name, "backdrop",
                    "\"renderer\" is \"kitty\" or \"ctui\"");
  }
  if (bz->ctui && !bz->shared) {
    return zone_err(err, cap, scr->name, "backdrop",
                    "\"renderer\": \"ctui\" is for a shared backdrop");
  }
  return 0;
}

static int load_notifications(CTUI_WM_NOTIFY_CFG *nc, const CTUI_JSON *v,
                              char *err, size_t err_cap) {
  *nc = (CTUI_WM_NOTIFY_CFG){
      .width = {420, 0}, .margin = {12, 0}, .timeout_ms = 5000, .history = 50};
  if (!v) {
    return 0;
  }
  if (v->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"notifications\" must be an object");
    return -1;
  }
  nc->enabled = 1;
  nc->settings = v;
  nc->screen = ctui_json_str(ctui_json_get(v, "screen"), NULL);
  const CTUI_JSON *w = ctui_json_get(v, "width");
  const CTUI_JSON *m = ctui_json_get(v, "margin");
  if ((w && (ctui_wm_len_parse(w, &nc->width) != 0 || nc->width.value <= 0)) ||
      (m && ctui_wm_len_parse(m, &nc->margin) != 0)) {
    snprintf(err, err_cap,
             "notifications: \"width\"/\"margin\" must be \"420px\" or "
             "\"20%%\"");
    return -1;
  }
  nc->timeout_ms = ctui_json_int(ctui_json_get(v, "timeout"), nc->timeout_ms);
  nc->history = ctui_json_int(ctui_json_get(v, "history"), nc->history);
  if (nc->timeout_ms < 0 || nc->history < 1) {
    snprintf(err, err_cap,
             "notifications: \"timeout\" (ms) can't be negative, "
             "\"history\" must be at least 1");
    return -1;
  }
  return 0;
}

/* wl_output's transform enum, in its order */
static const char *const TRANSFORMS[] = {
    "normal",  "90",         "180",         "270",
    "flipped", "flipped-90", "flipped-180", "flipped-270"};

int ctui_wm_transform_parse(const char *name) {
  for (int i = 0; name && i < 8; i++) {
    if (strcmp(name, TRANSFORMS[i]) == 0) {
      return i;
    }
  }
  return -1;
}

const char *ctui_wm_transform_name(int t) {
  return t >= 0 && t < 8 ? TRANSFORMS[t] : "normal";
}

int ctui_wm_output_cfg_parse(const CTUI_JSON *o, const char *name,
                             CTUI_WM_OUTPUT_CFG *out, char *err,
                             size_t err_cap) {
  *out = (CTUI_WM_OUTPUT_CFG){
      .name = name, .enabled = 1, .transform = -1, .adaptive_sync = -1};
  if (!o || o->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"outputs\" \"%s\" must be an object", name);
    return -1;
  }
  static const char *const KEYS[] = {
      "enabled", "mode", "x", "y", "scale", "transform", "adaptive_sync"};
  for (int i = 0; i < o->count; i++) {
    size_t k = 0;
    while (k < sizeof KEYS / sizeof *KEYS && strcmp(o->keys[i], KEYS[k])) {
      k++;
    }
    if (k == sizeof KEYS / sizeof *KEYS) {
      snprintf(err, err_cap, "\"outputs\" \"%s\": unknown key \"%s\"", name,
               o->keys[i]);
      return -1;
    }
  }
  const CTUI_JSON *en = ctui_json_get(o, "enabled");
  const CTUI_JSON *mode = ctui_json_get(o, "mode");
  const CTUI_JSON *x = ctui_json_get(o, "x");
  const CTUI_JSON *y = ctui_json_get(o, "y");
  const CTUI_JSON *scale = ctui_json_get(o, "scale");
  const CTUI_JSON *tr = ctui_json_get(o, "transform");
  const CTUI_JSON *vrr = ctui_json_get(o, "adaptive_sync");
  if ((en && en->type != CTUI_JSON_BOOL) ||
      (vrr && vrr->type != CTUI_JSON_BOOL)) {
    snprintf(err, err_cap,
             "\"outputs\" \"%s\": \"enabled\", \"adaptive_sync\" are "
             "true or false",
             name);
    return -1;
  }
  out->enabled = ctui_json_bool(en, 1);
  out->adaptive_sync = vrr ? vrr->boolean : -1;
  if (mode) {
    /* "WxH" or "WxH@Hz": the refresh the nearest listed one (a mode
     * listed at 119.998 Hz is "@120") */
    const char *m = ctui_json_str(mode, "");
    char *end;
    long w = strtol(m, &end, 10), h = 0;
    double hz = 0;
    int ok = end != m && *end == 'x';
    if (ok) {
      const char *hp = end + 1;
      h = strtol(hp, &end, 10);
      ok = end != hp;
    }
    if (ok && *end == '@') {
      const char *rp = end + 1;
      hz = strtod(rp, &end);
      ok = end != rp && hz > 0 && hz < 1000;
    }
    if (!ok || *end || w <= 0 || h <= 0 || w > 16384 || h > 16384) {
      snprintf(err, err_cap,
               "\"outputs\" \"%s\": \"mode\" is \"WIDTHxHEIGHT\" or "
               "\"WIDTHxHEIGHT@HZ\" (\"2560x1440@120\")",
               name);
      return -1;
    }
    out->width = (int)w;
    out->height = (int)h;
    out->refresh = (int)(hz * 1000 + 0.5);
  }
  if ((x && x->type != CTUI_JSON_NUMBER) ||
      (y && y->type != CTUI_JSON_NUMBER) || (!x != !y)) {
    snprintf(err, err_cap,
             "\"outputs\" \"%s\": \"x\" and \"y\" go together, in "
             "logical px",
             name);
    return -1;
  }
  if (x) {
    out->has_pos = 1;
    out->x = ctui_json_int(x, 0);
    out->y = ctui_json_int(y, 0);
  }
  if (scale) {
    out->scale = ctui_json_num(scale, 0);
    if (scale->type != CTUI_JSON_NUMBER || out->scale < 0.25 ||
        out->scale > 8) {
      snprintf(err, err_cap,
               "\"outputs\" \"%s\": \"scale\" is a number, 0.25 to 8", name);
      return -1;
    }
  }
  if (tr) {
    out->transform = ctui_wm_transform_parse(ctui_json_str(tr, NULL));
    if (out->transform < 0) {
      snprintf(err, err_cap,
               "\"outputs\" \"%s\": \"transform\" is \"normal\", \"90\", "
               "\"180\", \"270\" or one \"flipped\" (\"flipped-90\")",
               name);
      return -1;
    }
  }
  return 0;
}

static int load_popups(CTUI_WM_POPUPS_CFG *pc, const CTUI_JSON *v, char *err,
                       size_t err_cap) {
  *pc = (CTUI_WM_POPUPS_CFG){.border = 1};
  if (v && v->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"popups\" must be an object");
    return -1;
  }
  pc->border = ctui_json_bool(ctui_json_get(v, "border"), 1);
  pc->rounded = ctui_json_bool(ctui_json_get(v, "rounded"), 0);
  const CTUI_JSON *c = ctui_json_get(v, "color");
  if (c) {
    if (c->type != CTUI_JSON_STRING ||
        ctui_wm_parse_rgb(ctui_json_str(c, ""), pc->rgb) != 0) {
      snprintf(err, err_cap, "popups: \"color\" is \"#rrggbb\"");
      return -1;
    }
    pc->has_rgb = 1;
  }
  if (pc->border) {
    CTUI_MARGIN m = CTUI_WM_FRAME_MARGIN;
    pc->rows = m.top + m.bottom;
    pc->cols = m.left + m.right;
  }
  return 0;
}

/* "apps": {"fg": "default", "sel_bg": "cyan", ...}: the CTUI_STYLE of
 * the built-in apps, each key a colour name; "ui_nodes": true publishes
 * their ui/ control nodes */
static int load_apps(CTUI_STYLE *st, int *ui_nodes, const CTUI_JSON *v,
                     char *err, size_t err_cap) {
  *st = ctui_style_default;
  *ui_nodes = 0;
  if (!v) {
    return 0;
  }
  if (v->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"apps\" must be an object");
    return -1;
  }
  const struct {
    const char *key;
    unsigned char *to;
  } keys[] = {{"fg", &st->fg},           {"bg", &st->bg},
              {"dim_fg", &st->dim_fg},   {"title_fg", &st->title_fg},
              {"sel_fg", &st->sel_fg},   {"sel_bg", &st->sel_bg},
              {"mark_fg", &st->mark_fg}, {"error_fg", &st->error_fg}};
  for (int i = 0; i < v->count; i++) {
    const char *key = v->keys[i];
    if (strcmp(key, "ui_nodes") == 0) {
      if (v->items[i].type != CTUI_JSON_BOOL) {
        snprintf(err, err_cap, "apps: \"ui_nodes\" must be true or false");
        return -1;
      }
      *ui_nodes = ctui_json_bool(&v->items[i], 0);
      continue;
    }
    size_t k = 0;
    while (k < sizeof keys / sizeof *keys && strcmp(keys[k].key, key) != 0) {
      k++;
    }
    if (k == sizeof keys / sizeof *keys) {
      snprintf(err, err_cap, "apps: unknown key \"%s\"", key);
      return -1;
    }
    if (ctui_wm_color_name(ctui_json_str(&v->items[i], NULL), keys[k].to) !=
        0) {
      snprintf(err, err_cap,
               "apps: \"%s\" is a colour name (red, cyan, "
               "default, ...)",
               key);
      return -1;
    }
  }
  return 0;
}

static int load_lock(CTUI_WM_LOCK_CFG *lc, const CTUI_JSON *v, char *err,
                     size_t err_cap) {
  *lc = (CTUI_WM_LOCK_CFG){0};
  if (!v) {
    return 0;
  }
  const CTUI_JSON *size = ctui_json_get(v, "size");
  const char *const strings[] = {"font", "clock", "date", "pam_service",
                                 "screen"};
  if (v->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"lock\" must be an object");
    return -1;
  }
  for (size_t i = 0; i < sizeof strings / sizeof *strings; i++) {
    const CTUI_JSON *f = ctui_json_get(v, strings[i]);
    if (f && f->type != CTUI_JSON_STRING) {
      snprintf(err, err_cap, "lock: \"%s\" must be a string", strings[i]);
      return -1;
    }
  }
  if (size && (size->type != CTUI_JSON_NUMBER || size->number < 4 ||
               size->number > 200)) {
    snprintf(err, err_cap, "lock: \"size\" is in points (4 to 200)");
    return -1;
  }
  lc->font = ctui_json_str(ctui_json_get(v, "font"), NULL);
  lc->size = ctui_json_num(size, 0);
  lc->clock = ctui_json_str(ctui_json_get(v, "clock"), NULL);
  lc->date = ctui_json_str(ctui_json_get(v, "date"), NULL);
  lc->pam_service = ctui_json_str(ctui_json_get(v, "pam_service"), NULL);
  lc->screen = ctui_json_str(ctui_json_get(v, "screen"), NULL);
  return 0;
}

static int load_osd(CTUI_WM_OSD_CFG *oc, const CTUI_JSON *v, char *err,
                    size_t err_cap) {
  *oc = (CTUI_WM_OSD_CFG){
      .width = {400, 0}, .margin = {12, 1}, .timeout_ms = 1500};
  if (!v) {
    return 0;
  }
  if (v->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"osd\" must be an object");
    return -1;
  }
  oc->enabled = 1;
  oc->settings = v;
  oc->volume = ctui_json_bool(ctui_json_get(v, "volume"), -1);
  oc->screen = ctui_json_str(ctui_json_get(v, "screen"), NULL);
  const CTUI_JSON *w = ctui_json_get(v, "width");
  const CTUI_JSON *m = ctui_json_get(v, "margin");
  if ((w && (ctui_wm_len_parse(w, &oc->width) != 0 || oc->width.value <= 0)) ||
      (m && ctui_wm_len_parse(m, &oc->margin) != 0)) {
    snprintf(err, err_cap,
             "osd: \"width\"/\"margin\" must be \"400px\" or \"12%%\"");
    return -1;
  }
  oc->timeout_ms = ctui_json_int(ctui_json_get(v, "timeout"), oc->timeout_ms);
  if (oc->timeout_ms < 100) {
    snprintf(err, err_cap, "osd: \"timeout\" is in ms, at least 100");
    return -1;
  }
  return 0;
}

static int load_idle(CTUI_WM_IDLE_CFG *ic, const CTUI_JSON *v, char *err,
                     size_t err_cap) {
  *ic = (CTUI_WM_IDLE_CFG){
      .lock_s = 300, .screen_off_s = 600, .lock_before_sleep = 1};
  if (!v) {
    return 0;
  }
  if (v->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"idle\" must be an object");
    return -1;
  }
  ic->enabled = 1;
  ic->settings = v;
  static const char *const keys[] = {"lock", "screen_off", "suspend"};
  int *vals[] = {&ic->lock_s, &ic->screen_off_s, &ic->suspend_s};
  for (int i = 0; i < 3; i++) {
    const CTUI_JSON *t = ctui_json_get(v, keys[i]);
    if (t &&
        (t->type != CTUI_JSON_NUMBER || t->number < 0 || t->number > 86400)) {
      snprintf(err, err_cap,
               "idle: \"%s\" is in seconds (0 = never, at most a day)",
               keys[i]);
      return -1;
    }
    if (t) {
      *vals[i] = (int)t->number;
    }
  }
  ic->lock_before_sleep = ctui_json_bool(ctui_json_get(v, "lock_before_sleep"),
                                         ic->lock_before_sleep);
  /* none: our own locker, `ctui-wm lock` (lock.h) */
  const CTUI_JSON *cmd = ctui_json_get(v, "lock_command");
  if (!cmd) {
    return 0;
  }
  if (cmd->type != CTUI_JSON_ARRAY || cmd->count == 0) {
    snprintf(err, err_cap,
             "idle: \"lock_command\" must be a list: [\"swaylock\", \"-f\"]");
    return -1;
  }
  int n = cmd->count;
  ic->lock_command = calloc((size_t)n + 1, sizeof *ic->lock_command);
  for (int i = 0; i < n; i++) {
    ic->lock_command[i] = ctui_json_str(&cmd->items[i], NULL);
    if (!ic->lock_command[i]) {
      snprintf(err, err_cap, "idle: \"lock_command\" must hold strings");
      return -1;
    }
  }
  return 0;
}

static int load_clipboard(CTUI_WM_CLIPBOARD_CFG *cc, const CTUI_JSON *v,
                          char *err, size_t err_cap) {
  *cc = (CTUI_WM_CLIPBOARD_CFG){
      .history = 50, .save = 1, .width = {600, 0}, .lines = 16};
  if (!v) {
    return 0;
  }
  if (v->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"clipboard\" must be an object");
    return -1;
  }
  cc->enabled = 1;
  cc->settings = v;
  cc->screen = ctui_json_str(ctui_json_get(v, "screen"), NULL);
  cc->history = ctui_json_int(ctui_json_get(v, "history"), cc->history);
  cc->save = ctui_json_bool(ctui_json_get(v, "save"), cc->save);
  cc->lines = ctui_json_int(ctui_json_get(v, "lines"), cc->lines);
  const CTUI_JSON *w = ctui_json_get(v, "width");
  if (w && (ctui_wm_len_parse(w, &cc->width) != 0 || cc->width.value <= 0)) {
    snprintf(err, err_cap,
             "clipboard: \"width\" must be \"600px\" or \"40%%\"");
    return -1;
  }
  if (cc->history < 1 || cc->lines < 3) {
    snprintf(err, err_cap,
             "clipboard: \"history\" must be at least 1, "
             "\"lines\" at least 3");
    return -1;
  }
  return 0;
}

static int load_agents(CTUI_WM_AGENTS_CFG *ac, const CTUI_JSON *v, char *err,
                       size_t err_cap) {
  *ac = (CTUI_WM_AGENTS_CFG){.width = {520, 0}, .lines = 8, .max_lines = 20};
  if (!v) {
    return 0;
  }
  if (v->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"agents\" must be an object");
    return -1;
  }
  ac->settings = v;
  ac->network = ctui_json_bool(ctui_json_get(v, "network"), 0);
  ac->bluetooth = ctui_json_bool(ctui_json_get(v, "bluetooth"), 0);
  ac->polkit = ctui_json_bool(ctui_json_get(v, "polkit"), 0);
  ac->screen = ctui_json_str(ctui_json_get(v, "screen"), NULL);
  ac->lines = ctui_json_int(ctui_json_get(v, "lines"), ac->lines);
  ac->max_lines = ctui_json_int(ctui_json_get(v, "max_lines"), ac->max_lines);
  const CTUI_JSON *w = ctui_json_get(v, "width");
  if (w && (ctui_wm_len_parse(w, &ac->width) != 0 || ac->width.value <= 0)) {
    snprintf(err, err_cap, "agents: \"width\" must be \"520px\" or \"40%%\"");
    return -1;
  }
  if (ac->lines < 4 || ac->max_lines < ac->lines) {
    snprintf(err, err_cap,
             "agents: \"lines\" must be at least 4, "
             "\"max_lines\" at least \"lines\"");
    return -1;
  }
  return 0;
}

static int load_launcher(CTUI_WM_LAUNCHER_CFG *lc, const CTUI_JSON *v,
                         char *err, size_t err_cap) {
  *lc = (CTUI_WM_LAUNCHER_CFG){.width = {720, 0}, .lines = 14, .history = 200};
  const CTUI_JSON *pinned = ctui_json_get(v, "pinned");
  int n = pinned && pinned->type == CTUI_JSON_ARRAY ? pinned->count : 0;
  lc->pinned = calloc((size_t)n + 1, sizeof *lc->pinned);
  if (!v) {
    return 0;
  }
  if (v->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"launcher\" must be an object");
    return -1;
  }
  lc->enabled = 1;
  lc->settings = v;
  lc->screen = ctui_json_str(ctui_json_get(v, "screen"), NULL);
  lc->zone = ctui_json_str(ctui_json_get(v, "zone"), NULL);
  lc->lines = ctui_json_int(ctui_json_get(v, "lines"), lc->lines);
  lc->history = ctui_json_int(ctui_json_get(v, "history"), lc->history);
  if (pinned && pinned->type != CTUI_JSON_ARRAY) {
    snprintf(err, err_cap, "launcher: \"pinned\" must be a list of app ids");
    return -1;
  }
  for (int i = 0; i < n; i++) {
    lc->pinned[i] = ctui_json_str(&pinned->items[i], NULL);
    if (!lc->pinned[i] || !*lc->pinned[i]) {
      snprintf(err, err_cap,
               "launcher: \"pinned\" entries must be app ids "
               "like \"zen.desktop\"");
      return -1;
    }
  }
  lc->actions = ctui_json_get(v, "actions");
  for (int i = 0; lc->actions && i < lc->actions->count; i++) {
    const CTUI_JSON *list = &lc->actions->items[i];
    int ok =
        lc->actions->type == CTUI_JSON_OBJECT && list->type == CTUI_JSON_ARRAY;
    for (int k = 0; ok && k < list->count; k++) {
      ok = *ctui_json_str(ctui_json_get(&list->items[k], "name"), "") &&
           *ctui_json_str(ctui_json_get(&list->items[k], "exec"), "");
    }
    if (!ok) {
      snprintf(err, err_cap,
               "launcher: \"actions\" is {\"<app id>\": "
               "[{\"name\": ..., \"exec\": ...}]}");
      return -1;
    }
  }
  if (lc->actions && lc->actions->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "launcher: \"actions\" must be an object");
    return -1;
  }
  const CTUI_JSON *w = ctui_json_get(v, "width");
  if (w && (ctui_wm_len_parse(w, &lc->width) != 0 || lc->width.value <= 0)) {
    snprintf(err, err_cap, "launcher: \"width\" must be \"720px\" or \"40%%\"");
    return -1;
  }
  char screen[64], zone[64];
  if (lc->zone && sscanf(lc->zone, "%63[^/]/%63s", screen, zone) != 2) {
    snprintf(err, err_cap, "launcher: \"zone\" must look like \"DP-1/main\"");
    return -1;
  }
  if (lc->history < 1 || lc->lines < 3) {
    snprintf(err, err_cap,
             "launcher: \"history\" must be at least 1, "
             "\"lines\" at least 3");
    return -1;
  }
  return 0;
}

static int load_pinned(CTUI_WM_DIAL_CFG *dc, const CTUI_JSON *pinned, char *err,
                       size_t err_cap);

/* a workspace's layout: ctui-term's presets, and their panes */
static int ws_cells(const char *layout) {
  static const struct {
    const char *name;
    int cells;
  } L[] = {{"halves", 2}, {"stack", 2}, {"55/27.5", 2}, {"quad", 4}};
  for (size_t i = 0; layout && i < sizeof L / sizeof *L; i++) {
    if (strcmp(layout, L[i].name) == 0) {
      return L[i].cells;
    }
  }
  return 0;
}

/* a string for the workspace verb's fields: no tab or line break */
static int ws_str(const CTUI_JSON *v) {
  return v && v->type == CTUI_JSON_STRING && v->string[0] &&
         !strpbrk(v->string, "\t\r\n");
}

/* "workspaces" (config.h), each a tile after the pinned ones */
static int load_workspaces(CTUI_WM_DIAL_CFG *dc, const CTUI_JSON *v, char *err,
                           size_t err_cap) {
  if (!v) {
    return 0;
  }
  if (v->type != CTUI_JSON_ARRAY || v->count > CTUI_WM_DIAL_WORKSPACES ||
      dc->tile_count + v->count > CTUI_WM_DIAL_TILES) {
    snprintf(err, err_cap,
             "dial: \"workspaces\" must be a list of at most %d (%d tiles "
             "with the pinned ones)",
             CTUI_WM_DIAL_WORKSPACES, CTUI_WM_DIAL_TILES);
    return -1;
  }
  for (int i = 0; i < v->count; i++) {
    const CTUI_JSON *w = &v->items[i];
    CTUI_WM_DIAL_WS *ws = &dc->workspaces[i];
    const CTUI_JSON *panes = ctui_json_get(w, "panes");
    int cells = ws_cells(ctui_json_str(ctui_json_get(w, "layout"), NULL));
    int ok = w->type == CTUI_JSON_OBJECT && ws_str(ctui_json_get(w, "name")) &&
             cells && panes && panes->type == CTUI_JSON_ARRAY &&
             panes->count >= 1 && panes->count <= cells;
    for (int k = 0; ok && k < w->count; k++) {
      ok = strcmp(w->keys[k], "name") == 0 ||
           strcmp(w->keys[k], "layout") == 0 ||
           strcmp(w->keys[k], "panes") == 0;
    }
    for (int k = 0; ok && k < panes->count; k++) {
      const CTUI_JSON *p = &panes->items[k];
      ok = p->type == CTUI_JSON_OBJECT;
      for (int j = 0; ok && j < p->count; j++) {
        ok = (strcmp(p->keys[j], "run") == 0 ||
              strcmp(p->keys[j], "dir") == 0) &&
             ws_str(&p->items[j]);
      }
      if (ok) {
        ws->panes[k].run = ctui_json_str(ctui_json_get(p, "run"), NULL);
        ws->panes[k].dir = ctui_json_str(ctui_json_get(p, "dir"), NULL);
        ws->asks |= ws->panes[k].dir && strcmp(ws->panes[k].dir, "ask") == 0;
      }
    }
    if (!ok) {
      snprintf(err, err_cap,
               "dial: \"workspaces\" #%d must be {\"name\", \"layout\": "
               "halves | stack | 55/27.5 | quad, \"panes\": [{\"run\"?, "
               "\"dir\"?}, ...] (as many as its layout has, at most)}, "
               "strings without tabs",
               i + 1);
      return -1;
    }
    ws->name = ctui_json_str(ctui_json_get(w, "name"), NULL);
    ws->layout = ctui_json_str(ctui_json_get(w, "layout"), NULL);
    ws->pane_count = panes->count;
    dc->tiles[dc->tile_count++] = (CTUI_WM_DIAL_TILE){
        .kind = CTUI_WM_DIAL_WORKSPACE, .label = ws->name, .ws = i};
  }
  dc->ws_count = v->count;
  return 0;
}

/* "dial": {"pinned": [{"dir"} | {"app"} | {"run", "dir"?}, ...],
 * "recent", "on_exit": "close" | "dial", "workspaces"} */
static int load_dial(CTUI_WM_DIAL_CFG *dc, const CTUI_JSON *v, char *err,
                     size_t err_cap) {
  *dc = (CTUI_WM_DIAL_CFG){.recent = 8};
  if (!v) {
    return 0;
  }
  if (v->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"dial\" must be an object");
    return -1;
  }
  dc->enabled = 1;
  for (int i = 0; i < v->count; i++) {
    if (strcmp(v->keys[i], "pinned") != 0 &&
        strcmp(v->keys[i], "recent") != 0 &&
        strcmp(v->keys[i], "on_exit") != 0 &&
        strcmp(v->keys[i], "workspaces") != 0) {
      snprintf(err, err_cap, "dial: unknown key \"%s\"", v->keys[i]);
      return -1;
    }
  }
  const CTUI_JSON *recent = ctui_json_get(v, "recent");
  dc->recent = ctui_json_int(recent, dc->recent);
  if (recent &&
      (recent->type != CTUI_JSON_NUMBER || dc->recent < 0 || dc->recent > 50)) {
    snprintf(err, err_cap, "dial: \"recent\" must be a number, 0 to 50");
    return -1;
  }
  const CTUI_JSON *on_exit = ctui_json_get(v, "on_exit");
  const char *oe = ctui_json_str(on_exit, "close");
  if (on_exit && (on_exit->type != CTUI_JSON_STRING ||
                  (strcmp(oe, "close") != 0 && strcmp(oe, "dial") != 0))) {
    snprintf(err, err_cap, "dial: \"on_exit\" must be \"close\" or \"dial\"");
    return -1;
  }
  dc->on_exit_dial = strcmp(oe, "dial") == 0;
  const CTUI_JSON *pinned = ctui_json_get(v, "pinned");
  if (pinned && load_pinned(dc, pinned, err, err_cap) != 0) {
    return -1;
  }
  return load_workspaces(dc, ctui_json_get(v, "workspaces"), err, err_cap);
}

static int load_pinned(CTUI_WM_DIAL_CFG *dc, const CTUI_JSON *pinned, char *err,
                       size_t err_cap) {
  if (pinned->type != CTUI_JSON_ARRAY || pinned->count > CTUI_WM_DIAL_TILES) {
    snprintf(err, err_cap, "dial: \"pinned\" must be a list of at most %d",
             CTUI_WM_DIAL_TILES);
    return -1;
  }
  for (int i = 0; i < pinned->count; i++) {
    const CTUI_JSON *t = &pinned->items[i];
    int ok = t->type == CTUI_JSON_OBJECT;
    for (int k = 0; ok && k < t->count; k++) {
      const char *key = t->keys[k];
      ok = (strcmp(key, "dir") == 0 || strcmp(key, "app") == 0 ||
            strcmp(key, "run") == 0 || strcmp(key, "label") == 0) &&
           t->items[k].type == CTUI_JSON_STRING && t->items[k].string[0];
    }
    CTUI_WM_DIAL_TILE *d = &dc->tiles[i];
    if (ok) {
      d->label = ctui_json_str(ctui_json_get(t, "label"), NULL);
      d->dir = ctui_json_str(ctui_json_get(t, "dir"), NULL);
      d->app = ctui_json_str(ctui_json_get(t, "app"), NULL);
      d->run = ctui_json_str(ctui_json_get(t, "run"), NULL);
      ok = d->app ? !d->dir && !d->run : d->run || d->dir;
      d->kind = d->app   ? CTUI_WM_DIAL_APP
                : d->run ? CTUI_WM_DIAL_RUN
                         : CTUI_WM_DIAL_DIR;
    }
    if (!ok) {
      snprintf(err, err_cap,
               "dial: \"pinned\" #%d must be {\"dir\"}, {\"app\"} or "
               "{\"run\"} (with \"dir\"), each a string, \"label\" "
               "optional",
               i + 1);
      return -1;
    }
  }
  dc->tile_count = pinned->count;
  return 0;
}

char *ctui_wm_config_read(const char *path) {
  return ctui_wm_file_read(path, NULL);
}

/* "nodes": {"mount": DIR, "daemon": BOOL} (super_nodes.c) */
static int config_nodes(const CTUI_JSON *nodes, const char *path, char *err,
                        size_t err_cap) {
  if (nodes->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"nodes\" must be an object", path);
    return -1;
  }
  for (int i = 0; i < nodes->count; i++) {
    const char *key = nodes->keys[i];
    const CTUI_JSON *v = &nodes->items[i];
    int ok = strcmp(key, "mount") == 0
                 ? v->type == CTUI_JSON_STRING && v->string[0] == '/'
             : strcmp(key, "daemon") == 0 ? v->type == CTUI_JSON_BOOL
                                          : -1;
    if (ok < 0) {
      snprintf(err, err_cap, "%s: \"nodes\": unknown key \"%s\"", path, key);
      return -1;
    }
    if (!ok) {
      snprintf(err, err_cap, "%s: \"nodes\": \"%s\" must be %s", path, key,
               key[0] == 'm' ? "an absolute path" : "true or false");
      return -1;
    }
  }
  return 0;
}

/* ctui-top's "top" (apps/top/plist.h has the sort names too) */
static int check_top(const CTUI_JSON *top, char *why, size_t cap) {
  static const char *const boxes[] = {"cpu", "mem", "net", "procs", "gpu"};
  static const char *const sorts[] = {"pid",     "user", "cpu",  "mem",
                                      "threads", "io",   "name", "gpu"};
  if (!top) {
    return 0;
  }
  if (top->type != CTUI_JSON_OBJECT) {
    snprintf(why, cap, "must be an object");
    return -1;
  }
  const CTUI_JSON *every = ctui_json_get(top, "every_ms");
  if (every && (every->type != CTUI_JSON_NUMBER || every->number < 250 ||
                every->number > 60000)) {
    snprintf(why, cap, "\"every_ms\" must be a number from 250 to 60000");
    return -1;
  }
  const CTUI_JSON *b = ctui_json_get(top, "boxes");
  if (b && b->type != CTUI_JSON_ARRAY) {
    snprintf(why, cap, "\"boxes\" must be a list");
    return -1;
  }
  for (int i = 0; b && i < b->count; i++) {
    const char *n = ctui_json_str(&b->items[i], NULL);
    int ok = 0;
    for (size_t k = 0; n && k < sizeof boxes / sizeof *boxes; k++) {
      ok |= !strcmp(n, boxes[k]);
    }
    if (!ok) {
      snprintf(why, cap,
               "\"boxes\": \"cpu\", \"mem\", \"net\", \"procs\" or \"gpu\"");
      return -1;
    }
  }
  const CTUI_JSON *sort = ctui_json_get(top, "sort");
  if (sort) {
    const char *n = ctui_json_str(sort, NULL);
    int ok = 0;
    for (size_t k = 0; n && k < sizeof sorts / sizeof *sorts; k++) {
      ok |= !strcmp(n, sorts[k]);
    }
    if (!ok) {
      snprintf(why, cap,
               "\"sort\": pid, user, cpu, mem, threads, io, name or gpu");
      return -1;
    }
  }
  return 0;
}

CTUI_WM_CONFIG *ctui_wm_config_load(const char *path, char *err,
                                    size_t err_cap) {
  char *text = ctui_wm_file_read(path, NULL);
  if (!text) {
    snprintf(err, err_cap, "%s: can't read file", path);
    return NULL;
  }
  CTUI_WM_CONFIG *cfg = ctui_wm_config_parse(text, path, err, err_cap);
  free(text);
  return cfg;
}

/* whether a screen or zone name can go into file names (sockets, state
 * dirs "<screen>.<zone>"): not empty, no "/", no leading ".", no control
 * bytes */
static int good_name(const char *n) {
  if (!n[0] || n[0] == '.') {
    return 0;
  }
  for (const unsigned char *p = (const unsigned char *)n; *p; p++) {
    if (*p == '/' || *p < 0x20 || *p == 0x7f) {
      return 0;
    }
  }
  return 1;
}

CTUI_WM_CONFIG *ctui_wm_config_parse(const char *text, const char *path,
                                     char *err, size_t err_cap) {
  char perr[256];
  CTUI_JSON *doc = ctui_json_parse(text, perr, sizeof perr);
  if (!doc) {
    snprintf(err, err_cap, "%s: %s", path, perr);
    return NULL;
  }

  CTUI_WM_CONFIG *cfg = calloc(1, sizeof(*cfg));
  cfg->doc = doc;
  const CTUI_JSON *screens = ctui_json_get(doc, "screens");
  if (!screens || screens->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: missing top-level \"screens\" object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }

  cfg->screens = calloc((size_t)screens->count, sizeof(*cfg->screens));
  cfg->screen_count = screens->count;
  /* one kitty terminal zone at most: the window list, Alt+Tab and the
   * launcher treat it as "the terminal" (docs/config.md); and one
   * ctui-term beside it while the two live side by side (t2e) */
  const char *term_screen[2] = {NULL, NULL}, *term_zone[2] = {NULL, NULL};
  for (int s = 0; s < screens->count; s++) {
    CTUI_WM_SCREEN *scr = &cfg->screens[s];
    const CTUI_JSON *sv = &screens->items[s];
    scr->name = screens->keys[s];
    /* the parser keeps both of a key given twice, and lookups find the
     * first: a second "DP-1" (or "main" below) would be half-ignored */
    for (int k = 0; k < s; k++) {
      if (strcmp(screens->keys[k], scr->name) == 0) {
        snprintf(err, err_cap, "%s: screen \"%s\" given twice", path,
                 scr->name);
        ctui_wm_config_free(cfg);
        return NULL;
      }
    }
    if (!good_name(scr->name)) {
      snprintf(err, err_cap,
               "%s: screen \"%s\": an output name, without \"/\" or a "
               "leading \".\"",
               path, scr->name);
      ctui_wm_config_free(cfg);
      return NULL;
    }

    const char *size = ctui_json_str(ctui_json_get(sv, "size"), NULL);
    if (size && (sscanf(size, "%dx%d", &scr->width, &scr->height) != 2 ||
                 scr->width <= 0 || scr->height <= 0)) {
      snprintf(err, err_cap, "%s: \"size\" must look like \"2560x1440\"",
               scr->name);
      ctui_wm_config_free(cfg);
      return NULL;
    }

    const CTUI_JSON *zones = ctui_json_get(sv, "zones");
    if (!zones || zones->type != CTUI_JSON_OBJECT) {
      snprintf(err, err_cap, "%s: missing \"zones\" object", scr->name);
      ctui_wm_config_free(cfg);
      return NULL;
    }
    scr->zones = calloc((size_t)zones->count, sizeof(*scr->zones));
    scr->zone_count = zones->count;
    for (int z = 0; z < zones->count; z++) {
      for (int k = 0; k < z; k++) {
        if (strcmp(zones->keys[k], zones->keys[z]) == 0) {
          snprintf(err, err_cap, "%s: zone \"%s\" given twice", scr->name,
                   zones->keys[z]);
          ctui_wm_config_free(cfg);
          return NULL;
        }
      }
      if (!good_name(zones->keys[z])) {
        snprintf(err, err_cap,
                 "%s: zone \"%s\": a name without \"/\" or a leading "
                 "\".\"",
                 scr->name, zones->keys[z]);
        ctui_wm_config_free(cfg);
        return NULL;
      }
      if (load_zone(&scr->zones[z], scr->name, zones->keys[z], &zones->items[z],
                    err, err_cap)) {
        ctui_wm_config_free(cfg);
        return NULL;
      }
      if (!scr->zones[z].terminal) {
        continue;
      }
      int kind = scr->zones[z].ctui;
      if (term_zone[kind]) {
        snprintf(err, err_cap,
                 "%s/%s: only one \"terminal\" zone%s is supported (%s/%s "
                 "is one)",
                 scr->name, zones->keys[z],
                 kind ? " with \"renderer\": \"ctui\"" : "", term_screen[kind],
                 term_zone[kind]);
        ctui_wm_config_free(cfg);
        return NULL;
      }
      term_screen[kind] = scr->name;
      term_zone[kind] = zones->keys[z];
    }
    if (load_backdrop(scr, ctui_json_get(sv, "backdrop"), err, err_cap)) {
      ctui_wm_config_free(cfg);
      return NULL;
    }
  }

  if (load_notifications(&cfg->notifications,
                         ctui_json_get(doc, "notifications"), err, err_cap)) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  const CTUI_JSON *tray = ctui_json_get(doc, "tray");
  if (tray && tray->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"tray\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->tray = tray != NULL;
  cfg->tray_menu = ctui_json_get(tray, "menu");
  if (load_osd(&cfg->osd, ctui_json_get(doc, "osd"), err, err_cap)) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  const CTUI_JSON *windows = ctui_json_get(doc, "windows");
  if (windows && windows->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"windows\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->windows = windows != NULL;
  cfg->windows_backend =
      ctui_json_str(ctui_json_get(windows, "backend"), "auto");
  if (strcmp(cfg->windows_backend, "auto") != 0 &&
      strcmp(cfg->windows_backend, "kwin") != 0 &&
      strcmp(cfg->windows_backend, "wlr") != 0 &&
      strcmp(cfg->windows_backend, "river") != 0) {
    snprintf(err, err_cap,
             "%s: \"windows\" \"backend\" must be \"auto\", \"kwin\", "
             "\"wlr\" or \"river\"",
             path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  const CTUI_JSON *media = ctui_json_get(doc, "media");
  if (media && media->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"media\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->media = media != NULL;
  const CTUI_JSON *volume = ctui_json_get(doc, "volume");
  if (volume && volume->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"volume\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->volume = volume != NULL;
  const CTUI_JSON *network = ctui_json_get(doc, "network");
  if (network && network->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"network\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->network = network != NULL;
  const CTUI_JSON *vpn = ctui_json_get(doc, "vpn");
  if (vpn && vpn->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"vpn\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->vpn = vpn != NULL;
  const CTUI_JSON *battery = ctui_json_get(doc, "battery");
  if (battery && battery->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"battery\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->battery = battery != NULL;
  const CTUI_JSON *bluetooth = ctui_json_get(doc, "bluetooth");
  if (bluetooth && bluetooth->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"bluetooth\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->bluetooth = bluetooth != NULL;
  const CTUI_JSON *devices = ctui_json_get(doc, "devices");
  if (devices && devices->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"devices\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->devices = devices != NULL;
  cfg->devices_all = ctui_json_bool(ctui_json_get(devices, "all"), 0);
  cfg->devices_automount =
      ctui_json_bool(ctui_json_get(devices, "automount"), 0);
  const CTUI_JSON *files = ctui_json_get(doc, "files");
  if (files && files->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"files\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->files_manager = ctui_json_bool(ctui_json_get(files, "manager"), 0);
  cfg->files_chooser = ctui_json_bool(ctui_json_get(files, "chooser"), 0);
  if (load_clipboard(&cfg->clipboard, ctui_json_get(doc, "clipboard"), err,
                     err_cap)) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  if (load_idle(&cfg->idle, ctui_json_get(doc, "idle"), err, err_cap)) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  if (load_lock(&cfg->lock, ctui_json_get(doc, "lock"), err, err_cap)) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  if (load_launcher(&cfg->launcher, ctui_json_get(doc, "launcher"), err,
                    err_cap)) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  if (load_dial(&cfg->dial, ctui_json_get(doc, "dial"), err, err_cap)) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  if (load_agents(&cfg->agents, ctui_json_get(doc, "agents"), err, err_cap)) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  const CTUI_JSON *docs = ctui_json_get(doc, "docs");
  const CTUI_JSON *viewer = ctui_json_get(docs, "viewer");
  if ((docs && docs->type != CTUI_JSON_OBJECT) ||
      (viewer && viewer->type != CTUI_JSON_STRING)) {
    snprintf(err, err_cap,
             "%s: \"docs\" must be an object, its \"viewer\" a command", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->docs_viewer = ctui_json_str(viewer, NULL);
  cfg->screenshot = ctui_json_get(doc, "screenshot");
  if (cfg->screenshot && cfg->screenshot->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"screenshot\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->lights = ctui_json_get(doc, "lights");
  if (cfg->lights && cfg->lights->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"lights\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->remote = ctui_json_get(doc, "remote");
  if (cfg->remote && cfg->remote->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"remote\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->nodes = ctui_json_get(doc, "nodes");
  if (cfg->nodes && config_nodes(cfg->nodes, path, err, err_cap) != 0) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->mouse = ctui_json_get(doc, "mouse");
  if (cfg->mouse && cfg->mouse->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"mouse\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->keyboard = ctui_json_get(doc, "keyboard");
  if (cfg->keyboard && cfg->keyboard->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"keyboard\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->look = ctui_json_get(doc, "look");
  cfg->start = ctui_json_get(doc, "start");
  cfg->wm = ctui_json_get(doc, "wm");
  if (cfg->wm && cfg->wm->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"wm\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  const CTUI_JSON *outs = ctui_json_get(doc, "outputs");
  if (outs && outs->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: \"outputs\" must be an object", path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  if (outs && outs->count) {
    cfg->outputs = calloc((size_t)outs->count, sizeof *cfg->outputs);
    if (!cfg->outputs) {
      ctui_wm_config_free(cfg);
      return NULL;
    }
  }
  for (int i = 0; outs && i < outs->count; i++) {
    char why[256];
    if (ctui_wm_output_cfg_parse(&outs->items[i], outs->keys[i],
                                 &cfg->outputs[cfg->output_count], why,
                                 sizeof why) != 0) {
      snprintf(err, err_cap, "%s: %s", path, why);
      ctui_wm_config_free(cfg);
      return NULL;
    }
    cfg->output_count++;
  }
  cfg->vms = ctui_json_get(doc, "vms");
  const CTUI_JSON *viewers = ctui_json_get(cfg->vms, "viewers");
  if ((cfg->vms && cfg->vms->type != CTUI_JSON_OBJECT) ||
      (viewers && viewers->type != CTUI_JSON_OBJECT)) {
    snprintf(err, err_cap, "%s: \"vms\" must be an object, its \"viewers\" too",
             path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->top = ctui_json_get(doc, "top");
  char top_why[160];
  if (check_top(cfg->top, top_why, sizeof top_why) != 0) {
    snprintf(err, err_cap, "%s: \"top\": %s", path, top_why);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  cfg->git = ctui_json_get(doc, "git");
  const CTUI_JSON *scan = ctui_json_get(cfg->git, "scan");
  const CTUI_JSON *repos = ctui_json_get(cfg->git, "repos");
  const CTUI_JSON *depth = ctui_json_get(cfg->git, "depth");
  int bad = 0;
  for (int i = 0; scan && scan->type == CTUI_JSON_ARRAY && i < scan->count;
       i++) {
    bad |= scan->items[i].type != CTUI_JSON_STRING;
  }
  for (int i = 0; repos && repos->type == CTUI_JSON_ARRAY && i < repos->count;
       i++) {
    bad |= repos->items[i].type != CTUI_JSON_STRING;
  }
  if ((cfg->git && cfg->git->type != CTUI_JSON_OBJECT) ||
      (scan && scan->type != CTUI_JSON_ARRAY) ||
      (repos && repos->type != CTUI_JSON_ARRAY) || bad ||
      (depth && ctui_json_llong(depth, -1) < 1)) {
    snprintf(err, err_cap,
             "%s: \"git\" must be an object: \"scan\" and \"repos\" "
             "lists of dirs, \"depth\" a number from 1",
             path);
    ctui_wm_config_free(cfg);
    return NULL;
  }
  if (load_apps(&cfg->apps_style, &cfg->apps_ui_nodes,
                ctui_json_get(doc, "apps"), err, err_cap)) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  if (load_popups(&cfg->popups, ctui_json_get(doc, "popups"), err, err_cap)) {
    ctui_wm_config_free(cfg);
    return NULL;
  }
  const struct {
    const char *key, *screen;
  } popups[] = {{"notifications", cfg->notifications.screen},
                {"osd", cfg->osd.screen},
                {"clipboard", cfg->clipboard.screen},
                {"launcher", cfg->launcher.screen},
                {"agents", cfg->agents.screen}};
  for (size_t i = 0; i < sizeof popups / sizeof *popups; i++) {
    int found = !popups[i].screen;
    for (int k = 0; !found && k < cfg->screen_count; k++) {
      found = strcmp(cfg->screens[k].name, popups[i].screen) == 0;
    }
    if (!found) {
      snprintf(err, err_cap, "%s: %s: no screen \"%s\" in \"screens\"", path,
               popups[i].key, popups[i].screen);
      ctui_wm_config_free(cfg);
      return NULL;
    }
  }

  ctui_logf(E_INF, "[CTUI_WM:CONFIG] - loaded %s @ tick %d (%d screens)\n",
            path, ctui_tick_advance(), cfg->screen_count);
  return cfg;
}

void ctui_wm_config_free(CTUI_WM_CONFIG *cfg) {
  if (!cfg) {
    return;
  }
  for (int s = 0; s < cfg->screen_count; s++) {
    free(cfg->screens[s].zones);
  }
  free(cfg->screens);
  free(cfg->outputs);
  free(cfg->launcher.pinned);
  free(cfg->idle.lock_command);
  ctui_json_free(cfg->doc);
  free(cfg);
}

static const CTUI_JSON *content_nth(const CTUI_JSON *c, int *n) {
  if ((*n)-- == 0) {
    return c;
  }
  const CTUI_JSON *children = ctui_json_get(c, "children");
  for (int i = 0;
       children && children->type == CTUI_JSON_ARRAY && i < children->count;
       i++) {
    const CTUI_JSON *found = content_nth(&children->items[i], n);
    if (found) {
      return found;
    }
  }
  return NULL;
}

const CTUI_JSON *ctui_wm_content_nth(const CTUI_JSON *content, int n) {
  return content && n >= 0 ? content_nth(content, &n) : NULL;
}

const CTUI_WM_ZONE *ctui_wm_config_find(const CTUI_WM_CONFIG *cfg,
                                        const char *screen, const char *zone) {
  for (int s = 0; s < cfg->screen_count; s++) {
    if (strcmp(cfg->screens[s].name, screen) != 0) {
      continue;
    }
    for (int z = 0; z < cfg->screens[s].zone_count; z++) {
      if (strcmp(cfg->screens[s].zones[z].name, zone) == 0) {
        return &cfg->screens[s].zones[z];
      }
    }
  }
  return NULL;
}

static int resolve(CTUI_WM_LEN len, int total) {
  return (int)lround(len.percent ? len.value * total / 100.0 : len.value);
}

CTUI_WM_RECT ctui_wm_zone_rect(const CTUI_WM_ZONE *zone, int out_w, int out_h) {
  switch (zone->edge) {
  case CTUI_WM_EDGE_TOP:
    return (CTUI_WM_RECT){0, 0, out_w, resolve(zone->h, out_h)};
  case CTUI_WM_EDGE_BOTTOM: {
    int h = resolve(zone->h, out_h);
    return (CTUI_WM_RECT){0, out_h - h, out_w, h};
  }
  case CTUI_WM_EDGE_LEFT:
    return (CTUI_WM_RECT){0, 0, resolve(zone->w, out_w), out_h};
  case CTUI_WM_EDGE_RIGHT: {
    int w = resolve(zone->w, out_w);
    return (CTUI_WM_RECT){out_w - w, 0, w, out_h};
  }
  case CTUI_WM_EDGE_NONE:
    break;
  }
  return (CTUI_WM_RECT){resolve(zone->x, out_w), resolve(zone->y, out_h),
                        resolve(zone->w, out_w), resolve(zone->h, out_h)};
}
