/* a page's scripts (web v2 set 4: src/webview/scripts.c over
 * plugins/qjs/jsdom.c, quickjs-ng): frames shaped like the SCP wiki's
 * small ones (notes/scp-wiki.md) -- our own, not the wiki's (its pages
 * are CC BY-SA: docs/third-party.md) -- run on a page: the tree and its
 * writes, events from what the user does, dialogs, timers, storage,
 * the time budget, a tree that went */
#define _POSIX_C_SOURCE 200809L

#include "jsdom.h"
#include "markup/view.h"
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

/* --- a page from the app's own (no net) --- */

static const char *g_html;
static int local(void *ctx, const char *url, CTUI_BUF *html, char *to,
                 size_t cap) {
  (void)ctx, (void)to, (void)cap;
  if (strncmp(url, "about:", 6)) {
    return -1; /* fetched (net_http) */
  }
  ctui_buf_add(html, g_html, strlen(g_html));
  return 0;
}

/* --- a wiki's frame and its files, fetched --- */

#define WIKI "https://scp-wiki.wdfiles.com"
#define BLOCK WIKI "/local--html/t/h1/scp-wiki.wikidot.com/"

static const struct {
  const char *url, *body;
} FILES[] = {
    {BLOCK, "<p id=a>-</p><p id=b>-</p>"
            "<script>var order = ['inline 1 ' + document.readyState];</script>"
            "<script src=\"/common--javascript/html-block-iframe.js\"></script>"
            "<script src=\"/local--files/t/lib.js\"></script>"
            "<script src=\"https://ajax.googleapis.com/ajax/libs/jquery/3.5.1/"
            "jquery.min.js\"></script>"
            "<script src=\"/local--files/t/missing.js\"></script>"
            "<script src=\"http://scp-wiki.wikidot.com/local--files/t/two.js\">"
            "</script>"
            "<script>order.push('inline 2 ' + lib(2) + ' ' + two);"
            "addEventListener('load', () => {"
            "  order.push('load ' + document.readyState);"
            "  document.getElementById('a').textContent = order.join(', ');"
            "});"
            "document.getElementById('b').textContent = [location.href,"
            " location.protocol, location.hostname, location.pathname,"
            " location.search === '', location.hash === '',"
            " document.URL === location.href, document.domain].join(' ');"
            "</script>"},
    {WIKI "/local--files/t/lib.js",
     "function lib(n) { return n * 21; } order.push('lib');"},
    {"http://scp-wiki.wikidot.com/local--files/t/two.js",
     "var two = 'two'; order.push('two');"},
};

