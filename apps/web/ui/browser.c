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

/* the sites whose results and wiki articles are pages of ours */

/* a wiki's article through its API, unless its site's scripts are let run
 * (the user's call, session 152: asked on the API's page, then the
 * article's own page, which runs them) */
static int source_resolve(void *ctx, const char *url, char *out, size_t cap) {
  WEB_UI *ui = WEB_UI_OF(ctx, sites);
  char site[128];

  if (ctui_wm_results_article(ctx, url) &&
      ctui_wm_scripts_sites_on(&ui->sc.sites) &&
      ctui_wm_cookies_url_site(url, site, sizeof site) == 0) {
    int pol = ctui_wm_scripts_sites_policy(&ui->sc.sites, site);
    if (pol == CTUI_WM_SCRIPT_SITE_ALLOW ||
        pol == CTUI_WM_SCRIPT_SITE_SESSION) {
      return 0;
    }
  }

  return ctui_wm_results_resolve(ctx, url, out, cap);
}

void ctui_wm_web_br_status(WEB_UI *ui, int err, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->status, sizeof ui->status, fmt, ap);
  va_end(ap);
  ui->status_err = err;
}

void ctui_wm_web_br_title(WEB_UI *ui) {
  char text[300];
  snprintf(text, sizeof text, "%s - ctui-web",
           ui->wv->page.cur.url ? ui->wv->page.title : "ctui-web");
  ctui_wm_appshell_title(text);
}

/* the address shows the page's URL unless it's being edited */
void ctui_wm_web_br_addr_follow(WEB_UI *ui) {
  if (ui->editing != EDIT_ADDR && ui->editing != EDIT_FIELD) {
    ctui_entry_set(&ui->addr, ui->wv->page.want      ? ui->wv->page.want
                              : ui->wv->page.cur.url ? ui->wv->page.cur.url
                                                     : "");
  }
}

/* what the address bar was given: a URL (a scheme, or a host-looking word:
 * https:// in front), a file's path ("/x", "~/x", "./x", "../x"), a site
 * search ("gh ctui", "!w x"), else the default site's search */
static int address_url(WEB_UI *ui, const char *in, char *out, size_t cap) {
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

  const char *space = strchr(in, ' ');
  if (!space && strchr(in, '.') && in[0] != '.') {
    return snprintf(out, cap, "https://%s", in) < (int)cap ? 0 : -1;
  }

  const char *key = in[0] == '!' ? in + 1 : in;
  size_t len = space ? (size_t)(space - key) : strlen(key);
  const CTUI_WM_SITE *site =
      space ? ctui_wm_sites_find(&ui->sites, key, len) : NULL;

  if (in[0] == '?' && (in[1] == ' ' || !in[1])) {
    site = ctui_wm_sites_default(&ui->sites);
    space = in + 1;
  }

  const char *query = site ? (*space ? space + 1 : space) : in;
  if (!site) {
    site = ctui_wm_sites_default(&ui->sites);
  }

  while (*query == ' ') {
    query++;
  }

  return site ? ctui_wm_sites_url(site, query, out, cap) : -1;
}

void ctui_wm_web_br_go(WEB_UI *ui, const char *in) {
  char url[4096];
  if (address_url(ui, in, url, sizeof url) != 0) {
    ctui_wm_web_br_status(ui, 1, "not an address: %s", in);
    return;
  }

  if (ctui_wm_page_open(&ui->wv->page, url) != 0) {
    ctui_wm_web_br_status(ui, 1, "can't open %s", url);
    return;
  }

  ctui_wm_web_br_status(ui, 0, "");
}

void ctui_wm_web_br_open_outside(WEB_UI *ui, const char *url) {
  if (ctui_wm_appshell_open(ui->sh, url) != 0) {
    ctui_wm_web_br_status(ui, 1, "couldn't open %s", url);
  }

  else {
    ctui_wm_web_br_status(ui, 0, "opened in the browser: %s", url);
  }
}

