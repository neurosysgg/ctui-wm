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

/* a decision about the shown page's site changed: fetched again at close */

static const CTUI_TABLE_COLUMN SITE_COLS[] = {
    {"Site", 0, 0},   {"Cookies", 9, 0},  {"n", 4, 1},
    {"Until", 11, 0}, {"Scripts", 10, 0}, {"Filters", 9, 0}};
static const CTUI_TABLE_COLUMN COOKIE_COLS[] = {{"Name", 0, 0},
                                                {"Domain", 0, 0},
                                                {"Path", 10, 0},
                                                {"Expires", 11, 0},
                                                {"Flags", 16, 0}};

static long long now_s(void) { return (long long)time(NULL); }

static const CTUI_WM_WEB_SITEPREF *picked(WEB_UI *ui) {
  return ctui_wm_web_siteprefs_row(&ui->sp.sp, ui->sp.sites_t.selected);
}

/* --- the tables' cells --- */

static const char *site_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  WEB_UI *ui = ctx;
  const CTUI_WM_WEB_SITEPREF *sitepref =
      ctui_wm_web_siteprefs_row(&ui->sp.sp, row);

  if (!sitepref) {
    return "";
  }

  switch (col) {
  case 0:
    return sitepref->site;
  case 1:
    return sitepref->wanted
               ? "ask (wants)"
               : ctui_wm_web_siteprefs_cookies_word(sitepref->cookies);
  case 2:
    if (!sitepref->count) {
      return "";
    }

    snprintf(scratch, cap, "%d", sitepref->count);
    return scratch;
  case 3:
    if (!sitepref->count) {
      return "";
    }

    ctui_wm_web_siteprefs_when(sitepref->lasts, now_s(), scratch, cap);
    return scratch;
  case 4:
    return ctui_wm_web_siteprefs_scripts_word(sitepref->scripts);
  default:
    return ctui_wm_web_siteprefs_filters_word(sitepref->filters);
  }
}

static const char *cookie_cell(void *ctx, int row, int col, char *scratch,
                               size_t cap) {
  WEB_UI *ui = ctx;
  if (row < 0 || row >= ui->sp.nck) {
    return "";
  }

  const CTUI_WM_COOKIE *cookie = &ui->sp.ck[row];
  switch (col) {
  case 0:
    return cookie->name;
  case 1:
    snprintf(scratch, cap, "%s%s", cookie->host_only ? "" : ".",
             cookie->domain);
    return scratch;
  case 2:
    return cookie->path;
  case 3:
    ctui_wm_web_siteprefs_when(cookie->expires, now_s(), scratch, cap);
    return scratch;
  default:
    snprintf(scratch, cap, "%s%s%s", cookie->secure ? "Secure" : "",
             cookie->secure && cookie->http_only ? " " : "",
             cookie->http_only ? "HttpOnly" : "");
    return scratch;
  }
}

/* --- the rows --- */

/* the picked site's cookies read again */
static void cookies_load(WEB_UI *ui) {
  ctui_wm_cookies_list_free(ui->sp.ck, ui->sp.nck);
  ui->sp.ck = NULL;
  ui->sp.nck = 0;
  const CTUI_WM_WEB_SITEPREF *sitepref = picked(ui);

  if (sitepref && ui->jar) {
    ui->sp.nck =
        ctui_wm_cookies_list(ui->jar, sitepref->site, now_s(), &ui->sp.ck);
    ui->sp.nck = ui->sp.nck < 0 ? 0 : ui->sp.nck;
  }

  ui->sp.cookies_t.count = ui->sp.nck;
  ctui_table_select(&ui->sp.cookies_t, ui->sp.cookies_t.selected);
}

