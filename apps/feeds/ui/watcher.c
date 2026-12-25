/* `ctui-feeds watch` (PLAN.md "Integrations", i3): every feed fetched when
 * it's due (refresh.h's schedule), new items told as notifications, the
 * unread count a tray item; the services' lists (lists.h) synced daily,
 * new follows subscribed and told. Between rounds it holds the subscriptions
 * and their counts only: a feed's items are read back for its merge and let go
 * after. The reader's read marks come in through the folder's notices
 * (notice.h), so the count follows them. */
#define _GNU_SOURCE

#include "ui/feeds_internal.h"

#include "lists.h"
#include "notice.h"
#include "refresh.h"
#include "svc.h"

#include "app/tray.h"
#include "base/libc.h"

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <time.h>
#include <unistd.h>

#define WATCH_NAME "org.ctuiwm.FeedsWatch"
#define ROUND_S 300    /* a round's results waited for at most this long */
#define RESUMED_S 15   /* after a resume: the net's back by then */
#define TICK_MAX_S 600 /* poll()'s clock stops in a suspend: look again */
#define TOLD_ONE 3     /* feeds with news told one each; more: one summary */
#define MAX_FOLDERS 30 /* in the menu */

/* menu ids: folders are 1..n */
enum { ID_ALL = 100000, ID_FAILING, ID_OPEN, ID_REFRESH, ID_QUIT };

typedef struct {
  unsigned id;
  char *url;                  /* a feed's, or a list's key */
  CTUI_WM_FEEDS_SVC_JOB *svc; /* a list's sync */
} JOB;

/* a feed with news this round */
typedef struct {
  char *url, *label;
  int fresh;
  char titles[3][160];
  int ntitles;
} NEWS;

/* the watcher's whole state: one, made in ctui_wm_feeds_ui_watch(), handed
 * to every function here as `w` (the tray's callbacks find it in its ud) */
typedef struct {
  CTUI_WM_APPSHELL *sh;
  CTUI_WM_FEEDS s;
  CTUI_WM_FETCH *fx;
  JOB *jobs;
  int njobs;
  long long round_end; /* the round's deadline (wall clock), 0 = none */
  NEWS *news;
  int nnews;
  long long check_at; /* after a resume: a look at what's due */

  CTUI_WM_FEEDS_NOTICE notice;
  CTUI_WM_TRAY tray;
  CTUI_WM_TRAY_ENTRY menu[MAX_FOLDERS + 8];
  const char *folders[MAX_FOLDERS]; /* the menu's, s's strings */
  int nfolders;
  int attention; /* news since the last click */
  int quit;
} WATCH;

static long long now_s(void) { return (long long)time(NULL); }

/* --- what the item shows --- */

static int total_unread(WATCH *watch) {
  int count = 0;
  for (int i = 0; i < watch->s.n; i++) {
    count += watch->s.feeds[i].unread;
  }

  return count;
}

static int failing(WATCH *watch) {
  int count = 0;
  for (int i = 0; i < watch->s.n; i++) {
    count += watch->s.feeds[i].err[0] != '\0';
  }

  return count;
}

static int folder_unread(WATCH *watch, const char *folder) {
  int count = 0;
  for (int i = 0; i < watch->s.n; i++) {
    if (!strcmp(watch->s.feeds[i].folder, folder)) {
      count += watch->s.feeds[i].unread;
    }
  }

  return count;
}

/* an orange rounded square, the feed sign on it in white: a dot, two
 * rings' quarters around the bottom-left corner */
