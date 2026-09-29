/* ctui-feeds' reader (feeds_internal.h): the state and its sources, the
 * fetches (refreshing, adding, an item's page) and what they bring, the
 * list, an open item */
/* strcasestr(), pipe2() */
#define _GNU_SOURCE

#include "ui/feeds_internal.h"

#include "notice.h"
#include "refresh.h"

#include "base/charset.h"
#include "web/cache.h"
#include "web/url.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static CTUI_APP g_app; /* static: ctui has a global g_app of its own */

CTUI_WM_FEEDS g_st;

SROW *g_side;
int g_nside, g_side_sel, g_side_top, g_side_page;
int g_focus = FOCUS_LIST;

int g_src_kind = SRC_ALL;
char g_src_key[4096];
REF *g_refs;
int g_nrefs;
CTUI_TABLE g_list;
char g_filter[256];

int g_view, g_view_row, g_view_page, g_page_loading;
char g_view_err[512];
CTUI_WM_MARKUP_VIEW g_mv;
CTUI_WIDGET g_mv_area;

CTUI_DIALOG g_dlg = {.progress = -1};
int g_dlg_kind;

char g_status[512];
int g_status_error;
int g_busy;
CTUI_WIDGET g_header_w, g_side_w, g_main_w, g_status_w, g_dlg_w;

static CTUI_WM_FETCH *g_fx;
static char **g_closed; /* folded folders' names */
static int g_nclosed;
static unsigned char *g_dirty; /* per feed: flags to save */
static int g_ndirty;

/* a fetch on its way */
enum { JOB_REFRESH, JOB_ADD, JOB_PAGE };
typedef struct {
  unsigned id;
  int kind, hop;
  char url[4096];
  char folder[256]; /* JOB_ADD's */
} JOB;
static JOB *g_jobs;
static int g_njobs, g_capjobs;
static void subs_changing(void);
static void subs_changed(void);

/* a refresh round's tally, told when its last fetch is in */
static int g_round_new, g_round_failed, g_round_feeds;

void ctui_wm_feeds_rd_status(int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_status_error = error;
}

const char *ctui_wm_feeds_rd_span(long long s) {
  static char b[32];
  if (s < 90) {
    snprintf(b, sizeof b, "%lld s", s);
  } else if (s < 5400) {
    snprintf(b, sizeof b, "%lld min", s / 60);
  } else if (s < 48 * 3600) {
    snprintf(b, sizeof b, "%lld h", s / 3600);
  } else {
    snprintf(b, sizeof b, "%lld days", s / 86400);
  }
  return b;
}

void ctui_wm_feeds_rd_title(void) {
  char t[400];
  snprintf(t, sizeof t, "Feeds \xc2\xb7 %s", ctui_wm_feeds_rd_label());
  ctui_wm_appshell_title(t);
}

CTUI_WM_FEEDS_ITEM *ctui_wm_feeds_rd_item(int row, CTUI_WM_FEEDS_FEED **f) {
  if (row < 0 || row >= g_nrefs) {
    return NULL;
  }
  REF r = g_refs[row];
  if (r.feed < 0 || r.feed >= g_st.n || r.item < 0 ||
      r.item >= g_st.feeds[r.feed].nitems) {
    return NULL;
  }
  if (f) {
    *f = &g_st.feeds[r.feed];
  }
  return &g_st.feeds[r.feed].items[r.item];
}

/* the dirty flags follow the feeds' count */
static void dirty_fit(void) {
  if (g_ndirty >= g_st.n) {
    return;
  }
  unsigned char *d = realloc(g_dirty, (size_t)g_st.n);
  if (!d) {
    return;
  }
  memset(d + g_ndirty, 0, (size_t)(g_st.n - g_ndirty));
  g_dirty = d;
  g_ndirty = g_st.n;
}

static void save_dirty(void) {
  for (int i = 0; i < g_ndirty && i < g_st.n; i++) {
    if (g_dirty[i]) {
      ctui_wm_feeds_save_items(&g_st, &g_st.feeds[i]);
      g_dirty[i] = 0;
    }
  }
}

/* --- the sidebar --- */

static int closed(const char *folder) {
  for (int i = 0; i < g_nclosed; i++) {
    if (!strcmp(g_closed[i], folder)) {
      return 1;
    }
  }
  return 0;
}

static void fold(const char *folder) {
  for (int i = 0; i < g_nclosed; i++) {
    if (!strcmp(g_closed[i], folder)) {
      free(g_closed[i]);
      g_closed[i] = g_closed[--g_nclosed];
      return;
    }
  }
  char **n = realloc(g_closed, (size_t)(g_nclosed + 1) * sizeof *n);
  if (n) {
    g_closed = n;
    if ((g_closed[g_nclosed] = strdup(folder))) {
      g_nclosed++;
    }
  }
}

