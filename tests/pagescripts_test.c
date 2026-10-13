/* scripts on ordinary pages (notes/js-subset.md j1a: src/webview/
 * scripts_slot.c over scripts.c and plugins/qjs): the sites' decisions
 * and their file, which pages are asked about, which linked scripts are
 * fetched, the order a browser runs them in, the cap on their bytes,
 * reader mode stopping them, a sheet that comes late restyling the tree
 * they hold; j1's rest: a synchronous XHR, replies' headers, multipart
 * FormData, a POST form.submit(), popstate on Back, [tabindex] stops,
 * the filter lists */
#define _POSIX_C_SOURCE 200809L

#include "base/sha2.h"
#include "jsdom.h"
#include "markup/view.h"
#include "web/cookies.h"
#include "web/fetch.h"
#include "web/filter.h"
#include "web/page.h"
#include "webview/scripts.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* --- a site and its files, fetched --- */

#define SITE "https://www.example.test"
#define STATIC "https://static.example.test"
/* "var cdn = 1;"'s SHA-256, as integrity= writes it */
#define CDN_SHA256 "4D/CphhMSEoLDw+aqIROC3qJAhM5CfmcTDIi8TRoh2w="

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
    {SITE "/hover", "text/html",
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<p id=out>-</p><p><span id=t>point here</span> and beside</p>"
     "<script>const t = document.getElementById('t'), log = [];"
     "t.onmouseover = (e) => log.push('over ' + e.target.id + ' ' +"
     " t.matches(':hover') + ' ' + document.querySelectorAll(':hover')"
     ".length);"
     "t.addEventListener('mouseenter', () => log.push('enter'));"
     "t.addEventListener('mouseleave', () => { log.push('leave');"
     " document.getElementById('out').textContent = log.join(', '); });"
     "</script>"},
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
    {SITE "/more", "text/html",
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<p id=out>-</p>"
     "<form id=pf method=post action=\"/api/submit\"><input name=a "
     "value=\"1 2\"><textarea name=t>x</textarea></form>"
     "<form id=mf method=post enctype=multipart/form-data "
     "action=\"/api/submit\"><input name=b value=z></form>"
     "<form id=xf method=post action=\"https://other.test/x\">"
     "<input name=c value=1></form>"
     "<div id=t1 tabindex=0>first stop</div>"
     "<div tabindex=0><a href=\"/x\">inner link</a></div>"
     "<div tabindex=-1>skipped box</div>"
     "<script>var ready = 1;</script>"},
    {SITE "/filtered", "text/html",
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<p id=out>-</p>"
     "<script src=\"/js/plausible.outbound-links.js\"></script>"
     "<script src=\"/mine.js\"></script>"
     "<script src=\"" STATIC "/stats.js\"></script>"
     "<script>document.getElementById('out').textContent = 'ran ' +"
     " [typeof pl, typeof mine, typeof stats].join(' ');</script>"},
    {SITE "/adpage", "text/html",
     "<link rel=stylesheet href=\"https://ads.example.test/a.css\">"
     "<link rel=stylesheet href=\"/late.css\">"
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<img src=\"https://ads.example.test/p.png\" alt=ad>"
     "<img src=\"https://ads.example.test/p.png\" alt=again>"
     "<p class=gone>hidden by its own sheet</p>"},
    {"https://ads.example.test/a.css", "text/css", "p { display: none }"},
    {SITE "/standin", "text/html",
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<p id=out>-</p><p id=out2>-</p>"
     "<script src=\"/ga.js\"></script>"
     "<script>ga('send', 'pageview', {hitCallback: function () {"
     " document.getElementById('out').textContent = 'called back'; }});"
     "fetch('/api/track').then(function (r) { return r.json(); }).then("
     "function (j) { document.getElementById('out2').textContent = 'json ' +"
     " JSON.stringify(j); }, function () {"
     " document.getElementById('out2').textContent = 'failed'; });"
     "</script>"},
    {SITE "/clean?a=1", "text/html",
     "<p>the cleaned page, with words enough to be a document.</p>"},
    {SITE "/hidepage", "text/html",
     "<style>#keep { display: block !important }</style>"
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<div class=ad-box id=keep>an advert box</div>"
     "<div class=content>the article's words stay</div>"},
    {"https://blocked.example.test/", "text/html",
     "<p>the blocked site's page itself, with words enough.</p>"},
    {SITE "/js/plausible.outbound-links.js", "text/javascript", "var pl = 1;"},
    {SITE "/mine.js", "text/javascript", "var mine = 1;"},
    {STATIC "/stats.js", "text/javascript", "var stats = 1;"},
    {SITE "/inserted", "text/html",
     "<p>A page of the site's own, with words enough to be a document.</p>"
     "<p id=out>-</p><p id=gone>hidden by an inserted sheet</p>"
     "<script>var log = [];"
     "function add(src, sri, nm) { var s = document.createElement('script');"
     " s.src = src; if (sri) s.integrity = sri;"
     " s.onload = function () { log.push(nm + ' load'); };"
     " s.onerror = function () { log.push(nm + ' error'); };"
     " document.head.appendChild(s); }"
     "add('/own.js', null, 'own');"
     "add('https://other.test/x.js', null, 'other');"
     "add('https://code.jquery.com/jquery-9.js', 'sha256-" CDN_SHA256 "', "
     "'cdn');"
     /* the strongest hash decides: its sha384 is wrong */
     "add('/own.js?bad', 'sha384-AAAA sha256-" CDN_SHA256 "', 'bad');"
     "var t = document.createElement('script');"
     "t.text = \"log.push('inline ' + (document.currentScript === t))\";"
     "document.body.appendChild(t);"
     "var d = document.createElement('div');"
     "d.innerHTML = \"<script>log.push('innerHTML ran')<\\/script>\";"
     "document.body.appendChild(d);"
     "var st = document.createElement('style');"
     "st.textContent = '#gone { display: none }';"
     "document.head.appendChild(st);"
     "log.push('sync done');</script>"},
    {SITE "/own.js", "text/javascript",
     "log.push('own ran ' + document.currentScript.getAttribute('src'));"},
    {SITE "/own.js?bad", "text/javascript", "var cdn = 1;"},
    {"https://code.jquery.com/jquery-9.js", "text/javascript", "var cdn = 1;"},
};

/* a body as JSON's string (quotes, backslashes, line ends escaped) */
static void json_text(char *out, size_t cap, const char *b, size_t n) {
  size_t k = 0;
  for (size_t i = 0; i < n && k + 3 < cap; i++) {
    char c = b[i];
    if (c == '"' || c == '\\') {
      out[k++] = '\\';
      out[k++] = c;
    } else if (c == '\r' || c == '\n') {
      out[k++] = '\\';
      out[k++] = c == '\r' ? 'r' : 'n';
    } else if ((unsigned char)c >= 0x20) {
      out[k++] = c;
    }
  }
  out[k] = '\0';
}

/* the last request's Cookie header, as the server saw it */
static char g_cookie_seen[512];

/* the requests to the filters' blocked hosts that reached the server */
static int g_ads_asked;

