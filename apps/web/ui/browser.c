/* ctui-web's page view (PLAN.md "Integrations", i5): `ctui-web URL`.
 * A toolbar (back, forward, reload/stop, the address), the page
 * (web/page.h: reader mode, links followed here, history), a status line.
 * With a "look" in the config, all of it in the look's colours
 * (app/pagelook.h); without, the app colours and glyphs. Where controls
 * are drawn (a look, in kitty) the chrome is a 90s browser's (PLAN.md
 * "ctui-web as a 90s browser", n1): labelled toolbar buttons with
 * pictograms, a "Location:" field, the logo as a throbber at the right,
 * and a status bar of sunken panels -- a key for https, what's going on,
 * a progress bar, the keys -- under a menu bar (n6). In the text tier the
 * menu bar shows over the toolbar's row while a menu is open (F10, Alt +
 * a letter), its drop-down in box drawing. */
#define _GNU_SOURCE

#include "browser.h"
#include "bookmarks.h"
#include "home.h"
#include "iframes.h"
#include "inspector.h"
#include "menus.h"
#include "panes.h"
#include "recent.h"
#include "results.h"

#include "app/pagectl.h"
#include "app/pagelook.h"
#include "base/plugin.h"
#include "base/sites.h"
#include "look/control.h"
#include "web/cache.h"
#include "web/cookies.h"
#include "web/fetch.h"
#include "web/page.h"
#include "web/url.h"
#include "widgets/drawn.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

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
#define CHROME_ROWS 3 /* below the menu bar: the throbber's */
#define MENU_ROWS 1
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
static int chrome(int cols);
static void hover(int link);
static CTUI_WM_PAGE g_page;
static CTUI_WM_VISITED g_visited; /* the pages followed (n3) */
/* the menu bar (n6): its state, the drop-down's widget and placements,
 * the user's bookmarks */
static CTUI_WM_WEB_MENUBAR g_menus;
static CTUI_WIDGET g_menu_w;
/* Bookmarks' folders cascaded beside it, a widget a level */
static CTUI_WIDGET g_sub_w[CTUI_WM_WEB_SUBMENUS];
static int g_levels[1 + CTUI_WM_WEB_SUBMENUS] = {0, 1, 2, 3, 4};
static CTUI_WM_DRAWN_UNDER g_menu_under[1 + CTUI_WM_WEB_SUBMENUS];
static CTUI_WM_BOOKMARKS g_bookmarks;
static CTUI_WM_WEB_RECENT g_recent; /* the pages visited lately (n7) */
static CTUI_WM_FETCH *g_fx;
/* the cookies (web/cookies.h; the fetcher's, which frees it) and the box
 * that asks about them and about a form sent in the clear */
static CTUI_WM_COOKIES *g_jar;
static CTUI_DIALOG g_dlg;
static CTUI_WIDGET g_dlg_w;
enum { DLG_POST, DLG_SITE };
static int g_dlg_kind;
static CTUI_WM_PAGE *g_dlg_page; /* DLG_POST's: whose form waits */
static char g_dlg_site[256], g_dlg_text[768];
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
static int g_pressed = -1;       /* the toolbar button held down */
static unsigned g_frame;         /* the throbber's, counting while loading */
static int g_loading;            /* the page's fetches running, last tick */
static int g_hover = -1;         /* the link under the pointer */
static CTUI_WM_PAGE *g_hover_pg; /* whose (a frame's; NULL the page's) */
static int g_hand;               /* the pointer is kitty's hand (pushed) */

static char g_addr_text[4096];
static CTUI_ENTRY g_addr = {.buf = g_addr_text, .cap = sizeof g_addr_text};
/* the address has the keys (EDIT_ADDR), or a page's text field is
 * typed in there (EDIT_FIELD: its label shown before it) */
enum { EDIT_NONE, EDIT_ADDR, EDIT_FIELD };
static int g_editing;
static char g_field_label[64];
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
 * https:// in front), a file's path ("/x", "~/x", "./x", "../x"), a site
 * search ("gh ctui", "!w x"), else the default site's search */
static int address_url(const char *in, char *out, size_t cap) {
  while (*in == ' ') {
    in++;
  }
  if (!*in) {
    return -1;
  }
  if (in[0] == '/' || (in[0] == '~' && (in[1] == '/' || !in[1])) ||
      !strncmp(in, "./", 2) || !strncmp(in, "../", 3)) {
    char cwd[4096];
    return ctui_wm_url_of_path(in, getcwd(cwd, sizeof cwd), getenv("HOME"), out,
                               cap);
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

/* the page with the keys: the focused frame's (panes.h), else the
 * page's own; where it's drawn */
static CTUI_WM_PAGE *pg(void) {
  CTUI_WM_PAGE *f = ctui_wm_panes_focus(NULL);
  f = f ? f : ctui_wm_iframes_focus(NULL);
  return f ? f : &g_page;
}

/* File > Open File: the shown file's folder as an index, else the one
 * ctui-web was started in -- the files to pick from */
static void open_file(void) {
  char url[4096], cwd[4096];
  const char *u = pg()->cur.url;
  if (!(u && !strncmp(u, "file:///", 8) &&
        ctui_wm_url_join(u, "./", url, sizeof url) == 0) &&
      ctui_wm_url_of_path(".", getcwd(cwd, sizeof cwd), NULL, url,
                          sizeof url) != 0) {
    status(1, "no folder to open");
    return;
  }
  if (ctui_wm_page_open(pg(), url) != 0) {
    status(1, "can't open %s", url);
  }
}

static CTUI_WIDGET *pg_w(void) {
  CTUI_WIDGET *w = &g_page_w;
  if (!ctui_wm_panes_focus(&w)) {
    ctui_wm_iframes_focus(&w);
  }
  return w;
}

/* back / forward: the frames' history first (panes.h), then the page's */
static int can_back(void) {
  return g_page.nback > 0 || g_page.job || ctui_wm_panes_can_back();
}

static int can_forward(void) {
  return g_page.nfwd > 0 || ctui_wm_panes_can_forward();
}

static int page_back(void) {
  return ctui_wm_panes_back() || ctui_wm_page_back(&g_page);
}

static int page_forward(void) {
  return ctui_wm_panes_forward() || ctui_wm_page_forward(&g_page);
}

/* every fetch stopped: the page's and its frames' */
static void stop_all(void) {
  ctui_wm_page_stop_all(&g_page);
  ctui_wm_panes_stop();
  ctui_wm_iframes_stop();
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
  return b == BTN_BACK  ? can_back()
         : b == BTN_FWD ? can_forward()
                        : g_page.cur.url || g_page.job;
}

/* --- the drawn chrome (a 90s browser's) --- */

/* whether the chrome is drawn at this width */
static int chrome(int cols) {
  return ctui_wm_drawn_on() && cols >= CHROME_MIN_COLS;
}

static int top_rows(int cols) {
  return chrome(cols) ? MENU_ROWS + CHROME_ROWS : 1;
}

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
    return can_back();
  case TB_FWD:
    return can_forward();
  case TB_RELOAD:
    return g_page.cur.url != NULL;
  case TB_STOP:
    return g_page.job != 0 || g_loading;
  default:
    return 1;
  }
}

/* --- the menus (n6) --- */

/* what the menus are made from, now (the strings the page's) */
static CTUI_WM_WEB_STATE menu_state(void) {
  static const char *pages[1 + 2 * 64];
  int n = 0;
  for (int i = g_page.nback > 64 ? g_page.nback - 64 : 0; i < g_page.nback;
       i++) {
    const CTUI_WM_PAGE_STOP *s = &g_page.back[i];
    pages[n++] = s->title[0] ? s->title : s->url;
  }
  int here = n;
  if (g_page.cur.url) {
    pages[n++] = g_page.title[0] ? g_page.title : g_page.cur.url;
  }
  for (int i = g_page.nfwd - 1, k = 0; i >= 0 && k < 64; i--, k++) {
    const CTUI_WM_PAGE_STOP *s = &g_page.fwd[i];
    pages[n++] = s->title[0] ? s->title : s->url;
  }
  return (CTUI_WM_WEB_STATE){.back = g_page.nback,
                             .fwd = g_page.nfwd,
                             .loading = g_page.job != 0 || g_loading,
                             .shown = g_page.cur.url != NULL,
                             .reader = pg()->reader,
                             .source = pg()->source,
                             .tree = ctui_wm_inspector_shape() & 1,
                             .pages = pages,
                             .npages = g_page.cur.url ? n : 0,
                             .here = here,
                             .bookmarks = g_bookmarks.b,
                             .nbookmarks = g_bookmarks.n};
}

/* label at (row, col) of self in cell, its '&' letter underlined: its
 * columns */
