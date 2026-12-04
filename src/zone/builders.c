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

static CTUI_WIDGET *build_text(const CTUI_JSON *s, char *err, size_t cap) {
  const char *text = ctui_json_str(ctui_json_get(s, "text"), NULL);
  if (!text) {
    snprintf(err, cap, "text: missing \"text\"");
    return NULL;
  }
  return ctui_wm_zone_make_text(
      text, ctui_wm_color(ctui_json_get(s, "fg"), CTUI_COLOR_DEFAULT),
      ctui_wm_color(ctui_json_get(s, "bg"), CTUI_COLOR_DEFAULT),
      strcmp(ctui_json_str(ctui_json_get(s, "align"), "left"), "center") == 0);
}

/* --- "label": one centered line (ctui's CTUI_LABEL) --- */

static CTUI_WIDGET *build_label(const CTUI_JSON *s, char *err, size_t cap) {
  const char *text = ctui_json_str(ctui_json_get(s, "text"), NULL);
  if (!text) {
    snprintf(err, cap, "label: missing \"text\"");
    return NULL;
  }
  CTUI_LABEL *label = malloc(sizeof(*label));
  *label = (CTUI_LABEL){
      .text = (char *)text,
      .fg = ctui_wm_color(ctui_json_get(s, "fg"), CTUI_COLOR_DEFAULT),
      .bg = ctui_wm_color(ctui_json_get(s, "bg"), CTUI_COLOR_DEFAULT)};
  return ctui_wm_zone_new_widget(label, ctui_label_render);
}

/* --- "clock": ctui's CTUI_CLOCK, self-scheduling off a 1s timer --- */

static void clock_setup(CTUI_WIDGET *w) {
  ctui_clock_handle_tick(w, NULL); /* apply the configured format now */
  ctui_timer_register(1000, w, ctui_clock_handle_tick);
}

/* ctui's clock (first, so the widget's data is one to it too) and, in a
 * look, the sunken well it sits in (95's tray clock; "well": false: bare) */
typedef struct {
  CTUI_CLOCK clock;
  int well;
  CTUI_DRAWN_UNDER under;
} WM_CLOCK;

static void clock_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WM_CLOCK *c = self->widget_data;
  ctui_drawn_under_begin(&c->under);
  CTUI_LOOK_CONTROL well = {.kind = CTUI_LOOK_CTL_PANEL};
  if (c->well && self->w > 0 && self->h > 0) {
    /* round the text as ctui's clock centres it, a column each side */
    int width = ctui_utf8_width(c->clock.text);
    width = width < self->w ? width : self->w;
    int col = (self->w - width) / 2 - 1;
    col = col < 0 ? 0 : col;
    int cols = width + 2 < self->w - col ? width + 2 : self->w - col;
    ctui_drawn_under(&c->under, self, (self->h - 1) / 2, col, &well, cols);
  }
  ctui_drawn_under_end(&c->under);
  ctui_clock_render(self, comp);
}

