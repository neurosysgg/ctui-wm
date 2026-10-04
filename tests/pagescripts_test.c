/* scripts on ordinary pages (notes/js-subset.md j1a: src/webview/
 * scripts_slot.c over scripts.c and plugins/qjs): the sites' decisions
 * and their file, which pages are asked about, which linked scripts are
 * fetched, the order a browser runs them in, the cap on their bytes,
 * reader mode stopping them, a sheet that comes late restyling the tree
 * they hold */
#define _POSIX_C_SOURCE 200809L

#include "jsdom.h"
#include "markup/view.h"
#include "web/cookies.h"
#include "web/fetch.h"
#include "web/page.h"
#include "webview/scripts.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* --- a site and its files, fetched --- */

#define SITE "https://www.example.test"
#define STATIC "https://static.example.test"

static char *g_big; /* a linked script past the cap */

/* shaped like a news site's comments (our own code, after the way HN's
 * hn.js works): one listener on the document for every "clicky" link
 * (a global function named onclick: the window's own is replaced),
 * a vote sent by XMLHttpRequest, a comment folded by its class */
static const char NEWS[] =
    "<style>.coll .comment { display: none }</style>"
    "<p>A page of the site's own, with words enough to be a document.</p>"
    "<table><tr class=\"athing comtr\" id=\"7\"><td>"
    "<a class=\"togg clicky\" id=\"7\" n=\"2\" href=\"javascript:void(0)\">"
    "[-]</a> <a class=clicky id=up_7 href=\"vote?id=7&amp;how=up&amp;auth=k\">"
    "vote</a><div class=comment>the first comment's words</div>"
    "</td></tr></table><p id=out>-</p>"
    "<script>"
    "function has(el, c) { return !!(el && el.className &&"
    " el.className.split(' ').indexOf(c) >= 0); }"
    "function up(el, c) { while (el && !has(el, c)) el = el.parentNode;"
    " return el; }"
    "function onclick(ev) {"
    "  var el = up(ev.target, 'clicky'); if (!el) return;"
    "  var u = new URL(el.href, location), q = u.searchParams;"
    "  if (u.pathname == '/vote') {"
    "    var r = new XMLHttpRequest();"
    "    r.open('GET', 'api/vote?id=' + q.get('id') + '&how=' + q.get('how'));"
    "    r.onload = function () { document.getElementById('out').textContent"
    "     = 'voted ' + JSON.parse(r.responseText).url; };"
    "    r.send();"
    "  } else if (has(el, 'togg')) {"
    "    document.getElementById(el.id).className += ' coll';"
    "    el.innerHTML = '[' + el.getAttribute('n') + ' more]';"
    "  }"
    "  ev.stopPropagation(); ev.stopImmediatePropagation();"
    "  ev.preventDefault(); return false;"
    "}"
    "document.addEventListener('click', onclick);"
    "</script>";

/* shaped like a package search's suggestions (our own code, after
 * archlinux.org's homepage.js): typing fetches names as JSON, they're
 * put in a list through a fragment, a click on one sends the form */
static const char SUGGEST[] =
    "<p>A page of the site's own, with words enough to be a document.</p>"
    "<form id=f action=\"/packages/\"><input id=q name=q></form>"
    "<script>"
    "(function () {"
    "  const input = document.getElementById('q');"
    "  const form = document.getElementById('f');"
    "  let list;"
    "  input.addEventListener('input', () => {"
    "    fetch(`/suggest?q=${input.value}`).then(r => r.json()).then(data => {"
    "      if (!list) { list = document.createElement('UL');"
    "        form.appendChild(list);"
    "        const at = input.getClientRects()[0];"
    "        list.style.top = `${at.top + at.height}px`;"
    "        list.addEventListener('click', (e) => {"
    "          let t = e.target;"
    "          while (!t.getAttribute('data-value')) t = t.parentNode;"
    "          input.value = t.getAttribute('data-value');"
    "          form.submit(); }); }"
    "      list.innerHTML = '';"
    "      const frag = document.createDocumentFragment();"
    "      for (const name of data[1]) {"
    "        const li = document.createElement('li');"
    "        const a = document.createElement('a'); a.href = '#';"
    "        a.textContent = name; li.appendChild(a);"
    "        li.setAttribute('data-value', name); frag.appendChild(li); }"
    "      list.appendChild(frag);"
    "      list.dataset.n = list.childElementCount + ' ' +"
    "        list.children[0].localName;"
    "    }); });"
    "})();"
    "</script>";

