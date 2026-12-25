/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

/* the built-in widgets' builders: one content object's settings -> its
 * widget (the table at the end is what ctui_wm_build() looks names up
 * in), and a screen's backdrop */

#include "zone/zone_internal.h"

#include "look/icon.h"
#include "widgets/art.h"
#include "widgets/backdrop.h"
#include "widgets/batview.h"
#include "widgets/btview.h"
#include "widgets/clipview.h"
#include "widgets/clock.h"
#include "widgets/devview.h"
#include "widgets/label.h"
#include "widgets/mediaview.h"
#include "widgets/netview.h"
#include "widgets/notelist.h"
#include "widgets/startview.h"
#include "widgets/sysview.h"
#include "widgets/tabstrip.h"
#include "widgets/traybar.h"
#include "widgets/volview.h"
#include "widgets/vpnview.h"
#include "widgets/weather.h"
#include "widgets/well.h"
#include "widgets/winlist.h"

#include "base/hubconn.h"
#include "base/kittyconf.h"
#include "base/kittyctl.h"
#include "compositor/outputs.h"
#include "layout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CTUI_WIDGET *build_text(const CTUI_JSON *section, char *err,
                               size_t cap) {
  const char *text = ctui_json_str(ctui_json_get(section, "text"), NULL);
  if (!text) {
    snprintf(err, cap, "text: missing \"text\"");
    return NULL;
  }

  return ctui_wm_zone_make_text(
      text, ctui_wm_color(ctui_json_get(section, "fg"), CTUI_COLOR_DEFAULT),
      ctui_wm_color(ctui_json_get(section, "bg"), CTUI_COLOR_DEFAULT),
      strcmp(ctui_json_str(ctui_json_get(section, "align"), "left"),
             "center") == 0);
}

/* --- "label": one centered line (ctui's CTUI_LABEL) --- */

static CTUI_WIDGET *build_label(const CTUI_JSON *section, char *err,
                                size_t cap) {
  const char *text = ctui_json_str(ctui_json_get(section, "text"), NULL);
  if (!text) {
    snprintf(err, cap, "label: missing \"text\"");
    return NULL;
  }

  CTUI_LABEL *label = malloc(sizeof(*label));
  *label = (CTUI_LABEL){
      .text = (char *)text,
      .fg = ctui_wm_color(ctui_json_get(section, "fg"), CTUI_COLOR_DEFAULT),
      .bg = ctui_wm_color(ctui_json_get(section, "bg"), CTUI_COLOR_DEFAULT)};
  return ctui_wm_zone_new_widget(label, ctui_label_render);
}

/* --- "clock": ctui's CTUI_CLOCK, self-scheduling off a 1s timer --- */

static void clock_setup(CTUI_WIDGET *widget) {
  ctui_clock_handle_tick(widget, NULL); /* apply the configured format now */
  ctui_timer_register(1000, widget, ctui_clock_handle_tick);
}

/* ctui's clock (first, so the widget's data is one to it too) and, in a
 * look, the sunken well it sits in (95's tray clock; "well": false: bare) */
typedef struct {
  CTUI_CLOCK clock;
  int well;
  CTUI_DRAWN_UNDER under;
} WM_CLOCK;

static void clock_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WM_CLOCK *wm_clock = self->widget_data;
  ctui_drawn_under_begin(&wm_clock->under);
  CTUI_LOOK_CONTROL well = {.kind = CTUI_LOOK_CTL_PANEL};

  if (wm_clock->well && self->w > 0 && self->h > 0) {
    /* round the text as ctui's clock centres it, a column each side */
    int width = ctui_utf8_width(wm_clock->clock.text);
    width = width < self->w ? width : self->w;
    int col = (self->w - width) / 2 - 1;
    col = col < 0 ? 0 : col;
    int cols = width + 2 < self->w - col ? width + 2 : self->w - col;

    ctui_drawn_under(&wm_clock->under, self, (self->h - 1) / 2, col, &well,
                     cols);
  }

  ctui_drawn_under_end(&wm_clock->under);
  ctui_clock_render(self, comp);
}

static CTUI_WIDGET *build_clock(const CTUI_JSON *section, char *err,
                                size_t cap) {
  (void)err;
  (void)cap;
  WM_CLOCK *wm_clock = calloc(1, sizeof(*wm_clock));

  wm_clock->clock = ctui_clock_make(
      ctui_wm_color(ctui_json_get(section, "fg"), CTUI_COLOR_DEFAULT),
      ctui_wm_color(ctui_json_get(section, "bg"), CTUI_COLOR_DEFAULT));
  wm_clock->clock.format =
      ctui_json_str(ctui_json_get(section, "format"), NULL);
  wm_clock->well = ctui_json_bool(ctui_json_get(section, "well"), 1);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(wm_clock, clock_render);

  ctui_wm_after_init(widget, clock_setup);
  return widget;
}

/* --- "column"/"row": CTUI_SPLIT over "children", sized per child --- */

/* the blank cells "gap" puts between a split's children */
static void spacer_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)self;
  (void)comp;
}

/* a child's "size": "40%" is a proportional share (weight 4000), a plain
 * number or "3px" pins it to that many cells (rows for a column, columns
 * for a row), absent shares whatever's left evenly with the other
 * absent ones. "gap": N blank cells between neighbours, as fixed-size
 * spacers. "wells": each child in a sunken well (widgets/well.h) */