static CTUI_WIDGET *build_clock(const CTUI_JSON *s, char *err, size_t cap) {
  (void)err;
  (void)cap;
  WM_CLOCK *c = calloc(1, sizeof(*c));
  c->clock = ctui_clock_make(
      ctui_wm_color(ctui_json_get(s, "fg"), CTUI_COLOR_DEFAULT),
      ctui_wm_color(ctui_json_get(s, "bg"), CTUI_COLOR_DEFAULT));
  c->clock.format = ctui_json_str(ctui_json_get(s, "format"), NULL);
  c->well = ctui_json_bool(ctui_json_get(s, "well"), 1);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(c, clock_render);
  ctui_wm_after_init(w, clock_setup);
  return w;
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
static CTUI_WIDGET *build_split(const CTUI_JSON *s, CTUI_SPLIT_MODE mode,
                                char *err, size_t cap) {
  const CTUI_JSON *children = ctui_json_get(s, "children");
  if (!children || children->type != CTUI_JSON_ARRAY || children->count == 0) {
    snprintf(err, cap, "%s: needs a non-empty \"children\" array",
             mode == CTUI_SPLIT_V ? "column" : "row");
    return NULL;
  }
  int n = children->count;
  CTUI_WIDGET **kids = calloc((size_t)n, sizeof(*kids));
  int *weights = calloc((size_t)n, sizeof(*weights));

  int pct_total = 0, unsized = 0;
  int wells = ctui_json_bool(ctui_json_get(s, "wells"), 0),
      was = ctui_wm_zone_here.in_well;
  for (int i = 0; i < n; i++) {
    const CTUI_JSON *size = ctui_json_get(&children->items[i], "size");
    CTUI_WM_LEN len;
    if (!size) {
      unsized++;
      weights[i] = 0;
    } else if (ctui_wm_len_parse(size, &len) == 0) {
      weights[i] = len.percent ? (int)(len.value * 100) : -(int)len.value;
      if (len.percent) {
        pct_total += weights[i];
      }
    } else {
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
  for (int i = 0; i < n; i++) {
    if (!ctui_json_get(&children->items[i], "size")) {
      weights[i] = share > 0 ? share : 1;
    }
  }

  int gap = ctui_json_int(ctui_json_get(s, "gap"), 0);
  if (gap < 0) {
    snprintf(err, cap, "%s: \"gap\" can't be negative",
             mode == CTUI_SPLIT_V ? "column" : "row");
    free(kids);
    free(weights);
    return NULL;
  }
  if (gap > 0 && n > 1) {
    int total = 2 * n - 1;
    CTUI_WIDGET **all = calloc((size_t)total, sizeof(*all));
    int *all_w = calloc((size_t)total, sizeof(*all_w));
    for (int i = 0; i < n; i++) {
      all[2 * i] = kids[i];
      all_w[2 * i] = weights[i];
      if (i + 1 < n) {
        all[2 * i + 1] = ctui_wm_zone_new_widget(NULL, spacer_render);
        all_w[2 * i + 1] = -gap;
      }
    }
    free(kids);
    free(weights);
    kids = all;
    weights = all_w;
    n = total;
  }

  CTUI_SPLIT *split = malloc(sizeof(*split));
  *split = (CTUI_SPLIT){
      .mode = mode, .children = kids, .count = n, .weights = weights};
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(split, ctui_split_render);
  w->layout = ctui_split_layout;
  return w;
}

static CTUI_WIDGET *build_column(const CTUI_JSON *s, char *err, size_t cap) {
  return build_split(s, CTUI_SPLIT_V, err, cap);
}

static CTUI_WIDGET *build_row(const CTUI_JSON *s, char *err, size_t cap) {
  return build_split(s, CTUI_SPLIT_H, err, cap);
}

/* --- "terminal": the kitty-window multiplexer's tab strip (mux.h) --- */

static CTUI_WIDGET *build_terminal(const CTUI_JSON *s, char *err, size_t cap) {
  CTUI_WM_TABSTRIP *ts = malloc(sizeof(*ts));
  *ts = ctui_wm_tabstrip_make();
  ts->rows = ctui_json_int(ctui_json_get(s, "rows"), ts->rows);
  if (ts->rows < 1) {
    snprintf(err, cap, "terminal: \"rows\" must be at least 1");
    free(ts);
    return NULL;
  }
  ts->shell = ctui_json_str(ctui_json_get(s, "shell"), NULL);
  ts->socket = strdup(
      ctui_wm_zone_socket(ctui_wm_zone_here.screen, ctui_wm_zone_here.zone));
  char zone[160];
  snprintf(zone, sizeof zone, "%s/%s", ctui_wm_zone_here.screen,
           ctui_wm_zone_here.zone);
  ts->zone = strdup(zone);
  ts->fg = ctui_wm_color(ctui_json_get(s, "fg"), ts->fg);
  ts->bg = ctui_wm_color(ctui_json_get(s, "bg"), ts->bg);
  ts->active_fg = ctui_wm_color(ctui_json_get(s, "active_fg"), ts->active_fg);
  ts->active_bg = ctui_wm_color(ctui_json_get(s, "active_bg"), ts->active_bg);
  ts->idle_fg = ctui_wm_color(ctui_json_get(s, "idle_fg"), ts->idle_fg);
  ts->idle_bg = ctui_wm_color(ctui_json_get(s, "idle_bg"), ts->idle_bg);
  /* in a look: the strip's window (only it: the terminal's are their
   * own) on the face, the tabs drawn on it */
  ts->drawn = ctui_wm_zone_look_colours(CTUI_LOOK_FACE) != NULL;
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(ts, ctui_wm_tabstrip_render);
  ctui_wm_after_init(w, ctui_wm_tabstrip_setup);
  return w;
}

/* --- "notifications": the notification history (widgets/notelist.h) --- */

CTUI_WIDGET *ctui_wm_zone_make_notelist(const CTUI_JSON *s, int popup) {
  CTUI_WM_NOTELIST *nl = malloc(sizeof(*nl));
  *nl = ctui_wm_notelist_make(popup);
  nl->body_lines =
      ctui_json_int(ctui_json_get(s, "body_lines"), nl->body_lines);
  nl->max_lines = ctui_json_int(ctui_json_get(s, "max_lines"), nl->max_lines);
  if (nl->body_lines < 0) {
    nl->body_lines = 0;
  }
  if (nl->max_lines < 1) {
    nl->max_lines = 1;
  }
  nl->fg = ctui_wm_color(ctui_json_get(s, "fg"), nl->fg);
  nl->meta_fg = ctui_wm_color(ctui_json_get(s, "meta_fg"), nl->meta_fg);
  nl->button_fg = ctui_wm_color(ctui_json_get(s, "button_fg"), nl->button_fg);
  nl->button_bg = ctui_wm_color(ctui_json_get(s, "button_bg"), nl->button_bg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(nl, ctui_wm_notelist_render);
  ctui_wm_after_init(w, ctui_wm_notelist_setup);
  return w;
}

static CTUI_WIDGET *build_notifications(const CTUI_JSON *s, char *err,
                                        size_t cap) {
  (void)err;
  (void)cap;
  return ctui_wm_zone_make_notelist(s, 0);
}

/* --- "tray": the system tray (widgets/traybar.h) --- */

static CTUI_WIDGET *build_tray(const CTUI_JSON *s, char *err, size_t cap) {
  CTUI_WM_TRAYBAR *tb = malloc(sizeof(*tb));
  *tb = ctui_wm_traybar_make();
  tb->max_width = ctui_json_int(ctui_json_get(s, "max_width"), tb->max_width);
  if (tb->max_width < 1) {
    snprintf(err, cap, "tray: \"max_width\" must be at least 1");
    free(tb);
    return NULL;
  }
  tb->show_passive = ctui_json_bool(ctui_json_get(s, "passive"), 0);
  tb->icons = ctui_json_bool(ctui_json_get(s, "icons"), tb->icons);
  tb->well = ctui_json_bool(ctui_json_get(s, "well"), tb->well);
  tb->labels = ctui_json_get(s, "labels");
  if (tb->labels && tb->labels->type != CTUI_JSON_OBJECT) {
    snprintf(err, cap, "tray: \"labels\" must be {\"<item id>\": \"text\"}");
    free(tb);
    return NULL;
  }
  tb->align_right =
      strcmp(ctui_json_str(ctui_json_get(s, "align"), "left"), "right") == 0;
  tb->fg = ctui_wm_color(ctui_json_get(s, "fg"), tb->fg);
  tb->bg = ctui_wm_color(ctui_json_get(s, "bg"), tb->bg);
  tb->attention_fg =
      ctui_wm_color(ctui_json_get(s, "attention_fg"), tb->attention_fg);
  tb->zone = ctui_wm_zone_here.where;
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(tb, ctui_wm_traybar_render);
  ctui_wm_after_init(w, ctui_wm_traybar_setup);
  return w;
}

/* --- "windowlist": KWin's taskbar windows (widgets/winlist.h) --- */

static CTUI_WIDGET *make_winlist(const CTUI_JSON *s, int row_mode, char *err,
                                 size_t cap) {
  const char *name = row_mode ? "tasks" : "windowlist";
  CTUI_WM_WINLIST *wl = malloc(sizeof(*wl));
  *wl = ctui_wm_winlist_make(row_mode);
  const char *screen = ctui_json_str(ctui_json_get(s, "screen"), "all");
  wl->screen = strcmp(screen, "all") == 0    ? NULL
               : strcmp(screen, "this") == 0 ? ctui_wm_zone_here.screen
                                             : screen;
  const char *desktop = ctui_json_str(ctui_json_get(s, "desktop"), "current");
  if (strcmp(desktop, "current") != 0 && strcmp(desktop, "all") != 0) {
    snprintf(err, cap, "%s: \"desktop\" is \"current\" or \"all\"", name);
    free(wl);
    return NULL;
  }
  const char *label = ctui_json_str(ctui_json_get(s, "label"), "caption");
  if (strcmp(label, "caption") != 0 && strcmp(label, "class") != 0 &&
      strcmp(label, "icon") != 0) {
    snprintf(err, cap, "%s: \"label\" is \"caption\", \"class\" or \"icon\"",
             name);
    free(wl);
    return NULL;
  }
  wl->use_class = strcmp(label, "class") == 0;
  wl->icon_only = strcmp(label, "icon") == 0;
  wl->icons = ctui_json_bool(ctui_json_get(s, "icons"), wl->icons);
  wl->pinned =
      row_mode && ctui_json_bool(ctui_json_get(s, "pinned"), wl->pinned);
  wl->buttons = ctui_json_bool(ctui_json_get(s, "buttons"), wl->buttons);
  wl->list_box = !ctui_wm_zone_here.in_well;
  const CTUI_JSON *max_width = ctui_json_get(s, "max_width");
  wl->max_width = ctui_json_int(max_width, wl->max_width);
  if (max_width && wl->max_width < 1) {
    snprintf(err, cap, "%s: \"max_width\" must be at least 1", name);
    free(wl);
    return NULL;
  }
  wl->all_desktops = strcmp(desktop, "all") == 0;
  wl->title = ctui_json_str(ctui_json_get(s, "title"), wl->title);
  wl->fg = ctui_wm_color(ctui_json_get(s, "fg"), wl->fg);
  wl->bg = ctui_wm_color(ctui_json_get(s, "bg"), wl->bg);
  wl->active_fg = ctui_wm_color(ctui_json_get(s, "active_fg"), wl->active_fg);
  wl->active_bg = ctui_wm_color(ctui_json_get(s, "active_bg"), wl->active_bg);
  wl->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), wl->dim_fg);
  wl->title_fg = ctui_wm_color(ctui_json_get(s, "title_fg"), wl->title_fg);
  wl->idle_fg = ctui_wm_color(ctui_json_get(s, "idle_fg"), wl->idle_fg);
  wl->idle_bg = ctui_wm_color(ctui_json_get(s, "idle_bg"), wl->idle_bg);
  wl->kitties = !row_mode && ctui_json_bool(ctui_json_get(s, "kitties"), 1);
  wl->zone = ctui_wm_zone_here.where;
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(wl, ctui_wm_winlist_render);
  ctui_wm_after_init(w, ctui_wm_winlist_setup);
  return w;
}

static CTUI_WIDGET *build_windowlist(const CTUI_JSON *s, char *err,
                                     size_t cap) {
  return make_winlist(s, 0, err, cap);
}

/* --- "media": MPRIS players (widgets/mediaview.h) --- */

static CTUI_WIDGET *build_media(const CTUI_JSON *s, char *err, size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_MEDIAVIEW *mv = malloc(sizeof(*mv));
  *mv = ctui_wm_mediaview_make();
  mv->empty = ctui_json_str(ctui_json_get(s, "empty"), mv->empty);
  mv->fg = ctui_wm_color(ctui_json_get(s, "fg"), mv->fg);
  mv->bg = ctui_wm_color(ctui_json_get(s, "bg"), mv->bg);
  mv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), mv->dim_fg);
  mv->bar_fg = ctui_wm_color(ctui_json_get(s, "bar_fg"), mv->bar_fg);
  mv->button_fg = ctui_wm_color(ctui_json_get(s, "button_fg"), mv->button_fg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(mv, ctui_wm_mediaview_render);
  ctui_wm_after_init(w, ctui_wm_mediaview_setup);
  return w;
}

/* --- "clipboard": the clipboard history (widgets/clipview.h) --- */

CTUI_WIDGET *ctui_wm_zone_make_clipview(const CTUI_JSON *s, int popup) {
  CTUI_WM_CLIPVIEW *cv = malloc(sizeof(*cv));
  *cv = ctui_wm_clipview_make();
  cv->popup = popup;
  cv->title = ctui_json_str(ctui_json_get(s, "title"), cv->title);
  cv->empty = ctui_json_str(ctui_json_get(s, "empty"), cv->empty);
  cv->fg = ctui_wm_color(ctui_json_get(s, "fg"), cv->fg);
  cv->bg = ctui_wm_color(ctui_json_get(s, "bg"), cv->bg);
  cv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), cv->dim_fg);
  cv->cur_fg = ctui_wm_color(ctui_json_get(s, "cur_fg"), cv->cur_fg);
  cv->sel_fg = ctui_wm_color(ctui_json_get(s, "sel_fg"), cv->sel_fg);
  cv->sel_bg = ctui_wm_color(ctui_json_get(s, "sel_bg"), cv->sel_bg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(cv, ctui_wm_clipview_render);
  ctui_wm_after_init(w, ctui_wm_clipview_setup);
  return w;
}