static int net_http_one(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                        char *err, size_t cap) {
  memset(rep, 0, sizeof *rep);
  g_ads_asked += strstr(req->url, "ads.example.test") != NULL ||
                 strstr(req->url, "blocked.example.test") != NULL;
  const char *type = NULL, *body = NULL;
  for (size_t i = 0; i < sizeof FILES / sizeof *FILES; i++) {
    if (!strcmp(req->url, FILES[i].url)) {
      type = FILES[i].type;
      body = FILES[i].body;
    }
  }
  if (!strcmp(req->url, SITE "/out")) {
    /* a redirect to the blocked site, asked of the hook as net.c does */
    char to[256] = "";
    if (req->hop && req->hop(req->hop_ctx, "https://blocked.example.test/", to,
                             sizeof to, err, cap) != 0) {
      return -1;
    }
    snprintf(err, cap, "followed");
    return -1;
  }
  if (!strcmp(req->url, SITE "/big.js")) {
    type = "text/javascript";
    body = g_big;
  }
  char echo[4096], extra[256] = "";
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
    char text[2048] = "";
    if (req->body && req->body_len < 900) {
      json_text(text, sizeof text, req->body, req->body_len);
    }
    snprintf(echo, sizeof echo,
             "{\"method\":\"%s\",\"url\":\"%s\",\"type\":\"%s\","
             "\"body\":%zu,\"headers\":\"%s\",\"cookie\":\"%s\","
             "\"text\":\"%s\"}",
             req->method ? req->method : "GET", req->url,
             req->content_type ? req->content_type : "", req->body_len, hdrs,
             cookie, text);
    type = "application/json";
    body = echo;
    snprintf(extra, sizeof extra, "X-Test: yes\r\n");
    if (strstr(req->url, "/api/login")) {
      snprintf(extra, sizeof extra,
               "X-Test: yes\r\n"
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

/* the fake server answers one request at a time: the fetch workers call
 * it in parallel, and its globals (the last request, what was posted)
 * aren't theirs to race on */
static int net_http(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                    char *err, size_t cap) {
  static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&one);
  int rc = net_http_one(req, rep, err, cap);
  pthread_mutex_unlock(&one);
  return rc;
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
    .reply = ctui_wm_qjs_reply,
};

/* where a script sent the page (ui.go) */
static char g_went[512];
static void ui_go(void *ctx, const char *url) {
  (void)ctx;
  snprintf(g_went, sizeof g_went, "%s", url);
}
static void ui_copy(void *ctx, const char *text);
/* the page a script's POST form waits in (ui.post) */
static CTUI_WM_PAGE *g_posted;
static void ui_post(void *ctx, CTUI_WM_PAGE *p) {
  (void)ctx;
  g_posted = p;
}
/* where a script opened a window of its own (ui.open) */
static char g_opened[512];
static void ui_open(void *ctx, const char *url) {
  (void)ctx;
  snprintf(g_opened, sizeof g_opened, "%s", url);
}
/* the sites' decisions and localStorage, the app's */
static CTUI_WM_SCRIPT_SITES g_sites;
static CTUI_WM_SCRIPT_STORAGE g_store;
/* the app's filter lists, the pages' */
static CTUI_WM_FILTER_APP g_fa;
static const CTUI_WM_SCRIPT_UI UI = {.go = ui_go,
                                     .copy = ui_copy,
                                     .post = ui_post,
                                     .open = ui_open,
                                     .storage = &g_store};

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
  return ctui_wm_scripts_slot_judge(slot, p, NULL, &g_sites);
}

static char g_dir[64];
static char g_path[128];

/* the decisions kept in a file, read back; a session's not written;
 * "off"; what a page's linked script is */
static void test_sites(void) {
  CTUI_TEST_ASSERT(ctui_wm_scripts_sites_open(&g_sites, g_path) == 0 &&
                       ctui_wm_scripts_sites_on(&g_sites) &&
                       ctui_wm_scripts_sites_policy(&g_sites, "example.test") ==
                           CTUI_WM_SCRIPT_SITE_ASK,
                   "no file yet: every site asked about");
  ctui_wm_scripts_sites_decide(&g_sites, "example.test",
                               CTUI_WM_SCRIPT_SITE_ALLOW);
  ctui_wm_scripts_sites_decide(&g_sites, "tracker.test",
                               CTUI_WM_SCRIPT_SITE_NEVER);
  ctui_wm_scripts_sites_decide(&g_sites, "once.test",
                               CTUI_WM_SCRIPT_SITE_SESSION);
  ctui_wm_scripts_sites_close(&g_sites);
  CTUI_TEST_ASSERT(!ctui_wm_scripts_sites_on(&g_sites), "closed: off");
  ctui_wm_scripts_sites_open(&g_sites, g_path);
  char l0[64] = "", l1[64] = "", l2[64] = "";
  ctui_wm_scripts_sites_list(&g_sites, 0, l0, sizeof l0);
  ctui_wm_scripts_sites_list(&g_sites, 1, l1, sizeof l1);
  CTUI_TEST_ASSERT(ctui_wm_scripts_sites_policy(&g_sites, "example.test") ==
                           CTUI_WM_SCRIPT_SITE_ALLOW &&
                       ctui_wm_scripts_sites_policy(&g_sites, "tracker.test") ==
                           CTUI_WM_SCRIPT_SITE_NEVER &&
                       ctui_wm_scripts_sites_policy(&g_sites, "once.test") ==
                           CTUI_WM_SCRIPT_SITE_ASK &&
                       !strcmp(l0, "allow example.test") &&
                       !strcmp(l1, "never tracker.test") &&
                       !ctui_wm_scripts_sites_list(&g_sites, 2, l2, sizeof l2),
                   "read back: allow and never kept, this-time gone");
  ctui_wm_scripts_sites_decide(&g_sites, "example.test",
                               CTUI_WM_SCRIPT_SITE_SESSION);
  ctui_wm_scripts_sites_set_off(&g_sites, 1);
  ctui_wm_scripts_sites_close(&g_sites);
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
  ctui_wm_scripts_sites_open(&g_sites, g_path);
  CTUI_TEST_ASSERT(ctui_wm_scripts_sites_off(&g_sites) &&
                       ctui_wm_scripts_sites_policy(&g_sites, "other.test") ==
                           CTUI_WM_SCRIPT_SITE_NEVER,
                   "off: no site runs");
  ctui_wm_scripts_sites_set_off(&g_sites, 0);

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
  ctui_wm_scripts_sites_decide(&g_sites, "example.test",
                               CTUI_WM_SCRIPT_SITE_ASK);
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
  ctui_wm_scripts_sites_decide(&g_sites, "example.test",
                               CTUI_WM_SCRIPT_SITE_NEVER);
  CTUI_TEST_ASSERT(!open_judged(p, &slot, SITE "/order") &&
                       slot.are == CTUI_WM_SCRIPTS_NONE,
                   "a site said never to: not asked");
  ctui_wm_scripts_sites_decide(&g_sites, "example.test",
                               CTUI_WM_SCRIPT_SITE_SESSION);
  CTUI_TEST_ASSERT(!open_judged(p, &slot, SITE "/order") &&
                       ctui_wm_scripts_slot_allowed(&slot),
                   "a site let run: no word wanted, the owner starts them");
  slot.are = CTUI_WM_SCRIPTS_UNJUDGED;
  CTUI_TEST_ASSERT(!ctui_wm_scripts_slot_judge(
                       &slot, p, "https://other.test/page", &g_sites) &&
                       slot.are == CTUI_WM_SCRIPTS_NONE,
                   "a frame of another site's page: nothing runs");
  ctui_wm_scripts_sites_close(&g_sites);
  slot.are = CTUI_WM_SCRIPTS_UNJUDGED;
  CTUI_TEST_ASSERT(!ctui_wm_scripts_slot_judge(&slot, p, NULL, &g_sites) &&
                       slot.are == CTUI_WM_SCRIPTS_NONE,
                   "no decisions opened (the other apps): only Wikidot's "
                   "blocks run");
  ctui_wm_scripts_sites_open(&g_sites, g_path);
  ctui_wm_scripts_slot_drop(&slot);
}

/* a page source's (ctui-web's wiki articles through their API) */
static int real_resolve(void *ctx, const char *url, char *out, size_t cap) {
  (void)ctx, (void)url, (void)out, (void)cap;
  return 0;
}

static int real_of(void *ctx, const char *url) {
  (void)ctx;
  return strstr(url, "/plain") != NULL;
}

/* a page the source made, its own page with scripts: asked about by its
 * site, never run (the owner fetches the real one) */
static void test_real(CTUI_WM_PAGE *p) {
  static const CTUI_WM_PAGE_SOURCE src = {.resolve = real_resolve,
                                          .real = real_of};
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  p->src = &src;
  ctui_wm_scripts_sites_decide(&g_sites, "example.test",
                               CTUI_WM_SCRIPT_SITE_ASK);
  CTUI_TEST_ASSERT(
      open_judged(p, &slot, SITE "/plain") && slot.real &&
          !strcmp(ctui_wm_scripts_slot_asks(&slot), "example.test"),
      "the source's page of a scripted one: asked about");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  CTUI_TEST_ASSERT(slot.are == CTUI_WM_SCRIPTS_DECLINED && !p->scripted,
                   "let run: nothing runs on the source's page");
  ctui_wm_scripts_sites_decide(&g_sites, "example.test",
                               CTUI_WM_SCRIPT_SITE_ALLOW);
  CTUI_TEST_ASSERT(!open_judged(p, &slot, SITE "/order") && !slot.real &&
                       ctui_wm_scripts_slot_allowed(&slot),
                   "a page with scripts of its own: not the source's");
  p->src = NULL;
  ctui_wm_scripts_slot_drop(&slot);
  CTUI_TEST_ASSERT(!open_judged(p, &slot, SITE "/plain") &&
                       slot.are == CTUI_WM_SCRIPTS_NONE,
                   "no source: a page without scripts isn't asked about");
  ctui_wm_scripts_sites_decide(&g_sites, "example.test",
                               CTUI_WM_SCRIPT_SITE_ASK);
  ctui_wm_scripts_slot_drop(&slot);
}

/* a browser's order once the document's parsed; another site's refused;
 * what ran said once */
static void test_order(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  ctui_wm_scripts_sites_decide(&g_sites, "example.test",
                               CTUI_WM_SCRIPT_SITE_ALLOW);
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
                       said(p, "big.js: not run (past 2048 KB"),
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
      "fd.append('f', new Blob(['hi'], {type: 'text/plain'}), 'h.txt');"
      "fetch('/api/form', {method: 'POST', body: fd})"
      ".then(r => r.json()).then(j => document.getElementById('out')"
      ".textContent = 'form ' + [...fd.keys()].join(',') + ' ' +"
      " j.type.split(';')[0] + ' ' +"
      " /name=\"q\"\\r\\n\\r\\na b\\r\\n/.test(j.text) + ' ' +"
      " /name=\"f\"; filename=\"h.txt\"\\r\\nContent-Type: text\\/plain"
      "\\r\\n\\r\\nhi\\r\\n/.test(j.text) + ' ' +"
      " j.text.endsWith('--\\r\\n') + ' ' + fd.get('f').name + ' ' +"
      " fd.get('f').size);}";
  run_on(p, &slot, FORM);
  CTUI_TEST_ASSERT(has_line(p, "form q,c,s,f multipart/form-data true true "
                               "true h.txt 2"),
                   "FormData from a form: its fields as a browser sends "
                   "them (multipart; no submit, an unchecked box left out), "
                   "a Blob as a file part");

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

/* j1's rest: a synchronous XHR, the replies' headers, a POST
 * form.submit(), popstate on Back, [tabindex] stops */
static void test_more(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/more");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  static const char SYNC[] =
      "{ const x = new XMLHttpRequest(); let st = [];"
      "x.onreadystatechange = () => st.push(x.readyState);"
      "x.open('GET', '/api/login', false); x.send();"
      "document.getElementById('out').textContent = 'sync ' + x.status + ' '"
      " + JSON.parse(x.responseText).url + ' ' + x.getResponseHeader('X-TEST')"
      " + ' ' + x.getResponseHeader('set-cookie') + ' ' +"
      " /^content-type: application\\/json\\r\\nx-test: yes\\r\\n$/"
      ".test(x.getAllResponseHeaders()) + ' ' + st.join(''); }";
  ctui_wm_scripts_run(slot.s, SYNC, strlen(SYNC), "sync");
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "sync 200 " SITE "/api/login yes null true "
                               "1234"),
                   "a synchronous XHR: answered before send() returns; its "
                   "headers, the Set-Cookie ones hidden");
  static const char HEADERS[] =
      "{ fetch('/api/h').then(r => document.getElementById('out')"
      ".textContent = 'headers ' + r.headers.get('x-test') + ' ' +"
      " r.headers.has('set-cookie') + ' ' + [...r.headers.keys()].join(',')); }";
  run_on(p, &slot, HEADERS);
  CTUI_TEST_ASSERT(has_line(p, "headers yes false content-type,x-test"),
                   "fetch: the reply's headers");
  static const char SYNC_REFUSED[] =
      "{ const x = new XMLHttpRequest(); let e = 'none';"
      "x.open('GET', 'https://other.test/', false);"
      "try { x.send(); } catch (err) { e = err.name; }"
      "document.getElementById('out').textContent = 'sync refused ' + e +"
      " ' ' + x.readyState; }";
  run_on(p, &slot, SYNC_REFUSED);
  CTUI_TEST_ASSERT(has_line(p, "sync refused NetworkError 4"),
                   "a synchronous one refused: NetworkError thrown");

  g_posted = NULL;
  static const char SUBMIT[] = "document.getElementById('pf').submit();";
  run_on(p, &slot, SUBMIT);
  CTUI_TEST_ASSERT(
      g_posted && g_posted == p && p->post_url &&
          !strcmp(p->post_url, SITE "/api/submit") &&
          !strcmp(p->post_type, "application/x-www-form-urlencoded") &&
          !strcmp(p->post_body, "a=1+2&t=x") && !p->job,
      "form.submit() of a POST form: waiting to be sent as the "
      "user's would, the app told");
  g_posted = NULL;
  static const char MULTI[] = "document.getElementById('mf').submit();";
  run_on(p, &slot, MULTI);
  CTUI_TEST_ASSERT(
      g_posted && g_posted == p && p->post_body &&
          !strncmp(p->post_type, "multipart/form-data; boundary=", 30) &&
          strstr(p->post_body, "name=\"b\"\r\n\r\nz\r\n") != NULL,
      "... a multipart one in its enctype");
  ctui_wm_page_post_drop(p);
  g_posted = NULL;
  static const char ELSEWHERE[] = "document.getElementById('xf').submit();";
  run_on(p, &slot, ELSEWHERE);
  CTUI_TEST_ASSERT(!g_posted && !p->post_url &&
                       said(p, "other.test/x: not sent"),
                   "... another site's: not sent, said");

  static const char POP[] =
      "{ const out = document.getElementById('out'); const seen = [];"
      "onpopstate = (e) => { seen.push('pop ' + JSON.stringify(e.state) +"
      " ' ' + location.pathname + ' ' + history.state?.n);"
      " out.textContent = seen.join(' | '); };"
      "history.pushState({n: 1}, '', '/more/1');"
      "history.pushState({n: 2}, '', '/more/2');"
      "out.textContent = 'pushed ' + history.length; }";
  run_on(p, &slot, POP);
  CTUI_TEST_ASSERT(has_line(p, "pushed 3") &&
                       !strcmp(p->cur.url, SITE "/more/2") &&
                       ctui_wm_scripts_slot_can_back(&slot),
                   "pushState: entries Back goes through");
  CTUI_TEST_ASSERT(ctui_wm_scripts_slot_back(&slot), "Back inside the page");
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "pop {\"n\":1} /more/1 1") &&
                       !strcmp(p->cur.url, SITE "/more/1") && !p->job,
                   "... popstate with the entry's state, its address back, "
                   "nothing loaded");
  ctui_wm_scripts_slot_back(&slot);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "pop null /more undefined") &&
                       !strcmp(p->cur.url, SITE "/more") &&
                       !ctui_wm_scripts_slot_can_back(&slot) &&
                       !ctui_wm_scripts_slot_back(&slot),
                   "... to the page's own entry; then Back is the page's");
  static const char FWD[] = "history.forward();";
  run_on(p, &slot, FWD);
  int t = 0;
  ctui_wm_scripts_slot_tick(&slot, p, 1LL << 41, &t);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "pop {\"n\":1} /more/1 1") &&
                       ctui_wm_scripts_slot_can_back(&slot),
                   "history.forward() from the script");

  int stops = 0, inner = 0, skipped = 0;
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  for (int l = 0; d && l < p->view.lines.nlinks; l++) {
    int e = ctui_wm_markup_link_node(p->view.doc, &p->view.lines, l);
    CTUI_BUF b = {0};
    if (e > 0) {
      ctui_wm_dom_text_content(d, e, &b);
    }
    stops += b.s && !strcmp(b.s, "first stop");
    inner += b.s && !strcmp(b.s, "inner link");
    skipped += b.s && !strcmp(b.s, "skipped box");
    free(b.s);
  }
  CTUI_TEST_ASSERT(stops == 1 && inner == 1 && skipped == 0,
                   "tabindex=0: a Tab stop; one around a link stays the "
                   "link's; -1 none");
  ctui_wm_scripts_slot_drop(&slot);
}

