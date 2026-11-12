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
  CTUI_BUF b = {0};
  for (int i = 0; settings && settings[i]; i++) {
    ctui_buf_printf(&b, "%s\n", settings[i]);
  }
  int rc = link && b.len ? ctui_link_app(link, b.s, b.len) : -1;
  free(b.s);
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

int ctui_wm_layout_editor_run(const CTUI_WM_CONFIG *cfg, const char *screen,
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
  ctui_wm_zone_begin(cfg, screen, "layout");
  return ctui_wm_zone_run_root(ctui_wm_layoutview_new(cfg, screen));
}

/* a framed overlay in a look, its width asked for in px: that width
 * fitted to its whole cells, so what kitty leaves past them (the dark
 * the window shows there, frame.h) is the 1 px it always adds, not up to
 * a cell more */
static void fit_cells(CTUI_WIDGET *self) {
  int w, h;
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
static int run_overlay(const CTUI_WM_CONFIG *cfg, CTUI_WIDGET *content,
                       const CTUI_JSON *settings) {
  const CTUI_WM_POPUPS_CFG *pc = &cfg->popups;
  ctui_wm_zone_set_look(cfg);
  if (!pc->border) {
    return ctui_wm_zone_run_root(content);
  }
  unsigned char rgb[3];
  if (pc->has_rgb) {
    memcpy(rgb, pc->rgb, sizeof rgb);
  } else if (ctui_wm_kitty_color8(rgb) != 0) {
    rgb[0] = rgb[1] = rgb[2] = 0x55;
  }
  unsigned char bg =
      ctui_wm_color(ctui_json_get(settings, "bg"), CTUI_COLOR_DEFAULT);
  CTUI_WIDGET *frame = ctui_wm_frame_wrap(content, rgb, pc->rounded, bg);
  /* in a look: a window of its face with the raised edge */
  CTUI_WM_FRAME *f = frame->widget_data;
  f->drawn = ctui_wm_zone_look_colours(CTUI_LOOK_DARK) != NULL;
  if (f->drawn) {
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

static void wpopup_close(WPOPUP *wp, const char *why) {
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - widget popup closing (%s) @ tick %d\n",
            why, ctui_tick_advance());
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"widget_popup\",\"action\":"
                      "\"closing\",\"key\":");
  ctui_json_quote(&b, wp->key);
  ctui_buf_add(&b, "}", 1);
  ctui_wm_hubconn_send(&wp->conn, b.s);
  free(b.s);
  ctui_app_quit();
}

static int wpopup_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (kp->type == CTUI_KEY_ESC) {
    wpopup_close(self->widget_data, "esc");
    return 1;
  }
  return 0;
}

static int wpopup_focus(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_FOCUS_EVENT_DATA *f = ev->event_data;
  if (!f->focused) {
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
  WPOPUP *wp = self->widget_data;
  wp->conn = (CTUI_WM_HUBCONN){
      .role = "widgetpopup", .widget = self, .on_message = wpopup_message};
  ctui_focus_enable();
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, wpopup_key);
  ctui_event_register("input", CTUI_FOCUS_EVENT, self, wpopup_focus);
  ctui_wm_hubconn_start(&wp->conn);
  if (!ctui_wm_hubconn_connected(&wp->conn)) {
    ctui_app_quit();
  }
}

int ctui_wm_widget_popup_run(const CTUI_WM_CONFIG *cfg, const char *screen,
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
  ctui_wm_zone_begin(cfg, screen, zone);
  const CTUI_WM_ZONE *z = ctui_wm_config_find(cfg, screen, zone);
  const CTUI_JSON *content = z && !z->backdrop && !named
                                 ? ctui_wm_content_nth(z->content, index)
                                 : NULL;
  char err[512]; /* shown while it runs, below */
  if (named) {
    size_t n = strcspn(named, "=");
    CTUI_BUF b = {0};
    ctui_buf_printf(&b, "{\"widget\":\"%.*s\",\"arg\":", (int)n, named);
    ctui_json_quote(&b, named[n] ? named + n + 1 : "");
    ctui_buf_add(&b, "}", 1);
    /* a named one's content, for the process */
    content = ctui_json_parse(b.s, err, sizeof err);
    free(b.s);
  }
  CTUI_WIDGET *child = NULL;
  if (!content) {
    snprintf(err, sizeof err, "ctui-wm: no widget %s/%s/%d in the config",
             screen, zone, index);
  } else {
    child = ctui_wm_build(content, err, sizeof err);
  }
  if (!child) {
    ctui_wm_widget_setups_drop();
    child = ctui_wm_zone_make_text(err, CTUI_COLOR_RED, CTUI_COLOR_DEFAULT, 0);
  }
  WPOPUP *wp = calloc(1, sizeof *wp);
  if (named) {
    snprintf(wp->key, sizeof wp->key, "%s/%s/%s", screen, zone, named);
  } else {
    snprintf(wp->key, sizeof wp->key, "%s/%s/%d", screen, zone, index);
  }
  CTUI_WIDGET **kids = calloc(1, sizeof(*kids));
  int *weights = calloc(1, sizeof(*weights));
  kids[0] = child;
  weights[0] = 100;
  wp->split = (CTUI_SPLIT){
      .mode = CTUI_SPLIT_V, .children = kids, .count = 1, .weights = weights};
  /* wp is its split (the first member): the widget's data */
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(wp, ctui_split_render);
  w->layout = ctui_split_layout;
  ctui_wm_after_init(w, wpopup_setup);
  return run_overlay(cfg, w, content);
}