static const struct {
  const char *url, *type, *body;
} FILES[] = {
    {SITE "/order", "text/html",
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<p id=out>-</p>"
     "<script>var order = ['inline 1'];</script>"
     "<script async src=\"" STATIC "/async.js\"></script>"
     "<script defer src=\"/defer.js\"></script>"
     "<script src=\"" STATIC "/plain.js\"></script>"
     "<script src=\"https://cdn.other.test/track.js\"></script>"
     "<script defer>order.push('inline 2 (defer ignored)');</script>"
     "<script>addEventListener('load', () => document.getElementById('out')"
     ".textContent = order.join(', '));</script>"},
    {STATIC "/async.js", "text/javascript", "order.push('async');"},
    {SITE "/defer.js", "text/javascript", "order.push('defer');"},
    {STATIC "/plain.js", "text/javascript", "order.push('plain');"},
    {"https://cdn.other.test/track.js", "text/javascript",
     "order.push('tracked');"},
    {SITE "/big", "text/html",
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<p id=out>-</p><script src=\"/big.js\"></script>"
     "<script src=\"/small.js\"></script>"
     "<script>document.getElementById('out').textContent = "
     "typeof big + ' ' + small;</script>"},
    {SITE "/small.js", "text/javascript", "var small = 'small';"},
    {SITE "/styled", "text/html",
     "<link rel=stylesheet href=\"/late.css\">"
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<p id=out>-</p>"
     "<p class=gone>hidden by the sheet</p>"
     "<script>var runs = (window.runs || 0) + 1;"
     "document.getElementById('out').textContent = 'written ' + runs;"
     "</script>"},
    {SITE "/late.css", "text/css", ".gone { display: none }"},
    {SITE "/plain", "text/html", "<p>no scripts here</p>"},
    {SITE "/news", "text/html", NEWS},
    {SITE "/dom", "text/html",
     "<style>.gone { display: none } #shout { font-weight: bold }</style>"
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<div id=box><p class=gone id=g>hidden</p><p id=shout>loud</p></div>"
     "<select id=sel><option>a<option selected>b</select>"
     "<div id=ed contenteditable><span id=in>x</span></div>"
     "<a id=copy href=\"#\">copy</a><p id=out>-</p>"
     "<script>var ready = 1;</script>"},
    {SITE "/events", "text/html",
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<div id=box><a id=l href=\"/elsewhere\">go</a> "
     "<a id=s href=\"/elsewhere\">stop</a></div><p id=out>-</p>"
     "<script>"
     "const seen = []; const say = () =>"
     " document.getElementById('out').textContent = seen.join(' ');"
     "document.addEventListener('click', (e) => seen.push('doc-capture ' +"
     " e.eventPhase), true);"
     "document.getElementById('box').addEventListener('click', (e) =>"
     " { seen.push('box ' + e.eventPhase); });"
     "document.getElementById('l').addEventListener('click', (e) =>"
     " seen.push('link ' + e.eventPhase + ' ' + e.ctrlKey + ' ' + e.shiftKey +"
     " ' ' + e.clientX + ',' + e.clientY + ' ' + e.button));"
     "window.addEventListener('click', (e) => { seen.push('window ' +"
     " e.eventPhase + ' ' + (e.currentTarget === window));"
     " e.preventDefault(); say(); });"
     "document.getElementById('box').addEventListener('click', (e) => {"
     " if (e.target.id === 's') { seen.push('box-capture stops');"
     " e.stopPropagation(); e.preventDefault(); say(); } }, {capture: true});"
     "</script>"},
    {SITE "/suggest-page", "text/html", SUGGEST},
    {SITE "/suggest?q=li", "application/json",
     "[\"li\", [\"linux\", \"linux-lts\", \"linux-zen\"]]"},
    {SITE "/net", "text/html",
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<p id=out>-</p><form id=f><input name=q value=\"a b\">"
     "<input type=checkbox name=c value=yes checked>"
     "<input type=checkbox name=d><select name=s><option>one"
     "<option selected>two</select><input type=submit name=go></form>"
     "<script>var ready = 1;</script>"},
};

/* the last request's Cookie header, as the server saw it */
static char g_cookie_seen[512];

static int net_http(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                    char *err, size_t cap) {
  memset(rep, 0, sizeof *rep);
  const char *type = NULL, *body = NULL;
  for (size_t i = 0; i < sizeof FILES / sizeof *FILES; i++) {
    if (!strcmp(req->url, FILES[i].url)) {
      type = FILES[i].type;
      body = FILES[i].body;
    }
  }
  if (!strcmp(req->url, SITE "/big.js")) {
    type = "text/javascript";
    body = g_big;
  }
  char echo[2048], extra[256] = "";
  if (!strncmp(req->url, STATIC "/api/", 5 + strlen(STATIC)) ||
      !strncmp(req->url, SITE "/api/", 5 + strlen(SITE))) {
    /* what came, said back as JSON-ish text */
    char cookie[512] = "";
    if (req->cookie) {
      req->cookie(req->cookie_ctx, req->url, cookie, sizeof cookie);
    }
    snprintf(g_cookie_seen, sizeof g_cookie_seen, "%s", cookie);
    char hdrs[256] = "";
    for (int i = 0; req->headers && req->headers[i]; i++) {
      size_t k = strlen(hdrs);
      snprintf(hdrs + k, sizeof hdrs - k, "%s|", req->headers[i]);
    }
    snprintf(echo, sizeof echo,
             "{\"method\":\"%s\",\"url\":\"%s\",\"type\":\"%s\","
             "\"body\":%zu,\"headers\":\"%s\",\"cookie\":\"%s\"}",
             req->method ? req->method : "GET", req->url,
             req->content_type ? req->content_type : "", req->body_len, hdrs,
             cookie);
    type = "application/json";
    body = echo;
    if (strstr(req->url, "/api/login")) {
      snprintf(extra, sizeof extra,
               "Set-Cookie: sid=secret; HttpOnly; Path=/\r\n"
               "Set-Cookie: theme=dark; Path=/\r\n");
    }
  }
  if (!body) {
    snprintf(err, cap, "no such file");
    return -1;
  }
  char hdr[400];
  int hl = snprintf(hdr, sizeof hdr, "Content-Type: %s\r\n%s", type, extra);
  size_t n = strlen(body);
  char *b = malloc(n + (size_t)hl + 2);
  memcpy(b, body, n + 1);
  memcpy(b + n + 1, hdr, (size_t)hl + 1);
  if (req->replied) {
    req->replied(req->cookie_ctx, req->url, hdr, (size_t)hl);
  }
  rep->status = 200;
  rep->body = b;
  rep->len = n;
  rep->headers = b + n + 1;
  rep->headers_len = (size_t)hl;
  return 0;
}
static int net_header(const CTUI_WM_HTTP_REPLY *rep, const char *name,
                      char *val, size_t cap) {
  if (strcasecmp(name, "Content-Type") || !rep->headers) {
    return 0;
  }
  const char *v = rep->headers + 14;
  snprintf(val, cap, "%.*s", (int)strcspn(v, "\r"), v);
  return 1;
}
static const CTUI_WM_NET_OPS NET = {.http = net_http, .header = net_header};

