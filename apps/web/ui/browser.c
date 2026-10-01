/* ctui-web's page view (PLAN.md "Integrations", i5): `ctui-web URL`.
 * A toolbar (back, forward, reload/stop, the address), the page
 * (web/page.h: reader mode, links followed here, history), a status line.
 * With a "look" in the config, all of it in the look's colours
 * (app/pagelook.h); without, the app colours and glyphs. Where controls
 * are drawn (a look, in kitty) the chrome is a 90s browser's (PLAN.md
 * "ctui-web as a 90s browser", n1): labelled toolbar buttons with
 * pictograms, a "Location:" field, the logo as a throbber at the right,
 * and a status bar of sunken panels -- a key for https, what's going on,
 * a progress bar, the keys. */
#define _GNU_SOURCE

#include "browser.h"
#include "inspector.h"
#include "results.h"

#include "app/pagectl.h"
#include "app/pagelook.h"
#include "base/plugin.h"
#include "base/sites.h"
#include "look/control.h"
#include "web/cache.h"
#include "web/fetch.h"
#include "web/page.h"
#include "web/url.h"
#include "widgets/drawn.h"

#include "ctui.h"
#include "widgets/entry.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the toolbar's buttons: two cells each from column 0 */
enum { BTN_BACK, BTN_FWD, BTN_LOAD, BTNS };
#define BTN_COLS 2
#define ADDR_COL (BTNS * BTN_COLS + 1)

/* the drawn chrome's: labelled buttons two rows high (the pictogram, the
 * label), "Location:" on the row below them, the throbber at the right of
 * all three; the status bar's panels */
enum { TB_BACK, TB_FWD, TB_RELOAD, TB_HOME, TB_STOP, TBS };
#define TB_COLS 9
#define TB_ROWS 2
#define CHROME_ROWS 3
#define LOC_LABEL "Location:"
#define LOC_COL 11 /* the field's */
#define PROG_COLS 16
/* narrower than this, the one-row toolbar */
#define CHROME_MIN_COLS (TBS * TB_COLS + 30)
/* the throbber's frames (picto.h's busy logo), a tick each */
#define THROB_FRAMES 16
#define TICK_MS 125

static CTUI_WM_APPSHELL *g_sh;
static CTUI_APP g_app;
static CTUI_WIDGET g_bar_w, g_page_w, g_tree_w, g_status_w;
static CTUI_WM_PAGE g_page;
static CTUI_WM_VISITED g_visited; /* the pages followed (n3) */
static CTUI_WM_FETCH *g_fx;
/* the sites whose results and wiki articles are pages of ours */
static CTUI_WM_SITES g_sites;
static const CTUI_WM_PAGE_SOURCE g_source = {.resolve = ctui_wm_results_resolve,
                                             .convert = ctui_wm_results_convert,
                                             .ctx = &g_sites};
static CTUI_CELL g_roles[CTUI_WM_MARKUP_ROLES];
static int g_look; /* colours from the look */
static uint32_t g_face, g_field, g_text, g_dim, g_accent, g_accent_text;
/* the page's form controls under their text (pagectl.h); the chrome's
 * buttons, field and panels */
static CTUI_WM_DRAWN_UNDER g_under, g_bar_under, g_status_under;
static int g_pressed = -1; /* the toolbar button held down */
static unsigned g_frame;   /* the throbber's, counting while loading */
static int g_loading;      /* the page's fetches running, last tick */
static int g_hover = -1;   /* the link under the pointer */
static int g_hand;         /* the pointer is kitty's hand (pushed) */

static char g_addr_text[4096];
static CTUI_ENTRY g_addr = {.buf = g_addr_text, .cap = sizeof g_addr_text};
static int g_editing; /* the address has the keys */
static char g_status[512];
static int g_status_err;
static unsigned g_shown_job; /* the fetch the toolbar last drew */

static void status(int err, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_status_err = err;
}

static void title(void) {
  char t[300];
  snprintf(t, sizeof t, "%s - ctui-web",
           g_page.cur.url ? g_page.title : "ctui-web");
  ctui_wm_appshell_title(t);
}

/* the address shows the page's URL unless it's being edited */
static void addr_follow(void) {
  if (!g_editing) {
    ctui_entry_set(&g_addr, g_page.want      ? g_page.want
                            : g_page.cur.url ? g_page.cur.url
                                             : "");
  }
}

/* what the address bar was given: a URL (a scheme, or a host-looking word:
 * https:// in front), a site search ("gh ctui", "!w x"), else the default
 * site's search */
