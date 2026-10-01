/* ctui-web's page view (PLAN.md "Integrations", i5): `ctui-web URL`.
 * A toolbar (back, forward, reload/stop as the look's buttons, the address
 * in a sunken field), the page (web/page.h: reader mode, links followed
 * here, history), a status line. With a "look" in the config, all of it
 * in the look's colours (app/pagelook.h); without, the app colours and
 * glyphs. */
#define _GNU_SOURCE

#include "browser.h"
#include "inspector.h"
#include "results.h"

#include "app/pagectl.h"
#include "app/pagelook.h"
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

static CTUI_WM_APPSHELL *g_sh;
static CTUI_APP g_app;
static CTUI_WIDGET g_bar_w, g_page_w, g_tree_w, g_status_w;
static CTUI_WM_PAGE g_page;
static CTUI_WM_FETCH *g_fx;
/* the sites whose results and wiki articles are pages of ours */
static CTUI_WM_SITES g_sites;
static const CTUI_WM_PAGE_SOURCE g_source = {.resolve = ctui_wm_results_resolve,
                                             .convert = ctui_wm_results_convert,
                                             .ctx = &g_sites};
static CTUI_CELL g_roles[CTUI_WM_MARKUP_ROLES];
static int g_look; /* colours from the look */
static uint32_t g_face, g_field, g_text, g_dim, g_accent, g_accent_text;
/* the page's form controls under their text (pagectl.h) */
static CTUI_WM_DRAWN_UNDER g_under;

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

static int btn_enabled(int b) {
  return b == BTN_BACK  ? g_page.nback > 0 || g_page.job
         : b == BTN_FWD ? g_page.nfwd > 0
                        : g_page.cur.url || g_page.job;
}

static void bar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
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

static void status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh->style;
  CTUI_CELL face = g_look ? ctui_wm_pagelook_cell(g_text, g_face, 0)
                          : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  CTUI_CELL dim = g_look ? ctui_wm_pagelook_cell(g_dim, g_face, 0)
                         : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
  fill(self, comp, 0, 0, self->w, &face);
  /* the keys, as many as leave the left side room */
  const char *ihint = ctui_wm_inspector_hint(self->w >= 130);
  const char *hint =
      g_editing ? "Enter go · Esc back to the page"
      : ihint   ? ihint
      : self->w >= 130
          ? "Tab links · Enter follow · ⌫ back · r reader · s select · "
            "t tree · o browser · ^L address · q quit"
      : self->w >= 90 ? "Tab links · ⌫ back · r reader · s select · t tree"
                      : "⌫ back · ^L go";
  int hw = ctui_utf8_width(hint);
  int left = self->w - hw - 2;
  char what[1200];
  const char *link = ctui_wm_markup_view_link(&g_page.view);
  char abs[4096];
  const char *found = ctui_wm_inspector_status();
  if (g_status[0]) {
    snprintf(what, sizeof what, "%s", g_status);
  } else if (found) {
    snprintf(what, sizeof what, "%s", found);
  } else if (g_page.err[0]) {
    snprintf(what, sizeof what, "%s", g_page.err);
  } else if (g_page.job) {
    snprintf(what, sizeof what, "fetching %s…", g_page.want);
  } else if (link &&
             ctui_wm_page_resolve(&g_page, link, abs, sizeof abs) == 0) {
    snprintf(what, sizeof what, "→ %s", abs);
  } else if (g_page.cur.url) {
    snprintf(what, sizeof what, "%s%s", g_page.title,
             g_page.reader ? "" : "  (the whole page: r for reader mode)");
  } else {
    what[0] = '\0';
  }
  int is_err = (g_status[0] && g_status_err) || (!g_status[0] && g_page.err[0]);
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
  self->h = 1;
}

static void page_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 1;
  self->w = comp->cols - ctui_wm_inspector_width(comp->cols);
  self->h = comp->rows > 2 ? comp->rows - 2 : 1;
}

/* the inspector's element tree, at the page's right */
static void tree_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = ctui_wm_inspector_width(comp->cols);
  self->x = comp->cols - self->w;
  self->y = 1;
  self->h = comp->rows > 2 ? comp->rows - 2 : 1;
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

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

static void edit(int on) {
  g_editing = on;
  if (on) {
    ctui_entry_set(&g_addr, g_page.cur.url ? g_page.cur.url : "");
  }
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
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

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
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
  return what != CTUI_WM_PAGE_NONE;
}

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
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
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_bar_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_bar_w, on_mouse);
  ctui_io_watch(ctui_wm_fetch_fd(g_fx), CTUI_IO_READ, &g_status_w, on_fetch);
  ctui_timer_register(250, &g_status_w, on_tick);
  if (start && start[0]) {
    go(start);
  } else {
    edit(1);
  }
  title();

  ctui_app_run(&g_app, screen, 0);

  ctui_wm_inspector_free();
  free(g_under.put);
  free(g_under.next);
  ctui_wm_page_free(&g_page);
  ctui_wm_fetch_free(g_fx);
  ctui_wm_sites_free(&g_sites);
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  return 0;
}
