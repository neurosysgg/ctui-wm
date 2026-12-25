/* ctui-feeds (PLAN.md "Integrations", i2): RSS, Atom and JSON Feed
 * subscriptions. `ctui-feeds` reads them (the reader:
 * ui/feeds_internal.h); the words below manage them from a shell. */
#define _POSIX_C_SOURCE 200809L

#include "lists.h"
#include "refresh.h"
#include "store.h"
#include "svc.h"

#include "ui/feeds_internal.h"

#include "app/appshell.h"
#include "http.h"
#include "net.h"

#include "ctui.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const CTUI_WM_NET_OPS NET = {.http = cserve_net_http,
                                    .header = cserve_http_reply_header,
                                    .http_stream = cserve_net_http_stream};

const CTUI_WM_NET_OPS *ctui_wm_feeds_net(void) { return &NET; }

static void usage(FILE *file) {
  fprintf(file,
          "usage: ctui-feeds [WORD] [--folder=NAME] [--feed=URL]\n"
          "  (none)            read the feeds (--folder/--feed: shown "
          "first)\n"
          "  watch             check them in the background: a tray item, "
          "notifications\n"
          "  list              the subscriptions: unread, last check\n"
          "  add URL|PAGE|@user@host   subscribe (a page's own feed is "
          "found)\n"
          "  remove URL        unsubscribe\n"
          "  refresh           fetch every feed now\n"
          "  import FILE.opml  subscribe to an OPML file's feeds\n"
          "  import subscriptions.csv   keep YouTube's subscriptions "
          "(Google\n"
          "                    Takeout's file; a new export saved over "
          "it syncs)\n"
          "  export [FILE]     the subscriptions as OPML (stdout without "
          "FILE)\n"
          "  follow SERVICE LIST ACCOUNT   keep a service's list "
          "subscribed\n"
          "                    (--folder=NAME: where its feeds go)\n"
          "  unfollow SERVICE LIST ACCOUNT stop keeping it (its feeds "
          "stay)\n"
          "  lists             the lists kept, and the services' lists\n"
          "  sync              sync every list now\n");
}