static CTUI_WIDGET *build_split(const CTUI_JSON *section, CTUI_SPLIT_MODE mode,
                                char *err, size_t cap) {
  const CTUI_JSON *children = ctui_json_get(section, "children");
  if (!children || children->type != CTUI_JSON_ARRAY || children->count == 0) {
    snprintf(err, cap, "%s: needs a non-empty \"children\" array",
             mode == CTUI_SPLIT_V ? "column" : "row");
    return NULL;
  }

  int number = children->count;
  CTUI_WIDGET **kids = calloc((size_t)number, sizeof(*kids));
  int *weights = calloc((size_t)number, sizeof(*weights));

  int pct_total = 0;
  int unsized = 0;
  int wells = ctui_json_bool(ctui_json_get(section, "wells"), 0);
  int was = ctui_wm_zone_here.in_well;

  for (int i = 0; i < number; i++) {
    const CTUI_JSON *size = ctui_json_get(&children->items[i], "size");
    CTUI_WM_LEN len;

    if (!size) {
      unsized++;
      weights[i] = 0;
    }

    else if (ctui_wm_len_parse(size, &len) == 0) {
      weights[i] = len.percent ? (int)(len.value * 100) : -(int)len.value;
      if (len.percent) {
        pct_total += weights[i];
      }
    }

    else {
      snprintf(err, cap, "child %d: bad \"size\" (use 3 or \"40%%\")", i);
      free(kids);
      free(weights);

      return NULL;
    }

    ctui_wm_zone_here.in_well = wells;
    kids[i] = ctui_wm_build(&children->items[i], err, cap);
    ctui_wm_zone_here.in_well = was;

    if (!kids[i]) {
      free(kids);
      free(weights);
      return NULL;
    }

    if (wells) {
      kids[i] = ctui_wm_well_wrap(kids[i]);
    }
  }

  int share = pct_total ? (10000 - pct_total) / (unsized ? unsized : 1) : 100;
  for (int i = 0; i < number; i++) {
    if (!ctui_json_get(&children->items[i], "size")) {
      weights[i] = share > 0 ? share : 1;
    }
  }

  int gap = ctui_json_int(ctui_json_get(section, "gap"), 0);
  if (gap < 0) {
    snprintf(err, cap, "%s: \"gap\" can't be negative",
             mode == CTUI_SPLIT_V ? "column" : "row");
    free(kids);
    free(weights);

    return NULL;
  }

  if (gap > 0 && number > 1) {
    int total = 2 * number - 1;
    CTUI_WIDGET **all = calloc((size_t)total, sizeof(*all));
    int *all_w = calloc((size_t)total, sizeof(*all_w));

    for (int i = 0; i < number; i++) {
      all[2 * i] = kids[i];
      all_w[2 * i] = weights[i];

      if (i + 1 < number) {
        all[2 * i + 1] = ctui_wm_zone_new_widget(NULL, spacer_render);
        all_w[2 * i + 1] = -gap;
      }
    }

    free(kids);
    free(weights);
    kids = all;
    weights = all_w;
    number = total;
  }

  CTUI_SPLIT *split = malloc(sizeof(*split));
  *split = (CTUI_SPLIT){
      .mode = mode, .children = kids, .count = number, .weights = weights};
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(split, ctui_split_render);

  widget->layout = ctui_split_layout;
  return widget;
}

static CTUI_WIDGET *build_column(const CTUI_JSON *section, char *err,
                                 size_t cap) {
  return build_split(section, CTUI_SPLIT_V, err, cap);
}

static CTUI_WIDGET *build_row(const CTUI_JSON *section, char *err, size_t cap) {
  return build_split(section, CTUI_SPLIT_H, err, cap);
}

/* --- "terminal": the kitty-window multiplexer's tab strip (mux.h) --- */

static CTUI_WIDGET *build_terminal(const CTUI_JSON *section, char *err,
                                   size_t cap) {
  CTUI_WM_TABSTRIP *strip = malloc(sizeof(*strip));
  *strip = ctui_wm_tabstrip_make();
  strip->rows = ctui_json_int(ctui_json_get(section, "rows"), strip->rows);

  if (strip->rows < 1) {
    snprintf(err, cap, "terminal: \"rows\" must be at least 1");
    free(strip);
    return NULL;
  }

  strip->shell = ctui_json_str(ctui_json_get(section, "shell"), NULL);
  strip->socket = strdup(
      ctui_wm_zone_socket(ctui_wm_zone_here.screen, ctui_wm_zone_here.zone));
  char zone[160];

  snprintf(zone, sizeof zone, "%s/%s", ctui_wm_zone_here.screen,
           ctui_wm_zone_here.zone);
  strip->zone = strdup(zone);
  strip->fg = ctui_wm_color(ctui_json_get(section, "fg"), strip->fg);
  strip->bg = ctui_wm_color(ctui_json_get(section, "bg"), strip->bg);
  strip->active_fg =
      ctui_wm_color(ctui_json_get(section, "active_fg"), strip->active_fg);
  strip->active_bg =
      ctui_wm_color(ctui_json_get(section, "active_bg"), strip->active_bg);
  strip->idle_fg =
      ctui_wm_color(ctui_json_get(section, "idle_fg"), strip->idle_fg);
  strip->idle_bg =
      ctui_wm_color(ctui_json_get(section, "idle_bg"), strip->idle_bg);
  /* in a look: the strip's window (only it: the terminal's are their
   * own) on the face, the tabs drawn on it */
  strip->drawn = ctui_wm_zone_look_colours(CTUI_LOOK_FACE) != NULL;
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(strip, ctui_wm_tabstrip_render);

  ctui_wm_after_init(widget, ctui_wm_tabstrip_setup);
  return widget;
}