static CTUI_WIDGET *build_clipboard(const CTUI_JSON *s, char *err, size_t cap) {
  (void)err;
  (void)cap;
  return ctui_wm_zone_make_clipview(s, 0);
}

/* --- "volume": audio devices and streams (widgets/volview.h) --- */

static CTUI_WIDGET *build_volume(const CTUI_JSON *s, char *err, size_t cap) {
  CTUI_WM_VOLVIEW *vv = malloc(sizeof(*vv));
  *vv = ctui_wm_volview_make();
  const CTUI_JSON *show = ctui_json_get(s, "show");
  if (show) {
    int ok = show->type == CTUI_JSON_ARRAY &&
             show->count <= CTUI_WM_VOLVIEW_MAX_SHOW;
    vv->show_count = 0;
    for (int i = 0; ok && i < show->count; i++) {
      const char *what = ctui_json_str(&show->items[i], "");
      ok = strcmp(what, "output") == 0 || strcmp(what, "input") == 0 ||
           strcmp(what, "streams") == 0;
      vv->show[vv->show_count++] = what;
    }
    if (!ok) {
      snprintf(err, cap,
               "volume: \"show\" must list \"output\", "
               "\"input\" and/or \"streams\"");
      free(vv);
      return NULL;
    }
  }
  vv->step = ctui_json_int(ctui_json_get(s, "step"), vv->step);
  vv->max = ctui_json_int(ctui_json_get(s, "max"), vv->max);
  if (vv->step < 1 || vv->max < 1) {
    snprintf(err, cap, "volume: \"step\" and \"max\" must be at least 1");
    free(vv);
    return NULL;
  }
  vv->empty = ctui_json_str(ctui_json_get(s, "empty"), vv->empty);
  vv->fg = ctui_wm_color(ctui_json_get(s, "fg"), vv->fg);
  vv->bg = ctui_wm_color(ctui_json_get(s, "bg"), vv->bg);
  vv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), vv->dim_fg);
  vv->bar_fg = ctui_wm_color(ctui_json_get(s, "bar_fg"), vv->bar_fg);
  vv->mute_fg = ctui_wm_color(ctui_json_get(s, "mute_fg"), vv->mute_fg);
  vv->zone = ctui_wm_zone_here.where;
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(vv, ctui_wm_volview_render);
  ctui_wm_after_init(w, ctui_wm_volview_setup);
  return w;
}

