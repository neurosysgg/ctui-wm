/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "zone.h"

#include "widgets/art.h"
#include "widgets/backdrop.h"
#include "widgets/batview.h"
#include "widgets/btview.h"
#include "widgets/clock.h"
#include "widgets/devview.h"
#include "widgets/frame.h"
#include "widgets/icon.h"
#include "widgets/label.h"
#include "widgets/launchview.h"
#include "widgets/layoutview.h"
#include "widgets/mediaview.h"
#include "widgets/clipview.h"
#include "widgets/menuview.h"
#include "widgets/netview.h"
#include "widgets/notelist.h"
#include "widgets/osdview.h"
#include "widgets/promptview.h"
#include "widgets/tabstrip.h"
#include "widgets/traybar.h"
#include "widgets/volview.h"
#include "widgets/weather.h"
#include "widgets/winlist.h"

#include "hub.h"
#include "hubconn.h"
#include "kittyctl.h"
#include "layout.h"
#include "compositor/outputs.h"
#include "plugin.h"

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* the first unknown colour name since ctui_wm_build() last looked */
static char g_bad_color[64];

/* the config being built from: what a plugin widget's plugin gets */
static const CTUI_WM_CONFIG *g_cfg;
/* whether this process negotiated kitty graphics (ctui_wm_zone_kitty()) */
static int g_kitty;

int ctui_wm_zone_kitty(void) { return g_kitty; }

unsigned char ctui_wm_color(const CTUI_WM_JSON *v, unsigned char fallback) {
  static const struct {
    const char *name;
    unsigned char color;
  } colors[] = {{"default", CTUI_COLOR_DEFAULT}, {"black", CTUI_COLOR_BLACK},
                {"red", CTUI_COLOR_RED},         {"green", CTUI_COLOR_GREEN},
                {"yellow", CTUI_COLOR_YELLOW},   {"blue", CTUI_COLOR_BLUE},
                {"magenta", CTUI_COLOR_MAGENTA}, {"cyan", CTUI_COLOR_CYAN},
                {"white", CTUI_COLOR_WHITE}};
  if (!v) {
    return fallback;
  }
  const char *name = ctui_wm_json_str(v, NULL);
  for (size_t i = 0; name && i < sizeof colors / sizeof *colors; i++) {
    if (strcmp(name, colors[i].name) == 0) {
      return colors[i].color;
    }
  }
  if (!g_bad_color[0]) {
    snprintf(g_bad_color, sizeof g_bad_color, "%s", name ? name : "(not a string)");
  }
  return fallback;
}

static CTUI_WIDGET *new_widget(void *data,
                               void (*render)(CTUI_WIDGET *,
                                              CTUI_COMPOSITOR *)) {
  CTUI_WIDGET *w = malloc(sizeof(*w));
  *w = ctui_widget_make(0, 0, 0, 0, data, render, NULL);
  return w;
}

/* --- setup queue (see ctui_wm_after_init()) --- */

#define CTUI_WM_MAX_SETUPS 64
static struct {
  CTUI_WIDGET *widget;
  void (*setup)(CTUI_WIDGET *widget);
} g_setups[CTUI_WM_MAX_SETUPS];
static int g_setup_count = 0;

void ctui_wm_after_init(CTUI_WIDGET *widget,
                        void (*setup)(CTUI_WIDGET *widget)) {
  if (g_setup_count == CTUI_WM_MAX_SETUPS) {
    ctui_log(E_ERR, "[CTUI_WM:ZONE] - too many widget setups queued\n");
    return;
  }
  g_setups[g_setup_count].widget = widget;
  g_setups[g_setup_count].setup = setup;
  g_setup_count++;
}

/* --- "text": word-wrapped UTF-8 text, also the error display --- */

typedef struct {
  const char *text;
  unsigned char fg, bg;
  int center;
} CTUI_WM_TEXT;

int ctui_wm_wrap(const char **p, int width, const char **line, size_t *len) {
  const char *s = *p;
  *line = s;
  if (!*s) {
    return 0;
  }
  size_t eol = strcspn(s, "\n");
  size_t take = ctui_utf8_prefix(s, width, NULL);
  if (take >= eol) {
    take = eol;
  } else {
    /* wrap at the last space that fits, if there is one */
    size_t sp = take;
    while (sp > 0 && s[sp] != ' ') {
      sp--;
    }
    if (sp > 0) {
      take = sp;
    }
    if (take == 0) {
      /* a glyph wider than the whole width: take it anyway, don't spin */
      uint32_t cp;
      take = (size_t)ctui_utf8_decode(s, &cp);
    }
  }
  *len = take;
  s += take;
  while (*s == ' ') {
    s++;
  }
  if (*s == '\n') {
    s++;
  }
  *p = s;
  return 1;
}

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

static CTUI_WIDGET *make_text(const char *text, unsigned char fg,
                              unsigned char bg, int center) {
  CTUI_WM_TEXT *t = malloc(sizeof(*t));
  *t = (CTUI_WM_TEXT){.text = text, .fg = fg, .bg = bg, .center = center};
  return new_widget(t, text_render);
}

static CTUI_WIDGET *build_text(const CTUI_WM_JSON *s, char *err,
                               size_t cap) {
  const char *text = ctui_wm_json_str(ctui_wm_json_get(s, "text"), NULL);
  if (!text) {
    snprintf(err, cap, "text: missing \"text\"");
    return NULL;
  }
  return make_text(
      text, ctui_wm_color(ctui_wm_json_get(s, "fg"), CTUI_COLOR_DEFAULT),
      ctui_wm_color(ctui_wm_json_get(s, "bg"), CTUI_COLOR_DEFAULT),
      strcmp(ctui_wm_json_str(ctui_wm_json_get(s, "align"), "left"),
             "center") == 0);
}

/* --- "label": one centered line (ctui's CTUI_LABEL) --- */

static CTUI_WIDGET *build_label(const CTUI_WM_JSON *s, char *err,
                                size_t cap) {
  const char *text = ctui_wm_json_str(ctui_wm_json_get(s, "text"), NULL);
  if (!text) {
    snprintf(err, cap, "label: missing \"text\"");
    return NULL;
  }
  CTUI_LABEL *label = malloc(sizeof(*label));
  *label = (CTUI_LABEL){
      .text = (char *)text,
      .fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), CTUI_COLOR_DEFAULT),
      .bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), CTUI_COLOR_DEFAULT)};
  return new_widget(label, ctui_label_render);
}

/* --- "clock": ctui's CTUI_CLOCK, self-scheduling off a 1s timer --- */

static void clock_setup(CTUI_WIDGET *w) {
  ctui_clock_handle_tick(w, NULL); /* apply the configured format now */
  ctui_timer_register(1000, w, ctui_clock_handle_tick);
}

