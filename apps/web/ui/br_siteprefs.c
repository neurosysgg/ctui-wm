/* ctui-web's page view: the Sites window (Edit > Sites..., S) -- every
 * site ctui-web holds something about (apps/web/siteprefs.h: cookies,
 * scripts, the filters' trust) over the page, the picked one's cookies
 * under it; decisions changed and cookies removed there
 * (browser_internal.h). */
#define _GNU_SOURCE

#include "browser_internal.h"

#include "siteprefs.h"

#include "web/filter.h"
#include "widgets/table.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* the window, its two tables (widgets of their own, inside its frame) */
CTUI_WIDGET g_sp_w, g_sp_sites_w, g_sp_cookies_w;

static int g_open;
static int g_focus;   /* 0 the sites, 1 the cookies */
static int g_finding; /* typing into the sites' filter */
/* a decision about the shown page's site changed: fetched again at close */
static int g_touched;
static char g_shown_site[256];
static CTUI_WM_WEB_SITEPREFS g_sp;
static CTUI_WM_COOKIE *g_ck;
static int g_nck;
static CTUI_TABLE g_sites_t, g_cookies_t;

static const CTUI_TABLE_COLUMN SITE_COLS[] = {
    {"Site", 0, 0},   {"Cookies", 9, 0},  {"n", 4, 1},
    {"Until", 11, 0}, {"Scripts", 10, 0}, {"Filters", 9, 0}};
static const CTUI_TABLE_COLUMN COOKIE_COLS[] = {{"Name", 0, 0},
                                                {"Domain", 0, 0},
                                                {"Path", 10, 0},
                                                {"Expires", 11, 0},
                                                {"Flags", 16, 0}};

static long long now_s(void) { return (long long)time(NULL); }

static const CTUI_WM_WEB_SITEPREF *picked(void) {
  return ctui_wm_web_siteprefs_row(&g_sp, g_sites_t.selected);
}

/* --- the tables' cells --- */

static const char *site_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  const CTUI_WM_WEB_SITEPREF *r = ctui_wm_web_siteprefs_row(&g_sp, row);
  if (!r) {
    return "";
  }
  switch (col) {
  case 0:
    return r->site;
  case 1:
    return r->wanted ? "ask (wants)"
                     : ctui_wm_web_siteprefs_cookies_word(r->cookies);
  case 2:
    if (!r->count) {
      return "";
    }
    snprintf(scratch, cap, "%d", r->count);
    return scratch;
  case 3:
    if (!r->count) {
      return "";
    }
    ctui_wm_web_siteprefs_when(r->lasts, now_s(), scratch, cap);
    return scratch;
  case 4:
    return ctui_wm_web_siteprefs_scripts_word(r->scripts);
  default:
    return ctui_wm_web_siteprefs_filters_word(r->filters);
  }
}

static const char *cookie_cell(void *ctx, int row, int col, char *scratch,
                               size_t cap) {
  (void)ctx;
  if (row < 0 || row >= g_nck) {
    return "";
  }
  const CTUI_WM_COOKIE *k = &g_ck[row];
  switch (col) {
  case 0:
    return k->name;
  case 1:
    snprintf(scratch, cap, "%s%s", k->host_only ? "" : ".", k->domain);
    return scratch;
  case 2:
    return k->path;
  case 3:
    ctui_wm_web_siteprefs_when(k->expires, now_s(), scratch, cap);
    return scratch;
  default:
    snprintf(scratch, cap, "%s%s%s", k->secure ? "Secure" : "",
             k->secure && k->http_only ? " " : "",
             k->http_only ? "HttpOnly" : "");
    return scratch;
  }
}

/* --- the rows --- */

