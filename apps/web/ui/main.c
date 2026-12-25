/* ctui-web (PLAN.md "Integrations", i5 + i6): a page in reader mode
 * (`ctui-web URL`, browser.c; i5), and the site searches' words (i6a: the
 * launcher opens `gh ctui` in the browser, base/sites.h); a search's
 * results and Wiki come with i6b. */
#define _DEFAULT_SOURCE

#include "browser.h"
#include "cli.h"
#include "dump_scripts.h"
#include "home.h"
#include "import.h"
#include "inspect.h"

#include "app/appshell.h"
#include "base/charset.h"
#include "base/sites.h"
#include "http.h"
#include "markup/markup.h"
#include "net.h"
#include "web/url.h"

#include "ctui.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const CTUI_WM_NET_OPS NET = {.http = cserve_net_http,
                                    .header = cserve_http_reply_header,
                                    .http_stream = cserve_net_http_stream};

void ctui_wm_web_usage(FILE *file) {
  fprintf(file,
          "usage: ctui-web [URL | WORDS]   a page, in reader mode (no URL: "
          "the home page)\n"
          "       ctui-web WORD ...\n"
          "  open URL|WORDS        the page (words: the default site's "
          "search, `gh ctui` GitHub's)\n"
          "  search KEY QUERY...   the URL searching a site (KEY ?: the "
          "default one)\n"
          "  sites                 the site searches the launcher knows "
          "(`gh ctui`)\n"
          "  sites add PAGE [KEY]  a site's own search, found from its page "
          "(OpenSearch)\n"
          "  sites add URL KEY [NAME]   one by hand: a URL with {q} (or %%s) "
          "for the query\n"
          "  sites remove KEY      gone from the launcher (a shipped one "
          "stays gone)\n"
          "  sites default KEY     the site `? query` searches\n"
          "  sites import zen|firefox [PROFILE]   the searches you added in "
          "the browser\n"
          "  sites import bangs FILE KEY...       those bangs from your copy "
          "of\n"
          "                        DuckDuckGo's list "
          "(https://duckduckgo.com/bang.js)\n"
          "  sites check [KEY...]  each site's search tried; what doesn't "
          "answer\n"
          "  import zen|firefox [PROFILE]   the browser's bookmarks (a folder "
          "\"From Zen\",\n"
          "                        done again: refreshed) and its last %d "
          "days of history\n"
          "                        (visited links, the recent pages)\n"
          "  passwords [zen|firefox|PROFILE|off]   where saved logins come "
          "from (p on a\n"
          "                        login form fills one): a browser's "
          "profile, read live;\n"
          "                        nothing until you say\n"
          "  scripts [ask|off|allow SITE|never SITE|forget SITE]   which "
          "sites' pages\n"
          "                        run their scripts (asked once per site; "
          "no word: the\n"
          "                        decisions kept)\n"
          "  filters [default on|off | test URL [PAGE] [TYPE] | builtin |\n"
          "           lists | subscribe URL | unsubscribe URL|N | update "
          "[--all]]\n"
          "                        "
          "what a page may not fetch "
          "(uBlock Origin's rules:\n"
          "                        a built-in list, subscribed lists -- "
          "uBlock Origin's\n"
          "                        defaults, kept fresh in the background "
          "-- and yours,\n"
          "                        in the file it names; test: the rule "
          "that blocks URL,\n"
          "                        TYPE script unless said; update: the "
          "lists due now)\n"
          "  home [--90s]          the shipped home page's source: "
          "make your own in\n"
          "                        ~/.config/ctui-web/home.html from it "
          "(--90s: a 1997 one)\n"
          "  dump [URL|FILE|-] [--all] [--width=N] [--no-css] [--color] "
          "[--frames]\n"
          "       [--source] [--cell=WxH] [--scripts]\n"
          "                        the page as text, laid out (reader mode "
          "unless --all;\n"
          "                        a URL's linked sheets too unless --no-css; "
          "--color: the\n"
          "                        page's colours as the terminal's; "
          "--frames: as where\n"
          "                        controls are drawn, what's drawn under "
          "the text listed\n"
          "                        and the page's own menus; "
          "--source: the source,\n"
          "                        coloured as View > Document Source; "
          "--cell: pictures\n"
          "                        sized for cells of W x H px, 8x16 "
          "unsaid; --scripts: a\n"
          "                        URL whole once its scripts ran, as if its "
          "site were\n"
          "                        allowed (nothing kept), then its console)\n"

          "  query SELECTOR [URL|FILE|-] [--html | --attr=NAME | --path | "
          "--tree | --count |\n"
          "       --why]\n"
          "                        the elements a CSS selector picks out of "
          "a page (stdin\n"
          "                        without one): their text, a line each; "
          "--why: the rules\n"
          "                        each matches and what was computed (the "
          "dev console's\n"
          "                        Styles)\n"
          "Yours are in %s.\n",
          CTUI_WM_WEB_IMPORT_DAYS, ctui_wm_sites_user_path());
}