static int address_url(const char *in, char *out, size_t cap) {
  while (*in == ' ') {
    in++;
  }
  if (!*in) {
    return -1;
  }
  if (ctui_wm_url_has_scheme(in) && !strchr(in, ' ')) {
    return snprintf(out, cap, "%s", in) < (int)cap ? 0 : -1;
  }
  const char *sp = strchr(in, ' ');
  if (!sp && strchr(in, '.') && in[0] != '.') {
    return snprintf(out, cap, "https://%s", in) < (int)cap ? 0 : -1;
  }
  const char *key = in[0] == '!' ? in + 1 : in;
  size_t kl = sp ? (size_t)(sp - key) : strlen(key);
  const CTUI_WM_SITE *e = sp ? ctui_wm_sites_find(&g_sites, key, kl) : NULL;
  if (in[0] == '?' && (in[1] == ' ' || !in[1])) {
    e = ctui_wm_sites_default(&g_sites);
    sp = in + 1;
  }
  const char *q = e ? (*sp ? sp + 1 : sp) : in;
  if (!e) {
    e = ctui_wm_sites_default(&g_sites);
  }
  while (*q == ' ') {
    q++;
  }
  return e ? ctui_wm_sites_url(e, q, out, cap) : -1;
}

static void go(const char *in) {
  char url[4096];
  if (address_url(in, url, sizeof url) != 0) {
    status(1, "not an address: %s", in);
    return;
  }
  if (ctui_wm_page_open(&g_page, url) != 0) {
    status(1, "can't open %s", url);
    return;
  }
  status(0, "");
}

static void open_outside(const char *url) {
  if (ctui_wm_appshell_open(g_sh, url) != 0) {
    status(1, "couldn't open %s", url);
  } else {
    status(0, "opened in the browser: %s", url);
  }
}

static void copy(const char *s) {
  size_t n = strlen(s), bl = ctui_util_base64_len(n);
  char *b = malloc(bl + 1);
  if (!b) {
    return;
  }
  ctui_util_base64_encode((const unsigned char *)s, n, b, bl + 1);
  printf("\x1b]52;c;%s\x07", b);
  fflush(stdout);
  free(b);
  status(0, "copied %s", s);
}

/* --- drawing --- */

static void fill(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                 int n, const CTUI_CELL *c) {
  for (int i = 0; i < n; i++) {
    ctui_widget_putc_cell(self, comp, row, col + i, ' ', c);
  }
}

/* the cells from (row, col) on: their background made bg, a placeholder's
 * too (its image's id rides in its fg), text on basic colours given fg --
 * the look's RGB over what a ctui widget drew in the app colours */
static void recolour(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                     int n, uint32_t fg, uint32_t bg, int sel_fg, int sel_bg,
                     uint32_t cur_fg, uint32_t cur_bg) {
  int y = self->y + row;
  if (y < 0 || y >= comp->rows) {
    return;
  }
  for (int i = 0; i < n; i++) {
    int x = self->x + col + i;
    if (x < 0 || x >= comp->cols || col + i >= self->w) {
      continue;
    }
    CTUI_CELL *c = &comp->cells[y * comp->cols + x];
    uint32_t f = fg, b = bg;
    if (c->color_mode == CTUI_COLOR_MODE_BASIC && c->fg == sel_fg &&
        c->bg == sel_bg) {
      f = cur_fg;
      b = cur_bg;
    }
    if (c->color_mode != CTUI_COLOR_MODE_RGB_FG) {
      c->fg_r = (unsigned char)(f >> 16);
      c->fg_g = (unsigned char)(f >> 8);
      c->fg_b = (unsigned char)f;
    }
    c->bg_r = (unsigned char)(b >> 16);
    c->bg_g = (unsigned char)(b >> 8);
    c->bg_b = (unsigned char)b;
    c->color_mode = CTUI_COLOR_MODE_RGB;
  }
}

/* the same over the terminal's own background, where an image under the
 * text shows (a button, a field, a panel): text in fg, the selection's
 * cells (sel_fg on sel_bg) in the look's accent */
static void bare(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                 int n, uint32_t fg, int sel_fg, int sel_bg) {
  int y = self->y + row;
  for (int i = 0; i < n && y >= 0 && y < comp->rows; i++) {
    int x = self->x + col + i;
    if (x < 0 || x >= comp->cols || col + i >= self->w) {
      continue;
    }
    CTUI_CELL *c = &comp->cells[y * comp->cols + x];
    int sel = c->color_mode == CTUI_COLOR_MODE_BASIC && c->fg == sel_fg &&
              c->bg == sel_bg;
    uint32_t f = sel ? g_accent_text : fg;
    c->fg_r = (unsigned char)(f >> 16);
    c->fg_g = (unsigned char)(f >> 8);
    c->fg_b = (unsigned char)f;
    if (sel) {
      c->bg_r = (unsigned char)(g_accent >> 16);
      c->bg_g = (unsigned char)(g_accent >> 8);
      c->bg_b = (unsigned char)g_accent;
      c->color_mode = CTUI_COLOR_MODE_RGB;
    } else {
      c->color_mode = CTUI_COLOR_MODE_RGB_FG;
      c->bg = CTUI_COLOR_DEFAULT;
    }
  }
}

static int btn_enabled(int b) {
  return b == BTN_BACK  ? g_page.nback > 0 || g_page.job
         : b == BTN_FWD ? g_page.nfwd > 0
                        : g_page.cur.url || g_page.job;
}

/* --- the drawn chrome (a 90s browser's) --- */

/* whether the chrome is drawn at this width */
static int chrome(int cols) {
  return ctui_wm_drawn_on() && cols >= CHROME_MIN_COLS;
}

static int top_rows(int cols) { return chrome(cols) ? CHROME_ROWS : 1; }