int ctui_wm_shot_popup_run(const CTUI_WM_CONFIG *cfg, const char *file,
                           int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF,
            "[CTUI_WM:ZONE] - starting the shot popup on %s @ tick "
            "%d\n",
            file, ctui_tick_advance());
  ctui_wm_zone_begin(cfg, "shot", "popup");
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"widget\":\"shot\",\"file\":");
  ctui_json_quote(&b, file);
  ctui_buf_add(&b, "}", 1);
  char err[512]; /* shown while it runs, below */
  CTUI_JSON *content = ctui_json_parse(b.s, err, sizeof err);
  free(b.s);
  CTUI_WIDGET *w = content ? ctui_wm_build(content, err, sizeof err) : NULL;
  if (!w) {
    ctui_wm_widget_setups_drop();
    w = ctui_wm_zone_make_text(err, CTUI_COLOR_RED, CTUI_COLOR_DEFAULT, 0);
  }
  int rc = ctui_wm_zone_run_root(w);
  ctui_json_free(content);
  return rc;
}

int ctui_wm_popup_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the popup @ tick %d\n",
            ctui_tick_advance());
  overlay_icons();
  CTUI_WIDGET *w = ctui_wm_zone_make_notelist(cfg->notifications.settings, 1);
  ((CTUI_WM_NOTELIST *)w->widget_data)->frame_lines = cfg->popups.rows;
  return run_overlay(cfg, w, cfg->notifications.settings);
}

int ctui_wm_osd_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the OSD @ tick %d\n",
            ctui_tick_advance());
  overlay_icons();
  const CTUI_JSON *s = cfg->osd.settings;
  CTUI_WM_OSDVIEW *ov = malloc(sizeof(*ov));
  *ov = ctui_wm_osdview_make();
  ov->fg = ctui_wm_color(ctui_json_get(s, "fg"), ov->fg);
  ov->bg = ctui_wm_color(ctui_json_get(s, "bg"), ov->bg);
  ov->bar_fg = ctui_wm_color(ctui_json_get(s, "bar_fg"), ov->bar_fg);
  ov->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), ov->dim_fg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(ov, ctui_wm_osdview_render);
  ctui_wm_after_init(w, ctui_wm_osdview_setup);
  return run_overlay(cfg, w, s);
}

int ctui_wm_menu_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the tray menu @ tick %d\n",
            ctui_tick_advance());
  overlay_icons();
  const CTUI_JSON *s = cfg->tray_menu;
  CTUI_WM_MENUVIEW *mv = malloc(sizeof(*mv));
  *mv = ctui_wm_menuview_make();
  mv->fg = ctui_wm_color(ctui_json_get(s, "fg"), mv->fg);
  mv->bg = ctui_wm_color(ctui_json_get(s, "bg"), mv->bg);
  mv->sel_fg = ctui_wm_color(ctui_json_get(s, "sel_fg"), mv->sel_fg);
  mv->sel_bg = ctui_wm_color(ctui_json_get(s, "sel_bg"), mv->sel_bg);
  mv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), mv->dim_fg);
  mv->frame_lines = cfg->popups.rows;
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(mv, ctui_wm_menuview_render);
  ctui_wm_after_init(w, ctui_wm_menuview_setup);
  return run_overlay(cfg, w, s);
}

int ctui_wm_clippopup_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the clipboard popup @ tick %d\n",
            ctui_tick_advance());
  const CTUI_JSON *s = cfg->clipboard.settings;
  /* the popup's colors live under "popup", falling back to the top level */
  const CTUI_JSON *p = ctui_json_get(s, "popup");
  return run_overlay(cfg, ctui_wm_zone_make_clipview(p ? p : s, 1), p ? p : s);
}

