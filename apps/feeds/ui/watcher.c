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

static int total_unread(WATCH *w) {
  int n = 0;
  for (int i = 0; i < w->s.n; i++) {
    n += w->s.feeds[i].unread;
  }
  return n;
}

static int failing(WATCH *w) {
  int n = 0;
  for (int i = 0; i < w->s.n; i++) {
    n += w->s.feeds[i].err[0] != '\0';
  }
  return n;
}

static int folder_unread(WATCH *w, const char *folder) {
  int n = 0;
  for (int i = 0; i < w->s.n; i++) {
    if (!strcmp(w->s.feeds[i].folder, folder)) {
      n += w->s.feeds[i].unread;
    }
  }
  return n;
}

/* an orange rounded square, the feed sign on it in white: a dot, two
 * rings' quarters around the bottom-left corner */
static void pixmap(CTUI_WM_TRAY *t, unsigned char *px, int size) {
  WATCH *w = t->ud;
  int unread = total_unread(w) > 0;
  int m = size / 11, r = size / 5;
  for (int y = m; y < size - m; y++) {
    for (int x = m; x < size - m; x++) {
      /* the corners rounded */
      int cx = x < m + r ? m + r : x > size - m - 1 - r ? size - m - 1 - r : x;
      int cy = y < m + r ? m + r : y > size - m - 1 - r ? size - m - 1 - r : y;
      if ((x - cx) * (x - cx) + (y - cy) * (y - cy) > r * r) {
        continue;
      }
      unsigned char *p = px + ((size_t)y * (size_t)size + (size_t)x) * 4;
      /* the sign, from the bottom-left corner of the inner square */
      int ox = m + size / 5, oy = size - m - 1 - size / 5;
      int dx = x - ox, dy = oy - y;
      int d2 = dx * dx + dy * dy, u = size / 11 + 1;
      int s = size - 2 * m - 2 * (size / 5);
      int dot = d2 <= u * u;
      int ring =
          dx >= 0 && dy >= 0 &&
          ((d2 >= (s / 2) * (s / 2) && d2 <= (s / 2 + u) * (s / 2 + u)) ||
           (d2 >= s * s && d2 <= (s + u) * (s + u)));
      p[0] = 0xFF;
      if (dot || ring) {
        p[1] = p[2] = p[3] = 0xFF;
      } else if (unread) {
        p[1] = 0xF0;
        p[2] = 0x80;
        p[3] = 0x20;
      } else {
        p[1] = p[2] = p[3] = 0x90;
      }
    }
  }
}