/* the throbber's columns: about square over the chrome's rows */
static int throb_cols(void) {
  int cw, ch;
  if (ctui_wm_drawn_cell_px(&cw, &ch) != 0) {
    return 6;
  }
  int n = (CHROME_ROWS * ch + cw / 2) / cw;
  return n < 4 ? 4 : n > 12 ? 12 : n;
}

static int tb_enabled(int b) {
  switch (b) {
  case TB_BACK:
    return g_page.nback > 0 || g_page.job;
  case TB_FWD:
    return g_page.nfwd > 0;
  case TB_RELOAD:
    return g_page.cur.url != NULL;
  case TB_STOP:
    return g_page.job != 0;
  default:
    return 1;
  }
}

/* the stop sign's red */
#define STOP_RED 0xc02020u

static void bar_render_chrome(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  static const char *const labels[TBS] = {"Back", "Forward", "Reload", "Home",
                                          "Stop"};
  static const CTUI_WM_PICTO pictos[TBS] = {
      CTUI_WM_PICTO_BACK, CTUI_WM_PICTO_FORWARD, CTUI_WM_PICTO_RELOAD,
      CTUI_WM_PICTO_HOME, CTUI_WM_PICTO_STOP};
  const CTUI_STYLE *st = &g_sh->style;
  CTUI_CELL face = ctui_wm_pagelook_cell(g_text, g_face, 0);
  for (int r = 0; r < CHROME_ROWS; r++) {
    fill(self, comp, r, 0, self->w, &face);
  }
  ctui_wm_drawn_under_begin(&g_bar_under);
  for (int b = 0; b < TBS; b++) {
    int on = tb_enabled(b), col = b * TB_COLS;
    CTUI_WM_CONTROL c = {.kind = CTUI_WM_CTL_BUTTON,
                         .picto = pictos[b],
                         .value = 1,
                         .max = TB_ROWS,
                         .flags = (on ? 0u : CTUI_WM_CTL_OFF) |
                                  (g_pressed == b ? CTUI_WM_CTL_PRESSED : 0u),
                         .tint =
                             b == TB_STOP ? CTUI_WM_CTL_TINT | STOP_RED : 0};
    int lw = ctui_utf8_width(labels[b]);
    ctui_widget_puts_cell(self, comp, 1, col + (TB_COLS - lw) / 2, labels[b],
                          strlen(labels[b]), &face);
    if (ctui_wm_drawn_under_rows(&g_bar_under, self, 0, col, &c, TB_COLS,
                                 TB_ROWS)) {
      for (int r = 0; r < TB_ROWS; r++) {
        bare(self, comp, r, col, TB_COLS, on ? g_text : g_dim, -1, -1);
      }
    } else if (!on) {
      recolour(self, comp, 1, col, TB_COLS, g_dim, g_face, -1, -1, 0, 0);
    }
  }
  int tc = throb_cols(), tcol = self->w - tc;
  ctui_widget_puts_cell(self, comp, 2, 1, LOC_LABEL, strlen(LOC_LABEL), &face);
  int fw = tcol - 1 - LOC_COL;
  CTUI_WM_CONTROL field = {.kind = CTUI_WM_CTL_FIELD};
  addr_follow();
  g_addr.style = st;
  g_addr.placeholder = "an address, or words to search";
  ctui_entry_draw(self, comp, 2, LOC_COL + 1, fw - 2, &g_addr, g_editing);
  if (ctui_wm_drawn_under(&g_bar_under, self, 2, LOC_COL, &field, fw)) {
    bare(self, comp, 2, LOC_COL, fw, g_editing ? g_text : g_dim, st->sel_fg,
         st->sel_bg);
  } else {
    recolour(self, comp, 2, LOC_COL, fw, g_editing ? g_text : g_dim, g_field,
             st->sel_fg, st->sel_bg, g_accent_text, g_accent);
  }
  ctui_wm_drawn_under_end(&g_bar_under);
  /* the throbber: the logo, busy while the page's fetches run */
  const CTUI_WM_LOOK *l = ctui_wm_drawn_look();
  CTUI_WM_CONTROL t = {.kind = CTUI_WM_CTL_PICTO,
                       .picto = CTUI_WM_PICTO_LOGO,
                       .value =
                           g_loading ? (int)(g_frame % THROB_FRAMES) + 1 : 0,
                       .max = THROB_FRAMES};
  unsigned id = l ? ctui_wm_drawn_id(&t, l, tc, CHROME_ROWS) : 0;
  ctui_wm_drawn_put(self, comp, 0, tcol, id, tc, CHROME_ROWS, st->bg);
  for (int r = 0; r < CHROME_ROWS; r++) {
    recolour(self, comp, r, tcol, tc, g_text, g_face, -1, -1, 0, 0);
  }
}

