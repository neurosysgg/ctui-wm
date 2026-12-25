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

const char *ctui_wm_feeds_rd_span(long long seconds, char *out, size_t cap) {
  if (seconds < 90) {
    snprintf(out, cap, "%lld s", seconds);
  }

  else if (seconds < 5400) {
    snprintf(out, cap, "%lld min", seconds / 60);
  }

  else if (seconds < 48 * 3600) {
    snprintf(out, cap, "%lld h", seconds / 3600);
  }

  else {
    snprintf(out, cap, "%lld days", seconds / 86400);
  }

  return out;
}

void ctui_wm_feeds_rd_title(FEEDS_UI *ui) {
  char text[400];
  snprintf(text, sizeof text, "Feeds \xc2\xb7 %s", ctui_wm_feeds_rd_label(ui));
  ctui_wm_appshell_title(text);
}

CTUI_WM_FEEDS_ITEM *ctui_wm_feeds_rd_item(FEEDS_UI *ui, int row,
                                          CTUI_WM_FEEDS_FEED **feeds_feed) {
  if (row < 0 || row >= ui->nrefs) {
    return NULL;
  }

  REF ref = ui->refs[row];
  if (ref.feed < 0 || ref.feed >= ui->st.n || ref.item < 0 ||
      ref.item >= ui->st.feeds[ref.feed].nitems) {
    return NULL;
  }

  if (feeds_feed) {
    *feeds_feed = &ui->st.feeds[ref.feed];
  }

  return &ui->st.feeds[ref.feed].items[ref.item];
}

/* the dirty flags follow the feeds' count */
static void dirty_fit(FEEDS_UI *ui) {
  if (ui->ndirty >= ui->st.n) {
    return;
  }

  unsigned char *buf = realloc(ui->dirty, (size_t)ui->st.n);
  if (!buf) {
    return;
  }

  memset(buf + ui->ndirty, 0, (size_t)(ui->st.n - ui->ndirty));
  ui->dirty = buf;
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

static int in_source(FEEDS_UI *ui, int i, const CTUI_WM_FEEDS_ITEM *item) {
  const CTUI_WM_FEEDS_FEED *feed = &ui->st.feeds[i];
  switch (ui->src_kind) {
  case SRC_SERVICES:
  case SRC_LIST:
    return 0; /* their pages are rd_svc.c's */
  case SRC_STAR:
    return (item->flags & CTUI_WM_FEEDS_STAR) != 0;
  case SRC_FOLDER:
    return !strcmp(feed->folder, ui->src_key);
  case SRC_FEED:
    return !strcmp(feed->url, ui->src_key);
  default:
    return 1;
  }
}

/* every word of filter in the item's title or its feed's name */
static int passes(FEEDS_UI *ui, const CTUI_WM_FEEDS_FEED *feed,
                  const CTUI_WM_FEEDS_ITEM *item) {
  if (!ui->filter[0]) {
    return 1;
  }

  char words[sizeof ui->filter];
  snprintf(words, sizeof words, "%s", ui->filter);
  char *save = NULL;

  for (char *w = strtok_r(words, " ", &save); w;
       w = strtok_r(NULL, " ", &save)) {
    if (!(item->title && strcasestr(item->title, w)) &&
        !strcasestr(ctui_wm_feeds_label(feed), w)) {
      return 0;
    }
  }

  return 1;
}

static int by_date(const void *a, const void *b) {
  const REF *x = a;
  const REF *y = b;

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
    CTUI_WM_FEEDS_FEED *feed;
    CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, r, &feed);

    if (item && !strcmp(feed->url, url) && !strcmp(item->id, id)) {
      return r;
    }
  }

  return -1;
}

/* the cursor's item and the open one, by feed URL and id: found again
 * once the rows change (a merge re-sorts a feed, the subscriptions move
 * feeds) */