void ctui_wm_web_br_copy(WEB_UI *ui, const char *text) {
  ctui_wm_appshell_copy(text, strlen(text));
  ctui_wm_web_br_status(ui, 0, "copied %s", text);
}

/* the page with the keys: the focused frame's (panes.h), else the
 * page's own; where it's drawn */
CTUI_WM_PAGE *ctui_wm_web_br_pg(WEB_UI *ui) {
  return ctui_wm_webview_focus(ui->wv, NULL);
}

/* File > Open File: the shown file's folder as an index, else the one
 * ctui-web was started in -- the files to pick from */
void ctui_wm_web_br_open_file(WEB_UI *ui) {
  char url[4096];
  char cwd[4096];
  const char *page_url = ctui_wm_web_br_pg(ui)->cur.url;

  if (!(page_url && !strncmp(page_url, "file:///", 8) &&
        ctui_wm_url_join(page_url, "./", url, sizeof url) == 0) &&
      ctui_wm_url_of_path(".", getcwd(cwd, sizeof cwd), NULL, url,
                          sizeof url) != 0) {
    ctui_wm_web_br_status(ui, 1, "no folder to open");
    return;
  }

  if (ctui_wm_page_open(ctui_wm_web_br_pg(ui), url) != 0) {
    ctui_wm_web_br_status(ui, 1, "can't open %s", url);
  }
}

CTUI_WIDGET *ctui_wm_web_br_pg_w(WEB_UI *ui) {
  CTUI_WIDGET *widget = &ui->page_w;
  ctui_wm_webview_focus(ui->wv, &widget);
  return widget;
}

/* back / forward: the frames' history first (panes.h), then the entries
 * the page's scripts pushed (back only: popstate), then the page's */
int ctui_wm_web_br_can_back(WEB_UI *ui) {
  return ui->wv->page.nback > 0 || ui->wv->page.job ||
         ctui_wm_panes_can_back(&ui->wv->panes) ||
         ctui_wm_web_br_scripts_can_back(ui);
}

int ctui_wm_web_br_can_forward(WEB_UI *ui) {
  return ui->wv->page.nfwd > 0 || ctui_wm_panes_can_forward(&ui->wv->panes);
}

int ctui_wm_web_br_page_back(WEB_UI *ui) {
  return ctui_wm_panes_back(&ui->wv->panes) ||
         ctui_wm_web_br_scripts_back(ui) || ctui_wm_page_back(&ui->wv->page);
}

int ctui_wm_web_br_page_forward(WEB_UI *ui) {
  return ctui_wm_panes_forward(&ui->wv->panes) ||
         ctui_wm_page_forward(&ui->wv->page);
}

/* every fetch stopped: the page's and its frames' */
void ctui_wm_web_br_stop_all(WEB_UI *ui) { ctui_wm_webview_stop(ui->wv); }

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
void ctui_wm_web_br_did(WEB_UI *ui, int what) {
  if (what == CTUI_WM_PAGE_OUTSIDE) {
    if (!strncmp(ctui_wm_web_br_pg(ui)->outside, "http", 4)) {
      ctui_wm_web_br_open_outside(ui, ctui_wm_web_br_pg(ui)->outside);
    }

    else {
      ctui_wm_web_br_status(ui, 0, "%s: o opens it outside",
                            ctui_wm_web_br_pg(ui)->outside);
    }
  }

  else if (what == CTUI_WM_PAGE_FIELD) {
    ctui_wm_web_br_field_edit(ui, NULL);
  }

  else if (what == CTUI_WM_PAGE_POST) {
    ctui_wm_web_br_post_ask(ui, ctui_wm_web_br_pg(ui));
  }

  else if (what == CTUI_WM_PAGE_START) {
    ctui_wm_web_br_status(ui, 0, "nothing before this page");
  }

  else if (what == CTUI_WM_PAGE_DONE) {
    ctui_wm_web_br_status(ui, 0, "");
  }
}