/* 1 if feed i's folder is folder's first feed (folders listed by it) */
static int first_of_folder(int i) {
  for (int j = 0; j < i; j++) {
    if (!strcmp(g_st.feeds[j].folder, g_st.feeds[i].folder)) {
      return 0;
    }
  }
  return 1;
}

static int row_is(const SROW *r, int kind, const char *key) {
  if (r->kind != kind) {
    return 0;
  }
  if (kind == SRC_FOLDER) {
    return !strcmp(r->folder, key);
  }
  if (kind == SRC_FEED) {
    return !strcmp(g_st.feeds[r->feed].url, key);
  }
  return 1;
}

void ctui_wm_feeds_rd_side_build(void) {
  int kind = SRC_ALL;
  char key[4096] = "";
  if (g_side_sel >= 0 && g_side_sel < g_nside) {
    const SROW *r = &g_side[g_side_sel];
    kind = r->kind;
    if (kind == SRC_FOLDER) {
      snprintf(key, sizeof key, "%s", r->folder);
    } else if (kind == SRC_FEED && r->feed < g_st.n) {
      snprintf(key, sizeof key, "%s", g_st.feeds[r->feed].url);
    }
  }
  SROW *rows = malloc(sizeof *rows * (size_t)(2 + 2 * g_st.n));
  if (!rows) {
    return;
  }
  free(g_side);
  g_side = rows;
  g_nside = 0;
  g_side[g_nside++] = (SROW){SRC_ALL, -1, ""};
  g_side[g_nside++] = (SROW){SRC_STAR, -1, ""};
  for (int i = 0; i < g_st.n; i++) {
    if (!g_st.feeds[i].folder[0]) {
      g_side[g_nside++] = (SROW){SRC_FEED, i, ""};
    }
  }
  for (int i = 0; i < g_st.n; i++) {
    const char *fo = g_st.feeds[i].folder;
    if (!fo[0] || !first_of_folder(i)) {
      continue;
    }
    g_side[g_nside++] = (SROW){SRC_FOLDER, -1, fo};
    for (int j = i; !closed(fo) && j < g_st.n; j++) {
      if (!strcmp(g_st.feeds[j].folder, fo)) {
        g_side[g_nside++] = (SROW){SRC_FEED, j, fo};
      }
    }
  }
  int sel = 0;
  for (int i = 0; i < g_nside; i++) {
    if (row_is(&g_side[i], kind, key)) {
      sel = i;
      break;
    }
  }
  /* a folded feed: its folder */
  for (int i = 0; kind == SRC_FEED && !sel && i < g_nside; i++) {
    int f = ctui_wm_feeds_find(&g_st, key);
    if (f >= 0 && g_side[i].kind == SRC_FOLDER &&
        !strcmp(g_side[i].folder, g_st.feeds[f].folder)) {
      sel = i;
    }
  }
  ctui_wm_feeds_rd_side_select(sel);
}

void ctui_wm_feeds_rd_side_select(int row) {
  g_side_sel = row < 0 ? 0 : row >= g_nside ? g_nside - 1 : row;
  int page = g_side_page > 0 ? g_side_page : 1;
  if (g_side_sel < g_side_top) {
    g_side_top = g_side_sel;
  } else if (g_side_sel >= g_side_top + page) {
    g_side_top = g_side_sel - page + 1;
  }
}

int ctui_wm_feeds_rd_side_unread(const SROW *r) {
  int n = 0;
  for (int i = 0; i < g_st.n; i++) {
    const CTUI_WM_FEEDS_FEED *f = &g_st.feeds[i];
    if (r->kind == SRC_STAR) {
      for (int k = 0; k < f->nitems; k++) {
        n += (f->items[k].flags & CTUI_WM_FEEDS_STAR) != 0;
      }
    } else if (r->kind == SRC_ALL ||
               (r->kind == SRC_FOLDER && !strcmp(f->folder, r->folder)) ||
               (r->kind == SRC_FEED && r->feed == i)) {
      n += f->unread;
    }
  }
  return n;
}

int ctui_wm_feeds_rd_side_feed(void) {
  if (g_side_sel < 0 || g_side_sel >= g_nside ||
      g_side[g_side_sel].kind != SRC_FEED) {
    return -1;
  }
  return g_side[g_side_sel].feed;
}