static int net_http(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                    char *err, size_t cap) {
  memset(rep, 0, sizeof *rep);
  for (size_t i = 0; i < sizeof FILES / sizeof *FILES; i++) {
    if (!strcmp(req->url, FILES[i].url)) {
      /* a script's own type, so it isn't taken for an error page */
      char hdr[64];
      int hl =
          snprintf(hdr, sizeof hdr, "Content-Type: %s\r\n",
                   strstr(req->url, ".js") ? "text/javascript" : "text/html");
      size_t n = strlen(FILES[i].body);
      char *b = malloc(n + (size_t)hl + 2);
      memcpy(b, FILES[i].body, n + 1);
      memcpy(b + n + 1, hdr, (size_t)hl + 1);
      rep->status = 200;
      rep->body = b;
      rep->len = n;
      rep->headers = b + n + 1;
      rep->headers_len = (size_t)hl;
      return 0;
    }
  }
  snprintf(err, cap, "no such file");
  return -1;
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

/* the page's console has a message with s in it */
static int said(const CTUI_WM_PAGE *p, const char *s) {
  for (int i = 0; i < p->nmsgs; i++) {
    if (strstr(p->msgs[i].text, s)) {
      return 1;
    }
  }
  return 0;
}

/* --- the user, scripted --- */

static char g_alerts[512];
static const char *g_answer; /* prompt's (NULL: cancelled) */
static int g_yes;

static void ui_alert(void *ctx, const char *msg) {
  (void)ctx;
  size_t n = strlen(g_alerts);
  snprintf(g_alerts + n, sizeof g_alerts - n, "[%s]", msg);
}
static int ui_confirm(void *ctx, const char *msg) {
  ui_alert(ctx, msg);
  return g_yes;
}
static char *ui_prompt(void *ctx, const char *msg, const char *def) {
  ui_alert(ctx, msg);
  (void)def;
  return g_answer ? strdup(g_answer) : NULL;
}
/* localStorage, the app's */
static CTUI_WM_SCRIPT_STORAGE g_store;
static const CTUI_WM_SCRIPT_UI UI = {.alert = ui_alert,
                                     .confirm = ui_confirm,
                                     .prompt = ui_prompt,
                                     .storage = &g_store};

/* p opened on html, its scripts opened and run */
static CTUI_WM_SCRIPTS *page(CTUI_WM_PAGE *p, const char *html) {
  static int pages;
  char url[64];
  snprintf(url, sizeof url, "about:frame%d", ++pages);
  g_html = html;
  ctui_wm_page_open(p, url);
  /* as a page whose scripts were let run: parsed again so (a new
   * document isn't until said) */
  if (p->scripted) {
    fprintf(stderr, "scripted kept across a new document\n");
  }
  p->scripted = 1;
  ctui_wm_page_set_reader(p, p->reader);
  show(p);
  CTUI_WM_SCRIPTS *s =
      ctui_wm_scripts_open(p, &QJS, &UI, "https://scp-wiki.test", 300);
  if (s) {
    ctui_wm_scripts_run_page(s, ctui_wm_scripts_wikidot_linked);
  }
  show(p);
  return s;
}

/* the link written as url, or the control named name, selected */
static int select_named(CTUI_WM_PAGE *p, const char *name) {
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  for (int l = 0; d && l < p->view.lines.nlinks; l++) {
    int e = ctui_wm_markup_link_node(p->view.doc, &p->view.lines, l);
    const char *id = e > 0 ? ctui_wm_dom_attr(d, e, "id") : NULL;
    if (id && !strcmp(id, name)) {
      p->view.sel = l;
      return 1;
    }
  }
  return 0;
}

static void test_tree(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s = page(
      p, "<p id=a>old text</p><ul><li class=x>one<li>two</ul><div id=d></div>"
         "<script>document.getElementById('a').textContent = 'new text';"
         "for (const li of document.querySelectorAll('li'))"
         "  li.classList.add('y');"
         "document.getElementById('a').dataset.n ="
         "  document.querySelectorAll('.y').length;"
         "const d = document.getElementById('d');"
         "d.innerHTML = '<b>bold</b> and <i>it</i>';"
         "const m = document.createElement('p');"
         "m.textContent = 'made ' + d.children.length;"
         "d.appendChild(m);"
         "d.querySelector('i').remove();"
         "</script>");
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  CTUI_TEST_ASSERT(s && has_line(p, "new text") && !has_line(p, "old text"),
                   "textContent written, shown after the restyle");
  int a = -1;
  for (int e = 0; d && (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0 && a < 0;) {
    const char *id = ctui_wm_dom_attr(d, e, "id");
    a = id && !strcmp(id, "a") ? e : -1;
  }
  const char *n = a > 0 ? ctui_wm_dom_attr(d, a, "data-n") : NULL;
  CTUI_TEST_ASSERT(n && !strcmp(n, "2"),
                   "querySelectorAll, classList, dataset: %s", n ? n : "-");
  CTUI_TEST_ASSERT(has_line(p, "bold and") && has_line(p, "made 2") &&
                       !has_line(p, " it"),
                   "innerHTML parsed, createElement / appendChild, remove()");
  ctui_wm_scripts_close(s);
}

/* the SCP shape: a password field and a button whose onclick checks it,
 * a hidden part shown or an alert */
static void test_password(CTUI_WM_PAGE *p) {
  g_alerts[0] = '\0';
  CTUI_WM_SCRIPTS *s =
      page(p, "<p>Password: <input id=pw> <button id=go type=button "
              "onclick=\"check()\">Enter</button></p>"
              "<div id=out style=\"display:none\">the hidden file</div>"
              "<script>function check() {"
              "  if (document.getElementById('pw').value === 'scp173') {"
              "    document.getElementById('out').style.display = 'block';"
              "  } else { alert('ACCESS DENIED'); }"
              "}</script>");
  CTUI_TEST_ASSERT(s && !has_line(p, "hidden file"), "the part hidden");
  /* typed in, then the button */
  CTUI_TEST_ASSERT(select_named(p, "pw"), "the field");
  p->field = ctui_wm_markup_control(p->view.doc, p->view.sel);
  ctui_wm_page_field_typed(p, "nope", 1);
  show(p);
  CTUI_TEST_ASSERT(select_named(p, "go"), "the button");
  ctui_wm_page_follow(p);
  show(p);
  CTUI_TEST_ASSERT(!strcmp(g_alerts, "[ACCESS DENIED]") &&
                       !has_line(p, "hidden file"),
                   "a wrong one: an alert (%s)", g_alerts);
  select_named(p, "pw");
  p->field = ctui_wm_markup_control(p->view.doc, p->view.sel);
  ctui_wm_page_field_typed(p, "scp173", 1);
  show(p);
  select_named(p, "go");
  ctui_wm_page_follow(p);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "hidden file"), "the right one: the part shown");
  ctui_wm_scripts_close(s);
}