static void bar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (chrome(self->w)) {
    bar_render_chrome(self, comp);
    return;
  }
  if (g_bar_under.nput) {
    ctui_wm_drawn_under_clear(&g_bar_under);
  }
  const CTUI_STYLE *st = &g_sh->style;
  CTUI_CELL face = g_look ? ctui_wm_pagelook_cell(g_text, g_face, 0)
                          : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  fill(self, comp, 0, 0, self->w, &face);
  static const CTUI_WM_GLYPH glyphs[BTNS] = {
      CTUI_WM_GLYPH_BACK, CTUI_WM_GLYPH_PLAY, CTUI_WM_GLYPH_REFRESH};
  static const char *const texts[BTNS] = {"◀", "▶", "↻"};
  for (int b = 0; b < BTNS; b++) {
    int loading = b == BTN_LOAD && g_page.job;
    CTUI_WM_CONTROL c = {.kind = CTUI_WM_CTL_BUTTON,
                         .glyph = loading ? CTUI_WM_GLYPH_CLOSE : glyphs[b],
                         .flags = btn_enabled(b) ? 0 : CTUI_WM_CTL_OFF};
    int col = b * BTN_COLS;
    int drawn = ctui_wm_drawn_or_text(self, comp, 0, col, &c, BTN_COLS, NULL,
                                      BTN_COLS, st->fg, st->bg);
    if (drawn) {
      if (g_look) {
        recolour(self, comp, 0, col, BTN_COLS, g_text, g_face, -1, -1, 0, 0);
      }
    } else {
      CTUI_CELL t = face;
      if (!btn_enabled(b)) {
        t = g_look ? ctui_wm_pagelook_cell(g_dim, g_face, 0)
                   : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
      }
      const char *s = loading ? "✕" : texts[b];
      ctui_widget_puts_cell(self, comp, 0, col, s, strlen(s), &t);
    }
  }
  int w = self->w - ADDR_COL - 1;
  if (w < 1) {
    return;
  }
  addr_follow();
  g_addr.style = st;
  g_addr.placeholder = "an address, or words to search";
  ctui_entry_draw(self, comp, 0, ADDR_COL, w, &g_addr, g_editing);
  if (g_look) {
    /* the sunken field: the page's paper, a margin of it either side */
    recolour(self, comp, 0, ADDR_COL - 1, 1, g_text, g_field, -1, -1, 0, 0);
    recolour(self, comp, 0, ADDR_COL, w + 1, g_editing ? g_text : g_dim,
             g_field, st->sel_fg, st->sel_bg, g_accent_text, g_accent);
  }
}

/* the view's picture: kept by the page, drawn by pagectl (n5) */
static unsigned picture(void *ctx, int img, int cols, int rows) {
  (void)ctx;
  const CTUI_WM_PAGE_PIC *c = ctui_wm_page_picture(&g_page, img);
  if (!c) {
    return 0;
  }
  uint64_t key = 0xcbf29ce484222325ULL;
  for (const unsigned char *s = (const unsigned char *)c->url; *s; s++) {
    key = (key ^ *s) * 0x100000001b3ULL;
  }
  return ctui_wm_pagectl_picture(c->rgba, c->w, c->h, key, cols, rows);
}

static void page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_page.view.doc) {
    ctui_wm_pagectl_draw(&g_page.view, self, comp, &g_under, g_field);
    return;
  }
  ctui_wm_drawn_under_clear(&g_under);
  CTUI_CELL paper =
      g_look ? g_roles[CTUI_WM_MARKUP_TEXT]
             : (CTUI_CELL){.fg = g_sh->style.fg, .bg = g_sh->style.bg};
  CTUI_CELL dim =
      g_look ? g_roles[CTUI_WM_MARKUP_DIM]
             : (CTUI_CELL){.fg = g_sh->style.dim_fg, .bg = g_sh->style.bg};
  for (int r = 0; r < self->h; r++) {
    fill(self, comp, r, 0, self->w, &paper);
  }
  const char *s = g_page.job ? "fetching…"
                  : g_page.err[0]
                      ? g_page.err
                      : "ctrl+l: an address, or words to search the default "
                        "site (`gh ctui` searches GitHub)";
  ctui_widget_puts_cell(self, comp, 1, 2, s, strlen(s), &dim);
}

/* the keys, as many as w columns leave the left side room for */
static const char *status_hint(int w) {
  const char *ihint = ctui_wm_inspector_hint(w >= 130);
  return g_editing ? "Enter go · Esc back to the page"
         : ihint   ? ihint
         : w >= 130
             ? "Tab links · Enter follow · ⌫ back · r reader · s select · "
               "t tree · o browser · ^L address · q quit"
         : w >= 90 ? "Tab links · ⌫ back · r reader · s select · t tree"
                   : "⌫ back · ^L go";
}

/* the link the status line names: the pointer's, else the selected one */
static const char *status_link(void) {
  const char *hover = ctui_wm_markup_view_link_url(&g_page.view, g_hover);
  return hover ? hover : ctui_wm_markup_view_link(&g_page.view);
}

/* n bytes as Netscape counted them */
static long long kilo(long long n) { return (n + 1023) / 1024; }

/* what the status line says into what (cap bytes); 1 if it's an error.
 * netscape: a 90s browser's words while a page comes and once it's done */