/* --- the net --- */

const CTUI_WM_NET_OPS *ctui_wm_web_net(void) { return &NET; }

CTUI_WM_FETCH *ctui_wm_web_fetcher(void) {
  CTUI_WM_FETCH *fetch = ctui_wm_fetch_new(&NET, 4, NULL);
  if (!fetch) {
    fprintf(stderr, "ctui-web: can't start fetching\n");
  }

  else {
    ctui_wm_fetch_pace(fetch, NULL, 1000);
  }

  return fetch;
}

unsigned ctui_wm_web_ask(CTUI_WM_FETCH *fetch, const char *url,
                         const char *accept) {
  char line[256];
  snprintf(line, sizeof line, "Accept: %s", accept ? accept : "");
  const char *headers[] = {line, NULL};
  CSERVE_HTTP_REQ req = {.url = url,
                         .headers = accept ? headers : NULL,
                         .timeout_ms = CTUI_WM_WEB_TIMEOUT_MS,
                         .max = 4u << 20};

  /* as a browser, without cookies */
  return ctui_wm_fetch_as(fetch, &req, 0, NULL, NULL);
}

int ctui_wm_web_get(CTUI_WM_FETCH *fetch, const char *url, const char *accept,
                    CTUI_WM_FETCHED *fetched) {
  unsigned id = ctui_wm_web_ask(fetch, url, accept);
  while (id) {
    struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};
    if (poll(&poll_fd, 1, CTUI_WM_WEB_TIMEOUT_MS + 5000) <= 0) {
      return -1;
    }

    while (ctui_wm_fetch_take(fetch, fetched)) {
      if (fetched->id == id) {
        return 0;
      }

      ctui_wm_fetched_free(fetched);
    }
  }

  return -1;
}

/* --- queries --- */

static void read_all(FILE *file, CTUI_BUF *buf) {
  char chunk[65536];
  for (;;) {
    size_t got = fread(chunk, 1, sizeof chunk, file);
    ctui_buf_add(buf, chunk, got);

    if (got < sizeof chunk) {
      return;
    }
  }
}

/* the page from where (a URL, a file, "-" = stdin) as UTF-8 into b: 0,
 * or -1 (said). url (NULL: not wanted): where a URL's redirects led, ""
 * for a file named by its path. A file:// URL is read by the fetcher, as
 * the browser does */
static int page_text(const char *where, CTUI_BUF *buf, char *url, size_t cap) {
  if (url) {
    url[0] = '\0';
  }

  char *raw = NULL;
  size_t size = 0;
  char type[128] = "";

  if (!strncmp(where, "http://", 7) || !strncmp(where, "https://", 8) ||
      !strncmp(where, "file://", 7)) {
    CTUI_WM_FETCH *fetch = ctui_wm_web_fetcher();
    CTUI_WM_FETCHED fetched;

    if (!fetch ||
        ctui_wm_web_get(fetch, where, "text/html, */*;q=0.5", &fetched) != 0) {
      fprintf(stderr, "ctui-web: %s didn't answer\n", where);
      ctui_wm_fetch_free(fetch);
      return -1;
    }

    if (fetched.status != 200 || !fetched.body) {
      fprintf(stderr, "ctui-web: %s: %s\n", where,
              !fetched.status   ? fetched.err
              : where[0] == 'f' ? "no such file"
                                : "not found (HTTP)");
      ctui_wm_fetched_free(&fetched);
      ctui_wm_fetch_free(fetch);

      return -1;
    }

    raw = fetched.body;
    size = fetched.len;
    fetched.body = NULL;
    snprintf(type, sizeof type, "%s", fetched.type);

    if (url) {
      snprintf(url, cap, "%s", fetched.url ? fetched.url : where);
    }

    ctui_wm_fetched_free(&fetched);
    ctui_wm_fetch_free(fetch);
  }

  else {
    CTUI_BUF in = {0};
    if (!strcmp(where, "-")) {
      read_all(stdin, &in);
    }

    else {
      FILE *file = fopen(where, "rb");
      if (!file) {
        fprintf(stderr, "ctui-web: %s: %s\n", where, strerror(errno));
        return -1;
      }

      read_all(file, &in);
      fclose(file);
    }

    raw = in.s;
    size = in.len;
  }

  char charset[64] = "";
  if (!ctui_wm_charset_of_type(type, charset, sizeof charset)) {
    ctui_wm_charset_sniff(raw ? raw : "", size < 4096 ? size : 4096, charset,
                          sizeof charset);
  }

  if (!raw || ctui_wm_charset_utf8(charset, raw, size, buf) != 0 || !buf->s) {
    free(buf->s);
    *buf = (CTUI_BUF){0};
    ctui_buf_add(buf, raw ? raw : "", size);
  }

  free(raw);
  return 0;
}