/* --- "network": NetworkManager (widgets/netview.h) --- */

static CTUI_WIDGET *build_network(const CTUI_JSON *s, char *err, size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_NETVIEW *nv = malloc(sizeof(*nv));
  *nv = ctui_wm_netview_make();
  nv->empty = ctui_json_str(ctui_json_get(s, "empty"), nv->empty);
  nv->fg = ctui_wm_color(ctui_json_get(s, "fg"), nv->fg);
  nv->bg = ctui_wm_color(ctui_json_get(s, "bg"), nv->bg);
  nv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), nv->dim_fg);
  nv->good_fg = ctui_wm_color(ctui_json_get(s, "good_fg"), nv->good_fg);
  nv->warn_fg = ctui_wm_color(ctui_json_get(s, "warn_fg"), nv->warn_fg);
  nv->bad_fg = ctui_wm_color(ctui_json_get(s, "bad_fg"), nv->bad_fg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(nv, ctui_wm_netview_render);
  ctui_wm_after_init(w, ctui_wm_netview_setup);
  return w;
}

/* --- "battery": UPower and power profiles (widgets/batview.h) --- */

static CTUI_WIDGET *build_battery(const CTUI_JSON *s, char *err, size_t cap) {
  CTUI_WM_BATVIEW *bv = malloc(sizeof(*bv));
  *bv = ctui_wm_batview_make();
  bv->empty = ctui_json_str(ctui_json_get(s, "empty"), bv->empty);
  bv->step = ctui_json_int(ctui_json_get(s, "step"), bv->step);
  if (bv->step < 1) {
    snprintf(err, cap, "battery: \"step\" must be at least 1");
    free(bv);
    return NULL;
  }
  bv->fg = ctui_wm_color(ctui_json_get(s, "fg"), bv->fg);
  bv->bg = ctui_wm_color(ctui_json_get(s, "bg"), bv->bg);
  bv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), bv->dim_fg);
  bv->good_fg = ctui_wm_color(ctui_json_get(s, "good_fg"), bv->good_fg);
  bv->warn_fg = ctui_wm_color(ctui_json_get(s, "warn_fg"), bv->warn_fg);
  bv->bad_fg = ctui_wm_color(ctui_json_get(s, "bad_fg"), bv->bad_fg);
  bv->zone = ctui_wm_zone_here.where;
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(bv, ctui_wm_batview_render);
  ctui_wm_after_init(w, ctui_wm_batview_setup);
  return w;
}

