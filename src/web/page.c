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
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int is_web(const char *url) {
  return !strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7);
}

static int is_file(const char *url) { return !strncasecmp(url, "file:///", 8); }

int ctui_wm_page_may_fetch(const CTUI_WM_PAGE *p, const char *url) {
  if (is_web(url)) {
    return 1;
  }
  /* a local file only for a page of one's own: a file, the home page */
  const char *u = p->cur.url ? p->cur.url : p->want;
  return is_file(url) && u && (is_file(u) || !strncasecmp(u, "about:", 6));
}

int ctui_wm_page_may_load(CTUI_WM_PAGE *p, const char *url, int type) {
  char rule[256];
  return ctui_wm_page_may_load_why(p, url, type, rule, sizeof rule);
}

int ctui_wm_page_may_load_why(CTUI_WM_PAGE *p, const char *url, int type,
                              char *rule, size_t cap) {
  rule[0] = '\0';
  if (!ctui_wm_page_may_fetch(p, url)) {
    return 0;
  }
  char kind = type == CTUI_WM_FILTER_IMAGE         ? 'p'
              : type == CTUI_WM_FILTER_STYLESHEET  ? 's'
              : type == CTUI_WM_FILTER_SCRIPT      ? 'j'
              : type == CTUI_WM_FILTER_SUBDOCUMENT ? 'f'
                                                   : 'o';
  if (ctui_wm_page_filtered_why(p, kind, url, type, rule, cap)) {
    if (!rule[0] && cap > 1) {
      snprintf(rule, cap, "?");
    }
    return 0;
  }
  rule[0] = '\0';
  if (p->may && !p->may(p->may_ctx, url)) {
    p->blocked += p->counting;
    return 0;
  }
  return 1;
}

/* the site a page's sheets and pictures are fetched for (cookies.h): the
 * page's party when the app gave it one (a frame's: its top page's),
 * else the shown page's own site; NULL (no cookies) when there's none */
const char *ctui_wm_page_sub_party(const CTUI_WM_PAGE *p, char *buf) {
  if (p->party[0]) {
    return p->party;
  }
  const char *u = p->cur.url ? p->cur.url : p->want;
  return u && ctui_wm_cookies_url_site(u, buf, 256) == 0 ? buf : NULL;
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
  size_t n = ctui_wm_page_no_frag(a);
  return n == ctui_wm_page_no_frag(b) && !strncmp(a, b, n);
}

static void stop_free(CTUI_WM_PAGE_STOP *s) {
  free(s->url);
  free(s->body);
  memset(s, 0, sizeof *s);
}

static void stack_clear(CTUI_WM_PAGE_STOP *st, int *n) {
  for (int i = 0; i < *n; i++) {
    stop_free(&st[i]);
  }
  *n = 0;
}

/* the view's question: a link as written followed before */
static int link_visited(void *ctx, const char *ref) {
  const CTUI_WM_PAGE *p = ctx;
  char url[4096];
  return p->visited && ctui_wm_page_resolve(p, ref, url, sizeof url) == 0 &&
         ctui_wm_visited_has(p->visited, url);
}

/* url (and the document it's in, when it has a fragment) visited */
static void visit(CTUI_WM_PAGE *p, const char *url) {
  if (!p->visited || !url) {
    return;
  }
  long long now = (long long)time(NULL);
  int fresh = ctui_wm_visited_add(p->visited, url, now) > 0;
  size_t n = ctui_wm_page_no_frag(url);
  if (url[n]) {
    char doc[4096];
    snprintf(doc, sizeof doc, "%.*s", (int)n, url);
    fresh |= ctui_wm_visited_add(p->visited, doc, now) > 0;
  }
  if (fresh) {
    ctui_wm_markup_view_revisit(&p->view);
  }
}

void ctui_wm_page_init(CTUI_WM_PAGE *p, CTUI_WM_FETCH *fx) {
  memset(p, 0, sizeof *p);
  p->fx = fx;
  p->reader = 1;
  p->field = -1;
  p->focus.node = -1;
  p->in.x = p->in.y = -1;
  p->view.sel = -1;
  p->view.visited = link_visited;
  p->view.visited_ctx = p;
}

void ctui_wm_page_free(CTUI_WM_PAGE *p) {
  ctui_wm_page_stop(p);
  free(p->hide_css.s);
  p->hide_css = (CTUI_BUF){0};
  free(p->pass);
  p->pass = NULL;
  free(p->top);
  p->top = NULL;
  ctui_wm_page_requests_free(p);
  ctui_wm_page_computed_free(p);
  ctui_wm_page_post_drop(p);
  for (int i = 0; i < p->nsheets; i++) {
    if (p->sheets[i].job) {
      ctui_wm_fetch_cancel(p->fx, p->sheets[i].job);
    }
    free(p->sheets[i].url);
    free(p->sheets[i].body);
  }
  free(p->sheets);
  p->sheets = NULL;
  p->nsheets = p->capsheets = 0;
  for (int i = 0; i < p->njs; i++) {
    if (p->js[i].job) {
      ctui_wm_fetch_cancel(p->fx, p->js[i].job);
    }
    free(p->js[i].url);
    free(p->js[i].body);
  }
  free(p->js);
  p->js = NULL;
  p->njs = p->capjs = 0;
  for (int i = 0; i < p->npics; i++) {
    if (p->pics[i].job) {
      ctui_wm_fetch_cancel(p->fx, p->pics[i].job);
    }
    free(p->pics[i].url);
    free(p->pics[i].rgba);
    ctui_wm_page_pic_frames_free(&p->pics[i]);
  }
  free(p->pics);
  p->pics = NULL;
  p->npics = p->cappics = 0;
  ctui_wm_page_logs_clear(p);
  free(p->reqs);
  free(p->msgs);
  p->reqs = NULL;
  p->msgs = NULL;
  p->capreqs = p->capmsgs = 0;
  ctui_wm_markup_view_free(&p->view);
  ctui_wm_markup_state_clear(&p->form);
  stop_free(&p->cur);
  stack_clear(p->back, &p->nback);
  stack_clear(p->fwd, &p->nfwd);
  free(p->back);
  free(p->fwd);
  p->back = p->fwd = NULL;
  p->capback = p->capfwd = 0;
}

void ctui_wm_page_clear(CTUI_WM_PAGE *p) {
  ctui_wm_page_stop(p);
  ctui_wm_page_post_drop(p);
  /* the app's own pictures are its document's (a mail's cid: parts): the
   * next one's may have the same names */
  for (int i = p->npics - 1; i >= 0; i--) {
    CTUI_WM_PAGE_PIC *c = &p->pics[i];
    if (!is_web(c->url) && strncasecmp(c->url, "data:", 5)) {
      if (c->job) {
        ctui_wm_fetch_cancel(p->fx, c->job); /* its decoding */
      }
      free(c->url);
      free(c->rgba);
      ctui_wm_page_pic_frames_free(c);
      p->pics[i] = p->pics[--p->npics];
    }
  }
  ctui_wm_page_logs_clear(p);
  ctui_wm_markup_view_set(&p->view, NULL);
  ctui_wm_markup_state_clear(&p->form);
  p->form_body = NULL;
  p->field = -1;
  stop_free(&p->cur);
  stack_clear(p->back, &p->nback);
  stack_clear(p->fwd, &p->nfwd);
  p->title[0] = p->base[0] = p->target[0] = p->err[0] = '\0';
  p->outside[0] = '\0';
  p->source = p->refreshes = p->blocked = 0;
  free(p->pass);
  p->pass = NULL;
  p->shows_blocked = 0;
}

