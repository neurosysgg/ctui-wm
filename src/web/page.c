/* strdup, strncasecmp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "web/page.h"
#include "web/page_internal.h"

#include "base/charset.h"
#include "web/cookies.h"
#include "web/filter.h"
#include "web/url.h"
#include "json/buf.h"

#include "ctui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

long long ctui_wm_page_now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int is_web(const char *url) {
  return !strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7);
}

static int is_file(const char *url) { return !strncasecmp(url, "file:///", 8); }

int ctui_wm_page_may_fetch(const CTUI_WM_PAGE *page, const char *url) {
  if (is_web(url)) {
    return 1;
  }

  /* a local file only for a page of one's own: a file, the home page */
  const char *page_url = page->cur.url ? page->cur.url : page->want;
  return is_file(url) && page_url &&
         (is_file(page_url) || !strncasecmp(page_url, "about:", 6));
}

int ctui_wm_page_may_load(CTUI_WM_PAGE *page, const char *url, int type) {
  char rule[256];
  return ctui_wm_page_may_load_why(page, url, type, rule, sizeof rule);
}

int ctui_wm_page_may_load_why(CTUI_WM_PAGE *page, const char *url, int type,
                              char *rule, size_t cap) {
  rule[0] = '\0';
  if (!ctui_wm_page_may_fetch(page, url)) {
    return 0;
  }

  char kind = type == CTUI_WM_FILTER_IMAGE         ? 'p'
              : type == CTUI_WM_FILTER_STYLESHEET  ? 's'
              : type == CTUI_WM_FILTER_SCRIPT      ? 'j'
              : type == CTUI_WM_FILTER_SUBDOCUMENT ? 'f'
                                                   : 'o';
  if (ctui_wm_page_filtered_why(page, kind, url, type, rule, cap)) {
    if (!rule[0] && cap > 1) {
      snprintf(rule, cap, "?");
    }

    return 0;
  }

  rule[0] = '\0';
  if (page->may && !page->may(page->may_ctx, url)) {
    page->blocked += page->counting;
    return 0;
  }

  return 1;
}

/* the site a page's sheets and pictures are fetched for (cookies.h): the
 * page's party when the app gave it one (a frame's: its top page's),
 * else the shown page's own site; NULL (no cookies) when there's none */
const char *ctui_wm_page_sub_party(const CTUI_WM_PAGE *page, char *buf) {
  if (page->party[0]) {
    return page->party;
  }

  const char *page_url = page->cur.url ? page->cur.url : page->want;
  return page_url && ctui_wm_cookies_url_site(page_url, buf, 256) == 0 ? buf
                                                                       : NULL;
}

/* url's length without its fragment */
size_t ctui_wm_page_no_frag(const char *url) { return strcspn(url, "#"); }

static const char *frag_of(const char *url) {
  const char *h = strchr(url, '#');
  return h ? h + 1 : NULL;
}

/* the same document (fragments aside) */
static int same_doc(const char *a, const char *b) {
  if (!a || !b) {
    return 0;
  }

  size_t len = ctui_wm_page_no_frag(a);
  return len == ctui_wm_page_no_frag(b) && !strncmp(a, b, len);
}

static void stop_free(CTUI_WM_PAGE_STOP *stop) {
  free(stop->url);
  free(stop->body);
  memset(stop, 0, sizeof *stop);
}

static void stack_clear(CTUI_WM_PAGE_STOP *st, int *count) {
  for (int i = 0; i < *count; i++) {
    stop_free(&st[i]);
  }

  *count = 0;
}

/* the view's question: a link as written followed before */
static int link_visited(void *ctx, const char *ref) {
  const CTUI_WM_PAGE *page = ctx;
  char url[4096];
  return page->visited &&
         ctui_wm_page_resolve(page, ref, url, sizeof url) == 0 &&
         ctui_wm_visited_has(page->visited, url);
}

/* url (and the document it's in, when it has a fragment) visited */
static void visit(CTUI_WM_PAGE *page, const char *url) {
  if (!page->visited || !url) {
    return;
  }

  long long now = (long long)time(NULL);
  int fresh = ctui_wm_visited_add(page->visited, url, now) > 0;
  size_t len = ctui_wm_page_no_frag(url);

  if (url[len]) {
    char doc[4096];
    snprintf(doc, sizeof doc, "%.*s", (int)len, url);
    fresh |= ctui_wm_visited_add(page->visited, doc, now) > 0;
  }

  if (fresh) {
    ctui_wm_markup_view_revisit(&page->view);
  }
}

void ctui_wm_page_init(CTUI_WM_PAGE *page, CTUI_WM_FETCH *fetch) {
  memset(page, 0, sizeof *page);
  page->fx = fetch;
  page->reader = 1;
  page->field = -1;
  page->focus.node = -1;
  page->in.x = page->in.y = -1;
  page->view.sel = -1;
  page->view.visited = link_visited;
  page->view.visited_ctx = page;
}

void ctui_wm_page_free(CTUI_WM_PAGE *page) {
  ctui_wm_page_stop(page);
  free(page->hide_css.s);
  page->hide_css = (CTUI_BUF){0};
  free(page->pass);
  page->pass = NULL;
  free(page->top);
  page->top = NULL;
  ctui_wm_page_requests_free(page);
  ctui_wm_page_computed_free(page);
  ctui_wm_page_post_drop(page);

  for (int i = 0; i < page->nsheets; i++) {
    if (page->sheets[i].job) {
      ctui_wm_fetch_cancel(page->fx, page->sheets[i].job);
    }

    free(page->sheets[i].url);
    free(page->sheets[i].body);
  }

  free(page->sheets);
  page->sheets = NULL;
  page->nsheets = page->capsheets = 0;

  for (int i = 0; i < page->njs; i++) {
    if (page->js[i].job) {
      ctui_wm_fetch_cancel(page->fx, page->js[i].job);
    }

    free(page->js[i].url);
    free(page->js[i].body);
  }

  free(page->js);
  page->js = NULL;
  page->njs = page->capjs = 0;

  for (int i = 0; i < page->npics; i++) {
    if (page->pics[i].job) {
      ctui_wm_fetch_cancel(page->fx, page->pics[i].job);
    }

    free(page->pics[i].url);
    free(page->pics[i].rgba);
    ctui_wm_page_pic_frames_free(&page->pics[i]);
  }

  free(page->pics);
  page->pics = NULL;
  page->npics = page->cappics = 0;
  ctui_wm_page_logs_clear(page);
  free(page->reqs);
  free(page->msgs);
  page->reqs = NULL;
  page->msgs = NULL;
  page->capreqs = page->capmsgs = 0;
  ctui_wm_markup_view_free(&page->view);
  cmarkup_state_clear(&page->form);
  stop_free(&page->cur);
  stack_clear(page->back, &page->nback);
  stack_clear(page->fwd, &page->nfwd);
  free(page->back);
  free(page->fwd);
  page->back = page->fwd = NULL;
  page->capback = page->capfwd = 0;
}