static CTUI_WIDGET *build_clock(const CTUI_WM_JSON *s, char *err,
                                size_t cap) {
  (void)err;
  (void)cap;
  CTUI_CLOCK *clock = malloc(sizeof(*clock));
  *clock = ctui_clock_make(
      ctui_wm_color(ctui_wm_json_get(s, "fg"), CTUI_COLOR_DEFAULT),
      ctui_wm_color(ctui_wm_json_get(s, "bg"), CTUI_COLOR_DEFAULT));
  clock->format = ctui_wm_json_str(ctui_wm_json_get(s, "format"), NULL);
  CTUI_WIDGET *w = new_widget(clock, ctui_clock_render);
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
 * spacers */
static CTUI_WIDGET *build_split(const CTUI_WM_JSON *s, CTUI_SPLIT_MODE mode,
                                char *err, size_t cap) {
  const CTUI_WM_JSON *children = ctui_wm_json_get(s, "children");
  if (!children || children->type != CTUI_WM_JSON_ARRAY ||
      children->count == 0) {
    snprintf(err, cap, "%s: needs a non-empty \"children\" array",
             mode == CTUI_SPLIT_V ? "column" : "row");
    return NULL;
  }
  int n = children->count;
  CTUI_WIDGET **kids = calloc((size_t)n, sizeof(*kids));
  int *weights = calloc((size_t)n, sizeof(*weights));

  int pct_total = 0, unsized = 0;
  for (int i = 0; i < n; i++) {
    const CTUI_WM_JSON *size = ctui_wm_json_get(&children->items[i], "size");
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
      return NULL;
    }
    kids[i] = ctui_wm_build(&children->items[i], err, cap);
    if (!kids[i]) {
      return NULL;
    }
  }
  int share = pct_total ? (10000 - pct_total) / (unsized ? unsized : 1) : 100;
  for (int i = 0; i < n; i++) {
    if (!ctui_wm_json_get(&children->items[i], "size")) {
      weights[i] = share > 0 ? share : 1;
    }
  }

  int gap = ctui_wm_json_int(ctui_wm_json_get(s, "gap"), 0);
  if (gap < 0) {
    snprintf(err, cap, "%s: \"gap\" can't be negative",
             mode == CTUI_SPLIT_V ? "column" : "row");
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
        all[2 * i + 1] = new_widget(NULL, spacer_render);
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
  CTUI_WIDGET *w = new_widget(split, ctui_split_render);
  w->layout = ctui_split_layout;
  return w;
}

static CTUI_WIDGET *build_column(const CTUI_WM_JSON *s, char *err,
                                 size_t cap) {
  return build_split(s, CTUI_SPLIT_V, err, cap);
}

static CTUI_WIDGET *build_row(const CTUI_WM_JSON *s, char *err, size_t cap) {
  return build_split(s, CTUI_SPLIT_H, err, cap);
}

/* --- "terminal": the kitty-window multiplexer's tab strip (mux.h) --- */

/* the zone being built, for builders that need to know where they run */
static const char *g_screen = "", *g_zone = "";

static CTUI_WIDGET *build_terminal(const CTUI_WM_JSON *s, char *err,
                                   size_t cap) {
  CTUI_WM_TABSTRIP *ts = malloc(sizeof(*ts));
  *ts = ctui_wm_tabstrip_make();
  ts->rows = ctui_wm_json_int(ctui_wm_json_get(s, "rows"), ts->rows);
  if (ts->rows < 1) {
    snprintf(err, cap, "terminal: \"rows\" must be at least 1");
    free(ts);
    return NULL;
  }
  ts->shell = ctui_wm_json_str(ctui_wm_json_get(s, "shell"), NULL);
  ts->socket = strdup(ctui_wm_zone_socket(g_screen, g_zone));
  char zone[160];
  snprintf(zone, sizeof zone, "%s/%s", g_screen, g_zone);
  ts->zone = strdup(zone);
  ts->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), ts->fg);
  ts->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), ts->bg);
  ts->active_fg = ctui_wm_color(ctui_wm_json_get(s, "active_fg"),
                                ts->active_fg);
  ts->active_bg = ctui_wm_color(ctui_wm_json_get(s, "active_bg"),
                                ts->active_bg);
  CTUI_WIDGET *w = new_widget(ts, ctui_wm_tabstrip_render);
  ctui_wm_after_init(w, ctui_wm_tabstrip_setup);
  return w;
}

/* --- "notifications": the notification history (widgets/notelist.h) --- */

static CTUI_WIDGET *make_notelist(const CTUI_WM_JSON *s, int popup) {
  CTUI_WM_NOTELIST *nl = malloc(sizeof(*nl));
  *nl = ctui_wm_notelist_make(popup);
  nl->body_lines =
      ctui_wm_json_int(ctui_wm_json_get(s, "body_lines"), nl->body_lines);
  nl->max_lines =
      ctui_wm_json_int(ctui_wm_json_get(s, "max_lines"), nl->max_lines);
  if (nl->body_lines < 0) {
    nl->body_lines = 0;
  }
  if (nl->max_lines < 1) {
    nl->max_lines = 1;
  }
  nl->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), nl->fg);
  nl->meta_fg = ctui_wm_color(ctui_wm_json_get(s, "meta_fg"), nl->meta_fg);
  nl->button_fg = ctui_wm_color(ctui_wm_json_get(s, "button_fg"),
                                nl->button_fg);
  nl->button_bg = ctui_wm_color(ctui_wm_json_get(s, "button_bg"),
                                nl->button_bg);
  CTUI_WIDGET *w = new_widget(nl, ctui_wm_notelist_render);
  ctui_wm_after_init(w, ctui_wm_notelist_setup);
  return w;
}

static CTUI_WIDGET *build_notifications(const CTUI_WM_JSON *s, char *err,
                                        size_t cap) {
  (void)err;
  (void)cap;
  return make_notelist(s, 0);
}

/* --- "tray": the system tray (widgets/traybar.h) --- */

static CTUI_WIDGET *build_tray(const CTUI_WM_JSON *s, char *err, size_t cap) {
  CTUI_WM_TRAYBAR *tb = malloc(sizeof(*tb));
  *tb = ctui_wm_traybar_make();
  tb->max_width =
      ctui_wm_json_int(ctui_wm_json_get(s, "max_width"), tb->max_width);
  if (tb->max_width < 1) {
    snprintf(err, cap, "tray: \"max_width\" must be at least 1");
    free(tb);
    return NULL;
  }
  tb->show_passive = ctui_wm_json_bool(ctui_wm_json_get(s, "passive"), 0);
  tb->icons = ctui_wm_json_bool(ctui_wm_json_get(s, "icons"), tb->icons);
  tb->labels = ctui_wm_json_get(s, "labels");
  if (tb->labels && tb->labels->type != CTUI_WM_JSON_OBJECT) {
    snprintf(err, cap, "tray: \"labels\" must be {\"<item id>\": \"text\"}");
    free(tb);
    return NULL;
  }
  tb->align_right = strcmp(ctui_wm_json_str(ctui_wm_json_get(s, "align"),
                                            "left"),
                           "right") == 0;
  tb->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), tb->fg);
  tb->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), tb->bg);
  tb->attention_fg = ctui_wm_color(ctui_wm_json_get(s, "attention_fg"),
                                   tb->attention_fg);
  static char where[160];
  snprintf(where, sizeof where, "%s/%s", g_screen, g_zone);
  tb->zone = where;
  CTUI_WIDGET *w = new_widget(tb, ctui_wm_traybar_render);
  ctui_wm_after_init(w, ctui_wm_traybar_setup);
  return w;
}

/* --- "windowlist": KWin's taskbar windows (widgets/winlist.h) --- */