int ctui_wm_launcher_popup_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the launcher popup @ tick %d\n",
            ctui_tick_advance());
  overlay_icons();
  const CTUI_JSON *s = cfg->launcher.settings;
  /* the colors live under "popup", falling back to the top level */
  const CTUI_JSON *p = ctui_json_get(s, "popup");
  s = p ? p : s;
  CTUI_WM_LAUNCHVIEW *lv = malloc(sizeof(*lv));
  *lv = ctui_wm_launchview_make();
  lv->pinned = cfg->launcher.pinned;
  lv->hints = ctui_json_bool(ctui_json_get(s, "hints"), lv->hints);
  lv->use_zsh =
      ctui_json_bool(ctui_json_get(cfg->launcher.settings, "zsh"), lv->use_zsh);
  lv->fg = ctui_wm_color(ctui_json_get(s, "fg"), lv->fg);
  lv->bg = ctui_wm_color(ctui_json_get(s, "bg"), lv->bg);
  lv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), lv->dim_fg);
  lv->sel_fg = ctui_wm_color(ctui_json_get(s, "sel_fg"), lv->sel_fg);
  lv->sel_bg = ctui_wm_color(ctui_json_get(s, "sel_bg"), lv->sel_bg);
  lv->prompt_fg = ctui_wm_color(ctui_json_get(s, "prompt_fg"), lv->prompt_fg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(lv, ctui_wm_launchview_render);
  ctui_wm_after_init(w, ctui_wm_launchview_setup);
  int rc = run_overlay(cfg, w, s);
  ctui_wm_launchview_free(lv);
  return rc;
}

int ctui_wm_prompt_popup_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the prompt popup @ tick %d\n",
            ctui_tick_advance());
  const CTUI_JSON *s = cfg->agents.settings;
  CTUI_WM_PROMPTVIEW *pv = malloc(sizeof(*pv));
  *pv = ctui_wm_promptview_make();
  pv->fg = ctui_wm_color(ctui_json_get(s, "fg"), pv->fg);
  pv->bg = ctui_wm_color(ctui_json_get(s, "bg"), pv->bg);
  pv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), pv->dim_fg);
  pv->title_fg = ctui_wm_color(ctui_json_get(s, "title_fg"), pv->title_fg);
  pv->error_fg = ctui_wm_color(ctui_json_get(s, "error_fg"), pv->error_fg);
  pv->sel_fg = ctui_wm_color(ctui_json_get(s, "sel_fg"), pv->sel_fg);
  pv->sel_bg = ctui_wm_color(ctui_json_get(s, "sel_bg"), pv->sel_bg);
  pv->max_lines = cfg->agents.max_lines;
  pv->frame_lines = cfg->popups.rows;
  pv->panel_lines = cfg->agents.lines + cfg->popups.rows;
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(pv, ctui_wm_promptview_render);
  ctui_wm_after_init(w, ctui_wm_promptview_setup);
  int rc = run_overlay(cfg, w, s);
  ctui_wm_promptview_wipe(pv);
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
  CTUI_WM_WINLIST *wl = self->widget_data;
  wl->conn = (CTUI_WM_HUBCONN){
      .role = "switcher", .widget = self, .on_message = switcher_message};
  ctui_wm_hubconn_start(&wl->conn);
  if (!ctui_wm_hubconn_connected(&wl->conn)) {
    ctui_app_quit();
  }
}

int ctui_wm_switcher_popup_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the window switcher @ tick %d\n",
            ctui_tick_advance());
  overlay_icons();
  const CTUI_JSON *s = ctui_json_get(cfg->wm, "switcher");
  CTUI_WM_WINLIST *wl = malloc(sizeof(*wl));
  *wl = ctui_wm_winlist_make(0);
  wl->title = NULL;
  wl->pinned = 0;
  wl->follow = 1;
  wl->kitties = 0; /* the terminal is an entry here, not its tabs below */
  wl->fg = ctui_wm_color(ctui_json_get(s, "fg"), wl->fg);
  wl->bg = ctui_wm_color(ctui_json_get(s, "bg"), wl->bg);
  wl->active_fg = ctui_wm_color(ctui_json_get(s, "sel_fg"), wl->active_fg);
  wl->active_bg = ctui_wm_color(ctui_json_get(s, "sel_bg"), wl->active_bg);
  wl->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), wl->dim_fg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(wl, ctui_wm_winlist_render);
  ctui_wm_after_init(w, switcher_setup);
  return run_overlay(cfg, w, s);
}