void ctui_wm_page_clear(CTUI_WM_PAGE *page) {
  ctui_wm_page_stop(page);
  ctui_wm_page_post_drop(page);

  /* the app's own pictures are its document's (a mail's cid: parts): the
   * next one's may have the same names */
  for (int i = page->npics - 1; i >= 0; i--) {
    CTUI_WM_PAGE_PIC *pic = &page->pics[i];
    if (!is_web(pic->url) && strncasecmp(pic->url, "data:", 5)) {
      if (pic->job) {
        ctui_wm_fetch_cancel(page->fx, pic->job); /* its decoding */
      }

      free(pic->url);
      free(pic->rgba);
      ctui_wm_page_pic_frames_free(pic);
      page->pics[i] = page->pics[--page->npics];
    }
  }

  ctui_wm_page_logs_clear(page);
  ctui_wm_markup_view_set(&page->view, NULL);
  cmarkup_state_clear(&page->form);
  page->form_body = NULL;
  page->field = -1;
  stop_free(&page->cur);
  stack_clear(page->back, &page->nback);
  stack_clear(page->fwd, &page->nfwd);
  page->title[0] = page->base[0] = page->target[0] = page->err[0] = '\0';
  page->outside[0] = '\0';
  page->source = page->refreshes = page->blocked = 0;
  free(page->pass);
  page->pass = NULL;
  page->shows_blocked = 0;
}

/* the bodies kept past the newest few (either way) or the byte budget
 * dropped: those are fetched again */
static void trim(CTUI_WM_PAGE *page) {
  size_t bytes = page->cur.len;
  int kept = 0;
  int far = page->nback > page->nfwd ? page->nback : page->nfwd;

  for (int k = 0; k < 2 * far; k++) {
    /* nearest first, alternating behind and ahead */
    int behind = k % 2 == 0;
    int i = k / 2;
    CTUI_WM_PAGE_STOP *stop =
        behind ? (i < page->nback ? &page->back[page->nback - 1 - i] : NULL)
               : (i < page->nfwd ? &page->fwd[page->nfwd - 1 - i] : NULL);

    if (!stop || !stop->body) {
      continue;
    }

    if (kept >= KEEP_BODIES || bytes + stop->len > KEEP_BYTES) {
      free(stop->body);
      stop->body = NULL;
      stop->len = 0;
    }

    else {
      kept++;
      bytes += stop->len;
    }
  }
}

static int push(CTUI_WM_PAGE_STOP **st, int *count, int *cap,
                CTUI_WM_PAGE_STOP *stop) {
  if (*count == *cap) {
    int new_cap = *cap ? *cap * 2 : 16;
    CTUI_WM_PAGE_STOP *page_stop =
        realloc(*st, (size_t)new_cap * sizeof *page_stop);

    if (!page_stop) {
      return -1;
    }

    *st = page_stop;
    *cap = new_cap;
  }

  (*st)[(*count)++] = *stop;
  memset(stop, 0, sizeof *stop);
  return 0;
}

/* the shown page, its place noted, moved into `stop` (cur left empty) */
static void leave(CTUI_WM_PAGE *page, CTUI_WM_PAGE_STOP *stop) {
  *stop = page->cur;
  stop->top = page->view.top;
  stop->sel = page->view.sel;
  snprintf(stop->title, sizeof stop->title, "%s", page->title);
  memset(&page->cur, 0, sizeof page->cur);

  if (page->shows_blocked) {
    /* the blocked page's bytes aren't kept: gone back to, the filters
     * are asked again */
    free(stop->body);
    stop->body = NULL;
    stop->len = 0;
    page->shows_blocked = 0;
  }
}

/* --- showing --- */

int ctui_wm_page_type_is(const char *type, const char *what) {
  size_t len = strlen(what);
  return !strncasecmp(type, what, len) &&
         (type[len] == '\0' || type[len] == ';' || type[len] == ' ');
}

/* the body into UTF-8 (the type's charset, else what it says itself) */
static void utf8(const CTUI_WM_PAGE_STOP *stop, CTUI_BUF *buf) {
  char charset[64] = "";
  if (!ctui_wm_charset_of_type(stop->type, charset, sizeof charset)) {
    ctui_wm_charset_sniff(stop->body, stop->len < 4096 ? stop->len : 4096,
                          charset, sizeof charset);
  }

  if (ctui_wm_charset_utf8(charset, stop->body, stop->len, buf) != 0 ||
      !buf->s) {
    free(buf->s);
    *buf = (CTUI_BUF){0};
    ctui_buf_add(buf, stop->body, stop->len);
  }
}

/* what the path ends in, lower case ("md"), "" if nothing */
static void ext_of(const char *url, char *out, size_t cap) {
  size_t len = strcspn(url, "?#");
  size_t dot = len;

  while (dot > 0 && url[dot - 1] != '.' && url[dot - 1] != '/') {
    dot--;
  }

  out[0] = '\0';
  if (dot == 0 || url[dot - 1] != '.' || len - dot >= cap) {
    return;
  }

  for (size_t i = 0; i < len - dot; i++) {
    char ch = url[dot + i];
    out[i] = (char)(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch);
  }

  out[len - dot] = '\0';
}

/* a document about to be made for the view (its sheets asked for as
 * it's made are this showing's), to be put where top, sel say */
static void show_begin(CTUI_WM_PAGE *page, int top, int sel) {
  page->shows++;
  page->sheets_came = 0;
  page->blocked = 0;
  page->counting = 1;
  page->shown_top = top;
  page->shown_sel = sel;
}

/* doc into the view, where the view starts (top < 0: the fragment, else
 * the top), what it asked for kept (its sheets, its pictures) */
static void show(CTUI_WM_PAGE *page, CMARKUP_MARKUP *doc, int top, int sel) {
  const CMARKUP_IMAGE *image;
  int count = doc && !page->iframes ? cmarkup_images(doc, &image) : 0;

  for (int i = 0; i < count; i++) {
    /* iframes the app doesn't draw: their link lines */
    cmarkup_iframe_text(doc, i);
  }

  ctui_wm_markup_view_set(&page->view, doc);
  const char *frag = frag_of(page->cur.url);

  if (top >= 0) {
    ctui_wm_markup_view_place(&page->view, top, sel);
  }

  else if (frag && frag[0]) {
    ctui_wm_markup_view_anchor(&page->view, frag);
  }

  page->placed_top = page->view.top;
  page->placed_sel = page->view.sel;
  ctui_wm_page_sheets_trim(page);
  ctui_wm_page_pics_ask(page);
  ctui_wm_page_pics_trim(page);
  page->counting = 0;
}

/* the shown HTML document made again from its tree, the form's edits since
 * made to it (no parse: what the inspector changed stays): 1, or 0 if it
 * has no tree (or no memory) */
static int restyle_tree(CTUI_WM_PAGE *page, int top, int sel) {
  if (!page->view.doc || !cmarkup_dom(page->view.doc) || page->source) {
    return 0;
  }

  show_begin(page, top, sel);
  CMARKUP_PAGE info = {0};
  snprintf(info.base, sizeof info.base, "%s", page->base);
  LINKED linked = {.p = page, .info = &info};
  cmarkup_state_target(&page->form, frag_of(page->cur.url));
  CMARKUP_MARKUP *doc =
      cmarkup_restyle(page->view.doc,
                      &(CMARKUP_CSS_LINKED){.get = ctui_wm_page_linked_get,
                                            .ctx = &linked,
                                            .hide = ctui_wm_page_hide_css,
                                            .user = ctui_wm_page_user_css},
                      &page->form);

  if (!doc) {
    page->counting = 0;
    return 0;
  }

  show(page, doc, top, sel);
  return 1;
}

static int parse_cur(CTUI_WM_PAGE *page, int top, int sel);

int ctui_wm_page_parse_cur(CTUI_WM_PAGE *page, int top, int sel) {
  long long started = ctui_wm_page_now_ms();
  int rc = parse_cur(page, top, sel);

  page->styled_ms = ctui_wm_page_now_ms() - started;
  return rc;
}

/* cur parsed by its type into the view; the place kept is where the view
 * starts (top < 0: its fragment, else the top). 1 if a meta refresh wants
 * another URL (in page->outside) */