/* --- "notifications": the notification history (widgets/notelist.h) --- */

CTUI_WIDGET *ctui_wm_zone_make_notelist(const CTUI_JSON *section, int popup) {
  CTUI_WM_NOTELIST *nl = malloc(sizeof(*nl));
  *nl = ctui_wm_notelist_make(popup);
  nl->body_lines =
      ctui_json_int(ctui_json_get(section, "body_lines"), nl->body_lines);
  nl->max_lines =
      ctui_json_int(ctui_json_get(section, "max_lines"), nl->max_lines);

  if (nl->body_lines < 0) {
    nl->body_lines = 0;
  }

  if (nl->max_lines < 1) {
    nl->max_lines = 1;
  }

  nl->fg = ctui_wm_color(ctui_json_get(section, "fg"), nl->fg);
  nl->meta_fg = ctui_wm_color(ctui_json_get(section, "meta_fg"), nl->meta_fg);
  nl->button_fg =
      ctui_wm_color(ctui_json_get(section, "button_fg"), nl->button_fg);
  nl->button_bg =
      ctui_wm_color(ctui_json_get(section, "button_bg"), nl->button_bg);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(nl, ctui_wm_notelist_render);

  ctui_wm_after_init(widget, ctui_wm_notelist_setup);
  return widget;
}

static CTUI_WIDGET *build_notifications(const CTUI_JSON *section, char *err,
                                        size_t cap) {
  (void)err;
  (void)cap;
  return ctui_wm_zone_make_notelist(section, 0);
}

/* --- "tray": the system tray (widgets/traybar.h) --- */

static CTUI_WIDGET *build_tray(const CTUI_JSON *section, char *err,
                               size_t cap) {
  CTUI_WM_TRAYBAR *traybar = malloc(sizeof(*traybar));
  *traybar = ctui_wm_traybar_make();
  traybar->max_width =
      ctui_json_int(ctui_json_get(section, "max_width"), traybar->max_width);

  if (traybar->max_width < 1) {
    snprintf(err, cap, "tray: \"max_width\" must be at least 1");
    free(traybar);
    return NULL;
  }

  traybar->show_passive = ctui_json_bool(ctui_json_get(section, "passive"), 0);
  traybar->icons =
      ctui_json_bool(ctui_json_get(section, "icons"), traybar->icons);
  traybar->well = ctui_json_bool(ctui_json_get(section, "well"), traybar->well);
  traybar->labels = ctui_json_get(section, "labels");

  if (traybar->labels && traybar->labels->type != CTUI_JSON_OBJECT) {
    snprintf(err, cap, "tray: \"labels\" must be {\"<item id>\": \"text\"}");
    free(traybar);
    return NULL;
  }

  traybar->align_right =
      strcmp(ctui_json_str(ctui_json_get(section, "align"), "left"), "right") ==
      0;
  traybar->fg = ctui_wm_color(ctui_json_get(section, "fg"), traybar->fg);
  traybar->bg = ctui_wm_color(ctui_json_get(section, "bg"), traybar->bg);
  traybar->attention_fg = ctui_wm_color(ctui_json_get(section, "attention_fg"),
                                        traybar->attention_fg);
  traybar->zone = ctui_wm_zone_here.where;
  CTUI_WIDGET *widget =
      ctui_wm_zone_new_widget(traybar, ctui_wm_traybar_render);

  ctui_wm_after_init(widget, ctui_wm_traybar_setup);
  return widget;
}

/* --- "windowlist": KWin's taskbar windows (widgets/winlist.h) --- */