static void keep(FEEDS_UI *ui, KEEP *kept) {
  memset(kept, 0, sizeof *kept);
  CTUI_WM_FEEDS_FEED *feed;
  CTUI_WM_FEEDS_ITEM *item =
      ctui_wm_feeds_rd_item(ui, ui->list.selected, &feed);

  if (item) {
    snprintf(kept->sel_url, sizeof kept->sel_url, "%s", feed->url);
    snprintf(kept->sel_id, sizeof kept->sel_id, "%s", item->id);
  }

  item = ui->view ? ctui_wm_feeds_rd_item(ui, ui->view_row, &feed) : NULL;
  if (item) {
    snprintf(kept->view_url, sizeof kept->view_url, "%s", feed->url);
    snprintf(kept->view_id, sizeof kept->view_id, "%s", item->id);
  }
}

static void rebuild(FEEDS_UI *ui, const KEEP *kept) {
  int total = 0;
  for (int i = 0; i < ui->st.n; i++) {
    total += ui->st.feeds[i].nitems;
  }

  REF *refs = malloc(sizeof *refs * (size_t)(total ? total : 1));
  if (!refs) {
    return;
  }

  int row_at = 0;
  for (int i = 0; i < ui->st.n; i++) {
    const CTUI_WM_FEEDS_FEED *feed = &ui->st.feeds[i];
    for (int j = 0; j < feed->nitems; j++) {
      if (in_source(ui, i, &feed->items[j]) &&
          passes(ui, feed, &feed->items[j])) {
        refs[row_at++] = (REF){i, j, feed->items[j].date};
      }
    }
  }

  free(ui->refs);
  ui->refs = refs;
  ui->nrefs = row_at;
  qsort(ui->refs, (size_t)ui->nrefs, sizeof *ui->refs, by_date);
  ui->list.count = ui->nrefs;
  int rc = kept->sel_url[0] ? row_of(ui, kept->sel_url, kept->sel_id) : -1;

  ctui_table_select(&ui->list, rc >= 0 ? rc : ui->list.selected);
  if (ui->view) {
    rc = kept->view_url[0] ? row_of(ui, kept->view_url, kept->view_id) : -1;
    if (rc < 0) {
      ctui_wm_feeds_rd_close(ui);
    }

    else {
      ui->view_row = rc;
    }
  }
}

void ctui_wm_feeds_rd_list_build(FEEDS_UI *ui) {
  KEEP kept;
  keep(ui, &kept);
  rebuild(ui, &kept);
}

/* --- flags --- */

static void flag(FEEDS_UI *ui, int row, unsigned flags, int on) {
  CTUI_WM_FEEDS_FEED *feed;
  CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, row, &feed);

  if (!item || !(item->flags & flags) == !on) {
    return;
  }

  ctui_wm_feeds_flag(feed, ui->refs[row].item, flags, on);
  dirty_fit(ui);

  if (ui->refs[row].feed < ui->ndirty) {
    ui->dirty[ui->refs[row].feed] = 1;
  }
}

void ctui_wm_feeds_rd_toggle(FEEDS_UI *ui, int row, unsigned flags) {
  CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, row, NULL);
  if (!item) {
    return;
  }

  int on = !(item->flags & flags);
  flag(ui, row, flags, on);

  if (flags == CTUI_WM_FEEDS_STAR) {
    ctui_wm_feeds_rd_status(ui, 0, on ? "starred" : "unstarred");
    if (ui->src_kind == SRC_STAR && !on && !ui->view) {
      ctui_wm_feeds_rd_list_build(ui);
    }
  }
}

void ctui_wm_feeds_rd_all_read(FEEDS_UI *ui) {
  int count = 0;
  for (int r = 0; r < ui->nrefs; r++) {
    CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, r, NULL);
    if (item && !(item->flags & CTUI_WM_FEEDS_READ)) {
      flag(ui, r, CTUI_WM_FEEDS_READ, 1);
      count++;
    }
  }

  save_dirty(ui);
  ctui_wm_feeds_rd_status(ui, 0, "%d marked read", count);
}

/* --- an item --- */

static int is_web(const char *url) {
  return url &&
         (!strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7));
}