static const CTUI_WM_SCRIPT_OPS QJS = {
    .open = ctui_wm_qjs_open,
    .run = ctui_wm_qjs_run,
    .hear = ctui_wm_qjs_hear,
    .timer = ctui_wm_qjs_timer,
    .close = ctui_wm_qjs_close,
    .memory = ctui_wm_qjs_memory,
    .answer = ctui_wm_qjs_answer,
    .hear_ev = ctui_wm_qjs_hear_ev,
};

/* where a script sent the page (ui.go) */
static char g_went[512];
static void ui_go(void *ctx, const char *url) {
  (void)ctx;
  snprintf(g_went, sizeof g_went, "%s", url);
}
static void ui_copy(void *ctx, const char *text);
static const CTUI_WM_SCRIPT_UI UI = {.go = ui_go, .copy = ui_copy};

static CTUI_COMPOSITOR *g_comp;
static CTUI_WIDGET g_w;

/* the page laid out as a view draws it, a restyle waiting done */
static void show(CTUI_WM_PAGE *p) {
  ctui_wm_page_settle(p);
  ctui_compositor_clear(g_comp);
  ctui_wm_markup_view_draw(&p->view, &g_w, g_comp);
}

static int has_line(const CTUI_WM_PAGE *p, const char *s) {
  const CTUI_WM_MARKUP_LINES *l = &p->view.lines;
  for (int i = 0; i < l->nlines; i++) {
    char buf[512];
    size_t k = 0;
    for (uint32_t r = l->lines[i].run; r < l->lines[i].run + l->lines[i].nrun;
         r++) {
      if (k + l->runs[r].len + 1 < sizeof buf) {
        memcpy(buf + k, l->text + l->runs[r].off, l->runs[r].len);
        k += l->runs[r].len;
      }
    }
    buf[k] = '\0';
    if (strstr(buf, s)) {
      return 1;
    }
  }
  return 0;
}

static int said(const CTUI_WM_PAGE *p, const char *s) {
  for (int i = 0; i < p->nmsgs; i++) {
    if (strstr(p->msgs[i].text, s)) {
      return 1;
    }
  }
  return 0;
}

/* one fetch result waited for and handed to the page: 1, 0 none came */
static int take_one(CTUI_WM_PAGE *p) {
  struct pollfd pf = {.fd = ctui_wm_fetch_fd(p->fx), .events = POLLIN};
  for (int i = 0; i < 100; i++) {
    CTUI_WM_FETCHED r;
    if (ctui_wm_fetch_take(p->fx, &r)) {
      if (!ctui_wm_page_take(p, &r)) {
        ctui_wm_fetched_free(&r);
      }
      return 1;
    }
    poll(&pf, 1, 20);
  }
  return 0;
}

/* everything the page waits for taken, the slot ticked between */
static void pump(CTUI_WM_PAGE *p, CTUI_WM_SCRIPTS_SLOT *slot) {
  long long g, t;
  int fired;
  for (int i = 0; i < 200 && ctui_wm_page_loading(p, &g, &t); i++) {
    take_one(p);
    if (slot) {
      ctui_wm_scripts_slot_tick(slot, p, 0, &fired);
    }
  }
  if (slot) {
    ctui_wm_scripts_slot_tick(slot, p, 0, &fired);
  }
  show(p);
}

/* p opened on url, its document in (its sheets maybe not), judged */
static int open_judged(CTUI_WM_PAGE *p, CTUI_WM_SCRIPTS_SLOT *slot,
                       const char *url) {
  ctui_wm_page_open(p, url);
  while (p->job && take_one(p)) {
  }
  show(p);
  return ctui_wm_scripts_slot_judge(slot, p, NULL);
}

static char g_dir[64];
static char g_path[128];

/* the decisions kept in a file, read back; a session's not written;
 * "off"; what a page's linked script is */
static void test_sites(void) {
  CTUI_TEST_ASSERT(ctui_wm_scripts_sites_open(g_path) == 0 &&
                       ctui_wm_scripts_sites_on() &&
                       ctui_wm_scripts_sites_policy("example.test") ==
                           CTUI_WM_SCRIPT_SITE_ASK,
                   "no file yet: every site asked about");
  ctui_wm_scripts_sites_decide("example.test", CTUI_WM_SCRIPT_SITE_ALLOW);
  ctui_wm_scripts_sites_decide("tracker.test", CTUI_WM_SCRIPT_SITE_NEVER);
  ctui_wm_scripts_sites_decide("once.test", CTUI_WM_SCRIPT_SITE_SESSION);
  ctui_wm_scripts_sites_close();
  CTUI_TEST_ASSERT(!ctui_wm_scripts_sites_on(), "closed: off");
  ctui_wm_scripts_sites_open(g_path);
  char l0[64] = "", l1[64] = "", l2[64] = "";
  ctui_wm_scripts_sites_list(0, l0, sizeof l0);
  ctui_wm_scripts_sites_list(1, l1, sizeof l1);
  CTUI_TEST_ASSERT(ctui_wm_scripts_sites_policy("example.test") ==
                           CTUI_WM_SCRIPT_SITE_ALLOW &&
                       ctui_wm_scripts_sites_policy("tracker.test") ==
                           CTUI_WM_SCRIPT_SITE_NEVER &&
                       ctui_wm_scripts_sites_policy("once.test") ==
                           CTUI_WM_SCRIPT_SITE_ASK &&
                       !strcmp(l0, "allow example.test") &&
                       !strcmp(l1, "never tracker.test") &&
                       !ctui_wm_scripts_sites_list(2, l2, sizeof l2),
                   "read back: allow and never kept, this-time gone");
  ctui_wm_scripts_sites_decide("example.test", CTUI_WM_SCRIPT_SITE_SESSION);
  ctui_wm_scripts_sites_set_off(1);
  ctui_wm_scripts_sites_close();
  FILE *f = fopen(g_path, "r");
  char text[512] = "";
  size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
  text[n] = '\0';
  if (f) {
    fclose(f);
  }
  CTUI_TEST_ASSERT(strstr(text, "\noff\n") && strstr(text, "never tracker") &&
                       !strstr(text, "example.test"),
                   "this-time over an allow: off the disk; off written");
  ctui_wm_scripts_sites_open(g_path);
  CTUI_TEST_ASSERT(ctui_wm_scripts_sites_off() &&
                       ctui_wm_scripts_sites_policy("other.test") ==
                           CTUI_WM_SCRIPT_SITE_NEVER,
                   "off: no site runs");
  ctui_wm_scripts_sites_set_off(0);

  CTUI_TEST_ASSERT(
      ctui_wm_scripts_site_linked(SITE "/a", STATIC "/x.js") ==
              CTUI_WM_SCRIPTS_FETCH &&
          ctui_wm_scripts_site_linked(SITE "/a", "http://example.test/x.js") ==
              CTUI_WM_SCRIPTS_FETCH,
      "the page's site's scripts fetched, its other hosts' too");
  CTUI_TEST_ASSERT(
      ctui_wm_scripts_site_linked(SITE "/a", "https://cdn.other.test/x.js") ==
              CTUI_WM_SCRIPTS_REFUSE &&
          ctui_wm_scripts_site_linked(SITE "/a",
                                      "https://example.test.evil.test/x") ==
              CTUI_WM_SCRIPTS_REFUSE &&
          ctui_wm_scripts_site_linked(SITE "/a", "javascript:x()") ==
              CTUI_WM_SCRIPTS_REFUSE &&
          ctui_wm_scripts_site_linked("about:home", "about:x.js") ==
              CTUI_WM_SCRIPTS_REFUSE,
      "another site's, a look-alike, other schemes refused");
}

