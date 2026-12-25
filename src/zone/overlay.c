/* overlays: popups, the OSD, the tray menu, the launcher, the switcher,
 * the layout editor -- each a process of its own in an os-panel the
 * supervisor opened (zone/zone.h) */

#include "zone/zone_internal.h"

#include "look/icon.h"
#include "widgets/frame.h"
#include "widgets/launchview.h"
#include "widgets/layoutview.h"
#include "widgets/menuview.h"
#include "widgets/notelist.h"
#include "widgets/osdview.h"
#include "widgets/promptview.h"
#include "widgets/winlist.h"

#include "base/hubconn.h"
#include "base/kittyctl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a popup on ctui-host: its own settings (fitting itself) over the link,
 * a line each, as the host's "set" of its surface */
static int link_panel_set(const char *const *settings) {
  CTUI_LINK *link = ctui_wm_zone_here.link.link;
  CTUI_BUF buf = {0};

  for (int i = 0; settings && settings[i]; i++) {
    ctui_buf_printf(&buf, "%s\n", settings[i]);
  }

  int rc = link && buf.len ? ctui_link_app(link, buf.s, buf.len) : -1;
  free(buf.s);
  return rc;
}

/* kitty's images: in a kitty that has them, or on ctui-host */
static void overlay_icons(void) {
  ctui_icon_enable(ctui_wm_zone_here.link.link ||
                   (ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);
}

/* an overlay asks for kitty's graphics tier (its frame's stroke is a kitty
 * image), falling back to the best the terminal has; on ctui-host (a
 * link), the host's */
static int overlay_init(int verbosity) {
  if (ctui_wm_zone_here.link.fd >= 0) {
    if (ctui_wm_zone_link_open("overlay", "popup", verbosity) != 0) {
      return 1;
    }

    ctui_wm_zone_kitty_set(1);
    ctui_wm_panel_hook(link_panel_set);
    return 0;
  }

  CTUI_GFX_MODE mode = CTUI_GFX_KITTY;
  if (ctui_init(verbosity, &mode) != 0) {
    fprintf(stderr, "ctui-wm: failed to init terminal\n");
    return 1;
  }

  ctui_wm_zone_kitty_set(mode == CTUI_GFX_KITTY);
  return 0;
}

int ctui_wm_layout_editor_run(const CTUI_WM_CONFIG *config, const char *screen,
                              int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }

  ctui_logf(E_INF,
            "[CTUI_WM:ZONE] - starting the layout editor on %s @ tick "
            "%d\n",
            screen, ctui_tick_advance());
  /* its lines are kitty images, like the backdrop's */
  overlay_icons();
  ctui_wm_zone_begin(config, screen, "layout");

  return ctui_wm_zone_run_root(ctui_wm_layoutview_new(config, screen));
}

/* a framed overlay in a look, its width asked for in px: that width
 * fitted to its whole cells, so what kitty leaves past them (the dark
 * the window shows there, frame.h) is the 1 px it always adds, not up to
 * a cell more */
static void fit_cells(CTUI_WIDGET *self) {
  int w;
  int h;
  double scale;
  CTUI_WM_KITTY kitty = {0};

  ctui_wm_kitty_from_env(&kitty);
  if (ctui_wm_zone_window(&w, &h, &scale) != 0 || !w || self->w <= 0 ||
      !ctui_wm_panel_mine(&kitty)) {
    return;
  }

  char cols[32];
  snprintf(cols, sizeof cols, "columns=%d", self->w);
  const char *settings[] = {cols, NULL};

  ctui_wm_panel_set(&kitty, settings);
}

/* runs content framed (widgets/frame.h) unless "popups" says "border":
 * false; bg is the overlay's own "bg" in settings, under the padding */
static int run_overlay(const CTUI_WM_CONFIG *config, CTUI_WIDGET *content,
                       const CTUI_JSON *settings) {
  const CTUI_WM_POPUPS_CFG *popups_cfg = &config->popups;
  ctui_wm_zone_set_look(config);

  if (!popups_cfg->border) {
    return ctui_wm_zone_run_root(content);
  }

  unsigned char rgb[3];
  if (popups_cfg->has_rgb) {
    memcpy(rgb, popups_cfg->rgb, sizeof rgb);
  }

  else if (ctui_wm_kitty_color8(rgb) != 0) {
    rgb[0] = rgb[1] = rgb[2] = 0x55;
  }

  unsigned char bg =
      ctui_wm_color(ctui_json_get(settings, "bg"), CTUI_COLOR_DEFAULT);
  CTUI_WIDGET *frame =
      ctui_wm_frame_wrap(content, rgb, popups_cfg->rounded, bg);
  /* in a look: a window of its face with the raised edge */
  CTUI_WM_FRAME *inner_frame = frame->widget_data;

  inner_frame->drawn = ctui_wm_zone_look_colours(CTUI_LOOK_DARK) != NULL;
  if (inner_frame->drawn) {
    ctui_wm_after_init(frame, fit_cells);
  }

  return ctui_wm_zone_run_root(frame);
}