static int parse_cur(CTUI_WM_PAGE *page, int top, int sel) {
  CTUI_WM_PAGE_STOP *stop = &page->cur;
  const char *type = stop->type;

  show_begin(page, top, sel);
  page->focus.node = -1; /* a new tree */
  page->trees++;
  char ext[8];
  ext_of(stop->url, ext, sizeof ext);
  CTUI_BUF buf = {0};
  utf8(stop, &buf);
  CMARKUP_PAGE info = {0};
  CMARKUP_MARKUP *doc;
  int is_markdown = ctui_wm_page_type_is(type, "text/markdown") ||
                    ctui_wm_page_type_is(type, "text/x-markdown") ||
                    (ctui_wm_page_type_is(type, "text/plain") &&
                     (!strcmp(ext, "md") || !strcmp(ext, "markdown")));
  int css = ctui_wm_page_type_is(type, "text/css") ||
            (ctui_wm_page_type_is(type, "text/plain") && !strcmp(ext, "css"));
  int html = !is_markdown && !css &&
             !ctui_wm_page_type_is(type, "text/plain") &&
             !ctui_wm_page_type_is(type, "text/x-diff") &&
             !ctui_wm_page_type_is(type, "text/csv");

  if (page->source || css) {
    /* a stylesheet shown is its source */
    doc = cmarkup_source(buf.s, buf.len,
                         css    ? CMARKUP_SOURCE_CSS
                         : html ? CMARKUP_SOURCE_HTML
                                : CMARKUP_SOURCE_PLAIN);
  }

  else if (is_markdown) {
    doc = cmarkup_md(buf.s, buf.len);
  }

  else if (!html) {
    doc = cmarkup_text(buf.s, buf.len);
  }

  else {
    LINKED linked = {.p = page, .info = &info};
    /* the app's own pages (about:) are shown whole: their forms are the
     * point */
    if (page->form_body != stop->body) {
      /* another document: its scripts aren't let run until said again */
      page->scripted = 0;
    }

    /* a scripted page is shown whole: its forms are its point too */
    int reader =
        page->reader && strncasecmp(stop->url, "about:", 6) && !page->scripted;
    if (page->form_body != stop->body || page->form_reader != reader) {
      /* another document: its controls as it has them */
      cmarkup_state_clear(&page->form);
      page->form_body = stop->body;
      page->form_reader = reader;
      page->field = -1;
    }

    cmarkup_state_target(&page->form, frag_of(stop->url));
    page->form.scripted = page->scripted;
    doc = cmarkup_page_as(buf.s, buf.len, reader, &info,
                          &(CMARKUP_CSS_LINKED){.get = ctui_wm_page_linked_get,
                                                .ctx = &linked,
                                                .hide = ctui_wm_page_hide_css,
                                                .user = ctui_wm_page_user_css},
                          &page->form);
  }

  free(buf.s);
  snprintf(page->title, sizeof page->title, "%s",
           info.title[0] ? info.title : stop->url);
  snprintf(page->target, sizeof page->target, "%s", info.target);
  page->app = info.app;

  if (!info.base[0] || ctui_wm_url_join(stop->url, info.base, page->base,
                                        sizeof page->base) != 0) {
    snprintf(page->base, sizeof page->base, "%s", stop->url);
  }

  show(page, doc, top, sel);
  if (info.refresh[0] && page->refreshes < 3 &&
      ctui_wm_url_join(page->base, info.refresh, page->outside,
                       sizeof page->outside) == 0 &&
      !same_doc(page->outside, stop->url)) {
    return 1;
  }

  return 0;
}

/* --- fetching --- */

static int fetch_doc(CTUI_WM_PAGE *page, const char *url, int push_cur,
                     int cache, const char *body, size_t len, const char *type);

static int show_html(CTUI_WM_PAGE *page, const char *url, CTUI_BUF html,
                     int push_cur);

/* url one of the app's own (page->local): shown now, as fetch_doc() would
 * once it came -- 0, or -1 (not the app's, no memory) */
static int local_doc(CTUI_WM_PAGE *page, const char *url, int push_cur,
                     int depth) {
  CTUI_BUF html = {0};
  char to[4096];
  int rc = page->local(page->local_ctx, url, &html, to, sizeof to);

  if (rc == 1) {
    free(html.s);
    /* another address instead (a search sent from the home page) */
    return depth < 4 ? (is_web(to) || is_file(to)
                            ? fetch_doc(page, to, push_cur, 1, NULL, 0, NULL)
                            : local_doc(page, to, push_cur, depth + 1))
                     : -1;
  }

  return rc == 0 ? show_html(page, url, html, push_cur) : (free(html.s), -1);
}

/* html (taken) shown now as url's document, as fetch_doc() would once it
 * came: 0, or -1 (no memory) */
static int show_html(CTUI_WM_PAGE *page, const char *url, CTUI_BUF html,
                     int push_cur) {
  char *copy = strdup(url);
  if (!copy) {
    free(html.s);
    return -1;
  }

  ctui_wm_page_stop(page);
  ctui_wm_page_logs_clear(page);
  page->shows_blocked = 0;
  int top = page->cur.top;
  int sel = page->cur.sel;

  if (push_cur && page->cur.url) {
    CTUI_WM_PAGE_STOP here;
    leave(page, &here);

    if (push(&page->back, &page->nback, &page->capback, &here) != 0) {
      stop_free(&here);
    }

    stack_clear(page->fwd, &page->nfwd);
    top = sel = -1;
  }

  else if (page->cur.body) {
    /* again (reload): where it is */
    top = page->view.top;
    sel = page->view.sel;
  }

  stop_free(&page->cur);
  page->cur.url = copy;
  page->cur.body = html.s ? html.s : strdup("");
  page->cur.len = html.len;
  snprintf(page->cur.type, sizeof page->cur.type, "text/html; charset=utf-8");
  page->source = 0;
  page->err[0] = '\0';
  trim(page);
  ctui_wm_page_parse_cur(page, top, sel);

  return 0;
}

/* `text` HTML-escaped onto b */
static void escaped(CTUI_BUF *buf, const char *text) {
  for (; *text; text++) {
    const char *end = *text == '&'   ? "&amp;"
                      : *text == '<' ? "&lt;"
                      : *text == '>' ? "&gt;"
                      : *text == '"' ? "&quot;"
                                     : NULL;
    if (end) {
      ctui_buf_add(buf, end, strlen(end));
    }

    else {
      ctui_buf_add(buf, text, 1);
    }
  }
}

#define GO_ANYWAY "about:blocked?go="
#define TRUST_SITE "about:blocked?trust="

/* the page itself kept from loading by rule (why): a page saying so
 * shown at url, with a link to go there this once (from: the address that
 * redirected to it, NULL: none) */