static int menu_label(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                      int col, const char *label, const CTUI_CELL *cell) {
  char text[256];
  int letter;
  ctui_wm_web_menus_label(label, text, sizeof text, &letter);
  int c = 0;
  for (size_t i = 0; text[i];) {
    int cw;
    size_t k = ctui_utf8_cluster(text + i, strlen(text + i), NULL, &cw);
    if (k == 0) {
      break;
    }
    CTUI_CELL t = *cell;
    if (c == letter) {
      t.attr |= CTUI_ATTR_UNDERLINE;
    }
    ctui_widget_puts_cell(self, comp, row, col + c, text + i, k, &t);
    c += cw;
    i += k;
  }
  return c;
}

/* the menu bar's titles, the open one highlighted */
static void menu_bar_draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_CELL face = ctui_wm_pagelook_cell(g_text, g_face, 0);
  CTUI_CELL hi = ctui_wm_pagelook_cell(g_accent_text, g_accent, 0);
  for (int m = 0; m < CTUI_WM_WEB_MENUS; m++) {
    int col = ctui_wm_web_menu_col(m), w = ctui_wm_web_menu_width(m);
    const CTUI_CELL *c = m == g_menus.open ? &hi : &face;
    fill(self, comp, 0, col, w, c);
    menu_label(self, comp, 0, col + 1, ctui_wm_web_menu_title(m), c);
  }
}

/* a page's own menu open: the link it drops from, the cell under it */
static int g_pm_link = -1, g_pm_row, g_pm_col;

/* the drop-down (level 0) or a submenu's widget */
static CTUI_WIDGET *menu_w(int level) {
  return level > 0 ? &g_sub_w[level - 1] : &g_menu_w;
}

static void menu_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int level = *(const int *)self->widget_data, n, *sel;
  const CTUI_WM_WEB_ITEM *items =
      ctui_wm_web_menus_level(&g_menus, level, &n, &sel);
  if (!items) {
    self->x = self->y = self->w = self->h = 0;
    return;
  }
  /* in the text tier: under the bar's row, box drawing round it */
  int text = !chrome(comp->cols);
  int w = ctui_wm_web_menus_cols(items, n);
  int page = g_menus.open == CTUI_WM_WEB_MENU_PAGE;
  int h = n + (text ? 2 : 0);
  w = w > comp->cols ? comp->cols : w;
  int x, y;
  if (level > 0) {
    /* beside its item, on the side there's room on (95's) */
    const CTUI_WIDGET *up = menu_w(level - 1);
    x = up->x + up->w + w <= comp->cols ? up->x + up->w : up->x - w;
    y = up->y + g_menus.sub[level - 1].row;
    int top = text ? 1 : MENU_ROWS;
    y = y + h > comp->rows - 1 ? comp->rows - 1 - h : y;
    y = y < top ? top : y;
  } else {
    x = page ? g_pm_col : ctui_wm_web_menu_col(g_menus.open);
    y = page ? g_pm_row : text ? 1 : MENU_ROWS;
    if (page && y + h > comp->rows - 1 && g_pm_row - 1 - h >= MENU_ROWS) {
      y = g_pm_row - 1 - h; /* no room under the link: above it */
    }
  }
  x = x + w > comp->cols ? comp->cols - w : x;
  x = x < 0 ? 0 : x;
  h = y + h > comp->rows - 1 ? comp->rows - 1 - y : h;
  self->x = x;
  self->y = y;
  self->w = w;
  self->h = h > 0 ? h : 0;
}

/* the text tier's cells: the style's, the cursor's reversed */
static void text_cells(CTUI_CELL *face, CTUI_CELL *hi, CTUI_CELL *dim) {
  const CTUI_STYLE *st = &g_sh->style;
  *face = g_look ? ctui_wm_pagelook_cell(g_text, g_face, 0)
                 : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  *hi = g_look ? ctui_wm_pagelook_cell(g_accent_text, g_accent, 0)
               : (CTUI_CELL){.fg = st->sel_fg, .bg = st->sel_bg};
  *dim = g_look ? ctui_wm_pagelook_cell(g_dim, g_face, 0)
                : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
}

/* the text tier's menu bar, over the address row while a menu is open */
static void menu_bar_text(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_CELL face, hi, dim;
  text_cells(&face, &hi, &dim);
  fill(self, comp, 0, 0, self->w, &face);
  for (int m = 0; m < CTUI_WM_WEB_MENUS; m++) {
    int col = ctui_wm_web_menu_col(m), w = ctui_wm_web_menu_width(m);
    const CTUI_CELL *c = m == g_menus.open ? &hi : &face;
    fill(self, comp, 0, col, w, c);
    menu_label(self, comp, 0, col + 1, ctui_wm_web_menu_title(m), c);
  }
}

/* the text tier's drop-down: box drawing round its items */
static void menu_render_text(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                             const CTUI_WM_WEB_ITEM *items, int n, int cur) {
  CTUI_CELL face, hi, dim;
  text_cells(&face, &hi, &dim);
  int w = self->w;
  for (int r = 0; r < self->h; r++) {
    fill(self, comp, r, 0, w, &face);
    int last = r == self->h - 1;
    const char *l = r == 0 ? "┌" : last ? "└" : "│";
    const char *rr = r == 0 ? "┐" : last ? "┘" : "│";
    ctui_widget_puts_cell(self, comp, r, 0, l, strlen(l), &dim);
    ctui_widget_puts_cell(self, comp, r, w - 1, rr, strlen(rr), &dim);
    if (r == 0 || last) {
      for (int k = 1; k < w - 1; k++) {
        ctui_widget_puts_cell(self, comp, r, k, "─", strlen("─"), &dim);
      }
      continue;
    }
    if (r - 1 >= n) {
      continue;
    }
    const CTUI_WM_WEB_ITEM *it = &items[r - 1];
    int sel = r - 1 == cur;
    int off = (it->flags & CTUI_WM_WEB_ITEM_OFF) != 0;
    const CTUI_CELL *c = sel ? &hi : off ? &dim : &face;
    if (it->flags & CTUI_WM_WEB_ITEM_SEP) {
      ctui_widget_puts_cell(self, comp, r, 0, "├", strlen("├"), &dim);
      ctui_widget_puts_cell(self, comp, r, w - 1, "┤", strlen("┤"), &dim);
      for (int k = 1; k < w - 1; k++) {
        ctui_widget_puts_cell(self, comp, r, k, "─", strlen("─"), &dim);
      }
      continue;
    }
    if (sel) {
      fill(self, comp, r, 1, w - 2, &hi);
    }
    if (it->flags & CTUI_WM_WEB_ITEM_CHECKED) {
      const char *mark = it->act == CTUI_WM_WEB_ACT_HISTORY ? "•" : "✓";
      ctui_widget_puts_cell(self, comp, r, 1, mark, strlen(mark), c);
    }
    menu_label(self, comp, r, 3, it->label, c);
    int kw = ctui_utf8_width(it->keys);
    if (kw && w - 2 - kw > 4) {
      ctui_widget_puts_cell(self, comp, r, w - 2 - kw, it->keys,
                            strlen(it->keys), c);
    }
  }
}

/* the open menu's drop-down: a raised box (95's) under its items, the
 * cursor's in the accent */