static CTUI_WIDGET *make_winlist(const CTUI_JSON *section, int row_mode,
                                 char *err, size_t cap) {
  const char *name = row_mode ? "tasks" : "windowlist";
  CTUI_WM_WINLIST *winlist = malloc(sizeof(*winlist));
  *winlist = ctui_wm_winlist_make(row_mode);
  const char *screen = ctui_json_str(ctui_json_get(section, "screen"), "all");
  winlist->screen = strcmp(screen, "all") == 0    ? NULL
                    : strcmp(screen, "this") == 0 ? ctui_wm_zone_here.screen
                                                  : screen;
  const char *desktop =
      ctui_json_str(ctui_json_get(section, "desktop"), "current");

  if (strcmp(desktop, "current") != 0 && strcmp(desktop, "all") != 0) {
    snprintf(err, cap, "%s: \"desktop\" is \"current\" or \"all\"", name);
    free(winlist);
    return NULL;
  }

  const char *label = ctui_json_str(ctui_json_get(section, "label"), "caption");
  if (strcmp(label, "caption") != 0 && strcmp(label, "class") != 0 &&
      strcmp(label, "icon") != 0) {
    snprintf(err, cap, "%s: \"label\" is \"caption\", \"class\" or \"icon\"",
             name);
    free(winlist);
    return NULL;
  }

  winlist->use_class = strcmp(label, "class") == 0;
  winlist->icon_only = strcmp(label, "icon") == 0;
  winlist->icons =
      ctui_json_bool(ctui_json_get(section, "icons"), winlist->icons);
  winlist->pinned = row_mode && ctui_json_bool(ctui_json_get(section, "pinned"),
                                               winlist->pinned);
  winlist->buttons =
      ctui_json_bool(ctui_json_get(section, "buttons"), winlist->buttons);
  winlist->list_box = !ctui_wm_zone_here.in_well;
  const CTUI_JSON *max_width = ctui_json_get(section, "max_width");

  winlist->max_width = ctui_json_int(max_width, winlist->max_width);
  if (max_width && winlist->max_width < 1) {
    snprintf(err, cap, "%s: \"max_width\" must be at least 1", name);
    free(winlist);
    return NULL;
  }

  winlist->all_desktops = strcmp(desktop, "all") == 0;
  winlist->title =
      ctui_json_str(ctui_json_get(section, "title"), winlist->title);
  winlist->fg = ctui_wm_color(ctui_json_get(section, "fg"), winlist->fg);
  winlist->bg = ctui_wm_color(ctui_json_get(section, "bg"), winlist->bg);
  winlist->active_fg =
      ctui_wm_color(ctui_json_get(section, "active_fg"), winlist->active_fg);
  winlist->active_bg =
      ctui_wm_color(ctui_json_get(section, "active_bg"), winlist->active_bg);
  winlist->dim_fg =
      ctui_wm_color(ctui_json_get(section, "dim_fg"), winlist->dim_fg);
  winlist->title_fg =
      ctui_wm_color(ctui_json_get(section, "title_fg"), winlist->title_fg);
  winlist->idle_fg =
      ctui_wm_color(ctui_json_get(section, "idle_fg"), winlist->idle_fg);
  winlist->idle_bg =
      ctui_wm_color(ctui_json_get(section, "idle_bg"), winlist->idle_bg);
  winlist->kitties =
      !row_mode && ctui_json_bool(ctui_json_get(section, "kitties"), 1);
  winlist->zone = ctui_wm_zone_here.where;
  CTUI_WIDGET *widget =
      ctui_wm_zone_new_widget(winlist, ctui_wm_winlist_render);

  ctui_wm_after_init(widget, ctui_wm_winlist_setup);
  return widget;
}

static CTUI_WIDGET *build_windowlist(const CTUI_JSON *section, char *err,
                                     size_t cap) {
  return make_winlist(section, 0, err, cap);
}

/* --- "media": MPRIS players (widgets/mediaview.h) --- */

static CTUI_WIDGET *build_media(const CTUI_JSON *section, char *err,
                                size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_MEDIAVIEW *view = malloc(sizeof(*view));

  *view = ctui_wm_mediaview_make();
  view->empty = ctui_json_str(ctui_json_get(section, "empty"), view->empty);
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->bar_fg = ctui_wm_color(ctui_json_get(section, "bar_fg"), view->bar_fg);
  view->button_fg =
      ctui_wm_color(ctui_json_get(section, "button_fg"), view->button_fg);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_mediaview_render);

  ctui_wm_after_init(widget, ctui_wm_mediaview_setup);
  return widget;
}

/* --- "clipboard": the clipboard history (widgets/clipview.h) --- */

CTUI_WIDGET *ctui_wm_zone_make_clipview(const CTUI_JSON *section, int popup) {
  CTUI_WM_CLIPVIEW *view = malloc(sizeof(*view));
  *view = ctui_wm_clipview_make();
  view->popup = popup;
  view->title = ctui_json_str(ctui_json_get(section, "title"), view->title);
  view->empty = ctui_json_str(ctui_json_get(section, "empty"), view->empty);
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->cur_fg = ctui_wm_color(ctui_json_get(section, "cur_fg"), view->cur_fg);
  view->sel_fg = ctui_wm_color(ctui_json_get(section, "sel_fg"), view->sel_fg);
  view->sel_bg = ctui_wm_color(ctui_json_get(section, "sel_bg"), view->sel_bg);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_clipview_render);

  ctui_wm_after_init(widget, ctui_wm_clipview_setup);
  return widget;
}

static CTUI_WIDGET *build_clipboard(const CTUI_JSON *section, char *err,
                                    size_t cap) {
  (void)err;
  (void)cap;
  return ctui_wm_zone_make_clipview(section, 0);
}

/* --- "volume": audio devices and streams (widgets/volview.h) --- */

static CTUI_WIDGET *build_volume(const CTUI_JSON *section, char *err,
                                 size_t cap) {
  CTUI_WM_VOLVIEW *view = malloc(sizeof(*view));
  *view = ctui_wm_volview_make();
  const CTUI_JSON *show = ctui_json_get(section, "show");

  if (show) {
    int ok = show->type == CTUI_JSON_ARRAY &&
             show->count <= CTUI_WM_VOLVIEW_MAX_SHOW;
    view->show_count = 0;

    for (int i = 0; ok && i < show->count; i++) {
      const char *what = ctui_json_str(&show->items[i], "");
      ok = strcmp(what, "output") == 0 || strcmp(what, "input") == 0 ||
           strcmp(what, "streams") == 0;
      view->show[view->show_count++] = what;
    }

    if (!ok) {
      snprintf(err, cap,
               "volume: \"show\" must list \"output\", "
               "\"input\" and/or \"streams\"");
      free(view);
      return NULL;
    }
  }

  view->step = ctui_json_int(ctui_json_get(section, "step"), view->step);
  view->max = ctui_json_int(ctui_json_get(section, "max"), view->max);

  if (view->step < 1 || view->max < 1) {
    snprintf(err, cap, "volume: \"step\" and \"max\" must be at least 1");
    free(view);
    return NULL;
  }

  view->empty = ctui_json_str(ctui_json_get(section, "empty"), view->empty);
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->bar_fg = ctui_wm_color(ctui_json_get(section, "bar_fg"), view->bar_fg);
  view->mute_fg =
      ctui_wm_color(ctui_json_get(section, "mute_fg"), view->mute_fg);
  view->zone = ctui_wm_zone_here.where;
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_volview_render);

  ctui_wm_after_init(widget, ctui_wm_volview_setup);
  return widget;
}