/* the picked site's cookies read again */
static void cookies_load(void) {
  ctui_wm_cookies_list_free(g_ck, g_nck);
  g_ck = NULL;
  g_nck = 0;
  const CTUI_WM_WEB_SITEPREF *r = picked();
  if (r && g_jar) {
    g_nck = ctui_wm_cookies_list(g_jar, r->site, now_s(), &g_ck);
    g_nck = g_nck < 0 ? 0 : g_nck;
  }
  g_cookies_t.count = g_nck;
  ctui_table_select(&g_cookies_t, g_cookies_t.selected);
}

/* the sites read again, the cursor kept on site (NULL: the one it's on) */
static void sites_load(const char *site) {
  char keep[256] = "";
  const CTUI_WM_WEB_SITEPREF *r = picked();
  snprintf(keep, sizeof keep, "%s", site ? site : r ? r->site : "");
  char path[4096];
  if (ctui_wm_web_siteprefs_load(
          &g_sp, g_jar,
          ctui_wm_cookies_path("filters", path, sizeof path) == 0 ? path : NULL,
          now_s()) != 0) {
    ctui_wm_web_br_status(1, "sites: no memory");
  }
  g_sites_t.count = g_sp.nshown;
  int at = ctui_wm_web_siteprefs_find(&g_sp, keep);
  ctui_table_select(&g_sites_t, at >= 0 ? at : g_sites_t.selected);
  cookies_load();
}

int ctui_wm_web_br_siteprefs_open(void) { return g_open; }

void ctui_wm_web_br_siteprefs_show(void) {
  g_sites_t = (CTUI_TABLE){.columns = SITE_COLS,
                           .column_count = 6,
                           .header = 1,
                           .sort_col = -1,
                           .cell = site_cell,
                           .style = &g_sh->style};
  g_cookies_t = (CTUI_TABLE){.columns = COOKIE_COLS,
                             .column_count = 5,
                             .header = 1,
                             .sort_col = -1,
                             .cell = cookie_cell,
                             .style = &g_sh->style};
  g_shown_site[0] = '\0';
  const char *u = g_wv->page.cur.url;
  if (u) {
    ctui_wm_cookies_url_site(u, g_shown_site, sizeof g_shown_site);
  }
  ctui_wm_web_siteprefs_filter(&g_sp, "");
  g_open = 1;
  g_focus = g_finding = g_touched = 0;
  sites_load(g_shown_site);
}

static void close_window(void) {
  g_open = 0;
  ctui_wm_cookies_list_free(g_ck, g_nck);
  g_ck = NULL;
  g_nck = 0;
  ctui_wm_web_siteprefs_free(&g_sp);
  if (g_touched && g_wv->page.cur.url) {
    ctui_wm_page_reload(&g_wv->page);
  }
}

/* --- what the keys do --- */

/* the picked site's row changed something of the shown page's */
static void touched(const char *site) {
  g_touched |= g_shown_site[0] && !strcmp(site, g_shown_site);
}

static void cookies_decide(int policy) {
  const CTUI_WM_WEB_SITEPREF *r = picked();
  if (!r || !g_jar) {
    return;
  }
  char site[256];
  snprintf(site, sizeof site, "%s", r->site);
  if (ctui_wm_cookies_decide(g_jar, site, policy) != 0) {
    ctui_wm_web_br_status(1, "%s: the decision couldn't be written", site);
  } else {
    ctui_wm_web_br_status(0, "%s's cookies: %s", site,
                          ctui_wm_web_siteprefs_cookies_word(policy));
  }
  touched(site);
  sites_load(site);
}

