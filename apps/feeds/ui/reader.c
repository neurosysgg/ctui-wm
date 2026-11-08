/* ctui-feeds' reader (feeds_internal.h): the state and its sources, the
 * fetches (refreshing, adding, an item's page) and what they bring, the
 * list, an open item */
/* strcasestr(), pipe2() */
#define _GNU_SOURCE

#include "ui/feeds_internal.h"

#include "lists.h"
#include "notice.h"
#include "refresh.h"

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

/* a fetch on its way */
enum { JOB_REFRESH, JOB_ADD, JOB_SVC };
typedef struct RD_JOB {
  unsigned id;
  int kind, hop;
  char url[4096];
  char folder[256], name[256]; /* JOB_ADD's */
  CTUI_WM_FEEDS_SVC_JOB *svc;  /* JOB_SVC's (rd_svc.c's) */
  int purpose;                 /* JOB_SVC's: SVC_* */
} JOB;
static void subs_changing(FEEDS_UI *ui);
static void subs_changed(FEEDS_UI *ui);

void ctui_wm_feeds_rd_status(FEEDS_UI *ui, int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->status, sizeof ui->status, fmt, ap);
  va_end(ap);
  ui->status_error = error;
}

const char *ctui_wm_feeds_rd_span(long long s, char *out, size_t cap) {
  if (s < 90) {
    snprintf(out, cap, "%lld s", s);
  } else if (s < 5400) {
    snprintf(out, cap, "%lld min", s / 60);
  } else if (s < 48 * 3600) {
    snprintf(out, cap, "%lld h", s / 3600);
  } else {
    snprintf(out, cap, "%lld days", s / 86400);
  }
  return out;
}

void ctui_wm_feeds_rd_title(FEEDS_UI *ui) {
  char t[400];
  snprintf(t, sizeof t, "Feeds \xc2\xb7 %s", ctui_wm_feeds_rd_label(ui));
  ctui_wm_appshell_title(t);
}

CTUI_WM_FEEDS_ITEM *ctui_wm_feeds_rd_item(FEEDS_UI *ui, int row,
                                          CTUI_WM_FEEDS_FEED **f) {
  if (row < 0 || row >= ui->nrefs) {
    return NULL;
  }
  REF r = ui->refs[row];
  if (r.feed < 0 || r.feed >= ui->st.n || r.item < 0 ||
      r.item >= ui->st.feeds[r.feed].nitems) {
    return NULL;
  }
  if (f) {
    *f = &ui->st.feeds[r.feed];
  }
  return &ui->st.feeds[r.feed].items[r.item];
}

/* the dirty flags follow the feeds' count */
static void dirty_fit(FEEDS_UI *ui) {
  if (ui->ndirty >= ui->st.n) {
    return;
  }
  unsigned char *d = realloc(ui->dirty, (size_t)ui->st.n);
  if (!d) {
    return;
  }
  memset(d + ui->ndirty, 0, (size_t)(ui->st.n - ui->ndirty));
  ui->dirty = d;
  ui->ndirty = ui->st.n;
}

static void save_dirty(FEEDS_UI *ui) {
  for (int i = 0; i < ui->ndirty && i < ui->st.n; i++) {
    if (ui->dirty[i]) {
      ctui_wm_feeds_save_items(&ui->st, &ui->st.feeds[i]);
      ui->dirty[i] = 0;
    }
  }
}

/* --- the list --- */

static int in_source(FEEDS_UI *ui, int i, const CTUI_WM_FEEDS_ITEM *it) {
  const CTUI_WM_FEEDS_FEED *f = &ui->st.feeds[i];
  switch (ui->src_kind) {
  case SRC_SERVICES:
  case SRC_LIST:
    return 0; /* their pages are rd_svc.c's */
  case SRC_STAR:
    return (it->flags & CTUI_WM_FEEDS_STAR) != 0;
  case SRC_FOLDER:
    return !strcmp(f->folder, ui->src_key);
  case SRC_FEED:
    return !strcmp(f->url, ui->src_key);
  default:
    return 1;
  }
}

/* every word of filter in the item's title or its feed's name */
static int passes(FEEDS_UI *ui, const CTUI_WM_FEEDS_FEED *f,
                  const CTUI_WM_FEEDS_ITEM *it) {
  if (!ui->filter[0]) {
    return 1;
  }
  char words[sizeof ui->filter];
  snprintf(words, sizeof words, "%s", ui->filter);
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
  if (x->date != y->date) {
    return x->date < y->date ? 1 : -1;
  }
  if (x->feed != y->feed) {
    return x->feed - y->feed;
  }
  return x->item - y->item;
}