/* the item's text as a page at its link (else the feed's site, its own
 * URL): its pictures and links resolved against it, as on the site */
static void body_show(FEEDS_UI *ui) {
  CTUI_WM_FEEDS_FEED *feed = NULL;
  CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, ui->view_row, &feed);
  const char *html = !item           ? NULL
                     : item->content ? item->content
                     : item->summary ? item->summary
                                     : NULL;
  ctui_wm_page_clear(&ui->item);
  const char *at = item && is_web(item->link)   ? item->link
                   : feed && is_web(feed->site) ? feed->site
                   : feed && is_web(feed->url)  ? feed->url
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
  CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, row, NULL);
  if (!item) {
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
    JOB *grown = realloc(ui->jobs, (size_t)cap * sizeof *grown);

    if (!grown) {
      return NULL;
    }

    ui->jobs = grown;
    ui->capjobs = cap;
  }

  JOB *job = &ui->jobs[ui->njobs];
  memset(job, 0, sizeof *job);
  return job;
}

int ctui_wm_feeds_rd_svc_ask(FEEDS_UI *ui, CTUI_WM_FEEDS_SVC_JOB *svc_job,
                             int purpose) {
  JOB *job = job_slot(ui);
  if (!job) {
    return -1;
  }

  job->kind = JOB_SVC;
  job->svc = svc_job;
  job->purpose = purpose;
  snprintf(job->url, sizeof job->url, "%s", svc_job->url);
  job->id = ctui_wm_feeds_svc_ask(ui->fx, svc_job, NULL);

  if (!job->id) {
    return -1;
  }

  ui->njobs++;
  ui->busy = ui->njobs;
  return 0;
}

static JOB *job_new(FEEDS_UI *ui, int kind, const char *url) {
  JOB *job = job_slot(ui);
  if (!job) {
    return NULL;
  }

  job->kind = kind;
  snprintf(job->url, sizeof job->url, "%s", url);
  job->id = ctui_wm_feeds_ask(ui->fx, url, NULL);

  if (!job->id) {
    return NULL;
  }

  ui->njobs++;
  return job;
}

void ctui_wm_feeds_rd_page(FEEDS_UI *ui) {
  CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, ui->view_row, NULL);
  if (!item) {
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

  if (!item->link || (strncmp(item->link, "https://", 8) != 0 &&
                      strncmp(item->link, "http://", 7) != 0)) {
    ctui_wm_feeds_rd_status(ui, 0, "this item links no web page");
    return;
  }

  if (ctui_wm_page_open(&ui->wv.page, item->link) != 0) {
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
  }

  else if (!ui->wv.page.job) {
    ctui_wm_feeds_rd_status(ui, 0, "%s", ui->wv.page.title);
  }
}

void ctui_wm_feeds_rd_link(FEEDS_UI *ui, const char *url) {
  if (!url) {
    return;
  }

  char abs[4096];
  CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, ui->view_row, NULL);
  const char *base = item && item->link ? item->link : "";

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
  CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, ui->view_row, NULL);

  if (ctui_wm_url_join(item && item->link ? item->link : "", url, abs,
                       sizeof abs) != 0) {
    snprintf(abs, sizeof abs, "%s", url);
  }

  if (ctui_wm_page_open(&ui->wv.page, abs) == 0) {
    ui->view_page = 1;
  }

  else {
    ctui_wm_feeds_rd_link(ui, url);
  }
}

void ctui_wm_feeds_rd_browser(FEEDS_UI *ui, int row) {
  CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, row, NULL);
  if (!item || !item->link) {
    ctui_wm_feeds_rd_status(ui, 0, "this item links nothing");
    return;
  }

  flag(ui, row, CTUI_WM_FEEDS_READ, 1);
  ctui_wm_feeds_rd_link(ui, item->link);
}