static CTUI_WIDGET *make_winlist(const CTUI_WM_JSON *s, int row_mode,
                                 char *err, size_t cap) {
  const char *name = row_mode ? "tasks" : "windowlist";
  CTUI_WM_WINLIST *wl = malloc(sizeof(*wl));
  *wl = ctui_wm_winlist_make(row_mode);
  const char *screen = ctui_wm_json_str(ctui_wm_json_get(s, "screen"), "all");
  wl->screen = strcmp(screen, "all") == 0    ? NULL
               : strcmp(screen, "this") == 0 ? g_screen
                                             : screen;
  const char *desktop =
      ctui_wm_json_str(ctui_wm_json_get(s, "desktop"), "current");
  if (strcmp(desktop, "current") != 0 && strcmp(desktop, "all") != 0) {
    snprintf(err, cap, "%s: \"desktop\" is \"current\" or \"all\"",
             name);
    free(wl);
    return NULL;
  }
  const char *label = ctui_wm_json_str(ctui_wm_json_get(s, "label"),
                                       "caption");
  if (strcmp(label, "caption") != 0 && strcmp(label, "class") != 0 &&
      strcmp(label, "icon") != 0) {
    snprintf(err, cap,
             "%s: \"label\" is \"caption\", \"class\" or \"icon\"", name);
    free(wl);
    return NULL;
  }
  wl->use_class = strcmp(label, "class") == 0;
  wl->icon_only = strcmp(label, "icon") == 0;
  wl->icons = ctui_wm_json_bool(ctui_wm_json_get(s, "icons"), wl->icons);
  wl->pinned = row_mode &&
               ctui_wm_json_bool(ctui_wm_json_get(s, "pinned"), wl->pinned);
  const CTUI_WM_JSON *max_width = ctui_wm_json_get(s, "max_width");
  wl->max_width = ctui_wm_json_int(max_width, wl->max_width);
  if (max_width && wl->max_width < 1) {
    snprintf(err, cap, "%s: \"max_width\" must be at least 1", name);
    free(wl);
    return NULL;
  }
  wl->all_desktops = strcmp(desktop, "all") == 0;
  wl->title = ctui_wm_json_str(ctui_wm_json_get(s, "title"), wl->title);
  wl->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), wl->fg);
  wl->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), wl->bg);
  wl->active_fg = ctui_wm_color(ctui_wm_json_get(s, "active_fg"),
                                wl->active_fg);
  wl->active_bg = ctui_wm_color(ctui_wm_json_get(s, "active_bg"),
                                wl->active_bg);
  wl->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), wl->dim_fg);
  wl->title_fg = ctui_wm_color(ctui_wm_json_get(s, "title_fg"), wl->title_fg);
  static char where[160];
  snprintf(where, sizeof where, "%s/%s", g_screen, g_zone);
  wl->zone = where;
  CTUI_WIDGET *w = new_widget(wl, ctui_wm_winlist_render);
  ctui_wm_after_init(w, ctui_wm_winlist_setup);
  return w;
}

static CTUI_WIDGET *build_windowlist(const CTUI_WM_JSON *s, char *err,
                                     size_t cap) {
  return make_winlist(s, 0, err, cap);
}

/* --- "media": MPRIS players (widgets/mediaview.h) --- */

static CTUI_WIDGET *build_media(const CTUI_WM_JSON *s, char *err,
                                size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_MEDIAVIEW *mv = malloc(sizeof(*mv));
  *mv = ctui_wm_mediaview_make();
  mv->empty = ctui_wm_json_str(ctui_wm_json_get(s, "empty"), mv->empty);
  mv->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), mv->fg);
  mv->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), mv->bg);
  mv->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), mv->dim_fg);
  mv->bar_fg = ctui_wm_color(ctui_wm_json_get(s, "bar_fg"), mv->bar_fg);
  mv->button_fg = ctui_wm_color(ctui_wm_json_get(s, "button_fg"),
                                mv->button_fg);
  CTUI_WIDGET *w = new_widget(mv, ctui_wm_mediaview_render);
  ctui_wm_after_init(w, ctui_wm_mediaview_setup);
  return w;
}

/* --- "clipboard": the clipboard history (widgets/clipview.h) --- */

static CTUI_WIDGET *make_clipview(const CTUI_WM_JSON *s, int popup) {
  CTUI_WM_CLIPVIEW *cv = malloc(sizeof(*cv));
  *cv = ctui_wm_clipview_make();
  cv->popup = popup;
  cv->title = ctui_wm_json_str(ctui_wm_json_get(s, "title"), cv->title);
  cv->empty = ctui_wm_json_str(ctui_wm_json_get(s, "empty"), cv->empty);
  cv->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), cv->fg);
  cv->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), cv->bg);
  cv->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), cv->dim_fg);
  cv->cur_fg = ctui_wm_color(ctui_wm_json_get(s, "cur_fg"), cv->cur_fg);
  cv->sel_fg = ctui_wm_color(ctui_wm_json_get(s, "sel_fg"), cv->sel_fg);
  cv->sel_bg = ctui_wm_color(ctui_wm_json_get(s, "sel_bg"), cv->sel_bg);
  CTUI_WIDGET *w = new_widget(cv, ctui_wm_clipview_render);
  ctui_wm_after_init(w, ctui_wm_clipview_setup);
  return w;
}

static CTUI_WIDGET *build_clipboard(const CTUI_WM_JSON *s, char *err,
                                    size_t cap) {
  (void)err;
  (void)cap;
  return make_clipview(s, 0);
}

/* --- "volume": audio devices and streams (widgets/volview.h) --- */

static CTUI_WIDGET *build_volume(const CTUI_WM_JSON *s, char *err,
                                 size_t cap) {
  CTUI_WM_VOLVIEW *vv = malloc(sizeof(*vv));
  *vv = ctui_wm_volview_make();
  const CTUI_WM_JSON *show = ctui_wm_json_get(s, "show");
  if (show) {
    int ok = show->type == CTUI_WM_JSON_ARRAY &&
             show->count <= CTUI_WM_VOLVIEW_MAX_SHOW;
    vv->show_count = 0;
    for (int i = 0; ok && i < show->count; i++) {
      const char *what = ctui_wm_json_str(&show->items[i], "");
      ok = strcmp(what, "output") == 0 || strcmp(what, "input") == 0 ||
           strcmp(what, "streams") == 0;
      vv->show[vv->show_count++] = what;
    }
    if (!ok) {
      snprintf(err, cap, "volume: \"show\" must list \"output\", "
                         "\"input\" and/or \"streams\"");
      free(vv);
      return NULL;
    }
  }
  vv->step = ctui_wm_json_int(ctui_wm_json_get(s, "step"), vv->step);
  vv->max = ctui_wm_json_int(ctui_wm_json_get(s, "max"), vv->max);
  if (vv->step < 1 || vv->max < 1) {
    snprintf(err, cap, "volume: \"step\" and \"max\" must be at least 1");
    free(vv);
    return NULL;
  }
  vv->empty = ctui_wm_json_str(ctui_wm_json_get(s, "empty"), vv->empty);
  vv->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), vv->fg);
  vv->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), vv->bg);
  vv->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), vv->dim_fg);
  vv->bar_fg = ctui_wm_color(ctui_wm_json_get(s, "bar_fg"), vv->bar_fg);
  vv->mute_fg = ctui_wm_color(ctui_wm_json_get(s, "mute_fg"), vv->mute_fg);
  CTUI_WIDGET *w = new_widget(vv, ctui_wm_volview_render);
  ctui_wm_after_init(w, ctui_wm_volview_setup);
  return w;
}