/* row of feed url's item id, -1 */
static int row_of(FEEDS_UI *ui, const char *url, const char *id) {
  for (int r = 0; r < ui->nrefs; r++) {
    CTUI_WM_FEEDS_FEED *f;
    CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, r, &f);
    if (it && !strcmp(f->url, url) && !strcmp(it->id, id)) {
      return r;
    }
  }
  return -1;
}

/* the cursor's item and the open one, by feed URL and id: found again
 * once the rows change (a merge re-sorts a feed, the subscriptions move
 * feeds) */
static void keep(FEEDS_UI *ui, KEEP *k) {
  memset(k, 0, sizeof *k);
  CTUI_WM_FEEDS_FEED *f;
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, ui->list.selected, &f);
  if (it) {
    snprintf(k->sel_url, sizeof k->sel_url, "%s", f->url);
    snprintf(k->sel_id, sizeof k->sel_id, "%s", it->id);
  }
  it = ui->view ? ctui_wm_feeds_rd_item(ui, ui->view_row, &f) : NULL;
  if (it) {
    snprintf(k->view_url, sizeof k->view_url, "%s", f->url);
    snprintf(k->view_id, sizeof k->view_id, "%s", it->id);
  }
}

static void rebuild(FEEDS_UI *ui, const KEEP *kp) {
  int n = 0;
  for (int i = 0; i < ui->st.n; i++) {
    n += ui->st.feeds[i].nitems;
  }
  REF *refs = malloc(sizeof *refs * (size_t)(n ? n : 1));
  if (!refs) {
    return;
  }
  int k = 0;
  for (int i = 0; i < ui->st.n; i++) {
    const CTUI_WM_FEEDS_FEED *fe = &ui->st.feeds[i];
    for (int j = 0; j < fe->nitems; j++) {
      if (in_source(ui, i, &fe->items[j]) && passes(ui, fe, &fe->items[j])) {
        refs[k++] = (REF){i, j, fe->items[j].date};
      }
    }
  }
  free(ui->refs);
  ui->refs = refs;
  ui->nrefs = k;
  qsort(ui->refs, (size_t)ui->nrefs, sizeof *ui->refs, by_date);
  ui->list.count = ui->nrefs;
  int r = kp->sel_url[0] ? row_of(ui, kp->sel_url, kp->sel_id) : -1;
  ctui_table_select(&ui->list, r >= 0 ? r : ui->list.selected);
  if (ui->view) {
    r = kp->view_url[0] ? row_of(ui, kp->view_url, kp->view_id) : -1;
    if (r < 0) {
      ctui_wm_feeds_rd_close(ui);
    } else {
      ui->view_row = r;
    }
  }
}

void ctui_wm_feeds_rd_list_build(FEEDS_UI *ui) {
  KEEP k;
  keep(ui, &k);
  rebuild(ui, &k);
}

/* --- flags --- */

static void flag(FEEDS_UI *ui, int row, unsigned fl, int on) {
  CTUI_WM_FEEDS_FEED *f;
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, row, &f);
  if (!it || !(it->flags & fl) == !on) {
    return;
  }
  ctui_wm_feeds_flag(f, ui->refs[row].item, fl, on);
  dirty_fit(ui);
  if (ui->refs[row].feed < ui->ndirty) {
    ui->dirty[ui->refs[row].feed] = 1;
  }
}

void ctui_wm_feeds_rd_toggle(FEEDS_UI *ui, int row, unsigned fl) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, row, NULL);
  if (!it) {
    return;
  }
  int on = !(it->flags & fl);
  flag(ui, row, fl, on);
  if (fl == CTUI_WM_FEEDS_STAR) {
    ctui_wm_feeds_rd_status(ui, 0, on ? "starred" : "unstarred");
    if (ui->src_kind == SRC_STAR && !on && !ui->view) {
      ctui_wm_feeds_rd_list_build(ui);
    }
  }
}

void ctui_wm_feeds_rd_all_read(FEEDS_UI *ui) {
  int n = 0;
  for (int r = 0; r < ui->nrefs; r++) {
    CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, r, NULL);
    if (it && !(it->flags & CTUI_WM_FEEDS_READ)) {
      flag(ui, r, CTUI_WM_FEEDS_READ, 1);
      n++;
    }
  }
  save_dirty(ui);
  ctui_wm_feeds_rd_status(ui, 0, "%d marked read", n);
}

/* --- an item --- */

static int is_web(const char *u) {
  return u && (!strncasecmp(u, "https://", 8) || !strncasecmp(u, "http://", 7));
}

/* the item's text as a page at its link (else the feed's site, its own
 * URL): its pictures and links resolved against it, as on the site */