static void pixmap(CTUI_WM_TRAY *tray, unsigned char *px, int size) {
  WATCH *watch = tray->ud;
  int unread = total_unread(watch) > 0;
  int margin = size / 11;
  int radius = size / 5;

  for (int y = margin; y < size - margin; y++) {
    for (int x = margin; x < size - margin; x++) {
      /* the corners rounded */
      int cx = x < margin + radius              ? margin + radius
               : x > size - margin - 1 - radius ? size - margin - 1 - radius
                                                : x;
      int cy = y < margin + radius              ? margin + radius
               : y > size - margin - 1 - radius ? size - margin - 1 - radius
                                                : y;

      if ((x - cx) * (x - cx) + (y - cy) * (y - cy) > radius * radius) {
        continue;
      }

      unsigned char *bytes = px + ((size_t)y * (size_t)size + (size_t)x) * 4;
      /* the sign, from the bottom-left corner of the inner square */
      int ox = margin + size / 5;
      int oy = size - margin - 1 - size / 5;
      int dx = x - ox;
      int dy = oy - y;
      int dist_sq = dx * dx + dy * dy;
      int unit = size / 11 + 1;
      int span = size - 2 * margin - 2 * (size / 5);
      int dot = dist_sq <= unit * unit;
      int ring = dx >= 0 && dy >= 0 &&
                 ((dist_sq >= (span / 2) * (span / 2) &&
                   dist_sq <= (span / 2 + unit) * (span / 2 + unit)) ||
                  (dist_sq >= span * span &&
                   dist_sq <= (span + unit) * (span + unit)));

      bytes[0] = 0xFF;
      if (dot || ring) {
        bytes[1] = bytes[2] = bytes[3] = 0xFF;
      }

      else if (unread) {
        bytes[1] = 0xF0;
        bytes[2] = 0x80;
        bytes[3] = 0x20;
      }

      else {
        bytes[1] = bytes[2] = bytes[3] = 0x90;
      }
    }
  }
}

static void refresh_item(WATCH *watch) {
  CTUI_WM_TRAY *tray = &watch->tray;
  int unread = total_unread(watch);
  int bad = failing(watch);
  snprintf(tray->status, sizeof tray->status, "%s",
           watch->attention ? "NeedsAttention"
           : unread         ? "Active"
                            : "Passive");
  /* the tooltip */
  size_t at = 0;

  tray->tip[0] = '\0';
#define TIP(...)                                                               \
  do {                                                                         \
    int wrote_ = snprintf(tray->tip + at, sizeof tray->tip - at, __VA_ARGS__); \
    if (wrote_ > 0 && (size_t)wrote_ < sizeof tray->tip - at) {                \
      at += (size_t)wrote_;                                                    \
    }                                                                          \
  } while (0)
  if (!watch->s.n) {
    TIP("no feeds yet: ctui-feeds add URL");
  }

  else {
    TIP("%d unread in %d feed%s", unread, watch->s.n,
        watch->s.n == 1 ? "" : "s");
  }

  if (bad) {
    TIP("\n%d failing", bad);
  }

  if (watch->fx) {
    TIP("\nchecking now");
  }

  else if (watch->s.n) {
    long long soon = -1;
    long long now = now_s();

    for (int i = 0; i < watch->s.n; i++) {
      long long in = ctui_wm_feeds_due_in(&watch->s.feeds[i], now);
      if (soon < 0 || in < soon) {
        soon = in;
      }
    }

    char span[32];
    TIP("\nnext check in %s",
        ctui_wm_feeds_rd_span(soon > 0 ? soon : 0, span, sizeof span));
  }
#undef TIP
  /* the menu */
  int count = 0;
  CTUI_WM_TRAY_ENTRY *entry = &watch->menu[count++];

  *entry = (CTUI_WM_TRAY_ENTRY){.id = ID_ALL, .icon = "application-rss+xml"};
  snprintf(entry->label, sizeof entry->label, "All: %d unread", unread);
  watch->nfolders = 0;

  for (int i = 0; i < watch->s.n && watch->nfolders < MAX_FOLDERS; i++) {
    const char *folder = watch->s.feeds[i].folder;
    int seen = !folder[0];

    for (int j = 0; j < watch->nfolders && !seen; j++) {
      seen = !strcmp(watch->folders[j], folder);
    }

    if (seen) {
      continue;
    }

    watch->folders[watch->nfolders++] = folder;
    entry = &watch->menu[count++];
    *entry = (CTUI_WM_TRAY_ENTRY){.id = watch->nfolders, .icon = "folder"};
    snprintf(entry->label, sizeof entry->label, "%s: %d unread", folder,
             folder_unread(watch, folder));
  }

  if (bad) {
    entry = &watch->menu[count++];
    *entry = (CTUI_WM_TRAY_ENTRY){.id = ID_FAILING, .icon = "dialog-warning"};
    snprintf(entry->label, sizeof entry->label, "%d feed%s failing", bad,
             bad == 1 ? "" : "s");
  }

  watch->menu[count++] = (CTUI_WM_TRAY_ENTRY){.id = CTUI_WM_TRAY_SEP};
  watch->menu[count++] = (CTUI_WM_TRAY_ENTRY){
      .id = ID_OPEN, .label = "Open ctui-feeds", .icon = "application-rss+xml"};
  entry = &watch->menu[count++];
  *entry = (CTUI_WM_TRAY_ENTRY){
      .id = ID_REFRESH, .icon = "view-refresh", .disabled = watch->fx != NULL};
  snprintf(entry->label, sizeof entry->label, "%s",
           watch->fx ? "Checking…" : "Check now");
  watch->menu[count++] = (CTUI_WM_TRAY_ENTRY){
      .id = ID_QUIT, .label = "Quit", .icon = "application-exit"};
  tray->entries = watch->menu;
  tray->nentries = count;
  ctui_wm_tray_update(tray);
}