void ctui_wm_feeds_rd_side_activate(void) {
  if (g_side_sel < 0 || g_side_sel >= g_nside) {
    return;
  }
  const SROW *r = &g_side[g_side_sel];
  g_src_kind = r->kind;
  g_src_key[0] = '\0';
  if (r->kind == SRC_FOLDER) {
    snprintf(g_src_key, sizeof g_src_key, "%s", r->folder);
  } else if (r->kind == SRC_FEED) {
    snprintf(g_src_key, sizeof g_src_key, "%s", g_st.feeds[r->feed].url);
    const CTUI_WM_FEEDS_FEED *f = &g_st.feeds[r->feed];
    if (f->err[0]) {
      char when[64] = "";
      long long in = ctui_wm_feeds_due_in(f, (long long)time(NULL));
      if (f->fails > 1 && in > 0) {
        snprintf(when, sizeof when, " \xc2\xb7 failed %d times, next try in %s",
                 f->fails, ctui_wm_feeds_rd_span(in));
      }
      ctui_wm_feeds_rd_status(1, "%s: %s%s", ctui_wm_feeds_label(f), f->err,
                              when);
    }
  }
  if (g_view) {
    ctui_wm_feeds_rd_close();
  }
  g_list.selected = g_list.scroll = 0;
  ctui_wm_feeds_rd_list_build();
  ctui_table_select(&g_list, 0);
  g_focus = FOCUS_LIST;
  ctui_wm_feeds_rd_title();
}

void ctui_wm_feeds_rd_fold(void);
void ctui_wm_feeds_rd_fold(void) {
  if (g_side_sel >= 0 && g_side_sel < g_nside &&
      g_side[g_side_sel].kind == SRC_FOLDER) {
    fold(g_side[g_side_sel].folder);
    ctui_wm_feeds_rd_side_build();
  }
}

/* --- the list --- */

static int in_source(int i, const CTUI_WM_FEEDS_ITEM *it) {
  const CTUI_WM_FEEDS_FEED *f = &g_st.feeds[i];
  switch (g_src_kind) {
  case SRC_STAR:
    return (it->flags & CTUI_WM_FEEDS_STAR) != 0;
  case SRC_FOLDER:
    return !strcmp(f->folder, g_src_key);
  case SRC_FEED:
    return !strcmp(f->url, g_src_key);
  default:
    return 1;
  }
}

/* every word of g_filter in the item's title or its feed's name */
static int passes(const CTUI_WM_FEEDS_FEED *f, const CTUI_WM_FEEDS_ITEM *it) {
  if (!g_filter[0]) {
    return 1;
  }
  char words[sizeof g_filter];
  snprintf(words, sizeof words, "%s", g_filter);
  char *save = NULL;
  for (char *w = strtok_r(words, " ", &save); w;
       w = strtok_r(NULL, " ", &save)) {
    if (!(it->title && strcasestr(it->title, w)) &&
        !strcasestr(ctui_wm_feeds_label(f), w)) {
      return 0;
    }
  }
  return 1;
}

static int by_date(const void *a, const void *b) {
  const REF *x = a, *y = b;
  const CTUI_WM_FEEDS_ITEM *p = &g_st.feeds[x->feed].items[x->item];
  const CTUI_WM_FEEDS_ITEM *q = &g_st.feeds[y->feed].items[y->item];
  if (p->date != q->date) {
    return p->date < q->date ? 1 : -1;
  }
  if (x->feed != y->feed) {
    return x->feed - y->feed;
  }
  return x->item - y->item;
}

/* row of feed url's item id, -1 */
static int row_of(const char *url, const char *id) {
  for (int r = 0; r < g_nrefs; r++) {
    CTUI_WM_FEEDS_FEED *f;
    CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(r, &f);
    if (it && !strcmp(f->url, url) && !strcmp(it->id, id)) {
      return r;
    }
  }
  return -1;
}

/* the cursor's item and the open one, by feed URL and id: found again
 * once the rows change (a merge re-sorts a feed, the subscriptions move
 * feeds) */
typedef struct {
  char sel_url[4096], sel_id[2048], view_url[4096], view_id[2048];
} KEEP;

static void keep(KEEP *k) {
  memset(k, 0, sizeof *k);
  CTUI_WM_FEEDS_FEED *f;
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(g_list.selected, &f);
  if (it) {
    snprintf(k->sel_url, sizeof k->sel_url, "%s", f->url);
    snprintf(k->sel_id, sizeof k->sel_id, "%s", it->id);
  }
  it = g_view ? ctui_wm_feeds_rd_item(g_view_row, &f) : NULL;
  if (it) {
    snprintf(k->view_url, sizeof k->view_url, "%s", f->url);
    snprintf(k->view_id, sizeof k->view_id, "%s", it->id);
  }
}