/* the bodies kept past the newest few (either way) or the byte budget
 * dropped: those are fetched again */
static void trim(CTUI_WM_PAGE *p) {
  size_t bytes = p->cur.len;
  int kept = 0;
  int far = p->nback > p->nfwd ? p->nback : p->nfwd;
  for (int k = 0; k < 2 * far; k++) {
    /* nearest first, alternating behind and ahead */
    int behind = k % 2 == 0;
    int i = k / 2;
    CTUI_WM_PAGE_STOP *s =
        behind ? (i < p->nback ? &p->back[p->nback - 1 - i] : NULL)
               : (i < p->nfwd ? &p->fwd[p->nfwd - 1 - i] : NULL);
    if (!s || !s->body) {
      continue;
    }
    if (kept >= KEEP_BODIES || bytes + s->len > KEEP_BYTES) {
      free(s->body);
      s->body = NULL;
      s->len = 0;
    } else {
      kept++;
      bytes += s->len;
    }
  }
}

static int push(CTUI_WM_PAGE_STOP **st, int *n, int *cap,
                CTUI_WM_PAGE_STOP *s) {
  if (*n == *cap) {
    int c = *cap ? *cap * 2 : 16;
    CTUI_WM_PAGE_STOP *g = realloc(*st, (size_t)c * sizeof *g);
    if (!g) {
      return -1;
    }
    *st = g;
    *cap = c;
  }
  (*st)[(*n)++] = *s;
  memset(s, 0, sizeof *s);
  return 0;
}

/* the shown page, its place noted, moved into s (cur left empty) */
static void leave(CTUI_WM_PAGE *p, CTUI_WM_PAGE_STOP *s) {
  *s = p->cur;
  s->top = p->view.top;
  s->sel = p->view.sel;
  snprintf(s->title, sizeof s->title, "%s", p->title);
  memset(&p->cur, 0, sizeof p->cur);
  if (p->shows_blocked) {
    /* the blocked page's bytes aren't kept: gone back to, the filters
     * are asked again */
    free(s->body);
    s->body = NULL;
    s->len = 0;
    p->shows_blocked = 0;
  }
}

/* --- showing --- */

int ctui_wm_page_type_is(const char *type, const char *what) {
  size_t n = strlen(what);
  return !strncasecmp(type, what, n) &&
         (type[n] == '\0' || type[n] == ';' || type[n] == ' ');
}

/* the body into UTF-8 (the type's charset, else what it says itself) */
static void utf8(const CTUI_WM_PAGE_STOP *s, CTUI_BUF *u) {
  char cs[64] = "";
  if (!ctui_wm_charset_of_type(s->type, cs, sizeof cs)) {
    ctui_wm_charset_sniff(s->body, s->len < 4096 ? s->len : 4096, cs,
                          sizeof cs);
  }
  if (ctui_wm_charset_utf8(cs, s->body, s->len, u) != 0 || !u->s) {
    free(u->s);
    *u = (CTUI_BUF){0};
    ctui_buf_add(u, s->body, s->len);
  }
}

/* what the path ends in, lower case ("md"), "" if nothing */
static void ext_of(const char *url, char *out, size_t cap) {
  size_t n = strcspn(url, "?#");
  size_t dot = n;
  while (dot > 0 && url[dot - 1] != '.' && url[dot - 1] != '/') {
    dot--;
  }
  out[0] = '\0';
  if (dot == 0 || url[dot - 1] != '.' || n - dot >= cap) {
    return;
  }
  for (size_t i = 0; i < n - dot; i++) {
    char c = url[dot + i];
    out[i] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
  }
  out[n - dot] = '\0';
}

/* a document about to be made for the view (its sheets asked for as
 * it's made are this showing's), to be put where top, sel say */
static void show_begin(CTUI_WM_PAGE *p, int top, int sel) {
  p->shows++;
  p->sheets_came = 0;
  p->blocked = 0;
  p->counting = 1;
  p->shown_top = top;
  p->shown_sel = sel;
}

/* doc into the view, where the view starts (top < 0: the fragment, else
 * the top), what it asked for kept (its sheets, its pictures) */
static void show(CTUI_WM_PAGE *p, CTUI_WM_MARKUP *doc, int top, int sel) {
  const CTUI_WM_MARKUP_IMAGE *im;
  int nim = doc && !p->iframes ? ctui_wm_markup_images(doc, &im) : 0;
  for (int i = 0; i < nim; i++) {
    /* iframes the app doesn't draw: their link lines */
    ctui_wm_markup_iframe_text(doc, i);
  }
  ctui_wm_markup_view_set(&p->view, doc);
  const char *frag = frag_of(p->cur.url);
  if (top >= 0) {
    ctui_wm_markup_view_place(&p->view, top, sel);
  } else if (frag && frag[0]) {
    ctui_wm_markup_view_anchor(&p->view, frag);
  }
  p->placed_top = p->view.top;
  p->placed_sel = p->view.sel;
  ctui_wm_page_sheets_trim(p);
  ctui_wm_page_pics_ask(p);
  ctui_wm_page_pics_trim(p);
  p->counting = 0;
}

/* the shown HTML document made again from its tree, the form's edits since
 * made to it (no parse: what the inspector changed stays): 1, or 0 if it
 * has no tree (or no memory) */
static int restyle_tree(CTUI_WM_PAGE *p, int top, int sel) {
  if (!p->view.doc || !ctui_wm_markup_dom(p->view.doc) || p->source) {
    return 0;
  }
  show_begin(p, top, sel);
  CTUI_WM_MARKUP_PAGE info = {0};
  snprintf(info.base, sizeof info.base, "%s", p->base);
  LINKED l = {.p = p, .info = &info};
  ctui_wm_markup_state_target(&p->form, frag_of(p->cur.url));
  CTUI_WM_MARKUP *doc = ctui_wm_markup_restyle(
      p->view.doc,
      &(CTUI_WM_CSS_LINKED){.get = ctui_wm_page_linked_get,
                            .ctx = &l,
                            .hide = ctui_wm_page_hide_css,
                            .user = ctui_wm_page_user_css},
      &p->form);
  if (!doc) {
    p->counting = 0;
    return 0;
  }
  show(p, doc, top, sel);
  return 1;
}

static int parse_cur(CTUI_WM_PAGE *p, int top, int sel);

int ctui_wm_page_parse_cur(CTUI_WM_PAGE *p, int top, int sel) {
  long long t0 = ctui_wm_page_now_ms();
  int r = parse_cur(p, top, sel);
  p->styled_ms = ctui_wm_page_now_ms() - t0;
  return r;
}

/* cur parsed by its type into the view; the place kept is where the view
 * starts (top < 0: its fragment, else the top). 1 if a meta refresh wants
 * another URL (in p->outside) */
