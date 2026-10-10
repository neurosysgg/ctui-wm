/* a page's scripts (src/webview/scripts.c's host table under
 * plugins/qjs's engine, web v2 set 4): the input cut at its first NUL
 * into a page's HTML and a script, run on the page as a frame whose
 * scripts were let run (its own <script>s too), its timers fired, the
 * page restyled and laid out, the scripts closed. What scripts send the
 * host -- bad names, selectors, nodes that went, trees too deep, markup
 * in innerHTML -- must not hurt it; the budget cuts a loop that won't
 * end. The page's text is read as an integrity= value too (the script
 * its file). */
#include "fuzz.h"

#include "jsdom.h"
#include "web/fetch.h"
#include "web/page.h"
#include "webview/scripts.h"

#include "ctui.h"

static const char *g_html;
static int local(void *ctx, const char *url, CTUI_BUF *html, char *to,
                 size_t cap) {
  (void)ctx, (void)url, (void)to, (void)cap;
  ctui_buf_add(html, g_html, strlen(g_html));
  return 0;
}

static int no_http(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                   char *err, size_t cap) {
  (void)req, (void)rep;
  snprintf(err, cap, "no net");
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
    .answer = ctui_wm_qjs_answer,
    .hear_ev = ctui_wm_qjs_hear_ev,
    .close = ctui_wm_qjs_close,
};

static void ui_alert(void *ctx, const char *msg) { (void)ctx, (void)msg; }
static int ui_confirm(void *ctx, const char *msg) {
  (void)ctx;
  return msg[0] & 1;
}
static char *ui_prompt(void *ctx, const char *msg, const char *def) {
  (void)ctx;
  return msg[0] & 1 ? strdup(def) : NULL;
}
static void ui_go(void *ctx, const char *url) { (void)ctx, (void)url; }
static CTUI_WM_SCRIPT_STORAGE g_store;
static const CTUI_WM_SCRIPT_UI UI = {.alert = ui_alert,
                                     .confirm = ui_confirm,
                                     .prompt = ui_prompt,
                                     .go = ui_go,
                                     .storage = &g_store};

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static CTUI_WM_FETCH *fx;
  if (!fx) {
    ctui_log_init(0);
    fx = ctui_wm_fetch_new(&NET, 1, NULL);
  }
  char *part[2];
  fuzz_split(data, size, part, 2);
  g_html = part[0];
  /* the page as an integrity= value, the script as the file it hashes */
  ctui_wm_scripts_integrity(part[0], part[1], strlen(part[1]));
  CTUI_WM_PAGE p;
  ctui_wm_page_init(&p, fx);
  p.reader = 0;
  p.local = local;
  ctui_wm_page_open(&p, "about:fuzz");
  p.scripted = 1;
  ctui_wm_page_set_reader(&p, 0);
  CTUI_WM_SCRIPTS *s =
      ctui_wm_scripts_open(&p, &QJS, &UI, "https://fuzz.test", 50);
  if (s) {
    ctui_wm_scripts_run(s, part[1], strlen(part[1]), "fuzz.js");
    ctui_wm_scripts_run_page(s, NULL);
    for (int i = 0; i < 3; i++) {
      ctui_wm_scripts_tick(s, 1LL << (40 + i));
    }
    /* what they changed, laid out */
    ctui_wm_page_settle(&p);
    CTUI_WM_MARKUP_LINES l = {0};
    if (p.view.doc && ctui_wm_markup_layout(p.view.doc, 40, &l) == 0) {
      ctui_wm_markup_lines_free(&l);
    }
    /* a click on every link's element, its listeners hearing it */
    for (int k = 0; p.view.doc && k < p.view.lines.nlinks && k < 16; k++) {
      ctui_wm_page_fire(&p, "click",
                        ctui_wm_markup_link_node(p.view.doc, &p.view.lines, k),
                        NULL);
    }
    ctui_wm_scripts_close(s);
  }
  ctui_wm_page_free(&p);
  ctui_wm_scripts_storage_clear(&g_store);
  fuzz_free(part, 2);
  return 0;
}