void ctui_wm_web_br_edit(WEB_UI *ui, int on) {
  ui->editing = on ? EDIT_ADDR : EDIT_NONE;
  ctui_wm_web_br_pg(ui)->field = -1;

  if (on) {
    ctui_entry_set(&ui->addr, ui->wv->page.cur.url ? ui->wv->page.cur.url : "");
  }
}

/* no link under the pointer (a key moved the page, another came) */
void ctui_wm_web_br_hover(WEB_UI *ui, int link) {
  (void)link;
  ctui_wm_webview_unhover(ui->wv);
}

/* the home page (n7) */
void ctui_wm_web_br_go_home(WEB_UI *ui) {
  if (ctui_wm_page_open(&ui->wv->page, "about:home") == 0) {
    ctui_wm_web_br_status(ui, 0, "");
  }

  else {
    ctui_wm_web_br_edit(ui, 1);
  }
}

/* ctui-web's own pages (page.h's local): about:home (the user's
 * home.html, else the shipped one), about:home-90s, about:search (a
 * search sent from the home page), about:keys, about:ctui-web */
static int local_page(void *ctx, const char *url, CTUI_BUF *html, char *to,
                      size_t cap) {
  WEB_UI *ui = ctx;
  if (!strncasecmp(url, "about:search", 12)) {
    return ctui_wm_web_home_search(url, &ui->sites, to, cap) == 0 ? 1 : -1;
  }

  char bare_url[64];
  snprintf(bare_url, sizeof bare_url, "%.*s", (int)strcspn(url, "?#"), url);

  if (!strcasecmp(bare_url, "about:keys") ||
      !strcasecmp(bare_url, "about:ctui-web")) {
    const char *cur =
        !strcasecmp(bare_url, "about:keys") ? KEYS_PAGE : ABOUT_PAGE;
    ctui_buf_add(html, cur, strlen(cur));
    return 0;
  }

  int own = !strcasecmp(bare_url, "about:home");
  if (!own && strcasecmp(bare_url, "about:home-90s")) {
    return -1;
  }

  char path[4096];
  char dir[4096];
  char hits[4096];
  char *mine = NULL;
  size_t len = 0;
  FILE *file = own && ctui_wm_web_home_path("home.html", path, sizeof path) == 0
                   ? fopen(path, "rb")
                   : NULL;

  if (file) {
    mine = malloc(4 << 20);
    len = mine ? fread(mine, 1, 4 << 20, file) : 0;
    fclose(file);
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = '\0';
  }

  const char *src = mine  ? mine
                    : own ? ctui_wm_web_home_default
                          : ctui_wm_web_home_90s;
  len = mine ? len : strlen(src);
  CTUI_WM_WEB_HOME h = {
      .bookmarks = ui->bookmarks.b,
      .nbookmarks = ui->bookmarks.n,
      .sites = &ui->sites,
      .recent = &ui->recent,
      .now = (long long)time(NULL),
      .dir = mine ? dir : NULL,
      /* $XDG_STATE_HOME/ctui-web/home-hits */
      .hits_path = ctui_wm_cookies_path("home-hits", hits, sizeof hits) == 0
                       ? hits
                       : NULL,
      .hits = 1};

  ctui_wm_web_home_expand(src, len, &h, html);
  free(mine);
  return 0;
}

/* a link of a tab's page aimed elsewhere than itself (target=, the
 * page's <base target>): _blank and a window name no tab has in a new
 * tab, shown (named after it), one a tab has there; _top and _parent are
 * the page itself (it has no frames round it) */
static int top_aim(void *ctx, const char *url, const char *target) {
  WEB_UI *ui = ctx;
  if (!strcasecmp(target, "_top") || !strcasecmp(target, "_parent")) {
    return 0;
  }

  int named = strcasecmp(target, "_blank") != 0;
  int i = named ? ctui_wm_web_br_tab_named(ui, target) : -1;

  if (i >= 0) {
    ctui_wm_web_br_tab_show(ui, i);
    ctui_wm_page_open(&ui->wv->page, url);
    return 1;
  }

  ctui_wm_web_br_tab_later(ui, url, 1, named ? target : "");
  return 1;
}