static int parse_cur(CTUI_WM_PAGE *p, int top, int sel) {
  CTUI_WM_PAGE_STOP *s = &p->cur;
  const char *type = s->type;
  show_begin(p, top, sel);
  p->focus.node = -1; /* a new tree */
  p->trees++;
  char ext[8];
  ext_of(s->url, ext, sizeof ext);
  CTUI_BUF u = {0};
  utf8(s, &u);
  CTUI_WM_MARKUP_PAGE info = {0};
  CTUI_WM_MARKUP *doc;
  int md = ctui_wm_page_type_is(type, "text/markdown") ||
           ctui_wm_page_type_is(type, "text/x-markdown") ||
           (ctui_wm_page_type_is(type, "text/plain") &&
            (!strcmp(ext, "md") || !strcmp(ext, "markdown")));
  int css = ctui_wm_page_type_is(type, "text/css") ||
            (ctui_wm_page_type_is(type, "text/plain") && !strcmp(ext, "css"));
  int html = !md && !css && !ctui_wm_page_type_is(type, "text/plain") &&
             !ctui_wm_page_type_is(type, "text/x-diff") &&
             !ctui_wm_page_type_is(type, "text/csv");
  if (p->source || css) {
    /* a stylesheet shown is its source */
    doc = ctui_wm_markup_source(u.s, u.len,
                                css    ? CTUI_WM_MARKUP_SOURCE_CSS
                                : html ? CTUI_WM_MARKUP_SOURCE_HTML
                                       : CTUI_WM_MARKUP_SOURCE_PLAIN);
  } else if (md) {
    doc = ctui_wm_markup_md(u.s, u.len);
  } else if (!html) {
    doc = ctui_wm_markup_text(u.s, u.len);
  } else {
    LINKED l = {.p = p, .info = &info};
    /* the app's own pages (about:) are shown whole: their forms are the
     * point */
    if (p->form_body != s->body) {
      /* another document: its scripts aren't let run until said again */
      p->scripted = 0;
    }
    /* a scripted page is shown whole: its forms are its point too */
    int reader = p->reader && strncasecmp(s->url, "about:", 6) && !p->scripted;
    if (p->form_body != s->body || p->form_reader != reader) {
      /* another document: its controls as it has them */
      ctui_wm_markup_state_clear(&p->form);
      p->form_body = s->body;
      p->form_reader = reader;
      p->field = -1;
    }
    ctui_wm_markup_state_target(&p->form, frag_of(s->url));
    p->form.scripted = p->scripted;
    doc = ctui_wm_markup_page_as(
        u.s, u.len, reader, &info,
        &(CTUI_WM_CSS_LINKED){.get = ctui_wm_page_linked_get,
                              .ctx = &l,
                              .hide = ctui_wm_page_hide_css,
                              .user = ctui_wm_page_user_css},
        &p->form);
  }
  free(u.s);
  snprintf(p->title, sizeof p->title, "%s",
           info.title[0] ? info.title : s->url);
  snprintf(p->target, sizeof p->target, "%s", info.target);
  p->app = info.app;
  if (!info.base[0] ||
      ctui_wm_url_join(s->url, info.base, p->base, sizeof p->base) != 0) {
    snprintf(p->base, sizeof p->base, "%s", s->url);
  }
  show(p, doc, top, sel);
  if (info.refresh[0] && p->refreshes < 3 &&
      ctui_wm_url_join(p->base, info.refresh, p->outside, sizeof p->outside) ==
          0 &&
      !same_doc(p->outside, s->url)) {
    return 1;
  }
  return 0;
}

/* --- fetching --- */

static int fetch_doc(CTUI_WM_PAGE *p, const char *url, int push_cur, int cache,
                     const char *body, size_t len, const char *type);

static int show_html(CTUI_WM_PAGE *p, const char *url, CTUI_BUF html,
                     int push_cur);

/* url one of the app's own (p->local): shown now, as fetch_doc() would
 * once it came -- 0, or -1 (not the app's, no memory) */
static int local_doc(CTUI_WM_PAGE *p, const char *url, int push_cur,
                     int depth) {
  CTUI_BUF html = {0};
  char to[4096];
  int r = p->local(p->local_ctx, url, &html, to, sizeof to);
  if (r == 1) {
    free(html.s);
    /* another address instead (a search sent from the home page) */
    return depth < 4 ? (is_web(to) || is_file(to)
                            ? fetch_doc(p, to, push_cur, 1, NULL, 0, NULL)
                            : local_doc(p, to, push_cur, depth + 1))
                     : -1;
  }
  return r == 0 ? show_html(p, url, html, push_cur) : (free(html.s), -1);
}

/* html (taken) shown now as url's document, as fetch_doc() would once it
 * came: 0, or -1 (no memory) */
static int show_html(CTUI_WM_PAGE *p, const char *url, CTUI_BUF html,
                     int push_cur) {
  char *u = strdup(url);
  if (!u) {
    free(html.s);
    return -1;
  }
  ctui_wm_page_stop(p);
  ctui_wm_page_logs_clear(p);
  p->shows_blocked = 0;
  int top = p->cur.top, sel = p->cur.sel;
  if (push_cur && p->cur.url) {
    CTUI_WM_PAGE_STOP here;
    leave(p, &here);
    if (push(&p->back, &p->nback, &p->capback, &here) != 0) {
      stop_free(&here);
    }
    stack_clear(p->fwd, &p->nfwd);
    top = sel = -1;
  } else if (p->cur.body) {
    /* again (reload): where it is */
    top = p->view.top;
    sel = p->view.sel;
  }
  stop_free(&p->cur);
  p->cur.url = u;
  p->cur.body = html.s ? html.s : strdup("");
  p->cur.len = html.len;
  snprintf(p->cur.type, sizeof p->cur.type, "text/html; charset=utf-8");
  p->source = 0;
  p->err[0] = '\0';
  trim(p);
  ctui_wm_page_parse_cur(p, top, sel);
  return 0;
}

/* s HTML-escaped onto b */
static void escaped(CTUI_BUF *b, const char *s) {
  for (; *s; s++) {
    const char *e = *s == '&'   ? "&amp;"
                    : *s == '<' ? "&lt;"
                    : *s == '>' ? "&gt;"
                    : *s == '"' ? "&quot;"
                                : NULL;
    if (e) {
      ctui_buf_add(b, e, strlen(e));
    } else {
      ctui_buf_add(b, s, 1);
    }
  }
}

#define GO_ANYWAY "about:blocked?go="
#define TRUST_SITE "about:blocked?trust="

/* the page itself kept from loading by rule (why): a page saying so
 * shown at url, with a link to go there this once (from: the address that
 * redirected to it, NULL: none) */
static int show_blocked(CTUI_WM_PAGE *p, const char *url, const char *from,
                        const char *why, int push_cur) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "%s",
                  "<!doctype html><title>Blocked</title>"
                  "<h1>This page was blocked</h1>"
                  "<p>ctui-web's filters keep <b>");
  escaped(&b, url);
  ctui_buf_printf(&b, "%s", "</b> from loading, by the rule</p><pre>");
  escaped(&b, why);
  ctui_buf_printf(&b, "%s", "</pre>");
  if (from) {
    ctui_buf_printf(&b, "%s", "<p>(<b>");
    escaped(&b, from);
    ctui_buf_printf(&b, "%s", "</b> redirected to it)</p>");
  }
  ctui_buf_printf(&b, "%s", "<p><a href=\"" GO_ANYWAY);
  for (const unsigned char *s = (const unsigned char *)url; *s; s++) {
    if (isalnum(*s) || strchr("-._~", *s)) {
      ctui_buf_add(&b, (const char *)s, 1);
    } else {
      ctui_buf_printf(&b, "%%%02X", *s);
    }
  }
  ctui_buf_printf(&b, "%s", "\">Go there anyway</a> (this once)</p>");
  if (p->trust) {
    ctui_buf_printf(&b, "%s", "<p><a href=\"" TRUST_SITE);
    for (const unsigned char *s = (const unsigned char *)url; *s; s++) {
      if (isalnum(*s) || strchr("-._~", *s)) {
        ctui_buf_add(&b, (const char *)s, 1);
      } else {
        ctui_buf_printf(&b, "%%%02X", *s);
      }
    }
    ctui_buf_printf(&b, "%s",
                    "\">Trust this site</a> (the filter lists do nothing on "
                    "it; F on any of its pages turns them on again)</p>");
  }
  ctui_buf_printf(&b, "%s",
                  "<p>Backspace goes back. <code>ctui-web filters test "
                  "URL</code> says which rule blocks an address.</p>");
  if (show_html(p, url, b, push_cur) != 0) {
    return -1;
  }
  p->shows_blocked = 1;
  ctui_wm_page_filtered(p, 'd', url, CTUI_WM_FILTER_DOCUMENT);
  return 0;
}

