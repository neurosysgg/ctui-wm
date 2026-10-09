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

static const CTUI_WM_NET_OPS NET = {.http = ctui_wm_net_http,
                                    .header = ctui_wm_http_reply_header,
                                    .http_stream = ctui_wm_net_http_stream};

const CTUI_WM_NET_OPS *ctui_wm_feeds_net(void) { return &NET; }

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-feeds [WORD] [--folder=NAME] [--feed=URL]\n"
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

static int load(CTUI_WM_FEEDS *s) {
  char dir[4096], err[512];
  if (ctui_wm_feeds_dir(dir, sizeof dir) != 0) {
    fprintf(stderr, "ctui-feeds: no $HOME for the state\n");
    return -1;
  }
  if (ctui_wm_feeds_load(s, dir, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
    return -1;
  }
  return 0;
}

static CTUI_WM_FETCH *fetcher(void) {
  CTUI_WM_FETCH *fx = ctui_wm_feeds_fetcher(&NET);
  if (!fx) {
    fprintf(stderr, "ctui-feeds: can't start fetching\n");
  }
  return fx;
}

static void ago(long long t, char *out, size_t cap) {
  long long d = (long long)time(NULL) - t;
  if (!t) {
    snprintf(out, cap, "never");
  } else if (d < 90) {
    snprintf(out, cap, "just now");
  } else if (d < 5400) {
    snprintf(out, cap, "%lld min ago", d / 60);
  } else if (d < 48 * 3600) {
    snprintf(out, cap, "%lld h ago", d / 3600);
  } else {
    snprintf(out, cap, "%lld days ago", d / 86400);
  }
}

static int list(void) {
  CTUI_WM_FEEDS s;
  if (load(&s) != 0) {
    return 1;
  }
  for (int i = 0; i < s.n; i++) {
    const CTUI_WM_FEEDS_FEED *f = &s.feeds[i];
    char when[32];
    ago(f->checked, when, sizeof when);
    printf("%s%s%s\n  %s\n  %d unread of %d, checked %s%s%s\n",
           f->folder[0] ? f->folder : "", f->folder[0] ? " / " : "",
           ctui_wm_feeds_label(f), f->url, f->unread, f->nitems, when,
           f->err[0] ? ": " : "", f->err);
  }
  if (!s.n) {
    printf("no feeds yet: ctui-feeds add URL\n");
  }
  ctui_wm_feeds_free(&s);
  return 0;
}

static int add(const char *what, const char *folder) {
  CTUI_WM_FEEDS s;
  if (load(&s) != 0) {
    return 1;
  }
  CTUI_WM_FETCH *fx = fetcher();
  if (!fx) {
    ctui_wm_feeds_free(&s);
    return 1;
  }
  char err[512];
  int i = ctui_wm_feeds_add_now(&s, fx, what, folder, err, sizeof err);
  if (i >= 0) {
    printf("%s: %d item%s\n  %s\n", ctui_wm_feeds_label(&s.feeds[i]),
           s.feeds[i].nitems, s.feeds[i].nitems == 1 ? "" : "s",
           s.feeds[i].url);
  } else {
    fprintf(stderr, "ctui-feeds: %s\n", err);
  }
  ctui_wm_fetch_free(fx);
  ctui_wm_feeds_free(&s);
  return i >= 0 ? 0 : 1;
}

static int remove_one(const char *url) {
  CTUI_WM_FEEDS s;
  if (load(&s) != 0) {
    return 1;
  }
  char err[512];
  int i = ctui_wm_feeds_find(&s, url);
  int r = i >= 0 ? ctui_wm_feeds_remove(&s, i, err, sizeof err)
                 : (snprintf(err, sizeof err, "not subscribed: %s", url), -1);
  if (r != 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
  }
  ctui_wm_feeds_free(&s);
  return r ? 1 : 0;
}

static int refresh(void) {
  CTUI_WM_FEEDS s;
  if (load(&s) != 0) {
    return 1;
  }
  CTUI_WM_FETCH *fx = fetcher();
  if (!fx) {
    ctui_wm_feeds_free(&s);
    return 1;
  }
  unsigned *ids = calloc((size_t)(s.n ? s.n : 1), sizeof *ids);
  int left = 0, failed = 0;
  for (int i = 0; ids && i < s.n; i++) {
    ids[i] = ctui_wm_feeds_ask(fx, s.feeds[i].url, NULL);
    left += ids[i] != 0;
  }
  while (left > 0) {
    struct pollfd p = {.fd = ctui_wm_fetch_fd(fx), .events = POLLIN};
    if (poll(&p, 1, 45000) <= 0) {
      fprintf(stderr, "ctui-feeds: %d feed%s didn't answer\n", left,
              left == 1 ? "" : "s");
      failed += left;
      break;
    }
    CTUI_WM_FETCHED r;
    while (ctui_wm_fetch_take(fx, &r)) {
      for (int i = 0; i < s.n; i++) {
        if (ids[i] != r.id) {
          continue;
        }
        CTUI_WM_FEEDS_FEED *f = &s.feeds[i];
        int fresh = ctui_wm_feeds_took(&s, f, &r, (long long)time(NULL));
        if (fresh < 0) {
          failed++;
          printf("%s: %s\n", ctui_wm_feeds_label(f), f->err);
        } else {
          printf("%s: %d new%s%s\n", ctui_wm_feeds_label(f), fresh,
                 f->err[0] ? ", " : "", f->err);
        }
        ids[i] = 0;
        left--;
      }
      ctui_wm_fetched_free(&r);
    }
  }
  free(ids);
  ctui_wm_fetch_free(fx);
  ctui_wm_feeds_free(&s);
  return failed ? 1 : 0;
}

static int follow(const char *service, const char *kind, const char *account,
                  const char *folder);

/* not an OPML file: YouTube's subscriptions from Takeout, a CSV */
static int csv(const char *s, size_t n) {
  size_t i = n >= 3 && !memcmp(s, "\xef\xbb\xbf", 3) ? 3 : 0;
  while (i < n && strchr(" \t\r\n", s[i])) {
    i++;
  }
  return i < n && s[i] != '<';
}

static int import(const char *path, const char *folder) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    perror(path);
    return 1;
  }
  CTUI_BUF b = {0};
  char chunk[65536];
  size_t n;
  while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) {
    ctui_buf_add(&b, chunk, n);
    if (n < sizeof chunk) {
      break;
    }
  }
  fclose(f);
  if (csv(b.s ? b.s : "", b.len)) {
    free(b.s);
    return follow("youtube", "subscriptions", path,
                  folder ? folder : "YouTube");
  }
  CTUI_WM_FEEDS s;
  if (load(&s) != 0) {
    free(b.s);
    return 1;
  }
  char err[512];
  int added =
      ctui_wm_feeds_opml_import(&s, b.s ? b.s : "", b.len, err, sizeof err);
  free(b.s);
  if (added < 0) {
    fprintf(stderr, "ctui-feeds: %s: %s\n", path, err);
  } else {
    printf("%d feed%s added (%d in all); ctui-feeds refresh fetches them\n",
           added, added == 1 ? "" : "s", s.n);
  }
  ctui_wm_feeds_free(&s);
  return added < 0;
}