static int show_blocked(CTUI_WM_PAGE *page, const char *url, const char *from,
                        const char *why, int push_cur) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "%s",
                  "<!doctype html><title>Blocked</title>"
                  "<h1>This page was blocked</h1>"
                  "<p>ctui-web's filters keep <b>");
  escaped(&buf, url);
  ctui_buf_printf(&buf, "%s", "</b> from loading, by the rule</p><pre>");
  escaped(&buf, why);
  ctui_buf_printf(&buf, "%s", "</pre>");

  if (from) {
    ctui_buf_printf(&buf, "%s", "<p>(<b>");
    escaped(&buf, from);
    ctui_buf_printf(&buf, "%s", "</b> redirected to it)</p>");
  }

  ctui_buf_printf(&buf, "%s", "<p><a href=\"" GO_ANYWAY);
  for (const unsigned char *bytes = (const unsigned char *)url; *bytes;
       bytes++) {
    if (isalnum(*bytes) || strchr("-._~", *bytes)) {
      ctui_buf_add(&buf, (const char *)bytes, 1);
    }

    else {
      ctui_buf_printf(&buf, "%%%02X", *bytes);
    }
  }

  ctui_buf_printf(&buf, "%s", "\">Go there anyway</a> (this once)</p>");
  if (page->trust) {
    ctui_buf_printf(&buf, "%s", "<p><a href=\"" TRUST_SITE);
    for (const unsigned char *src_px = (const unsigned char *)url; *src_px;
         src_px++) {
      if (isalnum(*src_px) || strchr("-._~", *src_px)) {
        ctui_buf_add(&buf, (const char *)src_px, 1);
      }

      else {
        ctui_buf_printf(&buf, "%%%02X", *src_px);
      }
    }

    ctui_buf_printf(&buf, "%s",
                    "\">Trust this site</a> (the filter lists do nothing on "
                    "it; F on any of its pages turns them on again)</p>");
  }

  ctui_buf_printf(&buf, "%s",
                  "<p>Backspace goes back. <code>ctui-web filters test "
                  "URL</code> says which rule blocks an address.</p>");
  if (show_html(page, url, buf, push_cur) != 0) {
    return -1;
  }

  page->shows_blocked = 1;
  ctui_wm_page_filtered(page, 'd', url, CTUI_WM_FILTER_DOCUMENT);
  return 0;
}

int ctui_wm_page_frame_blocked(CTUI_WM_PAGE *page, const char *url,
                               const char *rule) {
  /* a quiet line in its box: its top page counted it */
  ctui_wm_page_stop(page);
  char host[256];

  if (ctui_wm_fetch_host(url, host, sizeof host) != 0) {
    snprintf(host, sizeof host, "%s", url);
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "%s",
                  "<!doctype html><title>Blocked</title>"
                  "<p style=\"color:gray\">Blocked: <b>");
  escaped(&buf, host);
  ctui_buf_printf(&buf, "%s", "</b> (filter <code>");
  escaped(&buf, rule);
  ctui_buf_printf(&buf, "%s", "</code>) &middot; <a href=\"" GO_ANYWAY);

  for (const unsigned char *bytes = (const unsigned char *)url; *bytes;
       bytes++) {
    if (isalnum(*bytes) || strchr("-._~", *bytes)) {
      ctui_buf_add(&buf, (const char *)bytes, 1);
    }

    else {
      ctui_buf_printf(&buf, "%%%02X", *bytes);
    }
  }

  ctui_buf_printf(&buf, "%s", "\">Load it this once</a></p>");
  if (show_html(page, url, buf, 0) != 0) {
    return -1;
  }

  page->shows_blocked = 1;
  return 0;
}

/* GO_ANYWAY's / TRUST_SITE's address (from the blocked page) into out:
 * 0, or -1 */
static int go_anyway(const char *url, char *out, size_t cap) {
  size_t off = 0;
  for (const char *text = strchr(url, '=') + 1; *text; text++) {
    if (off + 1 >= cap) {
      return -1;
    }

    unsigned value;
    if (*text == '%' && isxdigit((unsigned char)text[1]) &&
        isxdigit((unsigned char)text[2]) &&
        sscanf(text + 1, "%2x", &value) == 1) {
      out[off++] = (char)value;
      text += 2;
    }

    else {
      out[off++] = *text;
    }
  }

  out[off] = '\0';
  return 0;
}

/* url fetched as the page (sent by POST: a form's body and type), the
 * shown one going onto the back stack when it comes (push_cur) */
static int fetch_doc(CTUI_WM_PAGE *page, const char *url, int push_cur,
                     int cache, const char *body, size_t len,
                     const char *type) {
  int trust = !strncmp(url, TRUST_SITE, sizeof TRUST_SITE - 1);
  if (trust || !strncmp(url, GO_ANYWAY, sizeof GO_ANYWAY - 1)) {
    /* the blocked page's own links only: the page it says, this once --
     * or its site trusted from now on */
    char go_url[4096];
    if (body || !page->shows_blocked || !page->cur.url ||
        go_anyway(url, go_url, sizeof go_url) != 0 ||
        strcmp(go_url, page->cur.url) ||
        (trust &&
         (!page->trust || page->trust(page->trust_ctx, go_url) != 0))) {
      return -1;
    }

    free(page->pass);
    page->pass = trust ? NULL : strdup(go_url);
    return fetch_doc(page, go_url, 0, cache, NULL, 0, NULL);
  }

  if (!is_web(url) && (!is_file(url) || body)) {
    return page->local && !body ? local_doc(page, url, push_cur, 0) : -1;
  }

  /* copied first: url may be the fetch being stopped's (reload's) */
  char *want = strdup(url);
  if (!want) {
    return -1;
  }

  ctui_wm_page_stop(page);
  /* the fragment is ours: the cache and the server see the document */
  char doc[4096];
  size_t size = ctui_wm_page_no_frag(want);

  if (size >= sizeof doc) {
    free(want);
    return -1;
  }

  memcpy(doc, want, size);
  doc[size] = '\0';
  /* the tracking parameters the lists take off ($removeparam): gone
   * before it's asked for, so neither the site nor the history sees
   * them */
  char clean[4096];
  char gone[256] = "";

  if (!body &&
      ctui_wm_filter_clean(
          ctui_wm_filter_app(page->filters), doc, page->top ? page->top : doc,
          page->party[0] ? CTUI_WM_FILTER_SUBDOCUMENT : CTUI_WM_FILTER_DOCUMENT,
          clean, sizeof clean, gone, sizeof gone) > 0) {
    const char *frag = strchr(want, '#');
    char *w = malloc(strlen(clean) + (frag ? strlen(frag) : 0) + 1);

    if (w) {
      strcpy(w, clean);
      strcat(w, frag ? frag : "");
      free(want);
      want = w;
      snprintf(doc, sizeof doc, "%s", clean);
    }

    else {
      gone[0] = '\0';
    }
  }

  /* the top page itself (a frame's was judged as its top page's) */
  char why[256];
  int passed = page->pass && !strcmp(page->pass, doc);

  free(page->pass);
  page->pass = NULL;

  if (!page->party[0] && !passed &&
      ctui_wm_filter_match(ctui_wm_filter_app(page->filters), doc, doc,
                           CTUI_WM_FILTER_DOCUMENT, why, sizeof why)) {
    int rc = show_blocked(page, want, NULL, why, push_cur);
    free(want);
    return rc;
  }

  char api[4096];
  int from_src = page->src &&
                 page->src->resolve(page->src->ctx, doc, api, sizeof api) == 1;
  CSERVE_HTTP_REQ req = {
      .url = from_src ? api : doc, .timeout_ms = TIMEOUT_MS, .max = MAX_PAGE};

  if (body) {
    req.method = "POST";
    req.body = body;
    req.body_len = len;
    req.content_type = type;
    cache = 0;
  }

  page->job = ctui_wm_page_fetch(page, &req, cache, page->party,
                                 page->party[0] ? CTUI_WM_FILTER_SUBDOCUMENT
                                                : CTUI_WM_FILTER_DOCUMENT);
  if (!page->job) {
    free(want);
    return -1;
  }

  /* a document asked for: the console starts again */
  ctui_wm_page_logs_clear(page);
  ctui_wm_page_req_start(page, 'd', req.url, page->job);

  if (gone[0]) {
    ctui_wm_page_msg(page, CTUI_WM_PAGE_INFO,
                     "the address's tracking parameters taken off: %s", gone);
  }

  page->want = want;
  page->want_push = push_cur;
  page->want_src = from_src;
  page->err[0] = '\0';

  return 0;
}