static void menu_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int level = *(const int *)self->widget_data, n = 0, *cur = NULL;
  const CTUI_WM_WEB_ITEM *items =
      ctui_wm_web_menus_level(&g_menus, level, &n, &cur);
  CTUI_WM_DRAWN_UNDER *under = &g_menu_under[level];
  if (items && !chrome(comp->cols) && self->w >= 4 && self->h >= 3) {
    if (under->nput) {
      ctui_wm_drawn_under_clear(under);
    }
    menu_render_text(self, comp, items, n, *cur);
    return;
  }
  ctui_wm_drawn_under_begin(under);
  if (!items || self->w < 4 || self->h < 1) {
    ctui_wm_drawn_under_end(under);
    return;
  }
  CTUI_CELL face = ctui_wm_pagelook_cell(g_text, g_face, 0);
  CTUI_CELL hi = ctui_wm_pagelook_cell(g_accent_text, g_accent, 0);
  CTUI_CELL dim = ctui_wm_pagelook_cell(g_dim, g_face, 0);
  for (int r = 0; r < self->h && r < n; r++) {
    const CTUI_WM_WEB_ITEM *it = &items[r];
    int sel = r == *cur;
    int off = (it->flags & CTUI_WM_WEB_ITEM_OFF) != 0;
    const CTUI_CELL *c = sel ? &hi : off ? &dim : &face;
    fill(self, comp, r, 0, self->w, &face);
    if (sel) {
      fill(self, comp, r, 1, self->w - 2, &hi);
    }
    if (it->flags & CTUI_WM_WEB_ITEM_SEP) {
      for (int k = 1; k < self->w - 1; k++) {
        ctui_widget_puts_cell(self, comp, r, k, "\xe2\x94\x80", 3, &dim);
      }
    } else {
      if (it->flags & CTUI_WM_WEB_ITEM_CHECKED) {
        const char *mark = it->act == CTUI_WM_WEB_ACT_HISTORY ? "\xe2\x80\xa2"
                                                              : "\xe2\x9c\x93";
        ctui_widget_puts_cell(self, comp, r, 1, mark, strlen(mark), c);
      }
      menu_label(self, comp, r, 3, it->label, c);
      int kw = ctui_utf8_width(it->keys);
      if (kw && self->w - 2 - kw > 4) {
        ctui_widget_puts_cell(self, comp, r, self->w - 2 - kw, it->keys,
                              strlen(it->keys), c);
      }
    }
    CTUI_WM_CONTROL box = {
        .kind = CTUI_WM_CTL_BOX,
        .span = self->w,
        .box = CTUI_WM_BOX_OUTSET,
        .sides = 0xf,
        .place = (uint8_t)((r == 0 ? CTUI_WM_BOX_TOP : 0) |
                           (r == self->h - 1 ? CTUI_WM_BOX_BOTTOM : 0) |
                           CTUI_WM_BOX_FLUSH | CTUI_WM_BOX_FLUSH_X |
                           CTUI_WM_BOX_THICK),
        .under = CTUI_WM_CTL_TINT | g_face,
        .fill = CTUI_WM_CTL_TINT | g_face};
    if (ctui_wm_drawn_under_z(under, self, r, 0, &box, self->w, 1,
                              CTUI_WM_DRAWN_UNDER_Z + 8 + level)) {
      /* its edges show where the cells are bare: all but the cursor's */
      bare(self, comp, r, 0, sel ? 1 : self->w,
           off || (it->flags & CTUI_WM_WEB_ITEM_SEP) ? g_dim : g_text, -1, -1);
      if (sel) {
        bare(self, comp, r, self->w - 1, 1, g_text, -1, -1);
      }
    }
  }
  ctui_wm_drawn_under_end(under);
}

/* the drop-down laid out again (opened, closed, another menu) */
static void menus_changed(void) {
  ctui_widget_init(&g_menu_w, g_app.comp);
  for (int k = 0; k < CTUI_WM_WEB_SUBMENUS; k++) {
    ctui_widget_init(&g_sub_w[k], g_app.comp);
  }
}

/* link's menu (a page's CSS-only one) dropped down under it, where the
 * chrome is drawn: 1 if it has one */
static int page_menu(int link) {
  CTUI_WM_PAGE *p = pg();
  const CTUI_WM_MARKUP_MENU *mn =
      p->view.doc ? ctui_wm_markup_menu_of(p->view.doc, link) : NULL;
  int row, col;
  if (!mn || ctui_wm_markup_view_link_cell(&p->view, link, &row, &col)) {
    return 0;
  }
  const char *labels[CTUI_WM_MARKUP_MENU_ITEMS] = {0};
  for (int i = 0; i < mn->nitems; i++) {
    labels[i] = mn->items[i].label;
  }
  p->view.sel = link;
  g_pm_link = link;
  g_pm_row = pg_w()->y + row + 1;
  g_pm_col = pg_w()->x + col;
  ctui_wm_web_menus_open_page(&g_menus, labels, mn->nitems);
  menus_changed();
  return 1;
}

static void edit(int on);
static void go_home(void);
static void did(int what);
static void site_ask(void);

/* Help's pages: ctui-web's own, shown like a page */
static const char KEYS_PAGE[] =
    "<html><head><title>ctui-web: keys</title></head><body><h1>Keys</h1>"
    "<table><tr><th>Key<th>What it does"
    "<tr><td>Tab / Shift+Tab<td>the next / previous link or form control"
    "<tr><td>Enter<td>follow the selected link; a control: tick it, choose "
    "it, type in it (in the Location field: Enter sets it), open its "
    "section, send its form"
    "<tr><td>Backspace, Alt+Left<td>back"
    "<tr><td>Alt+Right<td>forward"
    "<tr><td>Ctrl+R, F5<td>reload past the cache"
    "<tr><td>Esc<td>stop loading"
    "<tr><td>Ctrl+L, F6, g<td>the address bar"
    "<tr><td>Ctrl+O<td>a folder of files: the shown one's, else here"
    "<tr><td>r<td>reader mode on or off"
    "<tr><td>w / W<td>a page in frames: the next / previous frame"
    "<tr><td>t, F12<td>the dev console: Elements, Styles, Network, "
    "Console (1-4); d docks it under the page or at its right"
    "<tr><td>o<td>the link (else the page) in your browser"
    "<tr><td>y<td>copy the link's (else the page's) address"
    "<tr><td>Ctrl+D<td>bookmark the page"
    "<tr><td>K<td>the page's site's cookies: kept signed in, this session, "
    "never, or sign out"
    "<tr><td>F10, Alt+F/E/V/G/B/H<td>the menus"
    "<tr><td>q<td>quit</table></body></html>";

static const char ABOUT_PAGE[] =
    "<html><head><title>About ctui-web</title></head><body>"
    "<h1>ctui-web</h1><p>An opinionated mid-90s web browser in the look: "
    "Netscape Navigator 2 and 3 as the model, drawn in the terminal by "
    "<a href=\"https://github.com/kovidgoyal/kitty\">kitty</a>, part of "
    "ctui-wm.</p><hr><p>Pages are read, never run: no scripts. Their "
    "style sheets count where a terminal can follow them, their pictures "
    "come in 216 colours.</p></body></html>";

/* what a menu's item does */
static void menu_act(int act, int arg) {
  char url[4096];
  switch (act) {
  case CTUI_WM_WEB_ACT_OPEN:
    edit(1);
    break;
  case CTUI_WM_WEB_ACT_OPEN_FILE:
    open_file();
    break;
  case CTUI_WM_WEB_ACT_OUTSIDE:
    if (ctui_wm_page_link(pg(), url, sizeof url) == 0) {
      open_outside(url);
    }
    break;
  case CTUI_WM_WEB_ACT_QUIT:
    ctui_app_quit();
    break;
  case CTUI_WM_WEB_ACT_COOKIES:
    site_ask();
    break;
  case CTUI_WM_WEB_ACT_COPY:
    if (ctui_wm_page_link(pg(), url, sizeof url) == 0) {
      copy(url);
    }
    break;
  case CTUI_WM_WEB_ACT_RELOAD:
    ctui_wm_page_reload(&g_page);
    break;
  case CTUI_WM_WEB_ACT_STOP:
    stop_all();
    break;
  case CTUI_WM_WEB_ACT_READER:
    ctui_wm_page_set_reader(pg(), !pg()->reader);
    break;
  case CTUI_WM_WEB_ACT_SOURCE:
    ctui_wm_page_set_source(pg(), !pg()->source);
    status(0, pg()->source ? "the document's source" : "");
    break;
  case CTUI_WM_WEB_ACT_TREE: {
    CTUI_KEYPRESS_EVENT_DATA t = {.type = CTUI_KEY_CHAR, .ch = 't'};
    ctui_wm_inspector_key(&t);
    ctui_widget_init(&g_page_w, g_app.comp);
    ctui_widget_init(&g_tree_w, g_app.comp);
    break;
  }
  case CTUI_WM_WEB_ACT_BACK:
    did(page_back() ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_START);
    break;
  case CTUI_WM_WEB_ACT_FORWARD:
    page_forward();
    break;
  case CTUI_WM_WEB_ACT_HOME:
    go_home();
    break;
  case CTUI_WM_WEB_ACT_HISTORY:
    ctui_wm_page_go(&g_page, arg);
    break;
  case CTUI_WM_WEB_ACT_ADD_BOOKMARK:
    if (g_page.cur.url) {
      int rc =
          ctui_wm_bookmarks_add(&g_bookmarks, g_page.cur.url, g_page.title);
      status(rc < 0,
             rc > 0    ? "bookmarked: %s"
             : rc == 0 ? "already bookmarked: %s"
                       : "couldn't save the bookmarks (%s)",
             rc < 0 ? g_bookmarks.path : g_page.title);
    }
    break;
  case CTUI_WM_WEB_ACT_BOOKMARK:
    if (arg >= 0 && arg < g_bookmarks.n && g_bookmarks.b[arg].url) {
      go(g_bookmarks.b[arg].url);
    }
    break;
  case CTUI_WM_WEB_ACT_KEYS:
    ctui_wm_page_open(&g_page, "about:keys");
    break;
  case CTUI_WM_WEB_ACT_ABOUT:
    ctui_wm_page_open(&g_page, "about:ctui-web");
    break;
  case CTUI_WM_WEB_ACT_PAGE_ITEM: {
    CTUI_WM_PAGE *p = pg();
    const CTUI_WM_MARKUP_MENU *mn =
        p->view.doc ? ctui_wm_markup_menu_of(p->view.doc, g_pm_link) : NULL;
    if (mn && ctui_wm_markup_control(p->view.doc, g_pm_link) >= 0) {
      /* a select's option */
      did(ctui_wm_page_pick(p, g_pm_link, arg));
    } else if (mn && arg >= 0 && arg < mn->nitems && mn->items[arg].href) {
      did(ctui_wm_page_follow_url(p, mn->items[arg].href));
    }
    break;
  }
  default:
    break;
  }
}