/* the sites read again, the cursor kept on site (NULL: the one it's on) */
static void sites_load(WEB_UI *ui, const char *site) {
  char keep[256] = "";
  const CTUI_WM_WEB_SITEPREF *sitepref = picked(ui);
  snprintf(keep, sizeof keep, "%s",
           site       ? site
           : sitepref ? sitepref->site
                      : "");
  char path[4096];

  if (ctui_wm_web_siteprefs_load(
          &ui->sp.sp, ui->jar, &ui->sc.sites,
          ctui_wm_filter_app(&ui->sc.filters),
          ctui_wm_cookies_path("filters", path, sizeof path) == 0 ? path : NULL,
          now_s()) != 0) {
    ctui_wm_web_br_status(ui, 1, "sites: no memory");
  }

  ui->sp.sites_t.count = ui->sp.sp.nshown;
  int at = ctui_wm_web_siteprefs_find(&ui->sp.sp, keep);

  ctui_table_select(&ui->sp.sites_t, at >= 0 ? at : ui->sp.sites_t.selected);
  cookies_load(ui);
}

int ctui_wm_web_br_siteprefs_open(WEB_UI *ui) { return ui->sp.open; }

void ctui_wm_web_br_siteprefs_show(WEB_UI *ui) {
  ui->sp.sites_t = (CTUI_TABLE){.ctx = ui,
                                .columns = SITE_COLS,
                                .column_count = 6,
                                .header = 1,
                                .sort_col = -1,
                                .cell = site_cell,
                                .style = &ui->sh->style};
  ui->sp.cookies_t = (CTUI_TABLE){.ctx = ui,
                                  .columns = COOKIE_COLS,
                                  .column_count = 5,
                                  .header = 1,
                                  .sort_col = -1,
                                  .cell = cookie_cell,
                                  .style = &ui->sh->style};
  ui->sp.shown_site[0] = '\0';
  const char *page_url = ui->wv->page.cur.url;

  if (page_url) {
    ctui_wm_cookies_url_site(page_url, ui->sp.shown_site,
                             sizeof ui->sp.shown_site);
  }

  ctui_wm_web_siteprefs_filter(&ui->sp.sp, "");
  ui->sp.open = 1;
  ui->sp.focus = ui->sp.finding = ui->sp.touched = 0;
  sites_load(ui, ui->sp.shown_site);
}

static void close_window(WEB_UI *ui) {
  ui->sp.open = 0;
  ctui_wm_cookies_list_free(ui->sp.ck, ui->sp.nck);
  ui->sp.ck = NULL;
  ui->sp.nck = 0;
  ctui_wm_web_siteprefs_free(&ui->sp.sp);

  if (ui->sp.touched && ui->wv->page.cur.url) {
    ctui_wm_page_reload(&ui->wv->page);
  }
}

/* --- what the keys do --- */

/* the picked site's row changed something of the shown page's */
static void touched(WEB_UI *ui, const char *site) {
  ui->sp.touched |= ui->sp.shown_site[0] && !strcmp(site, ui->sp.shown_site);
}

static void cookies_decide(WEB_UI *ui, int policy) {
  const CTUI_WM_WEB_SITEPREF *sitepref = picked(ui);
  if (!sitepref || !ui->jar) {
    return;
  }

  char site[256];
  snprintf(site, sizeof site, "%s", sitepref->site);

  if (ctui_wm_cookies_decide(ui->jar, site, policy) != 0) {
    ctui_wm_web_br_status(ui, 1, "%s: the decision couldn't be written", site);
  }

  else {
    ctui_wm_web_br_status(ui, 0, "%s's cookies: %s", site,
                          ctui_wm_web_siteprefs_cookies_word(policy));
  }

  touched(ui, site);
  sites_load(ui, site);
}

/* allow -> never -> ask -> allow */
static void scripts_next(WEB_UI *ui) {
  const CTUI_WM_WEB_SITEPREF *sitepref = picked(ui);
  if (!sitepref) {
    return;
  }

  char site[256];
  snprintf(site, sizeof site, "%s", sitepref->site);
  int next = sitepref->scripts == CTUI_WM_SCRIPT_SITE_ALLOW ||
                     sitepref->scripts == CTUI_WM_SCRIPT_SITE_SESSION
                 ? CTUI_WM_SCRIPT_SITE_NEVER
             : sitepref->scripts == CTUI_WM_SCRIPT_SITE_NEVER
                 ? CTUI_WM_SCRIPT_SITE_ASK
                 : CTUI_WM_SCRIPT_SITE_ALLOW;

  if (ctui_wm_scripts_sites_decide(&ui->sc.sites, site, next) != 0) {
    ctui_wm_web_br_status(ui, 1, "%s: the decision couldn't be written", site);
  }

  else {
    ctui_wm_web_br_status(ui, 0, "%s's scripts: %s", site,
                          ctui_wm_web_siteprefs_scripts_word(next));
  }

  touched(ui, site);
  sites_load(ui, site);
}