/* the filter lists: rules parsed and matched as uBlock Origin's */
static void test_filter_rules(void) {
  static const char LIST[] =
      "[Adblock Plus 2.0]\n"
      "! a comment\n"
      "||ads.example^\n"
      "|https://start.example/a\n"
      "/track/*/pixel^$image\n"
      "/collect$xhr,~image,3p\n"
      "/beacon.js$script,domain=news.example|~sports.news.example\n"
      "Plain-Host.example\n"
      "0.0.0.0 hosts.example\n"
      "0.0.0.0 localhost\n"
      "@@||ads.example/ok.js\n"
      "/CaseOnly$match-case\n"
      "example.org##.banner\n"
      "/^regex$/\n"
      "/thing$unknownoption\n"
      "end.example/x.js|\n";
  CTUI_WM_FILTER *f = ctui_wm_filter_new();
  CTUI_WM_FILTER_COUNTS c;
  ctui_wm_filter_add(f, LIST, sizeof LIST - 1, "test", &c);
  CTUI_TEST_ASSERT(c.rules == 11 && c.cosmetic == 1 && c.skipped == 1,
                   "rules taken, element hiding and the rest counted");
  char why[160];
  const char *pg = "https://www.example.test/";
  int S = CTUI_WM_FILTER_SCRIPT, X = CTUI_WM_FILTER_XHR,
      I = CTUI_WM_FILTER_IMAGE;
  CTUI_TEST_ASSERT(
      ctui_wm_filter_match(f, "https://ads.example/a.js", pg, S, why,
                           sizeof why) &&
          !strcmp(why, "||ads.example^ (test)") &&
          ctui_wm_filter_match(f, "https://cdn.ads.example/", pg, X, NULL, 0) &&
          !ctui_wm_filter_match(f, "https://bads.example/", pg, S, NULL, 0) &&
          !ctui_wm_filter_match(f, "https://ads.example.org/", pg, S, NULL, 0),
      "||host^: the host and those under it, not one that only ends so");
  CTUI_TEST_ASSERT(
      !ctui_wm_filter_match(f, "https://ads.example/ok.js", pg, S, NULL, 0),
      "@@: an exception");
  CTUI_TEST_ASSERT(
      ctui_wm_filter_match(f, "https://start.example/abc", pg, S, NULL, 0) &&
          !ctui_wm_filter_match(f, "https://x.test/?u=https://start.example/a",
                                pg, S, NULL, 0),
      "|: anchored at the start");
  CTUI_TEST_ASSERT(ctui_wm_filter_match(f, "https://x.test/track/1/2/pixel?x",
                                        pg, I, NULL, 0) &&
                       ctui_wm_filter_match(f, "https://x.test/track/1/pixel",
                                            pg, I, NULL, 0) &&
                       !ctui_wm_filter_match(f, "https://x.test/track/1/pixels",
                                             pg, I, NULL, 0) &&
                       !ctui_wm_filter_match(f, "https://x.test/track/1/pixel",
                                             pg, S, NULL, 0),
                   "* and ^ (the end too); $image only images");
  CTUI_TEST_ASSERT(
      ctui_wm_filter_match(f, "https://other.test/collect", pg, X, NULL, 0) &&
          !ctui_wm_filter_match(f, "https://www.example.test/collect", pg, X,
                                NULL, 0) &&
          !ctui_wm_filter_match(f, "https://other.test/collect", pg, I, NULL,
                                0),
      "3p: another site's only; ~image");
  CTUI_TEST_ASSERT(
      ctui_wm_filter_match(f, "https://cdn.test/beacon.js",
                           "https://www.news.example/", S, NULL, 0) &&
          !ctui_wm_filter_match(f, "https://cdn.test/beacon.js",
                                "https://sports.news.example/", S, NULL, 0) &&
          !ctui_wm_filter_match(f, "https://cdn.test/beacon.js", pg, S, NULL,
                                0),
      "domain=: on those pages, ~ not");
  CTUI_TEST_ASSERT(
      ctui_wm_filter_match(f, "https://plain-host.example/x", pg, S, NULL, 0) &&
          ctui_wm_filter_match(f, "http://a.hosts.example/", pg, I, NULL, 0) &&
          !ctui_wm_filter_match(f, "http://localhost/", pg, I, NULL, 0),
      "a plain host and a hosts file's line: hosts");
  CTUI_TEST_ASSERT(
      ctui_wm_filter_match(f, "https://x.test/CaseOnly", pg, S, NULL, 0) &&
          !ctui_wm_filter_match(f, "https://x.test/caseonly", pg, S, NULL, 0),
      "match-case");
  CTUI_TEST_ASSERT(
      ctui_wm_filter_match(f, "https://end.example/x.js", pg, S, NULL, 0) &&
          !ctui_wm_filter_match(f, "https://end.example/x.js?v=1", pg, S, NULL,
                                0),
      "| at the end: up to the end");
  ctui_wm_filter_free(f);

  char path[160];
  snprintf(path, sizeof path, "%s/state/filters", g_dir);
  CTUI_TEST_ASSERT(
      ctui_wm_filter_open(&g_fa, path) == 0 &&
          ctui_wm_filter_app_default(&g_fa) &&
          ctui_wm_filter_match(ctui_wm_filter_app(&g_fa),
                               "https://analytics.python.org/js/script.js",
                               "https://docs.python.org/3/", S, NULL, 0) &&
          ctui_wm_filter_match(ctui_wm_filter_app(&g_fa),
                               "https://plausible.io/api/event",
                               "https://docs.python.org/3/", X, NULL, 0),
      "no file of the user's: the built-in list (a site's own "
      "analytics, Plausible's event)");
  CTUI_TEST_ASSERT(
      ctui_wm_filter_set_default(path, 0) == 0 &&
          ctui_wm_filter_open(&g_fa, path) == 0 &&
          !ctui_wm_filter_app_default(&g_fa) &&
          !ctui_wm_filter_match(ctui_wm_filter_app(&g_fa),
                                "https://analytics.python.org/js/script.js",
                                "https://docs.python.org/3/", S, NULL, 0),
      "\"! default: off\" written: the built-in list off");
  FILE *fp = fopen(path, "a");
  if (fp) {
    fputs("||static.example.test/stats.js$script\n"
          "@@||www.example.test/js/plausible.\n",
          fp);
    fclose(fp);
  }
  CTUI_TEST_ASSERT(ctui_wm_filter_set_default(path, 1) == 0 &&
                       ctui_wm_filter_open(&g_fa, path) == 0 &&
                       ctui_wm_filter_app_default(&g_fa),
                   "... on again, the user's rules kept");
}