/* the reader, on a folder or a feed (NULL, NULL: all) */
static void open_reader(WATCH *watch, const char *folder, const char *feed) {
  char self[4096];
  char arg[4200];
  char *argv[3] = {(char *)ctui_wm_tray_self(self, sizeof self, "ctui-feeds"),
                   NULL, NULL};

  if (folder || feed) {
    snprintf(arg, sizeof arg, "--%s=%s", folder ? "folder" : "feed",
             folder ? folder : feed);
    argv[1] = arg;
  }

  ctui_wm_tray_launch(watch->sh, argv);
}

/* --- a round of fetches --- */

static void round_start(WATCH *watch, int all);

static void on_activate(CTUI_WM_TRAY *tray) {
  WATCH *watch = tray->ud;
  watch->attention = 0;
  refresh_item(watch);
  open_reader(watch, NULL, NULL);
}

static void on_secondary(CTUI_WM_TRAY *tray) {
  WATCH *watch = tray->ud;
  watch->attention = 0;
  round_start(watch, 1);
  refresh_item(watch);
}

static void on_menu(CTUI_WM_TRAY *tray, int id) {
  WATCH *watch = tray->ud;
  if (id >= 1 && id <= watch->nfolders) {
    char folder[256];
    snprintf(folder, sizeof folder, "%s", watch->folders[id - 1]);
    open_reader(watch, folder, NULL);
  }

  else if (id == ID_ALL || id == ID_OPEN || id == ID_FAILING) {
    watch->attention = 0;
    refresh_item(watch);
    open_reader(watch, NULL, NULL);
  }

  else if (id == ID_REFRESH) {
    round_start(watch, 1);
    refresh_item(watch);
  }

  else if (id == ID_QUIT) {
    watch->quit = 1;
  }
}

static void on_opened(CTUI_WM_TRAY *tray, const char *tag) {
  WATCH *watch = tray->ud;
  watch->attention = 0;
  refresh_item(watch);
  open_reader(watch, NULL, tag[0] ? tag : NULL);
}

static void on_resumed(CTUI_WM_TRAY *tray) {
  WATCH *watch = tray->ud;
  watch->check_at = now_s() + RESUMED_S;
}

static int in_flight(WATCH *watch, const char *url) {
  for (int k = 0; k < watch->njobs; k++) {
    if (!strcmp(watch->jobs[k].url, url)) {
      return 1;
    }
  }

  return 0;
}