/* --- "network": NetworkManager (widgets/netview.h) --- */

static CTUI_WIDGET *build_network(const CTUI_JSON *section, char *err,
                                  size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_NETVIEW *view = malloc(sizeof(*view));

  *view = ctui_wm_netview_make();
  view->empty = ctui_json_str(ctui_json_get(section, "empty"), view->empty);
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->good_fg =
      ctui_wm_color(ctui_json_get(section, "good_fg"), view->good_fg);
  view->warn_fg =
      ctui_wm_color(ctui_json_get(section, "warn_fg"), view->warn_fg);
  view->bad_fg = ctui_wm_color(ctui_json_get(section, "bad_fg"), view->bad_fg);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_netview_render);

  ctui_wm_after_init(widget, ctui_wm_netview_setup);
  return widget;
}

/* --- "battery": UPower and power profiles (widgets/batview.h) --- */

static CTUI_WIDGET *build_battery(const CTUI_JSON *section, char *err,
                                  size_t cap) {
  CTUI_WM_BATVIEW *view = malloc(sizeof(*view));
  *view = ctui_wm_batview_make();
  view->empty = ctui_json_str(ctui_json_get(section, "empty"), view->empty);
  view->step = ctui_json_int(ctui_json_get(section, "step"), view->step);

  if (view->step < 1) {
    snprintf(err, cap, "battery: \"step\" must be at least 1");
    free(view);
    return NULL;
  }

  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->good_fg =
      ctui_wm_color(ctui_json_get(section, "good_fg"), view->good_fg);
  view->warn_fg =
      ctui_wm_color(ctui_json_get(section, "warn_fg"), view->warn_fg);
  view->bad_fg = ctui_wm_color(ctui_json_get(section, "bad_fg"), view->bad_fg);
  view->zone = ctui_wm_zone_here.where;
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_batview_render);

  ctui_wm_after_init(widget, ctui_wm_batview_setup);
  return widget;
}

/* --- "bluetooth": bluez (widgets/btview.h) --- */

static CTUI_WIDGET *build_bluetooth(const CTUI_JSON *section, char *err,
                                    size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_BTVIEW *view = malloc(sizeof(*view));

  *view = ctui_wm_btview_make();
  view->empty = ctui_json_str(ctui_json_get(section, "empty"), view->empty);
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->good_fg =
      ctui_wm_color(ctui_json_get(section, "good_fg"), view->good_fg);
  view->warn_fg =
      ctui_wm_color(ctui_json_get(section, "warn_fg"), view->warn_fg);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_btview_render);

  ctui_wm_after_init(widget, ctui_wm_btview_setup);
  return widget;
}

/* --- "vpn": Mullvad and WireGuard (widgets/vpnview.h) --- */

static CTUI_WIDGET *build_vpn(const CTUI_JSON *section, char *err, size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_VPNVIEW *view = malloc(sizeof(*view));

  *view = ctui_wm_vpnview_make();
  view->empty = ctui_json_str(ctui_json_get(section, "empty"), view->empty);
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->good_fg =
      ctui_wm_color(ctui_json_get(section, "good_fg"), view->good_fg);
  view->warn_fg =
      ctui_wm_color(ctui_json_get(section, "warn_fg"), view->warn_fg);
  view->bad_fg = ctui_wm_color(ctui_json_get(section, "bad_fg"), view->bad_fg);
  view->sel_fg = ctui_wm_color(ctui_json_get(section, "sel_fg"), view->sel_fg);
  view->sel_bg = ctui_wm_color(ctui_json_get(section, "sel_bg"), view->sel_bg);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_vpnview_render);

  ctui_wm_after_init(widget, ctui_wm_vpnview_setup);
  return widget;
}

/* --- "devices": UDisks2 (widgets/devview.h) --- */

static CTUI_WIDGET *build_devices(const CTUI_JSON *section, char *err,
                                  size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_DEVVIEW *view = malloc(sizeof(*view));

  *view = ctui_wm_devview_make();
  view->empty = ctui_json_str(ctui_json_get(section, "empty"), view->empty);
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->good_fg =
      ctui_wm_color(ctui_json_get(section, "good_fg"), view->good_fg);
  view->warn_fg =
      ctui_wm_color(ctui_json_get(section, "warn_fg"), view->warn_fg);
  view->bad_fg = ctui_wm_color(ctui_json_get(section, "bad_fg"), view->bad_fg);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_devview_render);

  ctui_wm_after_init(widget, ctui_wm_devview_setup);
  return widget;
}

/* --- "start": the start button (widgets/startview.h) --- */

static CTUI_WIDGET *build_start(const CTUI_JSON *section, char *err,
                                size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_STARTVIEW *view = malloc(sizeof(*view));

  *view = ctui_wm_startview_make();
  view->label = ctui_json_str(ctui_json_get(section, "label"), view->label);
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->open_fg =
      ctui_wm_color(ctui_json_get(section, "open_fg"), view->open_fg);
  view->open_bg =
      ctui_wm_color(ctui_json_get(section, "open_bg"), view->open_bg);
  view->zone = ctui_wm_zone_here.where;
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_startview_render);

  ctui_wm_after_init(widget, ctui_wm_startview_setup);
  return widget;
}