/* which pages wait for a word, which run without one */
static void test_judged(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  ctui_wm_scripts_sites_decide("example.test", CTUI_WM_SCRIPT_SITE_ASK);
  CTUI_TEST_ASSERT(
      open_judged(p, &slot, SITE "/order") &&
          !strcmp(ctui_wm_scripts_slot_asks(&slot), "example.test"),
      "a site not decided: asked about, by its site");
  ctui_wm_scripts_slot_decide(&slot, p, 0, NULL, NULL);
  CTUI_TEST_ASSERT(slot.are == CTUI_WM_SCRIPTS_DECLINED && !p->scripted,
                   "not now: nothing runs");
  CTUI_TEST_ASSERT(!open_judged(p, &slot, SITE "/plain") &&
                       slot.are == CTUI_WM_SCRIPTS_NONE,
                   "a page without scripts: not asked about");
  ctui_wm_scripts_sites_decide("example.test", CTUI_WM_SCRIPT_SITE_NEVER);
  CTUI_TEST_ASSERT(!open_judged(p, &slot, SITE "/order") &&
                       slot.are == CTUI_WM_SCRIPTS_NONE,
                   "a site said never to: not asked");
  ctui_wm_scripts_sites_decide("example.test", CTUI_WM_SCRIPT_SITE_SESSION);
  CTUI_TEST_ASSERT(!open_judged(p, &slot, SITE "/order") &&
                       ctui_wm_scripts_slot_allowed(&slot),
                   "a site let run: no word wanted, the owner starts them");
  slot.are = CTUI_WM_SCRIPTS_UNJUDGED;
  CTUI_TEST_ASSERT(
      !ctui_wm_scripts_slot_judge(&slot, p, "https://other.test/page") &&
          slot.are == CTUI_WM_SCRIPTS_NONE,
      "a frame of another site's page: nothing runs");
  ctui_wm_scripts_sites_close();
  slot.are = CTUI_WM_SCRIPTS_UNJUDGED;
  CTUI_TEST_ASSERT(!ctui_wm_scripts_slot_judge(&slot, p, NULL) &&
                       slot.are == CTUI_WM_SCRIPTS_NONE,
                   "no decisions opened (the other apps): only Wikidot's "
                   "blocks run");
  ctui_wm_scripts_sites_open(g_path);
  ctui_wm_scripts_slot_drop(&slot);
}

/* a browser's order once the document's parsed; another site's refused;
 * what ran said once */
static void test_order(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  ctui_wm_scripts_sites_decide("example.test", CTUI_WM_SCRIPT_SITE_ALLOW);
  open_judged(p, &slot, SITE "/order");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  CTUI_TEST_ASSERT(p->scripted && ctui_wm_scripts_slot_running(&slot),
                   "let run: the page shown whole, its scripts running");
  CTUI_TEST_ASSERT(has_line(p, "inline 1, plain, inline 2 (defer ignored), "
                               "defer, async"),
                   "plain ones as they stand, then defer, then async");
  int ran = 0, refused = 0;
  CTUI_TEST_ASSERT(ctui_wm_scripts_slot_done(&slot, &ran, &refused) &&
                       ran == 6 && refused == 1 &&
                       !ctui_wm_scripts_slot_done(&slot, &ran, &refused),
                   "counts told once: 6 run, the tracker refused");
  CTUI_TEST_ASSERT(said(p, "track.js: not run") && !has_line(p, "tracked"),
                   "another site's said in the console, not run");

  /* reader mode: they stop; off again: let run again */
  CTUI_TEST_ASSERT(ctui_wm_scripts_slot_reader(&slot, p) &&
                       slot.are == CTUI_WM_SCRIPTS_PAUSED && !p->scripted &&
                       p->reader && !slot.s,
                   "reader mode on: the scripts stopped");
  show(p);
  CTUI_TEST_ASSERT(ctui_wm_scripts_slot_reader(&slot, p) &&
                       ctui_wm_scripts_slot_allowed(&slot) && !p->reader,
                   "reader mode off: let run again");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  CTUI_TEST_ASSERT(p->scripted && has_line(p, "inline 1, plain"),
                   "... and run again on the whole page");
  p->reader = 1;
  ctui_wm_scripts_slot_drop(&slot);
  CTUI_TEST_ASSERT(!ctui_wm_scripts_slot_reader(&slot, p),
                   "a slot with nothing of its own: the caller toggles");
}

