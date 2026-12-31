/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

/* building a zone's widget tree: ctui_wm_build() dispatches a content
 * object to its builder (zone/builders.c) or a plugin's widget slot, and
 * makes one-row widgets open their popup when clicked */

#include "zone/zone_internal.h"

#include "widgets/devview.h"

#include "look/lookconf.h"
#include "look/remote.h"

#include "base/hub.h"
#include "base/plugin.h"
#include "base/winsize.h"
#include "widgets/lookicons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

CTUI_WM_ZONE_HERE ctui_wm_zone_here = {.screen = "", .zone = "", .link.fd = -1};

CTUI_WIDGET *ctui_wm_zone_new_widget(void *data,
                                     void (*render)(CTUI_WIDGET *,
                                                    CTUI_COMPOSITOR *)) {
  CTUI_WIDGET *widget = malloc(sizeof(*widget));
  *widget = ctui_widget_make(0, 0, 0, 0, data, render, NULL);
  return widget;
}

/* --- "text": word-wrapped UTF-8 text, also the error display --- */

typedef struct {
  const char *text;
  unsigned char fg, bg;
  int center;
} CTUI_WM_TEXT;

static void text_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_TEXT *text_data = self->widget_data;
  const char *cur = text_data->text;
  const char *line;
  size_t len;

  for (int row = 0; row < self->h && ctui_wm_wrap(&cur, self->w, &line, &len);
       row++) {
    char chunk[len + 1];
    memcpy(chunk, line, len);
    chunk[len] = '\0';
    int col = text_data->center ? (self->w - ctui_utf8_width(chunk)) / 2 : 0;

    ctui_widget_puts(self, comp, row, col, chunk, text_data->fg, text_data->bg);
  }
}

CTUI_WIDGET *ctui_wm_zone_make_text(const char *text, unsigned char fg,
                                    unsigned char bg, int center) {
  CTUI_WM_TEXT *text_data = malloc(sizeof(*text_data));
  *text_data =
      (CTUI_WM_TEXT){.text = text, .fg = fg, .bg = bg, .center = center};
  return ctui_wm_zone_new_widget(text_data, text_render);
}

/* --- widget popups: a click on a one-row widget shows it in full --- */

/* widgets that pop up their full form when clicked in one row */
static const char *const POPUP_WIDGETS[] = {"network", "battery", "bluetooth",
                                            "devices", "vpn"};

/* a left click on the widget while it's one row high: asks the
 * supervisor for its popup, with where the click was so it goes under
 * (or over) it */
static int handle_opener(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  if (self->h >= 2 || !ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  int index = -1;
  const char *name = "";

  for (int i = 0; i < ctui_wm_zone_here.opener_count; i++) {
    if (ctui_wm_zone_here.openers[i].widget == self) {
      index = ctui_wm_zone_here.openers[i].index;
      name = ctui_wm_zone_here.openers[i].name;
    }
  }

  /* no devices: its bar may be blank ("empty": ""), and there'd be
   * nothing to show */
  if (strcmp(name, "devices") == 0 &&
      ((const CTUI_WM_DEVVIEW *)self->widget_data)->count == 0) {
    return 0;
  }

  ctui_pointer_shape("pointer"); /* a click opens it */
  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 0;
  }

  struct winsize size = {0};
  ctui_wm_winsize(&size);
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "{\"cmd\":\"widget_popup\",\"zone\":");
  ctui_json_quote(&buf, ctui_wm_zone_here.where);
  ctui_buf_printf(&buf,
                  ",\"index\":%d,\"col\":%d,\"cols\":%d,\"rows\":%d,"
                  "\"xpixel\":%d,\"ypixel\":%d}",
                  index, self->x, size.ws_col, size.ws_row, size.ws_xpixel,
                  size.ws_ypixel);

  if (ctui_wm_hub_tell(ctui_wm_hub_socket(), buf.s) != 0) {
    ctui_log(E_WRN, "[CTUI_WM:ZONE] - widget popup: no supervisor\n");
  }

  free(buf.s);
  return 0;
}

static void opener_setup(CTUI_WIDGET *self) {
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand over it */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_opener);
}