/* a key for the menus (where the chrome is drawn): 1 if theirs */
static int menu_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_WEB_STATE st = menu_state();
  int was = g_menus.open, nsub = g_menus.nsub, act, arg;
  int rc = ctui_wm_web_menus_key(&g_menus, kp, &st, &act, &arg);
  if (g_menus.open != was || g_menus.nsub != nsub || rc == 2) {
    menus_changed();
  }
  if (rc == 2) {
    menu_act(act, arg);
  }
  return rc != 0;
}

/* the mouse over the menu bar or the drop-down: 1 if theirs. A title
 * pressed opens its menu (again: closes it), the pointer over another
 * title while one is open opens that one, over an item puts the cursor
 * there; an item is chosen when let go over it (95's), a press anywhere
 * else closes the menu. */
static int menu_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  /* in the text tier the bar is there only while a menu is open, and the
   * drop-down has a row of box drawing above its items */
  int text = !chrome(g_bar_w.w);
  int on_bar =
      m->row == g_bar_w.y && m->col >= g_bar_w.x &&
      (!text || (g_menus.open >= 0 && g_menus.open != CTUI_WM_WEB_MENU_PAGE));
  int title = on_bar ? ctui_wm_web_menu_at(m->col - g_bar_w.x) : -1;
  /* the deepest menu under the pointer (a submenu over the drop-down) */
  int lv = -1;
  for (int k = g_menus.open >= 0 ? g_menus.nsub : -1; k >= 0 && lv < 0; k--) {
    lv = ctui_widget_contains(menu_w(k), m->row, m->col) ? k : -1;
  }
  int in_drop = lv >= 0, n = 0, *sel = NULL;
  CTUI_WM_WEB_ITEM *items =
      in_drop ? ctui_wm_web_menus_level(&g_menus, lv, &n, &sel) : NULL;
  int item =
      items ? ctui_wm_web_menus_item_at(items, n, m->row - menu_w(lv)->y - text)
            : -1;
  int can = item >= 0 && !(items[item].flags & CTUI_WM_WEB_ITEM_OFF);
  CTUI_WM_WEB_STATE st;
  if (m->action == CTUI_MOUSE_MOTION) {
    if (g_menus.open < 0) {
      return 0;
    }
    if (title >= 0 && title != g_menus.open) {
      st = menu_state();
      ctui_wm_web_menus_open(&g_menus, title, &st);
      menus_changed();
    } else if (can) {
      *sel = item;
      /* over a folder: its submenu beside it; over anything else in this
       * menu: the deeper ones close */
      int open_here = g_menus.nsub > lv && g_menus.sub[lv].row == item;
      if (items[item].act == CTUI_WM_WEB_ACT_FOLDER && !open_here) {
        st = menu_state();
        ctui_wm_web_menus_sub(&g_menus, lv, item, items[item].arg, &st);
        menus_changed();
      } else if (items[item].act != CTUI_WM_WEB_ACT_FOLDER &&
                 g_menus.nsub > lv) {
        ctui_wm_web_menus_sub_close(&g_menus, lv);
        menus_changed();
      }
    }
    return 1;
  }
  if (m->button != 0 && m->action != CTUI_MOUSE_RELEASE) {
    return g_menus.open >= 0 && (in_drop || on_bar);
  }
  if (m->action == CTUI_MOUSE_PRESS) {
    if (title >= 0) {
      if (title == g_menus.open) {
        ctui_wm_web_menus_close(&g_menus);
      } else {
        st = menu_state();
        ctui_wm_web_menus_open(&g_menus, title, &st);
      }
      menus_changed();
      return 1;
    }
    if (g_menus.open >= 0 && !in_drop) {
      ctui_wm_web_menus_close(&g_menus);
      menus_changed();
      return 1; /* the press only closes it */
    }
    return in_drop;
  }
  if (m->action == CTUI_MOUSE_RELEASE && can) {
    if (items[item].act == CTUI_WM_WEB_ACT_FOLDER) {
      /* let go over a folder: its submenu (open already, or now) */
      if (!(g_menus.nsub > lv && g_menus.sub[lv].row == item)) {
        st = menu_state();
        ctui_wm_web_menus_sub(&g_menus, lv, item, items[item].arg, &st);
        menus_changed();
      }
      return 1;
    }
    int act = items[item].act, arg = items[item].arg;
    ctui_wm_web_menus_close(&g_menus);
    menus_changed();
    menu_act(act, arg);
    return 1;
  }
  return in_drop;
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
  for (int r = 0; r < MENU_ROWS + CHROME_ROWS; r++) {
    fill(self, comp, r, 0, self->w, &face);
  }
  menu_bar_draw(self, comp);
  const int R = MENU_ROWS; /* the toolbar's first row */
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
    ctui_widget_puts_cell(self, comp, R + 1, col + (TB_COLS - lw) / 2,
                          labels[b], strlen(labels[b]), &face);
    if (ctui_wm_drawn_under_rows(&g_bar_under, self, R, col, &c, TB_COLS,
                                 TB_ROWS)) {
      for (int r = 0; r < TB_ROWS; r++) {
        bare(self, comp, R + r, col, TB_COLS, on ? g_text : g_dim, -1, -1);
      }
    } else if (!on) {
      recolour(self, comp, R + 1, col, TB_COLS, g_dim, g_face, -1, -1, 0, 0);
    }
  }
  int tc = throb_cols(), tcol = self->w - tc;
  /* a field being typed in: what it is, in the label's place */
  const char *loc = g_editing == EDIT_FIELD ? g_field_label : LOC_LABEL;
  size_t n = 0;
  for (int w = 0, cw; loc[n];) {
    size_t k = ctui_utf8_cluster(loc + n, strlen(loc + n), NULL, &cw);
    if (k == 0 || w + cw > LOC_COL - 2) {
      break;
    }
    w += cw;
    n += k;
  }
  ctui_widget_puts_cell(self, comp, R + 2, 1, loc, n, &face);
  int fw = tcol - 1 - LOC_COL;
  CTUI_WM_CONTROL field = {.kind = CTUI_WM_CTL_FIELD};
  addr_follow();
  g_addr.style = st;
  g_addr.placeholder = g_editing == EDIT_FIELD
                           ? g_field_label
                           : "an address, or words to search";
  ctui_entry_draw(self, comp, R + 2, LOC_COL + 1, fw - 2, &g_addr, g_editing);
  if (ctui_wm_drawn_under(&g_bar_under, self, R + 2, LOC_COL, &field, fw)) {
    bare(self, comp, R + 2, LOC_COL, fw, g_editing ? g_text : g_dim, st->sel_fg,
         st->sel_bg);
  } else {
    recolour(self, comp, R + 2, LOC_COL, fw, g_editing ? g_text : g_dim,
             g_field, st->sel_fg, st->sel_bg, g_accent_text, g_accent);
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
  ctui_wm_drawn_put(self, comp, R, tcol, id, tc, CHROME_ROWS, st->bg);
  for (int r = 0; r < CHROME_ROWS; r++) {
    recolour(self, comp, R + r, tcol, tc, g_text, g_face, -1, -1, 0, 0);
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
  if (g_menus.open >= 0 && g_menus.open != CTUI_WM_WEB_MENU_PAGE) {
    menu_bar_text(self, comp);
    return;
  }
  const CTUI_STYLE *st = &g_sh->style;
  CTUI_CELL face = g_look ? ctui_wm_pagelook_cell(g_text, g_face, 0)
                          : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  fill(self, comp, 0, 0, self->w, &face);
  static const CTUI_WM_GLYPH glyphs[BTNS] = {
      CTUI_WM_GLYPH_BACK, CTUI_WM_GLYPH_PLAY, CTUI_WM_GLYPH_REFRESH};
  static const char *const texts[BTNS] = {"◀", "▶", "↻"};
  for (int b = 0; b < BTNS; b++) {
    int loading = b == BTN_LOAD && (g_page.job || g_loading);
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
  g_addr.placeholder = g_editing == EDIT_FIELD
                           ? g_field_label
                           : "an address, or words to search";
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
  CTUI_WM_PAGE *pp = ctx;
  const CTUI_WM_PAGE_PIC *c = ctui_wm_page_picture(pp, img);
  if (!c) {
    return 0;
  }
  uint64_t key = 0xcbf29ce484222325ULL;
  for (const unsigned char *s = (const unsigned char *)c->url; *s; s++) {
    key = (key ^ *s) * 0x100000001b3ULL;
  }
  const CTUI_WM_MARKUP_IMAGE *im;
  int n = pp->view.doc ? ctui_wm_markup_images(pp->view.doc, &im) : 0;
  int fit = img >= 0 && img < n ? im[img].fit : CTUI_WM_CSS_FIT_FILL;
  return ctui_wm_pagectl_animation(c->rgba, c->w, c->h, c->gap0, c->more,
                                   c->nmore, fit, key, cols, rows);
}

static void page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  /* <blink> and <marquee> move by it */
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  long long now = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
  if (ctui_wm_panes_sync(&g_page)) {
    hover(-1);
  }
  if (ctui_wm_panes_count()) {
    /* a frameset: its frames in panes, the lines between */
    ctui_wm_drawn_under_clear(&g_under);
    CTUI_CELL line =
        g_look ? ctui_wm_pagelook_cell(g_dim, g_face, 0)
               : (CTUI_CELL){.fg = g_sh->style.dim_fg, .bg = g_sh->style.bg};
    CTUI_CELL focus =
        g_look ? ctui_wm_pagelook_cell(g_accent, g_face, 0)
               : (CTUI_CELL){.fg = g_sh->style.title_fg, .bg = g_sh->style.bg};
    ctui_wm_panes_draw(self, comp, g_field, &line, &focus, now);
    return;
  }
  if (g_page.view.doc) {
    if (ctui_wm_iframes_sync(&g_page)) {
      hover(-1);
    }
    g_page.view.clock_ms = now;
    ctui_wm_pagectl_draw(&g_page.view, self, comp, &g_under, g_field);
    ctui_wm_iframes_draw(&g_page, self, comp, g_field, now);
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
  return g_editing == EDIT_FIELD
             ? "the page's field: Enter sets it (a form with one sends it) · "
               "Esc leaves it"
         : g_editing ? "Enter go · Esc back to the page"
         : ihint     ? ihint
         : w >= 130
             ? "Tab links · Enter follow · ⌫ back · r reader · s select · "
               "t console · F10 menus · ^L address · q quit"
         : w >= 90 ? "Tab links · ⌫ back · r reader · s select · t console"
                   : "⌫ back · ^L go";
}

/* the link the status line names: the pointer's, else the selected one
 * (-1 none) */
static int status_link(CTUI_WM_PAGE **p) {
  CTUI_WM_PAGE *h = g_hover_pg ? g_hover_pg : pg();
  if (ctui_wm_markup_view_link_url(&h->view, g_hover)) {
    *p = h;
    return g_hover;
  }
  *p = pg();
  return ctui_wm_markup_view_link_url(&pg()->view, pg()->view.sel)
             ? pg()->view.sel
             : -1;
}

/* n bytes as Netscape counted them */
static long long kilo(long long n) { return (n + 1023) / 1024; }

/* what control link ln does, as the status line says it: 1, or 0 when
 * it's a plain link */
static int control_says(CTUI_WM_PAGE *p, int ln, char *what, size_t cap) {
  const CTUI_WM_MARKUP *doc = p->view.doc;
  int e = doc ? ctui_wm_markup_control(doc, ln) : -1;
  const CTUI_WM_DOM *d = doc ? ctui_wm_markup_dom(doc) : NULL;
  if (e < 0 || !d) {
    return 0;
  }
  const char *nm = ctui_wm_dom_name(d, e);
  if (!strcmp(nm, "summary")) {
    int open = ctui_wm_dom_attr(d, d->nodes[e].parent, "open") != NULL;
    snprintf(what, cap,
             open ? "▾ closes this section" : "▸ opens this section");
    return 1;
  }
  if (!strcmp(nm, "label")) {
    int c = ctui_wm_markup_label_for(d, e);
    e = c >= 0 ? c : e;
    nm = ctui_wm_dom_name(d, e);
  }
  const char *t = ctui_wm_dom_attr(d, e, "type");
  t = t ? t : !strcmp(nm, "button") ? "submit" : "text";
  char abs[4096];
  int f = e;
  while (f > 0 && strcmp(ctui_wm_dom_name(d, f), "form")) {
    f = d->nodes[f].parent;
  }
  const char *action = f > 0 ? ctui_wm_dom_attr(d, f, "action") : NULL;
  if (!strcmp(nm, "select")) {
    snprintf(what, cap, "a drop-down: Enter or a click shows its choices");
  } else if (!strcmp(nm, "textarea")) {
    snprintf(what, cap, "a text area: Enter or a click to type in it");
  } else if (!strcasecmp(t, "checkbox")) {
    snprintf(what, cap, "a check box: Enter or a click ticks it");
  } else if (!strcasecmp(t, "radio")) {
    snprintf(what, cap, "a radio button: Enter or a click chooses it");
  } else if (!strcasecmp(t, "reset")) {
    snprintf(what, cap, "Reset: the form back as it came");
  } else if (!strcasecmp(t, "submit") || !strcasecmp(t, "image")) {
    snprintf(what, cap, "Submit: sends the form to %s",
             ctui_wm_page_resolve(p, action ? action : "", abs, sizeof abs) == 0
                 ? abs
                 : "this page");
  } else {
    snprintf(what, cap, "a text field: Enter or a click to type in it");
  }
  return 1;
}

/* what the status line says into what (cap bytes); 1 if it's an error.
 * netscape: a 90s browser's words while a page comes and once it's done */
static int status_what(char *what, size_t cap, int netscape) {
  CTUI_WM_PAGE *lp;
  int ln = status_link(&lp);
  const char *link = ctui_wm_markup_view_link_url(&lp->view, ln);
  /* its title= first, as a tooltip would say it */
  const char *title = ctui_wm_markup_view_link_title(&lp->view, ln);
  char abs[4096];
  const char *found = ctui_wm_inspector_status();
  long long got, total;
  int left = ctui_wm_page_loading(&g_page, &got, &total);
  left += ctui_wm_panes_loading(&got, &total);
  left += ctui_wm_iframes_loading(&got, &total);
  const char *err = g_page.err[0] ? g_page.err : pg()->err;
  if (g_status[0]) {
    snprintf(what, cap, "%s", g_status);
    return g_status_err;
  }
  if (found) {
    snprintf(what, cap, "%s", found);
  } else if (err[0]) {
    snprintf(what, cap, "%s", err);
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
  } else if (control_says(lp, ln, what, cap)) {
    return 0;
  } else if (link && ctui_wm_page_resolve(lp, link, abs, sizeof abs) == 0) {
    snprintf(what, cap, "%s%s%s%s", netscape ? "" : "→ ", title ? title : "",
             title ? " — " : "", abs);
  } else if (ctui_wm_iframes_name()[0]) {
    snprintf(what, cap, "%s — in the frame: %s  (w: the next one)",
             g_page.title, ctui_wm_iframes_name());
  } else if (g_page.cur.url && netscape) {
    snprintf(what, cap, "Document: Done");
  } else if (ctui_wm_panes_count()) {
    snprintf(what, cap, "%s — frame: %s  (w: the next frame)", g_page.title,
             ctui_wm_panes_name());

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
  left += ctui_wm_panes_loading(&got, &total);
  left += ctui_wm_iframes_loading(&got, &total);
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
  /* pictures at their own size in the cells kitty says it has (a font
   * size changed comes with a resize) */
  static int cw, ch;
  int w = 0, h = 0;
  if (ctui_wm_drawn_on() && ctui_wm_drawn_cell_px(&w, &h) == 0 &&
      (w != cw || h != ch)) {
    cw = w;
    ch = h;
    ctui_wm_markup_set_cell(w, h);
    ctui_wm_markup_view_relayout(&g_page.view);
  }
  self->x = 0;
  self->y = top_rows(comp->cols);
  self->w = comp->cols - ctui_wm_inspector_width(comp->cols);
  self->h = page_rows(comp) - ctui_wm_inspector_height(page_rows(comp));
}

/* the dev console: under the page (the default), or at its right */
static void tree_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int rows = page_rows(comp), under = ctui_wm_inspector_height(rows);
  self->w = under ? comp->cols : ctui_wm_inspector_width(comp->cols);
  self->x = comp->cols - self->w;
  self->h = under ? under : self->w ? rows : 0;
  self->y = top_rows(comp->cols) + rows - self->h;
}

/* the page and the console laid out again if the console came, went or
 * moved since shape */
static void console_moved(int shape) {
  if (ctui_wm_inspector_shape() != shape) {
    ctui_widget_init(&g_page_w, g_app.comp);
    ctui_widget_init(&g_tree_w, g_app.comp);
  }
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows > 1 ? comp->rows - 1 : 0;
  self->w = comp->cols;
  self->h = 1;
}

/* --- input --- */

/* the page's text field (its field) typed into in the address bar, its
 * text there to begin with, what it is before it */
static void field_edit(void) {
  CTUI_WM_BUF v = {0}, label = {0};
  ctui_wm_markup_control_value(pg()->view.doc, pg()->field, &v, &label);
  snprintf(g_field_label, sizeof g_field_label, "%s",
           label.s && label.len ? label.s : "Text:");
  g_editing = EDIT_FIELD;
  ctui_entry_set(&g_addr, v.s ? v.s : "");
  free(v.s);
  free(label.s);
  status(0, "");
}

/* --- cookies and forms sent (the privacy rules: web/cookies.h) --- */

static const char *const POLICY_SAYS[] = {
    "not decided: its cookies are dropped", "allowed till ctui-web closes",
    "kept signed in (on disk)", "never allowed"};

/* p's form sent */
static void post_send(CTUI_WM_PAGE *p) {
  char site[256];
  if (ctui_wm_page_post(p) != 0) {
    status(1, "the form can't be sent");
  } else if (g_jar && ctui_wm_cookies_url_site(p->want ? p->want : "", site,
                                               sizeof site) == 0) {
    status(0, "form sent to %s", site);
  }
}

/* p's form waiting: sent at once over https to a site decided about,
 * else asked about first -- cookies for an undecided site (a sign-in
 * wants them), a plain http connection (what's typed can be read on
 * the way) */
static void post_ask(CTUI_WM_PAGE *p) {
  if (!p->post_url) {
    return;
  }
  int plain = !strncasecmp(p->post_url, "http://", 7);
  int policy = CTUI_WM_COOKIES_NEVER;
  if (g_jar && ctui_wm_cookies_url_site(p->post_url, g_dlg_site,
                                        sizeof g_dlg_site) == 0) {
    policy = ctui_wm_cookies_policy(g_jar, g_dlg_site);
  }
  if (!plain && policy != CTUI_WM_COOKIES_ASK) {
    post_send(p);
    return;
  }
  const char *clear =
      plain ? "This form goes over a plain connection (http): what's in it, "
              "a password too, can be read on the way."
            : "";
  g_dlg = (CTUI_DIALOG){.title = plain ? "Security Information" : "Cookies",
                        .text = g_dlg_text,
                        .progress = -1,
                        .width = 60,
                        .style = &g_sh->style,
                        .open = 1};
  if (policy == CTUI_WM_COOKIES_ASK) {
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "Sending this form to %s. If it signs you in, the site needs "
             "cookies to know you from page to page: kept signed in (on disk "
             "till you sign out), for this session, or never. %s",
             g_dlg_site, clear);
    g_dlg.buttons[0] = "Keep me signed in";
    g_dlg.buttons[1] = "This session";
    g_dlg.buttons[2] = "Never";
    g_dlg.buttons[3] = "Cancel";
    g_dlg.button_count = 4;
    g_dlg.focus = 1;
  } else {
    snprintf(g_dlg_text, sizeof g_dlg_text, "%s Send it anyway?", clear);
    g_dlg.buttons[0] = "Send Anyway";
    g_dlg.buttons[1] = "Cancel";
    g_dlg.button_count = 2;
    g_dlg.focus = 1;
  }
  g_dlg_kind = DLG_POST;
  g_dlg_page = p;
}

/* the shown page's site's cookies: what they are now, and a choice */
static void site_ask(void) {
  const char *u = pg()->cur.url;
  if (!g_jar || !u ||
      ctui_wm_cookies_url_site(u, g_dlg_site, sizeof g_dlg_site) != 0) {
    status(1, "this page has no site to keep cookies for");
    return;
  }
  int policy = ctui_wm_cookies_policy(g_jar, g_dlg_site);
  int n = ctui_wm_cookies_count(g_jar, g_dlg_site, (long long)time(NULL));
  int wanted = ctui_wm_cookies_wanted(g_jar, g_dlg_site);
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "%s: %s; %d cookie%s held.%s Another site's cookies are never "
           "kept nor sent, whatever this says.",
           g_dlg_site, POLICY_SAYS[policy], n, n == 1 ? "" : "s",
           wanted ? " It has tried to set some." : "");
  ctui_wm_cookies_asked(g_jar, g_dlg_site);
  g_dlg = (CTUI_DIALOG){.title = "Cookies",
                        .text = g_dlg_text,
                        .buttons = {"Keep signed in", "This session", "Never",
                                    "Sign out", "Cancel"},
                        .button_count = 5,
                        .focus = 4,
                        .progress = -1,
                        .width = 60,
                        .style = &g_sh->style,
                        .open = 1};
  g_dlg_kind = DLG_SITE;
}

