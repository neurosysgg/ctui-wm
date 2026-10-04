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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- a page from the app's own (no net) --- */

static const char *g_html;
static int local(void *ctx, const char *url, CTUI_WM_BUF *html, char *to,
                 size_t cap) {
  (void)ctx, (void)url, (void)to, (void)cap;
  ctui_wm_buf_add(html, g_html, strlen(g_html));
  return 0;
}

static int no_http(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                   char *err, size_t cap) {
  (void)req, (void)rep;
  snprintf(err, cap, "no net here");
  return -1;
}
static int no_header(const CTUI_WM_HTTP_REPLY *rep, const char *name, char *val,
                     size_t cap) {
  (void)rep, (void)name, (void)val, (void)cap;
  return 0;
}
static const CTUI_WM_NET_OPS NET = {.http = no_http, .header = no_header};

static const CTUI_WM_SCRIPT_OPS QJS = {
    .open = ctui_wm_qjs_open,
    .run = ctui_wm_qjs_run,
    .hear = ctui_wm_qjs_hear,
    .timer = ctui_wm_qjs_timer,
    .close = ctui_wm_qjs_close,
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
static const CTUI_WM_SCRIPT_UI UI = {
    .alert = ui_alert, .confirm = ui_confirm, .prompt = ui_prompt};

static int skip(const char *src) {
  return strstr(src, "html-block-iframe.js") != NULL;
}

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
    ctui_wm_scripts_run_page(s, skip);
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
  ctui_wm_scripts_storage_clear();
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
}

int main(void) {
  ctui_log_init(E_ALL);
  g_comp = ctui_compositor_create(20, 60);
  g_w = ctui_widget_make(0, 0, 60, 20, NULL, NULL, NULL);
  ctui_widget_init(&g_w, g_comp);
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(&NET, 1, NULL);
  CTUI_WM_PAGE p;
  ctui_wm_page_init(&p, fx);
  p.reader = 0;
  p.local = local;
  test_tree(&p);
  test_password(&p);
  test_keypad(&p);
  test_dialogs(&p);
  test_cancel(&p);
  test_timers(&p);
  test_storage(&p);
  test_limits(&p);
  test_blocks();
  ctui_wm_page_free(&p);
  ctui_wm_fetch_free(fx);
  ctui_wm_scripts_storage_clear();
  ctui_compositor_free(g_comp);
  return ctui_test_summary();
}