static int fetch(CTUI_WM_PAGE *page, const char *url, int push_cur, int cache) {
  return fetch_doc(page, url, push_cur, cache, NULL, 0, NULL);
}

void ctui_wm_page_post_drop(CTUI_WM_PAGE *page) {
  free(page->post_url);
  free(page->post_body);
  page->post_url = page->post_body = NULL;
  page->post_len = 0;
}

int ctui_wm_page_post_set(CTUI_WM_PAGE *page, const char *url, const char *type,
                          const char *body, size_t len) {
  ctui_wm_page_post_drop(page);
  if (!is_web(url)) {
    return -1;
  }

  page->post_url = strdup(url);
  page->post_body = malloc(len + 1);

  if (!page->post_url || !page->post_body) {
    ctui_wm_page_post_drop(page);
    return -1;
  }

  memcpy(page->post_body, body, len);
  page->post_body[len] = '\0';
  page->post_len = len;
  snprintf(page->post_type, sizeof page->post_type, "%s", type ? type : "");

  return 0;
}

int ctui_wm_page_post(CTUI_WM_PAGE *page) {
  if (!page->post_url) {
    return -1;
  }

  ctui_wm_page_msg(page, CTUI_WM_PAGE_INFO, "form sent by POST: %s (%zu bytes)",
                   page->post_url, page->post_len);
  int rc = fetch_doc(page, page->post_url, 1, 0, page->post_body,
                     page->post_len, page->post_type);

  ctui_wm_page_post_drop(page);
  return rc;
}

void ctui_wm_page_stop(CTUI_WM_PAGE *page) {
  if (page->job) {
    ctui_wm_fetch_cancel(page->fx, page->job);
  }

  page->job = 0;
  free(page->want);
  page->want = NULL;
}

void ctui_wm_page_stop_all(CTUI_WM_PAGE *page) {
  ctui_wm_page_stop(page);
  ctui_wm_page_requests_stop(page);

  /* those still coming are forgotten: asked for again next time */
  for (int i = page->nsheets - 1; i >= 0; i--) {
    if (page->sheets[i].job) {
      ctui_wm_fetch_cancel(page->fx, page->sheets[i].job);
      free(page->sheets[i].url);
      page->sheets[i] = page->sheets[--page->nsheets];
    }
  }

  for (int i = page->njs - 1; i >= 0; i--) {
    if (page->js[i].job) {
      ctui_wm_fetch_cancel(page->fx, page->js[i].job);
      free(page->js[i].url);
      page->js[i] = page->js[--page->njs];
    }
  }

  for (int i = page->npics - 1; i >= 0; i--) {
    if (page->pics[i].job) {
      ctui_wm_fetch_cancel(page->fx, page->pics[i].job);
      free(page->pics[i].url);
      page->pics[i] = page->pics[--page->npics];
    }
  }
}

int ctui_wm_page_open(CTUI_WM_PAGE *page, const char *url) {
  if (page->cur.url && same_doc(url, page->cur.url) && frag_of(url) &&
      !page->job) {
    /* a place in this page: history, no fetch */
    CTUI_WM_PAGE_STOP stop = {0};
    char *copy = strdup(url);

    if (!copy) {
      return -1;
    }

    stop.url = strdup(page->cur.url);
    stop.top = page->view.top;
    stop.sel = page->view.sel;

    if (!stop.url ||
        push(&page->back, &page->nback, &page->capback, &stop) != 0) {
      free(stop.url);
      free(copy);
      return -1;
    }

    stack_clear(page->fwd, &page->nfwd);
    free(page->cur.url);
    page->cur.url = copy;

    if (cmarkup_uses_target(page->view.doc) && page->cur.body) {
      /* its :target rules: restyled, then gone to it */
      page->restyle = 2;
    }

    else {
      ctui_wm_markup_view_anchor(&page->view, frag_of(url));
    }

    visit(page, url);
    return 0;
  }

  if (!is_web(url) && !is_file(url) && !page->local &&
      strncmp(url, GO_ANYWAY, sizeof GO_ANYWAY - 1) &&
      strncmp(url, TRUST_SITE, sizeof TRUST_SITE - 1)) {
    return -1;
  }

  page->refreshes = 0;
  page->source = 0; /* another page: itself, not its source */
  return fetch(page, url, 1, 1);
}

int ctui_wm_page_reload(CTUI_WM_PAGE *page) {
  /* the sheets come again too (through the cache, which asks the server
   * when they're stale) */
  int kept = 0;
  for (int i = 0; i < page->nsheets; i++) {
    if (page->sheets[i].job) {
      page->sheets[kept++] = page->sheets[i];
    }

    else {
      free(page->sheets[i].url);
      free(page->sheets[i].body);
    }
  }

  page->nsheets = kept;
  kept = 0;

  for (int i = 0; i < page->njs; i++) {
    if (page->js[i].job) {
      page->js[kept++] = page->js[i];
    }

    else {
      free(page->js[i].url);
      free(page->js[i].body);
    }
  }

  page->njs = kept;
  if (!page->cur.url) {
    return page->want ? fetch(page, page->want, page->want_push, 0) : -1;
  }

  char *url = strdup(page->cur.url);
  if (!url) {
    return -1;
  }

  int rc = fetch(page, url, 0, 0);
  free(url);
  return rc;
}

/* `stop` (a stop from either stack) shown: its bytes if kept, else fetched */
static void go_to(CTUI_WM_PAGE *page, CTUI_WM_PAGE_STOP *stop) {
  ctui_wm_page_stop(page);
  page->shows_blocked = 0;
  page->err[0] = '\0';
  page->source = 0;

  if (stop->body ||
      (page->cur.url && same_doc(stop->url, page->cur.url) && page->cur.body)) {
    if (!stop->body) {
      /* a place in the same page: its bytes are the shown ones */
      stop->body = page->cur.body;
      stop->len = page->cur.len;
      memcpy(stop->type, page->cur.type, sizeof stop->type);
      page->cur.body = NULL;
    }

    stop_free(&page->cur);
    page->cur = *stop;
    memset(stop, 0, sizeof *stop);
    ctui_wm_page_parse_cur(page, page->cur.top, page->cur.sel);

    return;
  }

  /* dropped: fetched again, the place put back when it comes */
  stop_free(&page->cur);
  page->cur = *stop;
  memset(stop, 0, sizeof *stop);
  char *url = strdup(page->cur.url);

  if (url) {
    fetch(page, url, 0, 1);
    free(url);
  }
}

static int step(CTUI_WM_PAGE *page, CTUI_WM_PAGE_STOP *from, int *nfrom,
                CTUI_WM_PAGE_STOP **to, int *to_count, int *capto) {
  if (*nfrom == 0) {
    return 0;
  }

  CTUI_WM_PAGE_STOP here;
  leave(page, &here);

  if (here.url && push(to, to_count, capto, &here) != 0) {
    stop_free(&here);
  }

  CTUI_WM_PAGE_STOP stop = from[--*nfrom];
  /* the same document on both sides: its bytes go along */
  if (!stop.body && *to_count && same_doc(stop.url, (*to)[*to_count - 1].url) &&
      (*to)[*to_count - 1].body) {
    CTUI_WM_PAGE_STOP *page_stop = &(*to)[*to_count - 1];
    stop.body = malloc(page_stop->len ? page_stop->len : 1);

    if (stop.body) {
      memcpy(stop.body, page_stop->body, page_stop->len);
      stop.len = page_stop->len;
      memcpy(stop.type, page_stop->type, sizeof stop.type);
    }
  }

  go_to(page, &stop);
  stop_free(&stop);
  trim(page);

  return 1;
}

