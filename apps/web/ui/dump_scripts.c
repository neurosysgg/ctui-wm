/* `ctui-web dump --scripts` (dump_scripts.h): a page's scripts run
 * headless, for checking what a page does with them. */
#define _POSIX_C_SOURCE 200809L

#include "dump_scripts.h"

#include "markup/markup.h"
#include "web/cookies.h"
#include "web/fetch.h"
#include "web/filter.h"
#include "web/page.h"
#include "webview/scripts.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static long long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* the user's side: said, never answered yes */
static void ui_alert(void *ctx, const char *msg) {
  (void)ctx;
  printf("--- alert: %s\n", msg);
}
static int ui_confirm(void *ctx, const char *msg) {
  (void)ctx;
  printf("--- confirm (cancelled): %s\n", msg);
  return 0;
}
static char *ui_prompt(void *ctx, const char *msg, const char *def) {
  (void)ctx, (void)def;
  printf("--- prompt (cancelled): %s\n", msg);
  return NULL;
}
static void ui_go(void *ctx, const char *url) {
  (void)ctx;
  printf("--- goes to: %s\n", url);
}

/* results taken for up to ms (or until one came): 1 if one did */
static int take(CTUI_WM_PAGE *page, int ms) {
  struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(page->fx), .events = POLLIN};
  poll(&poll_fd, 1, ms);
  int any = 0;
  CTUI_WM_FETCHED fetched;

  while (ctui_wm_fetch_take(page->fx, &fetched)) {
    if (!ctui_wm_page_take(page, &fetched)) {
      ctui_wm_fetched_free(&fetched);
    }

    any = 1;
  }

  return any;
}

int ctui_wm_web_dump_scripts(const CTUI_WM_NET_OPS *net, const char *url,
                             int width, int wait_ms) {
  char err[256];
  char site[128];
  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load("qjs", NULL, err, sizeof err);

  if (!plugin || !plugin->script) {
    fprintf(stderr, "ctui-web: scripts can't run: %s\n",
            plugin ? "qjs.so has no script slot" : err);
    return 1;
  }

  if (ctui_wm_cookies_url_site(url, site, sizeof site) != 0) {
    fprintf(stderr, "ctui-web: %s: not a web address\n", url);
    return 1;
  }

  CTUI_WM_FETCH *fetch = ctui_wm_fetch_new(net, 4, NULL);
  CTUI_WM_COOKIES *jar = ctui_wm_cookies_new(NULL, NULL);

  if (!fetch || !jar) {
    fprintf(stderr, "ctui-web: can't start fetching\n");
    ctui_wm_fetch_free(fetch);
    ctui_wm_cookies_free(jar);

    return 1;
  }

  /* the site's cookies and scripts let in for this run only */
  ctui_wm_cookies_decide(jar, site, CTUI_WM_COOKIES_ALLOW);
  ctui_wm_fetch_cookies(fetch, jar);
  CTUI_WM_SCRIPT_SITES sites = {0};
  CTUI_WM_SCRIPT_STORAGE storage = {0};
  CTUI_WM_FILTER_APP filters = {0};

  ctui_wm_scripts_sites_open(&sites, NULL);
  ctui_wm_scripts_sites_decide(&sites, site, CTUI_WM_SCRIPT_SITE_SESSION);
  char fpath[4096];

  ctui_wm_filter_open(
      &filters,
      ctui_wm_cookies_path("filters", fpath, sizeof fpath) == 0 ? fpath : NULL);
  cmarkup_set_viewport(width, 25, 0);
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.filters = &filters;
  ctui_wm_page_open(&page, url);

  for (long long started = now_ms(); page.job && now_ms() - started < 30000;) {
    take(&page, 100);
  }

  CTUI_WM_SCRIPTS_SLOT slot = {0};
  CTUI_WM_SCRIPT_UI ui = {.alert = ui_alert,
                          .confirm = ui_confirm,
                          .prompt = ui_prompt,
                          .go = ui_go,
                          .storage = &storage};

  ctui_wm_scripts_slot_judge(&slot, &page, NULL, &sites);
  if (!ctui_wm_scripts_slot_allowed(&slot)) {
    printf("--- no scripts run (%s)\n",
           page.app ? "an app" : "none of its own, or not a page");
  }

  ctui_wm_scripts_slot_decide(&slot, &page, 1, plugin->script, &ui);
  /* on until nothing's coming and its timers are quiet (or wait_ms past
   * that) */
  long long quiet = 0;
  long long started = now_ms();

  while (now_ms() - started < 30000) {
    long long group_at;
    long long when;
    long long now = now_ms();
    int loading = ctui_wm_page_loading(&page, &group_at, &when);
    long next = ctui_wm_scripts_slot_next_ms(&slot, now);

    if (!loading) {
      quiet = quiet ? quiet : now;
      if (next < 0 || now - quiet >= wait_ms) {
        break;
      }
    }

    else {
      quiet = 0;
    }

    take(&page, next >= 0 && next < 50 ? (int)next : 50);
    int fired = 0;

    ctui_wm_scripts_slot_tick(&slot, &page, now_ms(), &fired);
  }

  ctui_wm_page_settle(&page);
  CMARKUP_LINES lines = {0};

  if (page.view.doc &&
      cmarkup_layout_as(page.view.doc, width, 0, &lines) == 0) {
    for (int i = 0; i < lines.nlines; i++) {
      const CMARKUP_LINE *x = &lines.lines[i];
      for (uint32_t r = x->run; r < x->run + x->nrun; r++) {
        fwrite(lines.text + lines.runs[r].off, 1, lines.runs[r].len, stdout);
      }

      fputc('\n', stdout);
    }
  }

  cmarkup_lines_free(&lines);
  static const char *const LEVEL[] = {"", "warn: ", "error: "};

  printf("--- console\n");
  for (int i = 0; i < page.nmsgs; i++) {
    printf("%s%s\n", LEVEL[page.msgs[i].level % 3], page.msgs[i].text);
  }

  printf("--- their requests\n");
  for (int i = 0; i < page.nreqs; i++) {
    if (page.reqs[i].kind == 'x') {
      printf("%d %s\n", page.reqs[i].status, page.reqs[i].url);
    }
  }

  printf("--- hidden by the filter lists: %d rule%s\n", page.hidden,
         page.hidden == 1 ? "" : "s");
  if (page.hide_css.s) {
    fputs(page.hide_css.s, stdout);
  }

  printf("--- blocked by the filter lists: %d\n", page.filtered);
  for (int i = 0; i < page.nreqs; i++) {
    if (page.reqs[i].rule) {
      printf("%c %s <- %s\n", page.reqs[i].kind, page.reqs[i].url,
             page.reqs[i].rule);
    }
  }

  int ran;
  int refused;
  ctui_wm_scripts_counts(slot.s, &ran, &refused);
  printf("--- scripts: %d run, %d refused\n", ran, refused);
  ctui_wm_scripts_slot_drop(&slot);
  ctui_wm_page_free(&page);
  ctui_wm_fetch_free(fetch);
  ctui_wm_scripts_sites_close(&sites);
  ctui_wm_filter_close(&filters);
  ctui_wm_scripts_storage_clear(&storage);

  return 0;
}