int ctui_wm_page_frame_blocked(CTUI_WM_PAGE *p, const char *url,
                               const char *rule) {
  /* a quiet line in its box: its top page counted it */
  ctui_wm_page_stop(p);
  char host[256];
  if (ctui_wm_fetch_host(url, host, sizeof host) != 0) {
    snprintf(host, sizeof host, "%s", url);
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "%s",
                  "<!doctype html><title>Blocked</title>"
                  "<p style=\"color:gray\">Blocked: <b>");
  escaped(&b, host);
  ctui_buf_printf(&b, "%s", "</b> (filter <code>");
  escaped(&b, rule);
  ctui_buf_printf(&b, "%s", "</code>) &middot; <a href=\"" GO_ANYWAY);
  for (const unsigned char *s = (const unsigned char *)url; *s; s++) {
    if (isalnum(*s) || strchr("-._~", *s)) {
      ctui_buf_add(&b, (const char *)s, 1);
    } else {
      ctui_buf_printf(&b, "%%%02X", *s);
    }
  }
  ctui_buf_printf(&b, "%s", "\">Load it this once</a></p>");
  if (show_html(p, url, b, 0) != 0) {
    return -1;
  }
  p->shows_blocked = 1;
  return 0;
}

/* GO_ANYWAY's / TRUST_SITE's address (from the blocked page) into out:
 * 0, or -1 */
static int go_anyway(const char *url, char *out, size_t cap) {
  size_t o = 0;
  for (const char *s = strchr(url, '=') + 1; *s; s++) {
    if (o + 1 >= cap) {
      return -1;
    }
    unsigned v;
    if (*s == '%' && isxdigit((unsigned char)s[1]) &&
        isxdigit((unsigned char)s[2]) && sscanf(s + 1, "%2x", &v) == 1) {
      out[o++] = (char)v;
      s += 2;
    } else {
      out[o++] = *s;
    }
  }
  out[o] = '\0';
  return 0;
}

/* url fetched as the page (sent by POST: a form's body and type), the
 * shown one going onto the back stack when it comes (push_cur) */
static int fetch_doc(CTUI_WM_PAGE *p, const char *url, int push_cur, int cache,
                     const char *body, size_t len, const char *type) {
  int trust = !strncmp(url, TRUST_SITE, sizeof TRUST_SITE - 1);
  if (trust || !strncmp(url, GO_ANYWAY, sizeof GO_ANYWAY - 1)) {
    /* the blocked page's own links only: the page it says, this once --
     * or its site trusted from now on */
    char go[4096];
    if (body || !p->shows_blocked || !p->cur.url ||
        go_anyway(url, go, sizeof go) != 0 || strcmp(go, p->cur.url) ||
        (trust && (!p->trust || p->trust(p->trust_ctx, go) != 0))) {
      return -1;
    }
    free(p->pass);
    p->pass = trust ? NULL : strdup(go);
    return fetch_doc(p, go, 0, cache, NULL, 0, NULL);
  }
  if (!is_web(url) && (!is_file(url) || body)) {
    return p->local && !body ? local_doc(p, url, push_cur, 0) : -1;
  }
  /* copied first: url may be the fetch being stopped's (reload's) */
  char *want = strdup(url);
  if (!want) {
    return -1;
  }
  ctui_wm_page_stop(p);
  /* the fragment is ours: the cache and the server see the document */
  char doc[4096];
  size_t n = ctui_wm_page_no_frag(want);
  if (n >= sizeof doc) {
    free(want);
    return -1;
  }
  memcpy(doc, want, n);
  doc[n] = '\0';
  /* the tracking parameters the lists take off ($removeparam): gone
   * before it's asked for, so neither the site nor the history sees
   * them */
  char clean[4096], gone[256] = "";
  if (!body &&
      ctui_wm_filter_clean(
          ctui_wm_filter_app(p->filters), doc, p->top ? p->top : doc,
          p->party[0] ? CTUI_WM_FILTER_SUBDOCUMENT : CTUI_WM_FILTER_DOCUMENT,
          clean, sizeof clean, gone, sizeof gone) > 0) {
    const char *frag = strchr(want, '#');
    char *w = malloc(strlen(clean) + (frag ? strlen(frag) : 0) + 1);
    if (w) {
      strcpy(w, clean);
      strcat(w, frag ? frag : "");
      free(want);
      want = w;
      snprintf(doc, sizeof doc, "%s", clean);
    } else {
      gone[0] = '\0';
    }
  }
  /* the top page itself (a frame's was judged as its top page's) */
  char why[256];
  int passed = p->pass && !strcmp(p->pass, doc);
  free(p->pass);
  p->pass = NULL;
  if (!p->party[0] && !passed &&
      ctui_wm_filter_match(ctui_wm_filter_app(p->filters), doc, doc,
                           CTUI_WM_FILTER_DOCUMENT, why, sizeof why)) {
    int r = show_blocked(p, want, NULL, why, push_cur);
    free(want);
    return r;
  }
  char api[4096];
  int from_src =
      p->src && p->src->resolve(p->src->ctx, doc, api, sizeof api) == 1;
  CTUI_WM_HTTP_REQ req = {
      .url = from_src ? api : doc, .timeout_ms = TIMEOUT_MS, .max = MAX_PAGE};
  if (body) {
    req.method = "POST";
    req.body = body;
    req.body_len = len;
    req.content_type = type;
    cache = 0;
  }
  p->job = ctui_wm_page_fetch(p, &req, cache, p->party,
                              p->party[0] ? CTUI_WM_FILTER_SUBDOCUMENT
                                          : CTUI_WM_FILTER_DOCUMENT);
  if (!p->job) {
    free(want);
    return -1;
  }
  /* a document asked for: the console starts again */
  ctui_wm_page_logs_clear(p);
  ctui_wm_page_req_start(p, 'd', req.url, p->job);
  if (gone[0]) {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_INFO,
                     "the address's tracking parameters taken off: %s", gone);
  }
  p->want = want;
  p->want_push = push_cur;
  p->want_src = from_src;
  p->err[0] = '\0';
  return 0;
}

static int fetch(CTUI_WM_PAGE *p, const char *url, int push_cur, int cache) {
  return fetch_doc(p, url, push_cur, cache, NULL, 0, NULL);
}