static int status_what(char *what, size_t cap, int netscape) {
  const char *link = status_link();
  char abs[4096];
  const char *found = ctui_wm_inspector_status();
  long long got, total;
  int left = ctui_wm_page_loading(&g_page, &got, &total);
  if (g_status[0]) {
    snprintf(what, cap, "%s", g_status);
    return g_status_err;
  }
  if (found) {
    snprintf(what, cap, "%s", found);
  } else if (g_page.err[0]) {
    snprintf(what, cap, "%s", g_page.err);
    return 1;
  } else if (g_page.job && !netscape) {
    snprintf(what, cap, "fetching %s…", g_page.want);
  } else if (g_page.job || (left && netscape)) {
    char host[256];
    if (ctui_wm_fetch_host(g_page.want ? g_page.want : g_page.cur.url, host,
                           sizeof host) != 0) {
      snprintf(host, sizeof host, "the host");
    }
    if (!got) {
      snprintf(what, cap, "Connect: Contacting host: %s...", host);
    } else if (total > got) {
      snprintf(what, cap, "Transferring data from %s... %lldK of %lldK", host,
               kilo(got), kilo(total));
    } else {
      snprintf(what, cap, "Transferring data from %s... %lldK read", host,
               kilo(got));
    }
  } else if (link &&
             ctui_wm_page_resolve(&g_page, link, abs, sizeof abs) == 0) {
    snprintf(what, cap, netscape ? "%s" : "→ %s", abs);
  } else if (g_page.cur.url && netscape) {
    snprintf(what, cap, "Document: Done");
  } else if (g_page.cur.url) {
    snprintf(what, cap, "%s%s", g_page.title,
             g_page.reader ? "" : "  (the whole page: r for reader mode)");
  } else {
    what[0] = '\0';
  }
  return 0;
}

/* a sunken panel over cols cells at col with text in it (from one in);
 * 1 if it's drawn, else the text alone */
static int panel(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int col, int cols,
                 const char *text, uint32_t fg) {
  const CTUI_STYLE *st = &g_sh->style;
  CTUI_WM_CONTROL c = {.kind = CTUI_WM_CTL_PANEL};
  ctui_widget_puts_cut(self, comp, 0, col + 1, text, cols - 2, st->fg, st->bg);
  if (ctui_wm_drawn_under(&g_status_under, self, 0, col, &c, cols)) {
    bare(self, comp, 0, col, cols, fg, -1, -1);
    return 1;
  }
  recolour(self, comp, 0, col, cols, fg, g_face, -1, -1, 0, 0);
  return 0;
}

static void status_render_chrome(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh->style;
  CTUI_CELL face = ctui_wm_pagelook_cell(g_text, g_face, 0);
  fill(self, comp, 0, 0, self->w, &face);
  ctui_wm_drawn_under_begin(&g_status_under);
  /* the key: whole for https, broken for http */
  if (g_page.cur.url) {
    int https = !strncmp(g_page.cur.url, "https:", 6);
    ctui_wm_drawn_picto(self, comp, 0, 0, CTUI_WM_PICTO_KEY, 0, 0, !https,
                        https ? "🔒" : " ", CTUI_WM_DRAWN_PICTO_COLS, st->fg,
                        st->bg);
    recolour(self, comp, 0, 0, CTUI_WM_DRAWN_PICTO_COLS, g_text, g_face, -1, -1,
             0, 0);
  }
  /* the keys leave what's going on two thirds of the bar */
  const int widths[] = {self->w, 90, 0};
  const char *hint = NULL;
  for (int i = 0; i < 3 && (!hint || ctui_utf8_width(hint) > self->w / 3);
       i++) {
    hint = status_hint(widths[i]);
  }
  int hc = ctui_utf8_width(hint) + 2;
  int hcol = self->w - hc, pcol = hcol - 1 - PROG_COLS;
  int tcol = CTUI_WM_DRAWN_PICTO_COLS + 1, tw = pcol - 1 - tcol;
  char what[1200];
  int err = status_what(what, sizeof what, 1);
  if (tw > 4 && ctui_wm_inspector_prompting()) {
    panel(self, comp, tcol, tw, "", g_text);
    ctui_wm_inspector_prompt(self, comp, tcol + 1, tw - 2);
  } else if (tw > 4) {
    panel(self, comp, tcol, tw, what, err ? 0xe07a7a : g_text);
  }
  panel(self, comp, hcol, hc, hint, g_dim);
  ctui_wm_drawn_under_end(&g_status_under);
  /* the progress bar: the page's bytes and its sheets', or busy when
   * their sizes aren't known */
  long long got, total;
  int left = ctui_wm_page_loading(&g_page, &got, &total);
  CTUI_WM_CONTROL bar = {.kind = CTUI_WM_CTL_LEVEL, .max = 1};
  if (left && total > got) {
    bar.value = (int)(got * 1000 / total);
    bar.max = 1000;
  } else if (left) {
    bar.value = (int)(g_frame % 8) + 1;
    bar.max = 8;
  }
  if (pcol > tcol && ctui_wm_drawn_or_text(self, comp, 0, pcol, &bar, PROG_COLS,
                                           NULL, PROG_COLS, st->fg, st->bg)) {
    recolour(self, comp, 0, pcol, PROG_COLS, g_text, g_face, -1, -1, 0, 0);
  }
}

