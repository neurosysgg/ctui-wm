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
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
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
static int take(CTUI_WM_PAGE *p, int ms) {
  struct pollfd pf = {.fd = ctui_wm_fetch_fd(p->fx), .events = POLLIN};
  poll(&pf, 1, ms);
  int any = 0;
  CTUI_WM_FETCHED r;
  while (ctui_wm_fetch_take(p->fx, &r)) {
    if (!ctui_wm_page_take(p, &r)) {
      ctui_wm_fetched_free(&r);
    }
    any = 1;
  }
  return any;
}

int ctui_wm_web_dump_scripts(const CTUI_WM_NET_OPS *net, const char *url,
                             int width, int wait_ms) {
  char err[256], site[128];
  const CTUI_WM_PLUGIN *q = ctui_wm_plugin_load("qjs", NULL, err, sizeof err);
  if (!q || !q->script) {
    fprintf(stderr, "ctui-web: scripts can't run: %s\n",
            q ? "qjs.so has no script slot" : err);
    return 1;
  }
  if (ctui_wm_cookies_url_site(url, site, sizeof site) != 0) {
    fprintf(stderr, "ctui-web: %s: not a web address\n", url);
    return 1;
  }
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(net, 4, NULL);
  CTUI_WM_COOKIES *jar = ctui_wm_cookies_new(NULL, NULL);
  if (!fx || !jar) {
    fprintf(stderr, "ctui-web: can't start fetching\n");
    ctui_wm_fetch_free(fx);
    ctui_wm_cookies_free(jar);
    return 1;
  }
  /* the site's cookies and scripts let in for this run only */
  ctui_wm_cookies_decide(jar, site, CTUI_WM_COOKIES_ALLOW);
  ctui_wm_fetch_cookies(fx, jar);
  CTUI_WM_SCRIPT_SITES sites = {0};
  CTUI_WM_SCRIPT_STORAGE storage = {0};
  CTUI_WM_FILTER_APP filters = {0};
  ctui_wm_scripts_sites_open(&sites, NULL);
  ctui_wm_scripts_sites_decide(&sites, site, CTUI_WM_SCRIPT_SITE_SESSION);
  char fpath[4096];
  ctui_wm_filter_open(
      &filters,
      ctui_wm_cookies_path("filters", fpath, sizeof fpath) == 0 ? fpath : NULL);
  ctui_wm_markup_set_viewport(width, 25, 0);
  CTUI_WM_PAGE p;
  ctui_wm_page_init(&p, fx);
  p.filters = &filters;
  ctui_wm_page_open(&p, url);
  for (long long t0 = now_ms(); p.job && now_ms() - t0 < 30000;) {
    take(&p, 100);
  }
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  CTUI_WM_SCRIPT_UI ui = {.alert = ui_alert,
                          .confirm = ui_confirm,
                          .prompt = ui_prompt,
                          .go = ui_go,
                          .storage = &storage};
  ctui_wm_scripts_slot_judge(&slot, &p, NULL, &sites);
  if (!ctui_wm_scripts_slot_allowed(&slot)) {
    printf("--- no scripts run (%s)\n",
           p.app ? "an app" : "none of its own, or not a page");
  }
  ctui_wm_scripts_slot_decide(&slot, &p, 1, q->script, &ui);
  /* on until nothing's coming and its timers are quiet (or wait_ms past
   * that) */
  long long quiet = 0, t0 = now_ms();
  while (now_ms() - t0 < 30000) {
    long long g, t, now = now_ms();
    int loading = ctui_wm_page_loading(&p, &g, &t);
    long next = ctui_wm_scripts_slot_next_ms(&slot, now);
    if (!loading) {
      quiet = quiet ? quiet : now;
      if (next < 0 || now - quiet >= wait_ms) {
        break;
      }
    } else {
      quiet = 0;
    }
    take(&p, next >= 0 && next < 50 ? (int)next : 50);
    int fired = 0;
    ctui_wm_scripts_slot_tick(&slot, &p, now_ms(), &fired);
  }
  ctui_wm_page_settle(&p);
  CTUI_WM_MARKUP_LINES l = {0};
  if (p.view.doc && ctui_wm_markup_layout_as(p.view.doc, width, 0, &l) == 0) {
    for (int i = 0; i < l.nlines; i++) {
      const CTUI_WM_MARKUP_LINE *x = &l.lines[i];
      for (uint32_t r = x->run; r < x->run + x->nrun; r++) {
        fwrite(l.text + l.runs[r].off, 1, l.runs[r].len, stdout);
      }
      fputc('\n', stdout);
    }
  }
  ctui_wm_markup_lines_free(&l);
  static const char *const LEVEL[] = {"", "warn: ", "error: "};
  printf("--- console\n");
  for (int i = 0; i < p.nmsgs; i++) {
    printf("%s%s\n", LEVEL[p.msgs[i].level % 3], p.msgs[i].text);
  }
  printf("--- their requests\n");
  for (int i = 0; i < p.nreqs; i++) {
    if (p.reqs[i].kind == 'x') {
      printf("%d %s\n", p.reqs[i].status, p.reqs[i].url);
    }
  }
  printf("--- hidden by the filter lists: %d rule%s\n", p.hidden,
         p.hidden == 1 ? "" : "s");
  if (p.hide_css.s) {
    fputs(p.hide_css.s, stdout);
  }
  printf("--- blocked by the filter lists: %d\n", p.filtered);
  for (int i = 0; i < p.nreqs; i++) {
    if (p.reqs[i].rule) {
      printf("%c %s <- %s\n", p.reqs[i].kind, p.reqs[i].url, p.reqs[i].rule);
    }
  }
  int ran, refused;
  ctui_wm_scripts_counts(slot.s, &ran, &refused);
  printf("--- scripts: %d run, %d refused\n", ran, refused);
  ctui_wm_scripts_slot_drop(&slot);
  ctui_wm_page_free(&p);
  ctui_wm_fetch_free(fx);
  ctui_wm_scripts_sites_close(&sites);
  ctui_wm_filter_close(&filters);
  ctui_wm_scripts_storage_clear(&storage);
  return 0;
}