/* --- "network": NetworkManager (widgets/netview.h) --- */

static CTUI_WIDGET *build_network(const CTUI_WM_JSON *s, char *err,
                                  size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_NETVIEW *nv = malloc(sizeof(*nv));
  *nv = ctui_wm_netview_make();
  nv->empty = ctui_wm_json_str(ctui_wm_json_get(s, "empty"), nv->empty);
  nv->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), nv->fg);
  nv->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), nv->bg);
  nv->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), nv->dim_fg);
  nv->good_fg = ctui_wm_color(ctui_wm_json_get(s, "good_fg"), nv->good_fg);
  nv->warn_fg = ctui_wm_color(ctui_wm_json_get(s, "warn_fg"), nv->warn_fg);
  nv->bad_fg = ctui_wm_color(ctui_wm_json_get(s, "bad_fg"), nv->bad_fg);
  CTUI_WIDGET *w = new_widget(nv, ctui_wm_netview_render);
  ctui_wm_after_init(w, ctui_wm_netview_setup);
  return w;
}

/* --- "battery": UPower and power profiles (widgets/batview.h) --- */

static CTUI_WIDGET *build_battery(const CTUI_WM_JSON *s, char *err,
                                  size_t cap) {
  CTUI_WM_BATVIEW *bv = malloc(sizeof(*bv));
  *bv = ctui_wm_batview_make();
  bv->empty = ctui_wm_json_str(ctui_wm_json_get(s, "empty"), bv->empty);
  bv->step = ctui_wm_json_int(ctui_wm_json_get(s, "step"), bv->step);
  if (bv->step < 1) {
    snprintf(err, cap, "battery: \"step\" must be at least 1");
    free(bv);
    return NULL;
  }
  bv->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), bv->fg);
  bv->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), bv->bg);
  bv->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), bv->dim_fg);
  bv->good_fg = ctui_wm_color(ctui_wm_json_get(s, "good_fg"), bv->good_fg);
  bv->warn_fg = ctui_wm_color(ctui_wm_json_get(s, "warn_fg"), bv->warn_fg);
  bv->bad_fg = ctui_wm_color(ctui_wm_json_get(s, "bad_fg"), bv->bad_fg);
  static char where[160];
  snprintf(where, sizeof where, "%s/%s", g_screen, g_zone);
  bv->zone = where;
  CTUI_WIDGET *w = new_widget(bv, ctui_wm_batview_render);
  ctui_wm_after_init(w, ctui_wm_batview_setup);
  return w;
}

/* --- "bluetooth": bluez (widgets/btview.h) --- */

static CTUI_WIDGET *build_bluetooth(const CTUI_WM_JSON *s, char *err,
                                    size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_BTVIEW *bv = malloc(sizeof(*bv));
  *bv = ctui_wm_btview_make();
  bv->empty = ctui_wm_json_str(ctui_wm_json_get(s, "empty"), bv->empty);
  bv->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), bv->fg);
  bv->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), bv->bg);
  bv->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), bv->dim_fg);
  bv->good_fg = ctui_wm_color(ctui_wm_json_get(s, "good_fg"), bv->good_fg);
  bv->warn_fg = ctui_wm_color(ctui_wm_json_get(s, "warn_fg"), bv->warn_fg);
  CTUI_WIDGET *w = new_widget(bv, ctui_wm_btview_render);
  ctui_wm_after_init(w, ctui_wm_btview_setup);
  return w;
}

/* --- "devices": UDisks2 (widgets/devview.h) --- */

static CTUI_WIDGET *build_devices(const CTUI_WM_JSON *s, char *err,
                                  size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_DEVVIEW *dv = malloc(sizeof(*dv));
  *dv = ctui_wm_devview_make();
  dv->empty = ctui_wm_json_str(ctui_wm_json_get(s, "empty"), dv->empty);
  dv->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), dv->fg);
  dv->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), dv->bg);
  dv->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), dv->dim_fg);
  dv->good_fg = ctui_wm_color(ctui_wm_json_get(s, "good_fg"), dv->good_fg);
  dv->warn_fg = ctui_wm_color(ctui_wm_json_get(s, "warn_fg"), dv->warn_fg);
  dv->bad_fg = ctui_wm_color(ctui_wm_json_get(s, "bad_fg"), dv->bad_fg);
  CTUI_WIDGET *w = new_widget(dv, ctui_wm_devview_render);
  ctui_wm_after_init(w, ctui_wm_devview_setup);
  return w;
}

/* --- "weather": open-meteo via a curl child (widgets/weather.h) --- */

static CTUI_WIDGET *build_weather(const CTUI_WM_JSON *s, char *err,
                                  size_t cap) {
  CTUI_WM_WEATHER *w = malloc(sizeof(*w));
  *w = ctui_wm_weather_make();
  w->location = ctui_wm_json_str(ctui_wm_json_get(s, "location"), NULL);
  w->title = ctui_wm_json_str(ctui_wm_json_get(s, "title"), NULL);
  const CTUI_WM_JSON *lat = ctui_wm_json_get(s, "lat");
  const CTUI_WM_JSON *lon = ctui_wm_json_get(s, "lon");
  w->have_coords = lat && lat->type == CTUI_WM_JSON_NUMBER && lon &&
                   lon->type == CTUI_WM_JSON_NUMBER;
  w->lat = ctui_wm_json_num(lat, 0);
  w->lon = ctui_wm_json_num(lon, 0);
  if (!w->have_coords && (!w->location || !w->location[0])) {
    snprintf(err, cap, "weather: needs a \"location\" or \"lat\"/\"lon\"");
    free(w);
    return NULL;
  }
  const char *units = ctui_wm_json_str(ctui_wm_json_get(s, "units"), "metric");
  if (strcmp(units, "metric") != 0 && strcmp(units, "imperial") != 0) {
    snprintf(err, cap, "weather: \"units\" is \"metric\" or \"imperial\"");
    free(w);
    return NULL;
  }
  w->imperial = strcmp(units, "imperial") == 0;
  w->days = ctui_wm_json_int(ctui_wm_json_get(s, "days"), w->days);
  if (w->days < 0 || w->days > CTUI_WM_WEATHER_MAX_DAYS) {
    snprintf(err, cap, "weather: \"days\" goes from 0 to %d",
             CTUI_WM_WEATHER_MAX_DAYS);
    free(w);
    return NULL;
  }
  w->refresh_min =
      ctui_wm_json_int(ctui_wm_json_get(s, "refresh"), w->refresh_min);
  if (w->refresh_min < 5) {
    snprintf(err, cap, "weather: \"refresh\" is at least 5 (minutes)");
    free(w);
    return NULL;
  }
  const char *graph = ctui_wm_json_str(ctui_wm_json_get(s, "graph"), "text");
  if (strcmp(graph, "text") != 0 && strcmp(graph, "pixels") != 0) {
    snprintf(err, cap, "weather: \"graph\" is \"text\" or \"pixels\"");
    free(w);
    return NULL;
  }
  w->pixels = strcmp(graph, "pixels") == 0;
  w->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), w->fg);
  w->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), w->bg);
  w->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), w->dim_fg);
  CTUI_WIDGET *widget = new_widget(w, ctui_wm_weather_render);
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