/* the box answered: button (-1 cancelled) */
static void dlg_done(int button) {
  static const int POLICY[] = {CTUI_WM_COOKIES_KEEP, CTUI_WM_COOKIES_ALLOW,
                               CTUI_WM_COOKIES_NEVER};
  if (g_dlg_kind == DLG_POST) {
    CTUI_WM_PAGE *p = g_dlg_page;
    g_dlg_page = NULL;
    int cancel = button < 0 || button == g_dlg.button_count - 1;
    if (cancel) {
      ctui_wm_page_post_drop(p);
      status(0, "the form wasn't sent");
      return;
    }
    if (g_dlg.button_count > 2 && g_jar) {
      ctui_wm_cookies_decide(g_jar, g_dlg_site, POLICY[button]);
    }
    post_send(p);
    return;
  }
  if (button < 0 || button > 3 || !g_jar) {
    status(0, "");
    return;
  }
  if (button == 3) {
    ctui_wm_cookies_forget(g_jar, g_dlg_site);
    ctui_wm_cookies_save(g_jar);
    status(0, "signed out of %s: its cookies dropped", g_dlg_site);
    return;
  }
  int was = ctui_wm_cookies_policy(g_jar, g_dlg_site);
  if (ctui_wm_cookies_decide(g_jar, g_dlg_site, POLICY[button]) != 0) {
    status(1, "%s: decided, but the list couldn't be written", g_dlg_site);
  } else {
    status(0, "%s: %s", g_dlg_site, POLICY_SAYS[POLICY[button]]);
  }
  ctui_wm_cookies_save(g_jar);
  /* newly allowed: the page again, so the site can set them */
  if (was != CTUI_WM_COOKIES_ALLOW && was != CTUI_WM_COOKIES_KEEP &&
      POLICY[button] != CTUI_WM_COOKIES_NEVER && pg()->cur.url) {
    ctui_wm_page_reload(pg());
  }
}