static int load(CTUI_WM_FEEDS *feeds) {
  char dir[4096];
  char err[512];

  if (ctui_wm_feeds_dir(dir, sizeof dir) != 0) {
    fprintf(stderr, "ctui-feeds: no $HOME for the state\n");
    return -1;
  }

  if (ctui_wm_feeds_load(feeds, dir, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
    return -1;
  }

  return 0;
}

static CTUI_WM_FETCH *fetcher(void) {
  CTUI_WM_FETCH *fetch = ctui_wm_feeds_fetcher(&NET);
  if (!fetch) {
    fprintf(stderr, "ctui-feeds: can't start fetching\n");
  }

  return fetch;
}

static void ago(long long when, char *out, size_t cap) {
  long long delta = (long long)time(NULL) - when;
  if (!when) {
    snprintf(out, cap, "never");
  }

  else if (delta < 90) {
    snprintf(out, cap, "just now");
  }

  else if (delta < 5400) {
    snprintf(out, cap, "%lld min ago", delta / 60);
  }

  else if (delta < 48 * 3600) {
    snprintf(out, cap, "%lld h ago", delta / 3600);
  }

  else {
    snprintf(out, cap, "%lld days ago", delta / 86400);
  }
}

static int list(void) {
  CTUI_WM_FEEDS feeds;
  if (load(&feeds) != 0) {
    return 1;
  }

  for (int i = 0; i < feeds.n; i++) {
    const CTUI_WM_FEEDS_FEED *feed = &feeds.feeds[i];
    char when[32];

    ago(feed->checked, when, sizeof when);
    printf("%s%s%s\n  %s\n  %d unread of %d, checked %s%s%s\n",
           feed->folder[0] ? feed->folder : "", feed->folder[0] ? " / " : "",
           ctui_wm_feeds_label(feed), feed->url, feed->unread, feed->nitems,
           when, feed->err[0] ? ": " : "", feed->err);
  }

  if (!feeds.n) {
    printf("no feeds yet: ctui-feeds add URL\n");
  }

  ctui_wm_feeds_free(&feeds);
  return 0;
}

static int add(const char *what, const char *folder) {
  CTUI_WM_FEEDS feeds;
  if (load(&feeds) != 0) {
    return 1;
  }

  CTUI_WM_FETCH *fetch = fetcher();
  if (!fetch) {
    ctui_wm_feeds_free(&feeds);
    return 1;
  }

  char err[512];
  int i = ctui_wm_feeds_add_now(&feeds, fetch, what, folder, err, sizeof err);

  if (i >= 0) {
    printf("%s: %d item%s\n  %s\n", ctui_wm_feeds_label(&feeds.feeds[i]),
           feeds.feeds[i].nitems, feeds.feeds[i].nitems == 1 ? "" : "s",
           feeds.feeds[i].url);
  }

  else {
    fprintf(stderr, "ctui-feeds: %s\n", err);
  }

  ctui_wm_fetch_free(fetch);
  ctui_wm_feeds_free(&feeds);
  return i >= 0 ? 0 : 1;
}

static int remove_one(const char *url) {
  CTUI_WM_FEEDS feeds;
  if (load(&feeds) != 0) {
    return 1;
  }

  char err[512];
  int i = ctui_wm_feeds_find(&feeds, url);
  int rc = i >= 0 ? ctui_wm_feeds_remove(&feeds, i, err, sizeof err)
                  : (snprintf(err, sizeof err, "not subscribed: %s", url), -1);

  if (rc != 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
  }

  ctui_wm_feeds_free(&feeds);
  return rc ? 1 : 0;
}

static int refresh(void) {
  CTUI_WM_FEEDS feeds;
  if (load(&feeds) != 0) {
    return 1;
  }

  CTUI_WM_FETCH *fetch = fetcher();
  if (!fetch) {
    ctui_wm_feeds_free(&feeds);
    return 1;
  }

  unsigned *ids = calloc((size_t)(feeds.n ? feeds.n : 1), sizeof *ids);
  int left = 0;
  int failed = 0;

  for (int i = 0; ids && i < feeds.n; i++) {
    ids[i] = ctui_wm_feeds_ask(fetch, feeds.feeds[i].url, NULL);
    left += ids[i] != 0;
  }

  while (left > 0) {
    struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};
    if (poll(&poll_fd, 1, 45000) <= 0) {
      fprintf(stderr, "ctui-feeds: %d feed%s didn't answer\n", left,
              left == 1 ? "" : "s");
      failed += left;
      break;
    }

    CTUI_WM_FETCHED fetched;
    while (ctui_wm_fetch_take(fetch, &fetched)) {
      for (int i = 0; i < feeds.n; i++) {
        if (ids[i] != fetched.id) {
          continue;
        }

        CTUI_WM_FEEDS_FEED *feed = &feeds.feeds[i];
        int fresh =
            ctui_wm_feeds_took(&feeds, feed, &fetched, (long long)time(NULL));

        if (fresh < 0) {
          failed++;
          printf("%s: %s\n", ctui_wm_feeds_label(feed), feed->err);
        }

        else {
          printf("%s: %d new%s%s\n", ctui_wm_feeds_label(feed), fresh,
                 feed->err[0] ? ", " : "", feed->err);
        }

        ids[i] = 0;
        left--;
      }

      ctui_wm_fetched_free(&fetched);
    }
  }

  free(ids);
  ctui_wm_fetch_free(fetch);
  ctui_wm_feeds_free(&feeds);

  return failed ? 1 : 0;
}

static int follow(const char *service, const char *kind, const char *account,
                  const char *folder);

/* not an OPML file: YouTube's subscriptions from Takeout, a CSV */
static int csv(const char *text, size_t len) {
  size_t i = len >= 3 && !memcmp(text, "\xef\xbb\xbf", 3) ? 3 : 0;
  while (i < len && strchr(" \t\r\n", text[i])) {
    i++;
  }

  return i < len && text[i] != '<';
}