static void body_show(FEEDS_UI *ui) {
  CTUI_WM_FEEDS_FEED *f = NULL;
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, ui->view_row, &f);
  const char *html = !it           ? NULL
                     : it->content ? it->content
                     : it->summary ? it->summary
                                   : NULL;
  ctui_wm_page_clear(&ui->item);
  const char *at = it && is_web(it->link) ? it->link
                   : f && is_web(f->site) ? f->site
                   : f && is_web(f->url)  ? f->url
                                          : "https://localhost/";
  if (html && ctui_wm_page_show_html(&ui->item, at, html) != 0) {
    ctui_wm_feeds_rd_status(ui, 1, "out of memory");
  }
}

void ctui_wm_feeds_rd_item_draw(FEEDS_UI *ui, CTUI_WIDGET *body,
                                CTUI_COMPOSITOR *comp) {
  ctui_wm_webview_draw_page(&ui->wv, &ui->item, body, comp, &ui->item_under);
}

void ctui_wm_feeds_rd_hide(FEEDS_UI *ui, int page, int item) {
  if (page) {
    ctui_wm_webview_hide(&ui->wv);
  }
  if (item) {
    ctui_drawn_under_clear(&ui->item_under);
  }
}

/* the page view emptied (its history too): each item starts anew */
static void page_reset(FEEDS_UI *ui) {
  ctui_wm_page_clear(&ui->wv.page);
  ui->view_page = 0;
}

void ctui_wm_feeds_rd_open(FEEDS_UI *ui, int row) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, row, NULL);
  if (!it) {
    return;
  }
  ui->view = 1;
  ui->view_row = row;
  page_reset(ui);
  ctui_table_select(&ui->list, row);
  flag(ui, row, CTUI_WM_FEEDS_READ, 1);
  body_show(ui);
}

void ctui_wm_feeds_rd_close(FEEDS_UI *ui) {
  ui->view = 0;
  page_reset(ui);
  ctui_wm_page_clear(&ui->item);
  save_dirty(ui);
}

static JOB *job_slot(FEEDS_UI *ui) {
  if (ui->njobs == ui->capjobs) {
    int cap = ui->capjobs ? ui->capjobs * 2 : 16;
    JOB *n = realloc(ui->jobs, (size_t)cap * sizeof *n);
    if (!n) {
      return NULL;
    }
    ui->jobs = n;
    ui->capjobs = cap;
  }
  JOB *j = &ui->jobs[ui->njobs];
  memset(j, 0, sizeof *j);
  return j;
}

int ctui_wm_feeds_rd_svc_ask(FEEDS_UI *ui, CTUI_WM_FEEDS_SVC_JOB *sj,
                             int purpose) {
  JOB *j = job_slot(ui);
  if (!j) {
    return -1;
  }
  j->kind = JOB_SVC;
  j->svc = sj;
  j->purpose = purpose;
  snprintf(j->url, sizeof j->url, "%s", sj->url);
  j->id = ctui_wm_feeds_svc_ask(ui->fx, sj, NULL);
  if (!j->id) {
    return -1;
  }
  ui->njobs++;
  ui->busy = ui->njobs;
  return 0;
}

static JOB *job_new(FEEDS_UI *ui, int kind, const char *url) {
  JOB *j = job_slot(ui);
  if (!j) {
    return NULL;
  }
  j->kind = kind;
  snprintf(j->url, sizeof j->url, "%s", url);
  j->id = ctui_wm_feeds_ask(ui->fx, url, NULL);
  if (!j->id) {
    return NULL;
  }
  ui->njobs++;
  return j;
}

void ctui_wm_feeds_rd_page(FEEDS_UI *ui) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, ui->view_row, NULL);
  if (!it) {
    return;
  }
  if (ui->view_page) {
    /* back to the feed's text (the page kept: Enter shows it again) */
    ui->view_page = 0;
    return;
  }
  if (ui->wv.page.cur.url || ui->wv.page.job) {
    ui->view_page = 1;
    return;
  }
  if (!it->link || (strncmp(it->link, "https://", 8) != 0 &&
                    strncmp(it->link, "http://", 7) != 0)) {
    ctui_wm_feeds_rd_status(ui, 0, "this item links no web page");
    return;
  }
  if (ctui_wm_page_open(&ui->wv.page, it->link) != 0) {
    ctui_wm_feeds_rd_status(ui, 1, "can't fetch: out of memory");
    return;
  }
  ui->view_page = 1;
}

/* a fetch result the page view took: what came, said */
static void page_came(FEEDS_UI *ui) {
  if (!ui->view || !ui->view_page) {
    return;
  }
  if (ui->wv.page.err[0]) {
    ctui_wm_feeds_rd_status(ui, 1, "%s", ui->wv.page.err);
  } else if (!ui->wv.page.job) {
    ctui_wm_feeds_rd_status(ui, 0, "%s", ui->wv.page.title);
  }
}