int ctui_wm_page_go(CTUI_WM_PAGE *page, int delta) {
  CTUI_WM_PAGE_STOP *from = delta < 0 ? page->back : page->fwd;
  int *nfrom = delta < 0 ? &page->nback : &page->nfwd;
  CTUI_WM_PAGE_STOP **to = delta < 0 ? &page->fwd : &page->back;
  int *to_count = delta < 0 ? &page->nfwd : &page->nback;
  int *capto = delta < 0 ? &page->capfwd : &page->capback;
  int count = delta < 0 ? -delta : delta;

  if (count == 0 || count > *nfrom) {
    return 0;
  }

  /* those passed over go to the other side, nearest last (on top) */
  CTUI_WM_PAGE_STOP here;
  leave(page, &here);

  if (here.url && push(to, to_count, capto, &here) != 0) {
    stop_free(&here);
  }

  for (int i = 1; i < count; i++) {
    CTUI_WM_PAGE_STOP stop = from[--*nfrom];
    if (push(to, to_count, capto, &stop) != 0) {
      stop_free(&stop);
    }
  }

  CTUI_WM_PAGE_STOP page_stop = from[--*nfrom];
  go_to(page, &page_stop);
  stop_free(&page_stop);
  trim(page);

  return 1;
}

int ctui_wm_page_history_add(CTUI_WM_PAGE *page, int fwd, const char *url,
                             const char *title, int top, int sel) {
  CTUI_WM_PAGE_STOP stop = {.url = strdup(url), .top = top, .sel = sel};
  if (!stop.url) {
    return -1;
  }

  snprintf(stop.title, sizeof stop.title, "%s", title ? title : "");
  if (fwd ? push(&page->fwd, &page->nfwd, &page->capfwd, &stop)
          : push(&page->back, &page->nback, &page->capback, &stop)) {
    free(stop.url);
    return -1;
  }

  return 0;
}

int ctui_wm_page_resume(CTUI_WM_PAGE *page, const char *url, int top, int sel) {
  CTUI_WM_PAGE_STOP stop = {.url = strdup(url), .top = top, .sel = sel};
  if (!stop.url) {
    return -1;
  }

  page->refreshes = 0;
  go_to(page, &stop);
  stop_free(&stop);

  return 0;
}

int ctui_wm_page_back(CTUI_WM_PAGE *page) {
  return step(page, page->back, &page->nback, &page->fwd, &page->nfwd,
              &page->capfwd);
}

int ctui_wm_page_forward(CTUI_WM_PAGE *page) {
  return step(page, page->fwd, &page->nfwd, &page->back, &page->nback,
              &page->capback);
}

int ctui_wm_page_show_html(CTUI_WM_PAGE *page, const char *url,
                           const char *html) {
  return ctui_wm_page_show(page, url, html, strlen(html),
                           "text/html; charset=utf-8");
}

int ctui_wm_page_show(CTUI_WM_PAGE *page, const char *url, const char *body,
                      size_t len, const char *type) {
  char *copy = strdup(url);
  char *buf = malloc(len + 1);

  if (buf) {
    memcpy(buf, body, len);
    buf[len] = '\0';
  }

  if (!copy || !buf) {
    free(copy);
    free(buf);
    return -1;
  }

  ctui_wm_page_stop(page);
  if (page->cur.url) {
    CTUI_WM_PAGE_STOP here;
    leave(page, &here);

    if (push(&page->back, &page->nback, &page->capback, &here) != 0) {
      stop_free(&here);
    }

    stack_clear(page->fwd, &page->nfwd);
  }

  stop_free(&page->cur);
  page->cur.url = copy;
  page->cur.body = buf;
  page->cur.len = len;
  snprintf(page->cur.type, sizeof page->cur.type, "%s", type);
  page->source = 0;
  page->err[0] = '\0';
  trim(page);
  ctui_wm_page_parse_cur(page, -1, -1);

  return 0;
}

void ctui_wm_page_set_source(CTUI_WM_PAGE *page, int on) {
  page->source = on != 0;
  if (page->cur.body) {
    ctui_wm_page_parse_cur(page, -1, -1);
  }
}

void ctui_wm_page_set_reader(CTUI_WM_PAGE *page, int on) {
  page->reader = on != 0;
  if (page->cur.body) {
    ctui_wm_page_parse_cur(page, -1, -1);
  }
}

int ctui_wm_page_loading(const CTUI_WM_PAGE *page, long long *got,
                         long long *total) {
  int count = 0;
  *got = *total = 0;
  int ns = page->nsheets;
  int piece_count = page->npics;

  for (int i = -1; i < ns + piece_count + page->njs; i++) {
    const CTUI_WM_PAGE_SHEET *h = i < 0    ? NULL
                                  : i < ns ? &page->sheets[i]
                                  : i >= ns + piece_count
                                      ? &page->js[i - ns - piece_count]
                                      : NULL;
    unsigned id = i < 0 ? page->job
                  : h   ? (h->used == page->shows ? h->job : 0)
                  : page->pics[i - ns].used == page->shows
                      ? page->pics[i - ns].job
                      : 0;
    long long group_at;
    long long when;

    count += id != 0;
    /* a result waiting to be taken has no progress, but is still awaited */
    if (id && ctui_wm_fetch_progress(page->fx, id, &group_at, &when)) {
      *got += group_at;
      *total += when > 0 ? when : group_at;
    }
  }

  return count + ctui_wm_page_requests_running(page);
}