static int import(const char *path, const char *folder) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    perror(path);
    return 1;
  }

  CTUI_BUF buf = {0};
  char chunk[65536];
  size_t size;

  while ((size = fread(chunk, 1, sizeof chunk, file)) > 0) {
    ctui_buf_add(&buf, chunk, size);
    if (size < sizeof chunk) {
      break;
    }
  }

  fclose(file);
  if (csv(buf.s ? buf.s : "", buf.len)) {
    free(buf.s);
    return follow("youtube", "subscriptions", path,
                  folder ? folder : "YouTube");
  }

  CTUI_WM_FEEDS feeds;
  if (load(&feeds) != 0) {
    free(buf.s);
    return 1;
  }

  char err[512];
  int added = ctui_wm_feeds_opml_import(&feeds, buf.s ? buf.s : "", buf.len,
                                        err, sizeof err);

  free(buf.s);
  if (added < 0) {
    fprintf(stderr, "ctui-feeds: %s: %s\n", path, err);
  }

  else {
    printf("%d feed%s added (%d in all); ctui-feeds refresh fetches them\n",
           added, added == 1 ? "" : "s", feeds.n);
  }

  ctui_wm_feeds_free(&feeds);
  return added < 0;
}

static int export(const char *path) {
  CTUI_WM_FEEDS feeds;
  if (load(&feeds) != 0) {
    return 1;
  }

  char *doc;
  int rc = ctui_wm_feeds_opml_export(&feeds, &doc);

  ctui_wm_feeds_free(&feeds);
  if (rc != 0) {
    fprintf(stderr, "ctui-feeds: out of memory\n");
    return 1;
  }

  FILE *file = path ? fopen(path, "w") : stdout;
  if (!file) {
    perror(path);
    free(doc);
    return 1;
  }

  fputs(doc, file);
  free(doc);

  if (path && fclose(file) != 0) {
    perror(path);
    return 1;
  }

  return 0;
}

static void list_line(const CTUI_WM_FEEDS_LIST *list) {
  char label[512];
  char when[32];

  ctui_wm_feeds_list_label(list, label, sizeof label);
  ago(list->synced, when, sizeof when);
  printf("%s\n  into %s%s%s, synced %s: %d followed, %d gone, %d dismissed%s%s"
         "\n",
         label, list->folder[0] ? "\"" : "",
         list->folder[0] ? list->folder : "no folder",
         list->folder[0] ? "\"" : "", when,
         ctui_wm_feeds_list_count(list, CTUI_WM_FEEDS_FOLLOWED),
         ctui_wm_feeds_list_count(list, CTUI_WM_FEEDS_GONE),
         ctui_wm_feeds_list_count(list, CTUI_WM_FEEDS_DISMISSED),
         list->err[0] ? "\n  last sync failed: " : "", list->err);

  for (int k = 0; k < list->nm; k++) {
    if (list->m[k].state == CTUI_WM_FEEDS_GONE) {
      printf("  no longer followed: %s (%s)\n", list->m[k].title,
             list->m[k].url);
    }
  }
}

static int lists(void) {
  CTUI_WM_FEEDS feeds;
  if (load(&feeds) != 0) {
    return 1;
  }

  for (int i = 0; i < feeds.nlists; i++) {
    list_line(&feeds.lists[i]);
  }

  if (!feeds.nlists) {
    printf("no lists kept yet\n");
  }

  int count;
  const CTUI_WM_FEEDS_SVC *const *svcs = ctui_wm_feeds_svcs(&count);

  printf("\nthe services' lists (ctui-feeds follow SERVICE LIST ACCOUNT):\n");
  for (int i = 0; i < count; i++) {
    for (int k = 0; k < svcs[i]->nkinds; k++) {
      printf("  %s %-10s %s\n", svcs[i]->name, svcs[i]->kinds[k].name,
             svcs[i]->kinds[k].title);
    }

    printf("  %*s ACCOUNT: %s\n", (int)strlen(svcs[i]->name) + 11, "",
           svcs[i]->account);
  }

  ctui_wm_feeds_free(&feeds);
  return 0;
}

