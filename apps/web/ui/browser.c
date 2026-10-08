/* ctui-web's page view (PLAN.md "Integrations", i5): `ctui-web URL`.
 * A toolbar (back, forward, reload/stop, the address), the page
 * (web/page.h: reader mode, links followed here, history), a status line.
 * With a "look" in the config, all of it in the look's colours
 * (webview/pagelook.h); without, the app colours and glyphs. Where controls
 * are drawn (a look, in kitty) the chrome is a 90s browser's (PLAN.md
 * "ctui-web as a 90s browser", n1): labelled toolbar buttons with
 * pictograms, a "Location:" field, the logo as a throbber at the right,
 * and a status bar of sunken panels -- a key for https, what's going on,
 * a progress bar, the keys -- under a menu bar (n6). In the text tier the
 * menu bar shows over the toolbar's row while a menu is open (F10, Alt +
 * a letter), its drop-down in box drawing. */
#define _GNU_SOURCE

#include "browser.h"
#include "browser_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

CTUI_WM_APPSHELL *g_sh;
CTUI_APP g_app;
CTUI_SCREEN *g_screen;
CTUI_WIDGET g_bar_w, g_page_w, g_tree_w, g_status_w;
CTUI_WM_VISITED g_visited;
static int g_visited_ok; /* opened: the tabs' pages mark links followed */
CTUI_WM_WEB_MENUBAR g_menus;
CTUI_WIDGET g_menu_w;
CTUI_WIDGET g_sub_w[CTUI_WM_WEB_SUBMENUS];
static int g_levels[1 + CTUI_WM_WEB_SUBMENUS] = {0, 1, 2, 3, 4};
CTUI_DRAWN_UNDER g_menu_under[1 + CTUI_WM_WEB_SUBMENUS];
CTUI_WM_BOOKMARKS g_bookmarks;
CTUI_WM_WEB_RECENT g_recent;
static CTUI_WM_FETCH *g_fx;
CTUI_WM_COOKIES *g_jar;
CTUI_DIALOG g_dlg;
static CTUI_WIDGET g_dlg_w;
/* the sites whose results and wiki articles are pages of ours */
static CTUI_WM_SITES g_sites;

/* a wiki's article through its API, unless its site's scripts are let run
 * (the user's call, session 152: asked on the API's page, then the
 * article's own page, which runs them) */
static int source_resolve(void *ctx, const char *url, char *out, size_t cap) {
  char site[128];
  if (ctui_wm_results_article(ctx, url) && ctui_wm_scripts_sites_on() &&
      ctui_wm_cookies_url_site(url, site, sizeof site) == 0) {
    int pol = ctui_wm_scripts_sites_policy(site);
    if (pol == CTUI_WM_SCRIPT_SITE_ALLOW ||
        pol == CTUI_WM_SCRIPT_SITE_SESSION) {
      return 0;
    }
  }
  return ctui_wm_results_resolve(ctx, url, out, cap);
}

static const CTUI_WM_PAGE_SOURCE g_source = {.resolve = source_resolve,
                                             .convert = ctui_wm_results_convert,
                                             .ctx = &g_sites,
                                             .real = ctui_wm_results_article};
int g_look;
uint32_t g_face, g_field, g_text, g_dim, g_accent, g_accent_text;
CTUI_DRAWN_UNDER g_bar_under, g_status_under;
int g_pressed = -1;
unsigned g_frame;
int g_loading;

char g_addr_text[4096];
CTUI_ENTRY g_addr = {.buf = g_addr_text, .cap = sizeof g_addr_text};
int g_editing;
char g_field_label[64];
int g_field_secret;
static char g_infield_text[4096];
CTUI_ENTRY g_infield = {.buf = g_infield_text, .cap = sizeof g_infield_text};
int g_infield_row, g_infield_col, g_infield_cols;
char g_status[512];
int g_status_err;
static unsigned g_shown_job; /* the fetch the toolbar last drew */

void ctui_wm_web_br_status(int err, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_status_err = err;
}

void ctui_wm_web_br_title(void) {
  char t[300];
  snprintf(t, sizeof t, "%s - ctui-web",
           g_wv->page.cur.url ? g_wv->page.title : "ctui-web");
  ctui_wm_appshell_title(t);
}