static void dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_dlg.open) {
    ctui_dialog_render(self, comp);
  }
}

static void dlg_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

/* a site that tried to set cookies while undecided: said once a visit
 * to it (K's box says it too, until it's decided) */
static void cookie_hint(void) {
  static char said[256];
  char site[256];
  const char *u = g_page.cur.url;
  if (!g_jar || !u || ctui_wm_cookies_url_site(u, site, sizeof site) != 0) {
    return;
  }
  if (strcmp(site, said) && !g_editing && ctui_wm_cookies_wanted(g_jar, site)) {
    snprintf(said, sizeof said, "%s", site);
    status(0, "%s wants cookies: K decides", site);
  } else if (strcmp(site, said)) {
    said[0] = '\0';
  }
}

static void did(int what) {
  if (what == CTUI_WM_PAGE_OUTSIDE) {
    if (!strncmp(pg()->outside, "http", 4)) {
      open_outside(pg()->outside);
    } else {
      status(0, "%s: o opens it outside", pg()->outside);
    }
  } else if (what == CTUI_WM_PAGE_FIELD) {
    field_edit();
  } else if (what == CTUI_WM_PAGE_POST) {
    post_ask(pg());
  } else if (what == CTUI_WM_PAGE_START) {
    status(0, "nothing before this page");
  } else if (what == CTUI_WM_PAGE_DONE) {
    status(0, "");
  }
}

static void edit(int on) {
  g_editing = on ? EDIT_ADDR : EDIT_NONE;
  pg()->field = -1;
  if (on) {
    ctui_entry_set(&g_addr, g_page.cur.url ? g_page.cur.url : "");
  }
}

/* the link under the pointer: link (-1 none), kitty's hand over one */
static void hover(int link) {
  g_hover = link;
  g_hover_pg = NULL;
  if ((link >= 0) != g_hand) {
    g_hand = link >= 0;
    /* OSC 22: kitty's pointer shapes, pushed and popped */
    fputs(g_hand ? "\x1b]22;>pointer\x1b\\" : "\x1b]22;<\x1b\\", stdout);
    fflush(stdout);
  }
}