static CTUI_WIDGET *build_art(const CTUI_WM_JSON *s, char *err, size_t cap) {
  const char *image = ctui_wm_json_str(ctui_wm_json_get(s, "image"), NULL);
  const char *file = ctui_wm_json_str(ctui_wm_json_get(s, "file"), NULL);
  const char *text = ctui_wm_json_str(ctui_wm_json_get(s, "text"), NULL);
  if ((image != NULL) + (file != NULL) + (text != NULL) != 1) {
    snprintf(err, cap, "art: give one of \"image\", \"file\" or \"text\"");
    return NULL;
  }
  CTUI_WM_ART *art = calloc(1, sizeof(*art));
  art->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), CTUI_COLOR_DEFAULT);
  art->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), CTUI_COLOR_DEFAULT);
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
      art->image_id = ctui_wm_icon_enabled() ? ctui_wm_art_next_id() : 0;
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
  return new_widget(art, ctui_wm_art_render);
}

/* --- "tasks": the same windows as a dock row --- */

static CTUI_WIDGET *build_tasks(const CTUI_WM_JSON *s, char *err,
                                size_t cap) {
  return make_winlist(s, 1, err, cap);
}

static const struct {
  const char *name;
  CTUI_WM_BUILDER build;
} g_builders[] = {
    {"notifications", build_notifications}, {"tray", build_tray},
    {"windowlist", build_windowlist}, {"tasks", build_tasks},
    {"media", build_media},           {"volume", build_volume},
    {"network", build_network},       {"weather", build_weather},
    {"battery", build_battery},       {"bluetooth", build_bluetooth},
    {"devices", build_devices},       {"clipboard", build_clipboard},
    {"art", build_art},
    {"text", build_text},     {"label", build_label},
    {"clock", build_clock},   {"column", build_column},
    {"row", build_row},       {"terminal", build_terminal},
};

/* --- widget popups: a click on a one-row widget shows it in full --- */

/* the content objects built so far in this zone: the next one's index for
 * ctui_wm_content_nth() */
static int g_build_count = 0;

/* widgets that pop up their full form when clicked in one row */
static const char *const POPUP_WIDGETS[] = {"network", "battery",
                                            "bluetooth", "devices"};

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
  snprintf(where, sizeof where, "%s/%s", g_screen, g_zone);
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
  for (size_t i = 0; i < sizeof g_builders / sizeof *g_builders; i++) {
    if (strcmp(name, g_builders[i].name) == 0) {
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
  const CTUI_WM_PLUGIN *p =
      ctui_wm_plugin_load(name, g_cfg ? g_cfg : &empty, why, sizeof why);
  if (!p || !p->widget) {
    snprintf(err, cap, "unknown widget \"%s\" (%s)", name,
             p ? "its plugin has no widget" : why);
    return NULL;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - building \"%s\" (plugin) @ tick %d\n",
            name, ctui_tick_advance());
  CTUI_WIDGET *w = p->widget(s, err, cap);
  if (w && g_bad_color[0]) {
    snprintf(err, cap, "%s: unknown color \"%s\"", name, g_bad_color);
    w = NULL;
  }
  g_bad_color[0] = '\0';
  return w;
}

/* whether content uses a plugin widget anywhere: those may draw kitty
 * pixels, so the zone negotiates kitty graphics for them */
static int uses_plugin(const CTUI_WM_JSON *v) {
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
      if (uses_plugin(&v->items[i])) {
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
  for (size_t i = 0; i < sizeof g_builders / sizeof *g_builders; i++) {
    if (strcmp(name, g_builders[i].name) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:ZONE] - building \"%s\" @ tick %d\n", name,
                ctui_tick_advance());
      CTUI_WIDGET *w = g_builders[i].build(content, err, err_cap);
      if (w && g_bad_color[0]) {
        snprintf(err, err_cap,
                 "%s: unknown color \"%s\" (default, black, red, green, "
                 "yellow, blue, magenta, cyan, white)",
                 name, g_bad_color);
        w = NULL; /* leaked: the zone only shows the error from here on */
      }
      g_bad_color[0] = '\0';
      if (w) {
        add_opener(w, name, index);
      }
      return w;
    }
  }
  return build_plugin(name, content, err, err_cap);
}

/* --- a screen's backdrop (widgets/backdrop.h) --- */

/* the kitty's color8 (bright black), for the border lines: -1 if it can't
 * be asked. get-colors answers with `kitten @ get-colors`'s text, one
 * "name #rrggbb" per line. */
static int kitty_color8(unsigned char rgb[3]) {
  CTUI_WM_KITTY k;
  CTUI_WM_JSON *data = NULL;
  if (ctui_wm_kitty_from_env(&k) != 0 ||
      ctui_wm_kitty_call(&k, "get-colors", NULL, &data) != 0) {
    return -1;
  }
  int found = -1;
  const char *text = ctui_wm_json_str(data, "");
  for (const char *line = text; found != 0 && *line;) {
    char hex[16];
    if (sscanf(line, "color8 %15s", hex) == 1) {
      found = ctui_wm_backdrop_parse_rgb(hex, rgb);
    }
    const char *nl = strchr(line, '\n');
    line = nl ? nl + 1 : line + strlen(line);
  }
  ctui_wm_json_free(data);
  return found;
}

/* its zone rects come from the supervisor too (hub role
 * "backdrop:SCREEN"): the running layout, which the layout editor may have
 * changed since the config was read. One backdrop per process */
static struct {
  CTUI_WM_BACKDROP *bd;
  int gap, borders;
  char role[80];
  CTUI_WM_HUBCONN conn;
} g_backdrop;

static int backdrop_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
  (void)conn;
  static CTUI_WM_LAYOUT_STATE st;
  CTUI_WM_BACKDROP *bd = g_backdrop.bd;
  if (!msg || !g_backdrop.borders ||
      ctui_wm_layout_state_read(msg, &st) != 0) {
    return 0;
  }
  CTUI_WM_RECT rects[CTUI_WM_LAYOUT_MAX_ZONES];
  for (int i = 0; i < st.count; i++) {
    const CTUI_WM_LZONE *z = &st.zones[i];
    rects[i] = (CTUI_WM_RECT){z->x, z->y, z->w, z->h};
  }
  CTUI_WM_BD_LINE lines[CTUI_WM_BD_MAX_LINES];
  int n = ctui_wm_backdrop_lines(rects, st.count, g_backdrop.gap, lines,
                                 CTUI_WM_BD_MAX_LINES);
  int same = n == bd->line_count;
  for (int i = 0; same && i < n; i++) {
    const CTUI_WM_BD_LINE *a = &lines[i], *b = &bd->lines[i];
    same = a->x0 == b->x0 && a->y0 == b->y0 && a->x1 == b->x1 &&
           a->y1 == b->y1;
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
  g_backdrop.conn = (CTUI_WM_HUBCONN){.role = g_backdrop.role,
                                      .widget = self,
                                      .on_message = backdrop_message};
  ctui_wm_hubconn_start(&g_backdrop.conn);
}