/* the app's trust hook: the site trusted in the test's filters file */
static const char *g_trust_path;
static int trust_hook(void *ctx, const char *url) {
  (void)ctx;
  char site[128];
  if (ctui_wm_cookies_url_site(url, site, sizeof site) != 0 ||
      ctui_wm_filter_trust(g_trust_path, site, 1) != 0) {
    return -1;
  }
  return ctui_wm_filter_open(&g_fa, g_trust_path);
}

/* the filters on all a page fetches (privacy-v1 pv2): its sheets and
 * pictures (each logged once, with its rule), the page itself (the
 * blocked page, its "go there anyway" taken from it alone) */
static void test_filtered_fetches(CTUI_WM_PAGE *p) {
  char path[160];
  snprintf(path, sizeof path, "%s/state/filters2", g_dir);
  FILE *fp = fopen(path, "w");
  if (fp) {
    fputs("||ads.example.test^\n||blocked.example.test^\n##.ad-box\n"
          "$removeparam=ref,domain=www.example.test\n",
          fp);
    fclose(fp);
  }
  ctui_wm_filter_open(&g_fa, path);
  g_ads_asked = 0;
  /* pictures asked for (none is decoded: those asked are blocked) */
  static const CTUI_WM_IMAGE_OPS NO_DECODER = {0};
  const CTUI_WM_IMAGE_OPS *img = p->img;
  p->img = &NO_DECODER;
  ctui_wm_page_open(p, SITE "/adpage");
  pump(p, NULL);
  p->img = img;
  int rows = 0, rules = 0;
  for (int i = 0; i < p->nreqs; i++) {
    if (p->reqs[i].rule) {
      rows++;
      rules += strstr(p->reqs[i].rule, "||ads.example.test^") != NULL;
    }
  }
  CTUI_TEST_ASSERT(g_ads_asked == 0 && p->filtered == 2 && rows == 2 &&
                       rules == 2 && has_line(p, "A page of the site's own") &&
                       !has_line(p, "hidden by its own sheet"),
                   "a sheet and a picture blocked, never asked, each once in "
                   "the Network with its rule (%d %d %d %d)",
                   g_ads_asked, p->filtered, rows, rules);
  p->img = &NO_DECODER;
  const CTUI_WM_PAGE_PIC *sc = ctui_wm_page_standin(p, 0, 40, 20);
  const unsigned char *px = sc ? sc->rgba : NULL;
  CTUI_TEST_ASSERT(sc && sc->blocked == 1 && sc->w == 40 && sc->h == 20 &&
                       px[3] == 255 && px[(1 * 40 + 5) * 4 + 3] == 0 &&
                       px[(10 * 40 + 20) * 4 + 3] == 255 &&
                       !ctui_wm_page_picture(p, 0) &&
                       ctui_wm_page_standin(p, 0, 40, 20)->rgba == px,
                   "the blocked picture kept as such: a stand-in at its "
                   "box's pixels (a frame, clear inside, its mark), made "
                   "once a size; no picture of it to save");
  p->img = img;
  ctui_wm_page_open(p, "https://blocked.example.test/");
  pump(p, NULL);
  CTUI_TEST_ASSERT(g_ads_asked == 0 && p->shows_blocked &&
                       has_line(p, "This page was blocked") &&
                       has_line(p, "||blocked.example.test^") && p->cur.url &&
                       !strcmp(p->cur.url, "https://blocked.example.test/") &&
                       p->nreqs && p->reqs[0].kind == 'd' && p->reqs[0].rule,
                   "the page itself: the blocked page at its address, "
                   "naming the rule");
  CTUI_TEST_ASSERT(
      ctui_wm_page_open(p, "about:blocked?go=https%3A%2F%2Fother.test%2F") !=
              0 &&
          p->shows_blocked,
      "its go-there link for another address: refused");
  ctui_wm_page_open(p,
                    "about:blocked?go=https%3A%2F%2Fblocked.example.test%2F");
  pump(p, NULL);
  CTUI_TEST_ASSERT(g_ads_asked == 1 && !p->shows_blocked &&
                       has_line(p, "the blocked site's page itself"),
                   "go there anyway: fetched this once (%d %d %s)", g_ads_asked,
                   p->shows_blocked, p->err);
  ctui_wm_page_reload(p);
  pump(p, NULL);
  CTUI_TEST_ASSERT(g_ads_asked == 1 && p->shows_blocked,
                   "... blocked again the next time");
  ctui_wm_page_open(p, SITE "/plain");
  pump(p, NULL);
  ctui_wm_page_back(p);
  pump(p, NULL);
  CTUI_TEST_ASSERT(g_ads_asked == 1 && p->shows_blocked &&
                       has_line(p, "This page was blocked"),
                   "gone back to: blocked again, its link live");
  ctui_wm_page_forward(p);
  pump(p, NULL);
  CTUI_TEST_ASSERT(
      ctui_wm_page_open(p, "about:blocked?go=https%3A%2F%2Fblocked.example."
                           "test%2F") != 0 &&
          g_ads_asked == 1,
      "the link from any other page: refused");
  ctui_wm_page_open(p, SITE "/out");
  pump(p, NULL);
  CTUI_TEST_ASSERT(g_ads_asked == 1 && p->shows_blocked &&
                       has_line(p, "This page was blocked") &&
                       has_line(p, SITE "/out redirected to it") &&
                       p->cur.url &&
                       !strcmp(p->cur.url, "https://blocked.example.test/"),
                   "a redirect to a blocked page: not followed, the blocked "
                   "page at the hop's address, saying who sent it there");
  ctui_wm_page_open(p,
                    "about:blocked?go=https%3A%2F%2Fblocked.example.test%2F");
  pump(p, NULL);
  CTUI_TEST_ASSERT(g_ads_asked == 2 && !p->shows_blocked &&
                       has_line(p, "the blocked site's page itself"),
                   "... and its go-there link: fetched this once");
  ctui_wm_page_set_reader(p, 0);
  ctui_wm_page_open(p, SITE "/hidepage");
  pump(p, NULL);
  CTUI_TEST_ASSERT(!has_line(p, "an advert box") &&
                       has_line(p, "the article's words stay") &&
                       p->hidden == 1,
                   "element hiding: over the page's own !important (the "
                   "user's origin)");
  /* a frame's address cleaned as its top page's: www's rule holds on
   * static's frame inside www's page, not on static's page alone */
  CTUI_WM_PAGE fr;
  for (int framed = 0; framed < 2; framed++) {
    ctui_wm_page_init(&fr, p->fx);
    fr.filters = &g_fa;
    if (framed) {
      snprintf(fr.party, sizeof fr.party, "example.test");
      fr.top = strdup(SITE "/");
    }
    ctui_wm_page_open(&fr, STATIC "/frame?ref=www&x=1");
    CTUI_TEST_ASSERT(fr.want &&
                         !strcmp(fr.want, framed ? STATIC "/frame?x=1"
                                                 : STATIC "/frame?ref=www&x=1"),
                     "a frame's $removeparam judged by its top page (the "
                     "same address as a page of its own: kept) %d",
                     framed);
    ctui_wm_page_stop(&fr);
    ctui_wm_page_free(&fr);
  }

  /* the blocked page's "Trust this site" (the app's hook; by site: all
   * of example.test from now on) */
  g_trust_path = path;
  p->trust = trust_hook;
  ctui_wm_page_open(p, "https://blocked.example.test/");
  pump(p, NULL);
  int offered = p->shows_blocked && has_line(p, "Trust this site");
  ctui_wm_page_open(p, "about:blocked?trust=https%3A%2F%2Fblocked.example."
                       "test%2F");
  pump(p, NULL);
  CTUI_TEST_ASSERT(offered && g_ads_asked == 3 && !p->shows_blocked &&
                       has_line(p, "the blocked site's page itself") &&
                       ctui_wm_filter_trusted(ctui_wm_filter_app(&g_fa),
                                              "https://blocked.example."
                                              "test/"),
                   "Trust this site: the app's hook trusts it, the page "
                   "comes");
  p->trust = NULL;

  unlink(path);
  ctui_wm_filter_close(&g_fa);
}