/* the SCP-3125 shape: a keypad of <td onclick> cells (Tab stops on a
 * scripted page, Enter clicks them; a click by the mouse redraws), a
 * code, the hidden part rebuilt node by node (Node.TEXT_NODE) and
 * URL-decoded */
static void test_keypad(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s =
      page(p, "<p>Keypad:</p><table><tr><td id=r>-</td></tr><tr>"
              "<td id=k5 onclick='press(\"5\")'>5</td>"
              "<td id=go onclick='press(\"GO\")'>GO</td></tr></table>"
              "<div class=x style=display:none>Secret%20file%3A%20%C3%A9</div>"
              "<script>let code = [];"
              "function copy(n, f) {"
              "  if (n.nodeType === Node.TEXT_NODE)"
              "    return document.createTextNode(f(n.nodeValue));"
              "  if (n.nodeType !== n.ELEMENT_NODE) return n.cloneNode(true);"
              "  const c = document.createElement(n.tagName);"
              "  for (const a of n.attributes) c.setAttribute(a.name, a.value);"
              "  for (const k of n.childNodes) c.appendChild(copy(k, f));"
              "  return c; }"
              "window.press = function (k) {"
              "  const r = document.getElementById('r');"
              "  if (k === 'GO') {"
              "    if (code.join('') === '55') {"
              "      const e = document.querySelector('.x');"
              "      e.style.display = 'block';"
              "      e.parentNode.replaceChild(copy(e, decodeURIComponent), e);"
              "    }"
              "    return; }"
              "  code.push(k); r.textContent = code.map(() => '*').join(''); };"
              "</script>");
  CTUI_TEST_ASSERT(s && select_named(p, "k5"),
                   "a cell with onclick: a stop for Tab");
  ctui_wm_page_follow(p);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "*") && !has_line(p, "**"), "Enter: pressed");
  /* the second by the mouse, on its cell */
  int row = -1, col = -1;
  select_named(p, "k5");
  CTUI_TEST_ASSERT(
      ctui_wm_markup_view_link_cell(&p->view, p->view.sel, &row, &col) == 0,
      "the cell on screen");
  p->view.sel = -1;
  CTUI_MOUSE_EVENT_DATA click = {.action = CTUI_MOUSE_PRESS,
                                 .button = 0,
                                 .row = g_w.y + row,
                                 .col = g_w.x + col};
  int r = ctui_wm_page_mouse(p, &g_w, &click);
  show(p);
  CTUI_TEST_ASSERT(r == CTUI_WM_PAGE_DONE && has_line(p, "**"),
                   "a click: pressed, and the page asks to be drawn (%d)", r);
  select_named(p, "go");
  ctui_wm_page_follow(p);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "Secret file: \xc3\xa9") && !has_line(p, "%20"),
                   "the hidden part rebuilt and decoded");
  ctui_wm_scripts_close(s);
}

/* Wikipedia's shape: the body listened to for clicks (delegation), a
 * toggle inside it listened to as well -- the toggle a control of its
 * own, the body not one control round the whole page */