/* service's kind of list for account, fetched into `job`: 0, or -1 (said) */
static int fetch_list(CTUI_WM_FEEDS *feeds, CTUI_WM_FETCH *fetch,
                      const char *service, const char *kind,
                      const char *account, CTUI_WM_FEEDS_SVC_JOB *job) {
  const CTUI_WM_FEEDS_SVC *feeds_svc = ctui_wm_feeds_svc_find(service);
  if (!feeds_svc) {
    fprintf(stderr,
            "ctui-feeds: no service \"%s\" (ctui-feeds lists names "
            "them)\n",
            service);
    return -1;
  }

  if (ctui_wm_feeds_svc_begin(job, feeds_svc, kind, account, &feeds->memo) !=
          0 ||
      ctui_wm_feeds_svc_run(job, fetch) != CTUI_WM_FEEDS_SVC_DONE) {
    fprintf(stderr, "ctui-feeds: %s\n", job->err);
    ctui_wm_feeds_svc_job_free(job);
    return -1;
  }

  return 0;
}

static int follow(const char *service, const char *kind, const char *account,
                  const char *folder) {
  CTUI_WM_FEEDS feeds;
  if (load(&feeds) != 0) {
    return 1;
  }

  CTUI_WM_FETCH *fetch = fetcher();
  CTUI_WM_FEEDS_SVC_JOB job;

  if (!fetch || fetch_list(&feeds, fetch, service, kind, account, &job) != 0) {
    ctui_wm_fetch_free(fetch);
    ctui_wm_feeds_free(&feeds);
    return 1;
  }

  char dflt[256];
  char err[512];
  snprintf(dflt, sizeof dflt, "%s %s", job.svc->title, job.kind);
  const char *acc = job.account[0] ? job.account : job.in;
  int added = ctui_wm_feeds_list_add(
      &feeds, service, job.kind, acc, folder ? folder : dflt, job.follows,
      job.nfollows, NULL, (long long)time(NULL), err, sizeof err);

  if (added < 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
  }

  else {
    printf("%s %s: %s: %d in the list, %d subscribed into \"%s\"; "
           "ctui-feeds refresh fetches them\n",
           job.svc->title, job.kind, acc, job.nfollows, added,
           folder ? folder : dflt);
  }

  ctui_wm_feeds_svc_job_free(&job);
  ctui_wm_fetch_free(fetch);
  ctui_wm_feeds_free(&feeds);

  return added < 0;
}

static int unfollow(const char *service, const char *kind,
                    const char *account) {
  CTUI_WM_FEEDS feeds;
  if (load(&feeds) != 0) {
    return 1;
  }

  char err[512];
  int i = ctui_wm_feeds_list_find(&feeds, service, kind, account);
  int rc = i >= 0 ? ctui_wm_feeds_list_remove(&feeds, i, err, sizeof err)
                  : (snprintf(err, sizeof err, "no such list kept"), -1);

  if (rc != 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
  }

  else {
    printf("no longer kept; its feeds stay subscribed\n");
  }

  ctui_wm_feeds_free(&feeds);
  return rc != 0;
}