/* a frame's link aimed at _blank (webview.h's blank) */
static void blank_tab(void *ctx, const char *url) {
  WEB_UI *ui = ctx;
  ctui_wm_web_br_tab_later(ui, url, 1, "");
}

void ctui_wm_web_br_tab_setup(WEB_UI *ui, CTUI_WM_WEB_TAB *tab) {
  ctui_wm_webview_init(&tab->wv, &ui->views, ui->sh, ui->fx,
                       CTUI_WM_WEBVIEW_FRAMES);
  tab->wv.page.filters = &ui->sc.filters;
  tab->wv.page.styles = &ui->styles;

  if (ui->visited_ok) {
    tab->wv.page.visited = &ui->visited;
  }

  tab->wv.page.src = &ui->source;
  tab->wv.page.local = local_page;
  tab->wv.page.trust = ctui_wm_web_br_trust_url;
  tab->wv.page.aim = top_aim;
  tab->wv.page.aim_ctx = ui;
  tab->wv.page.local_ctx = ui;
  tab->wv.page.trust_ctx = ui;
  tab->wv.blank = blank_tab;
  tab->wv.blank_ctx = ui;
}

/* the page shown, with its title, among the recent ones (once a showing) */
static void remember(WEB_UI *ui) {
  const char *page_url = ui->wv->page.cur.url;
  if (!page_url || strncasecmp(page_url, "http", 4) ||
      (ui->remembered && !strcmp(ui->remembered, page_url))) {
    return;
  }

  free(ui->remembered);
  ui->remembered = strdup(page_url);
  ctui_wm_web_recent_add(&ui->recent, page_url, ui->wv->page.title,
                         (long long)time(NULL));
}

/* image-perf.md p4: while a page's pictures and sheets stream in, each
 * one's arrival would draw -- and lay the page out again (~9 ms on a big
 * article) -- on its own; drawn once a tick instead, the layouts with it */

static long long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *event) {
  WEB_UI *ui = self->widget_data;
  (void)event;
  ctui_wm_web_br_hover(ui, -1); /* the page under the pointer may be another */
  CTUI_WM_FETCHED fetched;

  while (ctui_wm_fetch_take(ui->fx, &fetched)) {
    if (!ctui_wm_webview_take(ui->wv, &fetched) &&
        !ctui_wm_web_br_tabs_take(ui, &fetched) &&
        !ctui_wm_web_br_filters_take(ui, &fetched)) {
      ctui_wm_fetched_free(&fetched);
    }
  }

  ctui_wm_web_br_scripts_fetched(ui);
  if (ui->jar) {
    ctui_wm_web_br_cookie_hint(ui);
    ctui_wm_cookies_save(ui->jar);
  }

  remember(ui);
  ctui_wm_web_br_title(ui);
  long long now = now_ms();

  if (now - ui->fetch_drawn < TICK_MS) {
    ui->fetch_owed = 1;
    return 0;
  }

  ui->fetch_drawn = now;
  return 1;
}

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  WEB_UI *ui = self->widget_data;
  (void)event;
  /* the toolbar's stop turns back into reload once a fetch is gone */
  int changed = ui->shown_job != ui->wv->page.job || ui->fetch_owed;

  ui->shown_job = ui->wv->page.job;
  if (ui->fetch_owed) {
    ui->fetch_owed = 0;
    ui->fetch_drawn = now_ms();
  }

  /* the drawn chrome's throbber turns and its progress bar fills while
   * the page and its sheets come */
  long long got;
  long long total;
  int loading = ctui_wm_webview_loading(ui->wv, &got, &total);

  changed |= !loading != !ui->loading;
  ui->loading = loading;

  if (loading && ctui_wm_web_br_chrome(ui->bar_w.w)) {
    ui->frame++;
    changed = 1;
  }

  /* the page's scripts: asked about, their timers */
  changed |= ctui_wm_web_br_scripts_tick(ui);
  changed |= ctui_wm_web_br_field_follow(ui);
  /* a login form its site has saved logins for: said */
  changed |= ctui_wm_web_br_logins_tick(ui);
  /* tabs a frame's link or a script asked for */
  changed |= ctui_wm_web_br_tabs_pending(ui);
  ctui_wm_web_br_tabs_keep(ui, 0);

  /* a <blink> or <marquee> shown: on with them */
  return changed || ctui_wm_webview_moving(ui->wv);
}