static void test_delegated(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s =
      page(p, "<div id=all><p>Text and <a id=l href='#x'>a link</a>.</p>"
              "<span id=t>[show]</span></div>"
              "<script>document.getElementById('all')"
              ".addEventListener('click', () => {});"
              "const t = document.getElementById('t');"
              "t.addEventListener('click', () => {"
              " t.textContent = '[hide]'; });</script>");
  CTUI_TEST_ASSERT(s && !select_named(p, "all") && select_named(p, "l") &&
                       select_named(p, "t"),
                   "a listened box holding links: not a control, its toggle "
                   "one");
  ctui_wm_page_follow(p);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "[hide]"), "the toggle clicked");
  ctui_wm_scripts_close(s);
}

/* a field with tabindex= on a scripted page is a Tab stop, and void: its
 * control closes with it (BeamNG's login: the user name's swallowed the
 * password field, the button, the form) */
static void test_void_stop(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s =
      page(p, "<form method=post action=/login><input id=u tabindex=1>"
              "<input type=password id=pw tabindex=2>"
              "<input type=submit id=go value=Go> <a id=l href=/x>x</a>"
              "</form><script></script>");
  CTUI_TEST_ASSERT(s && select_named(p, "u") && select_named(p, "pw") &&
                       select_named(p, "go") && select_named(p, "l"),
                   "every control after a tabindex= field its own");
  ctui_wm_scripts_close(s);
}

/* links a script makes (setAttribute, innerHTML) go where they say, a
 * click listened on one too (Codex's menu items: Vue listens) */
static void test_made_links(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s =
      page(p, "<p id=box>-</p><p id=more></p><script>"
              "const a = document.createElement('a');"
              "a.setAttribute('href', '/p?a=1&copy=2');"
              "a.id = 'made';"
              "a.textContent = 'made';"
              "a.addEventListener('click', () => {});"
              "document.getElementById('box').appendChild(a);"
              "document.getElementById('more').innerHTML ="
              "  '<a id=inner href=\"/q?x=1&amp;y=2\">in</a>';</script>");
  show(p);
  const char *l =
      select_named(p, "made") ? ctui_wm_markup_view_link(&p->view) : NULL;
  CTUI_TEST_ASSERT(s && l && !strcmp(l, "/p?a=1&copy=2"),
                   "a link setAttribute made, listened: its address (%s)",
                   l ? l : "none");
  l = select_named(p, "inner") ? ctui_wm_markup_view_link(&p->view) : NULL;
  CTUI_TEST_ASSERT(l && !strcmp(l, "/q?x=1&y=2"),
                   "one innerHTML made: its address (%s)", l ? l : "none");
  ctui_wm_scripts_close(s);
}

/* the selected link's element's id, "" none */
static const char *sel_id(const CTUI_WM_PAGE *p) {
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  int e =
      p->view.sel >= 0
          ? ctui_wm_markup_link_node(p->view.doc, &p->view.lines, p->view.sel)
          : -1;
  const char *id = d && e > 0 ? ctui_wm_dom_attr(d, e, "id") : NULL;
  return id ? id : "";
}

/* what Vue renders by (Wikipedia's search box, Codex): comments as
 * anchors, SVG's namespace, then focus() on the box it made again under
 * the typing -- and never a focus() as the page loads (BeamNG's) */
static void test_vue_dom(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s = page(
      p, "<p><a id=l href=/x>x</a></p><div id=box><input id=old></div>"
         "<p id=out>-</p><script>"
         "const NS = 'http://www.w3.org/2000/svg';"
         "const box = document.getElementById('box');"
         "const c = document.createComment('v-if');"
         "box.appendChild(c);"
         "const svg = document.createElementNS(NS, 'svg');"
         "const path = document.createElementNS(NS, 'path');"
         "const g = document.createElement('g');"
         "svg.appendChild(g);"
         "document.getElementById('out').textContent = [c.nodeType, c.data,"
         " c.parentNode === box && box.lastChild === c, path instanceof"
         " SVGElement, g instanceof SVGElement, box instanceof SVGElement,"
         " svg instanceof SVGSVGElement, box.namespaceURI === NS,"
         " typeof HTMLDocument].join(' ');"
         "const old = document.getElementById('old');"
         "old.focus();"
         "old.addEventListener('input', () => {"
         " box.innerHTML = '';"
         " const n = document.createElement('input');"
         " n.id = 'new';"
         " box.appendChild(n);"
         " n.focus(); });</script>");
  show(p);
  CTUI_TEST_ASSERT(s && has_line(p, "8 v-if true true true false true false "
                                    "function"),
                   "a comment, SVG's elements by namespace");
  CTUI_TEST_ASSERT(!*sel_id(p), "a focus() as the page loads: nothing "
                                "selected, the keys the app's");
  CTUI_TEST_ASSERT(select_named(p, "old") &&
                       ctui_wm_page_follow(p) == CTUI_WM_PAGE_FIELD,
                   "the field typed into");
  ctui_wm_page_field_typed(p, "li", 0);
  show(p);
  CTUI_TEST_ASSERT(!strcmp(sel_id(p), "new"),
                   "focus() on the box made again under the typing: it's "
                   "selected (%s)",
                   sel_id(p));
  ctui_wm_scripts_close(s);
}