/* --- "sysmon": the machine at a glance (widgets/sysview.h) --- */

static CTUI_WIDGET *build_sysmon(const CTUI_JSON *section, char *err,
                                 size_t cap) {
  CTUI_WM_SYSVIEW *view = malloc(sizeof(*view));
  *view = ctui_wm_sysview_make();
  const CTUI_JSON *show = ctui_json_get(section, "show");

  if (show) {
    if (show->type != CTUI_JSON_ARRAY || show->count < 1 ||
        show->count > CTUI_WM_SYSVIEW_KINDS) {
      snprintf(err, cap, "sysmon: \"show\" lists cpu, mem, gpu, net");
      free(view);
      return NULL;
    }

    view->nshow = 0;
    for (int i = 0; i < show->count; i++) {
      int kind_at = ctui_wm_sysview_kind(ctui_json_str(&show->items[i], ""));
      for (int j = 0; j < view->nshow && kind_at >= 0; j++) {
        kind_at = view->show[j] == (CTUI_WM_SYSVIEW_KIND)kind_at ? -1 : kind_at;
      }

      if (kind_at < 0) {
        snprintf(err, cap,
                 "sysmon: \"show\" lists cpu, mem, gpu, net (each once)");
        free(view);
        return NULL;
      }

      view->show[view->nshow++] = (CTUI_WM_SYSVIEW_KIND)kind_at;
    }
  }

  double every = ctui_json_num(ctui_json_get(section, "every"), 2);
  view->every_ms = (int)(every * 1000 + 0.5);

  if (view->every_ms < CTUI_WM_SYSVIEW_MIN_EVERY ||
      view->every_ms > CTUI_WM_SYSVIEW_MAX_EVERY) {
    snprintf(err, cap, "sysmon: \"every\" goes from %g to %d (seconds)",
             CTUI_WM_SYSVIEW_MIN_EVERY / 1000.0,
             CTUI_WM_SYSVIEW_MAX_EVERY / 1000);
    free(view);
    return NULL;
  }

  snprintf(view->net, sizeof view->net, "%s",
           ctui_json_str(ctui_json_get(section, "net"), ""));
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(view, ctui_wm_sysview_render);

  ctui_wm_after_init(widget, ctui_wm_sysview_setup);
  return widget;
}

/* --- "weather": open-meteo via a curl child (widgets/weather.h) --- */

static CTUI_WIDGET *build_weather(const CTUI_JSON *section, char *err,
                                  size_t cap) {
  CTUI_WM_WEATHER *weather = malloc(sizeof(*weather));
  *weather = ctui_wm_weather_make();
  weather->location = ctui_json_str(ctui_json_get(section, "location"), NULL);
  weather->title = ctui_json_str(ctui_json_get(section, "title"), NULL);
  const CTUI_JSON *lat = ctui_json_get(section, "lat");
  const CTUI_JSON *lon = ctui_json_get(section, "lon");

  weather->have_coords = lat && lat->type == CTUI_JSON_NUMBER && lon &&
                         lon->type == CTUI_JSON_NUMBER;
  weather->lat = ctui_json_num(lat, 0);
  weather->lon = ctui_json_num(lon, 0);

  if (!weather->have_coords && (!weather->location || !weather->location[0])) {
    snprintf(err, cap, "weather: needs a \"location\" or \"lat\"/\"lon\"");
    free(weather);
    return NULL;
  }

  const char *units = ctui_json_str(ctui_json_get(section, "units"), "metric");
  if (strcmp(units, "metric") != 0 && strcmp(units, "imperial") != 0) {
    snprintf(err, cap, "weather: \"units\" is \"metric\" or \"imperial\"");
    free(weather);
    return NULL;
  }

  weather->imperial = strcmp(units, "imperial") == 0;
  weather->days = ctui_json_int(ctui_json_get(section, "days"), weather->days);

  if (weather->days < 0 || weather->days > CTUI_WM_WEATHER_MAX_DAYS) {
    snprintf(err, cap, "weather: \"days\" goes from 0 to %d",
             CTUI_WM_WEATHER_MAX_DAYS);
    free(weather);
    return NULL;
  }

  weather->refresh_min =
      ctui_json_int(ctui_json_get(section, "refresh"), weather->refresh_min);
  if (weather->refresh_min < 5) {
    snprintf(err, cap, "weather: \"refresh\" is at least 5 (minutes)");
    free(weather);
    return NULL;
  }

  const char *graph = ctui_json_str(ctui_json_get(section, "graph"), "text");
  if (strcmp(graph, "text") != 0 && strcmp(graph, "pixels") != 0) {
    snprintf(err, cap, "weather: \"graph\" is \"text\" or \"pixels\"");
    free(weather);
    return NULL;
  }

  weather->pixels = strcmp(graph, "pixels") == 0;
  weather->fg = ctui_wm_color(ctui_json_get(section, "fg"), weather->fg);
  weather->bg = ctui_wm_color(ctui_json_get(section, "bg"), weather->bg);
  weather->dim_fg =
      ctui_wm_color(ctui_json_get(section, "dim_fg"), weather->dim_fg);
  CTUI_WIDGET *widget =
      ctui_wm_zone_new_widget(weather, ctui_wm_weather_render);

  ctui_wm_after_init(widget, ctui_wm_weather_setup);
  return widget;
}

/* --- "art": a picture or text art (widgets/art.h) --- */

/* path with a leading "~/" expanded, into out; 0, or -1 if it isn't
 * absolute then */