/* allow -> never -> ask -> allow */
static void scripts_next(void) {
  const CTUI_WM_WEB_SITEPREF *r = picked();
  if (!r) {
    return;
  }
  char site[256];
  snprintf(site, sizeof site, "%s", r->site);
  int next = r->scripts == CTUI_WM_SCRIPT_SITE_ALLOW ||
                     r->scripts == CTUI_WM_SCRIPT_SITE_SESSION
                 ? CTUI_WM_SCRIPT_SITE_NEVER
             : r->scripts == CTUI_WM_SCRIPT_SITE_NEVER
                 ? CTUI_WM_SCRIPT_SITE_ASK
                 : CTUI_WM_SCRIPT_SITE_ALLOW;
  if (ctui_wm_scripts_sites_decide(site, next) != 0) {
    ctui_wm_web_br_status(1, "%s: the decision couldn't be written", site);
  } else {
    ctui_wm_web_br_status(0, "%s's scripts: %s", site,
                          ctui_wm_web_siteprefs_scripts_word(next));
  }
  touched(site);
  sites_load(site);
}

static void trust_toggle(void) {
  const CTUI_WM_WEB_SITEPREF *r = picked();
  char path[4096], site[256];
  if (!r || ctui_wm_cookies_path("filters", path, sizeof path) != 0) {
    return;
  }
  snprintf(site, sizeof site, "%s", r->site);
  if (r->filters == CTUI_WM_WEB_FILTERS_LISTED) {
    ctui_wm_web_br_status(1,
                          "%s: a subscribed list trusts it (not yours to "
                          "undo here)",
                          site);
    return;
  }
  int on = r->filters != CTUI_WM_WEB_FILTERS_TRUSTED;
  if (ctui_wm_filter_trust(path, site, on) != 0) {
    ctui_wm_web_br_status(1, "%s: the filters file can't be written", path);
    return;
  }
  ctui_wm_filter_open(path);
  ctui_wm_web_br_status(0,
                        on ? "%s trusted: the filter lists do nothing on it"
                           : "%s: the filter lists on again",
                        site);
  touched(site);
  sites_load(site);
}

/* Del: the picked cookie, or all the picked site's (signed out) */
static void remove_picked(void) {
  const CTUI_WM_WEB_SITEPREF *r = picked();
  if (!r || !g_jar) {
    return;
  }
  char site[256];
  snprintf(site, sizeof site, "%s", r->site);
  if (g_focus == 1) {
    int i = g_cookies_t.selected;
    if (i < 0 || i >= g_nck) {
      return;
    }
    ctui_wm_cookies_remove(g_jar, g_ck[i].name, g_ck[i].domain, g_ck[i].path);
    ctui_wm_web_br_status(0, "%s: cookie %s removed", site, g_ck[i].name);
  } else {
    if (!r->count) {
      ctui_wm_web_br_status(0, "%s holds no cookies", site);
      return;
    }
    ctui_wm_cookies_forget(g_jar, site);
    ctui_wm_web_br_status(0, "%s: signed out (its cookies removed)", site);
  }
  ctui_wm_cookies_save(g_jar);
  touched(site);
  sites_load(site);
}

static int is_key(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

static void find_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  size_t n = strlen(g_sp.filter);
  char text[sizeof g_sp.filter];
  snprintf(text, sizeof text, "%s", g_sp.filter);
  if (kp->type == CTUI_KEY_ENTER) {
    g_finding = 0;
    return;
  }
  if (kp->type == CTUI_KEY_ESC) {
    g_finding = 0;
    text[0] = '\0';
  } else if (kp->type == CTUI_KEY_CHAR && (kp->ch == 0x7f || kp->ch == 0x08)) {
    if (!n) {
      g_finding = 0;
      return;
    }
    while (n && (text[n - 1] & 0xc0) == 0x80) {
      n--;
    }
    text[n ? n - 1 : 0] = '\0';
  } else if (kp->type == CTUI_KEY_CHAR && kp->ch > ' ' && kp->ch < 0x7f &&
             n + 1 < sizeof text) {
    text[n] = (char)kp->ch;
    text[n + 1] = '\0';
  } else {
    return;
  }
  ctui_wm_web_siteprefs_filter(&g_sp, text);
  g_sites_t.count = g_sp.nshown;
  ctui_table_select(&g_sites_t, 0);
  cookies_load();
}

