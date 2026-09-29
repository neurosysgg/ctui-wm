/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

/* building a zone's widget tree: ctui_wm_build() dispatches a content
 * object to its builder (zone/builders.c) or a plugin's widget slot, and
 * makes one-row widgets open their popup when clicked */

#include "zone/zone_internal.h"

#include "widgets/devview.h"
#include "widgets/drawn.h"

#include "look/lookconf.h"

#include "base/hub.h"
#include "base/plugin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

CTUI_WM_ZONE_HERE ctui_wm_zone_here = {.screen = "", .zone = ""};

CTUI_WIDGET *ctui_wm_zone_new_widget(void *data,
                                     void (*render)(CTUI_WIDGET *,
                                                    CTUI_COMPOSITOR *)) {
  CTUI_WIDGET *w = malloc(sizeof(*w));
  *w = ctui_widget_make(0, 0, 0, 0, data, render, NULL);
  return w;
}

/* --- "text": word-wrapped UTF-8 text, also the error display --- */

typedef struct {
  const char *text;
  unsigned char fg, bg;
  int center;
} CTUI_WM_TEXT;

static void text_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_TEXT *t = self->widget_data;
  const char *p = t->text;
  const char *line;
  size_t len;
  for (int row = 0; row < self->h && ctui_wm_wrap(&p, self->w, &line, &len);
       row++) {
    char chunk[len + 1];
    memcpy(chunk, line, len);
    chunk[len] = '\0';
    int col = t->center ? (self->w - ctui_utf8_width(chunk)) / 2 : 0;
    ctui_widget_puts(self, comp, row, col, chunk, t->fg, t->bg);
  }
}

CTUI_WIDGET *ctui_wm_zone_make_text(const char *text, unsigned char fg,
                                    unsigned char bg, int center) {
  CTUI_WM_TEXT *t = malloc(sizeof(*t));
  *t = (CTUI_WM_TEXT){.text = text, .fg = fg, .bg = bg, .center = center};
  return ctui_wm_zone_new_widget(t, text_render);
}

/* --- widget popups: a click on a one-row widget shows it in full --- */

/* the content objects built so far in this zone: the next one's index for
 * ctui_wm_content_nth() */
static int g_build_count = 0;

/* widgets that pop up their full form when clicked in one row */
static const char *const POPUP_WIDGETS[] = {"network", "battery", "bluetooth",
                                            "devices"};

#define CTUI_WM_MAX_OPENERS 16
static struct {
  CTUI_WIDGET *widget;
  const char *name; /* one of POPUP_WIDGETS */
  int index;        /* its content's, in the zone */
} g_openers[CTUI_WM_MAX_OPENERS];
static int g_opener_count = 0;

/* a left click on the widget while it's one row high: asks the
 * supervisor for its popup, with where the click was so it goes under
 * (or over) it */
static int handle_opener(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (self->h >= 2 || m->action != CTUI_MOUSE_PRESS || m->button != 0 ||
      !ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  int index = -1;
  const char *name = "";
  for (int i = 0; i < g_opener_count; i++) {
    if (g_openers[i].widget == self) {
      index = g_openers[i].index;
      name = g_openers[i].name;
    }
  }
  /* no devices: its bar may be blank ("empty": ""), and there'd be
   * nothing to show */
  if (strcmp(name, "devices") == 0 &&
      ((const CTUI_WM_DEVVIEW *)self->widget_data)->count == 0) {
    return 0;
  }
  struct winsize ws = {0};
  ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws);
  CTUI_WM_BUF b = {0};
  char where[160];
  snprintf(where, sizeof where, "%s/%s", ctui_wm_zone_here.screen,
           ctui_wm_zone_here.zone);
  ctui_wm_buf_printf(&b, "{\"cmd\":\"widget_popup\",\"zone\":");
  ctui_wm_json_quote(&b, where);
  ctui_wm_buf_printf(&b,
                     ",\"index\":%d,\"col\":%d,\"cols\":%d,\"rows\":%d,"
                     "\"xpixel\":%d,\"ypixel\":%d}",
                     index, self->x, ws.ws_col, ws.ws_row, ws.ws_xpixel,
                     ws.ws_ypixel);
  if (ctui_wm_hub_tell(ctui_wm_hub_socket(), b.s) != 0) {
    ctui_log(E_WRN, "[CTUI_WM:ZONE] - widget popup: no supervisor\n");
  }
  free(b.s);
  return 0;
}

static void opener_setup(CTUI_WIDGET *self) {
  ctui_mouse_enable(0);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_opener);
}

static void add_opener(CTUI_WIDGET *w, const char *name, int index) {
  for (size_t i = 0; i < sizeof POPUP_WIDGETS / sizeof *POPUP_WIDGETS; i++) {
    if (strcmp(name, POPUP_WIDGETS[i]) == 0 &&
        g_opener_count < CTUI_WM_MAX_OPENERS) {
      g_openers[g_opener_count].widget = w;
      g_openers[g_opener_count].name = POPUP_WIDGETS[i];
      g_openers[g_opener_count++].index = index;
      ctui_wm_after_init(w, opener_setup);
    }
  }
}