/* the home page (n7) */
static void go_home(void) {
  if (ctui_wm_page_open(&g_page, "about:home") == 0) {
    status(0, "");
  } else {
    edit(1);
  }
}

/* ctui-web's own pages (page.h's local): about:home (the user's
 * home.html, else the shipped one), about:home-90s, about:search (a
 * search sent from the home page), about:keys, about:ctui-web */
static int local_page(void *ctx, const char *url, CTUI_WM_BUF *html, char *to,
                      size_t cap) {
  (void)ctx;
  if (!strncasecmp(url, "about:search", 12)) {
    return ctui_wm_web_home_search(url, &g_sites, to, cap) == 0 ? 1 : -1;
  }
  char u[64];
  snprintf(u, sizeof u, "%.*s", (int)strcspn(url, "?#"), url);
  if (!strcasecmp(u, "about:keys") || !strcasecmp(u, "about:ctui-web")) {
    const char *p = !strcasecmp(u, "about:keys") ? KEYS_PAGE : ABOUT_PAGE;
    ctui_wm_buf_add(html, p, strlen(p));
    return 0;
  }
  int own = !strcasecmp(u, "about:home");
  if (!own && strcasecmp(u, "about:home-90s")) {
    return -1;
  }
  char path[4096], dir[4096], hits[4096];
  char *mine = NULL;
  size_t n = 0;
  FILE *f = own && ctui_wm_web_home_path("home.html", path, sizeof path) == 0
                ? fopen(path, "rb")
                : NULL;
  if (f) {
    mine = malloc(4 << 20);
    n = mine ? fread(mine, 1, 4 << 20, f) : 0;
    fclose(f);
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = '\0';
  }
  const char *src = mine  ? mine
                    : own ? ctui_wm_web_home_default
                          : ctui_wm_web_home_90s;
  n = mine ? n : strlen(src);
  CTUI_WM_WEB_HOME h = {
      .bookmarks = g_bookmarks.b,
      .nbookmarks = g_bookmarks.n,
      .sites = &g_sites,
      .recent = &g_recent,
      .now = (long long)time(NULL),
      .dir = mine ? dir : NULL,
      /* $XDG_STATE_HOME/ctui-web/home-hits */
      .hits_path = ctui_wm_cookies_path("home-hits", hits, sizeof hits) == 0
                       ? hits
                       : NULL,
      .hits = 1};
  ctui_wm_web_home_expand(src, n, &h, html);
  free(mine);
  return 0;
}