static int export(const char *path) {
  CTUI_WM_FEEDS s;
  if (load(&s) != 0) {
    return 1;
  }
  char *doc;
  int r = ctui_wm_feeds_opml_export(&s, &doc);
  ctui_wm_feeds_free(&s);
  if (r != 0) {
    fprintf(stderr, "ctui-feeds: out of memory\n");
    return 1;
  }
  FILE *f = path ? fopen(path, "w") : stdout;
  if (!f) {
    perror(path);
    free(doc);
    return 1;
  }
  fputs(doc, f);
  free(doc);
  if (path && fclose(f) != 0) {
    perror(path);
    return 1;
  }
  return 0;
}

static void list_line(const CTUI_WM_FEEDS_LIST *l) {
  char label[512], when[32];
  ctui_wm_feeds_list_label(l, label, sizeof label);
  ago(l->synced, when, sizeof when);
  printf("%s\n  into %s%s%s, synced %s: %d followed, %d gone, %d dismissed%s%s"
         "\n",
         label, l->folder[0] ? "\"" : "",
         l->folder[0] ? l->folder : "no folder", l->folder[0] ? "\"" : "", when,
         ctui_wm_feeds_list_count(l, CTUI_WM_FEEDS_FOLLOWED),
         ctui_wm_feeds_list_count(l, CTUI_WM_FEEDS_GONE),
         ctui_wm_feeds_list_count(l, CTUI_WM_FEEDS_DISMISSED),
         l->err[0] ? "\n  last sync failed: " : "", l->err);
  for (int k = 0; k < l->nm; k++) {
    if (l->m[k].state == CTUI_WM_FEEDS_GONE) {
      printf("  no longer followed: %s (%s)\n", l->m[k].title, l->m[k].url);
    }
  }
}