/* a list's key in jobs: "service kind account" */
static void list_key(const CTUI_WM_FEEDS_LIST *list, char *out, size_t cap) {
  snprintf(out, cap, "%s %s %s", list->service, list->kind, list->account);
}

static int list_by_key(WATCH *watch, const char *key) {
  char key_text[600];
  for (int i = 0; i < watch->s.nlists; i++) {
    list_key(&watch->s.lists[i], key_text, sizeof key_text);
    if (!strcmp(key_text, key)) {
      return i;
    }
  }

  return -1;
}

static int fx_ready(WATCH *watch, long long now) {
  if (!watch->fx) {
    watch->fx = ctui_wm_feeds_fetcher(ctui_wm_feeds_net());
    if (!watch->fx) {
      return 0;
    }

    watch->round_end = now + ROUND_S;
  }

  return 1;
}

static JOB *job_add(WATCH *watch, const char *url) {
  JOB *job = realloc(watch->jobs, (size_t)(watch->njobs + 1) * sizeof *job);
  if (!job) {
    return NULL;
  }

  watch->jobs = job;
  job = &watch->jobs[watch->njobs];
  memset(job, 0, sizeof *job);
  job->url = strdup(url);

  return job->url ? job : NULL;
}

static void list_done(WATCH *watch, JOB *done, int rc);

/* list i's sync begun: its first fetch asked for (or done at once) */
static void list_start(WATCH *watch, int i) {
  char key[600];
  list_key(&watch->s.lists[i], key, sizeof key);
  const CTUI_WM_FEEDS_SVC *service =
      ctui_wm_feeds_svc_find(watch->s.lists[i].service);
  JOB *job = job_add(watch, key);

  if (!job) {
    return;
  }

  job->svc = calloc(1, sizeof *job->svc);
  if (!job->svc) {
    free(job->url);
    return;
  }

  watch->njobs++;
  int rc = CTUI_WM_FEEDS_SVC_FAIL;

  if (!service) {
    snprintf(job->svc->err, sizeof job->svc->err, "no service \"%s\" here",
             watch->s.lists[i].service);
  }

  else if (ctui_wm_feeds_svc_begin(job->svc, service, watch->s.lists[i].kind,
                                   watch->s.lists[i].account,
                                   &watch->s.memo) == 0) {
    rc = ctui_wm_feeds_svc_step(job->svc, NULL);
  }

  if (rc == CTUI_WM_FEEDS_SVC_FETCH &&
      (job->id = ctui_wm_feeds_svc_ask(watch->fx, job->svc, NULL))) {
    return;
  }

  list_done(watch, job, rc);
}

/* what's due (all: every feed and list) asked for; the fetcher made for
 * the round */
static void round_start(WATCH *watch, int all) {
  long long now = now_s();
  for (int i = 0; i < watch->s.nlists; i++) {
    char key[600];
    list_key(&watch->s.lists[i], key, sizeof key);

    if ((!all && ctui_wm_feeds_list_due_in(&watch->s.lists[i], now) > 0) ||
        in_flight(watch, key) || !fx_ready(watch, now)) {
      continue;
    }

    list_start(watch, i);
  }

  for (int i = 0; i < watch->s.n; i++) {
    CTUI_WM_FEEDS_FEED *feed = &watch->s.feeds[i];
    if ((!all && ctui_wm_feeds_due_in(feed, now) > 0) ||
        in_flight(watch, feed->url)) {
      continue;
    }

    if (!fx_ready(watch, now)) {
      return;
    }

    JOB *job = job_add(watch, feed->url);
    if (!job) {
      break;
    }

    job->id = ctui_wm_feeds_ask(watch->fx, feed->url, NULL);
    if (!job->id) {
      free(job->url);
      break;
    }

    watch->njobs++;
  }

  if (watch->njobs) {
    int lists = 0;
    for (int k = 0; k < watch->njobs; k++) {
      lists += watch->jobs[k].svc != NULL;
    }

    ctui_logf(E_INF,
              "[CTUI_WM:FEEDS] - checking %d feed%s, syncing %d list%s\n",
              watch->njobs - lists, watch->njobs - lists == 1 ? "" : "s", lists,
              lists == 1 ? "" : "s");
  }
}