void ctui_wm_feeds_rd_link(FEEDS_UI *ui, const char *url) {
  if (!url) {
    return;
  }
  char abs[4096];
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, ui->view_row, NULL);
  const char *base = it && it->link ? it->link : "";
  if (ctui_wm_url_join(base, url, abs, sizeof abs) != 0) {
    snprintf(abs, sizeof abs, "%s", url);
  }
  if (strncasecmp(abs, "https://", 8) != 0 &&
      strncasecmp(abs, "http://", 7) != 0) {
    ctui_wm_feeds_rd_status(ui, 0, "%s: only web links open from here", abs);
    return;
  }
  ctui_wm_feeds_rd_outside(ui, abs);
}

void ctui_wm_feeds_rd_outside(FEEDS_UI *ui, const char *url) {
  int failed = ctui_wm_appshell_open(ui->sh, url) != 0;
  ctui_wm_feeds_rd_status(ui, failed, "%s %s", failed ? "can't open" : "opened",
                          url);
}

void ctui_wm_feeds_rd_follow(FEEDS_UI *ui, const char *url) {
  if (!url) {
    return;
  }
  char abs[4096];
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, ui->view_row, NULL);
  if (ctui_wm_url_join(it && it->link ? it->link : "", url, abs, sizeof abs) !=
      0) {
    snprintf(abs, sizeof abs, "%s", url);
  }
  if (ctui_wm_page_open(&ui->wv.page, abs) == 0) {
    ui->view_page = 1;
  } else {
    ctui_wm_feeds_rd_link(ui, url);
  }
}

void ctui_wm_feeds_rd_browser(FEEDS_UI *ui, int row) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, row, NULL);
  if (!it || !it->link) {
    ctui_wm_feeds_rd_status(ui, 0, "this item links nothing");
    return;
  }
  flag(ui, row, CTUI_WM_FEEDS_READ, 1);
  ctui_wm_feeds_rd_link(ui, it->link);
}

void ctui_wm_feeds_rd_copy(FEEDS_UI *ui, int row) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, row, NULL);
  char page[4096];
  const char *s =
      ui->view && ui->view_page
          ? (ctui_wm_page_link(&ui->wv.page, page, sizeof page) == 0 ? page
                                                                     : NULL)
      : ui->view ? ctui_wm_markup_view_link(&ui->item.view)
                 : NULL;
  if (!s) {
    s = it ? it->link : NULL;
  }
  if (!s) {
    ctui_wm_feeds_rd_status(ui, 0, "no link to copy");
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
  ctui_wm_feeds_rd_status(ui, 0, "copied %s", s);
}

/* --- fetching --- */

CTUI_WM_FETCH *ctui_wm_feeds_rd_fetcher(FEEDS_UI *ui) { return ui->fx; }

static void refresh_one(FEEDS_UI *ui, int i) {
  for (int k = 0; k < ui->njobs; k++) {
    if (ui->jobs[k].kind == JOB_REFRESH &&
        !strcmp(ui->jobs[k].url, ui->st.feeds[i].url)) {
      return; /* already on its way */
    }
  }
  if (job_new(ui, JOB_REFRESH, ui->st.feeds[i].url)) {
    ui->round.feeds++;
  }
}

void ctui_wm_feeds_rd_refresh(FEEDS_UI *ui, int all) {
  if (!ui->njobs) {
    ui->round.fresh = ui->round.failed = ui->round.feeds = 0;
  }
  int f = ctui_wm_feeds_rd_side_feed(ui);
  if (!all && ui->focus == FOCUS_LIST) {
    CTUI_WM_FEEDS_FEED *fe;
    if (ctui_wm_feeds_rd_item(ui, ui->view ? ui->view_row : ui->list.selected,
                              &fe)) {
      f = (int)(fe - ui->st.feeds);
    }
  }
  for (int i = 0; i < ui->st.n; i++) {
    int want = all;
    if (!all) {
      want = f >= 0 ? i == f
             : ui->side.sel >= 0 && ui->side.sel < ui->side.n &&
                     ui->side.rows[ui->side.sel].kind == SRC_FOLDER
                 ? !strcmp(ui->st.feeds[i].folder,
                           ui->side.rows[ui->side.sel].folder)
                 : 1;
    }
    if (want) {
      refresh_one(ui, i);
    }
  }
  if (!ui->st.n) {
    ctui_wm_feeds_rd_status(ui, 0, "no feeds yet: a adds one");
  }
}

void ctui_wm_feeds_rd_add(FEEDS_UI *ui, const char *typed) {
  char url[4096];
  if (ctui_wm_feeds_rd_svc_add(ui, typed)) {
    return;
  }
  if (ctui_wm_feeds_typed_url(typed, url, sizeof url) != 0) {
    return;
  }
  ctui_wm_feeds_rd_add_url(ui, url, NULL, NULL);
}