void ctui_wm_page_post_drop(CTUI_WM_PAGE *p) {
  free(p->post_url);
  free(p->post_body);
  p->post_url = p->post_body = NULL;
  p->post_len = 0;
}

int ctui_wm_page_post_set(CTUI_WM_PAGE *p, const char *url, const char *type,
                          const char *body, size_t n) {
  ctui_wm_page_post_drop(p);
  if (!is_web(url)) {
    return -1;
  }
  p->post_url = strdup(url);
  p->post_body = malloc(n + 1);
  if (!p->post_url || !p->post_body) {
    ctui_wm_page_post_drop(p);
    return -1;
  }
  memcpy(p->post_body, body, n);
  p->post_body[n] = '\0';
  p->post_len = n;
  snprintf(p->post_type, sizeof p->post_type, "%s", type ? type : "");
  return 0;
}

int ctui_wm_page_post(CTUI_WM_PAGE *p) {
  if (!p->post_url) {
    return -1;
  }
  ctui_wm_page_msg(p, CTUI_WM_PAGE_INFO, "form sent by POST: %s (%zu bytes)",
                   p->post_url, p->post_len);
  int r =
      fetch_doc(p, p->post_url, 1, 0, p->post_body, p->post_len, p->post_type);
  ctui_wm_page_post_drop(p);
  return r;
}

void ctui_wm_page_stop(CTUI_WM_PAGE *p) {
  if (p->job) {
    ctui_wm_fetch_cancel(p->fx, p->job);
  }
  p->job = 0;
  free(p->want);
  p->want = NULL;
}

void ctui_wm_page_stop_all(CTUI_WM_PAGE *p) {
  ctui_wm_page_stop(p);
  ctui_wm_page_requests_stop(p);
  /* those still coming are forgotten: asked for again next time */
  for (int i = p->nsheets - 1; i >= 0; i--) {
    if (p->sheets[i].job) {
      ctui_wm_fetch_cancel(p->fx, p->sheets[i].job);
      free(p->sheets[i].url);
      p->sheets[i] = p->sheets[--p->nsheets];
    }
  }
  for (int i = p->njs - 1; i >= 0; i--) {
    if (p->js[i].job) {
      ctui_wm_fetch_cancel(p->fx, p->js[i].job);
      free(p->js[i].url);
      p->js[i] = p->js[--p->njs];
    }
  }
  for (int i = p->npics - 1; i >= 0; i--) {
    if (p->pics[i].job) {
      ctui_wm_fetch_cancel(p->fx, p->pics[i].job);
      free(p->pics[i].url);
      p->pics[i] = p->pics[--p->npics];
    }
  }
}

int ctui_wm_page_open(CTUI_WM_PAGE *p, const char *url) {
  if (p->cur.url && same_doc(url, p->cur.url) && frag_of(url) && !p->job) {
    /* a place in this page: history, no fetch */
    CTUI_WM_PAGE_STOP s = {0};
    char *u = strdup(url);
    if (!u) {
      return -1;
    }
    s.url = strdup(p->cur.url);
    s.top = p->view.top;
    s.sel = p->view.sel;
    if (!s.url || push(&p->back, &p->nback, &p->capback, &s) != 0) {
      free(s.url);
      free(u);
      return -1;
    }
    stack_clear(p->fwd, &p->nfwd);
    free(p->cur.url);
    p->cur.url = u;
    if (ctui_wm_markup_uses_target(p->view.doc) && p->cur.body) {
      /* its :target rules: restyled, then gone to it */
      p->restyle = 2;
    } else {
      ctui_wm_markup_view_anchor(&p->view, frag_of(url));
    }
    visit(p, url);
    return 0;
  }
  if (!is_web(url) && !is_file(url) && !p->local &&
      strncmp(url, GO_ANYWAY, sizeof GO_ANYWAY - 1) &&
      strncmp(url, TRUST_SITE, sizeof TRUST_SITE - 1)) {
    return -1;
  }
  p->refreshes = 0;
  p->source = 0; /* another page: itself, not its source */
  return fetch(p, url, 1, 1);
}

int ctui_wm_page_reload(CTUI_WM_PAGE *p) {
  /* the sheets come again too (through the cache, which asks the server
   * when they're stale) */
  int kept = 0;
  for (int i = 0; i < p->nsheets; i++) {
    if (p->sheets[i].job) {
      p->sheets[kept++] = p->sheets[i];
    } else {
      free(p->sheets[i].url);
      free(p->sheets[i].body);
    }
  }
  p->nsheets = kept;
  kept = 0;
  for (int i = 0; i < p->njs; i++) {
    if (p->js[i].job) {
      p->js[kept++] = p->js[i];
    } else {
      free(p->js[i].url);
      free(p->js[i].body);
    }
  }
  p->njs = kept;
  if (!p->cur.url) {
    return p->want ? fetch(p, p->want, p->want_push, 0) : -1;
  }
  char *url = strdup(p->cur.url);
  if (!url) {
    return -1;
  }
  int rc = fetch(p, url, 0, 0);
  free(url);
  return rc;
}

/* s (a stop from either stack) shown: its bytes if kept, else fetched */
static void go_to(CTUI_WM_PAGE *p, CTUI_WM_PAGE_STOP *s) {
  ctui_wm_page_stop(p);
  p->shows_blocked = 0;
  p->err[0] = '\0';
  p->source = 0;
  if (s->body || (p->cur.url && same_doc(s->url, p->cur.url) && p->cur.body)) {
    if (!s->body) {
      /* a place in the same page: its bytes are the shown ones */
      s->body = p->cur.body;
      s->len = p->cur.len;
      memcpy(s->type, p->cur.type, sizeof s->type);
      p->cur.body = NULL;
    }
    stop_free(&p->cur);
    p->cur = *s;
    memset(s, 0, sizeof *s);
    ctui_wm_page_parse_cur(p, p->cur.top, p->cur.sel);
    return;
  }
  /* dropped: fetched again, the place put back when it comes */
  stop_free(&p->cur);
  p->cur = *s;
  memset(s, 0, sizeof *s);
  char *url = strdup(p->cur.url);
  if (url) {
    fetch(p, url, 0, 1);
    free(url);
  }
}

static int step(CTUI_WM_PAGE *p, CTUI_WM_PAGE_STOP *from, int *nfrom,
                CTUI_WM_PAGE_STOP **to, int *nto, int *capto) {
  if (*nfrom == 0) {
    return 0;
  }
  CTUI_WM_PAGE_STOP here;
  leave(p, &here);
  if (here.url && push(to, nto, capto, &here) != 0) {
    stop_free(&here);
  }
  CTUI_WM_PAGE_STOP s = from[--*nfrom];
  /* the same document on both sides: its bytes go along */
  if (!s.body && *nto && same_doc(s.url, (*to)[*nto - 1].url) &&
      (*to)[*nto - 1].body) {
    CTUI_WM_PAGE_STOP *t = &(*to)[*nto - 1];
    s.body = malloc(t->len ? t->len : 1);
    if (s.body) {
      memcpy(s.body, t->body, t->len);
      s.len = t->len;
      memcpy(s.type, t->type, sizeof s.type);
    }
  }
  go_to(p, &s);
  stop_free(&s);
  trim(p);
  return 1;
}