static void status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (chrome(self->w)) {
    status_render_chrome(self, comp);
    return;
  }
  if (g_status_under.nput) {
    ctui_wm_drawn_under_clear(&g_status_under);
  }
  const CTUI_STYLE *st = &g_sh->style;
  CTUI_CELL face = g_look ? ctui_wm_pagelook_cell(g_text, g_face, 0)
                          : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  CTUI_CELL dim = g_look ? ctui_wm_pagelook_cell(g_dim, g_face, 0)
                         : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
  fill(self, comp, 0, 0, self->w, &face);
  const char *hint = status_hint(self->w);
  int hw = ctui_utf8_width(hint);
  int left = self->w - hw - 2;
  char what[1200];
  int is_err = status_what(what, sizeof what, 0);
  if (left > 4 && ctui_wm_inspector_prompting()) {
    ctui_wm_inspector_prompt(self, comp, 1, left);
  } else if (left > 4) {
    ctui_widget_puts_cut(self, comp, 0, 1, what, left,
                         is_err ? st->error_fg : st->fg, st->bg);
    if (g_look) {
      recolour(self, comp, 0, 1, left, is_err ? 0xe07a7a : g_text, g_face, -1,
               -1, 0, 0);
    }
  }
  if (hw < self->w - 1) {
    ctui_widget_puts_cell(self, comp, 0, self->w - hw - 1, hint, strlen(hint),
                          &dim);
  }
}

static void bar_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = self->y = 0;
  self->w = comp->cols;
  self->h = top_rows(comp->cols);
}

/* the rows between the toolbar and the status line */
static int page_rows(const CTUI_COMPOSITOR *comp) {
  int h = comp->rows - top_rows(comp->cols) - 1;
  return h > 0 ? h : 1;
}

static void page_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = top_rows(comp->cols);
  self->w = comp->cols - ctui_wm_inspector_width(comp->cols);
  self->h = page_rows(comp);
}

/* the inspector's element tree, at the page's right */
static void tree_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = ctui_wm_inspector_width(comp->cols);
  self->x = comp->cols - self->w;
  self->y = top_rows(comp->cols);
  self->h = page_rows(comp);
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows > 1 ? comp->rows - 1 : 0;
  self->w = comp->cols;
  self->h = 1;
}

/* --- input --- */

static void did(int what) {
  if (what == CTUI_WM_PAGE_OUTSIDE) {
    if (!strncmp(g_page.outside, "http", 4)) {
      open_outside(g_page.outside);
    } else {
      status(0, "%s: o opens it outside", g_page.outside);
    }
  } else if (what == CTUI_WM_PAGE_START) {
    status(0, "nothing before this page");
  } else if (what == CTUI_WM_PAGE_DONE) {
    status(0, "");
  }
}

static void edit(int on) {
  g_editing = on;
  if (on) {
    ctui_entry_set(&g_addr, g_page.cur.url ? g_page.cur.url : "");
  }
}

/* the link under the pointer: link (-1 none), kitty's hand over one */
static void hover(int link) {
  g_hover = link;
  if ((link >= 0) != g_hand) {
    g_hand = link >= 0;
    /* OSC 22: kitty's pointer shapes, pushed and popped */
    fputs(g_hand ? "\x1b]22;>pointer\x1b\\" : "\x1b]22;<\x1b\\", stdout);
    fflush(stdout);
  }
}

/* the default site's home page; without one the address bar */
static void go_home(void) {
  const CTUI_WM_SITE *e = ctui_wm_sites_default(&g_sites);
  char url[4096];
  if (e && ctui_wm_sites_url(e, "", url, sizeof url) == 0 &&
      ctui_wm_page_open(&g_page, url) == 0) {
    status(0, "");
  } else {
    edit(1);
  }
}

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  hover(-1); /* a key moves the page under the pointer, or another comes */
  if (g_editing) {
    if (kp->type == CTUI_KEY_ENTER) {
      char in[sizeof g_addr_text];
      snprintf(in, sizeof in, "%s", g_addr_text);
      edit(0);
      go(in);
    } else if (kp->type == CTUI_KEY_ESC) {
      edit(0);
    } else {
      ctui_entry_key(&g_addr, kp);
    }
    return 1;
  }
  int tree_was = ctui_wm_inspector_width(100);
  if (ctui_wm_inspector_key(kp)) {
    if (ctui_wm_inspector_width(100) != tree_was) {
      /* the panel came or went: the page and it laid out again */
      ctui_widget_init(&g_page_w, g_app.comp);
      ctui_widget_init(&g_tree_w, g_app.comp);
    }
    return 1;
  }
  if ((kp->type == CTUI_KEY_CHAR && (kp->mods & CTUI_MOD_CTRL) &&
       (kp->ch == 'l' || kp->ch == 'L' || kp->ch == 0x0c)) ||
      kp->type == CTUI_KEY_F6 || is_char(kp, 'g')) {
    edit(1);
    return 1;
  }
  if (is_char(kp, 'q')) {
    ctui_app_quit();
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC && !g_page.job &&
      ctui_wm_appshell_esc_quits(g_sh)) {
    ctui_app_quit();
    return 1;
  }
  char url[4096];
  if (is_char(kp, 'o')) {
    if (g_page.err[0] && g_page.outside[0] && !g_page.job) {
      open_outside(g_page.outside);
    } else if (ctui_wm_page_link(&g_page, url, sizeof url) == 0) {
      open_outside(url);
    }
    return 1;
  }
  if (is_char(kp, 'y')) {
    if (ctui_wm_page_link(&g_page, url, sizeof url) == 0) {
      copy(url);
    }
    return 1;
  }
  if (is_char(kp, 'r')) {
    ctui_wm_page_set_reader(&g_page, !g_page.reader);
    status(0, g_page.reader ? "reader mode: the page's content"
                            : "the whole page");
    return 1;
  }
  if (is_char(kp, 'j') || is_char(kp, 'k')) {
    CTUI_KEYPRESS_EVENT_DATA k = {.type = kp->ch == 'j' ? CTUI_KEY_DOWN
                                                        : CTUI_KEY_UP};
    ctui_wm_markup_view_key(&g_page.view, &k);
    return 1;
  }
  int what = ctui_wm_page_key(&g_page, kp);
  did(what);
  return what != CTUI_WM_PAGE_NONE;
}