static int art_path(const char *path, char *out, size_t cap) {
  const char *home = getenv("HOME");
  if (strncmp(path, "~/", 2) == 0 && home) {
    snprintf(out, cap, "%s%s", home, path + 1);
  }

  else {
    snprintf(out, cap, "%s", path);
  }

  return out[0] == '/' ? 0 : -1;
}

/* the whole file as a string, or NULL */
static char *read_file(const char *path, size_t max) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    return NULL;
  }

  char *buf = malloc(max + 1);
  size_t got = fread(buf, 1, max, file);

  fclose(file);
  buf[got] = '\0';
  return buf;
}

static CTUI_WIDGET *build_art(const CTUI_JSON *section, char *err, size_t cap) {
  const char *image = ctui_json_str(ctui_json_get(section, "image"), NULL);
  const char *file = ctui_json_str(ctui_json_get(section, "file"), NULL);
  const char *text = ctui_json_str(ctui_json_get(section, "text"), NULL);

  if ((image != NULL) + (file != NULL) + (text != NULL) != 1) {
    snprintf(err, cap, "art: give one of \"image\", \"file\" or \"text\"");
    return NULL;
  }

  CTUI_WM_ART *art = calloc(1, sizeof(*art));
  art->fg = ctui_wm_color(ctui_json_get(section, "fg"), CTUI_COLOR_DEFAULT);
  art->bg = ctui_wm_color(ctui_json_get(section, "bg"), CTUI_COLOR_DEFAULT);
  char path[4096];

  if (image) {
    char png[4200];
    char cache[4096];
    const char *xdg = getenv("XDG_CACHE_HOME");
    const char *home = getenv("HOME");

    if (xdg && xdg[0]) {
      snprintf(cache, sizeof cache, "%s/ctui-wm/art", xdg);
    }

    else {
      snprintf(cache, sizeof cache, "%s/.cache/ctui-wm/art",
               home ? home : "/tmp");
    }

    if (art_path(image, path, sizeof path) != 0) {
      snprintf(err, cap, "art: \"image\" needs an absolute or ~/ path");
    }

    else if (ctui_wm_art_png(path, cache, png, sizeof png, err, cap) == 0) {
      art->png = strdup(png);
      art->image_id = ctui_icon_enabled() ? ctui_wm_art_next_id() : 0;
    }

    if (!art->png) {
      free(art);
      return NULL;
    }
  }

  else if (file) {
    char *data = NULL;
    if (art_path(file, path, sizeof path) != 0) {
      snprintf(err, cap, "art: \"file\" needs an absolute or ~/ path");
    }

    else if (!(data = read_file(path, 1 << 20))) {
      snprintf(err, cap, "art: can't read %s", path);
    }

    if (!data) {
      free(art);
      return NULL;
    }

    ctui_wm_art_parse(art, data);
    free(data);
  }

  else {
    ctui_wm_art_parse(art, text);
  }

  return ctui_wm_zone_new_widget(art, ctui_wm_art_render);
}

/* --- "tasks": the same windows as a dock row --- */

static CTUI_WIDGET *build_tasks(const CTUI_JSON *section, char *err,
                                size_t cap) {
  return make_winlist(section, 1, err, cap);
}

const CTUI_WM_ZONE_BUILDER ctui_wm_zone_builders[] = {
    {"notifications", build_notifications},
    {"tray", build_tray},
    {"windowlist", build_windowlist},
    {"tasks", build_tasks},
    {"media", build_media},
    {"volume", build_volume},
    {"network", build_network},
    {"weather", build_weather},
    {"sysmon", build_sysmon},
    {"battery", build_battery},
    {"bluetooth", build_bluetooth},
    {"devices", build_devices},
    {"vpn", build_vpn},
    {"start", build_start},
    {"clipboard", build_clipboard},
    {"art", build_art},
    {"text", build_text},
    {"label", build_label},
    {"clock", build_clock},
    {"column", build_column},
    {"row", build_row},
    {"terminal", build_terminal},
};
const size_t ctui_wm_zone_builder_count =
    sizeof ctui_wm_zone_builders / sizeof *ctui_wm_zone_builders;

/* --- a screen's backdrop (widgets/backdrop.h) --- */

/* its zone rects come from the supervisor too (hub role
 * "backdrop:SCREEN"): the running layout, which the layout editor may have
 * changed since the config was read; the link to it is the widget's */
typedef struct {
  CTUI_WM_BACKDROP bd; /* first: the widget's data */
  int gap, borders;
  char role[80];
  CTUI_WM_HUBCONN conn;
  CTUI_WM_LAYOUT_STATE st; /* the last layout read (big: not on the stack) */
} BACKDROP_LINK;