/* --- "bluetooth": bluez (widgets/btview.h) --- */

static CTUI_WIDGET *build_bluetooth(const CTUI_JSON *s, char *err, size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_BTVIEW *bv = malloc(sizeof(*bv));
  *bv = ctui_wm_btview_make();
  bv->empty = ctui_json_str(ctui_json_get(s, "empty"), bv->empty);
  bv->fg = ctui_wm_color(ctui_json_get(s, "fg"), bv->fg);
  bv->bg = ctui_wm_color(ctui_json_get(s, "bg"), bv->bg);
  bv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), bv->dim_fg);
  bv->good_fg = ctui_wm_color(ctui_json_get(s, "good_fg"), bv->good_fg);
  bv->warn_fg = ctui_wm_color(ctui_json_get(s, "warn_fg"), bv->warn_fg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(bv, ctui_wm_btview_render);
  ctui_wm_after_init(w, ctui_wm_btview_setup);
  return w;
}

/* --- "vpn": Mullvad and WireGuard (widgets/vpnview.h) --- */

static CTUI_WIDGET *build_vpn(const CTUI_JSON *s, char *err, size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_VPNVIEW *vv = malloc(sizeof(*vv));
  *vv = ctui_wm_vpnview_make();
  vv->empty = ctui_json_str(ctui_json_get(s, "empty"), vv->empty);
  vv->fg = ctui_wm_color(ctui_json_get(s, "fg"), vv->fg);
  vv->bg = ctui_wm_color(ctui_json_get(s, "bg"), vv->bg);
  vv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), vv->dim_fg);
  vv->good_fg = ctui_wm_color(ctui_json_get(s, "good_fg"), vv->good_fg);
  vv->warn_fg = ctui_wm_color(ctui_json_get(s, "warn_fg"), vv->warn_fg);
  vv->bad_fg = ctui_wm_color(ctui_json_get(s, "bad_fg"), vv->bad_fg);
  vv->sel_fg = ctui_wm_color(ctui_json_get(s, "sel_fg"), vv->sel_fg);
  vv->sel_bg = ctui_wm_color(ctui_json_get(s, "sel_bg"), vv->sel_bg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(vv, ctui_wm_vpnview_render);
  ctui_wm_after_init(w, ctui_wm_vpnview_setup);
  return w;
}

/* --- "devices": UDisks2 (widgets/devview.h) --- */

static CTUI_WIDGET *build_devices(const CTUI_JSON *s, char *err, size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_DEVVIEW *dv = malloc(sizeof(*dv));
  *dv = ctui_wm_devview_make();
  dv->empty = ctui_json_str(ctui_json_get(s, "empty"), dv->empty);
  dv->fg = ctui_wm_color(ctui_json_get(s, "fg"), dv->fg);
  dv->bg = ctui_wm_color(ctui_json_get(s, "bg"), dv->bg);
  dv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), dv->dim_fg);
  dv->good_fg = ctui_wm_color(ctui_json_get(s, "good_fg"), dv->good_fg);
  dv->warn_fg = ctui_wm_color(ctui_json_get(s, "warn_fg"), dv->warn_fg);
  dv->bad_fg = ctui_wm_color(ctui_json_get(s, "bad_fg"), dv->bad_fg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(dv, ctui_wm_devview_render);
  ctui_wm_after_init(w, ctui_wm_devview_setup);
  return w;
}