static int lists(void) {
  CTUI_WM_FEEDS s;
  if (load(&s) != 0) {
    return 1;
  }
  for (int i = 0; i < s.nlists; i++) {
    list_line(&s.lists[i]);
  }
  if (!s.nlists) {
    printf("no lists kept yet\n");
  }
  int n;
  const CTUI_WM_FEEDS_SVC *const *svcs = ctui_wm_feeds_svcs(&n);
  printf("\nthe services' lists (ctui-feeds follow SERVICE LIST ACCOUNT):\n");
  for (int i = 0; i < n; i++) {
    for (int k = 0; k < svcs[i]->nkinds; k++) {
      printf("  %s %-10s %s\n", svcs[i]->name, svcs[i]->kinds[k].name,
             svcs[i]->kinds[k].title);
    }
    printf("  %*s ACCOUNT: %s\n", (int)strlen(svcs[i]->name) + 11, "",
           svcs[i]->account);
  }
  ctui_wm_feeds_free(&s);
  return 0;
}

/* service's kind of list for account, fetched into j: 0, or -1 (said) */
static int fetch_list(CTUI_WM_FEEDS *s, CTUI_WM_FETCH *fx, const char *service,
                      const char *kind, const char *account,
                      CTUI_WM_FEEDS_SVC_JOB *j) {
  const CTUI_WM_FEEDS_SVC *svc = ctui_wm_feeds_svc_find(service);
  if (!svc) {
    fprintf(stderr,
            "ctui-feeds: no service \"%s\" (ctui-feeds lists names "
            "them)\n",
            service);
    return -1;
  }
  if (ctui_wm_feeds_svc_begin(j, svc, kind, account, &s->memo) != 0 ||
      ctui_wm_feeds_svc_run(j, fx) != CTUI_WM_FEEDS_SVC_DONE) {
    fprintf(stderr, "ctui-feeds: %s\n", j->err);
    ctui_wm_feeds_svc_job_free(j);
    return -1;
  }
  return 0;
}

static int follow(const char *service, const char *kind, const char *account,
                  const char *folder) {
  CTUI_WM_FEEDS s;
  if (load(&s) != 0) {
    return 1;
  }
  CTUI_WM_FETCH *fx = fetcher();
  CTUI_WM_FEEDS_SVC_JOB j;
  if (!fx || fetch_list(&s, fx, service, kind, account, &j) != 0) {
    ctui_wm_fetch_free(fx);
    ctui_wm_feeds_free(&s);
    return 1;
  }
  char dflt[256], err[512];
  snprintf(dflt, sizeof dflt, "%s %s", j.svc->title, j.kind);
  const char *acc = j.account[0] ? j.account : j.in;
  int added = ctui_wm_feeds_list_add(
      &s, service, j.kind, acc, folder ? folder : dflt, j.follows, j.nfollows,
      NULL, (long long)time(NULL), err, sizeof err);
  if (added < 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
  } else {
    printf("%s %s: %s: %d in the list, %d subscribed into \"%s\"; "
           "ctui-feeds refresh fetches them\n",
           j.svc->title, j.kind, acc, j.nfollows, added,
           folder ? folder : dflt);
  }
  ctui_wm_feeds_svc_job_free(&j);
  ctui_wm_fetch_free(fx);
  ctui_wm_feeds_free(&s);
  return added < 0;
}

static int unfollow(const char *service, const char *kind,
                    const char *account) {
  CTUI_WM_FEEDS s;
  if (load(&s) != 0) {
    return 1;
  }
  char err[512];
  int i = ctui_wm_feeds_list_find(&s, service, kind, account);
  int r = i >= 0 ? ctui_wm_feeds_list_remove(&s, i, err, sizeof err)
                 : (snprintf(err, sizeof err, "no such list kept"), -1);
  if (r != 0) {
    fprintf(stderr, "ctui-feeds: %s\n", err);
  } else {
    printf("no longer kept; its feeds stay subscribed\n");
  }
  ctui_wm_feeds_free(&s);
  return r != 0;
}