/* feed `feed`'s news this round noted: its new items' titles */
static void note_news(WATCH *watch, const CTUI_WM_FEEDS_FEED *feed, int fresh,
                      long long now) {
  NEWS *grown =
      realloc(watch->news, (size_t)(watch->nnews + 1) * sizeof *grown);
  if (!grown) {
    return;
  }

  watch->news = grown;
  grown = &watch->news[watch->nnews];
  memset(grown, 0, sizeof *grown);
  grown->url = strdup(feed->url);
  grown->label = strdup(ctui_wm_feeds_label(feed));

  if (!grown->url || !grown->label) {
    free(grown->url);
    free(grown->label);
    return;
  }

  grown->fresh = fresh;
  for (int k = 0; k < feed->nitems && grown->ntitles < 3; k++) {
    const CTUI_WM_FEEDS_ITEM *item = &feed->items[k];
    if (item->seen == now && !(item->flags & CTUI_WM_FEEDS_READ)) {
      snprintf(grown->titles[grown->ntitles++], sizeof grown->titles[0], "%s",
               item->title && item->title[0] ? item->title : "(untitled)");
    }
  }

  watch->nnews++;
}

/* a list's sync over (rc: DONE or FAIL): applied, new follows subscribed
 * and told; the job gone */
static void list_done(WATCH *watch, JOB *done, int rc) {
  JOB job = *done;
  *done = watch->jobs[--watch->njobs];
  int i = list_by_key(watch, job.url);

  if (i >= 0) {
    char label[512];
    char err[512];
    ctui_wm_feeds_list_label(&watch->s.lists[i], label, sizeof label);
    CTUI_BUF names = {0};
    int ok = rc == CTUI_WM_FEEDS_SVC_DONE;
    int added = ctui_wm_feeds_list_synced(
        &watch->s, i, job.svc->follows, job.svc->nfollows,
        ok ? NULL : job.svc->err, now_s(), &names, err, sizeof err);

    if (added < 0) {
      ctui_logf(E_INF, "[CTUI_WM:FEEDS] - %s: %s\n", label, err);
    }

    else if (added > 0) {
      char summary[600];
      snprintf(summary, sizeof summary, "%d new follow%s: %s", added,
               added == 1 ? "" : "s", label);
      ctui_wm_tray_notify(&watch->tray, "application-rss+xml", summary, names.s,
                          NULL, "");
      ctui_logf(E_INF, "[CTUI_WM:FEEDS] - %s: %d subscribed\n", label, added);

      /* their feeds: none of their items yet, due at once */
      for (int feed_at = 0; feed_at < watch->s.n; feed_at++) {
        ctui_wm_feeds_shed(&watch->s.feeds[feed_at]);
      }

      round_start(watch, 0);
    }

    free(names.s);
  }

  ctui_wm_feeds_svc_job_free(job.svc);
  free(job.svc);
  free(job.url);
}