/* linked scripts past the cap: refused, the rest go on */
static void test_cap(CTUI_WM_PAGE *p) {
  size_t n = CTUI_WM_SCRIPTS_LINKED_MAX + 1024;
  g_big = malloc(n + 1);
  static const char HEAD[] = "var big = 1; //";
  memcpy(g_big, HEAD, sizeof HEAD - 1);
  memset(g_big + sizeof HEAD - 1, 'x', n - (sizeof HEAD - 1));
  g_big[n] = '\0';
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/big");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  CTUI_TEST_ASSERT(has_line(p, "undefined small") &&
                       said(p, "big.js: not run (past 512 KB"),
                   "past the cap: refused and said, the small one runs");
  ctui_wm_scripts_slot_drop(&slot);
  free(g_big);
  g_big = NULL;
}

/* a sheet that comes after the scripts ran: the tree restyled, they
 * don't run again */
static void test_late_sheet(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/styled");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  long long g, t;
  int waits = ctui_wm_page_loading(p, &g, &t);
  pump(p, &slot);
  CTUI_TEST_ASSERT(waits && has_line(p, "written 1") &&
                       !has_line(p, "hidden by the sheet"),
                   "the sheet applied, the script's write kept, run once");
  CTUI_TEST_ASSERT(!said(p, "parsed again"), "not started over");
  ctui_wm_scripts_slot_drop(&slot);
}

/* the clipboard's (the UI's copy) */
static char g_copied[256];
static void ui_copy(void *ctx, const char *text) {
  (void)ctx;
  snprintf(g_copied, sizeof g_copied, "%s", text);
}

/* src run on p's scripts (opened on an allowed page), what they wait
 * for answered; the slot left running */
static void run_on(CTUI_WM_PAGE *p, CTUI_WM_SCRIPTS_SLOT *slot,
                   const char *src) {
  if (!slot->s) {
    fprintf(stderr, "no scripts to run on\n");
    return;
  }
  ctui_wm_scripts_run(slot->s, src, strlen(src), "test");
  pump(p, slot);
}

/* URL and URLSearchParams, against what browsers give */
static void test_url(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/net");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  static const char URLS[] =
      "const cases = ["
      " ['https://Example.ORG:443/a/./b/../c?x#y', undefined,"
      "  'https://example.org/a/c?x#y'],"
      " ['d/e', 'https://h.test/a/b/c', 'https://h.test/a/b/d/e'],"
      " ['../e', 'https://h.test/a/b/c', 'https://h.test/a/e'],"
      " ['/e?q', 'https://h.test/a/b?z#f', 'https://h.test/e?q'],"
      " ['?q', 'https://h.test/a/b?z#f', 'https://h.test/a/b?q'],"
      " ['#g', 'https://h.test/a/b?z#f', 'https://h.test/a/b?z#g'],"
      " ['', 'https://h.test/a/b?z#f', 'https://h.test/a/b?z'],"
      " ['//o.test/p', 'https://h.test/a', 'https://o.test/p'],"
      " ['http://h.test:8080', undefined, 'http://h.test:8080/'],"
      " ['http://h.test:80/', undefined, 'http://h.test/'],"
      " ['https://h.test/a b/\u00e9', undefined,"
      "  'https://h.test/a%20b/%C3%A9'],"
      " ['mailto:me@h.test', undefined, 'mailto:me@h.test'],"
      " ['https://u:pw@h.test/', undefined, 'https://u:pw@h.test/'],"
      "];"
      "let ok = 0, bad = [];"
      "for (const [u, b, want] of cases) {"
      "  let got; try { got = new URL(u, b).href; } catch (e) { got = 'threw'; }"
      "  if (got === want) ok++; else bad.push(u + ' -> ' + got);"
      "}"
      "let threw = 0;"
      "for (const u of ['nope', '/rel', 'https://']) {"
      "  try { new URL(u); } catch (e) { threw += e instanceof TypeError; }"
      "}"
      "const u = new URL('https://h.test/p?a=1&b=two+words&a=3#h');"
      "const sp = u.searchParams;"
      "const parts = [u.origin, u.host, u.pathname, u.search, u.hash,"
      "  sp.get('a'), sp.getAll('a').join('/'), sp.get('b'), sp.has('c')];"
      "sp.append('c', 'x&y'); sp.delete('a');"
      "parts.push(u.href);"
      "u.search = '?z=1'; parts.push(sp.get('z'));"
      "const q = new URLSearchParams({k: 'v w', n: 1});"
      "parts.push(q.toString(), [...new URLSearchParams('?x=1&y')].join(';'));"
      "document.getElementById('out').textContent ="
      "  'URL ' + ok + '/' + cases.length + ' threw ' + threw + ' ' +"
      "  bad.join(' | ') + ' ' + parts.join(' ');";
  run_on(p, &slot, URLS);
  CTUI_TEST_ASSERT(has_line(p, "URL 13/13 threw 3"),
                   "URL: absolute, relative, dot segments, ports, escapes, "
                   "opaque; bad ones throw");
  CTUI_TEST_ASSERT(
      has_line(p, "https://h.test h.test /p ?a=1&b=two+words&a=3 #h 1 1/3 "
                  "two words false"),
      "URL's parts and its searchParams read");
  CTUI_TEST_ASSERT(has_line(p, "https://h.test/p?b=two+words&c=x%26y#h 1 "
                               "k=v+w&n=1 x,1;y,"),
                   "searchParams changed: the URL with them; built from an "
                   "object, a string");
  ctui_wm_scripts_slot_drop(&slot);
}