static int backdrop_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  BACKDROP_LINK *backdrop_link = conn->userdata;
  CTUI_WM_LAYOUT_STATE *st = &backdrop_link->st;
  CTUI_WM_BACKDROP *backdrop = &backdrop_link->bd;

  if (!msg || !backdrop_link->borders ||
      ctui_wm_layout_state_read(msg, st) != 0) {
    return 0;
  }

  CTUI_WM_RECT rects[CTUI_WM_LAYOUT_MAX_ZONES];
  for (int i = 0; i < st->count; i++) {
    const CTUI_WM_LZONE *z = &st->zones[i];
    rects[i] = (CTUI_WM_RECT){z->x, z->y, z->w, z->h};
  }

  CTUI_WM_BD_LINE lines[CTUI_WM_BD_MAX_LINES];
  int total = ctui_wm_backdrop_lines(rects, st->count, backdrop_link->gap,
                                     lines, CTUI_WM_BD_MAX_LINES);
  int same = total == backdrop->line_count;

  for (int i = 0; same && i < total; i++) {
    const CTUI_WM_BD_LINE *a = &lines[i];
    const CTUI_WM_BD_LINE *b = &backdrop->lines[i];

    same = a->x0 == b->x0 && a->y0 == b->y0 && a->x1 == b->x1 && a->y1 == b->y1;
  }

  if (same) {
    return 0; /* the images stand */
  }

  memcpy(backdrop->lines, lines, (size_t)total * sizeof *lines);
  backdrop->line_count = total;
  ctui_wm_backdrop_invalidate(backdrop);

  return 1;
}

static void backdrop_setup(CTUI_WIDGET *self) {
  BACKDROP_LINK *backdrop_link = self->widget_data;
  backdrop_link->conn = (CTUI_WM_HUBCONN){.role = backdrop_link->role,
                                          .widget = self,
                                          .on_message = backdrop_message,
                                          .userdata = backdrop_link};
  ctui_wm_hubconn_start(&backdrop_link->conn);
}

CTUI_WIDGET *ctui_wm_zone_build_backdrop(const CTUI_WM_CONFIG *config,
                                         const char *screen,
                                         const CTUI_WM_ZONE *zone, char *err,
                                         size_t cap) {
  const CTUI_JSON *section = zone->content;
  const CTUI_WM_SCREEN *screen_conf = NULL;

  for (int i = 0; i < config->screen_count && !screen_conf; i++) {
    screen_conf = strcmp(config->screens[i].name, screen) == 0
                      ? &config->screens[i]
                      : NULL;
  }

  BACKDROP_LINK *backdrop_link = calloc(1, sizeof(*backdrop_link));
  CTUI_WM_BACKDROP *backdrop = &backdrop_link->bd;
  backdrop->width = ctui_json_int(ctui_json_get(section, "width"), 1);
  int gap = ctui_json_int(ctui_json_get(section, "gap"), 64);
  const char *color = ctui_json_str(ctui_json_get(section, "color"), NULL);

  if (backdrop->width < 1 || gap < 0 ||
      (color && ctui_wm_parse_rgb(color, backdrop->rgb) != 0)) {
    snprintf(err, cap,
             "backdrop: \"color\" is \"#rrggbb\", \"width\" "
             "at least 1 (px), \"gap\" not negative");
    free(backdrop_link);
    return NULL;
  }

  /* in a look the lines are etched in it, on its face (zone.c) */
  const CTUI_LOOK *look =
      zone->face && ctui_drawn_on() ? ctui_drawn_look() : NULL;
  if (!color && look) {
    memcpy(backdrop->rgb, look->color[CTUI_LOOK_SHADOW], 3);
    memcpy(backdrop->etch_rgb, look->color[CTUI_LOOK_HIGHLIGHT], 3);
    backdrop->etched = 1;
  }

  else if (!color && ctui_wm_kitty_color8(backdrop->rgb) != 0) {
    /* on ctui-host there's no kitty to ask: kitty.conf's theme, as the
     * host's own colours come */
    uint32_t pal[CTUI_WM_KITTY_COLOURS];
    uint32_t dim_rgb = ctui_wm_kitty_palette(pal) == 0 ? pal[8] : 0x555555u;

    backdrop->rgb[0] = (unsigned char)(dim_rgb >> 16);
    backdrop->rgb[1] = (unsigned char)(dim_rgb >> 8);
    backdrop->rgb[2] = (unsigned char)dim_rgb;
  }

  /* the output, as the supervisor resolved the zones against it */
  int w = screen_conf ? screen_conf->width : 0;
  int h = screen_conf ? screen_conf->height : 0;

  backdrop->scale = 1;
  if (!w || !h) {
    CTUI_WM_OUTPUT outs[16];
    int count = ctui_wm_outputs_query(outs, 16);

    for (int i = 0; i < count; i++) {
      if (strcmp(outs[i].name, screen) == 0) {
        w = outs[i].width;
        h = outs[i].height;
        backdrop->scale = outs[i].scale;
      }
    }
  }

  if (screen_conf && w && h &&
      ctui_json_bool(ctui_json_get(section, "borders"), 1)) {
    CTUI_WM_RECT rects[64];
    int total = 0;

    for (int i = 0; i < screen_conf->zone_count && total < 64; i++) {
      if (!screen_conf->zones[i].backdrop) {
        rects[total++] = ctui_wm_zone_rect(&screen_conf->zones[i], w, h);
      }
    }

    backdrop->line_count = ctui_wm_backdrop_lines(
        rects, total, gap, backdrop->lines, CTUI_WM_BD_MAX_LINES);
  }

  snprintf(backdrop->dir, sizeof backdrop->dir, "%s", ctui_wm_runtime_dir());
  snprintf(backdrop->name, sizeof backdrop->name, "backdrop-%s", screen);
  backdrop_link->gap = gap;
  backdrop_link->borders = ctui_json_bool(ctui_json_get(section, "borders"), 1);
  snprintf(backdrop_link->role, sizeof backdrop_link->role, "backdrop:%s",
           screen);
  CTUI_WIDGET *self =
      ctui_wm_zone_new_widget(backdrop, ctui_wm_backdrop_render);

  ctui_wm_after_init(self, backdrop_setup);
  return self;
}