/* the page shown, with its title, among the recent ones (once a showing) */
static void remember(void) {
  static char *last;
  const char *u = g_page.cur.url;
  if (!u || strncasecmp(u, "http", 4) || (last && !strcmp(last, u))) {
    return;
  }
  free(last);
  last = strdup(u);
  ctui_wm_web_recent_add(&g_recent, u, g_page.title, (long long)time(NULL));
}

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  hover(-1); /* a key moves the page under the pointer, or another comes */
  if (g_dlg.open) {
    int r = ctui_dialog_key(&g_dlg, kp);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      dlg_done(r == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (g_editing) {
    if (kp->type == CTUI_KEY_ENTER) {
      char in[sizeof g_addr_text];
      snprintf(in, sizeof in, "%s", g_addr_text);
      if (g_editing == EDIT_FIELD) {
        g_editing = EDIT_NONE;
        did(ctui_wm_page_field_text(pg(), in));
      } else {
        edit(0);
        go(in);
      }
    } else if (kp->type == CTUI_KEY_ESC) {
      edit(0);
    } else {
      ctui_entry_key(&g_addr, kp);
    }
    return 1;
  }
  if (menu_key(kp)) {
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR &&
      (kp->ch == 0x04 ||
       ((kp->mods & CTUI_MOD_CTRL) && (kp->ch == 'd' || kp->ch == 'D')))) {
    menu_act(CTUI_WM_WEB_ACT_ADD_BOOKMARK, 0);
    return 1;
  }
  int shape = ctui_wm_inspector_shape();
  if (ctui_wm_inspector_key(kp)) {
    console_moved(shape);
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR &&
      (kp->ch == 0x0f ||
       ((kp->mods & CTUI_MOD_CTRL) && (kp->ch == 'o' || kp->ch == 'O')))) {
    open_file();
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
  if (is_char(kp, 'K')) {
    site_ask();
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC && !g_page.job && !g_loading &&
      ctui_wm_appshell_esc_quits(g_sh)) {
    ctui_app_quit();
    return 1;
  }
  char url[4096];
  CTUI_WM_PAGE *p = pg();
  if (is_char(kp, 'w') || is_char(kp, 'W')) {
    if (ctui_wm_panes_count()) {
      ctui_wm_panes_cycle(kp->ch == 'W' ? -1 : 1);
    } else {
      ctui_wm_iframes_cycle(kp->ch == 'W' ? -1 : 1);
    }
    status(0, "");
    return 1;
  }
  if (is_char(kp, 'o')) {
    if (p->err[0] && p->outside[0] && !p->job) {
      open_outside(p->outside);
    } else if (ctui_wm_page_link(p, url, sizeof url) == 0) {
      open_outside(url);
    }
    return 1;
  }
  if (is_char(kp, 'y')) {
    if (ctui_wm_page_link(p, url, sizeof url) == 0) {
      copy(url);
    }
    return 1;
  }
  if (is_char(kp, 'r')) {
    ctui_wm_page_set_reader(p, !p->reader);
    status(0, p->reader ? "reader mode: the page's content" : "the whole page");
    return 1;
  }
  if (is_char(kp, 'j') || is_char(kp, 'k')) {
    CTUI_KEYPRESS_EVENT_DATA k = {.type = kp->ch == 'j' ? CTUI_KEY_DOWN
                                                        : CTUI_KEY_UP};
    ctui_wm_markup_view_key(&p->view, &k);
    return 1;
  }
  /* a link a page's menu drops from: the menu, not the link */
  if (kp->type == CTUI_KEY_ENTER && !kp->mods && page_menu(p->view.sel)) {
    return 1;
  }
  /* in frames: back and forward through the frames' history */
  int alt = (kp->mods & CTUI_MOD_ALT) != 0;
  if (p != &g_page && ((kp->type == CTUI_KEY_CHAR && !alt &&
                        (kp->ch == 0x7F || kp->ch == 0x08)) ||
                       (alt && kp->type == CTUI_KEY_LEFT))) {
    did(page_back() ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_START);
    return 1;
  }
  if (p != &g_page && alt && kp->type == CTUI_KEY_RIGHT) {
    page_forward();
    return 1;
  }
  int what = ctui_wm_page_key(p, kp);
  /* reload and Esc: the frameset's too */
  if (kp->type == CTUI_KEY_ESC && what == CTUI_WM_PAGE_NONE) {
    stop_all();
  }
  did(what);
  return what != CTUI_WM_PAGE_NONE;
}

/* a toolbar button pressed */
static void tb_act(int b) {
  switch (b) {
  case TB_BACK:
    did(page_back() ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_START);
    break;
  case TB_FWD:
    page_forward();
    break;
  case TB_RELOAD:
    ctui_wm_page_reload(&g_page);
    break;
  case TB_HOME:
    go_home();
    break;
  case TB_STOP:
    stop_all();
    break;
  default:
    break;
  }
}

/* the drawn chrome's toolbar: a button held down and let go over it (as
 * 95's), the field clicked into */
static int chrome_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  int row = m->row - g_bar_w.y - MENU_ROWS, col = m->col - g_bar_w.x;
  int b = row >= 0 && row < TB_ROWS && col < TBS * TB_COLS ? col / TB_COLS : -1;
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

/* the page drawn at screen cell (row, col): a frame's (focus: it gets
 * the keys), else the page's own; *w where it's drawn */
static CTUI_WM_PAGE *page_at(int row, int col, CTUI_WIDGET **w, int focus) {
  if (ctui_wm_panes_count()) {
    CTUI_WM_PAGE *p = ctui_wm_panes_at(row, col, w, focus);
    if (p) {
      return p;
    }
  }
  CTUI_WM_PAGE *f = ctui_wm_iframes_at(row, col, w, focus);
  if (f) {
    return f;
  }
  *w = &g_page_w;
  return &g_page;
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (g_dlg.open) {
    int r = ctui_dialog_mouse(&g_dlg, m);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      dlg_done(r == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  ctui_wm_panes_sync(&g_page);
  /* the mouse's own back / forward, anywhere in the window */
  if (m->button == CTUI_MOUSE_BUTTON_BACK ||
      m->button == CTUI_MOUSE_BUTTON_FORWARD) {
    if (m->action == CTUI_MOUSE_PRESS) {
      if (g_editing) {
        edit(0);
      }
      tb_act(m->button == CTUI_MOUSE_BUTTON_BACK ? TB_BACK : TB_FWD);
    }
    return 1;
  }
  if (menu_mouse(m)) {
    return 1;
  }
  CTUI_WIDGET *pw;
  CTUI_WM_PAGE *p = page_at(m->row, m->col, &pw, 0);
  if (m->action == CTUI_MOUSE_MOTION) {
    int link = ctui_wm_markup_view_link_at(&p->view, pw, m->row, m->col);
    if (link != g_hover || (link >= 0 && p != g_hover_pg)) {
      hover(link);
      g_hover_pg = link >= 0 ? p : NULL;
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
        did(page_back() ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_START);
      } else if (b == BTN_FWD) {
        page_forward();
      } else if (g_page.job || g_loading) {
        stop_all();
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
  int shape = ctui_wm_inspector_shape();
  if (ctui_wm_inspector_mouse(&g_tree_w, m)) {
    console_moved(shape);
    return 1;
  }
  CTUI_WM_PAGE *had = pg();
  if (m->action == CTUI_MOUSE_PRESS) {
    /* a click in a frame gives it the keys */
    p = page_at(m->row, m->col, &pw, 1);
  }
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
      page_menu(ctui_wm_markup_view_link_at(&p->view, pw, m->row, m->col))) {
    return 1;
  }
  int what = ctui_wm_page_mouse(p, pw, m);
  did(what);
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    /* another link under the pointer, maybe */
    int link = ctui_wm_markup_view_link_at(&p->view, pw, m->row, m->col);
    hover(link);
    g_hover_pg = link >= 0 ? p : NULL;
  }
  return what != CTUI_WM_PAGE_NONE || pg() != had;
}

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  hover(-1); /* the page under the pointer may be another */
  CTUI_WM_FETCHED r;
  while (ctui_wm_fetch_take(g_fx, &r)) {
    if (!ctui_wm_page_take(&g_page, &r) && !ctui_wm_panes_take(&r) &&
        !ctui_wm_iframes_take(&r)) {
      ctui_wm_fetched_free(&r);
    }
  }
  if (g_jar) {
    cookie_hint();
    ctui_wm_cookies_save(g_jar);
  }
  remember();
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
  loading += ctui_wm_panes_loading(&got, &total);
  loading += ctui_wm_iframes_loading(&got, &total);
  changed |= !loading != !g_loading;
  g_loading = loading;
  if (loading && chrome(g_bar_w.w)) {
    g_frame++;
    changed = 1;
  }
  /* a <blink> or <marquee> shown: on with them */
  return changed || g_page.view.moving || ctui_wm_panes_moving() ||
         ctui_wm_iframes_moving();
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

/* a frame's page made like the page's own (panes.h): its colours, the
 * links followed, its pictures */
static void frame_setup(CTUI_WM_PAGE *p) {
  /* first-party: the top page's site's cookies only */
  if (!g_page.cur.url ||
      ctui_wm_cookies_url_site(g_page.cur.url, p->party, sizeof p->party)) {
    snprintf(p->party, sizeof p->party, "-");
  }
  p->view.style = g_page.view.style;
  p->view.roles = g_page.view.roles;
  p->visited = g_page.visited;
  p->img = g_page.img;
  p->svg = g_page.svg;
  if (g_page.view.picture) {
    p->view.picture = picture;
    p->view.picture_ctx = p;
  }
}

/* a frame's link aimed at the top (_top, _blank, ...): the page's own */
static void frame_top(const char *url) {
  if (ctui_wm_page_open(&g_page, url) != 0) {
    status(1, "can't open %s", url);
  }
}

/* the SVG decoder (plugins/svg: librsvg, ~12 MB), loaded the first time a
 * page has an SVG; NULL from then on if it can't be */
static const CTUI_WM_IMAGE_OPS *svg_ops(void) {
  static const CTUI_WM_IMAGE_OPS *ops;
  static int tried;
  if (!tried) {
    tried = 1;
    char err[256];
    const CTUI_WM_PLUGIN *svg =
        ctui_wm_plugin_load("svg", NULL, err, sizeof err);
    ops = svg ? svg->image : NULL;
    if (!ops) {
      ctui_logf(E_WRN, "[CTUI_WM:WEB] - no SVG pictures: %s\n",
                svg ? "no image slot" : err);
    }
  }
  return ops;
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
  char spath[4096], jpath[4096];
  g_jar = ctui_wm_cookies_new(
      ctui_wm_cookies_path("cookie-sites", spath, sizeof spath) == 0 ? spath
                                                                     : NULL,
      ctui_wm_cookies_path("cookies.txt", jpath, sizeof jpath) == 0 ? jpath
                                                                    : NULL);
  if (g_jar) {
    ctui_wm_fetch_cookies(g_fx, g_jar);
  }
  ctui_wm_page_init(&g_page, g_fx);
  char vpath[4096];
  if (ctui_wm_visited_open(
          &g_visited,
          ctui_wm_visited_path(vpath, sizeof vpath) == 0 ? vpath : NULL) == 0) {
    g_page.visited = &g_visited;
  }
  ctui_wm_sites_load(&g_sites);
  char bpath[4096];
  ctui_wm_bookmarks_load(
      &g_bookmarks,
      ctui_wm_bookmarks_path(bpath, sizeof bpath) == 0 ? bpath : NULL);
  g_page.src = &g_source;
  g_page.local = local_page;
  char rpath[4096];
  ctui_wm_web_recent_open(
      &g_recent,
      ctui_wm_web_recent_path(rpath, sizeof rpath) == 0 ? rpath : NULL);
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
  g_menu_w =
      ctui_widget_make(0, 0, 0, 0, &g_levels[0], menu_render, menu_layout);
  for (int k = 0; k < CTUI_WM_WEB_SUBMENUS; k++) {
    g_sub_w[k] = ctui_widget_make(0, 0, 0, 0, &g_levels[k + 1], menu_render,
                                  menu_layout);
  }
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, dlg_render, dlg_layout);
  ctui_wm_web_menus_init(&g_menus);
  ctui_wm_inspector_init(&(CTUI_WM_INSPECTOR){.page = &g_page,
                                              .style = &g_sh->style,
                                              .status = status,
                                              .copy = copy,
                                              .open = go});
  /* the drop-down, then the box, last: over the rest */
  CTUI_WIDGET *widgets[] = {&g_bar_w,    &g_page_w,   &g_tree_w,   &g_status_w,
                            &g_menu_w,   &g_sub_w[0], &g_sub_w[1], &g_sub_w[2],
                            &g_sub_w[3], &g_dlg_w};
  int nw = (int)(sizeof widgets / sizeof *widgets);
  if (ctui_app_init(&g_app, widgets, nw, rows, cols) != 0) {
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
      g_page.svg = svg_ops;
      g_page.view.picture = picture;
      g_page.view.picture_ctx = &g_page;
      /* iframes drawn in their boxes, where frames are drawn */
      g_page.iframes = 1;
    } else {
      ctui_logf(E_WRN, "[CTUI_WM:WEB] - no pictures: %s\n", err);
    }
  }
  /* laid out again now that whether controls are drawn is known: the
   * drawn chrome is taller */
  for (int i = 0; i < nw; i++) {
    ctui_widget_init(widgets[i], g_app.comp);
  }
  ctui_wm_panes_init(
      &(CTUI_WM_PANES_OPS){.fx = g_fx, .setup = frame_setup, .top = frame_top});
  ctui_wm_iframes_init(
      &(CTUI_WM_PANES_OPS){.fx = g_fx, .setup = frame_setup, .top = frame_top});
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_bar_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_bar_w, on_mouse);
  ctui_io_watch(ctui_wm_fetch_fd(g_fx), CTUI_IO_READ, &g_status_w, on_fetch);
  ctui_timer_register(TICK_MS, &g_status_w, on_tick);
  /* the pointer's link named in the status line */
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  if (start && start[0]) {
    go(start);
  } else {
    go_home();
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
  ctui_wm_panes_free();
  ctui_wm_iframes_free();
  ctui_wm_page_free(&g_page);
  ctui_wm_pagectl_pictures_clear();
  ctui_wm_visited_free(&g_visited);
  ctui_wm_bookmarks_free(&g_bookmarks);
  ctui_wm_web_recent_free(&g_recent);
  for (int k = 0; k <= CTUI_WM_WEB_SUBMENUS; k++) {
    free(g_menu_under[k].put);
    free(g_menu_under[k].next);
  }
  /* the jar goes with the fetcher, once its requests are done: what's
   * kept written now, in case they aren't before the exit */
  if (g_jar) {
    ctui_wm_cookies_save(g_jar);
  }
  ctui_wm_fetch_free(g_fx);
  ctui_wm_sites_free(&g_sites);
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  return 0;
}