/* XMLHttpRequest and fetch onto the page's site; another site's
 * refused; FormData, headers, abort */
static void test_network(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/net");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  static const char XHR[] =
      "{"
      "const out = document.getElementById('out'); const seen = [];"
      "const x = new XMLHttpRequest();"
      "x.onreadystatechange = () => seen.push(x.readyState);"
      "x.onload = () => { const j = JSON.parse(x.responseText);"
      "  out.textContent = 'xhr ' + x.status + ' ' + j.method + ' ' + j.url +"
      "  ' ' + x.getResponseHeader('Content-Type') + ' ' + seen.join('') +"
      "  ' ' + (x.responseURL === j.url); };"
      "x.open('GET', '/api/echo?x=1'); x.send();"
      "out.textContent = 'sent ' + x.readyState;}";
  ctui_wm_scripts_run(slot.s, XHR, strlen(XHR), "xhr");
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "sent 1"), "XHR: sent, not answered yet");
  pump(p, &slot);
  CTUI_TEST_ASSERT(has_line(p, "xhr 200 GET " SITE "/api/echo?x=1 "
                               "application/json 1234 true"),
                   "... answered: status, body, type, the states in order");
  CTUI_TEST_ASSERT(said(p, "") && p->nreqs > 0 &&
                       p->reqs[p->nreqs - 1].kind == 'x',
                   "in the dev console's Network as a script's request");

  static const char FETCH[] =
      "{"
      "fetch('" STATIC "/api/post', {method: 'post',"
      " headers: {'Content-Type': 'application/json', 'X-Mine': 'm',"
      "  'Cookie': 'forged=1'},"
      " body: JSON.stringify({a: 1})})"
      ".then(r => r.json().then(j => document.getElementById('out')"
      ".textContent = 'fetch ' + r.ok + ' ' + r.status + ' ' + j.method +"
      " ' ' + j.type + ' ' + j.body + ' ' + j.headers));}";
  run_on(p, &slot, FETCH);
  CTUI_TEST_ASSERT(has_line(p, "fetch true 200 POST application/json 7 "
                               "x-mine: m|"),
                   "fetch: a POST to the site's other host, its type and "
                   "own header sent, a forbidden one (Cookie) not");

  static const char FORM[] =
      "{"
      "const fd = new FormData(document.getElementById('f'));"
      "fetch('/api/form', {method: 'POST', body: fd})"
      ".then(r => r.json()).then(j => document.getElementById('out')"
      ".textContent = 'form ' + [...fd.keys()].join(',') + ' ' + j.type);}";
  run_on(p, &slot, FORM);
  CTUI_TEST_ASSERT(has_line(p, "form q,c,s application/x-www-form-urlencoded"),
                   "FormData from a form: its fields as a browser sends "
                   "them (no submit, an unchecked box left out)");

  static const char REFUSED[] =
      "{"
      "const o = document.getElementById('out');"
      "fetch('https://other.test/api/x').then(() => o.textContent = 'went',"
      " e => { o.textContent = 'refused ' + (e instanceof TypeError);"
      "  const x = new XMLHttpRequest(); x.open('GET', 'https://other.test/');"
      "  x.onerror = () => o.textContent += ' xhr error ' + x.status;"
      "  x.send(); });}";
  run_on(p, &slot, REFUSED);
  CTUI_TEST_ASSERT(has_line(p, "refused true xhr error 0") &&
                       said(p, "other.test/api/x: refused"),
                   "another site: a network error in the script, said in "
                   "the console");

  static const char ABORT[] =
      "{"
      "const o = document.getElementById('out');"
      "const c = new AbortController();"
      "let xa = '';"
      "fetch('/api/slow', {signal: c.signal}).then(() => o.textContent ="
      " 'came', e => o.textContent = 'aborted ' + e.name + xa);"
      "c.abort();"
      "const x = new XMLHttpRequest(); x.open('GET', '/api/x');"
      "x.onabort = () => xa = ' xhr aborted ' + x.readyState;"
      "x.send(); x.abort();}";
  run_on(p, &slot, ABORT);
  CTUI_TEST_ASSERT(has_line(p, "aborted AbortError xhr aborted 4") &&
                       !has_line(p, "came"),
                   "aborted: fetch rejects, XHR says so; no answer later");
  ctui_wm_scripts_slot_drop(&slot);
}

/* document.cookie: the site's own, without its HttpOnly ones; written
 * ones sent */
static void test_cookie(CTUI_WM_PAGE *p, CTUI_WM_COOKIES *jar) {
  ctui_wm_cookies_decide(jar, "example.test", CTUI_WM_COOKIES_ALLOW);
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/net");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  static const char LOGIN[] =
      "{"
      "fetch('/api/login').then(() => {"
      "  const before = document.cookie;"
      "  document.cookie = 'mine=1; path=/';"
      "  document.cookie = 'sid=stolen';"
      "  document.cookie = 'evil=1; HttpOnly';"
      "  document.getElementById('out').textContent = 'cookie [' + before +"
      "   '] [' + document.cookie + ']';"
      "  return fetch('/api/echo'); });}";
  run_on(p, &slot, LOGIN);
  CTUI_TEST_ASSERT(has_line(p, "cookie [theme=dark] [theme=dark; mine=1]"),
                   "the HttpOnly one hidden; one written read back; an "
                   "HttpOnly one neither replaced nor made");
  CTUI_TEST_ASSERT(strstr(g_cookie_seen, "sid=secret") &&
                       strstr(g_cookie_seen, "mine=1") &&
                       !strstr(g_cookie_seen, "evil"),
                   "the requests carry the site's cookies, the written one "
                   "too");
  ctui_wm_scripts_slot_drop(&slot);
}