static int query_why(const CMARKUP_DOM *dom, const char *sel, const char *url);

static int query(int argc, char **argv) {
  const char *sel = NULL;
  const char *where = "-";
  const char *attr = NULL;
  int how = CTUI_WM_QUERY_TEXT;
  int count = 0;
  int pos = 0;
  int why = 0;

  for (int i = 0; i < argc; i++) {
    if (!strcmp(argv[i], "--html")) {
      how = CTUI_WM_QUERY_HTML;
    }

    else if (!strncmp(argv[i], "--attr=", 7) && argv[i][7]) {
      how = CTUI_WM_QUERY_ATTR;
      attr = argv[i] + 7;
    }

    else if (!strcmp(argv[i], "--path")) {
      how = CTUI_WM_QUERY_PATH;
    }

    else if (!strcmp(argv[i], "--tree")) {
      how = CTUI_WM_QUERY_TREE;
    }

    else if (!strcmp(argv[i], "--count")) {
      count = 1;
    }

    else if (!strcmp(argv[i], "--why")) {
      why = 1;
    }

    else if (argv[i][0] == '-' && argv[i][1] == '-') {
      ctui_wm_web_usage(stderr);
      return 2;
    }

    else if (pos == 0) {
      sel = argv[i];
      pos++;
    }

    else if (pos == 1) {
      where = argv[i];
      pos++;
    }

    else {
      ctui_wm_web_usage(stderr);
      return 2;
    }
  }

  if (!sel) {
    ctui_wm_web_usage(stderr);
    return 2;
  }

  CTUI_BUF page = {0};
  char url[4096];

  if (page_text(where, &page, url, sizeof url) != 0) {
    return 1;
  }

  CMARKUP_DOM *dom = cmarkup_dom_parse(page.s ? page.s : "", page.len);
  free(page.s);

  if (!dom) {
    fprintf(stderr, "ctui-web: out of memory\n");
    return 1;
  }

  if (why) {
    int rc = query_why(dom, sel, url);
    cmarkup_dom_free(dom);
    return rc;
  }

  CTUI_BUF out = {0};
  char err[256];
  int total = ctui_wm_inspect_query(dom, sel, how, attr, &out, err, sizeof err);

  cmarkup_dom_free(dom);
  if (total < 0) {
    fprintf(stderr, "ctui-web: %s: %s\n", sel, err);
    free(out.s);
    return 2;
  }

  if (count) {
    printf("%d\n", total);
  }

  else if (out.len) {
    fwrite(out.s, 1, out.len, stdout);
  }

  free(out.s);
  return total > 0 ? 0 : 1;
}

/* dump's linked sheets: fetched as the page asks, kept until it's laid
 * out */
typedef struct {
  char *body;
  size_t len;
  char *url; /* where it came from, after redirects */
} GOT;

typedef struct {
  CTUI_WM_FETCH *fx;
  const char *url; /* the page's, after redirects */
  const CMARKUP_PAGE *info;
  GOT *got;
  int n;
} SHEETS;