static void test_dialogs(CTUI_WM_PAGE *p) {
  g_alerts[0] = '\0';
  g_answer = "Bob";
  g_yes = 1;
  CTUI_WM_SCRIPTS *s = page(p, "<p id=a>-</p><p id=b>-</p><script>"
                               "document.getElementById('a').textContent ="
                               "  'hello ' + prompt('Your name?', 'x');"
                               "document.getElementById('b').textContent ="
                               "  confirm('Sure?') ? 'yes' : 'no';</script>");
  CTUI_TEST_ASSERT(s && has_line(p, "hello Bob") && has_line(p, "yes") &&
                       !strcmp(g_alerts, "[Your name?][Sure?]"),
                   "prompt and confirm answered (%s)", g_alerts);
  ctui_wm_scripts_close(s);
  g_answer = NULL;
  s = page(p, "<p id=a>-</p><script>document.getElementById('a').textContent"
              " = String(prompt('Name?'));</script>");
  CTUI_TEST_ASSERT(s && has_line(p, "null"), "a cancelled prompt: null");
  ctui_wm_scripts_close(s);
}

static void test_cancel(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s =
      page(p, "<p><a id=l href=\"https://elsewhere.test/\" "
              "onclick=\"return false\">away</a> <a id=m href=\"#\">m</a></p>"
              "<p id=log>-</p><script>"
              "document.getElementById('m').addEventListener('click',"
              "  e => { e.preventDefault();"
              "         document.getElementById('log').textContent ="
              "           'clicked ' + e.target.id; });</script>");
  CTUI_TEST_ASSERT(s && select_named(p, "l"), "the link");
  CTUI_TEST_ASSERT(ctui_wm_page_follow(p) == CTUI_WM_PAGE_DONE && !p->job &&
                       !strncmp(p->cur.url, "about:frame", 11),
                   "onclick returning false: not followed");
  select_named(p, "m");
  ctui_wm_page_follow(p);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "clicked m"),
                   "addEventListener: heard, preventDefault");
  ctui_wm_scripts_close(s);
}

static void test_timers(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s =
      page(p, "<p id=a>0</p><script>let n = 0;"
              "const t = setInterval(() => {"
              "  document.getElementById('a').textContent = 'tick ' + (++n);"
              "  if (n === 3) clearInterval(t); }, 50);"
              "setTimeout(() => document.getElementById('a').dataset.once ="
              "  'yes', 10);</script>");
  long long now = 1LL << 40; /* far ahead: everything due */
  CTUI_TEST_ASSERT(s && ctui_wm_scripts_next_ms(s, 0) >= 0, "timers waiting");
  for (int i = 0; i < 5; i++) {
    ctui_wm_scripts_tick(s, now + i * 1000);
  }
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "tick 3") && ctui_wm_scripts_next_ms(s, 0) < 0,
                   "the interval three times, then cleared; none left");
  ctui_wm_scripts_close(s);
}