int ctui_wm_page_take(CTUI_WM_PAGE *page, CTUI_WM_FETCHED *fetched) {
  if (ctui_wm_page_sheet_take(page, fetched) ||
      ctui_wm_page_pic_take(page, fetched) ||
      ctui_wm_page_script_take(page, fetched) ||
      ctui_wm_page_request_take(page, fetched)) {
    return 1;
  }

  if (!page->job || fetched->id != page->job) {
    return 0;
  }

  page->job = 0;
  ctui_wm_page_req_done(page, fetched);
  char *want = page->want;

  page->want = NULL;
  if (fetched->blocked) {
    /* stopped at a redirect the lists block: that hop's blocked page */
    char from[4096];
    snprintf(from, sizeof from, "%.*s", (int)ctui_wm_page_no_frag(want), want);
    show_blocked(page, fetched->blocked, from, fetched->blocked_why,
                 page->want_push);
    ctui_wm_fetched_free(fetched);
    free(want);

    return 1;
  }

  if (fetched->status != 200 || !fetched->body) {
    if (fetched->status) {
      snprintf(page->err, sizeof page->err, "%s: HTTP %d", want,
               fetched->status);
    }

    else {
      snprintf(page->err, sizeof page->err, "%s: %s", want,
               fetched->err[0] ? fetched->err : "failed");
    }

    ctui_wm_page_msg(page, CTUI_WM_PAGE_ERROR, "%s", page->err);
    ctui_wm_fetched_free(fetched);
    free(want);

    return 1;
  }

  if (page->want_src) {
    /* the app's page: made from what came, shown under the URL asked for */
    CTUI_BUF html = {0};
    char doc[4096];
    snprintf(doc, sizeof doc, "%.*s", (int)ctui_wm_page_no_frag(want), want);
    int rc =
        page->src->convert(page->src->ctx, doc, fetched->body, fetched->len,
                           fetched->type, &html, page->err, sizeof page->err);

    if (rc < 0 || (rc == 0 && !html.s)) {
      if (!page->err[0]) {
        snprintf(page->err, sizeof page->err, "%s: nothing to show", want);
      }

      free(html.s);
      ctui_wm_fetched_free(fetched);
      free(want);

      return 1;
    }

    if (rc == 0) {
      free(fetched->body);
      fetched->body = html.s;
      fetched->len = html.len;
      snprintf(fetched->type, sizeof fetched->type, "text/html; charset=utf-8");
    }

    free(fetched->url);
    fetched->url = NULL;
  }

  const char *type = fetched->type;
  if (type[0] && !ctui_wm_page_type_is(type, "text/html") &&
      !ctui_wm_page_type_is(type, "application/xhtml+xml") &&
      strncasecmp(type, "text/", 5)) {
    /* an image, a PDF, a feed: not ours to show */
    snprintf(page->err, sizeof page->err, "%.60s: not a page (o opens it)",
             type);
    snprintf(page->outside, sizeof page->outside, "%s", want);
    ctui_wm_fetched_free(fetched);
    free(want);

    return 1;
  }

  /* the URL shown: where redirects led, the fragment asked for kept */
  char url[4096];
  const char *frag = frag_of(want);

  if (fetched->url) {
    snprintf(url, sizeof url, "%.*s%s%s",
             (int)ctui_wm_page_no_frag(fetched->url), fetched->url,
             frag ? "#" : "", frag ? frag : "");
  }

  else {
    snprintf(url, sizeof url, "%s", want);
  }

  int keep_place =
      !page->want_push && page->cur.url && same_doc(page->cur.url, url);
  int top = keep_place ? (page->cur.body ? page->view.top : page->cur.top) : -1;
  int sel = keep_place ? (page->cur.body ? page->view.sel : page->cur.sel) : -1;

  if (page->want_push && page->cur.url) {
    CTUI_WM_PAGE_STOP here;
    leave(page, &here);

    if (push(&page->back, &page->nback, &page->capback, &here) != 0) {
      stop_free(&here);
    }

    stack_clear(page->fwd, &page->nfwd);
  }

  visit(page, want);
  visit(page, url);
  stop_free(&page->cur);
  page->shows_blocked = 0;
  page->cur.url = strdup(url);
  page->cur.body = fetched->body;
  page->cur.len = fetched->len;
  snprintf(page->cur.type, sizeof page->cur.type, "%s", fetched->type);
  fetched->body = NULL;
  ctui_wm_fetched_free(fetched);
  free(want);

  if (!page->cur.url) {
    stop_free(&page->cur);
    snprintf(page->err, sizeof page->err, "out of memory");
    return 1;
  }

  trim(page);
  if (ctui_wm_page_parse_cur(page, top, sel)) {
    /* moved by a meta refresh: that page instead, in this one's place */
    page->refreshes++;
    char next[sizeof page->outside];

    memcpy(next, page->outside, sizeof next);
    if (ctui_wm_page_may_fetch(page, next)) {
      fetch(page, next, 0, 1);
    }
  }

  return 1;
}

int ctui_wm_page_resolve(const CTUI_WM_PAGE *page, const char *ref, char *out,
                         size_t cap) {
  const char *base = page->base[0] ? page->base : page->cur.url;
  if (ref[0] == '#' && page->cur.url) {
    /* a fragment belongs to the page, whatever <base> says */
    base = page->cur.url;
  }

  if (!base) {
    return ctui_wm_url_has_scheme(ref) &&
                   snprintf(out, cap, "%s", ref) < (int)cap
               ? 0
               : -1;
  }

  return ctui_wm_url_join(base, ref, out, cap);
}

int ctui_wm_page_link(const CTUI_WM_PAGE *page, char *out, size_t cap) {
  const char *line = ctui_wm_markup_view_link(&page->view);
  if (line) {
    return ctui_wm_page_resolve(page, line, out, cap);
  }

  const char *page_url = page->cur.url ? page->cur.url : page->want;
  return page_url && snprintf(out, cap, "%s", page_url) < (int)cap ? 0 : -1;
}

int ctui_wm_page_follow(CTUI_WM_PAGE *page) {
  /* a click on its element first: a listener can keep it from happening */
  int node =
      page->view.sel >= 0
          ? cmarkup_link_node(page->view.doc, &page->view.lines, page->view.sel)
          : -1;
  if (node >= 0 && !ctui_wm_page_fire(page, "click", node, NULL)) {
    return CTUI_WM_PAGE_DONE;
  }

  int what = ctui_wm_page_control(page, page->view.sel);
  if (what != CTUI_WM_PAGE_NONE) {
    return what;
  }

  const char *line = ctui_wm_markup_view_link(&page->view);
  const char *text =
      ctui_wm_markup_view_link_target(&page->view, page->view.sel);

  text = text ? text : page->target;
  /* a link aimed at another frame: the app's, if it takes it */
  if (line && page->aim && text[0] && strcasecmp(text, "_self") &&
      line[0] != '#' &&
      ctui_wm_page_resolve(page, line, page->outside, sizeof page->outside) ==
          0 &&
      ctui_wm_page_may_fetch(page, page->outside) &&
      page->aim(page->aim_ctx, page->outside, text)) {
    return CTUI_WM_PAGE_DONE;
  }

  return ctui_wm_page_follow_url(page, line);
}

/* what a control did (CMARKUP_DO_*) made the page's */
static int control_did(CTUI_WM_PAGE *page, int what, CMARKUP_DID *did) {
  int outcome = CTUI_WM_PAGE_DONE;
  if (what == CMARKUP_DO_GET || what == CMARKUP_DO_POST) {
    /* the form's listeners can keep it from being sent (what was typed
     * stays) */
    const CMARKUP_DOM *dom = cmarkup_dom(page->view.doc);
    int form = dom ? cmarkup_form_of(dom, did->node) : -1;

    if (form >= 0 && !ctui_wm_page_fire(page, "submit", form, NULL)) {
      what = CMARKUP_DO_CHANGED;
    }
  }

  switch (what) {
  case CMARKUP_DO_CHANGED:
    /* parsed again where it is: the same view, the same link selected */
    ctui_wm_page_restyle(page);
    break;
  case CMARKUP_DO_TEXT:
    page->field = did->node;
    outcome = CTUI_WM_PAGE_FIELD;
    break;
  case CMARKUP_DO_GET:
    ctui_wm_page_msg(page, CTUI_WM_PAGE_INFO, "form sent: %s", did->url.s);
    outcome = ctui_wm_page_follow_url(page, did->url.s);
    break;
  case CMARKUP_DO_POST:
    /* the app's to send (or ask about first) */
    ctui_wm_page_post_drop(page);
    if (ctui_wm_page_resolve(page, did->url.s, page->outside,
                             sizeof page->outside) != 0 ||
        !is_web(page->outside)) {
      ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN, "a form sent to %s: not sent",
                       did->url.s);
      break;
    }

    if (ctui_wm_page_post_set(page, page->outside, did->type,
                              did->body.s ? did->body.s : "",
                              did->body.s ? did->body.len : 0) == 0) {
      outcome = CTUI_WM_PAGE_POST;
    }

    break;
  default: /* nothing; a select's menu is the app's to show */
    break;
  }

  free(did->url.s);
  free(did->body.s);
  return outcome;
}

int ctui_wm_page_control(CTUI_WM_PAGE *page, int link) {
  const CMARKUP_MARKUP *markup = page->view.doc;
  if (!markup || cmarkup_control(markup, link) < 0) {
    return CTUI_WM_PAGE_NONE;
  }

  CMARKUP_DID did = {0};
  /* one that does nothing still isn't a link to follow: DONE */
  return control_did(page, cmarkup_control_do(markup, link, &page->form, &did),
                     &did);
}

