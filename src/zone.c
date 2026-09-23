/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "zone.h"

#include "widgets/clock.h"
#include "widgets/label.h"
#include "widgets/tabstrip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned char ctui_wm_color(const CTUI_WM_JSON *v, unsigned char fallback) {
  static const struct {
    const char *name;
    unsigned char color;
  } colors[] = {{"default", CTUI_COLOR_DEFAULT}, {"black", CTUI_COLOR_BLACK},
                {"red", CTUI_COLOR_RED},         {"green", CTUI_COLOR_GREEN},
                {"yellow", CTUI_COLOR_YELLOW},   {"blue", CTUI_COLOR_BLUE},
                {"magenta", CTUI_COLOR_MAGENTA}, {"cyan", CTUI_COLOR_CYAN},
                {"white", CTUI_COLOR_WHITE}};
  const char *name = ctui_wm_json_str(v, NULL);
  for (size_t i = 0; name && i < sizeof colors / sizeof *colors; i++) {
    if (strcmp(name, colors[i].name) == 0) {
      return colors[i].color;
    }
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

static void text_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_TEXT *t = self->widget_data;
  const char *p = t->text;
  int row = 0;
  while (*p && row < self->h) {
    size_t line_len = strcspn(p, "\n");
    char line[line_len + 1];
    memcpy(line, p, line_len);
    line[line_len] = '\0';

    const char *q = line;
    do {
      size_t take = ctui_utf8_prefix(q, self->w, NULL);
      if (take < strlen(q)) {
        /* wrap at the last space that fits, if there is one */
        size_t sp = take;
        while (sp > 0 && q[sp] != ' ') {
          sp--;
        }
        if (sp > 0) {
          take = sp;
        }
        if (take == 0) {
          /* a glyph wider than the whole widget: skip it, don't spin */
          uint32_t cp;
          take = (size_t)ctui_utf8_decode(q, &cp);
        }
      }
      char chunk[take + 1];
      memcpy(chunk, q, take);
      chunk[take] = '\0';
      int col = t->center ? (self->w - ctui_utf8_width(chunk)) / 2 : 0;
      ctui_widget_puts(self, comp, row++, col, chunk, t->fg, t->bg);
      q += take;
      while (*q == ' ') {
        q++;
      }
    } while (*q && row < self->h);

    p += line_len;
    if (*p == '\n') {
      p++;
    }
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

/* a child's "size": "40%" is a proportional share (weight 4000), a plain
 * number or "3px" pins it to that many cells (rows for a column, columns
 * for a row), absent shares whatever's left evenly with the other
 * absent ones */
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
  ts->rows = (int)ctui_wm_json_num(ctui_wm_json_get(s, "rows"), ts->rows);
  if (ts->rows < 1) {
    snprintf(err, cap, "terminal: \"rows\" must be at least 1");
    free(ts);
    return NULL;
  }
  ts->shell = ctui_wm_json_str(ctui_wm_json_get(s, "shell"), NULL);
  ts->socket = strdup(ctui_wm_zone_socket(g_screen, g_zone));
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

static const struct {
  const char *name;
  CTUI_WM_BUILDER build;
} g_builders[] = {
    {"text", build_text},     {"label", build_label},
    {"clock", build_clock},   {"column", build_column},
    {"row", build_row},       {"terminal", build_terminal},
};

CTUI_WIDGET *ctui_wm_build(const CTUI_WM_JSON *content, char *err,
                           size_t err_cap) {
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
      return g_builders[i].build(content, err, err_cap);
    }
  }
  snprintf(err, err_cap, "unknown widget \"%s\"", name);
  return NULL;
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

int ctui_wm_zone_run(const CTUI_WM_CONFIG *cfg, const char *screen,
                     const char *zone, int verbosity) {
  CTUI_GFX_MODE mode = CTUI_GFX_TRUECOLOR;
  if (ctui_init(verbosity, &mode) != 0) {
    fprintf(stderr, "ctui-wm: failed to init terminal\n");
    return 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting %s/%s @ tick %d\n", screen,
            zone, ctui_tick_advance());

  static char err[512];
  g_screen = screen;
  g_zone = zone;
  const CTUI_WM_ZONE *z = ctui_wm_config_find(cfg, screen, zone);
  CTUI_WIDGET *root = NULL;
  if (!z) {
    snprintf(err, sizeof err, "ctui-wm: no zone \"%s/%s\" in the config",
             screen, zone);
  } else {
    root = ctui_wm_build(z->content, err, sizeof err);
  }
  if (!root) {
    ctui_logf(E_ERR, "[CTUI_WM:ZONE] - %s/%s: %s\n", screen, zone, err);
    g_setup_count = 0;
    root = make_text(err, CTUI_COLOR_RED, CTUI_COLOR_DEFAULT, 0);
  }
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
  for (int i = 0; i < g_setup_count; i++) {
    g_setups[i].setup(g_setups[i].widget);
  }

  ctui_app_run(&app, scr, 0);

  ctui_app_free(&app);
  ctui_screen_free(scr);
  ctui_shutdown();
  return 0;
}