static void test_storage(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s = page(p, "<script>localStorage.setItem('seen', '1');"
                               "localStorage.n = 5;</script>");
  ctui_wm_scripts_close(s);
  s = page(p, "<p id=a>-</p><script>document.getElementById('a').textContent"
              " = 'seen ' + localStorage.getItem('seen') + ' n ' +"
              " localStorage.n + ' of ' + localStorage.length;</script>");
  CTUI_TEST_ASSERT(s && has_line(p, "seen 1 n 5 of 2"),
                   "localStorage kept for the session, by origin");
  ctui_wm_scripts_close(s);
  ctui_wm_scripts_storage_clear(&g_store);
  s = page(p, "<p id=a>-</p><script>document.getElementById('a').textContent"
              " = 'now ' + localStorage.getItem('seen');</script>");
  CTUI_TEST_ASSERT(s && has_line(p, "now null"), "... gone when cleared");
  ctui_wm_scripts_close(s);
}

static void test_limits(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s =
      page(p, "<p id=a>before</p><script>while (true) {}</script>"
              "<script>document.getElementById('a').textContent = 'after';"
              "</script><script src=\"/common--html/html-block-iframe.js\">"
              "</script><script src=\"/local--files/x/game.js\"></script>"
              "<script>undefinedFunction();</script>");
  CTUI_TEST_ASSERT(s && said(p, "stopped after 300 ms"),
                   "an endless loop: stopped by the budget");
  CTUI_TEST_ASSERT(has_line(p, "after"), "the next script runs");
  CTUI_TEST_ASSERT(!said(p, "html-block-iframe") && said(p, "game.js") &&
                       said(p, "undefinedFunction"),
                   "Wikidot's resizer skipped quietly, another linked one "
                   "said, an error in the console");
  /* the page parsed again: the scripts' tree is gone */
  ctui_wm_page_set_reader(p, p->reader);
  CTUI_TEST_ASSERT(ctui_wm_scripts_stale(s) &&
                       ctui_wm_scripts_run(s, "1", 1, "x") == -1,
                   "a new tree: stale, nothing runs");
  ctui_wm_scripts_tick(s, 1LL << 41);
  ctui_wm_scripts_close(s);
}

/* the fetches waited for and handed to the page; then its scripts on */
static void pump(CTUI_WM_PAGE *p, CTUI_WM_SCRIPTS *s) {
  struct pollfd pf = {.fd = ctui_wm_fetch_fd(p->fx), .events = POLLIN};
  long long g, t;
  for (int i = 0; i < 200 && ctui_wm_page_loading(p, &g, &t); i++) {
    CTUI_WM_FETCHED r;
    if (ctui_wm_fetch_take(p->fx, &r)) {
      if (!ctui_wm_page_take(p, &r)) {
        ctui_wm_fetched_free(&r);
      }
      if (s) {
        ctui_wm_scripts_tick(s, 0);
      }
      continue;
    }
    poll(&pf, 1, 20);
  }
  show(p);
}

/* a block's linked scripts: its wiki's fetched and run where they stand,
 * what follows held back meanwhile; a CDN's refused, one that failed
 * passed over; where the frame is (location) */
static void test_linked(CTUI_WM_PAGE *p) {
  ctui_wm_page_open(p, BLOCK);
  pump(p, NULL);
  p->scripted = 1;
  ctui_wm_page_set_reader(p, p->reader);
  show(p);
  CTUI_WM_SCRIPTS *s =
      ctui_wm_scripts_open(p, &QJS, &UI, "https://scp-wiki.wdfiles.com", 300);
  CTUI_TEST_ASSERT(
      s && ctui_wm_scripts_run_page(s, ctui_wm_scripts_wikidot_linked) == 1 &&
          ctui_wm_scripts_loading(s),
      "a linked script coming: the rest wait");
  show(p);
  CTUI_TEST_ASSERT(!has_line(p, "inline 2") && has_line(p, "-"),
                   "... nothing after it run yet, load not told");
  pump(p, s);
  CTUI_TEST_ASSERT(!ctui_wm_scripts_loading(s) &&
                       has_line(p, "inline 1 loading, lib, two, inline 2 42 "
                                   "two, load complete"),
                   "in order once they came (the wiki's two hosts), then "
                   "load");
  CTUI_TEST_ASSERT(said(p, "jquery.min.js: not run") && said(p, "missing.js") &&
                       !said(p, "html-block-iframe"),
                   "a CDN's refused and said, a missing one said and passed "
                   "over, Wikidot's resizer skipped quietly");
  CTUI_TEST_ASSERT(
      has_line(p, "https://scp-wiki.wdfiles.com/local--html/t/h1/") &&
          has_line(p, "https: scp-wiki.wdfiles.com") &&
          has_line(p, "/local--html/t/h1/scp-wiki.wikidot.com/ true true "
                      "true"),
      "location and document.URL: the frame's own address");
  CTUI_TEST_ASSERT(said(p, "scripts loaded: the engine holds"),
                   "what the engine holds said in the console");
  static const char HASH[] =
      "addEventListener('hashchange', (e) => document.getElementById('b')"
      ".textContent = 'hash ' + location.hash + ' ' + e.newURL.endsWith('#x')"
      " + ' ' + location.href.endsWith('/#x'));"
      "location.hash = 'x';";
  ctui_wm_scripts_run(s, HASH, sizeof HASH - 1, "hash");
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "hash #x true true"),
                   "a hash set: hashchange, the address with it");
  ctui_wm_scripts_close(s);
}