static const char *dump_sheet(void *ctx, const char *from, const char *href,
                              size_t *len, const char **where) {
  SHEETS *sheets = ctx;
  char base[4096];
  char url[4096];

  /* an @import is relative to its sheet */
  if (from) {
    snprintf(base, sizeof base, "%s", from);
  }

  else if (!sheets->info->base[0] ||
           ctui_wm_url_join(sheets->url, sheets->info->base, base,
                            sizeof base) != 0) {
    snprintf(base, sizeof base, "%s", sheets->url);
  }

  if (ctui_wm_url_join(base, href, url, sizeof url) != 0 ||
      (strncmp(url, "https://", 8) && strncmp(url, "http://", 7))) {
    return NULL;
  }

  /* one asked for again (two pages' links, an @import cycle) */
  for (int i = 0; i < sheets->n; i++) {
    if (!strcmp(sheets->got[i].url, url)) {
      *len = sheets->got[i].len;
      *where = sheets->got[i].url;
      return sheets->got[i].body;
    }
  }

  GOT *reply = realloc(sheets->got, sizeof *reply * (size_t)(sheets->n + 1));
  if (!reply) {
    return NULL;
  }

  sheets->got = reply;
  CTUI_WM_FETCHED fetched;

  /* one at a time, as a page view would (all at once): no gap */
  if (!sheets->fx && (sheets->fx = ctui_wm_web_fetcher())) {
    ctui_wm_fetch_pace(sheets->fx, NULL, 0);
  }

  if (!sheets->fx) {
    return NULL;
  }

  if (ctui_wm_web_get(sheets->fx, url, "text/css,*/*;q=0.1", &fetched) != 0) {
    fprintf(stderr, "ctui-web: %s didn't answer\n", url);
    return NULL;
  }

  const char *body = NULL;
  char *at = fetched.url ? fetched.url : strdup(url);

  if (at && fetched.status == 200 && fetched.body &&
      strncmp(fetched.type, "text/html", 9)) {
    sheets->got[sheets->n++] =
        (GOT){.body = fetched.body, .len = fetched.len, .url = at};
    body = fetched.body;
    *len = fetched.len;
    *where = at;
    fetched.body = NULL;
    fetched.url = NULL;
  }

  else {
    fprintf(stderr, "ctui-web: %s: no sheet (HTTP %d)\n", url, fetched.status);
    if (at != fetched.url) {
      free(at);
    }
  }

  ctui_wm_fetched_free(&fetched);
  return body;
}

/* query --why: each match's rules and what was computed (the dev
 * console's Styles), a URL's linked sheets fetched as dump does */
static int query_why(const CMARKUP_DOM *dom, const char *sel, const char *url) {
  char err[256];
  CMARKUP_CSS_SEL *x = cmarkup_css_sel_parse(sel, err, sizeof err);

  if (!x) {
    fprintf(stderr, "ctui-web: %s: %s\n", sel, err);
    return 2;
  }

  int *matched = NULL;
  int count = cmarkup_css_select(x, dom, 0, &matched);
  cmarkup_css_sel_free(x);
  CMARKUP_PAGE info = {0};
  SHEETS sheets_ctx = {.url = url, .info = &info};
  CMARKUP_CSS_LINKED linked = {.get = dump_sheet, .ctx = &sheets_ctx};
  CMARKUP_CSS_MEDIA media = cmarkup_media();
  CMARKUP_CSS_SHEET **sheets = NULL;
  int ns = count > 0 ? cmarkup_css_page_sheets(dom, &media,
                                               url[0] ? &linked : NULL, &sheets)
                     : 0;

  for (int i = 0; i < count && ns >= 0; i++) {
    CTUI_BUF out = {0};
    ctui_wm_inspect_label(dom, matched[i], 200, &out);
    ctui_buf_add(&out, "\n", 1);
    cmarkup_css_explain(dom, sheets, ns, &media, matched[i], &out);
    printf("%s%.*s", i ? "\n" : "", (int)out.len, out.s ? out.s : "");
    free(out.s);
  }

  cmarkup_css_sheets_free(sheets, ns > 0 ? ns : 0);
  for (int i = 0; i < sheets_ctx.n; i++) {
    free(sheets_ctx.got[i].body);
    free(sheets_ctx.got[i].url);
  }

  free(sheets_ctx.got);
  ctui_wm_fetch_free(sheets_ctx.fx);
  free(matched);

  return count > 0 ? 0 : 1;
}