int ctui_wm_web_br_siteprefs_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (!g_open) {
    return 0;
  }
  if (g_finding) {
    find_key(kp);
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC || is_key(kp, 'q') || is_key(kp, 'S')) {
    close_window();
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    g_focus = !g_focus;
    return 1;
  }
  if (kp->type == CTUI_KEY_DELETE || is_key(kp, 'd')) {
    remove_picked();
    return 1;
  }
  if (is_key(kp, '/')) {
    g_finding = 1;
    g_focus = 0;
    return 1;
  }
  static const struct {
    char ch;
    int policy;
  } DECIDE[] = {{'k', CTUI_WM_COOKIES_KEEP},
                {'a', CTUI_WM_COOKIES_ALLOW},
                {'n', CTUI_WM_COOKIES_NEVER},
                {'?', CTUI_WM_COOKIES_ASK}};
  for (size_t i = 0; i < sizeof DECIDE / sizeof *DECIDE; i++) {
    if (is_key(kp, (uint32_t)DECIDE[i].ch)) {
      cookies_decide(DECIDE[i].policy);
      return 1;
    }
  }
  if (is_key(kp, 'j')) {
    scripts_next();
    return 1;
  }
  if (is_key(kp, 'f')) {
    trust_toggle();
    return 1;
  }
  CTUI_TABLE *t = g_focus ? &g_cookies_t : &g_sites_t;
  int was = g_sites_t.selected;
  ctui_table_key(t, kp);
  if (!g_focus && g_sites_t.selected != was) {
    g_cookies_t.selected = 0;
    cookies_load();
  }
  return 1;
}

int ctui_wm_web_br_siteprefs_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  if (!g_open) {
    return 0;
  }
  if (ctui_widget_contains(&g_sp_sites_w, m->row, m->col)) {
    int was = g_sites_t.selected;
    if (ctui_table_mouse(&g_sites_t, &g_sp_sites_w, m) != CTUI_TABLE_NONE) {
      g_focus = 0;
    }
    if (g_sites_t.selected != was) {
      g_cookies_t.selected = 0;
      cookies_load();
    }
  } else if (ctui_widget_contains(&g_sp_cookies_w, m->row, m->col)) {
    if (ctui_table_mouse(&g_cookies_t, &g_sp_cookies_w, m) != CTUI_TABLE_NONE) {
      g_focus = 1;
    }
  }
  /* the window's modal: the page under it takes nothing */
  return 1;
}

/* --- drawn --- */

/* the window's box (screen cells): over all but the outermost rows */
static void box(const CTUI_COMPOSITOR *comp, int *x, int *y, int *w, int *h) {
  int small = comp->cols < 50 || comp->rows < 14;
  *x = small ? 0 : 2;
  *y = small ? 0 : 1;
  *w = comp->cols - 2 * *x;
  *h = comp->rows - 2 * *y;
}

/* the inside's rows: the sites' table, a heading, the cookies' table,
 * the detail line */
static void parts(const CTUI_COMPOSITOR *comp, int *sites, int *cookies) {
  int x, y, w, h;
  box(comp, &x, &y, &w, &h);
  int r = h - 4;
  r = r < 2 ? 2 : r;
  *sites = (r + 1) / 2;
  *cookies = r - *sites;
}

void ctui_wm_web_br_siteprefs_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int x, y, w, h, s, c;
  box(comp, &x, &y, &w, &h);
  parts(comp, &s, &c);
  if (self == &g_sp_w) {
    self->x = x;
    self->y = y;
    self->w = w;
    self->h = h;
    return;
  }
  self->widget_data = self == &g_sp_sites_w ? &g_sites_t : &g_cookies_t;
  self->x = x + 1;
  self->w = w - 2 > 1 ? w - 2 : 1;
  self->y = self == &g_sp_sites_w ? y + 1 : y + 2 + s;
  self->h = self == &g_sp_sites_w ? s : c;
}