static int sync_all(void) {
  CTUI_WM_FEEDS s;
  if (load(&s) != 0) {
    return 1;
  }
  CTUI_WM_FETCH *fx = s.nlists ? fetcher() : NULL;
  int failed = 0;
  for (int i = 0; fx && i < s.nlists; i++) {
    CTUI_WM_FEEDS_LIST *l = &s.lists[i];
    char label[512], err[512], service[64], kind[64], account[256];
    ctui_wm_feeds_list_label(l, label, sizeof label);
    snprintf(service, sizeof service, "%s", l->service);
    snprintf(kind, sizeof kind, "%s", l->kind);
    snprintf(account, sizeof account, "%s", l->account);
    const CTUI_WM_FEEDS_SVC *svc = ctui_wm_feeds_svc_find(service);
    CTUI_WM_FEEDS_SVC_JOB j = {0};
    int rc =
        svc && ctui_wm_feeds_svc_begin(&j, svc, kind, account, &s.memo) == 0
            ? ctui_wm_feeds_svc_run(&j, fx)
            : CTUI_WM_FEEDS_SVC_FAIL;
    if (!svc) {
      snprintf(j.err, sizeof j.err, "no service \"%s\" here", service);
    }
    CTUI_BUF names = {0};
    int added = ctui_wm_feeds_list_synced(
        &s, i, j.follows, j.nfollows,
        rc == CTUI_WM_FEEDS_SVC_DONE ? NULL : j.err, (long long)time(NULL),
        &names, err, sizeof err);
    if (added < 0) {
      failed++;
      printf("%s: %s\n", label, err);
    } else {
      i = ctui_wm_feeds_list_find(&s, service, kind, account);
      printf("%s: %d new%s%s, %d gone\n", label, added, added ? ": " : "",
             added ? names.s : "",
             i >= 0 ? ctui_wm_feeds_list_count(&s.lists[i], CTUI_WM_FEEDS_GONE)
                    : 0);
      if (i < 0) {
        break;
      }
    }
    free(names.s);
    ctui_wm_feeds_svc_job_free(&j);
  }
  if (!s.nlists) {
    printf("no lists kept yet: ctui-feeds follow SERVICE LIST ACCOUNT\n");
  }
  ctui_wm_fetch_free(fx);
  ctui_wm_feeds_free(&s);
  return failed ? 1 : 0;
}

int main(int argc, char **argv) {
  CTUI_WM_APPSHELL sh;
  if (ctui_wm_appshell_init(&sh, "feeds", &argc, argv) != 0) {
    return 2;
  }
  const char *words[4] = {NULL, NULL, NULL, NULL}, *folder = NULL, *feed = NULL;
  int nw = 0;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(stdout);
      return 0;
    }
    if (!strncmp(a, "--folder=", 9)) {
      folder = a + 9;
      continue;
    }
    if (!strncmp(a, "--feed=", 7)) {
      feed = a + 7;
      continue;
    }
    if ((a[0] == '-' && a[1]) || nw == 4) {
      usage(stderr);
      return 2;
    }
    words[nw++] = a;
  }
  const char *cmd = words[0], *arg = words[1];
  if (!cmd) {
    return ctui_wm_feeds_ui_reader(&sh, folder, feed);
  }
  if (!strcmp(cmd, "watch") && nw == 1) {
    return ctui_wm_feeds_ui_watch(&sh);
  }
  if (!strcmp(cmd, "list") && nw == 1) {
    return list();
  }
  if (!strcmp(cmd, "add") && nw == 2) {
    return add(arg, folder);
  }
  if (!strcmp(cmd, "remove") && nw == 2) {
    return remove_one(arg);
  }
  if (!strcmp(cmd, "refresh") && nw == 1) {
    return refresh();
  }
  if (!strcmp(cmd, "import") && nw == 2) {
    return import(arg, folder);
  }
  if (!strcmp(cmd, "export") && nw <= 2) {
    return export(arg);
  }
  if (!strcmp(cmd, "follow") && nw == 4) {
    return follow(words[1], words[2], words[3], folder);
  }
  if (!strcmp(cmd, "unfollow") && nw == 4) {
    return unfollow(words[1], words[2], words[3]);
  }
  if (!strcmp(cmd, "lists") && nw == 1) {
    return lists();
  }
  if (!strcmp(cmd, "sync") && nw == 1) {
    return sync_all();
  }
  usage(stderr);
  return 2;
}