/* a toolbar button pressed */
static void tb_act(int b) {
  switch (b) {
  case TB_BACK:
    did(ctui_wm_page_back(&g_page) ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_START);
    break;
  case TB_FWD:
    ctui_wm_page_forward(&g_page);
    break;
  case TB_RELOAD:
    ctui_wm_page_reload(&g_page);
    break;
  case TB_HOME:
    go_home();
    break;
  case TB_STOP:
    ctui_wm_page_stop(&g_page);
    break;
  default:
    break;
  }
}

/* the drawn chrome's toolbar: a button held down and let go over it (as
 * 95's), the field clicked into */
static int chrome_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  int row = m->row - g_bar_w.y, col = m->col - g_bar_w.x;
  int b = row < TB_ROWS && col < TBS * TB_COLS ? col / TB_COLS : -1;
  if (m->action == CTUI_MOUSE_RELEASE && g_pressed >= 0) {
    int was = g_pressed;
    g_pressed = -1;
    if (b == was && tb_enabled(b)) {
      tb_act(b);
    }
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0 ||
      !ctui_widget_contains(&g_bar_w, m->row, m->col)) {
    return 0;
  }
  if (b >= 0 && tb_enabled(b)) {
    g_pressed = b;
  } else if (row == TB_ROWS && col > LOC_COL &&
             col < g_bar_w.w - throb_cols() - 1) {
    if (!g_editing) {
      edit(1);
    }
    ctui_entry_click(&g_addr, col - LOC_COL - 1);
  }
  return 1;
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (m->action == CTUI_MOUSE_MOTION) {
    int link =
        ctui_wm_markup_view_link_at(&g_page.view, &g_page_w, m->row, m->col);
    if (link != g_hover) {
      hover(link);
      return 1;
    }
    if (m->button < 0) {
      return 0; /* only a held one drags (the page's scrollbar) */
    }
  }
  if (chrome(g_bar_w.w) &&
      (g_pressed >= 0 || ctui_widget_contains(&g_bar_w, m->row, m->col))) {
    return chrome_mouse(m);
  }
  if (ctui_widget_contains(&g_bar_w, m->row, m->col)) {
    if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
      return 0;
    }
    int col = m->col - g_bar_w.x;
    if (col < BTNS * BTN_COLS) {
      int b = col / BTN_COLS;
      if (b == BTN_BACK) {
        did(ctui_wm_page_back(&g_page) ? CTUI_WM_PAGE_DONE
                                       : CTUI_WM_PAGE_START);
      } else if (b == BTN_FWD) {
        ctui_wm_page_forward(&g_page);
      } else if (g_page.job) {
        ctui_wm_page_stop(&g_page);
      } else {
        ctui_wm_page_reload(&g_page);
      }
    } else if (col >= ADDR_COL) {
      if (!g_editing) {
        edit(1);
      }
      ctui_entry_click(&g_addr, col - ADDR_COL);
    }
    return 1;
  }
  if (g_editing && m->action == CTUI_MOUSE_PRESS) {
    edit(0);
  }
  if (ctui_wm_inspector_mouse(&g_tree_w, m)) {
    return 1;
  }
  int what = ctui_wm_page_mouse(&g_page, &g_page_w, m);
  did(what);
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    /* another link under the pointer, maybe */
    hover(ctui_wm_markup_view_link_at(&g_page.view, &g_page_w, m->row, m->col));
  }
  return what != CTUI_WM_PAGE_NONE;
}

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  hover(-1); /* the page under the pointer may be another */
  CTUI_WM_FETCHED r;
  while (ctui_wm_fetch_take(g_fx, &r)) {
    if (!ctui_wm_page_take(&g_page, &r)) {
      ctui_wm_fetched_free(&r);
    }
  }
  title();
  return 1;
}

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  /* the toolbar's stop turns back into reload once a fetch is gone */
  int changed = g_shown_job != g_page.job;
  g_shown_job = g_page.job;
  /* the drawn chrome's throbber turns and its progress bar fills while
   * the page and its sheets come */
  long long got, total;
  int loading = ctui_wm_page_loading(&g_page, &got, &total);
  changed |= !loading != !g_loading;
  g_loading = loading;
  if (loading && chrome(g_bar_w.w)) {
    g_frame++;
    changed = 1;
  }
  return changed;
}