static void took(WATCH *watch, const CTUI_WM_FETCHED *fetched) {
  int slot = 0;
  while (slot < watch->njobs && watch->jobs[slot].id != fetched->id) {
    slot++;
  }

  if (slot == watch->njobs) {
    return;
  }

  if (watch->jobs[slot].svc) {
    JOB *job = &watch->jobs[slot];
    int rc = ctui_wm_feeds_svc_step(job->svc, fetched);

    if (rc == CTUI_WM_FEEDS_SVC_FETCH &&
        (job->id = ctui_wm_feeds_svc_ask(watch->fx, job->svc, NULL))) {
      return;
    }

    list_done(watch, job,
              rc == CTUI_WM_FEEDS_SVC_FETCH ? CTUI_WM_FEEDS_SVC_FAIL : rc);
    return;
  }

  char *url = watch->jobs[slot].url;
  watch->jobs[slot] = watch->jobs[--watch->njobs];
  int i = ctui_wm_feeds_find(&watch->s, url);

  free(url);
  if (i < 0) {
    return; /* unsubscribed meanwhile */
  }

  CTUI_WM_FEEDS_FEED *feed = &watch->s.feeds[i];
  /* its items back for the merge (what's new is what they don't have) */
  ctui_wm_feeds_reload_items(&watch->s, feed);
  int first = !feed->checked;
  long long now = now_s();
  int fresh = ctui_wm_feeds_took(&watch->s, feed, fetched, now);

  if (fresh > 0 && !first) {
    note_news(watch, feed, fresh, now);
  }

  if (fresh < 0) {
    char span[32];
    ctui_logf(E_INF, "[CTUI_WM:FEEDS] - %s: %s (again in %s)\n",
              ctui_wm_feeds_label(feed), feed->err,
              ctui_wm_feeds_rd_span(ctui_wm_feeds_due_in(feed, now), span,
                                    sizeof span));
  }

  ctui_wm_feeds_shed(feed);
}

static void tell_news(WATCH *watch) {
  if (!watch->nnews) {
    return;
  }

  watch->attention = 1;
  if (watch->nnews <= TOLD_ONE) {
    for (int i = 0; i < watch->nnews; i++) {
      const NEWS *new = &watch->news[i];
      char summary[400];
      snprintf(summary, sizeof summary, "%d new: %s", new->fresh, new->label);
      CTUI_BUF body = {0};

      for (int k = 0; k < new->ntitles; k++) {
        ctui_buf_printf(&body, "%s%s", k ? "\n" : "", new->titles[k]);
      }

      if (new->fresh > new->ntitles) {
        ctui_buf_printf(&body, "\n... and %d more", new->fresh - new->ntitles);
      }

      ctui_wm_tray_notify(&watch->tray, "application-rss+xml", summary, body.s,
                          NULL, new->url);
      free(body.s);
    }
  }

  else {
    int total = 0;
    CTUI_BUF body = {0};

    for (int i = 0; i < watch->nnews; i++) {
      total += watch->news[i].fresh;
      if (i < 8) {
        ctui_buf_printf(&body, "%s%s: %d", i ? "\n" : "", watch->news[i].label,
                        watch->news[i].fresh);
      }
    }

    if (watch->nnews > 8) {
      ctui_buf_printf(&body, "\n... and %d more feeds", watch->nnews - 8);
    }

    char summary[128];
    snprintf(summary, sizeof summary, "%d new items in %d feeds", total,
             watch->nnews);
    ctui_wm_tray_notify(&watch->tray, "application-rss+xml", summary, body.s,
                        NULL, "");
    free(body.s);
  }

  for (int i = 0; i < watch->nnews; i++) {
    free(watch->news[i].url);
    free(watch->news[i].label);
  }

  free(watch->news);
  watch->news = NULL;
  watch->nnews = 0;
}

/* the round over (every result in, or its time up): told, the fetcher
 * and its threads gone */
static void round_end(WATCH *watch) {
  long long now = now_s();
  for (int k = 0; k < watch->njobs; k++) {
    if (watch->jobs[k].svc) {
      /* a list without an answer in time: a failed sync, backed off */
      snprintf(watch->jobs[k].svc->err, sizeof watch->jobs[k].svc->err,
               "no answer in %d s", ROUND_S);
      list_done(watch, &watch->jobs[k], CTUI_WM_FEEDS_SVC_FAIL);
      k--;
      continue;
    }

    /* no answer in time: not before the next interval */
    int i = ctui_wm_feeds_find(&watch->s, watch->jobs[k].url);
    if (i >= 0) {
      watch->s.feeds[i].next = now + CTUI_WM_FEEDS_EVERY;
    }

    free(watch->jobs[k].url);
  }

  if (watch->njobs) {
    ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - %d feed%s didn't answer in %d s\n",
              watch->njobs, watch->njobs == 1 ? "" : "s", ROUND_S);
  }

  free(watch->jobs);
  watch->jobs = NULL;
  watch->njobs = 0;
  ctui_wm_fetch_free(watch->fx);
  watch->fx = NULL;
  watch->round_end = 0;
  tell_news(watch);
  refresh_item(watch);
  ctui_wm_malloc_trim();
}