static void add_opener(CTUI_WIDGET *widget, const char *name, int index) {
  for (size_t i = 0; i < sizeof POPUP_WIDGETS / sizeof *POPUP_WIDGETS; i++) {
    if (strcmp(name, POPUP_WIDGETS[i]) == 0 &&
        ctui_wm_zone_here.opener_count < CTUI_WM_ZONE_OPENERS) {
      ctui_wm_zone_here.openers[ctui_wm_zone_here.opener_count].widget = widget;
      ctui_wm_zone_here.openers[ctui_wm_zone_here.opener_count].name =
          POPUP_WIDGETS[i];
      ctui_wm_zone_here.openers[ctui_wm_zone_here.opener_count++].index = index;
      ctui_wm_after_init(widget, opener_setup);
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

static CTUI_WIDGET *build_plugin(const char *name, const CTUI_JSON *section,
                                 char *err, size_t cap) {
  static const CTUI_WM_CONFIG empty;
  if (!plugin_name(name)) {
    snprintf(err, cap, "unknown widget \"%s\"", name);
    return NULL;
  }

  char why[400];
  const CTUI_WM_CONFIG *config =
      ctui_wm_zone_here.cfg ? ctui_wm_zone_here.cfg : &empty;
  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load(name, config, why, sizeof why);

  if (!plugin || !plugin->widget) {
    snprintf(err, cap, "unknown widget \"%s\" (%s)", name,
             plugin ? "its plugin has no widget" : why);
    return NULL;
  }

  ctui_logf(E_INF, "[CTUI_WM:ZONE] - building \"%s\" (plugin) @ tick %d\n",
            name, ctui_tick_advance());
  CTUI_WIDGET *widget = plugin->widget(section, err, cap);

  if (widget && ctui_wm_color_bad()[0]) {
    snprintf(err, cap, "%s: unknown color \"%s\"", name, ctui_wm_color_bad());
    widget = NULL;
  }

  ctui_wm_color_bad_clear();
  return widget;
}

/* whether content uses a plugin widget anywhere: those may draw kitty
 * pixels, so the zone negotiates kitty graphics for them */
int ctui_wm_zone_uses_plugin(const CTUI_JSON *value) {
  if (!value) {
    return 0;
  }

  if (value->type == CTUI_JSON_OBJECT) {
    const char *name = ctui_json_str(ctui_json_get(value, "widget"), NULL);
    if (name && !builtin(name)) {
      return 1;
    }
  }

  if (value->type == CTUI_JSON_OBJECT || value->type == CTUI_JSON_ARRAY) {
    for (int i = 0; i < value->count; i++) {
      if (ctui_wm_zone_uses_plugin(&value->items[i])) {
        return 1;
      }
    }
  }

  return 0;
}

CTUI_WIDGET *ctui_wm_build(const CTUI_JSON *content, char *err,
                           size_t err_cap) {
  int index = ctui_wm_zone_here.build_count++;
  const char *name = ctui_json_str(ctui_json_get(content, "widget"), NULL);

  if (!name) {
    snprintf(err, err_cap, "content without a \"widget\" name");
    return NULL;
  }

  for (size_t i = 0; i < ctui_wm_zone_builder_count; i++) {
    if (strcmp(name, ctui_wm_zone_builders[i].name) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:ZONE] - building \"%s\" @ tick %d\n", name,
                ctui_tick_advance());
      CTUI_WIDGET *widget =
          ctui_wm_zone_builders[i].build(content, err, err_cap);

      if (widget && ctui_wm_color_bad()[0]) {
        snprintf(err, err_cap,
                 "%s: unknown color \"%s\" (default, black, red, green, "
                 "yellow, blue, magenta, cyan, white)",
                 name, ctui_wm_color_bad());
        widget = NULL; /* leaked: the zone only shows the error from here on */
      }

      ctui_wm_color_bad_clear();
      if (widget) {
        add_opener(widget, name, index);
      }

      return widget;
    }
  }

  return build_plugin(name, content, err, err_cap);
}

void ctui_wm_zone_begin(const CTUI_WM_CONFIG *config, const char *screen,
                        const char *zone) {
  ctui_wm_zone_here.cfg = config;
  ctui_wm_zone_here.screen = screen;
  ctui_wm_zone_here.zone = zone;
  snprintf(ctui_wm_zone_here.where, sizeof ctui_wm_zone_here.where, "%s/%s",
           screen, zone);
  ctui_wm_zone_here.build_count = ctui_wm_zone_here.opener_count = 0;
  ctui_wm_zone_set_look(config);
}

void ctui_wm_zone_set_look(const CTUI_WM_CONFIG *config) {
  /* the widgets draw their controls in it (widgets/drawn.h); a bad one
   * was the supervisor's error at load, text here */
  CTUI_LOOK look;
  char err[160];

  if (ctui_look_remote_peer()) {
    /* a terminal elsewhere draws them: its own */
    ctui_wm_lookicons_set(&ctui_look_remote_peer()->look);
    return;
  }

  ctui_wm_lookicons_set(
      config && ctui_look_parse(config->look, &look, err, sizeof err) == 1
          ? &look
          : NULL);
}