void ctui_wm_feeds_rd_copy(FEEDS_UI *ui, int row) {
  CTUI_WM_FEEDS_ITEM *item = ctui_wm_feeds_rd_item(ui, row, NULL);
  char page[4096];
  const char *text =
      ui->view && ui->view_page
          ? (ctui_wm_page_link(&ui->wv.page, page, sizeof page) == 0 ? page
                                                                     : NULL)
      : ui->view ? ctui_wm_markup_view_link(&ui->item.view)
                 : NULL;

  if (!text) {
    text = item ? item->link : NULL;
  }

  if (!text) {
    ctui_wm_feeds_rd_status(ui, 0, "no link to copy");
    return;
  }

  size_t len = strlen(text);
  ctui_wm_appshell_copy(text, len);
  ctui_wm_feeds_rd_status(ui, 0, "copied %s", text);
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

  int feed_at = ctui_wm_feeds_rd_side_feed(ui);
  if (!all && ui->focus == FOCUS_LIST) {
    CTUI_WM_FEEDS_FEED *feed;
    if (ctui_wm_feeds_rd_item(ui, ui->view ? ui->view_row : ui->list.selected,
                              &feed)) {
      feed_at = (int)(feed - ui->st.feeds);
    }
  }

  for (int i = 0; i < ui->st.n; i++) {
    int want = all;
    if (!all) {
      want = feed_at >= 0 ? i == feed_at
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

  JOB *job = job_new(ui, JOB_ADD, url);
  if (!job) {
    ctui_wm_feeds_rd_status(ui, 1, "can't fetch: out of memory");
    return;
  }

  /* folder, else a folder picked in the sidebar is where it goes */
  if (folder) {
    snprintf(job->folder, sizeof job->folder, "%s", folder);
  }

  else if (ui->side.sel >= 0 && ui->side.sel < ui->side.n &&
           ui->side.rows[ui->side.sel].folder) {
    snprintf(job->folder, sizeof job->folder, "%s",
             ui->side.rows[ui->side.sel].folder);
  }

  snprintf(job->name, sizeof job->name, "%s", name ? name : "");
  ctui_wm_feeds_rd_status(ui, 0, "looking at %s…", url);
}

static void add_came(FEEDS_UI *ui, JOB *job, const CTUI_WM_FETCHED *fetched) {
  if (fetched->status != 200) {
    if (fetched->status) {
      ctui_wm_feeds_rd_status(ui, 1, "%s: HTTP %d", job->url, fetched->status);
    }

    else {
      ctui_wm_feeds_rd_status(ui, 1, "%s: %s", job->url,
                              fetched->err[0] ? fetched->err : "failed");
    }

    return;
  }

  CTUI_WM_FEED *feed;
  char next[4096];
  char why[256];
  char err[512];
  int added = ctui_wm_feeds_add_step(job->url, fetched->body, fetched->len,
                                     fetched->type, &feed, next, sizeof next,
                                     why, sizeof why);

  if (added == 0) {
    ctui_wm_feeds_rd_status(ui, 1, "%s: %s", job->url, why);
    return;
  }

  if (added == 2) {
    if (job->hop >= 2 || ctui_wm_feeds_find(&ui->st, next) >= 0) {
      ctui_wm_feeds_rd_status(ui, 1, "%s: %s", next,
                              job->hop >= 2 ? "pages pointing at pages"
                                            : "already subscribed");
      return;
    }

    int hop = job->hop;
    char folder[256];
    char name[256];

    snprintf(folder, sizeof folder, "%s", job->folder);
    snprintf(name, sizeof name, "%s", job->name);
    JOB *next_job = job_new(ui, JOB_ADD, next); /* `job` may move */

    if (next_job) {
      next_job->hop = hop + 1;
      snprintf(next_job->folder, sizeof next_job->folder, "%s", folder);
      snprintf(next_job->name, sizeof next_job->name, "%s", name);
      ctui_wm_feeds_rd_status(ui, 0, "found a feed: %s…", next);
    }

    return;
  }

  subs_changing(ui);
  int i =
      ctui_wm_feeds_add(&ui->st, job->url, job->folder[0] ? job->folder : NULL,
                        job->name[0] ? job->name : NULL, err, sizeof err);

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
  for (int side_at = 0; side_at < ui->side.n; side_at++) {
    if (ui->side.rows[side_at].kind == SRC_FEED &&
        ui->side.rows[side_at].feed == i) {
      ctui_wm_feeds_rd_side_select(ui, side_at);
      ctui_wm_feeds_rd_side_activate(ui);
      break;
    }
  }

  ctui_wm_feeds_rd_status(ui, 0, "subscribed to %s: %d item%s",
                          ctui_wm_feeds_label(&ui->st.feeds[i]),
                          ui->st.feeds[i].nitems,
                          ui->st.feeds[i].nitems == 1 ? "" : "s");
}

static void refresh_came(FEEDS_UI *ui, JOB *job,
                         const CTUI_WM_FETCHED *fetched) {
  int i = ctui_wm_feeds_find(&ui->st, job->url);
  if (i < 0) {
    return; /* removed meanwhile */
  }

  KEEP kept;
  keep(ui, &kept);

  /* flags changed here go in with the merge's save */
  int fresh = ctui_wm_feeds_took(&ui->st, &ui->st.feeds[i], fetched,
                                 (long long)time(NULL));
  if (i < ui->ndirty) {
    ui->dirty[i] = 0;
  }

  if (fresh < 0) {
    ui->round.failed++;
  }

  else {
    ui->round.fresh += fresh;
  }

  rebuild(ui, &kept);
}

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FEEDS_UI *ui = self->widget_data;
  (void)event;
  CTUI_WM_FETCHED fetched;
  int any = 0;

  while (ctui_wm_fetch_take(ui->fx, &fetched)) {
    any = 1;
    if (ctui_wm_webview_take(&ui->wv, &fetched)) {
      page_came(ui);
      continue;
    }

    if (ctui_wm_page_take(&ui->item, &fetched)) {
      continue;
    }

    ctui_wm_feeds_rd_media_took(ui, &fetched);
    for (int k = 0; k < ui->njobs; k++) {
      if (ui->jobs[k].id != fetched.id) {
        continue;
      }

      JOB job = ui->jobs[k];
      ui->jobs[k] = ui->jobs[--ui->njobs];

      if (job.kind == JOB_REFRESH) {
        refresh_came(ui, &job, &fetched);
      }

      else if (job.kind == JOB_SVC) {
        ctui_wm_feeds_rd_svc_took(ui, job.svc, job.purpose, &fetched);
      }

      else {
        add_came(ui, &job, &fetched);
      }

      break;
    }

    ctui_wm_fetched_free(&fetched);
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
    }

    else {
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
  char err[512];
  char name[512];

  snprintf(name, sizeof name, "%s", ctui_wm_feeds_label(&ui->st.feeds[feed]));
  if (ui->view) {
    ctui_wm_feeds_rd_close(ui);
  }

  subs_changing(ui);
  if (ctui_wm_feeds_remove(&ui->st, feed, err, sizeof err) != 0) {
    ctui_wm_feeds_rd_status(ui, 1, "%s", err);
  }

  else {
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

static void noticed(const char *name, int in_items, void *ctx) {
  FEEDS_UI *ui = ((NOTICED *)ctx)->ui;
  NOTICED *notice = ctx;
  int i = ctui_wm_feeds_changed(&ui->st, name, in_items);

  if (i == CTUI_WM_FEEDS_SUBS) {
    notice->subs = 1;
  }

  else if (i == CTUI_WM_FEEDS_LISTS) {
    notice->lists = 1;
  }

  else if (i >= 0) {
    if (!notice->any) {
      keep(ui, &notice->k);
      notice->any = 1;
    }

    ctui_wm_feeds_reload_items(&ui->st, &ui->st.feeds[i]);
  }
}

static int on_notice(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FEEDS_UI *ui = self->widget_data;
  (void)event;
  NOTICED notice = {.ui = ui};

  ctui_wm_feeds_notice_read(&ui->notice, noticed, &notice);
  if (notice.lists) {
    char err[512];
    if (ctui_wm_feeds_lists_reload(&ui->st, err, sizeof err) != 0) {
      ctui_wm_feeds_rd_status(ui, 1, "%s", err);
    }

    if (ui->src_kind == SRC_LIST &&
        ctui_wm_feeds_rd_list_by_key(ui, ui->src_key) < 0) {
      ui->src_kind = SRC_SERVICES;
    }

    if (!notice.subs) {
      ctui_wm_feeds_rd_side_build(ui);
    }
  }

  if (notice.subs) {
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
  }

  else if (notice.any) {
    rebuild(ui, &notice.k);
  }

  return notice.subs || notice.any || notice.lists;
}

/* --- setup --- */

/* the one global left: a signal handler gets no userdata */
static int g_sig_pipe[2] = {-1, -1};

static void on_signal(int sig) {
  (void)sig;
  int saved_errno = errno;

  (void)!write(g_sig_pipe[1], "q", 1);
  errno = saved_errno;
}

static int on_sig_pipe(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  (void)event;
  char buf[16];

  while (read(g_sig_pipe[0], buf, sizeof buf) > 0) {
  }

  ctui_app_quit();
  return 1;
}

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FEEDS_UI *ui = self->widget_data;
  (void)event;

  if (!ui->view) {
    save_dirty(ui);
  }

  return ctui_wm_feeds_rd_media_busy(ui) > 0; /* the progress */
}

/* the source to show first: folder's, else feed's (a URL), else All */
static void start_on(FEEDS_UI *ui, const char *folder, const char *feed) {
  for (int i = 0; (folder || feed) && i < ui->side.n; i++) {
    const SROW *row = &ui->side.rows[i];
    if ((folder && row->kind == SRC_FOLDER && !strcmp(row->folder, folder)) ||
        (!folder && feed && row->kind == SRC_FEED &&
         !strcmp(ui->st.feeds[row->feed].url, feed))) {
      ctui_wm_feeds_rd_side_select(ui, i);
      ctui_wm_feeds_rd_side_activate(ui);
      return;
    }
  }
}

/* the state's starting values: what isn't zero, and what points into it */
static void ui_init(FEEDS_UI *ui, CTUI_WM_APPSHELL *shell) {
  ui->sh = shell;
  ui->notice.fd = -1;
  ui->focus = FOCUS_LIST;
  ui->src_kind = SRC_ALL;
  ui->list.ctx = ui;
  ui->list.style = &shell->style;
  ui->list.header = 1;
  ui->list.sort_col = -1;
  ui->dlg.box = (CTUI_DIALOG){.progress = -1, .style = &shell->style};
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
  long long got;
  long long total;

  return ui->view_page && ctui_wm_webview_loading(&ui->wv, &got, &total) > 0;
}

int ctui_wm_feeds_ui_reader(CTUI_WM_APPSHELL *shell, const char *folder,
                            const char *feed) {
  static FEEDS_UI state;
  FEEDS_UI *ui = &state;
  ui_init(ui, shell);
  char dir[4096];
  char err[512];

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

  CTUI_GFX_MODE mode = CTUI_GFX_ANSI16;
  int rows;
  int cols;

  /* a ctui-term pane's link when there's one, else the terminal */
  if (ctui_wm_appshell_start(ui->sh, E_WRN | E_ERR, &mode, &rows, &cols) != 0) {
    fprintf(stderr, "ctui-feeds: can't set up the terminal\n");
    return 1;
  }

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
    struct sigaction action = {.sa_handler = on_signal};

    sigemptyset(&action.sa_mask);
    sigaction(SIGHUP, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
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

  ctui_wm_appshell_attach(ui->sh, screen);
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
  ctui_wm_appshell_stop(ui->sh); /* the link gives the screen its sink back */
  ctui_screen_free(screen);
  ctui_shutdown();
  ctui_wm_feeds_free(&ui->st);

  return 0;
}