static void rebuild(const KEEP *kp) {
  int n = 0;
  for (int i = 0; i < g_st.n; i++) {
    n += g_st.feeds[i].nitems;
  }
  REF *refs = malloc(sizeof *refs * (size_t)(n ? n : 1));
  if (!refs) {
    return;
  }
  int k = 0;
  for (int i = 0; i < g_st.n; i++) {
    const CTUI_WM_FEEDS_FEED *fe = &g_st.feeds[i];
    for (int j = 0; j < fe->nitems; j++) {
      if (in_source(i, &fe->items[j]) && passes(fe, &fe->items[j])) {
        refs[k++] = (REF){i, j};
      }
    }
  }
  free(g_refs);
  g_refs = refs;
  g_nrefs = k;
  qsort(g_refs, (size_t)g_nrefs, sizeof *g_refs, by_date);
  g_list.count = g_nrefs;
  int r = kp->sel_url[0] ? row_of(kp->sel_url, kp->sel_id) : -1;
  ctui_table_select(&g_list, r >= 0 ? r : g_list.selected);
  if (g_view) {
    r = kp->view_url[0] ? row_of(kp->view_url, kp->view_id) : -1;
    if (r < 0) {
      ctui_wm_feeds_rd_close();
    } else {
      g_view_row = r;
    }
  }
}

void ctui_wm_feeds_rd_list_build(void) {
  KEEP k;
  keep(&k);
  rebuild(&k);
}

/* --- flags --- */

static void flag(int row, unsigned fl, int on) {
  CTUI_WM_FEEDS_FEED *f;
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(row, &f);
  if (!it || !(it->flags & fl) == !on) {
    return;
  }
  ctui_wm_feeds_flag(f, g_refs[row].item, fl, on);
  dirty_fit();
  if (g_refs[row].feed < g_ndirty) {
    g_dirty[g_refs[row].feed] = 1;
  }
}

void ctui_wm_feeds_rd_toggle(int row, unsigned fl) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(row, NULL);
  if (!it) {
    return;
  }
  int on = !(it->flags & fl);
  flag(row, fl, on);
  if (fl == CTUI_WM_FEEDS_STAR) {
    ctui_wm_feeds_rd_status(0, on ? "starred" : "unstarred");
    if (g_src_kind == SRC_STAR && !on && !g_view) {
      ctui_wm_feeds_rd_list_build();
    }
  }
}

void ctui_wm_feeds_rd_all_read(void) {
  int n = 0;
  for (int r = 0; r < g_nrefs; r++) {
    CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(r, NULL);
    if (it && !(it->flags & CTUI_WM_FEEDS_READ)) {
      flag(r, CTUI_WM_FEEDS_READ, 1);
      n++;
    }
  }
  save_dirty();
  ctui_wm_feeds_rd_status(0, "%d marked read", n);
}

/* --- an item --- */

static void body_show(void) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(g_view_row, NULL);
  const char *html = !it           ? NULL
                     : it->content ? it->content
                     : it->summary ? it->summary
                                   : NULL;
  ctui_wm_markup_view_set(&g_mv, html ? ctui_wm_markup_html(html, strlen(html))
                                      : NULL);
}

void ctui_wm_feeds_rd_open(int row) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(row, NULL);
  if (!it) {
    return;
  }
  g_view = 1;
  g_view_row = row;
  g_view_page = g_page_loading = 0;
  g_view_err[0] = '\0';
  ctui_table_select(&g_list, row);
  flag(row, CTUI_WM_FEEDS_READ, 1);
  body_show();
}

void ctui_wm_feeds_rd_close(void) {
  g_view = 0;
  g_view_page = g_page_loading = 0;
  g_view_err[0] = '\0';
  ctui_wm_markup_view_set(&g_mv, NULL);
  for (int i = 0; i < g_njobs; i++) {
    if (g_jobs[i].kind == JOB_PAGE) {
      ctui_wm_fetch_cancel(g_fx, g_jobs[i].id);
      g_jobs[i] = g_jobs[--g_njobs];
      i--;
    }
  }
  save_dirty();
}

static JOB *job_new(int kind, const char *url) {
  if (g_njobs == g_capjobs) {
    int cap = g_capjobs ? g_capjobs * 2 : 16;
    JOB *n = realloc(g_jobs, (size_t)cap * sizeof *n);
    if (!n) {
      return NULL;
    }
    g_jobs = n;
    g_capjobs = cap;
  }
  JOB *j = &g_jobs[g_njobs];
  memset(j, 0, sizeof *j);
  j->kind = kind;
  snprintf(j->url, sizeof j->url, "%s", url);
  j->id = ctui_wm_feeds_ask(g_fx, url, NULL);
  if (!j->id) {
    return NULL;
  }
  g_njobs++;
  return j;
}