/* the address shows the page's URL unless it's being edited */
void ctui_wm_web_br_addr_follow(void) {
  if (g_editing != EDIT_ADDR && g_editing != EDIT_FIELD) {
    ctui_entry_set(&g_addr, g_wv->page.want      ? g_wv->page.want
                            : g_wv->page.cur.url ? g_wv->page.cur.url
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

void ctui_wm_web_br_go(const char *in) {
  char url[4096];
  if (address_url(in, url, sizeof url) != 0) {
    ctui_wm_web_br_status(1, "not an address: %s", in);
    return;
  }
  if (ctui_wm_page_open(&g_wv->page, url) != 0) {
    ctui_wm_web_br_status(1, "can't open %s", url);
    return;
  }
  ctui_wm_web_br_status(0, "");
}

void ctui_wm_web_br_open_outside(const char *url) {
  if (ctui_wm_appshell_open(g_sh, url) != 0) {
    ctui_wm_web_br_status(1, "couldn't open %s", url);
  } else {
    ctui_wm_web_br_status(0, "opened in the browser: %s", url);
  }
}

void ctui_wm_web_br_copy(const char *s) {
  size_t n = strlen(s), bl = ctui_util_base64_len(n);
  char *b = malloc(bl + 1);
  if (!b) {
    return;
  }
  ctui_util_base64_encode((const unsigned char *)s, n, b, bl + 1);
  printf("\x1b]52;c;%s\x07", b);
  fflush(stdout);
  free(b);
  ctui_wm_web_br_status(0, "copied %s", s);
}

/* the page with the keys: the focused frame's (panes.h), else the
 * page's own; where it's drawn */
CTUI_WM_PAGE *ctui_wm_web_br_pg(void) {
  return ctui_wm_webview_focus(g_wv, NULL);
}

/* File > Open File: the shown file's folder as an index, else the one
 * ctui-web was started in -- the files to pick from */
void ctui_wm_web_br_open_file(void) {
  char url[4096], cwd[4096];
  const char *u = ctui_wm_web_br_pg()->cur.url;
  if (!(u && !strncmp(u, "file:///", 8) &&
        ctui_wm_url_join(u, "./", url, sizeof url) == 0) &&
      ctui_wm_url_of_path(".", getcwd(cwd, sizeof cwd), NULL, url,
                          sizeof url) != 0) {
    ctui_wm_web_br_status(1, "no folder to open");
    return;
  }
  if (ctui_wm_page_open(ctui_wm_web_br_pg(), url) != 0) {
    ctui_wm_web_br_status(1, "can't open %s", url);
  }
}

CTUI_WIDGET *ctui_wm_web_br_pg_w(void) {
  CTUI_WIDGET *w = &g_page_w;
  ctui_wm_webview_focus(g_wv, &w);
  return w;
}

/* back / forward: the frames' history first (panes.h), then the entries
 * the page's scripts pushed (back only: popstate), then the page's */
int ctui_wm_web_br_can_back(void) {
  return g_wv->page.nback > 0 || g_wv->page.job || ctui_wm_panes_can_back() ||
         ctui_wm_web_br_scripts_can_back();
}

int ctui_wm_web_br_can_forward(void) {
  return g_wv->page.nfwd > 0 || ctui_wm_panes_can_forward();
}

int ctui_wm_web_br_page_back(void) {
  return ctui_wm_panes_back() || ctui_wm_web_br_scripts_back() ||
         ctui_wm_page_back(&g_wv->page);
}

int ctui_wm_web_br_page_forward(void) {
  return ctui_wm_panes_forward() || ctui_wm_page_forward(&g_wv->page);
}

/* every fetch stopped: the page's and its frames' */
void ctui_wm_web_br_stop_all(void) { ctui_wm_webview_stop(g_wv); }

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
    "<tr><td>p<td>a saved login filled into the page's login form "
    "(<code>ctui-web passwords zen</code> reads Zen's)"
    "<tr><td>Ctrl+T<td>a new tab"
    "<tr><td>Ctrl+W<td>close the tab"
    "<tr><td>Ctrl+PgDn, Ctrl+PgUp<td>the next / previous tab"
    "<tr><td>Alt+1..9<td>the first eight tabs, the last one"
    "<tr><td>middle click, Ctrl+click<td>the link in a new tab, behind"
    "<tr><td>F10, Alt+F/E/V/G/B/W/H<td>the menus"
    "<tr><td>q<td>quit</table></body></html>";

static const char ABOUT_PAGE[] =
    "<html><head><title>About ctui-web</title></head><body>"
    "<h1>ctui-web</h1><p>An opinionated mid-90s web browser in the look: "
    "Netscape Navigator 2 and 3 as the model, drawn in the terminal by "
    "<a href=\"https://github.com/kovidgoyal/kitty\">kitty</a>, part of "
    "ctui-wm.</p><hr><p>Pages are read, never run: no scripts. Their "
    "style sheets count where a terminal can follow them, their pictures "
    "come in 216 colours.</p></body></html>";
void ctui_wm_web_br_did(int what) {
  if (what == CTUI_WM_PAGE_OUTSIDE) {
    if (!strncmp(ctui_wm_web_br_pg()->outside, "http", 4)) {
      ctui_wm_web_br_open_outside(ctui_wm_web_br_pg()->outside);
    } else {
      ctui_wm_web_br_status(0, "%s: o opens it outside",
                            ctui_wm_web_br_pg()->outside);
    }
  } else if (what == CTUI_WM_PAGE_FIELD) {
    ctui_wm_web_br_field_edit(NULL);
  } else if (what == CTUI_WM_PAGE_POST) {
    ctui_wm_web_br_post_ask(ctui_wm_web_br_pg());
  } else if (what == CTUI_WM_PAGE_START) {
    ctui_wm_web_br_status(0, "nothing before this page");
  } else if (what == CTUI_WM_PAGE_DONE) {
    ctui_wm_web_br_status(0, "");
  }
}

void ctui_wm_web_br_edit(int on) {
  g_editing = on ? EDIT_ADDR : EDIT_NONE;
  ctui_wm_web_br_pg()->field = -1;
  if (on) {
    ctui_entry_set(&g_addr, g_wv->page.cur.url ? g_wv->page.cur.url : "");
  }
}

/* no link under the pointer (a key moved the page, another came) */
void ctui_wm_web_br_hover(int link) {
  (void)link;
  ctui_wm_webview_unhover(g_wv);
}

/* the home page (n7) */
void ctui_wm_web_br_go_home(void) {
  if (ctui_wm_page_open(&g_wv->page, "about:home") == 0) {
    ctui_wm_web_br_status(0, "");
  } else {
    ctui_wm_web_br_edit(1);
  }
}

/* ctui-web's own pages (page.h's local): about:home (the user's
 * home.html, else the shipped one), about:home-90s, about:search (a
 * search sent from the home page), about:keys, about:ctui-web */
static int local_page(void *ctx, const char *url, CTUI_BUF *html, char *to,
                      size_t cap) {
  (void)ctx;
  if (!strncasecmp(url, "about:search", 12)) {
    return ctui_wm_web_home_search(url, &g_sites, to, cap) == 0 ? 1 : -1;
  }
  char u[64];
  snprintf(u, sizeof u, "%.*s", (int)strcspn(url, "?#"), url);
  if (!strcasecmp(u, "about:keys") || !strcasecmp(u, "about:ctui-web")) {
    const char *p = !strcasecmp(u, "about:keys") ? KEYS_PAGE : ABOUT_PAGE;
    ctui_buf_add(html, p, strlen(p));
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

/* a link of a tab's page aimed elsewhere than itself (target=, the
 * page's <base target>): _blank and a window name no tab has in a new
 * tab, shown (named after it), one a tab has there; _top and _parent are
 * the page itself (it has no frames round it) */
static int top_aim(void *ctx, const char *url, const char *target) {
  (void)ctx;
  if (!strcasecmp(target, "_top") || !strcasecmp(target, "_parent")) {
    return 0;
  }
  int named = strcasecmp(target, "_blank") != 0;
  int i = named ? ctui_wm_web_br_tab_named(target) : -1;
  if (i >= 0) {
    ctui_wm_web_br_tab_show(i);
    ctui_wm_page_open(&g_wv->page, url);
    return 1;
  }
  ctui_wm_web_br_tab_later(url, 1, named ? target : "");
  return 1;
}

/* a frame's link aimed at _blank (webview.h's blank) */
static void blank_tab(void *ctx, const char *url) {
  (void)ctx;
  ctui_wm_web_br_tab_later(url, 1, "");
}

void ctui_wm_web_br_tab_setup(CTUI_WM_WEB_TAB *t) {
  ctui_wm_webview_init(&t->wv, g_sh, g_fx, CTUI_WM_WEBVIEW_FRAMES);
  if (g_visited_ok) {
    t->wv.page.visited = &g_visited;
  }
  t->wv.page.src = &g_source;
  t->wv.page.local = local_page;
  t->wv.page.trust = ctui_wm_web_br_trust_url;
  t->wv.page.aim = top_aim;
  t->wv.page.aim_ctx = t;
  t->wv.blank = blank_tab;
  t->wv.blank_ctx = t;
}

/* the page shown, with its title, among the recent ones (once a showing) */
static void remember(void) {
  static char *last;
  const char *u = g_wv->page.cur.url;
  if (!u || strncasecmp(u, "http", 4) || (last && !strcmp(last, u))) {
    return;
  }
  free(last);
  last = strdup(u);
  ctui_wm_web_recent_add(&g_recent, u, g_wv->page.title, (long long)time(NULL));
}

/* image-perf.md p4: while a page's pictures and sheets stream in, each
 * one's arrival would draw -- and lay the page out again (~9 ms on a big
 * article) -- on its own; drawn once a tick instead, the layouts with it */
static long long g_fetch_drawn; /* when a fetch's result was last drawn */
static int g_fetch_owed;        /* one came since: the next tick draws */

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_wm_web_br_hover(-1); /* the page under the pointer may be another */
  CTUI_WM_FETCHED r;
  while (ctui_wm_fetch_take(g_fx, &r)) {
    if (!ctui_wm_webview_take(g_wv, &r) && !ctui_wm_web_br_tabs_take(&r) &&
        !ctui_wm_web_br_filters_take(&r)) {
      ctui_wm_fetched_free(&r);
    }
  }
  ctui_wm_web_br_scripts_fetched();
  if (g_jar) {
    ctui_wm_web_br_cookie_hint();
    ctui_wm_cookies_save(g_jar);
  }
  remember();
  ctui_wm_web_br_title();
  long long now = now_ms();
  if (now - g_fetch_drawn < TICK_MS) {
    g_fetch_owed = 1;
    return 0;
  }
  g_fetch_drawn = now;
  return 1;
}

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  /* the toolbar's stop turns back into reload once a fetch is gone */
  int changed = g_shown_job != g_wv->page.job || g_fetch_owed;
  g_shown_job = g_wv->page.job;
  if (g_fetch_owed) {
    g_fetch_owed = 0;
    g_fetch_drawn = now_ms();
  }
  /* the drawn chrome's throbber turns and its progress bar fills while
   * the page and its sheets come */
  long long got, total;
  int loading = ctui_wm_webview_loading(g_wv, &got, &total);
  changed |= !loading != !g_loading;
  g_loading = loading;
  if (loading && ctui_wm_web_br_chrome(g_bar_w.w)) {
    g_frame++;
    changed = 1;
  }
  /* the page's scripts: asked about, their timers */
  changed |= ctui_wm_web_br_scripts_tick();
  changed |= ctui_wm_web_br_field_follow();
  /* a login form its site has saved logins for: said */
  changed |= ctui_wm_web_br_logins_tick();
  /* tabs a frame's link or a script asked for */
  changed |= ctui_wm_web_br_tabs_pending();
  /* a <blink> or <marquee> shown: on with them */
  return changed || ctui_wm_webview_moving(g_wv);
}

/* --- the app --- */

/* the chrome's colours: the look's (the page's are the web view's) */
static void look_colours(void) {
  g_look = g_sh->has_look;
  if (!g_look) {
    return;
  }
  g_face = g_wv->face;
  g_field = g_wv->paper;
  g_text = g_wv->text;
  g_accent = g_wv->accent;
  g_accent_text = ctui_wm_pagelook_rgb(&g_sh->look, CTUI_LOOK_ACCENT_TEXT);
  g_dim = g_wv->dim;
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
  ctui_wm_web_br_scripts_init(g_fx);
  char styles[4096];
  ctui_wm_userstyles_open(
      ctui_wm_userstyles_path(styles, sizeof styles) == 0 ? styles : NULL);
  char vpath[4096];
  g_visited_ok =
      ctui_wm_visited_open(
          &g_visited,
          ctui_wm_visited_path(vpath, sizeof vpath) == 0 ? vpath : NULL) == 0;
  if (ctui_wm_web_br_tabs_init() != 0) {
    fprintf(stderr, "ctui-web: no memory\n");
    ctui_wm_fetch_free(g_fx);
    return 1;
  }
  ctui_wm_sites_load(&g_sites);
  char bpath[4096];
  ctui_wm_bookmarks_load(
      &g_bookmarks,
      ctui_wm_bookmarks_path(bpath, sizeof bpath) == 0 ? bpath : NULL);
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
  g_screen = screen;
  look_colours();
  g_bar_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_web_br_bar_render,
                             ctui_wm_web_br_bar_layout);
  g_page_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_web_br_page_render,
                              ctui_wm_web_br_page_layout);
  g_tree_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_inspector_render,
                              ctui_wm_web_br_tree_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_web_br_status_render,
                                ctui_wm_web_br_status_layout);
  g_tabs_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_web_br_tabs_render,
                              ctui_wm_web_br_tabs_layout);
  g_menu_w =
      ctui_widget_make(0, 0, 0, 0, &g_levels[0], ctui_wm_web_br_menu_render,
                       ctui_wm_web_br_menu_layout);
  for (int k = 0; k < CTUI_WM_WEB_SUBMENUS; k++) {
    g_sub_w[k] = ctui_widget_make(0, 0, 0, 0, &g_levels[k + 1],
                                  ctui_wm_web_br_menu_render,
                                  ctui_wm_web_br_menu_layout);
  }
  g_sp_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_web_br_siteprefs_render,
                            ctui_wm_web_br_siteprefs_layout);
  g_sp_sites_w =
      ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_web_br_siteprefs_render,
                       ctui_wm_web_br_siteprefs_layout);
  g_sp_cookies_w =
      ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_web_br_siteprefs_render,
                       ctui_wm_web_br_siteprefs_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, ctui_wm_web_br_dlg_render,
                             ctui_wm_web_br_dlg_layout);
  ctui_wm_web_menus_init(&g_menus);
  ctui_wm_inspector_init(&(CTUI_WM_INSPECTOR){.page = &g_wv->page,
                                              .style = &g_sh->style,
                                              .status = ctui_wm_web_br_status,
                                              .copy = ctui_wm_web_br_copy,
                                              .open = ctui_wm_web_br_go});
  /* the drop-down, the Sites window, then the box, last: over the rest */
  CTUI_WIDGET *widgets[] = {
      &g_bar_w,  &g_tabs_w,     &g_page_w,       &g_tree_w,   &g_status_w,
      &g_menu_w, &g_sub_w[0],   &g_sub_w[1],     &g_sub_w[2], &g_sub_w[3],
      &g_sp_w,   &g_sp_sites_w, &g_sp_cookies_w, &g_dlg_w};
  int nw = (int)(sizeof widgets / sizeof *widgets);
  if (ctui_app_init(&g_app, widgets, nw, rows, cols) != 0) {
    ctui_shutdown();
    ctui_wm_fetch_free(g_fx);
    fprintf(stderr, "ctui-web: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(sh, &g_app, &g_bar_w);
  ctui_wm_webview_start(g_wv, cols, rows);
  /* laid out again now that whether controls are drawn is known: the
   * drawn chrome is taller */
  for (int i = 0; i < nw; i++) {
    ctui_widget_init(widgets[i], g_app.comp);
  }
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_bar_w,
                      ctui_wm_web_br_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_bar_w,
                      ctui_wm_web_br_on_mouse);
  ctui_io_watch(ctui_wm_fetch_fd(g_fx), CTUI_IO_READ, &g_status_w, on_fetch);
  ctui_timer_register(TICK_MS, &g_status_w, on_tick);
  /* the pointer's link named in the status line */
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  if (start && start[0]) {
    ctui_wm_web_br_go(start);
  } else {
    ctui_wm_web_br_go_home();
  }
  ctui_wm_web_br_title();

  ctui_app_run(&g_app, screen, 0);

  ctui_wm_inspector_free();
  ctui_wm_web_br_tabs_free();
  ctui_wm_web_br_scripts_free();
  ctui_wm_userstyles_close();
  ctui_wm_web_br_logins_free();
  free(g_bar_under.put);
  free(g_bar_under.next);
  free(g_status_under.put);
  free(g_status_under.next);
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