/* privacy-v1 pv5: stand-ins for a blocked script and request (the page's
 * own code finds what it calls), tracking parameters off an address */
static void test_standins(CTUI_WM_PAGE *p) {
  char path[160];
  snprintf(path, sizeof path, "%s/state/filters3", g_dir);
  FILE *fp = fopen(path, "w");
  if (fp) {
    fputs("||www.example.test/ga.js$script,redirect=google-analytics_"
          "analytics.js\n"
          "||www.example.test/api/track$xhr,redirect=noop.json\n",
          fp);
    fclose(fp);
  }
  ctui_wm_filter_open(&g_fa, path);
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/standin");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  int rows = 0;
  for (int i = 0; i < p->nreqs; i++) {
    rows += p->reqs[i].rule && strstr(p->reqs[i].rule, "a stand-in") != NULL;
  }
  CTUI_TEST_ASSERT(has_line(p, "called back") && has_line(p, "json {}") &&
                       rows == 2,
                   "blocked, with stand-ins: ga() calls back, fetch() hears "
                   "{}; both in the Network (%d)",
                   rows);
  ctui_wm_scripts_slot_drop(&slot);
  ctui_wm_page_open(p, SITE "/clean?utm_source=x&a=1&fbclid=z#f");
  pump(p, NULL);
  CTUI_TEST_ASSERT(p->cur.url && !strcmp(p->cur.url, SITE "/clean?a=1#f") &&
                       has_line(p, "the cleaned page") &&
                       said(p, "tracking parameters taken off: utm_source, "
                               "fbclid"),
                   "the built-in list's tracking parameters off the address "
                   "before it's fetched (%s)",
                   p->cur.url ? p->cur.url : "-");
  unlink(path);
  ctui_wm_filter_close(&g_fa);
}