void ctui_wm_feeds_rd_page(void) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(g_view_row, NULL);
  if (!it) {
    return;
  }
  if (g_view_page) {
    /* back to the feed's text */
    g_view_page = 0;
    g_view_err[0] = '\0';
    body_show();
    return;
  }
  if (!it->link || (strncmp(it->link, "https://", 8) != 0 &&
                    strncmp(it->link, "http://", 7) != 0)) {
    ctui_wm_feeds_rd_status(0, "this item links no web page");
    return;
  }
  if (!job_new(JOB_PAGE, it->link)) {
    ctui_wm_feeds_rd_status(1, "can't fetch: out of memory");
    return;
  }
  g_page_loading = 1;
  g_view_page = 1;
  g_view_err[0] = '\0';
}

static void page_came(const CTUI_WM_FETCHED *r) {
  g_page_loading = 0;
  if (!g_view || !g_view_page) {
    return;
  }
  if (r->status != 200) {
    if (r->status) {
      snprintf(g_view_err, sizeof g_view_err, "the page: HTTP %d", r->status);
    } else {
      snprintf(g_view_err, sizeof g_view_err, "the page: %s",
               r->err[0] ? r->err : "failed");
    }
    return;
  }
  char cs[64] = "";
  if (!ctui_wm_charset_of_type(r->type, cs, sizeof cs)) {
    ctui_wm_charset_sniff(r->body, r->len < 4096 ? r->len : 4096, cs,
                          sizeof cs);
  }
  CTUI_WM_BUF u = {0};
  ctui_wm_charset_utf8(cs, r->body, r->len, &u);
  ctui_wm_markup_view_set(&g_mv, ctui_wm_markup_html(u.s ? u.s : "", u.len));
  free(u.s);
  ctui_wm_feeds_rd_status(0, "the linked page (reader mode comes later) "
                             "\xc2\xb7 Enter again: the feed's text");
}

void ctui_wm_feeds_rd_link(const char *url) {
  if (!url) {
    return;
  }
  char abs[4096];
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(g_view_row, NULL);
  const char *base = g_view_page && it && it->link ? it->link
                     : it && it->link              ? it->link
                                                   : "";
  if (ctui_wm_url_join(base, url, abs, sizeof abs) != 0) {
    snprintf(abs, sizeof abs, "%s", url);
  }
  if (strncasecmp(abs, "https://", 8) != 0 &&
      strncasecmp(abs, "http://", 7) != 0) {
    ctui_wm_feeds_rd_status(0, "%s: only web links open from here", abs);
    return;
  }
  int failed = ctui_wm_appshell_open(&g_sh, abs) != 0;
  ctui_wm_feeds_rd_status(failed, "%s %s", failed ? "can't open" : "opened",
                          abs);
}

void ctui_wm_feeds_rd_browser(int row) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(row, NULL);
  if (!it || !it->link) {
    ctui_wm_feeds_rd_status(0, "this item links nothing");
    return;
  }
  flag(row, CTUI_WM_FEEDS_READ, 1);
  ctui_wm_feeds_rd_link(it->link);
}

void ctui_wm_feeds_rd_copy(int row) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(row, NULL);
  const char *s = g_view ? ctui_wm_markup_view_link(&g_mv) : NULL;
  if (!s) {
    s = it ? it->link : NULL;
  }
  if (!s) {
    ctui_wm_feeds_rd_status(0, "no link to copy");
    return;
  }
  size_t n = strlen(s);
  size_t bl = ctui_util_base64_len(n);
  char *b = malloc(bl + 1);
  if (!b) {
    return;
  }
  ctui_util_base64_encode((const unsigned char *)s, n, b, bl + 1);
  printf("\x1b]52;c;%s\x07", b);
  fflush(stdout);
  free(b);
  ctui_wm_feeds_rd_status(0, "copied %s", s);
}

/* --- fetching --- */

static void refresh_one(int i) {
  for (int k = 0; k < g_njobs; k++) {
    if (g_jobs[k].kind == JOB_REFRESH &&
        !strcmp(g_jobs[k].url, g_st.feeds[i].url)) {
      return; /* already on its way */
    }
  }
  if (job_new(JOB_REFRESH, g_st.feeds[i].url)) {
    g_round_feeds++;
  }
}

void ctui_wm_feeds_rd_refresh(int all) {
  if (!g_njobs) {
    g_round_new = g_round_failed = g_round_feeds = 0;
  }
  int f = ctui_wm_feeds_rd_side_feed();
  if (!all && g_focus == FOCUS_LIST) {
    CTUI_WM_FEEDS_FEED *fe;
    if (ctui_wm_feeds_rd_item(g_view ? g_view_row : g_list.selected, &fe)) {
      f = (int)(fe - g_st.feeds);
    }
  }
  for (int i = 0; i < g_st.n; i++) {
    int want = all;
    if (!all) {
      want = f >= 0 ? i == f
             : g_side_sel >= 0 && g_side_sel < g_nside &&
                     g_side[g_side_sel].kind == SRC_FOLDER
                 ? !strcmp(g_st.feeds[i].folder, g_side[g_side_sel].folder)
                 : 1;
    }
    if (want) {
      refresh_one(i);
    }
  }
  if (!g_st.n) {
    ctui_wm_feeds_rd_status(0, "no feeds yet: a adds one");
  }
}