static void trust_toggle(WEB_UI *ui) {
  const CTUI_WM_WEB_SITEPREF *sitepref = picked(ui);
  char path[4096];
  char site[256];

  if (!sitepref || ctui_wm_cookies_path("filters", path, sizeof path) != 0) {
    return;
  }

  snprintf(site, sizeof site, "%s", sitepref->site);
  if (sitepref->filters == CTUI_WM_WEB_FILTERS_LISTED) {
    ctui_wm_web_br_status(ui, 1,
                          "%s: a subscribed list trusts it (not yours to "
                          "undo here)",
                          site);
    return;
  }

  int on = sitepref->filters != CTUI_WM_WEB_FILTERS_TRUSTED;
  if (ctui_wm_filter_trust(path, site, on) != 0) {
    ctui_wm_web_br_status(ui, 1, "%s: the filters file can't be written", path);
    return;
  }

  ctui_wm_filter_open(&ui->sc.filters, path);
  ctui_wm_web_br_status(ui, 0,
                        on ? "%s trusted: the filter lists do nothing on it"
                           : "%s: the filter lists on again",
                        site);
  touched(ui, site);
  sites_load(ui, site);
}

/* Del: the picked cookie, or all the picked site's (signed out) */
static void remove_picked(WEB_UI *ui) {
  const CTUI_WM_WEB_SITEPREF *sitepref = picked(ui);
  if (!sitepref || !ui->jar) {
    return;
  }

  char site[256];
  snprintf(site, sizeof site, "%s", sitepref->site);

  if (ui->sp.focus == 1) {
    int i = ui->sp.cookies_t.selected;
    if (i < 0 || i >= ui->sp.nck) {
      return;
    }

    ctui_wm_cookies_remove(ui->jar, ui->sp.ck[i].name, ui->sp.ck[i].domain,
                           ui->sp.ck[i].path);
    ctui_wm_web_br_status(ui, 0, "%s: cookie %s removed", site,
                          ui->sp.ck[i].name);
  }

  else {
    if (!sitepref->count) {
      ctui_wm_web_br_status(ui, 0, "%s holds no cookies", site);
      return;
    }

    ctui_wm_cookies_forget(ui->jar, site);
    ctui_wm_web_br_status(ui, 0, "%s: signed out (its cookies removed)", site);
  }

  ctui_wm_cookies_save(ui->jar);
  touched(ui, site);
  sites_load(ui, site);
}