void ctui_wm_feeds_rd_add_url(FEEDS_UI *ui, const char *url, const char *name,
                              const char *folder) {
  if (ctui_wm_feeds_find(&ui->st, url) >= 0) {
    ctui_wm_feeds_rd_status(ui, 0, "already subscribed: %s", url);
    return;
  }
  JOB *j = job_new(ui, JOB_ADD, url);
  if (!j) {
    ctui_wm_feeds_rd_status(ui, 1, "can't fetch: out of memory");
    return;
  }
  /* folder, else a folder picked in the sidebar is where it goes */
  if (folder) {
    snprintf(j->folder, sizeof j->folder, "%s", folder);
  } else if (ui->side.sel >= 0 && ui->side.sel < ui->side.n &&
             ui->side.rows[ui->side.sel].folder) {
    snprintf(j->folder, sizeof j->folder, "%s",
             ui->side.rows[ui->side.sel].folder);
  }
  snprintf(j->name, sizeof j->name, "%s", name ? name : "");
  ctui_wm_feeds_rd_status(ui, 0, "looking at %s…", url);
}

static void add_came(FEEDS_UI *ui, JOB *j, const CTUI_WM_FETCHED *r) {
  if (r->status != 200) {
    if (r->status) {
      ctui_wm_feeds_rd_status(ui, 1, "%s: HTTP %d", j->url, r->status);
    } else {
      ctui_wm_feeds_rd_status(ui, 1, "%s: %s", j->url,
                              r->err[0] ? r->err : "failed");
    }
    return;
  }
  CTUI_WM_FEED *feed;
  char next[4096], why[256], err[512];
  int k = ctui_wm_feeds_add_step(j->url, r->body, r->len, r->type, &feed, next,
                                 sizeof next, why, sizeof why);
  if (k == 0) {
    ctui_wm_feeds_rd_status(ui, 1, "%s: %s", j->url, why);
    return;
  }
  if (k == 2) {
    if (j->hop >= 2 || ctui_wm_feeds_find(&ui->st, next) >= 0) {
      ctui_wm_feeds_rd_status(ui, 1, "%s: %s", next,
                              j->hop >= 2 ? "pages pointing at pages"
                                          : "already subscribed");
      return;
    }
    int hop = j->hop;
    char folder[256], name[256];
    snprintf(folder, sizeof folder, "%s", j->folder);
    snprintf(name, sizeof name, "%s", j->name);
    JOB *n = job_new(ui, JOB_ADD, next); /* j may move */
    if (n) {
      n->hop = hop + 1;
      snprintf(n->folder, sizeof n->folder, "%s", folder);
      snprintf(n->name, sizeof n->name, "%s", name);
      ctui_wm_feeds_rd_status(ui, 0, "found a feed: %s…", next);
    }
    return;
  }
  subs_changing(ui);
  int i = ctui_wm_feeds_add(&ui->st, j->url, j->folder[0] ? j->folder : NULL,
                            j->name[0] ? j->name : NULL, err, sizeof err);
  if (i < 0) {
    ctui_wm_feed_free(feed);
    ctui_wm_feeds_rd_status(ui, 1, "%s", err);
    subs_changed(ui);
    return;
  }
  ctui_wm_feeds_merge(&ui->st.feeds[i], feed, NULL, (long long)time(NULL));
  ctui_wm_feed_free(feed);
  ctui_wm_feeds_save_items(&ui->st, &ui->st.feeds[i]);
  subs_changed(ui);
  /* the new feed shown */
  for (int s = 0; s < ui->side.n; s++) {
    if (ui->side.rows[s].kind == SRC_FEED && ui->side.rows[s].feed == i) {
      ctui_wm_feeds_rd_side_select(ui, s);
      ctui_wm_feeds_rd_side_activate(ui);
      break;
    }
  }
  ctui_wm_feeds_rd_status(ui, 0, "subscribed to %s: %d item%s",
                          ctui_wm_feeds_label(&ui->st.feeds[i]),
                          ui->st.feeds[i].nitems,
                          ui->st.feeds[i].nitems == 1 ? "" : "s");
}