static CTUI_WIDGET *build_backdrop(const CTUI_WM_CONFIG *cfg,
                                   const char *screen,
                                   const CTUI_WM_ZONE *zone, char *err,
                                   size_t cap) {
  const CTUI_WM_JSON *s = zone->content;
  const CTUI_WM_SCREEN *scr = NULL;
  for (int i = 0; i < cfg->screen_count && !scr; i++) {
    scr = strcmp(cfg->screens[i].name, screen) == 0 ? &cfg->screens[i] : NULL;
  }
  CTUI_WM_BACKDROP *bd = calloc(1, sizeof(*bd));
  bd->width = ctui_wm_json_int(ctui_wm_json_get(s, "width"), 1);
  int gap = ctui_wm_json_int(ctui_wm_json_get(s, "gap"), 64);
  const char *color = ctui_wm_json_str(ctui_wm_json_get(s, "color"), NULL);
  if (bd->width < 1 || gap < 0 ||
      (color && ctui_wm_backdrop_parse_rgb(color, bd->rgb) != 0)) {
    snprintf(err, cap, "backdrop: \"color\" is \"#rrggbb\", \"width\" "
                       "at least 1 (px), \"gap\" not negative");
    free(bd);
    return NULL;
  }
  if (!color && kitty_color8(bd->rgb) != 0) {
    bd->rgb[0] = bd->rgb[1] = bd->rgb[2] = 0x55;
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
  if (scr && w && h &&
      ctui_wm_json_bool(ctui_wm_json_get(s, "borders"), 1)) {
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
  g_backdrop.bd = bd;
  g_backdrop.gap = gap;
  g_backdrop.borders = ctui_wm_json_bool(ctui_wm_json_get(s, "borders"), 1);
  snprintf(g_backdrop.role, sizeof g_backdrop.role, "backdrop:%s", screen);
  CTUI_WIDGET *self = new_widget(bd, ctui_wm_backdrop_render);
  ctui_wm_after_init(self, backdrop_setup);
  return self;
}

/* --- the zone app --- */

/* the root always fills the whole panel; whatever layout it came with
 * (a split's ctui_split_layout) runs after, against that geometry */
static void (*g_root_inner_layout)(CTUI_WIDGET *, CTUI_COMPOSITOR *);

static void root_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
  if (g_root_inner_layout) {
    g_root_inner_layout(self, comp);
  }
}

/* ESC is an ordinary key in a zone (quit_on_esc = 0); ctrl+c still ends a
 * standalone dev run -- under the supervisor that's just a restart */
static int handle_ctrl_c(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
  }
  return 0;
}

/* SIGUSR2 (the supervisor, after it re-exec'd into a new build): quit, so
 * main() can re-exec us in place. Only zones listen (g_reexec.on): popups
 * are short-lived. The handler just wakes the loop through a pipe */
static struct {
  int on, wanted;
  int pipe[2];
} g_reexec = {.pipe = {-1, -1}};

static void on_sigusr2(int sig) {
  (void)sig;
  if (g_reexec.pipe[1] >= 0) {
    (void)!write(g_reexec.pipe[1], "", 1);
  }
}

static int handle_reexec(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  char buf[16];
  while (read(g_reexec.pipe[0], buf, sizeof buf) > 0) {
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - %s/%s: re-exec asked for @ tick %d\n",
            g_screen, g_zone, ctui_tick_advance());
  g_reexec.wanted = 1;
  ctui_app_quit();
  return 1;
}

static void reexec_listen(CTUI_WIDGET *root) {
  if (pipe(g_reexec.pipe) != 0) {
    return;
  }
  for (int i = 0; i < 2; i++) {
    fcntl(g_reexec.pipe[i], F_SETFD, FD_CLOEXEC);
    fcntl(g_reexec.pipe[i], F_SETFL, O_NONBLOCK);
  }
  struct sigaction sa = {.sa_handler = on_sigusr2};
  sigemptyset(&sa.sa_mask);
  sigaction(SIGUSR2, &sa, NULL);
  ctui_io_watch(g_reexec.pipe[0], CTUI_IO_READ, root, handle_reexec);
}

int ctui_wm_zone_reexec_wanted(void) { return g_reexec.wanted; }

/* runs root as the whole app until quit/EOF */
static int run_root(CTUI_WIDGET *root) {
  g_root_inner_layout = root->layout;
  root->layout = root_layout;

  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *scr = ctui_screen_create(rows, cols);
  CTUI_WIDGET *widgets[] = {root};
  CTUI_APP app;
  if (ctui_app_init(&app, widgets, 1, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-wm: failed to init app\n");
    return 1;
  }
  app.quit_on_esc = 0;
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, root, handle_ctrl_c);
  if (g_reexec.on) {
    reexec_listen(root);
  }
  for (int i = 0; i < g_setup_count; i++) {
    g_setups[i].setup(g_setups[i].widget);
  }

  ctui_app_run(&app, scr, 0);

  ctui_app_free(&app);
  ctui_screen_free(scr);
  ctui_shutdown();
  return 0;
}

int ctui_wm_zone_run(const CTUI_WM_CONFIG *cfg, const char *screen,
                     const char *zone, int verbosity) {
  const CTUI_WM_ZONE *z = ctui_wm_config_find(cfg, screen, zone);
  /* text stays truecolor; kitty graphics only for a plugin widget's
   * pixels (the icons are placeholders, fine in either) */
  CTUI_GFX_MODE mode = z && !z->backdrop && uses_plugin(z->content)
                           ? CTUI_GFX_KITTY
                           : CTUI_GFX_TRUECOLOR;
  if (ctui_init(verbosity, &mode) != 0) {
    fprintf(stderr, "ctui-wm: failed to init terminal\n");
    return 1;
  }
  g_kitty = mode == CTUI_GFX_KITTY;
  g_cfg = cfg;
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting %s/%s @ tick %d\n", screen,
            zone, ctui_tick_advance());
  /* icons are kitty images (widgets/icon.h); the text stays truecolor */
  ctui_wm_icon_enable((ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);

  static char err[512];
  g_screen = screen;
  g_zone = zone;
  g_build_count = g_opener_count = 0;
  CTUI_WIDGET *root = NULL;
  if (!z) {
    snprintf(err, sizeof err, "ctui-wm: no zone \"%s/%s\" in the config",
             screen, zone);
  } else if (z->backdrop) {
    root = build_backdrop(cfg, screen, z, err, sizeof err);
  } else {
    root = ctui_wm_build(z->content, err, sizeof err);
  }
  if (!root) {
    ctui_logf(E_ERR, "[CTUI_WM:ZONE] - %s/%s: %s\n", screen, zone, err);
    g_setup_count = 0;
    root = make_text(err, CTUI_COLOR_RED, CTUI_COLOR_DEFAULT, 0);
  }
  g_reexec.on = 1;
  return run_root(root);
}