/* --- the app --- */

/* the chrome's colours: the look's (the page's are the web view's) */
static void look_colours(WEB_UI *ui) {
  ui->look = ui->sh->has_look;
  if (!ui->look) {
    return;
  }

  ui->face = ui->wv->face;
  ui->field = ui->wv->paper;
  ui->text = ui->wv->text;
  ui->accent = ui->wv->accent;
  ui->accent_text = ctui_wm_pagelook_rgb(&ui->sh->look, CTUI_LOOK_ACCENT_TEXT);
  ui->dim = ui->wv->dim;
}

/* the dev console's hooks (inspector.h) and its panel */
static void insp_status(void *ctx, int err, const char *fmt, ...) {
  WEB_UI *ui = ctx;
  char text[512];
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(text, sizeof text, fmt, ap);
  va_end(ap);
  ctui_wm_web_br_status(ui, err, "%s", text);
}

static void insp_copy(void *ctx, const char *text) {
  WEB_UI *ui = ctx;
  ctui_wm_web_br_copy(ui, text);
}

static void insp_open(void *ctx, const char *url) {
  WEB_UI *ui = ctx;
  ctui_wm_web_br_go(ui, url);
}

static void tree_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  ctui_wm_inspector_render(&ui->ins, self, comp);
}

/* the state's starting values: what isn't zero, and what points into it */
static void ui_init(WEB_UI *ui, CTUI_WM_APPSHELL *shell) {
  ui->sh = shell;
  for (int k = 0; k <= CTUI_WM_WEB_SUBMENUS; k++) {
    ui->levels[k] = k; /* the menus' widgets' data (WEB_UI_OF finds ui) */
  }

  ui->pm_link = -1;
  ui->pressed = -1;
  ui->addr = (CTUI_ENTRY){.buf = ui->addr_text, .cap = sizeof ui->addr_text};
  ui->infield =
      (CTUI_ENTRY){.buf = ui->infield_text, .cap = sizeof ui->infield_text};
  ui->source = (CTUI_WM_PAGE_SOURCE){.resolve = source_resolve,
                                     .convert = ctui_wm_results_convert,
                                     .ctx = &ui->sites,
                                     .real = ctui_wm_results_article};
  ui->lg.seen_links = -1;
  ui->lg.pw = (CTUI_ENTRY){
      .buf = ui->lg.pw_text, .cap = sizeof ui->lg.pw_text, .secret = 1};
  ui->sc.entry =
      (CTUI_ENTRY){.buf = ui->sc.entry_text, .cap = sizeof ui->sc.entry_text};
  ctui_wm_web_br_scripts_ui(ui);
}