static int dump(int argc, char **argv) {
  const char *where = "-";
  int all = 0;
  int width = 80;
  int css = 1;
  int color = 0;
  int frames = 0;
  int source = 0;
  int run = 0;

  for (int i = 0; i < argc; i++) {
    if (!strcmp(argv[i], "--all")) {
      all = 1;
    }

    else if (!strcmp(argv[i], "--scripts")) {
      run = 1;
    }

    else if (!strcmp(argv[i], "--frames")) {
      frames = 1;
    }

    else if (!strcmp(argv[i], "--source")) {
      source = 1;
    }

    else if (!strcmp(argv[i], "--no-css")) {
      css = 0;
    }

    else if (!strcmp(argv[i], "--color")) {
      color = 1;
    }

    else if (!strncmp(argv[i], "--width=", 8) && atoi(argv[i] + 8) > 0) {
      width = atoi(argv[i] + 8);
    }

    else if (!strncmp(argv[i], "--cell=", 7)) {
      /* pictures as on a screen whose cells are W x H px */
      int cell_w = 0;
      int cell_h = 0;

      if (sscanf(argv[i] + 7, "%dx%d", &cell_w, &cell_h) != 2 || cell_w <= 0 ||
          cell_h <= 0) {
        ctui_wm_web_usage(stderr);
        return 2;
      }

      cmarkup_set_cell(cell_w, cell_h);
    }

    else if (argv[i][0] == '-' && argv[i][1]) {
      ctui_wm_web_usage(stderr);
      return 2;
    }

    else {
      where = argv[i];
    }
  }

  if (run) {
    /* a page and its scripts: the whole page, its own way (not as a file) */
    return ctui_wm_web_dump_scripts(&NET, where, width, 2000);
  }

  CTUI_BUF page = {0};
  char url[4096];

  if (page_text(where, &page, url, sizeof url) != 0) {
    return 1;
  }

  cmarkup_set_viewport(width, 25, 0);
  /* a URL's linked sheets come too (a file's would be relative to what?) */
  CMARKUP_PAGE info;
  SHEETS sheets = {.url = url, .info = &info};
  CMARKUP_CSS_LINKED linked = {.get = dump_sheet, .ctx = &sheets};
  /* a source: a stylesheet's by its name, else HTML's */
  size_t text_len = strlen(where);
  int sheet = text_len > 4 && !strcasecmp(where + text_len - 4, ".css");
  CMARKUP_MARKUP *markup =
      source ? cmarkup_source(page.s ? page.s : "", page.len,
                              sheet ? CMARKUP_SOURCE_CSS : CMARKUP_SOURCE_HTML)
             : cmarkup_page(page.s ? page.s : "", page.len, !all, &info,
                            css && url[0] ? &linked : NULL);

  free(page.s);
  for (int i = 0; i < sheets.n; i++) {
    free(sheets.got[i].body);
    free(sheets.got[i].url);
  }

  free(sheets.got);
  ctui_wm_fetch_free(sheets.fx);
  CMARKUP_LINES lines = {0};
  int flags = frames ? CMARKUP_LAYOUT_CHIPS | CMARKUP_LAYOUT_FRAMES : 0;

  if (!markup || cmarkup_layout_as(markup, width, flags, &lines) != 0) {
    cmarkup_free(markup);
    fprintf(stderr, "ctui-web: out of memory\n");
    return 1;
  }

  for (int i = 0; i < lines.nlines; i++) {
    const CMARKUP_LINE *x = &lines.lines[i];
    for (uint32_t r = x->run; r < x->run + x->nrun; r++) {
      const CMARKUP_RUN *span = &lines.runs[r];
      /* as the view draws them: on text and code */
      static const char *const sgr[] = {"",   "2",  "31", "33",
                                        "32", "36", "34", "35"};
      int on = color && span->hue && span->hue < sizeof sgr / sizeof *sgr &&
               (span->role == CMARKUP_TEXT || span->role == CMARKUP_CODE);

      if (on) {
        printf("\x1b[%sm", sgr[span->hue]);
      }

      fwrite(lines.text + span->off, 1, span->len, stdout);
      if (on) {
        fputs("\x1b[m", stdout);
      }
    }

    fputc('\n', stdout);
  }

  /* what the look draws under the text: lines, columns, style (CSS's
   * border styles, then field / info / warning / error), sides, px,
   * flush, depth, background, ink, a legend's gap */
  for (int i = 0; i < lines.nframes; i++) {
    const CMARKUP_FRAME *frame = &lines.frames[i];
    printf("frame %d-%d col %d+%d style %d sides %x px %d flush %d depth %d "
           "fill %d ink %d gap %d+%d",
           frame->first, frame->last, frame->col, frame->cols, frame->style,
           frame->sides, frame->px, frame->flush, frame->depth, frame->fill,
           frame->ink, frame->gap, frame->gap_cols);

    if (frame->style == CMARKUP_FRAME_IMAGE) {
      printf(" img %d", frame->img);
    }

    printf("\n");
  }

  /* the page's CSS-only menus: the link each drops from, its items */
  const CMARKUP_MENU *menu;
  int name_at = frames ? cmarkup_menus(markup, &menu) : 0;

  for (int i = 0; i < name_at; i++) {
    printf("menu from link %d (%s):", menu[i].link,
           menu[i].link < lines.nlinks ? lines.links[menu[i].link] : "?");
    for (int k = 0; k < menu[i].nitems; k++) {
      printf(menu[i].items[k].label ? " [%s -> %s]" : " ---",
             menu[i].items[k].label, menu[i].items[k].href);
    }

    printf("\n");
  }

  cmarkup_lines_free(&lines);
  cmarkup_free(markup);
  return 0;
}