/* the widget popup's frame (one per process): a one-child split around
 * the widget, plus what makes it a popup -- Esc or losing the focus
 * closes it, and so does the supervisor (a second click on the widget) */
typedef struct {
  CTUI_SPLIT split; /* first: the frame widget's data */
  char key[200];    /* SCREEN/ZONE/N, as the supervisor knows it */
  CTUI_WM_HUBCONN conn;
} WPOPUP;

static void wpopup_close(WPOPUP *wpopup, const char *why) {
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - widget popup closing (%s) @ tick %d\n",
            why, ctui_tick_advance());
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "{\"cmd\":\"widget_popup\",\"action\":"
                        "\"closing\",\"key\":");
  ctui_json_quote(&buf, wpopup->key);
  ctui_buf_add(&buf, "}", 1);
  ctui_wm_hubconn_send(&wpopup->conn, buf.s);
  free(buf.s);
  ctui_app_quit();
}

static int wpopup_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;
  if (keypress->type == CTUI_KEY_ESC) {
    wpopup_close(self->widget_data, "esc");
    return 1;
  }

  return 0;
}

static int wpopup_focus(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_FOCUS_EVENT_DATA *data = event->event_data;
  if (!data->focused) {
    wpopup_close(self->widget_data, "focus lost");
  }

  return 0;
}

static int wpopup_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  (void)conn;
  if (!msg || ctui_json_get(msg, "widget_popup_close")) {
    ctui_app_quit(); /* closed by the supervisor, or it's gone */
  }

  return 0;
}

static void wpopup_setup(CTUI_WIDGET *self) {
  WPOPUP *wpopup = self->widget_data;
  wpopup->conn = (CTUI_WM_HUBCONN){
      .role = "widgetpopup", .widget = self, .on_message = wpopup_message};
  ctui_focus_enable();
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, wpopup_key);
  ctui_event_register("input", CTUI_FOCUS_EVENT, self, wpopup_focus);
  ctui_wm_hubconn_start(&wpopup->conn);

  if (!ctui_wm_hubconn_connected(&wpopup->conn)) {
    ctui_app_quit();
  }
}

int ctui_wm_widget_popup_run(const CTUI_WM_CONFIG *config, const char *screen,
                             const char *zone, int index, const char *named,
                             int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }

  ctui_logf(E_INF,
            "[CTUI_WM:ZONE] - starting the widget popup %s/%s/%d @ "
            "tick %d\n",
            screen, zone, index, ctui_tick_advance());
  overlay_icons();
  ctui_wm_zone_begin(config, screen, zone);
  const CTUI_WM_ZONE *z = ctui_wm_config_find(config, screen, zone);
  const CTUI_JSON *content = z && !z->backdrop && !named
                                 ? ctui_wm_content_nth(z->content, index)
                                 : NULL;
  char err[512]; /* shown while it runs, below */

  if (named) {
    size_t len = strcspn(named, "=");
    CTUI_BUF buf = {0};

    ctui_buf_printf(&buf, "{\"widget\":\"%.*s\",\"arg\":", (int)len, named);
    ctui_json_quote(&buf, named[len] ? named + len + 1 : "");
    ctui_buf_add(&buf, "}", 1);
    /* a named one's content, for the process */
    content = ctui_json_parse(buf.s, err, sizeof err);
    free(buf.s);
  }

  CTUI_WIDGET *child = NULL;
  if (!content) {
    snprintf(err, sizeof err, "ctui-wm: no widget %s/%s/%d in the config",
             screen, zone, index);
  }

  else {
    child = ctui_wm_build(content, err, sizeof err);
  }

  if (!child) {
    ctui_wm_widget_setups_drop();
    child = ctui_wm_zone_make_text(err, CTUI_COLOR_RED, CTUI_COLOR_DEFAULT, 0);
  }

  WPOPUP *wpopup = calloc(1, sizeof *wpopup);
  if (named) {
    snprintf(wpopup->key, sizeof wpopup->key, "%s/%s/%s", screen, zone, named);
  }

  else {
    snprintf(wpopup->key, sizeof wpopup->key, "%s/%s/%d", screen, zone, index);
  }

  CTUI_WIDGET **kids = calloc(1, sizeof(*kids));
  int *weights = calloc(1, sizeof(*weights));

  kids[0] = child;
  weights[0] = 100;
  wpopup->split = (CTUI_SPLIT){
      .mode = CTUI_SPLIT_V, .children = kids, .count = 1, .weights = weights};
  /* `wpopup` is its split (the first member): the widget's data */
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(wpopup, ctui_split_render);

  widget->layout = ctui_split_layout;
  ctui_wm_after_init(widget, wpopup_setup);
  return run_overlay(config, widget, content);
}