static void take_results(WATCH *watch) {
  CTUI_WM_FETCHED fetched;
  while (watch->fx && ctui_wm_fetch_take(watch->fx, &fetched)) {
    took(watch, &fetched);
    ctui_wm_fetched_free(&fetched);
  }

  if (watch->fx && !watch->njobs) {
    round_end(watch);
  }
}

/* --- the reader's (or a shell's) writes --- */

typedef struct {
  WATCH *w;
  int subs, any;
} NOTICED;

static void noticed(const char *name, int in_items, void *ctx) {
  WATCH *watch = ((NOTICED *)ctx)->w;
  NOTICED *notice = ctx;
  int i = ctui_wm_feeds_changed(&watch->s, name, in_items);

  if (i == CTUI_WM_FEEDS_SUBS) {
    notice->subs = 1;
  }

  else if (i == CTUI_WM_FEEDS_LISTS) {
    char err[512];
    if (ctui_wm_feeds_lists_reload(&watch->s, err, sizeof err) != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - %s\n", err);
    }

    notice->any = 1;
  }

  else if (i >= 0) {
    /* its count again */
    ctui_wm_feeds_reload_items(&watch->s, &watch->s.feeds[i]);
    ctui_wm_feeds_shed(&watch->s.feeds[i]);
    notice->any = 1;
  }
}

static void take_notices(WATCH *watch) {
  NOTICED notice = {.w = watch};
  ctui_wm_feeds_notice_read(&watch->notice, noticed, &notice);

  if (notice.subs) {
    char err[512];
    if (ctui_wm_feeds_reload_subs(&watch->s, err, sizeof err) != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - %s\n", err);
    }

    for (int i = 0; i < watch->s.n; i++) {
      ctui_wm_feeds_shed(&watch->s.feeds[i]);
    }

    ctui_wm_malloc_trim();
  }

  if (notice.subs || notice.any) {
    if (total_unread(watch) == 0) {
      watch->attention = 0; /* all read in the reader */
    }

    refresh_item(watch);
  }
}

/* --- the loop --- */