int main(int argc, char **argv) {
  /* ctui's log pointed at the state dir, as the other apps' words */
  CTUI_WM_APPSHELL shell;
  if (ctui_wm_appshell_init(&shell, "web", &argc, argv) != 0) {
    return 2;
  }

  if (argc >= 2 && !strcmp(argv[1], "search")) {
    return ctui_wm_web_cli_search(argc - 2, argv + 2);
  }

  if (argc >= 2 && !strcmp(argv[1], "sites")) {
    return ctui_wm_web_cli_sites(argc - 2, argv + 2);
  }

  if (argc >= 3 && argc <= 4 && !strcmp(argv[1], "import") &&
      (!strcmp(argv[2], "zen") || !strcmp(argv[2], "firefox"))) {
    return ctui_wm_web_cli_import_places(argv[2], argc > 3 ? argv[3] : NULL);
  }

  if (argc >= 2 && !strcmp(argv[1], "scripts")) {
    return ctui_wm_web_cli_scripts(argc - 2, argv + 2);
  }

  if (argc >= 2 && !strcmp(argv[1], "filters")) {
    return ctui_wm_web_cli_filters(argc - 2, argv + 2);
  }

  if (argc >= 2 && argc <= 3 && !strcmp(argv[1], "passwords")) {
    return ctui_wm_web_cli_passwords(argc > 2 ? argv[2] : NULL);
  }

  if (argc >= 2 && !strcmp(argv[1], "home")) {
    /* the shipped home page's source, to make one's own from */
    if (argc > 3 || (argc == 3 && strcmp(argv[2], "--90s"))) {
      ctui_wm_web_usage(stderr);
      return 2;
    }

    fputs(argc == 3 ? ctui_wm_web_home_90s : ctui_wm_web_home_default, stdout);
    return 0;
  }

  if (argc >= 2 && !strcmp(argv[1], "dump")) {
    return dump(argc - 2, argv + 2);
  }

  if (argc >= 2 && !strcmp(argv[1], "query")) {
    return query(argc - 2, argv + 2);
  }

  if (argc >= 2 && (!strcmp(argv[1], "help") || !strcmp(argv[1], "--help") ||
                    !strcmp(argv[1], "-h"))) {
    ctui_wm_web_usage(stdout);
    return 0;
  }

  /* the page view: `ctui-web`, `ctui-web URL`, `ctui-web open WORDS...` */
  int from = argc >= 2 && !strcmp(argv[1], "open") ? 2 : 1;
  if (from == 1 && argc == 2 && argv[1][0] == '-') {
    ctui_wm_web_usage(stderr);
    return 2;
  }

  if (from == 1 && argc > 2) {
    ctui_wm_web_usage(stderr);
    return 2;
  }

  CTUI_BUF start = {0};
  if (from == 1 && argc == 2 && !ctui_wm_url_has_scheme(argv[1]) &&
      argv[1][0] != '/' && argv[1][0] != '.' && argv[1][0] != '~' &&
      access(argv[1], F_OK) == 0) {
    /* `ctui-web page.html`: the file here, not a host named so */
    ctui_buf_printf(&start, "./");
  }

  for (int i = from; i < argc; i++) {
    ctui_buf_printf(&start, "%s%s", i > from ? " " : "", argv[i]);
  }

  int rc = ctui_wm_web_browser(&shell, &NET, start.s);
  free(start.s);
  return rc;
}