int ctui_wm_page_go(CTUI_WM_PAGE *p, int delta) {
  CTUI_WM_PAGE_STOP *from = delta < 0 ? p->back : p->fwd;
  int *nfrom = delta < 0 ? &p->nback : &p->nfwd;
  CTUI_WM_PAGE_STOP **to = delta < 0 ? &p->fwd : &p->back;
  int *nto = delta < 0 ? &p->nfwd : &p->nback;
  int *capto = delta < 0 ? &p->capfwd : &p->capback;
  int n = delta < 0 ? -delta : delta;
  if (n == 0 || n > *nfrom) {
    return 0;
  }
  /* those passed over go to the other side, nearest last (on top) */
  CTUI_WM_PAGE_STOP here;
  leave(p, &here);
  if (here.url && push(to, nto, capto, &here) != 0) {
    stop_free(&here);
  }
  for (int i = 1; i < n; i++) {
    CTUI_WM_PAGE_STOP s = from[--*nfrom];
    if (push(to, nto, capto, &s) != 0) {
      stop_free(&s);
    }
  }
  CTUI_WM_PAGE_STOP s = from[--*nfrom];
  go_to(p, &s);
  stop_free(&s);
  trim(p);
  return 1;
}

int ctui_wm_page_history_add(CTUI_WM_PAGE *p, int fwd, const char *url,
                             const char *title, int top, int sel) {
  CTUI_WM_PAGE_STOP s = {.url = strdup(url), .top = top, .sel = sel};
  if (!s.url) {
    return -1;
  }
  snprintf(s.title, sizeof s.title, "%s", title ? title : "");
  if (fwd ? push(&p->fwd, &p->nfwd, &p->capfwd, &s)
          : push(&p->back, &p->nback, &p->capback, &s)) {
    free(s.url);
    return -1;
  }
  return 0;
}

int ctui_wm_page_resume(CTUI_WM_PAGE *p, const char *url, int top, int sel) {
  CTUI_WM_PAGE_STOP s = {.url = strdup(url), .top = top, .sel = sel};
  if (!s.url) {
    return -1;
  }
  p->refreshes = 0;
  go_to(p, &s);
  stop_free(&s);
  return 0;
}

int ctui_wm_page_back(CTUI_WM_PAGE *p) {
  return step(p, p->back, &p->nback, &p->fwd, &p->nfwd, &p->capfwd);
}

int ctui_wm_page_forward(CTUI_WM_PAGE *p) {
  return step(p, p->fwd, &p->nfwd, &p->back, &p->nback, &p->capback);
}

int ctui_wm_page_show_html(CTUI_WM_PAGE *p, const char *url, const char *html) {
  return ctui_wm_page_show(p, url, html, strlen(html),
                           "text/html; charset=utf-8");
}

int ctui_wm_page_show(CTUI_WM_PAGE *p, const char *url, const char *body,
                      size_t len, const char *type) {
  char *u = strdup(url), *b = malloc(len + 1);
  if (b) {
    memcpy(b, body, len);
    b[len] = '\0';
  }
  if (!u || !b) {
    free(u);
    free(b);
    return -1;
  }
  ctui_wm_page_stop(p);
  if (p->cur.url) {
    CTUI_WM_PAGE_STOP here;
    leave(p, &here);
    if (push(&p->back, &p->nback, &p->capback, &here) != 0) {
      stop_free(&here);
    }
    stack_clear(p->fwd, &p->nfwd);
  }
  stop_free(&p->cur);
  p->cur.url = u;
  p->cur.body = b;
  p->cur.len = len;
  snprintf(p->cur.type, sizeof p->cur.type, "%s", type);
  p->source = 0;
  p->err[0] = '\0';
  trim(p);
  ctui_wm_page_parse_cur(p, -1, -1);
  return 0;
}

void ctui_wm_page_set_source(CTUI_WM_PAGE *p, int on) {
  p->source = on != 0;
  if (p->cur.body) {
    ctui_wm_page_parse_cur(p, -1, -1);
  }
}

void ctui_wm_page_set_reader(CTUI_WM_PAGE *p, int on) {
  p->reader = on != 0;
  if (p->cur.body) {
    ctui_wm_page_parse_cur(p, -1, -1);
  }
}

int ctui_wm_page_loading(const CTUI_WM_PAGE *p, long long *got,
                         long long *total) {
  int n = 0;
  *got = *total = 0;
  int ns = p->nsheets, np = p->npics;
  for (int i = -1; i < ns + np + p->njs; i++) {
    const CTUI_WM_PAGE_SHEET *h = i < 0          ? NULL
                                  : i < ns       ? &p->sheets[i]
                                  : i >= ns + np ? &p->js[i - ns - np]
                                                 : NULL;
    unsigned id = i < 0 ? p->job
                  : h   ? (h->used == p->shows ? h->job : 0)
                  : p->pics[i - ns].used == p->shows ? p->pics[i - ns].job
                                                     : 0;
    long long g, t;
    n += id != 0;
    /* a result waiting to be taken has no progress, but is still awaited */
    if (id && ctui_wm_fetch_progress(p->fx, id, &g, &t)) {
      *got += g;
      *total += t > 0 ? t : g;
    }
  }
  return n + ctui_wm_page_requests_running(p);
}