void ctui_wm_feeds_rd_add(const char *typed) {
  char url[4096];
  if (ctui_wm_feeds_typed_url(typed, url, sizeof url) != 0) {
    return;
  }
  if (ctui_wm_feeds_find(&g_st, url) >= 0) {
    ctui_wm_feeds_rd_status(0, "already subscribed: %s", url);
    return;
  }
  JOB *j = job_new(JOB_ADD, url);
  if (!j) {
    ctui_wm_feeds_rd_status(1, "can't fetch: out of memory");
    return;
  }
  /* a folder picked in the sidebar is where it goes */
  if (g_side_sel >= 0 && g_side_sel < g_nside && g_side[g_side_sel].folder) {
    snprintf(j->folder, sizeof j->folder, "%s", g_side[g_side_sel].folder);
  }
  ctui_wm_feeds_rd_status(0, "looking at %s…", url);
}

static void add_came(JOB *j, const CTUI_WM_FETCHED *r) {
  if (r->status != 200) {
    if (r->status) {
      ctui_wm_feeds_rd_status(1, "%s: HTTP %d", j->url, r->status);
    } else {
      ctui_wm_feeds_rd_status(1, "%s: %s", j->url,
                              r->err[0] ? r->err : "failed");
    }
    return;
  }
  CTUI_WM_FEED *feed;
  char next[4096], why[256], err[512];
  int k = ctui_wm_feeds_add_step(j->url, r->body, r->len, r->type, &feed, next,
                                 sizeof next, why, sizeof why);
  if (k == 0) {
    ctui_wm_feeds_rd_status(1, "%s: %s", j->url, why);
    return;
  }
  if (k == 2) {
    if (j->hop >= 2 || ctui_wm_feeds_find(&g_st, next) >= 0) {
      ctui_wm_feeds_rd_status(1, "%s: %s", next,
                              j->hop >= 2 ? "pages pointing at pages"
                                          : "already subscribed");
      return;
    }
    int hop = j->hop;
    char folder[256];
    snprintf(folder, sizeof folder, "%s", j->folder);
    JOB *n = job_new(JOB_ADD, next); /* j may move */
    if (n) {
      n->hop = hop + 1;
      snprintf(n->folder, sizeof n->folder, "%s", folder);
      ctui_wm_feeds_rd_status(0, "found a feed: %s…", next);
    }
    return;
  }
  subs_changing();
  int i = ctui_wm_feeds_add(&g_st, j->url, j->folder[0] ? j->folder : NULL,
                            NULL, err, sizeof err);
  if (i < 0) {
    ctui_wm_feed_free(feed);
    ctui_wm_feeds_rd_status(1, "%s", err);
    subs_changed();
    return;
  }
  ctui_wm_feeds_merge(&g_st.feeds[i], feed, NULL, (long long)time(NULL));
  ctui_wm_feed_free(feed);
  ctui_wm_feeds_save_items(&g_st, &g_st.feeds[i]);
  subs_changed();
  /* the new feed shown */
  for (int s = 0; s < g_nside; s++) {
    if (g_side[s].kind == SRC_FEED && g_side[s].feed == i) {
      ctui_wm_feeds_rd_side_select(s);
      ctui_wm_feeds_rd_side_activate();
      break;
    }
  }
  ctui_wm_feeds_rd_status(
      0, "subscribed to %s: %d item%s", ctui_wm_feeds_label(&g_st.feeds[i]),
      g_st.feeds[i].nitems, g_st.feeds[i].nitems == 1 ? "" : "s");
}