static void refresh_item(WATCH *w) {
  CTUI_WM_TRAY *t = &w->tray;
  int unread = total_unread(w), bad = failing(w);
  snprintf(t->status, sizeof t->status, "%s",
           w->attention ? "NeedsAttention"
           : unread     ? "Active"
                        : "Passive");
  /* the tooltip */
  size_t at = 0;
  t->tip[0] = '\0';
#define TIP(...)                                                               \
  do {                                                                         \
    int w_ = snprintf(t->tip + at, sizeof t->tip - at, __VA_ARGS__);           \
    if (w_ > 0 && (size_t)w_ < sizeof t->tip - at) {                           \
      at += (size_t)w_;                                                        \
    }                                                                          \
  } while (0)
  if (!w->s.n) {
    TIP("no feeds yet: ctui-feeds add URL");
  } else {
    TIP("%d unread in %d feed%s", unread, w->s.n, w->s.n == 1 ? "" : "s");
  }
  if (bad) {
    TIP("\n%d failing", bad);
  }
  if (w->fx) {
    TIP("\nchecking now");
  } else if (w->s.n) {
    long long soon = -1, now = now_s();
    for (int i = 0; i < w->s.n; i++) {
      long long in = ctui_wm_feeds_due_in(&w->s.feeds[i], now);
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
  int k = 0;
  CTUI_WM_TRAY_ENTRY *e = &w->menu[k++];
  *e = (CTUI_WM_TRAY_ENTRY){.id = ID_ALL, .icon = "application-rss+xml"};
  snprintf(e->label, sizeof e->label, "All: %d unread", unread);
  w->nfolders = 0;
  for (int i = 0; i < w->s.n && w->nfolders < MAX_FOLDERS; i++) {
    const char *fo = w->s.feeds[i].folder;
    int seen = !fo[0];
    for (int j = 0; j < w->nfolders && !seen; j++) {
      seen = !strcmp(w->folders[j], fo);
    }
    if (seen) {
      continue;
    }
    w->folders[w->nfolders++] = fo;
    e = &w->menu[k++];
    *e = (CTUI_WM_TRAY_ENTRY){.id = w->nfolders, .icon = "folder"};
    snprintf(e->label, sizeof e->label, "%s: %d unread", fo,
             folder_unread(w, fo));
  }
  if (bad) {
    e = &w->menu[k++];
    *e = (CTUI_WM_TRAY_ENTRY){.id = ID_FAILING, .icon = "dialog-warning"};
    snprintf(e->label, sizeof e->label, "%d feed%s failing", bad,
             bad == 1 ? "" : "s");
  }
  w->menu[k++] = (CTUI_WM_TRAY_ENTRY){.id = CTUI_WM_TRAY_SEP};
  w->menu[k++] = (CTUI_WM_TRAY_ENTRY){
      .id = ID_OPEN, .label = "Open ctui-feeds", .icon = "application-rss+xml"};
  e = &w->menu[k++];
  *e = (CTUI_WM_TRAY_ENTRY){
      .id = ID_REFRESH, .icon = "view-refresh", .disabled = w->fx != NULL};
  snprintf(e->label, sizeof e->label, "%s", w->fx ? "Checking…" : "Check now");
  w->menu[k++] = (CTUI_WM_TRAY_ENTRY){
      .id = ID_QUIT, .label = "Quit", .icon = "application-exit"};
  t->entries = w->menu;
  t->nentries = k;
  ctui_wm_tray_update(t);
}

/* the reader, on a folder or a feed (NULL, NULL: all) */
static void open_reader(WATCH *w, const char *folder, const char *feed) {
  char self[4096], arg[4200];
  char *argv[3] = {(char *)ctui_wm_tray_self(self, sizeof self, "ctui-feeds"),
                   NULL, NULL};
  if (folder || feed) {
    snprintf(arg, sizeof arg, "--%s=%s", folder ? "folder" : "feed",
             folder ? folder : feed);
    argv[1] = arg;
  }
  ctui_wm_tray_launch(w->sh, argv);
}

/* --- a round of fetches --- */

static void round_start(WATCH *w, int all);

static void on_activate(CTUI_WM_TRAY *t) {
  WATCH *w = t->ud;
  w->attention = 0;
  refresh_item(w);
  open_reader(w, NULL, NULL);
}

static void on_secondary(CTUI_WM_TRAY *t) {
  WATCH *w = t->ud;
  w->attention = 0;
  round_start(w, 1);
  refresh_item(w);
}

static void on_menu(CTUI_WM_TRAY *t, int id) {
  WATCH *w = t->ud;
  if (id >= 1 && id <= w->nfolders) {
    char folder[256];
    snprintf(folder, sizeof folder, "%s", w->folders[id - 1]);
    open_reader(w, folder, NULL);
  } else if (id == ID_ALL || id == ID_OPEN || id == ID_FAILING) {
    w->attention = 0;
    refresh_item(w);
    open_reader(w, NULL, NULL);
  } else if (id == ID_REFRESH) {
    round_start(w, 1);
    refresh_item(w);
  } else if (id == ID_QUIT) {
    w->quit = 1;
  }
}

static void on_opened(CTUI_WM_TRAY *t, const char *tag) {
  WATCH *w = t->ud;
  w->attention = 0;
  refresh_item(w);
  open_reader(w, NULL, tag[0] ? tag : NULL);
}

static void on_resumed(CTUI_WM_TRAY *t) {
  WATCH *w = t->ud;
  w->check_at = now_s() + RESUMED_S;
}

static int in_flight(WATCH *w, const char *url) {
  for (int k = 0; k < w->njobs; k++) {
    if (!strcmp(w->jobs[k].url, url)) {
      return 1;
    }
  }
  return 0;
}

/* a list's key in jobs: "service kind account" */
static void list_key(const CTUI_WM_FEEDS_LIST *l, char *out, size_t cap) {
  snprintf(out, cap, "%s %s %s", l->service, l->kind, l->account);
}

static int list_by_key(WATCH *w, const char *key) {
  char k[600];
  for (int i = 0; i < w->s.nlists; i++) {
    list_key(&w->s.lists[i], k, sizeof k);
    if (!strcmp(k, key)) {
      return i;
    }
  }
  return -1;
}

static int fx_ready(WATCH *w, long long now) {
  if (!w->fx) {
    w->fx = ctui_wm_feeds_fetcher(ctui_wm_feeds_net());
    if (!w->fx) {
      return 0;
    }
    w->round_end = now + ROUND_S;
  }
  return 1;
}

static JOB *job_add(WATCH *w, const char *url) {
  JOB *j = realloc(w->jobs, (size_t)(w->njobs + 1) * sizeof *j);
  if (!j) {
    return NULL;
  }
  w->jobs = j;
  j = &w->jobs[w->njobs];
  memset(j, 0, sizeof *j);
  j->url = strdup(url);
  return j->url ? j : NULL;
}

static void list_done(WATCH *w, JOB *j, int rc);

/* list i's sync begun: its first fetch asked for (or done at once) */
static void list_start(WATCH *w, int i) {
  char key[600];
  list_key(&w->s.lists[i], key, sizeof key);
  const CTUI_WM_FEEDS_SVC *svc = ctui_wm_feeds_svc_find(w->s.lists[i].service);
  JOB *j = job_add(w, key);
  if (!j) {
    return;
  }
  j->svc = calloc(1, sizeof *j->svc);
  if (!j->svc) {
    free(j->url);
    return;
  }
  w->njobs++;
  int rc = CTUI_WM_FEEDS_SVC_FAIL;
  if (!svc) {
    snprintf(j->svc->err, sizeof j->svc->err, "no service \"%s\" here",
             w->s.lists[i].service);
  } else if (ctui_wm_feeds_svc_begin(j->svc, svc, w->s.lists[i].kind,
                                     w->s.lists[i].account, &w->s.memo) == 0) {
    rc = ctui_wm_feeds_svc_step(j->svc, NULL);
  }
  if (rc == CTUI_WM_FEEDS_SVC_FETCH &&
      (j->id = ctui_wm_feeds_svc_ask(w->fx, j->svc, NULL))) {
    return;
  }
  list_done(w, j, rc);
}

/* what's due (all: every feed and list) asked for; the fetcher made for
 * the round */
static void round_start(WATCH *w, int all) {
  long long now = now_s();
  for (int i = 0; i < w->s.nlists; i++) {
    char key[600];
    list_key(&w->s.lists[i], key, sizeof key);
    if ((!all && ctui_wm_feeds_list_due_in(&w->s.lists[i], now) > 0) ||
        in_flight(w, key) || !fx_ready(w, now)) {
      continue;
    }
    list_start(w, i);
  }
  for (int i = 0; i < w->s.n; i++) {
    CTUI_WM_FEEDS_FEED *f = &w->s.feeds[i];
    if ((!all && ctui_wm_feeds_due_in(f, now) > 0) || in_flight(w, f->url)) {
      continue;
    }
    if (!fx_ready(w, now)) {
      return;
    }
    JOB *j = job_add(w, f->url);
    if (!j) {
      break;
    }
    j->id = ctui_wm_feeds_ask(w->fx, f->url, NULL);
    if (!j->id) {
      free(j->url);
      break;
    }
    w->njobs++;
  }
  if (w->njobs) {
    int lists = 0;
    for (int k = 0; k < w->njobs; k++) {
      lists += w->jobs[k].svc != NULL;
    }
    ctui_logf(E_INF,
              "[CTUI_WM:FEEDS] - checking %d feed%s, syncing %d list%s\n",
              w->njobs - lists, w->njobs - lists == 1 ? "" : "s", lists,
              lists == 1 ? "" : "s");
  }
}

/* feed f's news this round noted: its new items' titles */
static void note_news(WATCH *w, const CTUI_WM_FEEDS_FEED *f, int fresh,
                      long long now) {
  NEWS *n = realloc(w->news, (size_t)(w->nnews + 1) * sizeof *n);
  if (!n) {
    return;
  }
  w->news = n;
  n = &w->news[w->nnews];
  memset(n, 0, sizeof *n);
  n->url = strdup(f->url);
  n->label = strdup(ctui_wm_feeds_label(f));
  if (!n->url || !n->label) {
    free(n->url);
    free(n->label);
    return;
  }
  n->fresh = fresh;
  for (int k = 0; k < f->nitems && n->ntitles < 3; k++) {
    const CTUI_WM_FEEDS_ITEM *it = &f->items[k];
    if (it->seen == now && !(it->flags & CTUI_WM_FEEDS_READ)) {
      snprintf(n->titles[n->ntitles++], sizeof n->titles[0], "%s",
               it->title && it->title[0] ? it->title : "(untitled)");
    }
  }
  w->nnews++;
}

/* a list's sync over (rc: DONE or FAIL): applied, new follows subscribed
 * and told; the job gone */
static void list_done(WATCH *w, JOB *j, int rc) {
  JOB job = *j;
  *j = w->jobs[--w->njobs];
  int i = list_by_key(w, job.url);
  if (i >= 0) {
    char label[512], err[512];
    ctui_wm_feeds_list_label(&w->s.lists[i], label, sizeof label);
    CTUI_BUF names = {0};
    int ok = rc == CTUI_WM_FEEDS_SVC_DONE;
    int added = ctui_wm_feeds_list_synced(
        &w->s, i, job.svc->follows, job.svc->nfollows, ok ? NULL : job.svc->err,
        now_s(), &names, err, sizeof err);
    if (added < 0) {
      ctui_logf(E_INF, "[CTUI_WM:FEEDS] - %s: %s\n", label, err);
    } else if (added > 0) {
      char summary[600];
      snprintf(summary, sizeof summary, "%d new follow%s: %s", added,
               added == 1 ? "" : "s", label);
      ctui_wm_tray_notify(&w->tray, "application-rss+xml", summary, names.s,
                          NULL, "");
      ctui_logf(E_INF, "[CTUI_WM:FEEDS] - %s: %d subscribed\n", label, added);
      /* their feeds: none of their items yet, due at once */
      for (int f = 0; f < w->s.n; f++) {
        ctui_wm_feeds_shed(&w->s.feeds[f]);
      }
      round_start(w, 0);
    }
    free(names.s);
  }
  ctui_wm_feeds_svc_job_free(job.svc);
  free(job.svc);
  free(job.url);
}

static void took(WATCH *w, const CTUI_WM_FETCHED *r) {
  int k = 0;
  while (k < w->njobs && w->jobs[k].id != r->id) {
    k++;
  }
  if (k == w->njobs) {
    return;
  }
  if (w->jobs[k].svc) {
    JOB *j = &w->jobs[k];
    int rc = ctui_wm_feeds_svc_step(j->svc, r);
    if (rc == CTUI_WM_FEEDS_SVC_FETCH &&
        (j->id = ctui_wm_feeds_svc_ask(w->fx, j->svc, NULL))) {
      return;
    }
    list_done(w, j,
              rc == CTUI_WM_FEEDS_SVC_FETCH ? CTUI_WM_FEEDS_SVC_FAIL : rc);
    return;
  }
  char *url = w->jobs[k].url;
  w->jobs[k] = w->jobs[--w->njobs];
  int i = ctui_wm_feeds_find(&w->s, url);
  free(url);
  if (i < 0) {
    return; /* unsubscribed meanwhile */
  }
  CTUI_WM_FEEDS_FEED *f = &w->s.feeds[i];
  /* its items back for the merge (what's new is what they don't have) */
  ctui_wm_feeds_reload_items(&w->s, f);
  int first = !f->checked;
  long long now = now_s();
  int fresh = ctui_wm_feeds_took(&w->s, f, r, now);
  if (fresh > 0 && !first) {
    note_news(w, f, fresh, now);
  }
  if (fresh < 0) {
    char span[32];
    ctui_logf(
        E_INF, "[CTUI_WM:FEEDS] - %s: %s (again in %s)\n",
        ctui_wm_feeds_label(f), f->err,
        ctui_wm_feeds_rd_span(ctui_wm_feeds_due_in(f, now), span, sizeof span));
  }
  ctui_wm_feeds_shed(f);
}

static void tell_news(WATCH *w) {
  if (!w->nnews) {
    return;
  }
  w->attention = 1;
  if (w->nnews <= TOLD_ONE) {
    for (int i = 0; i < w->nnews; i++) {
      const NEWS *n = &w->news[i];
      char summary[400];
      snprintf(summary, sizeof summary, "%d new: %s", n->fresh, n->label);
      CTUI_BUF body = {0};
      for (int k = 0; k < n->ntitles; k++) {
        ctui_buf_printf(&body, "%s%s", k ? "\n" : "", n->titles[k]);
      }
      if (n->fresh > n->ntitles) {
        ctui_buf_printf(&body, "\n... and %d more", n->fresh - n->ntitles);
      }
      ctui_wm_tray_notify(&w->tray, "application-rss+xml", summary, body.s,
                          NULL, n->url);
      free(body.s);
    }
  } else {
    int total = 0;
    CTUI_BUF body = {0};
    for (int i = 0; i < w->nnews; i++) {
      total += w->news[i].fresh;
      if (i < 8) {
        ctui_buf_printf(&body, "%s%s: %d", i ? "\n" : "", w->news[i].label,
                        w->news[i].fresh);
      }
    }
    if (w->nnews > 8) {
      ctui_buf_printf(&body, "\n... and %d more feeds", w->nnews - 8);
    }
    char summary[128];
    snprintf(summary, sizeof summary, "%d new items in %d feeds", total,
             w->nnews);
    ctui_wm_tray_notify(&w->tray, "application-rss+xml", summary, body.s, NULL,
                        "");
    free(body.s);
  }
  for (int i = 0; i < w->nnews; i++) {
    free(w->news[i].url);
    free(w->news[i].label);
  }
  free(w->news);
  w->news = NULL;
  w->nnews = 0;
}

/* the round over (every result in, or its time up): told, the fetcher
 * and its threads gone */
static void round_end(WATCH *w) {
  long long now = now_s();
  for (int k = 0; k < w->njobs; k++) {
    if (w->jobs[k].svc) {
      /* a list without an answer in time: a failed sync, backed off */
      snprintf(w->jobs[k].svc->err, sizeof w->jobs[k].svc->err,
               "no answer in %d s", ROUND_S);
      list_done(w, &w->jobs[k], CTUI_WM_FEEDS_SVC_FAIL);
      k--;
      continue;
    }
    /* no answer in time: not before the next interval */
    int i = ctui_wm_feeds_find(&w->s, w->jobs[k].url);
    if (i >= 0) {
      w->s.feeds[i].next = now + CTUI_WM_FEEDS_EVERY;
    }
    free(w->jobs[k].url);
  }
  if (w->njobs) {
    ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - %d feed%s didn't answer in %d s\n",
              w->njobs, w->njobs == 1 ? "" : "s", ROUND_S);
  }
  free(w->jobs);
  w->jobs = NULL;
  w->njobs = 0;
  ctui_wm_fetch_free(w->fx);
  w->fx = NULL;
  w->round_end = 0;
  tell_news(w);
  refresh_item(w);
  ctui_wm_malloc_trim();
}

static void take_results(WATCH *w) {
  CTUI_WM_FETCHED r;
  while (w->fx && ctui_wm_fetch_take(w->fx, &r)) {
    took(w, &r);
    ctui_wm_fetched_free(&r);
  }
  if (w->fx && !w->njobs) {
    round_end(w);
  }
}

/* --- the reader's (or a shell's) writes --- */

typedef struct {
  WATCH *w;
  int subs, any;
} NOTICED;

static void noticed(const char *name, int in_items, void *ud) {
  WATCH *w = ((NOTICED *)ud)->w;
  NOTICED *n = ud;
  int i = ctui_wm_feeds_changed(&w->s, name, in_items);
  if (i == CTUI_WM_FEEDS_SUBS) {
    n->subs = 1;
  } else if (i == CTUI_WM_FEEDS_LISTS) {
    char err[512];
    if (ctui_wm_feeds_lists_reload(&w->s, err, sizeof err) != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - %s\n", err);
    }
    n->any = 1;
  } else if (i >= 0) {
    /* its count again */
    ctui_wm_feeds_reload_items(&w->s, &w->s.feeds[i]);
    ctui_wm_feeds_shed(&w->s.feeds[i]);
    n->any = 1;
  }
}

static void take_notices(WATCH *w) {
  NOTICED n = {.w = w};
  ctui_wm_feeds_notice_read(&w->notice, noticed, &n);
  if (n.subs) {
    char err[512];
    if (ctui_wm_feeds_reload_subs(&w->s, err, sizeof err) != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - %s\n", err);
    }
    for (int i = 0; i < w->s.n; i++) {
      ctui_wm_feeds_shed(&w->s.feeds[i]);
    }
    ctui_wm_malloc_trim();
  }
  if (n.subs || n.any) {
    if (total_unread(w) == 0) {
      w->attention = 0; /* all read in the reader */
    }
    refresh_item(w);
  }
}

/* --- the loop --- */

int ctui_wm_feeds_ui_watch(CTUI_WM_APPSHELL *sh) {
  static WATCH state;
  WATCH *w = &state;
  w->sh = sh;
  w->notice.fd = -1;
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
  char dir[4096], err[512];
  if (ctui_wm_feeds_dir(dir, sizeof dir) != 0) {
    fprintf(stderr, "ctui-feeds: no $HOME for the state\n");
    return 1;
  }
  CTUI_WM_TRAY *t = &w->tray;
  t->name = WATCH_NAME;
  t->id = "ctui-feeds";
  t->title = "Feeds";
  t->category = "ApplicationStatus";
  t->ud = w;
  t->pixmap = pixmap;
  t->activate = on_activate;
  t->secondary = on_secondary;
  t->menu = on_menu;
  t->opened = on_opened;
  t->resumed = on_resumed;
  snprintf(t->icon, sizeof t->icon, "application-rss+xml");
  snprintf(t->tip_title, sizeof t->tip_title, "Feeds");
  if (ctui_wm_tray_open(t) != 0) {
    return 1;
  }
  if (ctui_wm_feeds_load(&w->s, dir, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
    ctui_wm_tray_close(t);
    return 1;
  }
  for (int i = 0; i < w->s.n; i++) {
    ctui_wm_feeds_shed(&w->s.feeds[i]);
  }
  ctui_wm_malloc_trim();
  ctui_wm_feeds_notice_open(&w->notice, dir);
  ctui_logf(E_INF, "[CTUI_WM:FEEDS] - watching %d feed%s, %d list%s\n", w->s.n,
            w->s.n == 1 ? "" : "s", w->s.nlists, w->s.nlists == 1 ? "" : "s");
  round_start(w, 0);
  refresh_item(w);

  while (!w->quit) {
    long long now = now_s();
    if (w->check_at && now >= w->check_at) {
      w->check_at = 0;
      round_start(w, 0);
      refresh_item(w);
    }
    if (w->fx && w->round_end && now >= w->round_end) {
      round_end(w);
    }
    if (!w->fx) {
      round_start(w, 0);
      if (w->fx) {
        refresh_item(w);
      }
    }
    /* the next thing to do, in seconds */
    long long in = TICK_MAX_S;
    if (w->fx) {
      in = w->round_end - now;
    } else {
      for (int i = 0; i < w->s.n; i++) {
        long long d = ctui_wm_feeds_due_in(&w->s.feeds[i], now);
        if (d < in) {
          in = d;
        }
      }
      for (int i = 0; i < w->s.nlists; i++) {
        long long d = ctui_wm_feeds_list_due_in(&w->s.lists[i], now);
        if (d < in) {
          in = d;
        }
      }
    }
    if (w->check_at && w->check_at - now < in) {
      in = w->check_at - now;
    }
    long timeout = (long)(in < 1 ? 1 : in) * 1000;
    struct pollfd p[5] = {{sfd, POLLIN, 0}, {w->notice.fd, POLLIN, 0}};
    int np = 2, fx_at = -1;
    if (w->fx) {
      fx_at = np;
      p[np++] = (struct pollfd){ctui_wm_fetch_fd(w->fx), POLLIN, 0};
    }
    np += ctui_wm_tray_prepare(t, &p[np], &timeout);
    int r = poll(p, (nfds_t)np, timeout > INT32_MAX ? -1 : (int)timeout);
    if (r < 0 && errno != EINTR) {
      break;
    }
    if (p[0].revents) {
      struct signalfd_siginfo si;
      while (read(sfd, &si, sizeof si) == sizeof si) {
        w->quit = 1;
      }
    }
    if (p[1].revents) {
      take_notices(w);
    }
    if (fx_at >= 0 && p[fx_at].revents) {
      take_results(w);
    }
    ctui_wm_tray_dispatch(t);
  }
  if (w->fx) {
    round_end(w);
  }
  ctui_wm_tray_close(t);
  ctui_wm_feeds_notice_close(&w->notice);
  ctui_wm_feeds_free(&w->s);
  close(sfd);
  ctui_logf(E_INF, "[CTUI_WM:FEEDS] - watch ended\n");
  return 0;
}