static int sync_all(void) {
  CTUI_WM_FEEDS feeds;
  if (load(&feeds) != 0) {
    return 1;
  }

  CTUI_WM_FETCH *fetch = feeds.nlists ? fetcher() : NULL;
  int failed = 0;

  for (int i = 0; fetch && i < feeds.nlists; i++) {
    CTUI_WM_FEEDS_LIST *list = &feeds.lists[i];
    char label[512];
    char err[512];
    char service[64];
    char kind[64];
    char account[256];

    ctui_wm_feeds_list_label(list, label, sizeof label);
    snprintf(service, sizeof service, "%s", list->service);
    snprintf(kind, sizeof kind, "%s", list->kind);
    snprintf(account, sizeof account, "%s", list->account);
    const CTUI_WM_FEEDS_SVC *feeds_svc = ctui_wm_feeds_svc_find(service);
    CTUI_WM_FEEDS_SVC_JOB job = {0};
    int rc = feeds_svc && ctui_wm_feeds_svc_begin(&job, feeds_svc, kind,
                                                  account, &feeds.memo) == 0
                 ? ctui_wm_feeds_svc_run(&job, fetch)
                 : CTUI_WM_FEEDS_SVC_FAIL;

    if (!feeds_svc) {
      snprintf(job.err, sizeof job.err, "no service \"%s\" here", service);
    }

    CTUI_BUF names = {0};
    int added = ctui_wm_feeds_list_synced(
        &feeds, i, job.follows, job.nfollows,
        rc == CTUI_WM_FEEDS_SVC_DONE ? NULL : job.err, (long long)time(NULL),
        &names, err, sizeof err);

    if (added < 0) {
      failed++;
      printf("%s: %s\n", label, err);
    }

    else {
      i = ctui_wm_feeds_list_find(&feeds, service, kind, account);
      printf("%s: %d new%s%s, %d gone\n", label, added, added ? ": " : "",
             added ? names.s : "",
             i >= 0
                 ? ctui_wm_feeds_list_count(&feeds.lists[i], CTUI_WM_FEEDS_GONE)
                 : 0);

      if (i < 0) {
        break;
      }
    }

    free(names.s);
    ctui_wm_feeds_svc_job_free(&job);
  }

  if (!feeds.nlists) {
    printf("no lists kept yet: ctui-feeds follow SERVICE LIST ACCOUNT\n");
  }

  ctui_wm_fetch_free(fetch);
  ctui_wm_feeds_free(&feeds);
  return failed ? 1 : 0;
}

int main(int argc, char **argv) {
  CTUI_WM_APPSHELL shell;
  if (ctui_wm_appshell_init(&shell, "feeds", &argc, argv) != 0) {
    return 2;
  }

  const char *words[4] = {NULL, NULL, NULL, NULL};
  const char *folder = NULL;
  const char *feed = NULL;
  int new_w = 0;

  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (!strcmp(arg, "-h") || !strcmp(arg, "--help")) {
      usage(stdout);
      return 0;
    }

    if (!strncmp(arg, "--folder=", 9)) {
      folder = arg + 9;
      continue;
    }

    if (!strncmp(arg, "--feed=", 7)) {
      feed = arg + 7;
      continue;
    }

    if ((arg[0] == '-' && arg[1]) || new_w == 4) {
      usage(stderr);
      return 2;
    }

    words[new_w++] = arg;
  }

  const char *cmd = words[0];
  const char *arg = words[1];

  if (!cmd) {
    return ctui_wm_feeds_ui_reader(&shell, folder, feed);
  }

  if (!strcmp(cmd, "watch") && new_w == 1) {
    return ctui_wm_feeds_ui_watch(&shell);
  }

  if (!strcmp(cmd, "list") && new_w == 1) {
    return list();
  }

  if (!strcmp(cmd, "add") && new_w == 2) {
    return add(arg, folder);
  }

  if (!strcmp(cmd, "remove") && new_w == 2) {
    return remove_one(arg);
  }

  if (!strcmp(cmd, "refresh") && new_w == 1) {
    return refresh();
  }

  if (!strcmp(cmd, "import") && new_w == 2) {
    return import(arg, folder);
  }

  if (!strcmp(cmd, "export") && new_w <= 2) {
    return export(arg);
  }

  if (!strcmp(cmd, "follow") && new_w == 4) {
    return follow(words[1], words[2], words[3], folder);
  }

  if (!strcmp(cmd, "unfollow") && new_w == 4) {
    return unfollow(words[1], words[2], words[3]);
  }

  if (!strcmp(cmd, "lists") && new_w == 1) {
    return lists();
  }

  if (!strcmp(cmd, "sync") && new_w == 1) {
    return sync_all();
  }

  usage(stderr);
  return 2;
}