/* --- the app --- */

static void look_colours(void) {
  const CTUI_WM_LOOK *l = &g_sh->look;
  g_look = g_sh->has_look;
  if (!g_look) {
    g_page.view.style = &g_sh->style;
    return;
  }
  ctui_wm_pagelook_roles(l, g_roles);
  g_page.view.roles = g_roles;
  g_page.view.style = &g_sh->style;
  g_face = ctui_wm_pagelook_rgb(l, CTUI_WM_LOOK_FACE);
  g_field = ctui_wm_pagelook_rgb(l, CTUI_WM_LOOK_GROOVE);
  g_text = ctui_wm_pagelook_rgb(l, CTUI_WM_LOOK_TEXT);
  g_accent = ctui_wm_pagelook_rgb(l, CTUI_WM_LOOK_ACCENT);
  g_accent_text = ctui_wm_pagelook_rgb(l, CTUI_WM_LOOK_ACCENT_TEXT);
  g_dim = ctui_wm_pagelook_mix(g_text, g_face, 40);
}

int ctui_wm_web_browser(CTUI_WM_APPSHELL *sh, const CTUI_WM_NET_OPS *net,
                        const char *start) {
  g_sh = sh;
  char dir[4096];
  g_fx = ctui_wm_fetch_new(
      net, 4, ctui_wm_cache_dir(dir, sizeof dir) == 0 ? dir : NULL);
  if (!g_fx) {
    fprintf(stderr, "ctui-web: can't start fetching\n");
    return 1;
  }
  ctui_wm_page_init(&g_page, g_fx);
  char vpath[4096];
  if (ctui_wm_visited_open(
          &g_visited,
          ctui_wm_visited_path(vpath, sizeof vpath) == 0 ? vpath : NULL) == 0) {
    g_page.visited = &g_visited;
  }
  ctui_wm_sites_load(&g_sites);
  g_page.src = &g_source;
  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-web: can't set up the terminal\n");
    ctui_wm_fetch_free(g_fx);
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  look_colours();
  /* @media sees the terminal: its cells as px, the paper's darkness */
  unsigned luma = ((g_field >> 16 & 255) * 299 + (g_field >> 8 & 255) * 587 +
                   (g_field & 255) * 114) /
                  1000;
  ctui_wm_markup_set_viewport(cols, rows, !g_look || luma < 128);
  g_bar_w = ctui_widget_make(0, 0, 0, 0, NULL, bar_render, bar_layout);
  g_page_w = ctui_widget_make(0, 0, 0, 0, NULL, page_render, page_layout);
  g_tree_w =
      ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_inspector_render, tree_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, status_render, status_layout);
  ctui_wm_inspector_init(&(CTUI_WM_INSPECTOR){
      .page = &g_page, .style = &g_sh->style, .status = status, .copy = copy});
  CTUI_WIDGET *widgets[] = {&g_bar_w, &g_page_w, &g_tree_w, &g_status_w};
  if (ctui_app_init(&g_app, widgets, 4, rows, cols) != 0) {
    ctui_shutdown();
    ctui_wm_fetch_free(g_fx);
    fprintf(stderr, "ctui-web: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(sh, &g_app, &g_bar_w);
  if (ctui_wm_drawn_on()) {
    /* pictures where the look draws: their decoders only then */
    char err[256];
    const CTUI_WM_PLUGIN *img =
        ctui_wm_plugin_load("img", NULL, err, sizeof err);
    if (img && img->image) {
      g_page.img = img->image;
      g_page.view.picture = picture;
    } else {
      ctui_logf(E_WRN, "[CTUI_WM:WEB] - no pictures: %s\n", err);
    }
  }
  /* laid out again now that whether controls are drawn is known: the
   * drawn chrome is taller */
  for (int i = 0; i < 4; i++) {
    ctui_widget_init(widgets[i], g_app.comp);
  }
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_bar_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_bar_w, on_mouse);
  ctui_io_watch(ctui_wm_fetch_fd(g_fx), CTUI_IO_READ, &g_status_w, on_fetch);
  ctui_timer_register(TICK_MS, &g_status_w, on_tick);
  /* the pointer's link named in the status line */
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  if (start && start[0]) {
    go(start);
  } else {
    edit(1);
  }
  title();

  ctui_app_run(&g_app, screen, 0);

  ctui_wm_inspector_free();
  hover(-1);
  free(g_under.put);
  free(g_under.next);
  free(g_bar_under.put);
  free(g_bar_under.next);
  free(g_status_under.put);
  free(g_status_under.next);
  ctui_wm_page_free(&g_page);
  ctui_wm_pagectl_pictures_clear();
  ctui_wm_visited_free(&g_visited);
  ctui_wm_fetch_free(g_fx);
  ctui_wm_sites_free(&g_sites);
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  return 0;
}