int ctui_wm_page_take(CTUI_WM_PAGE *p, CTUI_WM_FETCHED *r) {
  if (ctui_wm_page_sheet_take(p, r) || ctui_wm_page_pic_take(p, r) ||
      ctui_wm_page_script_take(p, r) || ctui_wm_page_request_take(p, r)) {
    return 1;
  }
  if (!p->job || r->id != p->job) {
    return 0;
  }
  p->job = 0;
  ctui_wm_page_req_done(p, r);
  char *want = p->want;
  p->want = NULL;
  if (r->blocked) {
    /* stopped at a redirect the lists block: that hop's blocked page */
    char from[4096];
    snprintf(from, sizeof from, "%.*s", (int)ctui_wm_page_no_frag(want), want);
    show_blocked(p, r->blocked, from, r->blocked_why, p->want_push);
    ctui_wm_fetched_free(r);
    free(want);
    return 1;
  }
  if (r->status != 200 || !r->body) {
    if (r->status) {
      snprintf(p->err, sizeof p->err, "%s: HTTP %d", want, r->status);
    } else {
      snprintf(p->err, sizeof p->err, "%s: %s", want,
               r->err[0] ? r->err : "failed");
    }
    ctui_wm_page_msg(p, CTUI_WM_PAGE_ERROR, "%s", p->err);
    ctui_wm_fetched_free(r);
    free(want);
    return 1;
  }
  if (p->want_src) {
    /* the app's page: made from what came, shown under the URL asked for */
    CTUI_BUF html = {0};
    char doc[4096];
    snprintf(doc, sizeof doc, "%.*s", (int)ctui_wm_page_no_frag(want), want);
    int rc = p->src->convert(p->src->ctx, doc, r->body, r->len, r->type, &html,
                             p->err, sizeof p->err);
    if (rc < 0 || (rc == 0 && !html.s)) {
      if (!p->err[0]) {
        snprintf(p->err, sizeof p->err, "%s: nothing to show", want);
      }
      free(html.s);
      ctui_wm_fetched_free(r);
      free(want);
      return 1;
    }
    if (rc == 0) {
      free(r->body);
      r->body = html.s;
      r->len = html.len;
      snprintf(r->type, sizeof r->type, "text/html; charset=utf-8");
    }
    free(r->url);
    r->url = NULL;
  }
  const char *type = r->type;
  if (type[0] && !ctui_wm_page_type_is(type, "text/html") &&
      !ctui_wm_page_type_is(type, "application/xhtml+xml") &&
      strncasecmp(type, "text/", 5)) {
    /* an image, a PDF, a feed: not ours to show */
    snprintf(p->err, sizeof p->err, "%.60s: not a page (o opens it)", type);
    snprintf(p->outside, sizeof p->outside, "%s", want);
    ctui_wm_fetched_free(r);
    free(want);
    return 1;
  }
  /* the URL shown: where redirects led, the fragment asked for kept */
  char url[4096];
  const char *frag = frag_of(want);
  if (r->url) {
    snprintf(url, sizeof url, "%.*s%s%s", (int)ctui_wm_page_no_frag(r->url),
             r->url, frag ? "#" : "", frag ? frag : "");
  } else {
    snprintf(url, sizeof url, "%s", want);
  }
  int keep_place = !p->want_push && p->cur.url && same_doc(p->cur.url, url);
  int top = keep_place ? (p->cur.body ? p->view.top : p->cur.top) : -1;
  int sel = keep_place ? (p->cur.body ? p->view.sel : p->cur.sel) : -1;
  if (p->want_push && p->cur.url) {
    CTUI_WM_PAGE_STOP here;
    leave(p, &here);
    if (push(&p->back, &p->nback, &p->capback, &here) != 0) {
      stop_free(&here);
    }
    stack_clear(p->fwd, &p->nfwd);
  }
  visit(p, want);
  visit(p, url);
  stop_free(&p->cur);
  p->shows_blocked = 0;
  p->cur.url = strdup(url);
  p->cur.body = r->body;
  p->cur.len = r->len;
  snprintf(p->cur.type, sizeof p->cur.type, "%s", r->type);
  r->body = NULL;
  ctui_wm_fetched_free(r);
  free(want);
  if (!p->cur.url) {
    stop_free(&p->cur);
    snprintf(p->err, sizeof p->err, "out of memory");
    return 1;
  }
  trim(p);
  if (ctui_wm_page_parse_cur(p, top, sel)) {
    /* moved by a meta refresh: that page instead, in this one's place */
    p->refreshes++;
    char next[sizeof p->outside];
    memcpy(next, p->outside, sizeof next);
    if (ctui_wm_page_may_fetch(p, next)) {
      fetch(p, next, 0, 1);
    }
  }
  return 1;
}

int ctui_wm_page_resolve(const CTUI_WM_PAGE *p, const char *ref, char *out,
                         size_t cap) {
  const char *base = p->base[0] ? p->base : p->cur.url;
  if (ref[0] == '#' && p->cur.url) {
    /* a fragment belongs to the page, whatever <base> says */
    base = p->cur.url;
  }
  if (!base) {
    return ctui_wm_url_has_scheme(ref) &&
                   snprintf(out, cap, "%s", ref) < (int)cap
               ? 0
               : -1;
  }
  return ctui_wm_url_join(base, ref, out, cap);
}

int ctui_wm_page_link(const CTUI_WM_PAGE *p, char *out, size_t cap) {
  const char *l = ctui_wm_markup_view_link(&p->view);
  if (l) {
    return ctui_wm_page_resolve(p, l, out, cap);
  }
  const char *u = p->cur.url ? p->cur.url : p->want;
  return u && snprintf(out, cap, "%s", u) < (int)cap ? 0 : -1;
}

int ctui_wm_page_follow(CTUI_WM_PAGE *p) {
  /* a click on its element first: a listener can keep it from happening */
  int node =
      p->view.sel >= 0
          ? ctui_wm_markup_link_node(p->view.doc, &p->view.lines, p->view.sel)
          : -1;
  if (node >= 0 && !ctui_wm_page_fire(p, "click", node, NULL)) {
    return CTUI_WM_PAGE_DONE;
  }
  int what = ctui_wm_page_control(p, p->view.sel);
  if (what != CTUI_WM_PAGE_NONE) {
    return what;
  }
  const char *l = ctui_wm_markup_view_link(&p->view);
  const char *t = ctui_wm_markup_view_link_target(&p->view, p->view.sel);
  t = t ? t : p->target;
  /* a link aimed at another frame: the app's, if it takes it */
  if (l && p->aim && t[0] && strcasecmp(t, "_self") && l[0] != '#' &&
      ctui_wm_page_resolve(p, l, p->outside, sizeof p->outside) == 0 &&
      ctui_wm_page_may_fetch(p, p->outside) &&
      p->aim(p->aim_ctx, p->outside, t)) {
    return CTUI_WM_PAGE_DONE;
  }
  return ctui_wm_page_follow_url(p, l);
}

/* what a control did (CTUI_WM_MARKUP_DO_*) made the page's */
static int control_did(CTUI_WM_PAGE *p, int what, CTUI_WM_MARKUP_DID *did) {
  int r = CTUI_WM_PAGE_DONE;
  if (what == CTUI_WM_MARKUP_DO_GET || what == CTUI_WM_MARKUP_DO_POST) {
    /* the form's listeners can keep it from being sent (what was typed
     * stays) */
    const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
    int form = d ? ctui_wm_markup_form_of(d, did->node) : -1;
    if (form >= 0 && !ctui_wm_page_fire(p, "submit", form, NULL)) {
      what = CTUI_WM_MARKUP_DO_CHANGED;
    }
  }
  switch (what) {
  case CTUI_WM_MARKUP_DO_CHANGED:
    /* parsed again where it is: the same view, the same link selected */
    ctui_wm_page_restyle(p);
    break;
  case CTUI_WM_MARKUP_DO_TEXT:
    p->field = did->node;
    r = CTUI_WM_PAGE_FIELD;
    break;
  case CTUI_WM_MARKUP_DO_GET:
    ctui_wm_page_msg(p, CTUI_WM_PAGE_INFO, "form sent: %s", did->url.s);
    r = ctui_wm_page_follow_url(p, did->url.s);
    break;
  case CTUI_WM_MARKUP_DO_POST:
    /* the app's to send (or ask about first) */
    ctui_wm_page_post_drop(p);
    if (ctui_wm_page_resolve(p, did->url.s, p->outside, sizeof p->outside) !=
            0 ||
        !is_web(p->outside)) {
      ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "a form sent to %s: not sent",
                       did->url.s);
      break;
    }
    if (ctui_wm_page_post_set(p, p->outside, did->type,
                              did->body.s ? did->body.s : "",
                              did->body.s ? did->body.len : 0) == 0) {
      r = CTUI_WM_PAGE_POST;
    }
    break;
  default: /* nothing; a select's menu is the app's to show */
    break;
  }
  free(did->url.s);
  free(did->body.s);
  return r;
}

int ctui_wm_page_control(CTUI_WM_PAGE *p, int link) {
  const CTUI_WM_MARKUP *m = p->view.doc;
  if (!m || ctui_wm_markup_control(m, link) < 0) {
    return CTUI_WM_PAGE_NONE;
  }
  CTUI_WM_MARKUP_DID did = {0};
  /* one that does nothing still isn't a link to follow: DONE */
  return control_did(p, ctui_wm_markup_control_do(m, link, &p->form, &did),
                     &did);
}