/* --- "start": the start button (widgets/startview.h) --- */

static CTUI_WIDGET *build_start(const CTUI_JSON *s, char *err, size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_STARTVIEW *sv = malloc(sizeof(*sv));
  *sv = ctui_wm_startview_make();
  sv->label = ctui_json_str(ctui_json_get(s, "label"), sv->label);
  sv->fg = ctui_wm_color(ctui_json_get(s, "fg"), sv->fg);
  sv->bg = ctui_wm_color(ctui_json_get(s, "bg"), sv->bg);
  sv->open_fg = ctui_wm_color(ctui_json_get(s, "open_fg"), sv->open_fg);
  sv->open_bg = ctui_wm_color(ctui_json_get(s, "open_bg"), sv->open_bg);
  sv->zone = ctui_wm_zone_here.where;
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(sv, ctui_wm_startview_render);
  ctui_wm_after_init(w, ctui_wm_startview_setup);
  return w;
}

/* --- "sysmon": the machine at a glance (widgets/sysview.h) --- */

static CTUI_WIDGET *build_sysmon(const CTUI_JSON *s, char *err, size_t cap) {
  CTUI_WM_SYSVIEW *sv = malloc(sizeof(*sv));
  *sv = ctui_wm_sysview_make();
  const CTUI_JSON *show = ctui_json_get(s, "show");
  if (show) {
    if (show->type != CTUI_JSON_ARRAY || show->count < 1 ||
        show->count > CTUI_WM_SYSVIEW_KINDS) {
      snprintf(err, cap, "sysmon: \"show\" lists cpu, mem, gpu, net");
      free(sv);
      return NULL;
    }
    sv->nshow = 0;
    for (int i = 0; i < show->count; i++) {
      int k = ctui_wm_sysview_kind(ctui_json_str(&show->items[i], ""));
      for (int j = 0; j < sv->nshow && k >= 0; j++) {
        k = sv->show[j] == (CTUI_WM_SYSVIEW_KIND)k ? -1 : k;
      }
      if (k < 0) {
        snprintf(err, cap,
                 "sysmon: \"show\" lists cpu, mem, gpu, net (each once)");
        free(sv);
        return NULL;
      }
      sv->show[sv->nshow++] = (CTUI_WM_SYSVIEW_KIND)k;
    }
  }
  double every = ctui_json_num(ctui_json_get(s, "every"), 2);
  sv->every_ms = (int)(every * 1000 + 0.5);
  if (sv->every_ms < CTUI_WM_SYSVIEW_MIN_EVERY ||
      sv->every_ms > CTUI_WM_SYSVIEW_MAX_EVERY) {
    snprintf(err, cap, "sysmon: \"every\" goes from %g to %d (seconds)",
             CTUI_WM_SYSVIEW_MIN_EVERY / 1000.0,
             CTUI_WM_SYSVIEW_MAX_EVERY / 1000);
    free(sv);
    return NULL;
  }
  snprintf(sv->net, sizeof sv->net, "%s",
           ctui_json_str(ctui_json_get(s, "net"), ""));
  sv->fg = ctui_wm_color(ctui_json_get(s, "fg"), sv->fg);
  sv->bg = ctui_wm_color(ctui_json_get(s, "bg"), sv->bg);
  sv->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), sv->dim_fg);
  CTUI_WIDGET *w = ctui_wm_zone_new_widget(sv, ctui_wm_sysview_render);
  ctui_wm_after_init(w, ctui_wm_sysview_setup);
  return w;
}

/* --- "weather": open-meteo via a curl child (widgets/weather.h) --- */