/* the link written as text selected: 1, 0 none */
static int select_text(CTUI_WM_PAGE *p, const char *text) {
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  for (int l = 0; d && l < p->view.lines.nlinks; l++) {
    int e = ctui_wm_markup_link_node(p->view.doc, &p->view.lines, l);
    CTUI_WM_BUF b = {0};
    if (e > 0) {
      ctui_wm_dom_text_content(d, e, &b);
    }
    int is = b.s && !strcmp(b.s, text);
    free(b.s);
    if (is) {
      p->view.sel = l;
      return 1;
    }
  }
  return 0;
}

/* a news site's comments: clicks on its links reach its one listener,
 * which keeps them from being followed, folds, votes over the network */
static void test_news(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/news");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  CTUI_TEST_ASSERT(has_line(p, "the first comment's words") &&
                       select_text(p, "[-]"),
                   "the comment shown, its fold link selected");
  int r = ctui_wm_page_follow(p);
  show(p);
  CTUI_TEST_ASSERT(r == CTUI_WM_PAGE_DONE && !p->job &&
                       !has_line(p, "the first comment's words") &&
                       has_line(p, "[2 more]"),
                   "a click: folded by the page's listener, not followed");
  CTUI_TEST_ASSERT(select_text(p, "vote"), "the vote link");
  r = ctui_wm_page_follow(p);
  pump(p, &slot);
  CTUI_TEST_ASSERT(r == CTUI_WM_PAGE_DONE &&
                       has_line(p, "voted " SITE "/api/vote?id=7&how=up") &&
                       !strcmp(p->cur.url, SITE "/news"),
                   "a vote: sent in the background, the page stays");
  ctui_wm_scripts_slot_drop(&slot);
}

/* the control with id selected: its node, -1 none */
static int select_id(CTUI_WM_PAGE *p, const char *id) {
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  for (int l = 0; d && l < p->view.lines.nlinks; l++) {
    int e = ctui_wm_markup_link_node(p->view.doc, &p->view.lines, l);
    const char *x = e > 0 ? ctui_wm_dom_attr(d, e, "id") : NULL;
    if (x && !strcmp(x, id)) {
      p->view.sel = l;
      return e;
    }
  }
  return -1;
}

/* a search's suggestions: typed, fetched, listed, one picked sends the
 * form */