/* the app's filters on a page: its linked scripts and its requests */
static void test_filtered(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/filtered");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  CTUI_TEST_ASSERT(has_line(p, "ran number number undefined") &&
                       said(p, "stats.js: not run (filter "
                               "||static.example.test/stats.js$script "
                               "(filters))"),
                   "a linked script the user's rule names: not run, said "
                   "which; the built-in one's exception lets one through");
  static const char EVENT[] =
      "{ fetch('/api/event', {method: 'POST', body: '{}'}).then(() =>"
      " document.getElementById('out').textContent = 'sent', () =>"
      " document.getElementById('out').textContent = 'filtered'); }";
  run_on(p, &slot, EVENT);
  CTUI_TEST_ASSERT(has_line(p, "filtered") &&
                       said(p, "/api/event: refused (filter /api/event^"),
                   "a request the built-in list names: refused, said");
  ctui_wm_scripts_slot_drop(&slot);
  ctui_wm_filter_close(&g_fa);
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
    CTUI_BUF b = {0};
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

/* the pointer over an element and off it: the page's listeners hear
 * mouseover (:hover matching it and its ancestors), mouseenter,
 * mouseleave */
static void test_hover(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/hover");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  show(p);
  CTUI_MOUSE_EVENT_DATA m = {.action = CTUI_MOUSE_MOTION, .button = -1};
  int found = 0;
  for (int i = 0; i < p->view.lines.nlines && !found; i++) {
    for (int c = 0; c < g_w.w && !found; c++) {
      m.row = g_w.y + i - p->view.top;
      m.col = g_w.x + c;
      int e = ctui_wm_page_node_at(p, &g_w, m.row, m.col);
      const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
      const char *id = e > 0 ? ctui_wm_dom_attr(d, e, "id") : NULL;
      found = id && !strcmp(id, "t");
    }
  }
  CTUI_TEST_ASSERT(found, "the span's cell");
  ctui_wm_page_hover(p, &g_w, &m);
  ctui_wm_page_hover(p, &g_w, NULL);
  pump(p, &slot);
  show(p);
  /* the span and its p (the tree has no html, body of its own) */
  CTUI_TEST_ASSERT(has_line(p, "over t true 2, enter, leave"),
                   "over, entered, left: heard, :hover matched");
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
  CTUI_TEST_ASSERT(has_line(p, "w 600 true false io true 1 ro 600"),
                   "the viewport as @media sees it, in 100 px steps; "
                   "everything intersects; a size told at the start");
  ctui_wm_markup_set_viewport(120, 25, 0);
  ctui_wm_scripts_slot_resized(&slot);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "resize 900 mq false ro 900"),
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
  static const char OPEN[] =
      "{ window.open('/dom/popup');"
      "document.getElementById('copy').addEventListener('click', () => {"
      " window.open('/dom/new'); }); }";
  g_went[0] = '\0';
  run_on(p, &slot, OPEN);
  CTUI_TEST_ASSERT(!g_opened[0] && !g_went[0] &&
                       said(p, "window.open refused: /dom/popup"),
                   "window.open: a pop-up refused, nothing opened");
  ctui_wm_page_follow(p);
  CTUI_TEST_ASSERT(!strcmp(g_opened, SITE "/dom/new") && !g_went[0],
                   "... in the user's click: a window of its own (%s)",
                   g_opened);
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