int ctui_wm_zone_check(const CTUI_WM_CONFIG *cfg, const char *screen,
                       const char *zone, char *err, size_t err_cap) {
  g_screen = screen;
  g_zone = zone;
  g_cfg = cfg;
  g_build_count = g_opener_count = 0;
  const CTUI_WM_ZONE *z = ctui_wm_config_find(cfg, screen, zone);
  if (!z) {
    snprintf(err, err_cap, "no zone \"%s/%s\" in the config", screen, zone);
    return -1;
  }
  /* a backdrop asks kitty and the outputs while building: skipped */
  CTUI_WIDGET *root = z->backdrop ? NULL : ctui_wm_build(z->content, err,
                                                         err_cap);
  g_setup_count = 0; /* nothing runs: the tree is only looked at */
  return z->backdrop || root ? 0 : -1;
}

/* --- overlays: popups, the OSD, the tray menu --- */

/* an overlay asks for kitty's graphics tier (its frame's stroke is a kitty
 * image), falling back to the best the terminal has */
static int overlay_init(int verbosity) {
  CTUI_GFX_MODE mode = CTUI_GFX_KITTY;
  if (ctui_init(verbosity, &mode) != 0) {
    fprintf(stderr, "ctui-wm: failed to init terminal\n");
    return 1;
  }
  g_kitty = mode == CTUI_GFX_KITTY;
  return 0;
}

int ctui_wm_layout_editor_run(const CTUI_WM_CONFIG *cfg, const char *screen,
                              int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the layout editor on %s @ tick "
            "%d\n", screen, ctui_tick_advance());
  /* its lines are kitty images, like the backdrop's */
  ctui_wm_icon_enable((ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);
  g_screen = screen;
  g_zone = "layout";
  g_cfg = cfg;
  return run_root(ctui_wm_layoutview_new(cfg, screen));
}

/* runs content framed (widgets/frame.h) unless "popups" says "border":
 * false; bg is the overlay's own "bg" in settings, under the padding */
static int run_overlay(const CTUI_WM_CONFIG *cfg, CTUI_WIDGET *content,
                       const CTUI_WM_JSON *settings) {
  const CTUI_WM_POPUPS_CFG *pc = &cfg->popups;
  if (!pc->border) {
    return run_root(content);
  }
  unsigned char rgb[3];
  if (pc->has_rgb) {
    memcpy(rgb, pc->rgb, sizeof rgb);
  } else if (kitty_color8(rgb) != 0) {
    rgb[0] = rgb[1] = rgb[2] = 0x55;
  }
  unsigned char bg =
      ctui_wm_color(ctui_wm_json_get(settings, "bg"), CTUI_COLOR_DEFAULT);
  return run_root(ctui_wm_frame_wrap(content, rgb, pc->rounded, bg));
}

/* the widget popup's frame (one per process): a one-child split around
 * the widget, plus what makes it a popup -- Esc or losing the focus
 * closes it, and so does the supervisor (a second click on the widget) */
static struct {
  char key[200]; /* SCREEN/ZONE/N, as the supervisor knows it */
  CTUI_WM_HUBCONN conn;
} g_wpopup;

static void wpopup_close(const char *why) {
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - widget popup closing (%s) @ tick %d\n",
            why, ctui_tick_advance());
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"cmd\":\"widget_popup\",\"action\":"
                         "\"closing\",\"key\":");
  ctui_wm_json_quote(&b, g_wpopup.key);
  ctui_wm_buf_add(&b, "}", 1);
  ctui_wm_hubconn_send(&g_wpopup.conn, b.s);
  free(b.s);
  ctui_app_quit();
}

static int wpopup_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (kp->type == CTUI_KEY_ESC) {
    wpopup_close("esc");
    return 1;
  }
  return 0;
}

static int wpopup_focus(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  CTUI_FOCUS_EVENT_DATA *f = ev->event_data;
  if (!f->focused) {
    wpopup_close("focus lost");
  }
  return 0;
}

static int wpopup_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
  (void)conn;
  if (!msg || ctui_wm_json_get(msg, "widget_popup_close")) {
    ctui_app_quit(); /* closed by the supervisor, or it's gone */
  }
  return 0;
}

static void wpopup_setup(CTUI_WIDGET *self) {
  g_wpopup.conn = (CTUI_WM_HUBCONN){
      .role = "widgetpopup", .widget = self, .on_message = wpopup_message};
  ctui_focus_enable();
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, wpopup_key);
  ctui_event_register("input", CTUI_FOCUS_EVENT, self, wpopup_focus);
  ctui_wm_hubconn_start(&g_wpopup.conn);
  if (!ctui_wm_hubconn_connected(&g_wpopup.conn)) {
    ctui_app_quit();
  }
}

int ctui_wm_widget_popup_run(const CTUI_WM_CONFIG *cfg, const char *screen,
                             const char *zone, int index, const char *named,
                             int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the widget popup %s/%s/%d @ "
            "tick %d\n", screen, zone, index, ctui_tick_advance());
  ctui_wm_icon_enable((ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);
  g_screen = screen;
  g_zone = zone;
  g_cfg = cfg;
  const CTUI_WM_ZONE *z = ctui_wm_config_find(cfg, screen, zone);
  const CTUI_WM_JSON *content =
      z && !z->backdrop && !named ? ctui_wm_content_nth(z->content, index)
                                  : NULL;
  static char err[512];
  static CTUI_WM_JSON *made; /* a named one's content, for the process */
  if (named) {
    size_t n = strcspn(named, "=");
    CTUI_WM_BUF b = {0};
    ctui_wm_buf_printf(&b, "{\"widget\":\"%.*s\",\"arg\":", (int)n, named);
    ctui_wm_json_quote(&b, named[n] ? named + n + 1 : "");
    ctui_wm_buf_add(&b, "}", 1);
    made = ctui_wm_json_parse(b.s, err, sizeof err);
    free(b.s);
    content = made;
  }
  CTUI_WIDGET *child = NULL;
  if (!content) {
    snprintf(err, sizeof err, "ctui-wm: no widget %s/%s/%d in the config",
             screen, zone, index);
  } else {
    child = ctui_wm_build(content, err, sizeof err);
  }
  if (!child) {
    g_setup_count = 0;
    child = make_text(err, CTUI_COLOR_RED, CTUI_COLOR_DEFAULT, 0);
  }
  if (named) {
    snprintf(g_wpopup.key, sizeof g_wpopup.key, "%s/%s/%s", screen, zone,
             named);
  } else {
    snprintf(g_wpopup.key, sizeof g_wpopup.key, "%s/%s/%d", screen, zone,
             index);
  }
  CTUI_WIDGET **kids = calloc(1, sizeof(*kids));
  int *weights = calloc(1, sizeof(*weights));
  kids[0] = child;
  weights[0] = 100;
  CTUI_SPLIT *split = malloc(sizeof(*split));
  *split = (CTUI_SPLIT){
      .mode = CTUI_SPLIT_V, .children = kids, .count = 1, .weights = weights};
  CTUI_WIDGET *w = new_widget(split, ctui_split_render);
  w->layout = ctui_split_layout;
  ctui_wm_after_init(w, wpopup_setup);
  return run_overlay(cfg, w, content);
}