static int is_key(const CTUI_KEYPRESS_EVENT_DATA *keypress, uint32_t ch) {
  return keypress->type == CTUI_KEY_CHAR && keypress->ch == ch &&
         !(keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

static void find_key(WEB_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  size_t len = strlen(ui->sp.sp.filter);
  char text[sizeof ui->sp.sp.filter];

  snprintf(text, sizeof text, "%s", ui->sp.sp.filter);
  if (keypress->type == CTUI_KEY_ENTER) {
    ui->sp.finding = 0;
    return;
  }

  if (keypress->type == CTUI_KEY_ESC) {
    ui->sp.finding = 0;
    text[0] = '\0';
  }

  else if (keypress->type == CTUI_KEY_CHAR &&
           (keypress->ch == 0x7f || keypress->ch == 0x08)) {
    if (!len) {
      ui->sp.finding = 0;
      return;
    }

    while (len && (text[len - 1] & 0xc0) == 0x80) {
      len--;
    }

    text[len ? len - 1 : 0] = '\0';
  }

  else if (keypress->type == CTUI_KEY_CHAR && keypress->ch > ' ' &&
           keypress->ch < 0x7f && len + 1 < sizeof text) {
    text[len] = (char)keypress->ch;
    text[len + 1] = '\0';
  }

  else {
    return;
  }

  ctui_wm_web_siteprefs_filter(&ui->sp.sp, text);
  ui->sp.sites_t.count = ui->sp.sp.nshown;
  ctui_table_select(&ui->sp.sites_t, 0);
  cookies_load(ui);
}

int ctui_wm_web_br_siteprefs_key(WEB_UI *ui,
                                 const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (!ui->sp.open) {
    return 0;
  }

  if (ui->sp.finding) {
    find_key(ui, keypress);
    return 1;
  }

  if (keypress->type == CTUI_KEY_ESC || is_key(keypress, 'q') ||
      is_key(keypress, 'S')) {
    close_window(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_TAB || keypress->type == CTUI_KEY_BACKTAB) {
    ui->sp.focus = !ui->sp.focus;
    return 1;
  }

  if (keypress->type == CTUI_KEY_DELETE || is_key(keypress, 'd')) {
    remove_picked(ui);
    return 1;
  }

  if (is_key(keypress, '/')) {
    ui->sp.finding = 1;
    ui->sp.focus = 0;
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
    if (is_key(keypress, (uint32_t)DECIDE[i].ch)) {
      cookies_decide(ui, DECIDE[i].policy);
      return 1;
    }
  }

  if (is_key(keypress, 'j')) {
    scripts_next(ui);
    return 1;
  }

  if (is_key(keypress, 'f')) {
    trust_toggle(ui);
    return 1;
  }

  CTUI_TABLE *table = ui->sp.focus ? &ui->sp.cookies_t : &ui->sp.sites_t;
  int was = ui->sp.sites_t.selected;

  ctui_table_key(table, keypress);
  if (!ui->sp.focus && ui->sp.sites_t.selected != was) {
    ui->sp.cookies_t.selected = 0;
    cookies_load(ui);
  }

  return 1;
}

int ctui_wm_web_br_siteprefs_mouse(WEB_UI *ui,
                                   const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (!ui->sp.open) {
    return 0;
  }

  if (ctui_widget_contains(&ui->sp_sites_w, mouse->row, mouse->col)) {
    int was = ui->sp.sites_t.selected;
    int what = ctui_table_mouse(&ui->sp.sites_t, &ui->sp_sites_w, mouse);

    if (what != CTUI_TABLE_NONE && what != CTUI_TABLE_HOVER) {
      ui->sp.focus = 0;
    }

    if (ui->sp.sites_t.selected != was) {
      ui->sp.cookies_t.selected = 0;
      cookies_load(ui);
    }
  }

  else if (ctui_widget_contains(&ui->sp_cookies_w, mouse->row, mouse->col)) {
    int what = ctui_table_mouse(&ui->sp.cookies_t, &ui->sp_cookies_w, mouse);
    if (what != CTUI_TABLE_NONE && what != CTUI_TABLE_HOVER) {
      ui->sp.focus = 1;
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
  int x;
  int y;
  int w;
  int h;
  box(comp, &x, &y, &w, &h);

  int rows_left = h - 4;
  rows_left = rows_left < 2 ? 2 : rows_left;
  *sites = (rows_left + 1) / 2;
  *cookies = rows_left - *sites;
}

void ctui_wm_web_br_siteprefs_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  int x;
  int y;
  int w;
  int h;
  int sites_part;
  int choices_part;

  box(comp, &x, &y, &w, &h);
  parts(comp, &sites_part, &choices_part);

  if (self == &ui->sp_w) {
    self->x = x;
    self->y = y;
    self->w = w;
    self->h = h;

    return;
  }

  self->x = x + 1;
  self->w = w - 2 > 1 ? w - 2 : 1;
  self->y = self == &ui->sp_sites_w ? y + 1 : y + 2 + sites_part;
  self->h = self == &ui->sp_sites_w ? sites_part : choices_part;
}

void ctui_wm_web_br_siteprefs_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  if (!ui->sp.open) {
    return;
  }

  if (self != &ui->sp_w) {
    /* a table's widget: its data stays ui, the table handed to a copy */
    CTUI_WIDGET widget = *self;
    widget.widget_data =
        self == &ui->sp_sites_w ? &ui->sp.sites_t : &ui->sp.cookies_t;
    ctui_table_render(&widget, comp);

    return;
  }

  const CTUI_STYLE *style = ctui_style_of(&ui->sh->style);
  int w = self->w;
  int h = self->h;
  int sites_part;
  int choices_part;
  parts(comp, &sites_part, &choices_part);

  unsigned char fg = style->fg;
  unsigned char bg = style->bg;
  unsigned char dim = style->dim_fg;
  CTUI_CONTROL frame = {
      .kind = CTUI_CONTROL_FRAME, .rows = h, .label = 2, .label_cols = 7};
  int drawn = ctui_style_control(style, self, comp, 0, 0, w, &frame, bg);
  int mid = 1 + sites_part; /* the cookies' heading */

  for (int r = 0; r < h; r++) {
    for (int col = 0; col < w; col++) {
      uint32_t ch = ' ';
      if (drawn && r != mid) {
        /* the frame is under the cells: they're blank */
      }

      else if (r == 0 || r == h - 1) {
        ch = col == 0       ? (r ? 0x2570 : 0x256d)
             : col == w - 1 ? (r ? 0x256f : 0x256e)
                            : 0x2500;
      }

      else if (r == mid) {
        ch = drawn          ? 0x2500
             : col == 0     ? 0x251c
             : col == w - 1 ? 0x2524
                            : 0x2500;
      }

      else if (col == 0 || col == w - 1) {
        ch = 0x2502;
      }

      ctui_widget_putc(self, comp, r, col, ch, dim, bg);
    }
  }

  ctui_widget_puts_cut(self, comp, 0, 2, " Sites ", w - 4,
                       ui->sp.focus ? dim : style->title_fg, bg);
  const CTUI_WM_WEB_SITEPREF *sitepref = picked(ui);
  char text[400];

  snprintf(text, sizeof text, " %s%s ", sitepref ? sitepref->site : "no site",
           sitepref ? "'s cookies" : "");
  ctui_widget_puts_cut(self, comp, mid, 2, text, w - 4,
                       ui->sp.focus ? style->title_fg : dim, bg);

  if (ui->sp.finding || ui->sp.sp.filter[0]) {
    snprintf(text, sizeof text, " /%s%s ", ui->sp.sp.filter,
             ui->sp.finding ? "_" : "");
    int width = ctui_utf8_width(text);

    ctui_widget_puts_cut(self, comp, 0, w - 2 - width, text, width, fg, bg);
  }

  /* the detail line: the cookie's value, or the site's in words */
  int detail = h - 2;
  if (ui->sp.focus && ui->sp.cookies_t.selected >= 0 &&
      ui->sp.cookies_t.selected < ui->sp.nck) {
    const CTUI_WM_COOKIE *cookie = &ui->sp.ck[ui->sp.cookies_t.selected];
    snprintf(text, sizeof text, "%s=%s", cookie->name, cookie->value);
  }

  else if (sitepref) {
    snprintf(
        text, sizeof text, "%s: %s%s", sitepref->site,
        sitepref->wanted ? "wants cookies, not decided"
        : sitepref->cookies == CTUI_WM_COOKIES_KEEP ? "kept signed in (on disk)"
        : sitepref->cookies == CTUI_WM_COOKIES_ALLOW
            ? "cookies till ctui-web closes"
        : sitepref->cookies == CTUI_WM_COOKIES_NEVER ? "cookies never kept"
                                                     : "cookies asked about",
        ui->sp.shown_site[0] && !strcmp(sitepref->site, ui->sp.shown_site)
            ? " -- the page shown"
            : "");
  }

  else {
    snprintf(text, sizeof text, "%s",
             ui->sp.sp.filter[0] ? "no site matches"
                                 : "no site holds anything yet");
  }

  ctui_widget_puts_cut(self, comp, detail, 2, text, w - 4, fg, bg);
  const char *hint =
      ui->sp.finding ? " type to find a site · Enter keep · Esc clear "
      : ui->sp.focus ? " Del remove · Tab the sites · Esc close "
                     : " cookies: k keep · a session · n never · ? ask · "
                       "j scripts · f filters · Del sign out · / find · Esc ";

  ctui_widget_puts_cut(self, comp, h - 1, 2, hint, w - 4, dim, bg);
}