static void refresh_came(JOB *j, const CTUI_WM_FETCHED *r) {
  int i = ctui_wm_feeds_find(&g_st, j->url);
  if (i < 0) {
    return; /* removed meanwhile */
  }
  KEEP k;
  keep(&k);
  /* flags changed here go in with the merge's save */
  int fresh =
      ctui_wm_feeds_took(&g_st, &g_st.feeds[i], r, (long long)time(NULL));
  if (i < g_ndirty) {
    g_dirty[i] = 0;
  }
  if (fresh < 0) {
    g_round_failed++;
  } else {
    g_round_new += fresh;
  }
  rebuild(&k);
}

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  CTUI_WM_FETCHED r;
  int any = 0;
  while (ctui_wm_fetch_take(g_fx, &r)) {
    any = 1;
    for (int k = 0; k < g_njobs; k++) {
      if (g_jobs[k].id != r.id) {
        continue;
      }
      JOB j = g_jobs[k];
      g_jobs[k] = g_jobs[--g_njobs];
      if (j.kind == JOB_REFRESH) {
        refresh_came(&j, &r);
      } else if (j.kind == JOB_ADD) {
        add_came(&j, &r);
      } else {
        page_came(&r);
      }
      break;
    }
    ctui_wm_fetched_free(&r);
  }
  int refreshing = 0;
  for (int k = 0; k < g_njobs; k++) {
    refreshing += g_jobs[k].kind == JOB_REFRESH;
  }
  if (!refreshing && g_round_feeds) {
    if (g_round_failed) {
      ctui_wm_feeds_rd_status(1,
                              "%d new \xc2\xb7 %d of %d feed%s failed "
                              "(marked ! on the left)",
                              g_round_new, g_round_failed, g_round_feeds,
                              g_round_feeds == 1 ? "" : "s");
    } else {
      ctui_wm_feeds_rd_status(0, "%d new from %d feed%s", g_round_new,
                              g_round_feeds, g_round_feeds == 1 ? "" : "s");
    }
    g_round_feeds = g_round_new = g_round_failed = 0;
  }
  g_busy = g_njobs;
  return any;
}

/* --- subscriptions --- */

/* before the subscriptions change: the flags saved (the dirty marks go
 * by index), the rows remembered */
static KEEP g_subs_keep;
static void subs_changing(void) {
  save_dirty();
  keep(&g_subs_keep);
}

static void subs_changed(void) {
  free(g_dirty);
  g_dirty = NULL;
  g_ndirty = 0;
  dirty_fit();
  ctui_wm_feeds_rd_side_build();
  rebuild(&g_subs_keep);
}

void ctui_wm_feeds_rd_rename(int feed, const char *name) {
  char err[512];
  subs_changing();
  if (ctui_wm_feeds_set(&g_st, feed, name, NULL, err, sizeof err) != 0) {
    ctui_wm_feeds_rd_status(1, "%s", err);
  }
  subs_changed();
}

void ctui_wm_feeds_rd_move(int feed, const char *folder) {
  char err[512];
  subs_changing();
  if (ctui_wm_feeds_set(&g_st, feed, NULL, folder, err, sizeof err) != 0) {
    ctui_wm_feeds_rd_status(1, "%s", err);
  }
  subs_changed();
}

void ctui_wm_feeds_rd_remove(int feed) {
  char err[512], name[512];
  snprintf(name, sizeof name, "%s", ctui_wm_feeds_label(&g_st.feeds[feed]));
  if (g_view) {
    ctui_wm_feeds_rd_close();
  }
  subs_changing();
  if (ctui_wm_feeds_remove(&g_st, feed, err, sizeof err) != 0) {
    ctui_wm_feeds_rd_status(1, "%s", err);
  } else {
    ctui_wm_feeds_rd_status(0, "unsubscribed from %s", name);
  }
  if (g_src_kind == SRC_FEED && ctui_wm_feeds_find(&g_st, g_src_key) < 0) {
    g_src_kind = SRC_ALL;
  }
  subs_changed();
}

/* --- another process's writes (the watcher's fetches, a shell's add) --- */

static CTUI_WM_FEEDS_NOTICE g_notice = {.fd = -1};

typedef struct {
  int subs, any;
  KEEP k;
} NOTICED;

static void noticed(const char *name, int in_items, void *ud) {
  NOTICED *n = ud;
  int i = ctui_wm_feeds_changed(&g_st, name, in_items);
  if (i == CTUI_WM_FEEDS_SUBS) {
    n->subs = 1;
  } else if (i >= 0) {
    if (!n->any) {
      keep(&n->k);
      n->any = 1;
    }
    ctui_wm_feeds_reload_items(&g_st, &g_st.feeds[i]);
  }
}

static int on_notice(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  static NOTICED n;
  memset(&n, 0, sizeof n);
  ctui_wm_feeds_notice_read(&g_notice, noticed, &n);
  if (n.subs) {
    char err[512];
    subs_changing();
    if (ctui_wm_feeds_reload_subs(&g_st, err, sizeof err) != 0) {
      ctui_wm_feeds_rd_status(1, "%s", err);
    }
    if (g_src_kind == SRC_FEED && ctui_wm_feeds_find(&g_st, g_src_key) < 0) {
      g_src_kind = SRC_ALL;
    }
    subs_changed();
  } else if (n.any) {
    rebuild(&n.k);
  }
  return n.subs || n.any;
}

/* --- setup --- */

static int g_sig_pipe[2] = {-1, -1};