void ctui_wm_web_br_siteprefs_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (!g_open) {
    return;
  }
  if (self != &g_sp_w) {
    ctui_table_render(self, comp);
    return;
  }
  const CTUI_STYLE *st = ctui_style_of(&g_sh->style);
  int w = self->w, h = self->h, s, c;
  parts(comp, &s, &c);
  unsigned char fg = st->fg, bg = st->bg, dim = st->dim_fg;
  CTUI_CONTROL frame = {
      .kind = CTUI_CONTROL_FRAME, .rows = h, .label = 2, .label_cols = 7};
  int drawn = ctui_style_control(st, self, comp, 0, 0, w, &frame, bg);
  int mid = 1 + s; /* the cookies' heading */
  for (int r = 0; r < h; r++) {
    for (int col = 0; col < w; col++) {
      uint32_t ch = ' ';
      if (drawn && r != mid) {
        /* the frame is under the cells: they're blank */
      } else if (r == 0 || r == h - 1) {
        ch = col == 0       ? (r ? 0x2570 : 0x256d)
             : col == w - 1 ? (r ? 0x256f : 0x256e)
                            : 0x2500;
      } else if (r == mid) {
        ch = drawn          ? 0x2500
             : col == 0     ? 0x251c
             : col == w - 1 ? 0x2524
                            : 0x2500;
      } else if (col == 0 || col == w - 1) {
        ch = 0x2502;
      }
      ctui_widget_putc(self, comp, r, col, ch, dim, bg);
    }
  }
  ctui_widget_puts_cut(self, comp, 0, 2, " Sites ", w - 4,
                       g_focus ? dim : st->title_fg, bg);
  const CTUI_WM_WEB_SITEPREF *r = picked();
  char t[400];
  snprintf(t, sizeof t, " %s%s ", r ? r->site : "no site",
           r ? "'s cookies" : "");
  ctui_widget_puts_cut(self, comp, mid, 2, t, w - 4,
                       g_focus ? st->title_fg : dim, bg);
  if (g_finding || g_sp.filter[0]) {
    snprintf(t, sizeof t, " /%s%s ", g_sp.filter, g_finding ? "_" : "");
    int tw = ctui_utf8_width(t);
    ctui_widget_puts_cut(self, comp, 0, w - 2 - tw, t, tw, fg, bg);
  }
  /* the detail line: the cookie's value, or the site's in words */
  int detail = h - 2;
  if (g_focus && g_cookies_t.selected >= 0 && g_cookies_t.selected < g_nck) {
    const CTUI_WM_COOKIE *k = &g_ck[g_cookies_t.selected];
    snprintf(t, sizeof t, "%s=%s", k->name, k->value);
  } else if (r) {
    snprintf(
        t, sizeof t, "%s: %s%s", r->site,
        r->wanted                             ? "wants cookies, not decided"
        : r->cookies == CTUI_WM_COOKIES_KEEP  ? "kept signed in (on disk)"
        : r->cookies == CTUI_WM_COOKIES_ALLOW ? "cookies till ctui-web closes"
        : r->cookies == CTUI_WM_COOKIES_NEVER ? "cookies never kept"
                                              : "cookies asked about",
        g_shown_site[0] && !strcmp(r->site, g_shown_site) ? " -- the page shown"
                                                          : "");
  } else {
    snprintf(t, sizeof t, "%s",
             g_sp.filter[0] ? "no site matches" : "no site holds anything yet");
  }
  ctui_widget_puts_cut(self, comp, detail, 2, t, w - 4, fg, bg);
  const char *hint =
      g_finding ? " type to find a site · Enter keep · Esc clear "
      : g_focus ? " Del remove · Tab the sites · Esc close "
                : " cookies: k keep · a session · n never · ? ask · "
                  "j scripts · f filters · Del sign out · / find · Esc ";
  ctui_widget_puts_cut(self, comp, h - 1, 2, hint, w - 4, dim, bg);
}