static void refresh_came(FEEDS_UI *ui, JOB *j, const CTUI_WM_FETCHED *r) {
  int i = ctui_wm_feeds_find(&ui->st, j->url);
  if (i < 0) {
    return; /* removed meanwhile */
  }
  KEEP k;
  keep(ui, &k);
  /* flags changed here go in with the merge's save */
  int fresh =
      ctui_wm_feeds_took(&ui->st, &ui->st.feeds[i], r, (long long)time(NULL));
  if (i < ui->ndirty) {
    ui->dirty[i] = 0;
  }
  if (fresh < 0) {
    ui->round.failed++;
  } else {
    ui->round.fresh += fresh;
  }
  rebuild(ui, &k);
}

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  FEEDS_UI *ui = self->widget_data;
  (void)ev;
  CTUI_WM_FETCHED r;
  int any = 0;
  while (ctui_wm_fetch_take(ui->fx, &r)) {
    any = 1;
    if (ctui_wm_webview_take(&ui->wv, &r)) {
      page_came(ui);
      continue;
    }
    if (ctui_wm_page_take(&ui->item, &r)) {
      continue;
    }
    ctui_wm_feeds_rd_media_took(ui, &r);
    for (int k = 0; k < ui->njobs; k++) {
      if (ui->jobs[k].id != r.id) {
        continue;
      }
      JOB j = ui->jobs[k];
      ui->jobs[k] = ui->jobs[--ui->njobs];
      if (j.kind == JOB_REFRESH) {
        refresh_came(ui, &j, &r);
      } else if (j.kind == JOB_SVC) {
        ctui_wm_feeds_rd_svc_took(ui, j.svc, j.purpose, &r);
      } else {
        add_came(ui, &j, &r);
      }
      break;
    }
    ctui_wm_fetched_free(&r);
  }
  int refreshing = 0;
  for (int k = 0; k < ui->njobs; k++) {
    refreshing += ui->jobs[k].kind == JOB_REFRESH;
  }
  if (!refreshing && ui->round.feeds) {
    if (ui->round.failed) {
      ctui_wm_feeds_rd_status(ui, 1,
                              "%d new \xc2\xb7 %d of %d feed%s failed "
                              "(marked ! on the left)",
                              ui->round.fresh, ui->round.failed,
                              ui->round.feeds, ui->round.feeds == 1 ? "" : "s");
    } else {
      ctui_wm_feeds_rd_status(ui, 0, "%d new from %d feed%s", ui->round.fresh,
                              ui->round.feeds, ui->round.feeds == 1 ? "" : "s");
    }
    ui->round.feeds = ui->round.fresh = ui->round.failed = 0;
  }
  ui->busy = ui->njobs;
  return any;
}

/* --- subscriptions --- */

/* before the subscriptions change: the flags saved (the dirty marks go
 * by index), the rows remembered */
static void subs_changing(FEEDS_UI *ui) {
  save_dirty(ui);
  keep(ui, &ui->subs_keep);
}

static void subs_changed(FEEDS_UI *ui) {
  free(ui->dirty);
  ui->dirty = NULL;
  ui->ndirty = 0;
  dirty_fit(ui);
  ctui_wm_feeds_rd_side_build(ui);
  rebuild(ui, &ui->subs_keep);
}

void ctui_wm_feeds_rd_subs_changing(FEEDS_UI *ui) { subs_changing(ui); }
void ctui_wm_feeds_rd_subs_changed(FEEDS_UI *ui) { subs_changed(ui); }

void ctui_wm_feeds_rd_refresh_due(FEEDS_UI *ui) {
  if (!ui->njobs) {
    ui->round.fresh = ui->round.failed = ui->round.feeds = 0;
  }
  long long now = (long long)time(NULL);
  for (int i = 0; i < ui->st.n; i++) {
    if (ctui_wm_feeds_due_in(&ui->st.feeds[i], now) <= 0) {
      refresh_one(ui, i);
    }
  }
  ui->busy = ui->njobs;
}

void ctui_wm_feeds_rd_rename(FEEDS_UI *ui, int feed, const char *name) {
  char err[512];
  subs_changing(ui);
  if (ctui_wm_feeds_set(&ui->st, feed, name, NULL, err, sizeof err) != 0) {
    ctui_wm_feeds_rd_status(ui, 1, "%s", err);
  }
  subs_changed(ui);
}

void ctui_wm_feeds_rd_move(FEEDS_UI *ui, int feed, const char *folder) {
  char err[512];
  subs_changing(ui);
  if (ctui_wm_feeds_set(&ui->st, feed, NULL, folder, err, sizeof err) != 0) {
    ctui_wm_feeds_rd_status(ui, 1, "%s", err);
  }
  subs_changed(ui);
}

void ctui_wm_feeds_rd_remove(FEEDS_UI *ui, int feed) {
  char err[512], name[512];
  snprintf(name, sizeof name, "%s", ctui_wm_feeds_label(&ui->st.feeds[feed]));
  if (ui->view) {
    ctui_wm_feeds_rd_close(ui);
  }
  subs_changing(ui);
  if (ctui_wm_feeds_remove(&ui->st, feed, err, sizeof err) != 0) {
    ctui_wm_feeds_rd_status(ui, 1, "%s", err);
  } else {
    ctui_wm_feeds_rd_status(ui, 0, "unsubscribed from %s", name);
  }
  if (ui->src_kind == SRC_FEED &&
      ctui_wm_feeds_find(&ui->st, ui->src_key) < 0) {
    ui->src_kind = SRC_ALL;
  }
  subs_changed(ui);
}