/* SHA-2 against Python's hashlib (the first 8 bytes, in hex), at the
 * lengths where the padding changes blocks; integrity= read */
static void test_integrity(void) {
  static const struct {
    int n;
    const char *s256, *s384, *s512;
  } V[] = {
      {0, "e3b0c44298fc1c14", "38b060a751ac9638", "cf83e1357eefb8bd"},
      {3, "6ab0dba1f4f1dfbb", "de5060203c58b419", "8853167ab14c0439"},
      {55, "e7313d333c272e63", "fc2728f452750d08", "14fd424b1fcadee6"},
      {56, "4324d65f3c103567", "6c969a865f38d2ea", "480fa85be41ef55a"},
      {63, "81c80242132f230c", "be67a9a1162c1d97", "ecd42a703a4e93e1"},
      {64, "39e3d7b6b5d075d3", "99d26430f561864c", "8f3cc30b3fb5bf96"},
      {111, "67d9492e628fd376", "341388a9dc227507", "68cffa6d0d76f309"},
      {112, "96b928cff8528dbb", "619cc5d06138526d", "d0865c524d1dddf7"},
      {127, "a8d23e75d936f303", "f8234ab81f5f9641", "e0b6a20f1c0c8897"},
      {128, "d2742f1f4ac6bb7c", "e8480e9c4dd90f88", "99b16f17aa0b969a"},
      {1000, "1e9bc38cbf860b9e", "94c38db521ca733b", "00e36fccf193e596"},
  };
  unsigned char data[1000], d[64];
  for (int i = 0; i < 1000; i++) {
    data[i] = (unsigned char)(i * 7 + 3);
  }
  int ok = 1;
  for (size_t v = 0; v < sizeof V / sizeof *V; v++) {
    char hex[3][17];
    ctui_wm_sha256(data, (size_t)V[v].n, d);
    for (int i = 0; i < 8; i++) {
      snprintf(hex[0] + 2 * i, 3, "%02x", d[i]);
    }
    ctui_wm_sha384(data, (size_t)V[v].n, d);
    for (int i = 0; i < 8; i++) {
      snprintf(hex[1] + 2 * i, 3, "%02x", d[i]);
    }
    ctui_wm_sha512(data, (size_t)V[v].n, d);
    for (int i = 0; i < 8; i++) {
      snprintf(hex[2] + 2 * i, 3, "%02x", d[i]);
    }
    if (strcmp(hex[0], V[v].s256) || strcmp(hex[1], V[v].s384) ||
        strcmp(hex[2], V[v].s512)) {
      fprintf(stderr, "sha2 of %d bytes: %s %s %s\n", V[v].n, hex[0], hex[1],
              hex[2]);
      ok = 0;
    }
  }
  CTUI_TEST_ASSERT(ok, "SHA-256 / 384 / 512 as hashlib's, 0-1000 bytes");
  static const char B[] = "var cdn = 1;";
  size_t n = sizeof B - 1;
  CTUI_TEST_ASSERT(
      ctui_wm_scripts_integrity("sha256-" CDN_SHA256, B, n) &&
          ctui_wm_scripts_integrity(
              "sha384-AjV26V-r_2Kct2JtDxYuslHtWXfNT-JFlD_ieksjAoGmEo6emYVZEhEz"
              "OIIC7GRT?ct=application/javascript",
              B, n) &&
          ctui_wm_scripts_integrity("  sha256-" CDN_SHA256 "\tmd5-x", B, n),
      "integrity=: base64 or base64url, options, other names ignored");
  CTUI_TEST_ASSERT(
      !ctui_wm_scripts_integrity("sha256-AAAA", B, n) &&
          !ctui_wm_scripts_integrity("sha256-" CDN_SHA256 " sha512-AAAA", B,
                                     n) &&
          ctui_wm_scripts_integrity("sha1-AAAA md5-x", B, n) &&
          ctui_wm_scripts_integrity("", B, n),
      "a wrong one refused; the strongest decides; none known holds");
}

/* scripts a script puts in (js-subset j3a): its own site's and a known
 * library's run (load told), another site's refused (error told), a
 * wrong integrity= refused, an inline one runs at once, one from
 * innerHTML never; a sheet it puts in styles the page */
static void test_inserted(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/inserted");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  run_on(p, &slot,
         "document.getElementById('out').textContent = log.join(', ') +"
         " ' cdn=' + typeof cdn");
  CTUI_TEST_ASSERT(has_line(p, "inline true, sync done") &&
                       has_line(p, "own ran /own.js") &&
                       has_line(p, "own load") && has_line(p, "other error") &&
                       has_line(p, "cdn load") && has_line(p, "bad error") &&
                       has_line(p, "cdn=number"),
                   "inserted scripts run, refused ones error");
  CTUI_TEST_ASSERT(!has_line(p, "innerHTML ran"),
                   "a script from innerHTML doesn't run");
  CTUI_TEST_ASSERT(!has_line(p, "hidden by an inserted sheet"),
                   "an inserted <style> styles the page");
  CTUI_TEST_ASSERT(said(p, "x.js: not run") &&
                       said(p, "own.js?bad: not run (its integrity="),
                   "the refused ones said in the console");
  int ran = 0, refused = 0;
  ctui_wm_scripts_counts(slot.s, &ran, &refused);
  CTUI_TEST_ASSERT(ran == 3 && refused == 2,
                   "counted: the page's, own.js, the CDN's; 2 refused (%d %d)",
                   ran, refused);
  ctui_wm_scripts_slot_drop(&slot);
}

