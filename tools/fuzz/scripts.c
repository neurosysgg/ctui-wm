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

static int no_http(const CSERVE_HTTP_REQ *req, CSERVE_HTTP_REPLY *reply,
                   char *err, size_t cap) {
  (void)req, (void)reply;
  snprintf(err, cap, "no net");
  return -1;
}
static int no_header(const CSERVE_HTTP_REPLY *reply, const char *name,
                     char *val, size_t cap) {
  (void)reply, (void)name, (void)val, (void)cap;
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
static const CTUI_WM_SCRIPT_UI SCRIPT_UI = {.alert = ui_alert,
                                            .confirm = ui_confirm,
                                            .prompt = ui_prompt,
                                            .go = ui_go,
                                            .storage = &g_store};

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static CTUI_WM_FETCH *fetch;
  if (!fetch) {
    ctui_log_init(0);
    fetch = ctui_wm_fetch_new(&NET, 1, NULL);
  }

  char *part[2];
  fuzz_split(data, size, part, 2);
  g_html = part[0];
  /* the page as an integrity= value, the script as the file it hashes */
  ctui_wm_scripts_integrity(part[0], part[1], strlen(part[1]));
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.reader = 0;
  page.local = local;
  ctui_wm_page_open(&page, "about:fuzz");
  page.scripted = 1;
  ctui_wm_page_set_reader(&page, 0);
  CTUI_WM_SCRIPTS *scripts =
      ctui_wm_scripts_open(&page, &QJS, &SCRIPT_UI, "https://fuzz.test", 50);

  if (scripts) {
    ctui_wm_scripts_run(scripts, part[1], strlen(part[1]), "fuzz.js");
    ctui_wm_scripts_run_page(scripts, NULL);

    for (int i = 0; i < 3; i++) {
      ctui_wm_scripts_tick(scripts, 1LL << (40 + i));
    }

    /* what they changed, laid out */
    ctui_wm_page_settle(&page);
    CMARKUP_LINES lines = {0};

    if (page.view.doc && cmarkup_layout(page.view.doc, 40, &lines) == 0) {
      cmarkup_lines_free(&lines);
    }

    /* a click on every link's element, its listeners hearing it */
    for (int k = 0; page.view.doc && k < page.view.lines.nlinks && k < 16;
         k++) {
      ctui_wm_page_fire(&page, "click",
                        cmarkup_link_node(page.view.doc, &page.view.lines, k),
                        NULL);
    }

    ctui_wm_scripts_close(scripts);
  }

  ctui_wm_page_free(&page);
  ctui_wm_scripts_storage_clear(&g_store);
  fuzz_free(part, 2);

  return 0;
}