int ctui_wm_page_field_text(CTUI_WM_PAGE *page, const char *text) {
  const CMARKUP_MARKUP *markup = page->view.doc;
  if (!markup || page->field < 0) {
    return CTUI_WM_PAGE_NONE;
  }

  CMARKUP_DID did = {0};
  int node = page->field;
  int what = cmarkup_control_text(markup, node, text, &page->form, &did);

  page->field = -1;
  if (what != CMARKUP_DO_NONE) {
    ctui_wm_page_fire(page, "input", node, NULL);
    ctui_wm_page_fire(page, "change", node, NULL);
  }

  return control_did(page, what, &did);
}

int ctui_wm_page_pick(CTUI_WM_PAGE *page, int link, int item) {
  const CMARKUP_MARKUP *markup = page->view.doc;
  if (!markup || cmarkup_control_pick(markup, link, item, &page->form) !=
                     CMARKUP_DO_CHANGED) {
    return CTUI_WM_PAGE_NONE;
  }

  page->view.sel = link;
  ctui_wm_page_restyle(page);
  return CTUI_WM_PAGE_DONE;
}

int ctui_wm_page_edit(CTUI_WM_PAGE *page, int op, int node, const char *name,
                      const char *value) {
  const CMARKUP_DOM *dom = page->view.doc ? cmarkup_dom(page->view.doc) : NULL;
  if (!dom || page->source ||
      cmarkup_state_edit(&page->form, dom, op, node, name, value) != 0) {
    return -1;
  }

  ctui_wm_page_restyle(page);
  return 0;
}

void ctui_wm_page_restyle(CTUI_WM_PAGE *page) {
  page->restyle = page->cur.body != NULL;
}

int ctui_wm_page_settle(CTUI_WM_PAGE *page) {
  if (!page->restyle) {
    return 0;
  }

  int anchor = page->restyle == 2;
  page->restyle = 0;
  int top = anchor ? -1 : page->view.top;
  int sel = anchor ? -1 : page->view.sel;
  long long started = ctui_wm_page_now_ms();

  if (restyle_tree(page, top, sel)) {
    page->styled_ms = ctui_wm_page_now_ms() - started;
  }

  else {
    int refreshes = page->refreshes;
    ctui_wm_page_parse_cur(page, top, sel);
    page->refreshes = refreshes;
  }

  if (page->focus_set) {
    /* a script's focus(): its element's control selected (the index
     * kept above is another's once the tree changed round it) */
    page->focus_set = 0;
    const CMARKUP_DOM *dom =
        page->view.doc ? cmarkup_dom(page->view.doc) : NULL;
    int node =
        dom && page->focus.node >= 0 ? cmarkup_dom_deref(dom, page->focus) : -1;

    if (node > 0) {
      ctui_wm_markup_view_focus(&page->view, node);
    }
  }

  return 1;
}

int ctui_wm_page_follow_url(CTUI_WM_PAGE *page, const char *line) {
  if (!line) {
    return CTUI_WM_PAGE_NONE;
  }

  if (ctui_wm_page_resolve(page, line, page->outside, sizeof page->outside) !=
      0) {
    snprintf(page->outside, sizeof page->outside, "%s", line);
    return CTUI_WM_PAGE_OUTSIDE;
  }

  if (is_file(page->outside) && !ctui_wm_page_may_fetch(page, page->outside)) {
    /* a web page's link to a file here: not followed, as browsers don't */
    ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN, "a link to %.200s: not followed",
                     page->outside);
    return CTUI_WM_PAGE_OUTSIDE;
  }

  if (ctui_wm_page_open(page, page->outside) == 0) {
    return CTUI_WM_PAGE_DONE;
  }

  return CTUI_WM_PAGE_OUTSIDE;
}

static int is_backspace(const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  return keypress->type == CTUI_KEY_CHAR &&
         (keypress->ch == 0x7F || keypress->ch == 0x08) &&
         !(keypress->mods & CTUI_MOD_ALT);
}

static int key_in(CTUI_WM_PAGE *page, const CTUI_KEYPRESS_EVENT_DATA *keypress);

int ctui_wm_page_key(CTUI_WM_PAGE *page,
                     const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  ctui_wm_page_input(page, keypress->mods, -1, -1, 0);
  int rc = key_in(page, keypress);

  ctui_wm_page_input(page, 0, -1, -1, 0);
  return rc;
}

static int key_in(CTUI_WM_PAGE *page,
                  const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int alt = (keypress->mods & CTUI_MOD_ALT) != 0;
  if (is_backspace(keypress) || (alt && keypress->type == CTUI_KEY_LEFT)) {
    if (page->job && !page->cur.url) {
      ctui_wm_page_stop(page);
      return CTUI_WM_PAGE_START;
    }

    return ctui_wm_page_back(page) ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_START;
  }

  if (alt && keypress->type == CTUI_KEY_RIGHT) {
    ctui_wm_page_forward(page);
    return CTUI_WM_PAGE_DONE;
  }

  if (keypress->type == CTUI_KEY_F5 ||
      (keypress->type == CTUI_KEY_CHAR && (keypress->mods & CTUI_MOD_CTRL) &&
       (keypress->ch == 'r' || keypress->ch == 'R' || keypress->ch == 0x12))) {
    ctui_wm_page_reload(page);
    return CTUI_WM_PAGE_DONE;
  }

  long long got;
  long long total;

  if (keypress->type == CTUI_KEY_ESC &&
      ctui_wm_page_loading(page, &got, &total)) {
    ctui_wm_page_stop_all(page);
    return CTUI_WM_PAGE_DONE;
  }

  if (keypress->type == CTUI_KEY_ENTER && !keypress->mods) {
    return ctui_wm_page_follow(page);
  }

  if (alt || (keypress->mods & CTUI_MOD_CTRL)) {
    return CTUI_WM_PAGE_NONE;
  }

  int did = ctui_wm_markup_view_key(&page->view, keypress) ? CTUI_WM_PAGE_DONE
                                                           : CTUI_WM_PAGE_NONE;
  ctui_wm_page_focus_moved(page);
  return did;
}

static int mouse_in(CTUI_WM_PAGE *page, const CTUI_WIDGET *self,
                    const CTUI_MOUSE_EVENT_DATA *mouse);

int ctui_wm_page_mouse(CTUI_WM_PAGE *page, const CTUI_WIDGET *self,
                       const CTUI_MOUSE_EVENT_DATA *mouse) {
  /* where in the page: its cells, its first line at the top */
  ctui_wm_page_input(page, mouse->mods, mouse->col - self->x,
                     mouse->row - self->y + page->view.top, mouse->button);
  int rc = mouse_in(page, self, mouse);

  ctui_wm_page_input(page, 0, -1, -1, 0);
  return rc;
}

static int mouse_in(CTUI_WM_PAGE *page, const CTUI_WIDGET *self,
                    const CTUI_MOUSE_EVENT_DATA *mouse) {
  int rc = ctui_wm_markup_view_mouse(&page->view, self, mouse);
  if (rc == 2) {
    ctui_wm_page_focus_moved(page);
    return ctui_wm_page_follow(page);
  }

  if (!rc && mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0) {
    /* a click on what isn't a link: its element hears it */
    int node = ctui_wm_page_node_at(page, self, mouse->row, mouse->col);
    if (node >= 0 && !ctui_wm_page_fire(page, "click", node, NULL)) {
      return CTUI_WM_PAGE_DONE;
    }

    if (page->restyle) {
      return CTUI_WM_PAGE_DONE; /* a listener changed the page: drawn */
    }
  }

  return rc ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_NONE;
}