int ctui_wm_feeds_ui_watch(CTUI_WM_APPSHELL *shell) {
  static WATCH state;
  WATCH *watch = &state;

  watch->sh = shell;
  watch->notice.fd = -1;
  /* no terminal, so no ctui_init(): the log (the shell's path) opened here */
  /* warnings and errors: what each check found (a line every few minutes,
   * for weeks) is the tray's to show, not the disk's */
  ctui_log_init(E_WRN | E_ERR);
  sigset_t sigs;
  sigemptyset(&sigs);
  sigaddset(&sigs, SIGTERM);
  sigaddset(&sigs, SIGINT);
  sigaddset(&sigs, SIGHUP);
  /* before the fetcher's threads, so they inherit it */
  pthread_sigmask(SIG_BLOCK, &sigs, NULL);
  int sfd = signalfd(-1, &sigs, SFD_CLOEXEC | SFD_NONBLOCK);

  if (sfd < 0) {
    fprintf(stderr, "ctui-feeds: %s\n", strerror(errno));
    return 1;
  }

  char dir[4096];
  char err[512];

  if (ctui_wm_feeds_dir(dir, sizeof dir) != 0) {
    fprintf(stderr, "ctui-feeds: no $HOME for the state\n");
    return 1;
  }

  CTUI_WM_TRAY *tray = &watch->tray;
  tray->name = WATCH_NAME;
  tray->id = "ctui-feeds";
  tray->title = "Feeds";
  tray->category = "ApplicationStatus";
  tray->ud = watch;
  tray->pixmap = pixmap;
  tray->activate = on_activate;
  tray->secondary = on_secondary;
  tray->menu = on_menu;
  tray->opened = on_opened;
  tray->resumed = on_resumed;
  snprintf(tray->icon, sizeof tray->icon, "application-rss+xml");
  snprintf(tray->tip_title, sizeof tray->tip_title, "Feeds");

  if (ctui_wm_tray_open(tray) != 0) {
    return 1;
  }

  if (ctui_wm_feeds_load(&watch->s, dir, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
    ctui_wm_tray_close(tray);
    return 1;
  }

  for (int i = 0; i < watch->s.n; i++) {
    ctui_wm_feeds_shed(&watch->s.feeds[i]);
  }

  ctui_wm_malloc_trim();
  ctui_wm_feeds_notice_open(&watch->notice, dir);
  ctui_logf(E_INF, "[CTUI_WM:FEEDS] - watching %d feed%s, %d list%s\n",
            watch->s.n, watch->s.n == 1 ? "" : "s", watch->s.nlists,
            watch->s.nlists == 1 ? "" : "s");
  round_start(watch, 0);
  refresh_item(watch);

  while (!watch->quit) {
    long long now = now_s();
    if (watch->check_at && now >= watch->check_at) {
      watch->check_at = 0;
      round_start(watch, 0);
      refresh_item(watch);
    }

    if (watch->fx && watch->round_end && now >= watch->round_end) {
      round_end(watch);
    }

    if (!watch->fx) {
      round_start(watch, 0);
      if (watch->fx) {
        refresh_item(watch);
      }
    }

    /* the next thing to do, in seconds */
    long long in = TICK_MAX_S;
    if (watch->fx) {
      in = watch->round_end - now;
    }

    else {
      for (int i = 0; i < watch->s.n; i++) {
        long long due_in = ctui_wm_feeds_due_in(&watch->s.feeds[i], now);
        if (due_in < in) {
          in = due_in;
        }
      }

      for (int i = 0; i < watch->s.nlists; i++) {
        long long due_in = ctui_wm_feeds_list_due_in(&watch->s.lists[i], now);
        if (due_in < in) {
          in = due_in;
        }
      }
    }

    if (watch->check_at && watch->check_at - now < in) {
      in = watch->check_at - now;
    }

    long timeout = (long)(in < 1 ? 1 : in) * 1000;
    struct pollfd polls[5] = {{sfd, POLLIN, 0}, {watch->notice.fd, POLLIN, 0}};
    int piece_count = 2;
    int fx_at = -1;

    if (watch->fx) {
      fx_at = piece_count;
      polls[piece_count++] =
          (struct pollfd){ctui_wm_fetch_fd(watch->fx), POLLIN, 0};
    }

    piece_count += ctui_wm_tray_prepare(tray, &polls[piece_count], &timeout);
    int ready = poll(polls, (nfds_t)piece_count,
                     timeout > INT32_MAX ? -1 : (int)timeout);

    if (ready < 0 && errno != EINTR) {
      break;
    }

    if (polls[0].revents) {
      struct signalfd_siginfo info;
      while (read(sfd, &info, sizeof info) == sizeof info) {
        watch->quit = 1;
      }
    }

    if (polls[1].revents) {
      take_notices(watch);
    }

    if (fx_at >= 0 && polls[fx_at].revents) {
      take_results(watch);
    }

    ctui_wm_tray_dispatch(tray);
  }

  if (watch->fx) {
    round_end(watch);
  }

  ctui_wm_tray_close(tray);
  ctui_wm_feeds_notice_close(&watch->notice);
  ctui_wm_feeds_free(&watch->s);
  close(sfd);
  ctui_logf(E_INF, "[CTUI_WM:FEEDS] - watch ended\n");

  return 0;
}