static void on_signal(int sig) {
  (void)sig;
  int e = errno;
  (void)!write(g_sig_pipe[1], "q", 1);
  errno = e;
}

static int on_sig_pipe(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  char b[16];
  while (read(g_sig_pipe[0], b, sizeof b) > 0) {
  }
  ctui_app_quit();
  return 1;
}

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  if (!g_view) {
    save_dirty();
  }
  return 0;
}

/* the source to show first: folder's, else feed's (a URL), else All */
static void start_on(const char *folder, const char *feed) {
  for (int i = 0; (folder || feed) && i < g_nside; i++) {
    const SROW *r = &g_side[i];
    if ((folder && r->kind == SRC_FOLDER && !strcmp(r->folder, folder)) ||
        (!folder && feed && r->kind == SRC_FEED &&
         !strcmp(g_st.feeds[r->feed].url, feed))) {
      ctui_wm_feeds_rd_side_select(i);
      ctui_wm_feeds_rd_side_activate();
      return;
    }
  }
}

int ctui_wm_feeds_ui_reader(const char *folder, const char *feed) {
  char dir[4096], err[512], cache[4096];
  if (ctui_wm_feeds_dir(dir, sizeof dir) != 0) {
    fprintf(stderr, "ctui-feeds: no $HOME for the state\n");
    return 1;
  }
  if (ctui_wm_feeds_load(&g_st, dir, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
    return 1;
  }
  g_fx = ctui_wm_fetch_new(ctui_wm_feeds_net(), 4,
                           ctui_wm_cache_dir(cache, sizeof cache) == 0 ? cache
                                                                       : NULL);
  if (!g_fx) {
    fprintf(stderr, "ctui-feeds: can't start fetching\n");
    ctui_wm_feeds_free(&g_st);
    return 1;
  }
  dirty_fit();

  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-feeds: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  g_list.style = &g_sh.style;
  g_list.header = 1;
  g_list.sort_col = -1;
  g_mv.style = &g_sh.style;
  g_dlg.style = &g_sh.style;
  g_header_w =
      ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_feeds_rd_header_render,
                       ctui_wm_feeds_rd_header_layout);
  g_side_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_feeds_rd_side_render,
                              ctui_wm_feeds_rd_side_layout);
  g_main_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_feeds_rd_main_render,
                              ctui_wm_feeds_rd_main_layout);
  g_status_w =
      ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_feeds_rd_status_render,
                       ctui_wm_feeds_rd_status_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, ctui_wm_feeds_rd_dlg_render,
                             ctui_wm_feeds_rd_dlg_layout);
  CTUI_WIDGET *widgets[] = {&g_header_w, &g_side_w, &g_main_w, &g_status_w,
                            &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 5, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-feeds: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_header_w);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w,
                      ctui_wm_feeds_rd_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w,
                      ctui_wm_feeds_rd_on_mouse);
  ctui_io_watch(ctui_wm_fetch_fd(g_fx), CTUI_IO_READ, &g_status_w, on_fetch);
  ctui_timer_register(1000, &g_status_w, on_tick);
  if (pipe2(g_sig_pipe, O_CLOEXEC | O_NONBLOCK) == 0) {
    ctui_io_watch(g_sig_pipe[0], CTUI_IO_READ, &g_status_w, on_sig_pipe);
    struct sigaction sa = {.sa_handler = on_signal};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
  }

  if (ctui_wm_feeds_notice_open(&g_notice, dir) == 0) {
    ctui_io_watch(g_notice.fd, CTUI_IO_READ, &g_status_w, on_notice);
  }

  ctui_wm_feeds_rd_side_build();
  ctui_wm_feeds_rd_list_build();
  start_on(folder, feed);
  ctui_wm_feeds_rd_title();
  /* what's due (the watcher, when it runs, keeps them so), now */
  long long now = (long long)time(NULL);
  for (int i = 0; i < g_st.n; i++) {
    if (ctui_wm_feeds_due_in(&g_st.feeds[i], now) <= 0) {
      refresh_one(i);
    }
  }
  g_busy = g_njobs;
  if (!g_st.n) {
    ctui_wm_feeds_rd_status(0, "no feeds yet: a adds one (a feed's URL, a "
                               "site's, @user@host)");
  }

  ctui_app_run(&g_app, screen, 0);

  save_dirty();
  ctui_wm_feeds_notice_close(&g_notice);
  ctui_wm_fetch_free(g_fx);
  ctui_wm_markup_view_free(&g_mv);
  free(g_refs);
  free(g_side);
  free(g_jobs);
  free(g_dirty);
  for (int i = 0; i < g_nclosed; i++) {
    free(g_closed[i]);
  }
  free(g_closed);
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  ctui_wm_feeds_free(&g_st);
  return 0;
}