int ctui_wm_shot_popup_run(const CTUI_WM_CONFIG *config, const char *file,
                           int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }

  ctui_logf(E_INF,
            "[CTUI_WM:ZONE] - starting the shot popup on %s @ tick "
            "%d\n",
            file, ctui_tick_advance());
  ctui_wm_zone_begin(config, "shot", "popup");
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "{\"widget\":\"shot\",\"file\":");
  ctui_json_quote(&buf, file);
  ctui_buf_add(&buf, "}", 1);
  char err[512]; /* shown while it runs, below */
  CTUI_JSON *content = ctui_json_parse(buf.s, err, sizeof err);
  free(buf.s);
  CTUI_WIDGET *widget =
      content ? ctui_wm_build(content, err, sizeof err) : NULL;

  if (!widget) {
    ctui_wm_widget_setups_drop();
    widget = ctui_wm_zone_make_text(err, CTUI_COLOR_RED, CTUI_COLOR_DEFAULT, 0);
  }

  int rc = ctui_wm_zone_run_root(widget);
  ctui_json_free(content);
  return rc;
}

int ctui_wm_popup_run(const CTUI_WM_CONFIG *config, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }

  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the popup @ tick %d\n",
            ctui_tick_advance());
  overlay_icons();
  CTUI_WIDGET *widget =
      ctui_wm_zone_make_notelist(config->notifications.settings, 1);

  ((CTUI_WM_NOTELIST *)widget->widget_data)->frame_lines = config->popups.rows;
  return run_overlay(config, widget, config->notifications.settings);
}

int ctui_wm_osd_run(const CTUI_WM_CONFIG *config, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }

  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the OSD @ tick %d\n",
            ctui_tick_advance());
  overlay_icons();
  const CTUI_JSON *section = config->osd.settings;
  CTUI_WM_OSDVIEW *view = malloc(sizeof(*view));

  *view = ctui_wm_osdview_make();
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->bar_fg = ctui_wm_color(ctui_json_get(section, "bar_fg"), view->bar_fg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_osdview_render);

  ctui_wm_after_init(widget, ctui_wm_osdview_setup);
  return run_overlay(config, widget, section);
}

int ctui_wm_menu_run(const CTUI_WM_CONFIG *config, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }

  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the tray menu @ tick %d\n",
            ctui_tick_advance());
  overlay_icons();
  const CTUI_JSON *section = config->tray_menu;
  CTUI_WM_MENUVIEW *view = malloc(sizeof(*view));

  *view = ctui_wm_menuview_make();
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->sel_fg = ctui_wm_color(ctui_json_get(section, "sel_fg"), view->sel_fg);
  view->sel_bg = ctui_wm_color(ctui_json_get(section, "sel_bg"), view->sel_bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->frame_lines = config->popups.rows;
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_menuview_render);

  ctui_wm_after_init(widget, ctui_wm_menuview_setup);
  return run_overlay(config, widget, section);
}

int ctui_wm_clippopup_run(const CTUI_WM_CONFIG *config, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }

  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the clipboard popup @ tick %d\n",
            ctui_tick_advance());
  const CTUI_JSON *section = config->clipboard.settings;
  /* the popup's colors live under "popup", falling back to the top level */
  const CTUI_JSON *part = ctui_json_get(section, "popup");

  return run_overlay(config,
                     ctui_wm_zone_make_clipview(part ? part : section, 1),
                     part ? part : section);
}