/* the element with id, -1 none */
static int by_id(const CTUI_WM_DOM *d, const char *id) {
  for (int e = 0; d && (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0;) {
    const char *v = d->nodes[e].type == CTUI_WM_DOM_ELEM
                        ? ctui_wm_dom_attr(d, e, "id")
                        : NULL;
    if (v && !strcmp(v, id)) {
      return e;
    }
  }
  return -1;
}

/* document.write() while the page loads: after the script, in order;
 * currentScript */
static void test_write(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s =
      page(p, "<p>first</p><script id=w>document.write('<p id=one>one ' +"
              " document.currentScript.id + '</p>');"
              "document.writeln('<p>two</p>');</script><p id=last>last</p>"
              "<script>document.getElementById('last').textContent +="
              " ' ' + document.querySelectorAll('p').length +"
              " ' ' + (document.currentScript.previousElementSibling.id);"
              "addEventListener('load', () => document.write('<p>late</p>'));"
              "</script>");
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  int one = by_id(d, "one"), w = by_id(d, "w");
  CTUI_TEST_ASSERT(s && has_line(p, "one w") && has_line(p, "two") &&
                       one >= 0 && w >= 0 && d->nodes[w].next == one,
                   "written after the script, in order, currentScript");
  CTUI_TEST_ASSERT(has_line(p, "last 4 last") && !has_line(p, "late") &&
                       said(p, "document.write after the page loaded"),
                   "the next script sees it; after load: not done, said");
  ctui_wm_scripts_close(s);
}

/* focus and blur heard only where they happen, focusin / focusout above */
static void test_focus(CTUI_WM_PAGE *p) {
  CTUI_WM_SCRIPTS *s = page(
      p, "<div id=box><p><a id=l href=#here>link</a> <a id=m href=#there>"
         "other</a></p></div><p id=out>-</p><script>"
         "const got = [], out = document.getElementById('out');"
         "const say = (w) => () => { got.push(w);"
         "  out.textContent = got.join(' / '); };"
         "const box = document.getElementById('box');"
         "for (const t of ['focus', 'blur', 'focusin', 'focusout'])"
         "  box.addEventListener(t, say('box ' + t));"
         "document.getElementById('l').onfocus = say('l focus');"
         "document.getElementById('l').addEventListener('blur', (e) =>"
         "  say('l blur ' + e.bubbles + ' ' + (e instanceof FocusEvent))());"
         "</script>");
  CTUI_TEST_ASSERT(s && select_named(p, "l"), "the link selected");
  ctui_wm_page_focus_moved(p);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "l focus / box focusin") &&
                       !has_line(p, "box focus /"),
                   "focus: the link's own, focusin up to its box");
  select_named(p, "m");
  ctui_wm_page_focus_moved(p);
  show(p);
  CTUI_TEST_ASSERT(has_line(p, "l blur false true / box focusout /") &&
                       !has_line(p, "box blur"),
                   "blur: the link's own (not bubbling, a FocusEvent), "
                   "focusout and focusin up");
  ctui_wm_scripts_close(s);
}

/* which pages may run their scripts: an author's [[html]] block on
 * Wikidot, nothing else (the user's call, session 145) */