/* --- another process's writes (the watcher's fetches, a shell's add) --- */

typedef struct {
  FEEDS_UI *ui;
  int subs, any, lists;
  KEEP k;
} NOTICED;

static void noticed(const char *name, int in_items, void *ud) {
  FEEDS_UI *ui = ((NOTICED *)ud)->ui;
  NOTICED *n = ud;
  int i = ctui_wm_feeds_changed(&ui->st, name, in_items);
  if (i == CTUI_WM_FEEDS_SUBS) {
    n->subs = 1;
  } else if (i == CTUI_WM_FEEDS_LISTS) {
    n->lists = 1;
  } else if (i >= 0) {
    if (!n->any) {
      keep(ui, &n->k);
      n->any = 1;
    }
    ctui_wm_feeds_reload_items(&ui->st, &ui->st.feeds[i]);
  }
}

static int on_notice(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  FEEDS_UI *ui = self->widget_data;
  (void)ev;
  NOTICED n = {.ui = ui};
  ctui_wm_feeds_notice_read(&ui->notice, noticed, &n);
  if (n.lists) {
    char err[512];
    if (ctui_wm_feeds_lists_reload(&ui->st, err, sizeof err) != 0) {
      ctui_wm_feeds_rd_status(ui, 1, "%s", err);
    }
    if (ui->src_kind == SRC_LIST &&
        ctui_wm_feeds_rd_list_by_key(ui, ui->src_key) < 0) {
      ui->src_kind = SRC_SERVICES;
    }
    if (!n.subs) {
      ctui_wm_feeds_rd_side_build(ui);
    }
  }
  if (n.subs) {
    char err[512];
    subs_changing(ui);
    if (ctui_wm_feeds_reload_subs(&ui->st, err, sizeof err) != 0) {
      ctui_wm_feeds_rd_status(ui, 1, "%s", err);
    }
    if (ui->src_kind == SRC_FEED &&
        ctui_wm_feeds_find(&ui->st, ui->src_key) < 0) {
      ui->src_kind = SRC_ALL;
    }
    subs_changed(ui);
  } else if (n.any) {
    rebuild(ui, &n.k);
  }
  return n.subs || n.any || n.lists;
}

/* --- setup --- */

/* the one global left: a signal handler gets no userdata */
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
  FEEDS_UI *ui = self->widget_data;
  (void)ev;
  if (!ui->view) {
    save_dirty(ui);
  }
  return ctui_wm_feeds_rd_media_busy(ui) > 0; /* the progress */
}

/* the source to show first: folder's, else feed's (a URL), else All */
static void start_on(FEEDS_UI *ui, const char *folder, const char *feed) {
  for (int i = 0; (folder || feed) && i < ui->side.n; i++) {
    const SROW *r = &ui->side.rows[i];
    if ((folder && r->kind == SRC_FOLDER && !strcmp(r->folder, folder)) ||
        (!folder && feed && r->kind == SRC_FEED &&
         !strcmp(ui->st.feeds[r->feed].url, feed))) {
      ctui_wm_feeds_rd_side_select(ui, i);
      ctui_wm_feeds_rd_side_activate(ui);
      return;
    }
  }
}

/* the state's starting values: what isn't zero, and what points into it */
static void ui_init(FEEDS_UI *ui, CTUI_WM_APPSHELL *sh) {
  ui->sh = sh;
  ui->notice.fd = -1;
  ui->focus = FOCUS_LIST;
  ui->src_kind = SRC_ALL;
  ui->list.ctx = ui;
  ui->list.style = &sh->style;
  ui->list.header = 1;
  ui->list.sort_col = -1;
  ui->dlg.box = (CTUI_DIALOG){.progress = -1, .style = &sh->style};
  ui->dlg.feed = -1;
  ui->dlg.entry =
      (CTUI_ENTRY){.buf = ui->dlg.entry_text, .cap = sizeof ui->dlg.entry_text};
  ui->svc.tab.ctx = ui;
  ui->svc.page = -1;
  ui->svc.dlg_list = -1;
  ui->svc.offer = -1;
}

/* a page being fetched: ui/busy (the screen's tests wait it out) */
static int reader_busy(void *user) {
  FEEDS_UI *ui = user;
  long long got, total;
  return ui->view_page && ctui_wm_webview_loading(&ui->wv, &got, &total) > 0;
}