int ctui_wm_launcher_popup_run(const CTUI_WM_CONFIG *config, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }

  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the launcher popup @ tick %d\n",
            ctui_tick_advance());
  overlay_icons();
  const CTUI_JSON *section = config->launcher.settings;
  /* the colors live under "popup", falling back to the top level */
  const CTUI_JSON *part = ctui_json_get(section, "popup");
  section = part ? part : section;
  CTUI_WM_LAUNCHVIEW *view = malloc(sizeof(*view));

  *view = ctui_wm_launchview_make();
  view->pinned = config->launcher.pinned;
  view->hints = ctui_json_bool(ctui_json_get(section, "hints"), view->hints);
  view->use_zsh = ctui_json_bool(
      ctui_json_get(config->launcher.settings, "zsh"), view->use_zsh);
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->sel_fg = ctui_wm_color(ctui_json_get(section, "sel_fg"), view->sel_fg);
  view->sel_bg = ctui_wm_color(ctui_json_get(section, "sel_bg"), view->sel_bg);
  view->prompt_fg =
      ctui_wm_color(ctui_json_get(section, "prompt_fg"), view->prompt_fg);
  CTUI_WIDGET *widget =
      ctui_wm_zone_new_widget(view, ctui_wm_launchview_render);
  ctui_wm_after_init(widget, ctui_wm_launchview_setup);
  int rc = run_overlay(config, widget, section);

  ctui_wm_launchview_free(view);
  return rc;
}

int ctui_wm_prompt_popup_run(const CTUI_WM_CONFIG *config, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }

  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the prompt popup @ tick %d\n",
            ctui_tick_advance());
  const CTUI_JSON *section = config->agents.settings;
  CTUI_WM_PROMPTVIEW *view = malloc(sizeof(*view));

  *view = ctui_wm_promptview_make();
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->title_fg =
      ctui_wm_color(ctui_json_get(section, "title_fg"), view->title_fg);
  view->error_fg =
      ctui_wm_color(ctui_json_get(section, "error_fg"), view->error_fg);
  view->sel_fg = ctui_wm_color(ctui_json_get(section, "sel_fg"), view->sel_fg);
  view->sel_bg = ctui_wm_color(ctui_json_get(section, "sel_bg"), view->sel_bg);
  view->max_lines = config->agents.max_lines;
  view->frame_lines = config->popups.rows;
  view->panel_lines = config->agents.lines + config->popups.rows;
  CTUI_WIDGET *widget =
      ctui_wm_zone_new_widget(view, ctui_wm_promptview_render);
  ctui_wm_after_init(widget, ctui_wm_promptview_setup);
  int rc = run_overlay(config, widget, section);

  ctui_wm_promptview_wipe(view);
  return rc;
}

/* the Alt+Tab switcher: a "windowlist" of the windows the WM cycles through,
 * most recent first, the selected one highlighted as the active one. It
 * never has the keyboard (the WM's bindings drive it); the supervisor
 * sends each change and closes it */
static int switcher_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  if (!msg || ctui_json_get(msg, "switcher_close")) {
    ctui_app_quit();
    return 0;
  }

  return ctui_wm_winlist_load(conn->widget->widget_data, msg);
}

static void switcher_setup(CTUI_WIDGET *self) {
  CTUI_WM_WINLIST *winlist = self->widget_data;
  winlist->conn = (CTUI_WM_HUBCONN){
      .role = "switcher", .widget = self, .on_message = switcher_message};
  ctui_wm_hubconn_start(&winlist->conn);

  if (!ctui_wm_hubconn_connected(&winlist->conn)) {
    ctui_app_quit();
  }
}

int ctui_wm_switcher_popup_run(const CTUI_WM_CONFIG *config, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }

  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the window switcher @ tick %d\n",
            ctui_tick_advance());
  overlay_icons();
  const CTUI_JSON *section = ctui_json_get(config->wm, "switcher");
  CTUI_WM_WINLIST *winlist = malloc(sizeof(*winlist));

  *winlist = ctui_wm_winlist_make(0);
  winlist->title = NULL;
  winlist->pinned = 0;
  winlist->follow = 1;
  winlist->kitties = 0; /* the terminal is an entry here, not its tabs below */
  winlist->fg = ctui_wm_color(ctui_json_get(section, "fg"), winlist->fg);
  winlist->bg = ctui_wm_color(ctui_json_get(section, "bg"), winlist->bg);
  winlist->active_fg =
      ctui_wm_color(ctui_json_get(section, "sel_fg"), winlist->active_fg);
  winlist->active_bg =
      ctui_wm_color(ctui_json_get(section, "sel_bg"), winlist->active_bg);
  winlist->dim_fg =
      ctui_wm_color(ctui_json_get(section, "dim_fg"), winlist->dim_fg);
  CTUI_WIDGET *widget =
      ctui_wm_zone_new_widget(winlist, ctui_wm_winlist_render);

  ctui_wm_after_init(widget, switcher_setup);
  return run_overlay(config, widget, section);
}