int ctui_wm_page_field_text(CTUI_WM_PAGE *p, const char *text) {
  const CTUI_WM_MARKUP *m = p->view.doc;
  if (!m || p->field < 0) {
    return CTUI_WM_PAGE_NONE;
  }
  CTUI_WM_MARKUP_DID did = {0};
  int node = p->field;
  int what = ctui_wm_markup_control_text(m, node, text, &p->form, &did);
  p->field = -1;
  if (what != CTUI_WM_MARKUP_DO_NONE) {
    ctui_wm_page_fire(p, "input", node, NULL);
    ctui_wm_page_fire(p, "change", node, NULL);
  }
  return control_did(p, what, &did);
}

int ctui_wm_page_pick(CTUI_WM_PAGE *p, int link, int item) {
  const CTUI_WM_MARKUP *m = p->view.doc;
  if (!m || ctui_wm_markup_control_pick(m, link, item, &p->form) !=
                CTUI_WM_MARKUP_DO_CHANGED) {
    return CTUI_WM_PAGE_NONE;
  }
  p->view.sel = link;
  ctui_wm_page_restyle(p);
  return CTUI_WM_PAGE_DONE;
}

int ctui_wm_page_edit(CTUI_WM_PAGE *p, int op, int node, const char *name,
                      const char *value) {
  const CTUI_WM_DOM *d = p->view.doc ? ctui_wm_markup_dom(p->view.doc) : NULL;
  if (!d || p->source ||
      ctui_wm_markup_state_edit(&p->form, d, op, node, name, value) != 0) {
    return -1;
  }
  ctui_wm_page_restyle(p);
  return 0;
}

void ctui_wm_page_restyle(CTUI_WM_PAGE *p) { p->restyle = p->cur.body != NULL; }

int ctui_wm_page_settle(CTUI_WM_PAGE *p) {
  if (!p->restyle) {
    return 0;
  }
  int anchor = p->restyle == 2;
  p->restyle = 0;
  int top = anchor ? -1 : p->view.top, sel = anchor ? -1 : p->view.sel;
  long long t0 = ctui_wm_page_now_ms();
  if (restyle_tree(p, top, sel)) {
    p->styled_ms = ctui_wm_page_now_ms() - t0;
  } else {
    int refreshes = p->refreshes;
    ctui_wm_page_parse_cur(p, top, sel);
    p->refreshes = refreshes;
  }
  if (p->focus_set) {
    /* a script's focus(): its element's control selected (the index
     * kept above is another's once the tree changed round it) */
    p->focus_set = 0;
    const CTUI_WM_DOM *d = p->view.doc ? ctui_wm_markup_dom(p->view.doc) : NULL;
    int node = d && p->focus.node >= 0 ? ctui_wm_dom_deref(d, p->focus) : -1;
    if (node > 0) {
      ctui_wm_markup_view_focus(&p->view, node);
    }
  }
  return 1;
}

int ctui_wm_page_follow_url(CTUI_WM_PAGE *p, const char *l) {
  if (!l) {
    return CTUI_WM_PAGE_NONE;
  }
  if (ctui_wm_page_resolve(p, l, p->outside, sizeof p->outside) != 0) {
    snprintf(p->outside, sizeof p->outside, "%s", l);
    return CTUI_WM_PAGE_OUTSIDE;
  }
  if (is_file(p->outside) && !ctui_wm_page_may_fetch(p, p->outside)) {
    /* a web page's link to a file here: not followed, as browsers don't */
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "a link to %.200s: not followed",
                     p->outside);
    return CTUI_WM_PAGE_OUTSIDE;
  }
  if (ctui_wm_page_open(p, p->outside) == 0) {
    return CTUI_WM_PAGE_DONE;
  }
  return CTUI_WM_PAGE_OUTSIDE;
}

static int is_backspace(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  return kp->type == CTUI_KEY_CHAR && (kp->ch == 0x7F || kp->ch == 0x08) &&
         !(kp->mods & CTUI_MOD_ALT);
}

static int key_in(CTUI_WM_PAGE *p, const CTUI_KEYPRESS_EVENT_DATA *kp);

int ctui_wm_page_key(CTUI_WM_PAGE *p, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  ctui_wm_page_input(p, kp->mods, -1, -1, 0);
  int r = key_in(p, kp);
  ctui_wm_page_input(p, 0, -1, -1, 0);
  return r;
}

static int key_in(CTUI_WM_PAGE *p, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int alt = (kp->mods & CTUI_MOD_ALT) != 0;
  if (is_backspace(kp) || (alt && kp->type == CTUI_KEY_LEFT)) {
    if (p->job && !p->cur.url) {
      ctui_wm_page_stop(p);
      return CTUI_WM_PAGE_START;
    }
    return ctui_wm_page_back(p) ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_START;
  }
  if (alt && kp->type == CTUI_KEY_RIGHT) {
    ctui_wm_page_forward(p);
    return CTUI_WM_PAGE_DONE;
  }
  if (kp->type == CTUI_KEY_F5 ||
      (kp->type == CTUI_KEY_CHAR && (kp->mods & CTUI_MOD_CTRL) &&
       (kp->ch == 'r' || kp->ch == 'R' || kp->ch == 0x12))) {
    ctui_wm_page_reload(p);
    return CTUI_WM_PAGE_DONE;
  }
  long long got, total;
  if (kp->type == CTUI_KEY_ESC && ctui_wm_page_loading(p, &got, &total)) {
    ctui_wm_page_stop_all(p);
    return CTUI_WM_PAGE_DONE;
  }
  if (kp->type == CTUI_KEY_ENTER && !kp->mods) {
    return ctui_wm_page_follow(p);
  }
  if (alt || (kp->mods & CTUI_MOD_CTRL)) {
    return CTUI_WM_PAGE_NONE;
  }
  int r = ctui_wm_markup_view_key(&p->view, kp) ? CTUI_WM_PAGE_DONE
                                                : CTUI_WM_PAGE_NONE;
  ctui_wm_page_focus_moved(p);
  return r;
}

static int mouse_in(CTUI_WM_PAGE *p, const CTUI_WIDGET *self,
                    const CTUI_MOUSE_EVENT_DATA *m);

int ctui_wm_page_mouse(CTUI_WM_PAGE *p, const CTUI_WIDGET *self,
                       const CTUI_MOUSE_EVENT_DATA *m) {
  /* where in the page: its cells, its first line at the top */
  ctui_wm_page_input(p, m->mods, m->col - self->x,
                     m->row - self->y + p->view.top, m->button);
  int r = mouse_in(p, self, m);
  ctui_wm_page_input(p, 0, -1, -1, 0);
  return r;
}

static int mouse_in(CTUI_WM_PAGE *p, const CTUI_WIDGET *self,
                    const CTUI_MOUSE_EVENT_DATA *m) {
  int r = ctui_wm_markup_view_mouse(&p->view, self, m);
  if (r == 2) {
    ctui_wm_page_focus_moved(p);
    return ctui_wm_page_follow(p);
  }
  if (!r && m->action == CTUI_MOUSE_PRESS && m->button == 0) {
    /* a click on what isn't a link: its element hears it */
    int node = ctui_wm_page_node_at(p, self, m->row, m->col);
    if (node >= 0 && !ctui_wm_page_fire(p, "click", node, NULL)) {
      return CTUI_WM_PAGE_DONE;
    }
    if (p->restyle) {
      return CTUI_WM_PAGE_DONE; /* a listener changed the page: drawn */
    }
  }
  return r ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_NONE;
}