int ctui_wm_feeds_ui_reader(CTUI_WM_APPSHELL *sh, const char *folder,
                            const char *feed) {
  static FEEDS_UI state;
  FEEDS_UI *ui = &state;
  ui_init(ui, sh);
  char dir[4096], err[512];
  if (ctui_wm_feeds_dir(dir, sizeof dir) != 0) {
    fprintf(stderr, "ctui-feeds: no $HOME for the state\n");
    return 1;
  }
  if (ctui_wm_feeds_load(&ui->st, dir, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
    return 1;
  }
  ui->fx = ctui_wm_feeds_fetcher(ctui_wm_feeds_net());
  if (!ui->fx) {
    fprintf(stderr, "ctui-feeds: can't start fetching\n");
    ctui_wm_feeds_free(&ui->st);
    return 1;
  }
  dirty_fit(ui);
  ctui_wm_webview_init(&ui->wv, &ui->views, ui->sh, ui->fx,
                       CTUI_WM_WEBVIEW_FRAMES);
  ctui_wm_page_init(&ui->item, ui->fx);

  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-feeds: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  ui->header_w =
      ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_feeds_rd_header_render,
                       ctui_wm_feeds_rd_header_layout);
  ui->side_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_feeds_rd_side_render,
                                ctui_wm_feeds_rd_side_layout);
  ui->main_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_feeds_rd_main_render,
                                ctui_wm_feeds_rd_main_layout);
  ui->status_w =
      ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_feeds_rd_status_render,
                       ctui_wm_feeds_rd_status_layout);
  ui->dlg_w =
      ctui_widget_make(0, 0, 0, 0, &ui->dlg.box, ctui_wm_feeds_rd_dlg_render,
                       ctui_wm_feeds_rd_dlg_layout);
  CTUI_WIDGET *widgets[] = {&ui->header_w, &ui->side_w, &ui->main_w,
                            &ui->status_w, &ui->dlg_w};
  if (ctui_app_init(&ui->app, widgets, 5, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-feeds: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(ui->sh, &ui->app, &ui->header_w);
  ctui_ui_busy(ui->sh->ui, reader_busy, ui);
  /* the selectors a test reads (node/ui.h; nothing without ui/) */
  ctui_ui_name(ui->sh->ui, &ui->list, "items", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh->ui, &ui->svc.tab, "lists", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh->ui, &ui->dlg.box, "dialog", CTUI_UI_RDONLY, NULL, NULL);
  ctui_wm_webview_start(&ui->wv, cols, rows);
  /* the item's text: drawn as the pages are, shown whole */
  ctui_wm_webview_setup(&ui->wv, &ui->item);
  ui->item.reader = 0;
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->header_w,
                      ctui_wm_feeds_rd_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->header_w,
                      ctui_wm_feeds_rd_on_mouse);
  ctui_io_watch(ctui_wm_fetch_fd(ui->fx), CTUI_IO_READ, &ui->status_w,
                on_fetch);
  ctui_timer_register(1000, &ui->status_w, on_tick);
  if (pipe2(g_sig_pipe, O_CLOEXEC | O_NONBLOCK) == 0) {
    ctui_io_watch(g_sig_pipe[0], CTUI_IO_READ, &ui->status_w, on_sig_pipe);
    struct sigaction sa = {.sa_handler = on_signal};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
  }

  if (ctui_wm_feeds_notice_open(&ui->notice, dir) == 0) {
    ctui_io_watch(ui->notice.fd, CTUI_IO_READ, &ui->status_w, on_notice);
  }

  ctui_wm_feeds_rd_side_build(ui);
  ctui_wm_feeds_rd_list_build(ui);
  start_on(ui, folder, feed);
  ctui_wm_feeds_rd_title(ui);
  /* what's due (the watcher, when it runs, keeps them so), now */
  long long now = (long long)time(NULL);
  for (int i = 0; i < ui->st.n; i++) {
    if (ctui_wm_feeds_due_in(&ui->st.feeds[i], now) <= 0) {
      refresh_one(ui, i);
    }
  }
  ui->busy = ui->njobs;
  if (!ui->st.n) {
    ctui_wm_feeds_rd_status(ui, 0,
                            "no feeds yet: a adds one (a feed's URL, a "
                            "site's, @user@host)");
  }

  ctui_app_run(&ui->app, screen, 0);

  ctui_wm_appshell_done(ui->sh);

  save_dirty(ui);
  ctui_wm_feeds_notice_close(&ui->notice);
  ctui_drawn_under_clear(&ui->item_under);
  free(ui->item_under.put);
  free(ui->item_under.next);
  ctui_wm_page_free(&ui->item);
  ctui_wm_webview_free(&ui->wv);
  ctui_wm_fetch_free(ui->fx);
  ctui_wm_feeds_rd_svc_free(ui);
  ctui_wm_feeds_rd_media_free(ui);
  free(ui->refs);
  free(ui->jobs);
  free(ui->dirty);
  ctui_wm_feeds_rd_side_free(ui);
  ctui_app_free(&ui->app);
  ctui_screen_free(screen);
  ctui_shutdown();
  ctui_wm_feeds_free(&ui->st);
  return 0;
}