int ctui_wm_shot_popup_run(const CTUI_WM_CONFIG *cfg, const char *file,
                           int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the shot popup on %s @ tick "
            "%d\n", file, ctui_tick_advance());
  g_screen = "shot";
  g_zone = "popup";
  g_cfg = cfg;
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"widget\":\"shot\",\"file\":");
  ctui_wm_json_quote(&b, file);
  ctui_wm_buf_add(&b, "}", 1);
  static char err[512];
  CTUI_WM_JSON *content = ctui_wm_json_parse(b.s, err, sizeof err);
  free(b.s);
  CTUI_WIDGET *w = content ? ctui_wm_build(content, err, sizeof err) : NULL;
  if (!w) {
    g_setup_count = 0;
    w = make_text(err, CTUI_COLOR_RED, CTUI_COLOR_DEFAULT, 0);
  }
  int rc = run_root(w);
  ctui_wm_json_free(content);
  return rc;
}

int ctui_wm_popup_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the popup @ tick %d\n",
            ctui_tick_advance());
  ctui_wm_icon_enable((ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);
  CTUI_WIDGET *w = make_notelist(cfg->notifications.settings, 1);
  ((CTUI_WM_NOTELIST *)w->widget_data)->frame_lines = cfg->popups.rows;
  return run_overlay(cfg, w, cfg->notifications.settings);
}

int ctui_wm_osd_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the OSD @ tick %d\n",
            ctui_tick_advance());
  const CTUI_WM_JSON *s = cfg->osd.settings;
  CTUI_WM_OSDVIEW *ov = malloc(sizeof(*ov));
  *ov = ctui_wm_osdview_make();
  ov->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), ov->fg);
  ov->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), ov->bg);
  ov->bar_fg = ctui_wm_color(ctui_wm_json_get(s, "bar_fg"), ov->bar_fg);
  ov->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), ov->dim_fg);
  CTUI_WIDGET *w = new_widget(ov, ctui_wm_osdview_render);
  ctui_wm_after_init(w, ctui_wm_osdview_setup);
  return run_overlay(cfg, w, s);
}

int ctui_wm_menu_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the tray menu @ tick %d\n",
            ctui_tick_advance());
  ctui_wm_icon_enable((ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);
  const CTUI_WM_JSON *s = cfg->tray_menu;
  CTUI_WM_MENUVIEW *mv = malloc(sizeof(*mv));
  *mv = ctui_wm_menuview_make();
  mv->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), mv->fg);
  mv->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), mv->bg);
  mv->sel_fg = ctui_wm_color(ctui_wm_json_get(s, "sel_fg"), mv->sel_fg);
  mv->sel_bg = ctui_wm_color(ctui_wm_json_get(s, "sel_bg"), mv->sel_bg);
  mv->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), mv->dim_fg);
  mv->frame_lines = cfg->popups.rows;
  CTUI_WIDGET *w = new_widget(mv, ctui_wm_menuview_render);
  ctui_wm_after_init(w, ctui_wm_menuview_setup);
  return run_overlay(cfg, w, s);
}

int ctui_wm_clippopup_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the clipboard popup @ tick %d\n",
            ctui_tick_advance());
  const CTUI_WM_JSON *s = cfg->clipboard.settings;
  /* the popup's colors live under "popup", falling back to the top level */
  const CTUI_WM_JSON *p = ctui_wm_json_get(s, "popup");
  return run_overlay(cfg, make_clipview(p ? p : s, 1), p ? p : s);
}

int ctui_wm_launcher_popup_run(const CTUI_WM_CONFIG *cfg, int verbosity) {
  if (overlay_init(verbosity) != 0) {
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting the launcher popup @ tick %d\n",
            ctui_tick_advance());
  ctui_wm_icon_enable((ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);
  const CTUI_WM_JSON *s = cfg->launcher.settings;
  /* the colors live under "popup", falling back to the top level */
  const CTUI_WM_JSON *p = ctui_wm_json_get(s, "popup");
  s = p ? p : s;
  CTUI_WM_LAUNCHVIEW *lv = malloc(sizeof(*lv));
  *lv = ctui_wm_launchview_make();
  lv->pinned = cfg->launcher.pinned;
  lv->hints = ctui_wm_json_bool(ctui_wm_json_get(s, "hints"), lv->hints);
  lv->use_zsh = ctui_wm_json_bool(
      ctui_wm_json_get(cfg->launcher.settings, "zsh"), lv->use_zsh);
  lv->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), lv->fg);
  lv->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), lv->bg);
  lv->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), lv->dim_fg);
  lv->sel_fg = ctui_wm_color(ctui_wm_json_get(s, "sel_fg"), lv->sel_fg);
  lv->sel_bg = ctui_wm_color(ctui_wm_json_get(s, "sel_bg"), lv->sel_bg);
  lv->prompt_fg =
      ctui_wm_color(ctui_wm_json_get(s, "prompt_fg"), lv->prompt_fg);
  CTUI_WIDGET *w = new_widget(lv, ctui_wm_launchview_render);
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
  const CTUI_WM_JSON *s = cfg->agents.settings;
  CTUI_WM_PROMPTVIEW *pv = malloc(sizeof(*pv));
  *pv = ctui_wm_promptview_make();
  pv->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), pv->fg);
  pv->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), pv->bg);
  pv->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), pv->dim_fg);
  pv->title_fg = ctui_wm_color(ctui_wm_json_get(s, "title_fg"), pv->title_fg);
  pv->error_fg = ctui_wm_color(ctui_wm_json_get(s, "error_fg"), pv->error_fg);
  pv->sel_fg = ctui_wm_color(ctui_wm_json_get(s, "sel_fg"), pv->sel_fg);
  pv->sel_bg = ctui_wm_color(ctui_wm_json_get(s, "sel_bg"), pv->sel_bg);
  pv->max_lines = cfg->agents.max_lines;
  pv->frame_lines = cfg->popups.rows;
  pv->panel_lines = cfg->agents.lines + cfg->popups.rows;
  CTUI_WIDGET *w = new_widget(pv, ctui_wm_promptview_render);
  ctui_wm_after_init(w, ctui_wm_promptview_setup);
  int rc = run_overlay(cfg, w, s);
  ctui_wm_promptview_wipe(pv);
  return rc;
}

/* the Alt+Tab switcher: a "windowlist" of the windows the WM cycles through,
 * most recent first, the selected one highlighted as the active one. It
 * never has the keyboard (the WM's bindings drive it); the supervisor
 * sends each change and closes it */
static int switcher_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
  if (!msg || ctui_wm_json_get(msg, "switcher_close")) {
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
  ctui_wm_icon_enable((ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);
  const CTUI_WM_JSON *s = ctui_wm_json_get(cfg->wm, "switcher");
  CTUI_WM_WINLIST *wl = malloc(sizeof(*wl));
  *wl = ctui_wm_winlist_make(0);
  wl->title = NULL;
  wl->pinned = 0;
  wl->follow = 1;
  wl->fg = ctui_wm_color(ctui_wm_json_get(s, "fg"), wl->fg);
  wl->bg = ctui_wm_color(ctui_wm_json_get(s, "bg"), wl->bg);
  wl->active_fg = ctui_wm_color(ctui_wm_json_get(s, "sel_fg"), wl->active_fg);
  wl->active_bg = ctui_wm_color(ctui_wm_json_get(s, "sel_bg"), wl->active_bg);
  wl->dim_fg = ctui_wm_color(ctui_wm_json_get(s, "dim_fg"), wl->dim_fg);
  CTUI_WIDGET *w = new_widget(wl, ctui_wm_winlist_render);
  ctui_wm_after_init(w, switcher_setup);
  return run_overlay(cfg, w, s);
}