static CTUI_WIDGET *build_weather(const CTUI_JSON *s, char *err, size_t cap) {
  CTUI_WM_WEATHER *w = malloc(sizeof(*w));
  *w = ctui_wm_weather_make();
  w->location = ctui_json_str(ctui_json_get(s, "location"), NULL);
  w->title = ctui_json_str(ctui_json_get(s, "title"), NULL);
  const CTUI_JSON *lat = ctui_json_get(s, "lat");
  const CTUI_JSON *lon = ctui_json_get(s, "lon");
  w->have_coords = lat && lat->type == CTUI_JSON_NUMBER && lon &&
                   lon->type == CTUI_JSON_NUMBER;
  w->lat = ctui_json_num(lat, 0);
  w->lon = ctui_json_num(lon, 0);
  if (!w->have_coords && (!w->location || !w->location[0])) {
    snprintf(err, cap, "weather: needs a \"location\" or \"lat\"/\"lon\"");
    free(w);
    return NULL;
  }
  const char *units = ctui_json_str(ctui_json_get(s, "units"), "metric");
  if (strcmp(units, "metric") != 0 && strcmp(units, "imperial") != 0) {
    snprintf(err, cap, "weather: \"units\" is \"metric\" or \"imperial\"");
    free(w);
    return NULL;
  }
  w->imperial = strcmp(units, "imperial") == 0;
  w->days = ctui_json_int(ctui_json_get(s, "days"), w->days);
  if (w->days < 0 || w->days > CTUI_WM_WEATHER_MAX_DAYS) {
    snprintf(err, cap, "weather: \"days\" goes from 0 to %d",
             CTUI_WM_WEATHER_MAX_DAYS);
    free(w);
    return NULL;
  }
  w->refresh_min = ctui_json_int(ctui_json_get(s, "refresh"), w->refresh_min);
  if (w->refresh_min < 5) {
    snprintf(err, cap, "weather: \"refresh\" is at least 5 (minutes)");
    free(w);
    return NULL;
  }
  const char *graph = ctui_json_str(ctui_json_get(s, "graph"), "text");
  if (strcmp(graph, "text") != 0 && strcmp(graph, "pixels") != 0) {
    snprintf(err, cap, "weather: \"graph\" is \"text\" or \"pixels\"");
    free(w);
    return NULL;
  }
  w->pixels = strcmp(graph, "pixels") == 0;
  w->fg = ctui_wm_color(ctui_json_get(s, "fg"), w->fg);
  w->bg = ctui_wm_color(ctui_json_get(s, "bg"), w->bg);
  w->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), w->dim_fg);
  CTUI_WIDGET *widget = ctui_wm_zone_new_widget(w, ctui_wm_weather_render);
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
  } else {
    snprintf(out, cap, "%s", path);
  }
  return out[0] == '/' ? 0 : -1;
}

/* the whole file as a string, or NULL */
static char *read_file(const char *path, size_t max) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    return NULL;
  }
  char *buf = malloc(max + 1);
  size_t n = fread(buf, 1, max, f);
  fclose(f);
  buf[n] = '\0';
  return buf;
}

static CTUI_WIDGET *build_art(const CTUI_JSON *s, char *err, size_t cap) {
  const char *image = ctui_json_str(ctui_json_get(s, "image"), NULL);
  const char *file = ctui_json_str(ctui_json_get(s, "file"), NULL);
  const char *text = ctui_json_str(ctui_json_get(s, "text"), NULL);
  if ((image != NULL) + (file != NULL) + (text != NULL) != 1) {
    snprintf(err, cap, "art: give one of \"image\", \"file\" or \"text\"");
    return NULL;
  }
  CTUI_WM_ART *art = calloc(1, sizeof(*art));
  art->fg = ctui_wm_color(ctui_json_get(s, "fg"), CTUI_COLOR_DEFAULT);
  art->bg = ctui_wm_color(ctui_json_get(s, "bg"), CTUI_COLOR_DEFAULT);
  char path[4096];
  if (image) {
    char png[4200], cache[4096];
    const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (xdg && xdg[0]) {
      snprintf(cache, sizeof cache, "%s/ctui-wm/art", xdg);
    } else {
      snprintf(cache, sizeof cache, "%s/.cache/ctui-wm/art",
               home ? home : "/tmp");
    }
    if (art_path(image, path, sizeof path) != 0) {
      snprintf(err, cap, "art: \"image\" needs an absolute or ~/ path");
    } else if (ctui_wm_art_png(path, cache, png, sizeof png, err, cap) == 0) {
      art->png = strdup(png);
      art->image_id = ctui_icon_enabled() ? ctui_wm_art_next_id() : 0;
    }
    if (!art->png) {
      free(art);
      return NULL;
    }
  } else if (file) {
    char *data = NULL;
    if (art_path(file, path, sizeof path) != 0) {
      snprintf(err, cap, "art: \"file\" needs an absolute or ~/ path");
    } else if (!(data = read_file(path, 1 << 20))) {
      snprintf(err, cap, "art: can't read %s", path);
    }
    if (!data) {
      free(art);
      return NULL;
    }
    ctui_wm_art_parse(art, data);
    free(data);
  } else {
    ctui_wm_art_parse(art, text);
  }
  return ctui_wm_zone_new_widget(art, ctui_wm_art_render);
}

/* --- "tasks": the same windows as a dock row --- */