int ctui_wm_web_browser(CTUI_WM_APPSHELL *shell, const CTUI_WM_NET_OPS *net,
                        const char *start) {
  static WEB_UI state;
  WEB_UI *ui = &state;
  ui_init(ui, shell);
  char dir[4096];

  ui->fx = ctui_wm_fetch_new(
      net, 4, ctui_wm_cache_dir(dir, sizeof dir) == 0 ? dir : NULL);
  if (!ui->fx) {
    fprintf(stderr, "ctui-web: can't start fetching\n");
    return 1;
  }

  char spath[4096];
  char jpath[4096];

  ui->jar = ctui_wm_cookies_new(
      ctui_wm_cookies_path("cookie-sites", spath, sizeof spath) == 0 ? spath
                                                                     : NULL,
      ctui_wm_cookies_path("cookies.txt", jpath, sizeof jpath) == 0 ? jpath
                                                                    : NULL);
  if (ui->jar) {
    ctui_wm_fetch_cookies(ui->fx, ui->jar);
  }

  ctui_wm_web_br_scripts_init(ui, ui->fx);
  char styles[4096];
  ctui_wm_userstyles_open(
      &ui->styles,
      ctui_wm_userstyles_path(styles, sizeof styles) == 0 ? styles : NULL);
  char vpath[4096];

  ui->visited_ok =
      ctui_wm_visited_open(
          &ui->visited,
          ctui_wm_visited_path(vpath, sizeof vpath) == 0 ? vpath : NULL) == 0;
  if (ctui_wm_web_br_tabs_init(ui) != 0) {
    fprintf(stderr, "ctui-web: no memory\n");
    ctui_wm_fetch_free(ui->fx);
    return 1;
  }

  ctui_wm_sites_load(&ui->sites);
  char bpath[4096];
  ctui_wm_bookmarks_load(
      &ui->bookmarks,
      ctui_wm_bookmarks_path(bpath, sizeof bpath) == 0 ? bpath : NULL);
  char rpath[4096];
  ctui_wm_web_recent_open(
      &ui->recent,
      ctui_wm_web_recent_path(rpath, sizeof rpath) == 0 ? rpath : NULL);
  CTUI_GFX_MODE mode = CTUI_GFX_ANSI16;

  if (ctui_init(E_WRN | E_ERR, &mode) != 0) {
    fprintf(stderr, "ctui-web: can't set up the terminal\n");
    ctui_wm_fetch_free(ui->fx);
    return 1;
  }

  int rows;
  int cols;
  ctui_get_termsize(&rows, &cols);

  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  ui->screen = screen;
  look_colours(ui);
  ui->bar_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_web_br_bar_render,
                               ctui_wm_web_br_bar_layout);
  ui->page_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_web_br_page_render,
                                ctui_wm_web_br_page_layout);
  ui->tree_w =
      ctui_widget_make(0, 0, 0, 0, ui, tree_render, ctui_wm_web_br_tree_layout);
  ui->status_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_web_br_status_render,
                                  ctui_wm_web_br_status_layout);
  ui->tabs_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_web_br_tabs_render,
                                ctui_wm_web_br_tabs_layout);
  ui->menu_w =
      ctui_widget_make(0, 0, 0, 0, &ui->levels[0], ctui_wm_web_br_menu_render,
                       ctui_wm_web_br_menu_layout);

  for (int k = 0; k < CTUI_WM_WEB_SUBMENUS; k++) {
    ui->sub_w[k] = ctui_widget_make(0, 0, 0, 0, &ui->levels[k + 1],
                                    ctui_wm_web_br_menu_render,
                                    ctui_wm_web_br_menu_layout);
  }

  ui->sp_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_web_br_siteprefs_render,
                              ctui_wm_web_br_siteprefs_layout);
  ui->sp_sites_w =
      ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_web_br_siteprefs_render,
                       ctui_wm_web_br_siteprefs_layout);
  ui->sp_cookies_w =
      ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_web_br_siteprefs_render,
                       ctui_wm_web_br_siteprefs_layout);
  ui->dlg_w = ctui_widget_make(0, 0, 0, 0, &ui->dlg, ctui_wm_web_br_dlg_render,
                               ctui_wm_web_br_dlg_layout);
  ctui_wm_web_menus_init(&ui->menus);
  ctui_wm_inspector_init(&ui->ins, &(CTUI_WM_INSPECTOR){.page = &ui->wv->page,
                                                        .style = &ui->sh->style,
                                                        .status = insp_status,
                                                        .copy = insp_copy,
                                                        .open = insp_open,
                                                        .ctx = ui});
  /* the drop-down, the Sites window, then the box, last: over the rest */
  CTUI_WIDGET *widgets[] = {&ui->bar_w,        &ui->tabs_w,   &ui->page_w,
                            &ui->tree_w,       &ui->status_w, &ui->menu_w,
                            &ui->sub_w[0],     &ui->sub_w[1], &ui->sub_w[2],
                            &ui->sub_w[3],     &ui->sp_w,     &ui->sp_sites_w,
                            &ui->sp_cookies_w, &ui->dlg_w};
  int new_w = (int)(sizeof widgets / sizeof *widgets);

  if (ctui_app_init(&ui->app, widgets, new_w, rows, cols) != 0) {
    ctui_shutdown();
    ctui_wm_fetch_free(ui->fx);
    fprintf(stderr, "ctui-web: can't set up the app\n");

    return 1;
  }

  ctui_wm_appshell_setup(shell, &ui->app, &ui->bar_w);
  /* the selectors a test reads (node/ui.h; nothing without ui/) */
  ctui_ui_name(shell->ui, &ui->dlg, "dialog", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(shell->ui, &ui->addr, "address", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(shell->ui, &ui->infield, "field", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(shell->ui, &ui->lg.pw, "password", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(shell->ui, &ui->sc.entry, "prompt", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(shell->ui, &ui->sp.sites_t, "sites", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(shell->ui, &ui->sp.cookies_t, "cookies", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_wm_webview_start(ui->wv, cols, rows);

  /* laid out again now that whether controls are drawn is known: the
   * drawn chrome is taller */
  for (int i = 0; i < new_w; i++) {
    ctui_widget_init(widgets[i], ui->app.comp);
  }

  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->bar_w,
                      ctui_wm_web_br_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->bar_w,
                      ctui_wm_web_br_on_mouse);
  ctui_io_watch(ctui_wm_fetch_fd(ui->fx), CTUI_IO_READ, &ui->status_w,
                on_fetch);
  ctui_timer_register(TICK_MS, &ui->status_w, on_tick);
  /* the pointer's link named in the status line */
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  /* the tabs open at the last run's end again (the user's call, session
   * 209: always); an address given in a new one after them */
  int had = ctui_wm_web_br_tabs_restore(ui, !(start && start[0]));

  if (start && start[0]) {
    if (had) {
      ctui_wm_web_br_tab_open(ui, NULL, 1, "");
    }

    ctui_wm_web_br_go(ui, start);
  }

  else if (!had) {
    ctui_wm_web_br_go_home(ui);
  }

  ctui_wm_web_br_title(ui);

  ctui_app_run(&ui->app, screen, 0);

  ctui_wm_appshell_done(shell);

  ctui_wm_web_br_tabs_keep(ui, 1);
  ctui_wm_inspector_free(&ui->ins);
  ctui_wm_web_br_tabs_free(ui);
  ctui_wm_web_br_scripts_free(ui);
  ctui_wm_userstyles_close(&ui->styles);
  ctui_wm_web_br_logins_free(ui);
  free(ui->bar_under.put);
  free(ui->bar_under.next);
  free(ui->status_under.put);
  free(ui->status_under.next);
  ctui_wm_visited_free(&ui->visited);
  ctui_wm_bookmarks_free(&ui->bookmarks);
  ctui_wm_web_recent_free(&ui->recent);

  for (int k = 0; k <= CTUI_WM_WEB_SUBMENUS; k++) {
    free(ui->menu_under[k].put);
    free(ui->menu_under[k].next);
  }

  /* the jar goes with the fetcher, once its requests are done: what's
   * kept written now, in case they aren't before the exit */
  if (ui->jar) {
    ctui_wm_cookies_save(ui->jar);
  }

  ctui_wm_fetch_free(ui->fx);
  ctui_wm_sites_free(&ui->sites);
  ctui_app_free(&ui->app);
  ctui_screen_free(screen);
  ctui_shutdown();

  return 0;
}