static void test_blocks(void) {
  CTUI_TEST_ASSERT(
      ctui_wm_scripts_wikidot_block(
          "https://scp-wiki.wdfiles.com/local--html/scp-245/d47-29/"
          "scp-wiki.wikidot.com/") &&
          ctui_wm_scripts_wikidot_block(
              "https://Other-Wiki.WDFILES.com/local--html/x/y/z/"),
      "an author's block, any wiki");
  CTUI_TEST_ASSERT(
      !ctui_wm_scripts_wikidot_block("https://scp-wiki.wikidot.com/scp-245") &&
          !ctui_wm_scripts_wikidot_block(
              "https://scp-wiki.wdfiles.com/local--files/x/game.js") &&
          !ctui_wm_scripts_wikidot_block(
              "https://interwiki.scpwiki.com/interwikiFrame.html") &&
          !ctui_wm_scripts_wikidot_block(
              "https://evil.test/x.wdfiles.com/local--html/a/") &&
          !ctui_wm_scripts_wikidot_block("https://wdfiles.com.evil.test/"
                                         "local--html/a/") &&
          !ctui_wm_scripts_wikidot_block(NULL),
      "nothing else: the wiki's pages, its files, its interwiki frames, "
      "look-alikes");
  const char *b = BLOCK;
  CTUI_TEST_ASSERT(
      ctui_wm_scripts_wikidot_linked(b, WIKI "/local--files/t/a.js") ==
              CTUI_WM_SCRIPTS_FETCH &&
          ctui_wm_scripts_wikidot_linked(
              b, "http://scp-wiki.wikidot.com/local--files/t/a.js") ==
              CTUI_WM_SCRIPTS_FETCH &&
          ctui_wm_scripts_wikidot_linked(
              b, WIKI "/common--javascript/html-block-iframe.js") ==
              CTUI_WM_SCRIPTS_SKIP,
      "a block's linked scripts: its own wiki's fetched, Wikidot's resizer "
      "skipped");
  CTUI_TEST_ASSERT(
      ctui_wm_scripts_wikidot_linked(
          b, "https://other.wdfiles.com/local--files/t/a.js") ==
              CTUI_WM_SCRIPTS_REFUSE &&
          ctui_wm_scripts_wikidot_linked(
              b, "https://ajax.googleapis.com/ajax/libs/jquery.js") ==
              CTUI_WM_SCRIPTS_REFUSE &&
          ctui_wm_scripts_wikidot_linked(
              b, "https://xscp-wiki.wdfiles.com/local--files/a.js") ==
              CTUI_WM_SCRIPTS_REFUSE &&
          ctui_wm_scripts_wikidot_linked(
              "https://scp-wiki.wdfiles.com.evil.test/local--html/a/",
              "https://scp-wiki.wdfiles.com.evil.test/a.js") ==
              CTUI_WM_SCRIPTS_REFUSE &&
          ctui_wm_scripts_wikidot_linked(b, "javascript:alert(1)") ==
              CTUI_WM_SCRIPTS_REFUSE &&
          ctui_wm_scripts_wikidot_linked("about:frame1", "about:x.js") ==
              CTUI_WM_SCRIPTS_REFUSE,
      "... another wiki's, a CDN's, look-alikes, other schemes refused");
}

int main(void) {
  ctui_log_init(E_ALL);
  g_comp = ctui_compositor_create(20, 60);
  g_w = ctui_widget_make(0, 0, 60, 20, NULL, NULL, NULL);
  ctui_widget_init(&g_w, g_comp);
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(&NET, 2, NULL);
  CTUI_WM_PAGE p;
  ctui_wm_page_init(&p, fx);
  p.reader = 0;
  p.local = local;
  test_tree(&p);
  test_password(&p);
  test_keypad(&p);
  test_delegated(&p);
  test_void_stop(&p);
  test_vue_dom(&p);
  test_made_links(&p);
  test_dialogs(&p);
  test_cancel(&p);
  test_timers(&p);
  test_storage(&p);
  test_limits(&p);
  test_write(&p);
  test_linked(&p);
  test_focus(&p);
  test_blocks();
  ctui_wm_page_free(&p);
  ctui_wm_fetch_free(fx);
  ctui_wm_scripts_storage_clear(&g_store);
  ctui_compositor_free(g_comp);
  return ctui_test_summary();
}