/* what jQuery and MediaWiki's loader take of the DOM (js-subset j3b) */
static void test_libraries(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS_SLOT slot = {0};
  open_judged(p, &slot, SITE "/dom");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  static const char DOCS[] =
      "{ const r = [];"
      "const hd = document.implementation.createHTMLDocument('');"
      "hd.body.innerHTML = '<form></form><form></form>';"
      "r.push(hd.body.childNodes.length, hd.nodeType,"
      " hd.documentElement.parentNode === hd, hd.querySelectorAll('form')"
      ".length, hd.body.isConnected);"
      /* jQuery's buildFragment: the children kept when emptied */
      "const f = document.createDocumentFragment();"
      "const tmp = f.appendChild(document.createElement('div'));"
      "tmp.innerHTML = '<i>a</i><b>b</b>';"
      "const kids = Array.from(tmp.childNodes); tmp.textContent = '';"
      "kids.forEach((k) => f.appendChild(k));"
      "document.getElementById('box').appendChild(f);"
      "r.push(document.querySelectorAll('#box > i, #box > b').length);"
      "const p = new DOMParser().parseFromString("
      "'<html><head><title>t</title></head><body><p>x</p></body></html>',"
      " 'text/html');"
      "r.push(p.title, p.body.textContent, document.defaultView === window);"
      "document.getElementById('out').textContent = 'docs ' + r.join(' '); }";
  run_on(p, &slot, DOCS);
  CTUI_TEST_ASSERT(has_line(p, "docs 2 9 true 2 false 2 t x true"),
                   "a document of its own, fragments, DOMParser");
  static const char LAYOUT[] =
      "{ const r = [], g = document.getElementById('g'),"
      " sh = document.getElementById('shout');"
      "r.push(g.offsetWidth, g.getClientRects().length, sh.offsetWidth > 0,"
      " sh.getClientRects().length, sh.offsetHeight,"
      " document.createElement('p').offsetWidth);"
      "r.push(g.compareDocumentPosition(sh), sh.compareDocumentPosition(g),"
      " document.getElementById('box').compareDocumentPosition(sh),"
      " sh.compareDocumentPosition(document.getElementById('box')),"
      " sh.compareDocumentPosition(sh));"
      "sh.insertAdjacentElement('afterend', document.createElement('hr'));"
      "r.push(sh.nextSibling.localName, getComputedStyle(sh).width,"
      " typeof performance.now(), typeof PerformanceObserver, navigator.platform,"
      " navigator.userAgent.startsWith('Mozilla/5.0 (X11; Linux x86_64; rv:'),"
      " navigator.language, screen.width, screen.height, innerWidth, outerHeight,"
      " matchMedia('(min-width: 601px)').matches);"
      "document.getElementById('out').textContent = 'layout ' + r.join(' '); }";
  run_on(p, &slot, LAYOUT);
  CTUI_TEST_ASSERT(has_line(p, "layout 0 0 true 1 16 0 4 2 20 10 0 hr auto "
                               "number function Linux x86_64 true en-US 1920 "
                               "1080 600 400 false"),
                   "shown or not, where nodes stand, the rest; a common "
                   "Firefox on a common screen, the window in 100 px steps "
                   "(matchMedia too)");
  static const char MORE[] =
      "{ const r = [], box = document.getElementById('box');"
      /* jQuery's find('> p') */
      "r.push(box.querySelectorAll(':scope > p').length,"
      " document.getElementById('sel').querySelectorAll(':scope > option')"
      ".length, box.attributes[0].nodeName,"
      " box.attributes.getNamedItem('id').value);"
      /* jQuery 1.x's attributes[name]; New Relic's wrapped listeners */
      "const d = document.createElement('div'), ae = d.addEventListener;"
      "d.addEventListener = function (t, f, o) {"
      " return ae.call(this, t, (e) => f(e), o); };"
      "d.onclick = () => {};"
      "r.push(box.attributes.id.value, typeof d.onclick);"
      /* anchor.js's */
      "const st = document.createElement('style');"
      "document.head.appendChild(st);"
      "st.sheet.insertRule('#shout { display: none }', st.sheet.cssRules"
      ".length);"
      "r.push(st.sheet.cssRules.length, document.styleSheets.length);"
      "document.getElementById('out').textContent = 'more ' + r.join(' '); }";
  run_on(p, &slot, MORE);
  CTUI_TEST_ASSERT(has_line(p, "more 2 2 id box box function 1 2") &&
                       !has_line(p, "loud"),
                   ":scope, attributes as Attrs (by name too), a wrapped "
                   "listener's onclick, a rule inserted styles");
  ctui_wm_scripts_slot_drop(&slot);
  open_judged(p, &slot, SITE "/net");
  ctui_wm_scripts_slot_decide(&slot, p, 1, &QJS, &UI);
  pump(p, &slot);
  static const char FORM[] =
      "{ const f = document.getElementById('f'), got = [];"
      "const out = () => document.getElementById('out').textContent ="
      " 'form ' + f.elements.length + ' ' + f.elements.q.value + ' ' +"
      " f.length + ' ' + got.sort().join(' ');"
      "for (const u of ['/api/a', '/api/b']) { const x = new XMLHttpRequest();"
      " x.open('GET', u); x.onload = () => { got.push(u); out(); }; x.send(); }"
      "out(); }";
  run_on(p, &slot, FORM);
  CTUI_TEST_ASSERT(has_line(p, "form 5 a b 5 /api/a /api/b") &&
                       !has_line(p, "/api/b /api/b"),
                   "form.elements; each request's onload its own, once");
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
  p.filters = &g_fa;
  p.reader = 1;
  test_sites();
  test_judged(&p);
  test_real(&p);
  test_order(&p);
  test_cap(&p);
  test_late_sheet(&p);
  test_url(&p);
  test_network(&p);
  test_cookie(&p, jar);
  test_news(&p);
  test_suggest(&p);
  test_events(&p);
  test_hover(&p);
  test_dom(&p);
  test_more(&p);
  test_filter_rules();
  test_filtered(&p);
  test_filtered_fetches(&p);
  test_standins(&p);
  test_integrity();
  test_inserted(&p);
  test_libraries(&p);
  ctui_wm_page_free(&p);
  ctui_wm_fetch_free(fx);
  ctui_wm_scripts_sites_close(&g_sites);
  ctui_wm_scripts_storage_clear(&g_store);
  ctui_compositor_free(g_comp);
  unlink(g_path);
  char fpath[160];
  snprintf(fpath, sizeof fpath, "%s/state/filters", g_dir);
  unlink(fpath);
  char dir[128];
  snprintf(dir, sizeof dir, "%s/state", g_dir);
  rmdir(dir);
  rmdir(g_dir);
  return ctui_test_summary();
}
