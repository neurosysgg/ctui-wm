#ifndef CTUI_WM_CONFIG_H
#define CTUI_WM_CONFIG_H

#include "json.h"

#include <stddef.h>

/* ctui-wm's configuration model: screens -> zones -> content. A zone is a
 * rectangle on one output, drawn as its own layer-shell surface (one
 * `kitten panel`); its content is a widget tree built by zone.c. See
 * PLAN.md's Architecture section and config.example.json. */

/* "28px" / "28" (px) or "17%" (of the output's logical size) */
typedef struct {
  double value;
  int percent;
} CTUI_WM_LEN;

typedef enum {
  CTUI_WM_EDGE_NONE, /* free rect: x/y/w/h */
  CTUI_WM_EDGE_TOP,  /* full width, height h */
  CTUI_WM_EDGE_BOTTOM,
  CTUI_WM_EDGE_LEFT, /* full height, width w */
  CTUI_WM_EDGE_RIGHT,
} CTUI_WM_EDGE;

typedef struct {
  const char *name;
  CTUI_WM_EDGE edge;
  CTUI_WM_LEN x, y, w, h;
  const char *layer; /* background | bottom | top | overlay */
  int reserve;       /* exclusive zone; edge-anchored zones only */
  const char *type;  /* desktop | dock | normal: what KWin treats the
                      * surface as (layer-shell namespace). Show Desktop
                      * hides "normal" ones. Default: desktop below
                      * windows, dock above them */
  const CTUI_WM_JSON *content; /* {"widget": ..., settings...} */
  const CTUI_WM_JSON *kitty;   /* optional {"option": value} -> -o */
} CTUI_WM_ZONE;

typedef struct {
  const char *name;  /* output name, e.g. "DP-1" */
  int width, height; /* logical px from "size": "WxH", 0 = ask the
                      * compositor (outputs.c) */
  CTUI_WM_ZONE *zones;
  int zone_count;
} CTUI_WM_SCREEN;

typedef struct {
  CTUI_WM_JSON *doc; /* owns every string/pointer above */
  CTUI_WM_SCREEN *screens;
  int screen_count;
} CTUI_WM_CONFIG;

/* resolved zone geometry in logical px */
typedef struct {
  int x, y, w, h;
} CTUI_WM_RECT;

/* the layer-shell namespace for a zone's surface: KWin maps "desktop" and
 * "dock" to those window types, anything else is a normal window (which
 * Show Desktop hides), so "normal" zones get "ctui-wm.<screen>.<zone>".
 * Returns a static buffer. */
const char *ctui_wm_zone_namespace(const char *screen, const CTUI_WM_ZONE *z);

/* $CTUI_WM_CONFIG, else $XDG_CONFIG_HOME/ctui-wm/config.json, else
 * ~/.config/ctui-wm/config.json. Returns a static buffer. */
const char *ctui_wm_config_default_path(void);

/* where screen/zone's kitty listens for remote control:
 * $XDG_RUNTIME_DIR/ctui-wm/<screen>.<zone>.sock. Returns a static buffer. */
const char *ctui_wm_zone_socket(const char *screen, const char *zone);

/* reads, parses and validates path. On any problem returns NULL with a
 * human-readable reason in err (JSON syntax errors carry line/col;
 * semantic ones name the screen/zone). */
CTUI_WM_CONFIG *ctui_wm_config_load(const char *path, char *err,
                                    size_t err_cap);
void ctui_wm_config_free(CTUI_WM_CONFIG *cfg);

/* "DP-1/widgets" style lookup; NULL if absent */
const CTUI_WM_ZONE *ctui_wm_config_find(const CTUI_WM_CONFIG *cfg,
                                        const char *screen,
                                        const char *zone);

/* resolves zone's lengths against an output of out_w x out_h logical px */
CTUI_WM_RECT ctui_wm_zone_rect(const CTUI_WM_ZONE *zone, int out_w, int out_h);

/* parses a length string/number; 0 on success, -1 if malformed */
int ctui_wm_len_parse(const CTUI_WM_JSON *v, CTUI_WM_LEN *out);

#endif