/* --- plugin widgets: a name no builder has is a plugin's (plugin.h) --- */

static int builtin(const char *name) {
  for (size_t i = 0; i < ctui_wm_zone_builder_count; i++) {
    if (strcmp(name, ctui_wm_zone_builders[i].name) == 0) {
      return 1;
    }
  }
  return 0;
}

/* a plugin's name is its file's: [a-z0-9_-] only, so it stays a name */
static int plugin_name(const char *name) {
  if (!*name || strlen(name) > 32) {
    return 0;
  }
  for (const char *c = name; *c; c++) {
    if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_' ||
          *c == '-')) {
      return 0;
    }
  }
  return 1;
}

static CTUI_WIDGET *build_plugin(const char *name, const CTUI_WM_JSON *s,
                                 char *err, size_t cap) {
  static const CTUI_WM_CONFIG empty;
  if (!plugin_name(name)) {
    snprintf(err, cap, "unknown widget \"%s\"", name);
    return NULL;
  }
  char why[400];
  const CTUI_WM_CONFIG *cfg =
      ctui_wm_zone_here.cfg ? ctui_wm_zone_here.cfg : &empty;
  const CTUI_WM_PLUGIN *p = ctui_wm_plugin_load(name, cfg, why, sizeof why);
  if (!p || !p->widget) {
    snprintf(err, cap, "unknown widget \"%s\" (%s)", name,
             p ? "its plugin has no widget" : why);
    return NULL;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - building \"%s\" (plugin) @ tick %d\n",
            name, ctui_tick_advance());
  CTUI_WIDGET *w = p->widget(s, err, cap);
  if (w && ctui_wm_color_bad()[0]) {
    snprintf(err, cap, "%s: unknown color \"%s\"", name, ctui_wm_color_bad());
    w = NULL;
  }
  ctui_wm_color_bad_clear();
  return w;
}

/* whether content uses a plugin widget anywhere: those may draw kitty
 * pixels, so the zone negotiates kitty graphics for them */
int ctui_wm_zone_uses_plugin(const CTUI_WM_JSON *v) {
  if (!v) {
    return 0;
  }
  if (v->type == CTUI_WM_JSON_OBJECT) {
    const char *name = ctui_wm_json_str(ctui_wm_json_get(v, "widget"), NULL);
    if (name && !builtin(name)) {
      return 1;
    }
  }
  if (v->type == CTUI_WM_JSON_OBJECT || v->type == CTUI_WM_JSON_ARRAY) {
    for (int i = 0; i < v->count; i++) {
      if (ctui_wm_zone_uses_plugin(&v->items[i])) {
        return 1;
      }
    }
  }
  return 0;
}

CTUI_WIDGET *ctui_wm_build(const CTUI_WM_JSON *content, char *err,
                           size_t err_cap) {
  int index = g_build_count++;
  const char *name =
      ctui_wm_json_str(ctui_wm_json_get(content, "widget"), NULL);
  if (!name) {
    snprintf(err, err_cap, "content without a \"widget\" name");
    return NULL;
  }
  for (size_t i = 0; i < ctui_wm_zone_builder_count; i++) {
    if (strcmp(name, ctui_wm_zone_builders[i].name) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:ZONE] - building \"%s\" @ tick %d\n", name,
                ctui_tick_advance());
      CTUI_WIDGET *w = ctui_wm_zone_builders[i].build(content, err, err_cap);
      if (w && ctui_wm_color_bad()[0]) {
        snprintf(err, err_cap,
                 "%s: unknown color \"%s\" (default, black, red, green, "
                 "yellow, blue, magenta, cyan, white)",
                 name, ctui_wm_color_bad());
        w = NULL; /* leaked: the zone only shows the error from here on */
      }
      ctui_wm_color_bad_clear();
      if (w) {
        add_opener(w, name, index);
      }
      return w;
    }
  }
  return build_plugin(name, content, err, err_cap);
}

void ctui_wm_zone_begin(const CTUI_WM_CONFIG *cfg, const char *screen,
                        const char *zone) {
  ctui_wm_zone_here.cfg = cfg;
  ctui_wm_zone_here.screen = screen;
  ctui_wm_zone_here.zone = zone;
  g_build_count = g_opener_count = 0;
  ctui_wm_zone_set_look(cfg);
}

void ctui_wm_zone_set_look(const CTUI_WM_CONFIG *cfg) {
  /* the widgets draw their controls in it (widgets/drawn.h); a bad one
   * was the supervisor's error at load, text here */
  CTUI_WM_LOOK look;
  char err[160];
  ctui_wm_drawn_set_look(
      cfg && ctui_wm_look_parse(cfg->look, &look, err, sizeof err) == 1 ? &look
                                                                        : NULL);
}