static void test_suggest(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/suggest-page");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  CTUI_TEST_ASSERT(select_id(p, "q") > 0, "the search field");
  p->field = ctui_wm_markup_control(p->view.doc, p->view.sel);
  ctui_wm_page_field_typed(p, "li", 0);
  pump(p, &slot);
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  int ul = -1;
  for (int e = 0; d && (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0;) {
    ul = d->nodes[e].type == CTUI_WM_DOM_ELEM &&
                 !strcmp(ctui_wm_dom_name(d, e), "ul")
             ? e
             : ul;
  }
  const char *n = ul >= 0 ? ctui_wm_dom_attr(d, ul, "data-n") : NULL;
  CTUI_TEST_ASSERT(has_line(p, "linux-lts") && n && !strcmp(n, "3 li"),
                   "typed: the names fetched and listed, the fragment's "
                   "children put in, not the fragment");
  g_went[0] = '\0';
  CTUI_TEST_ASSERT(select_text(p, "linux-zen"), "a name's link");
  ctui_wm_page_follow(p);
  CTUI_TEST_ASSERT(!strcmp(g_went, SITE "/packages/?q=linux-zen"),
                   "picked: the form sent as its GET (%s)", g_went);
  ctui_wm_scripts_slot_drop(&slot);
}

/* events: down through the capturing listeners, the target, up to the
 * window; the keys held and where the click was */
static void test_events(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/events");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  CTUI_TEST_ASSERT(select_text(p, "go"), "the link");
  ctui_wm_page_input(p, CTUI_MOD_CTRL, 3, 5, 0);
  int r = ctui_wm_page_follow(p);
  ctui_wm_page_input(p, 0, -1, -1, 0);
  show(p);
  CTUI_TEST_ASSERT(r == CTUI_WM_PAGE_DONE && !p->job &&
                       has_line(p, "doc-capture 1 link 2 true false 24,80 0 "
                                   "box 3 window 3 true"),
                   "capture, target, bubbling to the window, which "
                   "cancels it; ctrl held, at cell 3,5 = 24,80 px");
  CTUI_TEST_ASSERT(select_text(p, "stop"), "the other link");
  r = ctui_wm_page_follow(p);
  show(p);
  CTUI_TEST_ASSERT(r == CTUI_WM_PAGE_DONE && !p->job &&
                       has_line(p, "doc-capture 1 box-capture stops") &&
                       !has_line(p, "stops link"),
                   "stopped while capturing: nothing below hears it");
  ctui_wm_scripts_slot_drop(&slot);
}

/* the DOM's gaps (j1c): observers, the viewport and @media, computed
 * styles, the clipboard, history, <select>, the HTML...Element names */
static void test_dom(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/dom");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  static const char MUT[] =
      "{ const out = document.getElementById('out'), box ="
      " document.getElementById('box'); const got = [];"
      "new MutationObserver((recs) => { for (const r of recs) got.push(r.type"
      " + ':' + (r.attributeName || r.addedNodes.length + '+' +"
      " r.removedNodes.length) + ':' + r.oldValue);"
      " out.textContent = got.join(' '); })"
      ".observe(box, {subtree: true, childList: true, attributes: true,"
      " attributeOldValue: true, attributeFilter: ['class']});"
      "box.appendChild(document.createElement('i'));"
      "document.getElementById('shout').className = 'big';"
      "document.getElementById('shout').title = 'not watched';"
      "box.lastChild.remove(); }";
  run_on(p, &slot, MUT);
  CTUI_TEST_ASSERT(has_line(p, "childList:1+0:null attributes:class:null "
                               "childList:0+1:null"),
                   "MutationObserver: added, an attribute (filtered, its "
                   "old value), removed -- one batch after the script");
  static const char SEEN[] =
      "{ const out = document.getElementById('out'); const got = [];"
      "new IntersectionObserver((es) => { got.push('io ' + es[0].isIntersecting"
      " + ' ' + es[0].intersectionRatio); out.textContent = got.join(' '); })"
      ".observe(document.getElementById('box'));"
      "new ResizeObserver((es) => { got.push('ro ' + es[0].contentRect.width);"
      " out.textContent = got.join(' '); })"
      ".observe(document.getElementById('box'));"
      "const mq = matchMedia('(max-width: 700px)');"
      "mq.addEventListener('change', (e) => { got.push('mq ' + e.matches);"
      " out.textContent = got.join(' '); });"
      "addEventListener('resize', () => got.push('resize ' + innerWidth));"
      "got.push('w ' + innerWidth + ' ' + mq.matches + ' ' +"
      " matchMedia('(min-width: 2000px)').matches); }";
  run_on(p, &slot, SEEN);
  int t = 0;
  ctui_wm_scripts_slot_tick(&slot, p, 1LL << 41, &t);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "w 640 true false io true 1 ro 640"),
                   "the viewport as @media sees it; everything intersects; "
                   "a size told at the start");
  ctui_wm_markup_set_viewport(120, 25, 0);
  ctui_wm_scripts_slot_resized(&slot);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "resize 960 mq false ro 960"),
                   "resized: the window told, the query that changed, the "
                   "ResizeObserver");
  ctui_wm_markup_set_viewport(80, 25, 0);
  static const char STYLE[] =
      "{ const g = getComputedStyle(document.getElementById('g'));"
      "const l = getComputedStyle(document.getElementById('shout'));"
      "const sel = document.getElementById('sel');"
      "const o = document.createElement('option'); o.text = 'c';"
      "sel.add(o); sel.selectedIndex = 2;"
      "document.getElementById('out').textContent = [g.display, g['display'],"
      " l.fontWeight, l.getPropertyValue('font-weight'),"
      " sel.options.length, sel.value, sel.options.selectedIndex,"
      " document.getElementById('in').isContentEditable,"
      " sel instanceof HTMLSelectElement, sel instanceof HTMLLinkElement,"
      " sel instanceof HTMLElement].join(' '); }";
  run_on(p, &slot, STYLE);
  CTUI_TEST_ASSERT(has_line(p, "none none 700 700 3 c 2 true true false true"),
                   "computed: the sheet's display and weight; <select>'s "
                   "options; contenteditable; HTML...Element by tag");
  static const char COPY[] =
      "{ const out = document.getElementById('out');"
      "navigator.clipboard.writeText('outside').then(() => out.textContent ="
      " 'copied outside', () => out.textContent = 'refused outside');"
      "document.getElementById('copy').addEventListener('click', (e) => {"
      " e.preventDefault(); navigator.clipboard.writeText('inside'); }); }";
  run_on(p, &slot, COPY);
  CTUI_TEST_ASSERT(has_line(p, "refused outside") && !g_copied[0] &&
                       said(p, "clipboard: not copied"),
                   "the clipboard: not from a script on its own");
  CTUI_TEST_ASSERT(select_text(p, "copy"), "the copy link");
  ctui_wm_page_follow(p);
  CTUI_TEST_ASSERT(!strcmp(g_copied, "inside"), "... in the user's click");
  static const char HIST[] =
      "{ history.pushState({n: 1}, '', '/dom/two?x=1');"
      "let bad = 'no';"
      "try { history.replaceState(null, '', 'https://other.test/'); }"
      " catch (e) { bad = e.name; }"
      "document.getElementById('out').textContent = 'history ' +"
      " history.length + ' ' + history.state.n + ' ' + location.pathname +"
      " location.search + ' ' + bad; }";
  run_on(p, &slot, HIST);
  CTUI_TEST_ASSERT(has_line(p, "history 2 1 /dom/two?x=1 SecurityError") &&
                       !strcmp(p->cur.url, SITE "/dom/two?x=1") && !p->job,
                   "pushState: the address changed, nothing loaded; another "
                   "origin refused");
  ctui_wm_scripts_slot_drop(&slot);
}

int main(void) {
  ctui_log_init(E_ALL);
  snprintf(g_dir, sizeof g_dir, "/tmp/pagescripts-XXXXXX");
  if (!mkdtemp(g_dir)) {
    return 1;
  }
  snprintf(g_path, sizeof g_path, "%s/state/script-sites", g_dir);
  g_comp = ctui_compositor_create(20, 200);
  g_w = ctui_widget_make(0, 0, 200, 20, NULL, NULL, NULL);
  ctui_widget_init(&g_w, g_comp);
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(&NET, 2, NULL);
  CTUI_WM_COOKIES *jar = ctui_wm_cookies_new(NULL, NULL);
  ctui_wm_fetch_cookies(fx, jar);
  CTUI_WM_PAGE p;
  ctui_wm_page_init(&p, fx);
  p.reader = 1;
  test_sites();
  test_judged(&p);
  test_order(&p);
  test_cap(&p);
  test_late_sheet(&p);
  test_url(&p);
  test_network(&p);
  test_cookie(&p, jar);
  test_news(&p);
  test_suggest(&p);
  test_events(&p);
  test_dom(&p);
  ctui_wm_page_free(&p);
  ctui_wm_fetch_free(fx);
  ctui_wm_scripts_sites_close();
  ctui_wm_scripts_storage_clear();
  ctui_compositor_free(g_comp);
  unlink(g_path);
  char dir[128];
  snprintf(dir, sizeof dir, "%s/state", g_dir);
  rmdir(dir);
  rmdir(g_dir);
  return ctui_test_summary();
}