static CTUI_WIDGET *build_tasks(const CTUI_JSON *s, char *err, size_t cap) {
  return make_winlist(s, 1, err, cap);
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
  BACKDROP_LINK *bl = conn->userdata;
  CTUI_WM_LAYOUT_STATE *st = &bl->st;
  CTUI_WM_BACKDROP *bd = &bl->bd;
  if (!msg || !bl->borders || ctui_wm_layout_state_read(msg, st) != 0) {
    return 0;
  }
  CTUI_WM_RECT rects[CTUI_WM_LAYOUT_MAX_ZONES];
  for (int i = 0; i < st->count; i++) {
    const CTUI_WM_LZONE *z = &st->zones[i];
    rects[i] = (CTUI_WM_RECT){z->x, z->y, z->w, z->h};
  }
  CTUI_WM_BD_LINE lines[CTUI_WM_BD_MAX_LINES];
  int n = ctui_wm_backdrop_lines(rects, st->count, bl->gap, lines,
                                 CTUI_WM_BD_MAX_LINES);
  int same = n == bd->line_count;
  for (int i = 0; same && i < n; i++) {
    const CTUI_WM_BD_LINE *a = &lines[i], *b = &bd->lines[i];
    same = a->x0 == b->x0 && a->y0 == b->y0 && a->x1 == b->x1 && a->y1 == b->y1;
  }
  if (same) {
    return 0; /* the images stand */
  }
  memcpy(bd->lines, lines, (size_t)n * sizeof *lines);
  bd->line_count = n;
  ctui_wm_backdrop_invalidate(bd);
  return 1;
}

static void backdrop_setup(CTUI_WIDGET *self) {
  BACKDROP_LINK *bl = self->widget_data;
  bl->conn = (CTUI_WM_HUBCONN){.role = bl->role,
                               .widget = self,
                               .on_message = backdrop_message,
                               .userdata = bl};
  ctui_wm_hubconn_start(&bl->conn);
}

CTUI_WIDGET *ctui_wm_zone_build_backdrop(const CTUI_WM_CONFIG *cfg,
                                         const char *screen,
                                         const CTUI_WM_ZONE *zone, char *err,
                                         size_t cap) {
  const CTUI_JSON *s = zone->content;
  const CTUI_WM_SCREEN *scr = NULL;
  for (int i = 0; i < cfg->screen_count && !scr; i++) {
    scr = strcmp(cfg->screens[i].name, screen) == 0 ? &cfg->screens[i] : NULL;
  }
  BACKDROP_LINK *bl = calloc(1, sizeof(*bl));
  CTUI_WM_BACKDROP *bd = &bl->bd;
  bd->width = ctui_json_int(ctui_json_get(s, "width"), 1);
  int gap = ctui_json_int(ctui_json_get(s, "gap"), 64);
  const char *color = ctui_json_str(ctui_json_get(s, "color"), NULL);
  if (bd->width < 1 || gap < 0 ||
      (color && ctui_wm_parse_rgb(color, bd->rgb) != 0)) {
    snprintf(err, cap,
             "backdrop: \"color\" is \"#rrggbb\", \"width\" "
             "at least 1 (px), \"gap\" not negative");
    free(bl);
    return NULL;
  }
  /* in a look the lines are etched in it, on its face (zone.c) */
  const CTUI_LOOK *l = zone->face && ctui_drawn_on() ? ctui_drawn_look() : NULL;
  if (!color && l) {
    memcpy(bd->rgb, l->color[CTUI_LOOK_SHADOW], 3);
    memcpy(bd->etch_rgb, l->color[CTUI_LOOK_HIGHLIGHT], 3);
    bd->etched = 1;
  } else if (!color && ctui_wm_kitty_color8(bd->rgb) != 0) {
    /* on ctui-host there's no kitty to ask: kitty.conf's theme, as the
     * host's own colours come */
    uint32_t pal[CTUI_WM_KITTY_COLOURS];
    uint32_t c8 = ctui_wm_kitty_palette(pal) == 0 ? pal[8] : 0x555555u;
    bd->rgb[0] = (unsigned char)(c8 >> 16);
    bd->rgb[1] = (unsigned char)(c8 >> 8);
    bd->rgb[2] = (unsigned char)c8;
  }
  /* the output, as the supervisor resolved the zones against it */
  int w = scr ? scr->width : 0, h = scr ? scr->height : 0;
  bd->scale = 1;
  if (!w || !h) {
    CTUI_WM_OUTPUT outs[16];
    int n = ctui_wm_outputs_query(outs, 16);
    for (int i = 0; i < n; i++) {
      if (strcmp(outs[i].name, screen) == 0) {
        w = outs[i].width;
        h = outs[i].height;
        bd->scale = outs[i].scale;
      }
    }
  }
  if (scr && w && h && ctui_json_bool(ctui_json_get(s, "borders"), 1)) {
    CTUI_WM_RECT rects[64];
    int n = 0;
    for (int i = 0; i < scr->zone_count && n < 64; i++) {
      if (!scr->zones[i].backdrop) {
        rects[n++] = ctui_wm_zone_rect(&scr->zones[i], w, h);
      }
    }
    bd->line_count =
        ctui_wm_backdrop_lines(rects, n, gap, bd->lines, CTUI_WM_BD_MAX_LINES);
  }
  snprintf(bd->dir, sizeof bd->dir, "%s", ctui_wm_runtime_dir());
  snprintf(bd->name, sizeof bd->name, "backdrop-%s", screen);
  bl->gap = gap;
  bl->borders = ctui_json_bool(ctui_json_get(s, "borders"), 1);
  snprintf(bl->role, sizeof bl->role, "backdrop:%s", screen);
  CTUI_WIDGET *self = ctui_wm_zone_new_widget(bd, ctui_wm_backdrop_render);
  ctui_wm_after_init(self, backdrop_setup);
  return self;
}
