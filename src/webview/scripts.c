/* A shown page's scripts (scripts.h): the host's table (plugin.h) over
 * the page's tree, its listeners, timers, dialogs and storage. */
#define _POSIX_C_SOURCE 200809L

#include "webview/scripts.h"

#include "base/sha2.h"
#include "markup/css.h"
#include "markup/markup.h"
#include "web/cookies.h"
#include "web/filter.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* a listener of the script's on the tree (its address is the tree's
 * listener's ctx: kept until the scripts close) */
typedef struct {
  CTUI_WM_SCRIPTS *s;
  int cookie;
  CTUI_WM_DOM_REF at;
  char type[16];
  int dead;
} EAR;

typedef struct {
  int id, cookie, repeat, ms;
  long long due;
} TIMER;

/* a request of theirs on its way (the page's: ctui_wm_page_request()) */
typedef struct {
  unsigned id;
  int cookie;
  char *url; /* as sent, absolute */
} ASK;

/* a <script src> their code put into the document (h_load()), its file
 * on its way */
typedef struct {
  CTUI_WM_DOM_REF at;
  int cookie;
  char *url; /* absolute */
} LOAD;

/* the most requests of a page's on their way at once */
#define ASKS_MAX 16
/* the longest a synchronous request holds the app */
#define SYNC_MAX_MS 10000

struct CTUI_WM_SCRIPTS {
  CTUI_WM_PAGE *p;
  unsigned tree; /* p->trees when opened */
  const CTUI_WM_SCRIPT_OPS *ops;
  CTUI_WM_SCRIPT *eng;
  CTUI_WM_SCRIPT_UI ui;
  char origin[256];
  EAR **ears;
  int nears, capears;
  TIMER *timers;
  int ntimers, captimers, next_id;
  /* their code running (a dialog waits inside it: the app's loop runs
   * meanwhile, and may close them), and closed meanwhile: freed once it
   * returns */
  int busy, closed;
  /* the document's own scripts (run_page()), in order, the next at at: a
   * linked one still coming holds the rest back (waiting); running:
   * until the last has run and load been told */
  CTUI_WM_DOM_REF *queue;
  int nqueue, at, running, waiting;
  CTUI_WM_DOM_REF current; /* the <script> running (node -1: none) */
  int (*linked)(const char *page, const char *src);
  ASK *asks;
  int nasks, capasks;
  int hearing; /* the user's event being heard (heard()): copying may */
  /* run, refused (counts()); the linked ones' bytes run so far */
  int ran, refused;
  size_t linked_bytes;
  int pushed; /* history entries Back goes through (h_history()) */
  /* the scripts their code put in, in the order it did; one's file is
   * in already (next_ms() says now) */
  LOAD *loads;
  int nloads, caploads, load_ready;
};

static void really_close(CTUI_WM_SCRIPTS *s);

/* around a call into the engine */
static void busy(CTUI_WM_SCRIPTS *s) { s->busy++; }
/* 1 if s went (closed while it ran) */
static int done(CTUI_WM_SCRIPTS *s) {
  if (--s->busy == 0 && s->closed) {
    really_close(s);
    return 1;
  }
  return 0;
}

static long long now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* the tree the scripts were given, NULL once it's gone */
static CTUI_WM_DOM *dom(const CTUI_WM_SCRIPTS *s) {
  return s->p->trees == s->tree ? ctui_wm_markup_dom_edit(s->p->view.doc)
                                : NULL;
}

static CTUI_WM_SCRIPT_NODE pack(const CTUI_WM_DOM *d, int node) {
  if (!d || node < 0) {
    return 0;
  }
  CTUI_WM_DOM_REF r = ctui_wm_dom_ref(d, node);
  return (CTUI_WM_SCRIPT_NODE)r.gen << 32 | (uint32_t)(node + 1);
}

/* the node h names, -1 gone */
static int unpack(const CTUI_WM_DOM *d, CTUI_WM_SCRIPT_NODE h) {
  if (!d || !h) {
    return -1;
  }
  CTUI_WM_DOM_REF r = {.node = (int32_t)(uint32_t)h - 1,
                       .gen = (uint32_t)(h >> 32)};
  return ctui_wm_dom_deref(d, r);
}

#define S ((CTUI_WM_SCRIPTS *)ctx)

/* --- the tree --- */

static CTUI_WM_SCRIPT_NODE h_document(void *ctx) { return pack(dom(S), 0); }

static int h_kind(void *ctx, CTUI_WM_SCRIPT_NODE h) {
  const CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  if (n < 0) {
    return CTUI_WM_SCRIPT_GONE;
  }
  switch (d->nodes[n].type) {
  case CTUI_WM_DOM_ELEM:
    return CTUI_WM_SCRIPT_ELEMENT;
  case CTUI_WM_DOM_TEXT:
    return CTUI_WM_SCRIPT_TEXT;
  case CTUI_WM_DOM_DOC:
    return CTUI_WM_SCRIPT_DOCUMENT;
  default:
    return CTUI_WM_SCRIPT_GONE;
  }
}

static char *h_name(void *ctx, CTUI_WM_SCRIPT_NODE h) {
  const CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  return n >= 0 ? strdup(ctui_wm_dom_name(d, n)) : NULL;
}

static CTUI_WM_SCRIPT_NODE h_by_id(void *ctx, const char *id) {
  const CTUI_WM_DOM *d = dom(S);
  for (int e = 0; d && (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0;) {
    const char *v = d->nodes[e].type == CTUI_WM_DOM_ELEM
                        ? ctui_wm_dom_attr(d, e, "id")
                        : NULL;
    if (v && !strcmp(v, id)) {
      return pack(d, e);
    }
  }
  return 0;
}

static int h_query(void *ctx, CTUI_WM_SCRIPT_NODE root, const char *sel,
                   CTUI_WM_SCRIPT_NODE *out, int cap) {
  const CTUI_WM_DOM *d = dom(S);
  int r = unpack(d, root);
  char err[128];
  CTUI_WM_CSS_SEL *cs =
      r >= 0 ? ctui_wm_css_sel_parse(sel, err, sizeof err) : NULL;
  if (!cs) {
    return r >= 0 ? -1 : 0;
  }
  int *m = NULL;
  int n = ctui_wm_css_select(cs, d, r, &m);
  ctui_wm_css_sel_free(cs);
  int k = 0;
  /* below root: not root itself */
  for (int i = 0; i < n && k < cap; i++) {
    if (m[i] != r) {
      out[k++] = pack(d, m[i]);
    }
  }
  free(m);
  return n < 0 ? 0 : k;
}

static CTUI_WM_SCRIPT_NODE h_rel(void *ctx, CTUI_WM_SCRIPT_NODE h, int which) {
  const CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  if (n < 0) {
    return 0;
  }
  const CTUI_WM_DOM_NODE *x = &d->nodes[n];
  switch (which) {
  case CTUI_WM_SCRIPT_PARENT:
    return pack(d, x->parent);
  case CTUI_WM_SCRIPT_FIRST:
    return pack(d, x->first);
  case CTUI_WM_SCRIPT_LAST:
    return pack(d, x->last);
  case CTUI_WM_SCRIPT_NEXT:
    return pack(d, x->next);
  case CTUI_WM_SCRIPT_PREV:
    return pack(d, x->prev);
  default:
    return 0;
  }
}

static char *h_attr(void *ctx, CTUI_WM_SCRIPT_NODE h, const char *name) {
  const CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  const char *v = n >= 0 && d->nodes[n].type == CTUI_WM_DOM_ELEM
                      ? ctui_wm_dom_attr(d, n, name)
                      : NULL;
  return v ? strdup(v) : NULL;
}

static int h_set_attr(void *ctx, CTUI_WM_SCRIPT_NODE h, const char *name,
                      const char *value) {
  CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  if (n < 0 || !*name || strlen(name) >= 64 || strpbrk(name, " \t\n/=>\"'")) {
    return -1;
  }
  return ctui_wm_dom_set_attr(d, n, name, value);
}

static char *h_attr_names(void *ctx, CTUI_WM_SCRIPT_NODE h) {
  const CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  CTUI_BUF b = {0};
  if (n >= 0 && d->nodes[n].type == CTUI_WM_DOM_ELEM) {
    const CTUI_WM_DOM_NODE *x = &d->nodes[n];
    for (uint32_t a = x->attr; a < x->attr + x->nattr; a++) {
      const char *nm = d->pool.s + d->attrs[a].name;
      ctui_buf_add(&b, nm, strlen(nm) + 1);
    }
  }
  ctui_buf_add(&b, "", 1);
  return b.s;
}

static char *h_text(void *ctx, CTUI_WM_SCRIPT_NODE h) {
  const CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  if (n < 0) {
    return NULL;
  }
  CTUI_BUF b = {0};
  ctui_wm_dom_text_content(d, n, &b);
  return b.s ? b.s : strdup("");
}

static int h_set_text(void *ctx, CTUI_WM_SCRIPT_NODE h, const char *text) {
  CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  return n > 0 ? ctui_wm_dom_set_text(d, n, text) : -1;
}

static char *h_html(void *ctx, CTUI_WM_SCRIPT_NODE h) {
  const CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  if (n < 0) {
    return NULL;
  }
  CTUI_BUF b = {0};
  ctui_buf_add(&b, "", 0);
  for (int c = d->nodes[n].first; c >= 0; c = d->nodes[c].next) {
    ctui_wm_dom_html(d, c, &b);
  }
  return b.s ? b.s : strdup("");
}

static int h_set_html(void *ctx, CTUI_WM_SCRIPT_NODE h, const char *html) {
  CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  if (n < 0 || d->nodes[n].type == CTUI_WM_DOM_TEXT || ctui_wm_dom_void(d, n)) {
    return -1;
  }
  CTUI_WM_DOM *f = ctui_wm_dom_parse(html, strlen(html));
  if (!f) {
    return -1;
  }
  while (d->nodes[n].first >= 0) {
    ctui_wm_dom_remove(d, d->nodes[n].first);
  }
  for (int c = f->nodes[0].first; c >= 0; c = f->nodes[c].next) {
    int k = ctui_wm_dom_import(d, f, c);
    if (k >= 0 && ctui_wm_dom_insert(d, k, n, -1) != 0) {
      ctui_wm_dom_remove(d, k);
    }
  }
  ctui_wm_dom_free(f);
  return 0;
}

static CTUI_WM_SCRIPT_NODE h_create(void *ctx, const char *tag) {
  CTUI_WM_DOM *d = dom(S);
  return d ? pack(d, ctui_wm_dom_create(d, tag)) : 0;
}

static CTUI_WM_SCRIPT_NODE h_create_text(void *ctx, const char *text) {
  CTUI_WM_DOM *d = dom(S);
  return d ? pack(d, ctui_wm_dom_create_text(d, text)) : 0;
}

static int h_insert(void *ctx, CTUI_WM_SCRIPT_NODE h,
                    CTUI_WM_SCRIPT_NODE parent, CTUI_WM_SCRIPT_NODE before) {
  CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h), p = unpack(d, parent);
  int b = before ? unpack(d, before) : -1;
  if (n < 0 || p < 0 || (before && b < 0)) {
    return -1;
  }
  return ctui_wm_dom_insert(d, n, p, b);
}

/* taken out, kept: a script can put it back */
static int h_remove(void *ctx, CTUI_WM_SCRIPT_NODE h) {
  CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  return n > 0 ? ctui_wm_dom_detach(d, n) : -1;
}

/* --- events --- */

static void heard(void *ctx, CTUI_WM_DOM *d, CTUI_WM_DOM_EVENT *ev) {
  EAR *e = ctx;
  CTUI_WM_SCRIPTS *s = e->s;
  if (e->dead || !s->eng || dom(s) != d) {
    return;
  }
  if (s->closed) {
    return;
  }
  busy(s);
  /* px as the page's @media are told: a cell 8 x 16 */
  CTUI_WM_SCRIPT_EVENT x = {.type = ev->type,
                            .target = pack(d, ev->target),
                            .current = pack(d, ev->node),
                            .key = ev->key,
                            .mods = ev->mods,
                            .button = ev->button,
                            .x = ev->x >= 0 ? ev->x * 8 : -1,
                            .y = ev->y >= 0 ? ev->y * 16 : -1,
                            .serial = ev->serial};
  s->hearing++;
  int r = s->ops->hear_ev ? s->ops->hear_ev(s->eng, e->cookie, &x)
                          : s->ops->hear(s->eng, e->cookie, ev->type, x.target,
                                         x.current, ev->key);
  s->hearing--;
  if (done(s)) {
    return;
  }
  ev->cancel |= (r & CTUI_WM_SCRIPT_CANCEL) != 0;
  ev->stop |= (r & CTUI_WM_SCRIPT_STOP) != 0;
}

static int h_listen(void *ctx, CTUI_WM_SCRIPT_NODE h, const char *type,
                    int cookie) {
  CTUI_WM_SCRIPTS *s = S;
  CTUI_WM_DOM *d = dom(s);
  int n = unpack(d, h);
  if (n < 0 || strlen(type) >= sizeof((EAR){0}).type) {
    return -1;
  }
  if (s->nears == s->capears) {
    int cap = s->capears ? s->capears * 2 : 16;
    EAR **x = realloc(s->ears, sizeof *x * (size_t)cap);
    if (!x) {
      return -1;
    }
    s->ears = x;
    s->capears = cap;
  }
  EAR *e = calloc(1, sizeof *e);
  if (!e) {
    return -1;
  }
  *e = (EAR){.s = s, .cookie = cookie, .at = ctui_wm_dom_ref(d, n)};
  snprintf(e->type, sizeof e->type, "%s", type);
  if (ctui_wm_dom_listen(d, n, type, heard, e) != 0) {
    free(e);
    return -1;
  }
  s->ears[s->nears++] = e;
  return 0;
}

static void h_unlisten(void *ctx, CTUI_WM_SCRIPT_NODE h, const char *type,
                       int cookie) {
  CTUI_WM_SCRIPTS *s = S;
  CTUI_WM_DOM *d = dom(s);
  int n = unpack(d, h);
  for (int i = 0; n >= 0 && i < s->nears; i++) {
    EAR *e = s->ears[i];
    if (!e->dead && e->cookie == cookie && !strcmp(e->type, type) &&
        ctui_wm_dom_deref(d, e->at) == n) {
      ctui_wm_dom_unlisten(d, n, type, heard, e);
      e->dead = 1;
    }
  }
}

/* --- timers --- */

static int h_set_timer(void *ctx, int ms, int repeat, int cookie) {
  CTUI_WM_SCRIPTS *s = S;
  if (s->ntimers == s->captimers) {
    int cap = s->captimers ? s->captimers * 2 : 8;
    TIMER *t = realloc(s->timers, sizeof *t * (size_t)cap);
    if (!t) {
      return -1;
    }
    s->timers = t;
    s->captimers = cap;
  }
  /* an interval of 0 would spin: browsers clamp nested timers to 4 ms */
  ms = repeat && ms < 4 ? 4 : ms;
  int id = ++s->next_id;
  s->timers[s->ntimers++] = (TIMER){.id = id,
                                    .cookie = cookie,
                                    .repeat = repeat,
                                    .ms = ms,
                                    .due = now_ms() + ms};
  return id;
}

static void h_clear_timer(void *ctx, int id) {
  CTUI_WM_SCRIPTS *s = S;
  for (int i = 0; i < s->ntimers; i++) {
    if (s->timers[i].id == id) {
      s->timers[i] = s->timers[--s->ntimers];
      return;
    }
  }
}

/* --- the user --- */

static void h_alert(void *ctx, const char *msg) {
  if (S->ui.alert) {
    S->ui.alert(S->ui.ctx, msg);
  }
}

static int h_confirm(void *ctx, const char *msg) {
  return S->ui.confirm ? S->ui.confirm(S->ui.ctx, msg) : 0;
}

static char *h_prompt(void *ctx, const char *msg, const char *def) {
  return S->ui.prompt ? S->ui.prompt(S->ui.ctx, msg, def) : NULL;
}

static void h_log(void *ctx, int level, const char *msg) {
  ctui_wm_page_msg(S->p,
                   level == CTUI_WM_SCRIPT_ERROR  ? CTUI_WM_PAGE_ERROR
                   : level == CTUI_WM_SCRIPT_WARN ? CTUI_WM_PAGE_WARN
                                                  : CTUI_WM_PAGE_INFO,
                   "script: %s", msg);
}

static CTUI_WM_SCRIPT_NODE h_current(void *ctx) {
  const CTUI_WM_DOM *d = dom(S);
  return S->current.node >= 0 && d ? pack(d, ctui_wm_dom_deref(d, S->current))
                                   : 0;
}

static char *h_address(void *ctx) {
  return S->p->cur.url ? strdup(S->p->cur.url) : NULL;
}

static void h_go(void *ctx, const char *url) {
  char abs[4096];
  if (S->ui.go && ctui_wm_page_resolve(S->p, url, abs, sizeof abs) == 0) {
    ctui_wm_page_msg(S->p, CTUI_WM_PAGE_INFO, "script opens %.200s", abs);
    S->ui.go(S->ui.ctx, abs);
  }
}

static void h_open(void *ctx, const char *url) {
  if (!S->ui.open) {
    h_go(ctx, url);
    return;
  }
  char abs[4096];
  if (!S->hearing) {
    ctui_wm_page_msg(S->p, CTUI_WM_PAGE_WARN,
                     "window.open refused: %.200s (a pop-up: only while a "
                     "click or key of the user's is heard)",
                     url);
  } else if (ctui_wm_page_resolve(S->p, url, abs, sizeof abs) == 0) {
    ctui_wm_page_msg(S->p, CTUI_WM_PAGE_INFO,
                     "script opens %.200s in a new "
                     "window",
                     abs);
    S->ui.open(S->ui.ctx, abs);
  }
}

/* --- the network (js-subset j1b): the page's own site only --- */

static int web(const char *url) {
  return !strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7);
}

/* url is on the page's own site (cookies.h's notion of one) */
static int same_site(const CTUI_WM_SCRIPTS *s, const char *url) {
  char a[128], b[128];
  const char *page = s->p->cur.url;
  return page && web(page) && web(url) &&
         ctui_wm_cookies_url_site(page, a, sizeof a) == 0 &&
         ctui_wm_cookies_url_site(url, b, sizeof b) == 0 && !strcmp(a, b);
}

/* a header a script may not set (the fetch standard's forbidden ones:
 * the browser's own, or the user's) */
static int forbidden(const char *name, size_t n) {
  static const char *const NO[] = {"accept-charset", "accept-encoding",
                                   "connection",     "content-length",
                                   "cookie",         "cookie2",
                                   "date",           "dnt",
                                   "expect",         "host",
                                   "keep-alive",     "origin",
                                   "referer",        "te",
                                   "trailer",        "transfer-encoding",
                                   "upgrade",        "via",
                                   "user-agent",     NULL};
  for (int i = 0; NO[i]; i++) {
    if (strlen(NO[i]) == n && !strncasecmp(name, NO[i], n)) {
      return 1;
    }
  }
  return (n >= 6 && !strncasecmp(name, "proxy-", 6)) ||
         (n >= 4 && !strncasecmp(name, "sec-", 4));
}

/* a method that's a token, GET when none; its upper case into out: 0,
 * or -1 (not one, or one never sent: CONNECT, TRACE, TRACK) */
static int method_of(const char *m, char *out, size_t cap) {
  m = m && *m ? m : "GET";
  size_t n = strlen(m);
  if (n >= cap) {
    return -1;
  }
  for (size_t i = 0; i <= n; i++) {
    char c = m[i];
    if (i < n && !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   c == '-' || c == '_')) {
      return -1;
    }
    out[i] = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
  }
  return strcmp(out, "CONNECT") && strcmp(out, "TRACE") && strcmp(out, "TRACK")
             ? 0
             : -1;
}

static int h_request(void *ctx, const char *method, const char *url,
                     const char *headers, const char *body, size_t n,
                     int cookie) {
  CTUI_WM_SCRIPTS *s = S;
  char abs[4096], m[16];
  if (!dom(s) || s->closed) {
    return -1;
  }
  if (ctui_wm_page_resolve(s->p, url, abs, sizeof abs) != 0 ||
      !same_site(s, abs)) {
    ctui_wm_page_msg(s->p, CTUI_WM_PAGE_WARN,
                     "request %.200s: refused (only the page's own site "
                     "is asked)",
                     url);
    return -1;
  }
  char why[160];
  /* blocked, but a stand-in answers it (noop.txt, noop.json): the script
   * hears "200, empty" rather than a failure it may not expect */
  const char *standin = ctui_wm_filter_redirect(
      ctui_wm_filter_app(s->p->filters), abs, s->p->cur.url, CTUI_WM_FILTER_XHR,
      why, sizeof why);
  const char *sbody, *stype;
  size_t slen;
  if (standin && ctui_wm_filter_resource(standin, &sbody, &slen, &stype) != 0) {
    standin = NULL;
  }
  if (!standin && ctui_wm_filter_match(ctui_wm_filter_app(s->p->filters), abs,
                                       s->p->cur.url, CTUI_WM_FILTER_XHR, why,
                                       sizeof why)) {
    ctui_wm_page_msg(s->p, CTUI_WM_PAGE_WARN,
                     "request %.200s: refused (filter %s)", abs, why);
    ctui_wm_page_blocked_req(s->p, 'x', abs, why);
    return -1;
  }
  if (method_of(method, m, sizeof m) != 0 || s->nasks >= ASKS_MAX) {
    ctui_wm_page_msg(
        s->p, CTUI_WM_PAGE_WARN, "request %.200s: refused (%s)", url,
        s->nasks >= ASKS_MAX ? "too many at once" : "not a method sent");
    return -1;
  }
  /* its headers: the forbidden ones and a broken line left out, the
   * type as the request's own */
  char *copy = strdup(headers ? headers : "");
  const char *lines[33];
  const char *type = NULL;
  int nl = 0;
  for (char *l = copy, *e; l && *l && nl < 32; l = e ? e + 1 : NULL) {
    e = strchr(l, '\n');
    if (e) {
      *e = '\0';
    }
    const char *colon = strchr(l, ':');
    if (!colon || colon == l || strchr(l, '\r') ||
        forbidden(l, (size_t)(colon - l))) {
      continue;
    }
    if (colon - l == 12 && !strncasecmp(l, "content-type", 12)) {
      type = colon + 1 + strspn(colon + 1, " \t");
      continue;
    }
    lines[nl++] = l;
  }
  lines[nl] = NULL;
  int has_body = body && strcmp(m, "GET") && strcmp(m, "HEAD");
  CTUI_WM_HTTP_REQ req = {
      .method = m,
      .url = abs,
      .content_type =
          has_body ? (type ? type : "text/plain;charset=UTF-8") : NULL,
      .body = has_body ? body : NULL,
      .body_len = has_body ? n : 0,
      .headers = lines,
  };
  if (s->nasks == s->capasks) {
    int c = s->capasks ? s->capasks * 2 : 4;
    ASK *x = realloc(s->asks, sizeof *x * (size_t)c);
    if (!x) {
      free(copy);
      return -1;
    }
    s->asks = x;
    s->capasks = c;
  }
  char *u = strdup(abs);
  unsigned id = !copy || !u ? 0
                : standin
                    ? ctui_wm_page_request_standin(s->p, abs, why, standin)
                    : ctui_wm_page_request(s->p, &req);
  free(copy);
  if (!id) {
    free(u);
    return -1;
  }
  s->asks[s->nasks++] = (ASK){.id = id, .cookie = cookie, .url = u};
  return 0;
}

static void deliver(CTUI_WM_SCRIPTS *s, ASK *a, CTUI_WM_FETCHED *r);

static int h_wait(void *ctx, int cookie, int ms) {
  CTUI_WM_SCRIPTS *s = S;
  int i = 0;
  while (i < s->nasks && s->asks[i].cookie != cookie) {
    i++;
  }
  if (i == s->nasks) {
    return -1;
  }
  CTUI_WM_FETCHED r;
  int rc = ctui_wm_page_wait(s->p, s->asks[i].id,
                             ms > 0 && ms < SYNC_MAX_MS ? ms : SYNC_MAX_MS, &r);
  if (rc != 1) {
    return rc;
  }
  ASK a = s->asks[i];
  s->asks[i] = s->asks[--s->nasks];
  deliver(s, &a, &r); /* inside their run: busy already */
  return 1;
}

static void h_post(void *ctx, const char *url, const char *type,
                   const char *body, size_t n) {
  CTUI_WM_SCRIPTS *s = S;
  char abs[4096];
  if (!s->ui.post || ctui_wm_page_resolve(s->p, url, abs, sizeof abs) != 0 ||
      !same_site(s, abs)) {
    ctui_wm_page_msg(s->p, CTUI_WM_PAGE_WARN,
                     "form.submit() to %.200s: not sent (only the page's own "
                     "site is sent to)",
                     url);
    return;
  }
  if (ctui_wm_page_post_set(s->p, abs, type, body, n) == 0) {
    ctui_wm_page_msg(s->p, CTUI_WM_PAGE_INFO, "script sends a form to %.200s",
                     abs);
    s->ui.post(s->ui.ctx, s->p);
  }
}

static void h_focus(void *ctx, CTUI_WM_SCRIPT_NODE h) {
  CTUI_WM_SCRIPTS *s = S;
  const CTUI_WM_DOM *d = dom(s);
  int n = unpack(d, h);
  /* only from a field being typed into (Vue's box made again under the
   * typing): otherwise the keys stay the app's -- BeamNG's login box,
   * focused as the page loads, would take `p` */
  if (n > 0 && !s->closed && s->p->field > 0) {
    s->p->focus = ctui_wm_dom_ref(d, n);
    s->p->focus_set = 1;
    ctui_wm_page_restyle(s->p);
  }
}

static void h_history(void *ctx, int depth) {
  S->pushed = depth > 0 ? depth : 0;
}

static int judge_linked(CTUI_WM_SCRIPTS *s, const char *src, char *abs,
                        size_t cap);
static int filtered(CTUI_WM_SCRIPTS *s, const char *src, const char *abs);

static int h_load(void *ctx, CTUI_WM_SCRIPT_NODE h, const char *src,
                  int cookie) {
  CTUI_WM_SCRIPTS *s = S;
  const CTUI_WM_DOM *d = dom(s);
  int n = unpack(d, h);
  char abs[4096];
  const char *body;
  size_t len;
  if (n < 0 || s->closed) {
    return -1;
  }
  int is = judge_linked(s, src, abs, sizeof abs);
  if (is != CTUI_WM_SCRIPTS_FETCH) {
    if (is != CTUI_WM_SCRIPTS_SKIP) {
      s->refused++;
      ctui_wm_page_msg(s->p, CTUI_WM_PAGE_WARN,
                       "script %.200s: not run (only the page's own site's "
                       "scripts are fetched)",
                       src);
    }
    return -1;
  }
  if (filtered(s, src, abs)) {
    return -1;
  }
  if (s->nloads == s->caploads) {
    int c = s->caploads ? s->caploads * 2 : 8;
    LOAD *x = realloc(s->loads, sizeof *x * (size_t)c);
    if (!x) {
      return -1;
    }
    s->loads = x;
    s->caploads = c;
  }
  char *u = strdup(abs);
  int got = u ? ctui_wm_page_script(s->p, abs, &body, &len) : -1;
  if (got < 0) {
    free(u);
    return -1;
  }
  s->loads[s->nloads++] =
      (LOAD){.at = ctui_wm_dom_ref(d, n), .cookie = cookie, .url = u};
  s->load_ready |= got > 0;
  return 0;
}

static void h_abort(void *ctx, int cookie) {
  CTUI_WM_SCRIPTS *s = S;
  for (int i = 0; i < s->nasks; i++) {
    if (s->asks[i].cookie == cookie) {
      ctui_wm_page_request_drop(s->p, s->asks[i].id);
      free(s->asks[i].url);
      s->asks[i] = s->asks[--s->nasks];
      return;
    }
  }
}

static char *h_cookie_get(void *ctx) {
  CTUI_WM_COOKIES *jar = ctui_wm_fetch_jar(S->p->fx);
  char buf[8192];
  return jar && S->p->cur.url &&
                 ctui_wm_cookies_script_get(jar, S->p->cur.url, time(NULL), buf,
                                            sizeof buf)
             ? strdup(buf)
             : NULL;
}

static void h_cookie_set(void *ctx, const char *value) {
  CTUI_WM_COOKIES *jar = ctui_wm_fetch_jar(S->p->fx);
  if (jar && S->p->cur.url) {
    ctui_wm_cookies_script_set(jar, S->p->cur.url, value, time(NULL));
  }
}

/* url's origin (scheme://host[:port], lower case) into out: 0, or -1 */
static int origin_of(const char *url, char *out, size_t cap) {
  const char *h = strstr(url, "://");
  if (!h || !web(url)) {
    return -1;
  }
  size_t n = (size_t)(h + 3 - url) + strcspn(h + 3, "/?#");
  if (n >= cap) {
    return -1;
  }
  for (size_t i = 0; i < n; i++) {
    out[i] = (char)(url[i] >= 'A' && url[i] <= 'Z' ? url[i] + 32 : url[i]);
  }
  out[n] = '\0';
  return 0;
}

static int h_set_address(void *ctx, const char *url) {
  CTUI_WM_PAGE *p = S->p;
  char abs[4096], a[512], b[512];
  if (!p->cur.url || ctui_wm_page_resolve(p, url, abs, sizeof abs) != 0 ||
      origin_of(p->cur.url, a, sizeof a) != 0 ||
      origin_of(abs, b, sizeof b) != 0 || strcmp(a, b)) {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN,
                     "history: %.200s refused (not the page's origin)", url);
    return -1;
  }
  char *u = strdup(abs);
  if (!u) {
    return -1;
  }
  /* its links resolve against it now, unless a <base> says otherwise */
  if (!strcmp(p->base, p->cur.url)) {
    snprintf(p->base, sizeof p->base, "%s", u);
  }
  free(p->cur.url);
  p->cur.url = u;
  return 0;
}

/* the media as scripts see them: the viewport in 100 px steps (down, 100
 * at least), its size and matchMedia() alike -- a window's exact size
 * tells it from the crowd's; the page's own @media rules see it whole */
static CTUI_WM_CSS_MEDIA script_media(void) {
  CTUI_WM_CSS_MEDIA m = ctui_wm_markup_media();
  m.width = m.width < 200 ? 100 : m.width / 100 * 100;
  m.height = m.height < 200 ? 100 : m.height / 100 * 100;
  return m;
}

static void h_viewport(void *ctx, int *w, int *h) {
  (void)ctx;
  CTUI_WM_CSS_MEDIA m = script_media();
  *w = m.width;
  *h = m.height;
}

static int h_media(void *ctx, const char *query) {
  (void)ctx;
  CTUI_WM_CSS_MEDIA m = script_media();
  return ctui_wm_css_media_match(query, strlen(query), &m);
}

static char *h_computed(void *ctx, CTUI_WM_SCRIPT_NODE h) {
  CTUI_BUF b = {0};
  const CTUI_WM_DOM *d = dom(S);
  int n = d ? unpack(d, h) : -1;
  if (n < 0 || ctui_wm_page_computed(S->p, n, &b) != 0) {
    free(b.s);
    return NULL;
  }
  return b.s;
}

static int h_copy(void *ctx, const char *text) {
  if (!S->hearing || !S->ui.copy) {
    ctui_wm_page_msg(S->p, CTUI_WM_PAGE_WARN,
                     "clipboard: not copied (only while a click or key of "
                     "the user's is heard)");
    return -1;
  }
  S->ui.copy(S->ui.ctx, text);
  return 0;
}

/* r's header lines without the Set-Cookie ones (a script never sees
 * them, as browsers do), malloc'd; NULL none */
static char *script_headers(const char *h) {
  if (!h) {
    return NULL;
  }
  CTUI_BUF b = {0};
  for (const char *l = h; *l;) {
    size_t n = strcspn(l, "\n");
    if (strncasecmp(l, "set-cookie", 10) ||
        (l[10] != ':' && strncasecmp(l + 10, "2:", 2))) {
      ctui_buf_add(&b, l, n);
      ctui_buf_add(&b, "\n", 1);
    }
    l += n + (l[n] == '\n');
  }
  if (!b.s) {
    return strdup("");
  }
  return b.s;
}

/* request a's result r handed to the engine (the engine's reply() with
 * the headers, else answer()); a and r freed */
static void deliver(CTUI_WM_SCRIPTS *s, ASK *a, CTUI_WM_FETCHED *r) {
  char *h = s->ops->reply ? script_headers(r->headers) : NULL;
  if (s->ops->reply) {
    CTUI_WM_SCRIPT_REPLY rep = {.status = r->status,
                                .type = r->type,
                                .body = r->body ? r->body : "",
                                .n = r->body ? r->len : 0,
                                .url = r->url ? r->url : a->url,
                                .err = r->err,
                                .headers = h};
    s->ops->reply(s->eng, a->cookie, &rep);
  } else if (s->ops->answer) {
    s->ops->answer(s->eng, a->cookie, r->status, r->type,
                   r->body ? r->body : "", r->body ? r->len : 0,
                   r->url ? r->url : a->url, r->err);
  }
  free(h);
  ctui_wm_fetched_free(r);
  free(a->url);
}

/* the answers that came handed to their scripts: how many. Its caller
 * holds nothing: s may be closed by the time it returns (-1) */
static int answer(CTUI_WM_SCRIPTS *s) {
  int n = 0;
  for (int i = 0; i < s->nasks && !s->closed;) {
    CTUI_WM_FETCHED r;
    if (!ctui_wm_page_answer(s->p, s->asks[i].id, &r)) {
      i++;
      continue;
    }
    ASK a = s->asks[i];
    s->asks[i] = s->asks[--s->nasks];
    if (!s->ops->reply && !s->ops->answer) {
      ctui_wm_fetched_free(&r);
      free(a.url);
      continue;
    }
    busy(s);
    deliver(s, &a, &r);
    n++;
    if (done(s)) {
      return -1;
    }
  }
  return n;
}

/* --- localStorage: the session's, by origin (the app's store) --- */

struct CTUI_WM_SCRIPT_ITEM {
  char *origin, *key, *value;
};
typedef struct CTUI_WM_SCRIPT_ITEM ITEM;

static ITEM *item(CTUI_WM_SCRIPT_STORAGE *st, const char *origin,
                  const char *key) {
  for (int i = 0; i < st->n; i++) {
    if (!strcmp(st->items[i].origin, origin) &&
        !strcmp(st->items[i].key, key)) {
      return &st->items[i];
    }
  }
  return NULL;
}

static char *h_store_get(void *ctx, const char *key) {
  CTUI_WM_SCRIPT_STORAGE *st = S->ui.storage;
  ITEM *it = st ? item(st, S->origin, key) : NULL;
  return it ? strdup(it->value) : NULL;
}

static void h_store_set(void *ctx, const char *key, const char *value) {
  CTUI_WM_SCRIPT_STORAGE *st = S->ui.storage;
  if (!st) {
    return;
  }
  ITEM *it = item(st, S->origin, key);
  if (!value) {
    if (it) {
      free(it->origin);
      free(it->key);
      free(it->value);
      *it = st->items[--st->n];
    }
    return;
  }
  char *v = strdup(value);
  if (!v) {
    return;
  }
  if (it) {
    free(it->value);
    it->value = v;
    return;
  }
  if (st->n == st->cap) {
    int cap = st->cap ? st->cap * 2 : 16;
    ITEM *x = realloc(st->items, sizeof *x * (size_t)cap);
    if (!x) {
      free(v);
      return;
    }
    st->items = x;
    st->cap = cap;
  }
  ITEM *n = &st->items[st->n];
  n->value = v;
  n->origin = strdup(S->origin);
  n->key = strdup(key);
  if (!n->origin || !n->key) {
    free(n->origin);
    free(n->key);
    free(n->value);
    return;
  }
  st->n++;
}

void ctui_wm_scripts_storage_clear(CTUI_WM_SCRIPT_STORAGE *st) {
  for (int i = 0; i < st->n; i++) {
    free(st->items[i].origin);
    free(st->items[i].key);
    free(st->items[i].value);
  }
  free(st->items);
  memset(st, 0, sizeof *st);
}

#undef S

/* --- running --- */

/* after code ran: what it changed shows (a restyle) */
static void changed(CTUI_WM_SCRIPTS *s, uint32_t was) {
  const CTUI_WM_DOM *d = dom(s);
  if (d && d->version != was) {
    ctui_wm_page_restyle(s->p);
  }
}

static uint32_t version(const CTUI_WM_SCRIPTS *s) {
  const CTUI_WM_DOM *d = dom(s);
  return d ? d->version : 0;
}

CTUI_WM_SCRIPTS *ctui_wm_scripts_open(CTUI_WM_PAGE *p,
                                      const CTUI_WM_SCRIPT_OPS *ops,
                                      const CTUI_WM_SCRIPT_UI *ui,
                                      const char *origin, int budget_ms) {
  if (!ops || !ctui_wm_markup_dom(p->view.doc)) {
    return NULL;
  }
  CTUI_WM_SCRIPTS *s = calloc(1, sizeof *s);
  if (!s) {
    return NULL;
  }
  s->p = p;
  s->tree = p->trees;
  s->current.node = -1;
  s->ops = ops;
  if (ui) {
    s->ui = *ui;
  }
  snprintf(s->origin, sizeof s->origin, "%s", origin ? origin : "");
  CTUI_WM_SCRIPT_HOST host = {
      .ctx = s,
      .document = h_document,
      .kind = h_kind,
      .name = h_name,
      .by_id = h_by_id,
      .query = h_query,
      .rel = h_rel,
      .attr = h_attr,
      .set_attr = h_set_attr,
      .attr_names = h_attr_names,
      .text = h_text,
      .set_text = h_set_text,
      .html = h_html,
      .set_html = h_set_html,
      .create = h_create,
      .create_text = h_create_text,
      .insert = h_insert,
      .remove = h_remove,
      .listen = h_listen,
      .unlisten = h_unlisten,
      .set_timer = h_set_timer,
      .clear_timer = h_clear_timer,
      .alert = h_alert,
      .confirm = h_confirm,
      .prompt = h_prompt,
      .store_get = h_store_get,
      .store_set = h_store_set,
      .log = h_log,
      .go = h_go,
      .address = h_address,
      .current = h_current,
      .request = h_request,
      .abort = h_abort,
      .cookie_get = h_cookie_get,
      .cookie_set = h_cookie_set,
      .set_address = h_set_address,
      .viewport = h_viewport,
      .media = h_media,
      .computed = h_computed,
      .copy = h_copy,
      .wait = h_wait,
      .post = h_post,
      .history = h_history,
      .load = h_load,
      .focus = h_focus,
      .open = h_open,
  };
  /* the controls' edits made to the tree first: scripts read the page as
   * the user left it */
  ctui_wm_markup_state_make(p->view.doc, &p->form);
  uint32_t was = version(s);
  s->eng = ops->open(&host, budget_ms > 0 ? budget_ms : 1000);
  if (!s->eng) {
    free(s);
    return NULL;
  }
  changed(s, was);
  return s;
}

int ctui_wm_scripts_run(CTUI_WM_SCRIPTS *s, const char *src, size_t n,
                        const char *name) {
  if (!dom(s) || s->closed) {
    return -1;
  }
  uint32_t was = version(s);
  busy(s);
  int r = s->ops->run(s->eng, src, n, name);
  if (done(s)) {
    return -1;
  }
  changed(s, was);
  return r;
}

int ctui_wm_scripts_history(const CTUI_WM_SCRIPTS *s) {
  return s && !s->closed && dom(s) ? s->pushed : 0;
}

int ctui_wm_scripts_back(CTUI_WM_SCRIPTS *s) {
  if (!ctui_wm_scripts_history(s)) {
    return 0;
  }
  static const char BACK[] = "__historyBack()";
  ctui_wm_scripts_run(s, BACK, sizeof BACK - 1, "history");
  return 1;
}

/* a <script> type that's JavaScript (none, or one of the classic ones) */
static int classic(const char *type) {
  static const char *const js[] = {"text/javascript",
                                   "application/javascript",
                                   "application/ecmascript",
                                   "text/ecmascript",
                                   "module",
                                   NULL};
  if (!type || !*type) {
    return 1;
  }
  for (int i = 0; js[i]; i++) {
    if (!strcasecmp(type, js[i])) {
      return strcmp(js[i], "module") != 0;
    }
  }
  return 0;
}

/* what a linked script is to s: CTUI_WM_SCRIPTS_* of its linked(), -1
 * when its address doesn't resolve; abs: it made absolute */
static int judge_linked(CTUI_WM_SCRIPTS *s, const char *src, char *abs,
                        size_t cap) {
  return ctui_wm_page_resolve(s->p, src, abs, cap) != 0 ? -1
         : s->linked ? s->linked(s->p->cur.url ? s->p->cur.url : "", abs)
                     : CTUI_WM_SCRIPTS_REFUSE;
}

/* a linked script the filter lists refuse (counted, logged): 1 */
static int filtered(CTUI_WM_SCRIPTS *s, const char *src, const char *abs) {
  char why[160];
  const char *standin = ctui_wm_filter_redirect(
      ctui_wm_filter_app(s->p->filters), abs, s->p->cur.url,
      CTUI_WM_FILTER_SCRIPT, why, sizeof why);
  const char *b, *t;
  size_t n;
  if (standin && ctui_wm_filter_resource(standin, &b, &n, &t) == 0 &&
      strstr(t, "javascript")) {
    return 0; /* its stand-in runs (ctui_wm_page_script() serves it) */
  }
  if (!ctui_wm_filter_match(ctui_wm_filter_app(s->p->filters), abs,
                            s->p->cur.url, CTUI_WM_FILTER_SCRIPT, why,
                            sizeof why)) {
    return 0;
  }
  s->refused++;
  ctui_wm_page_msg(s->p, CTUI_WM_PAGE_WARN,
                   "script %.200s: not run (filter %s)", src, why);
  ctui_wm_page_blocked_req(s->p, 'j', abs, why);
  return 1;
}

/* the bits of an integrity= hash's name ("sha384-..."), 0 not one */
static int sri_bits(const char *t, size_t n) {
  static const int BITS[] = {256, 384, 512};
  for (int i = 0; i < 3; i++) {
    char nm[8];
    snprintf(nm, sizeof nm, "sha%d-", BITS[i]);
    if (n > 7 && !strncasecmp(t, nm, 7)) {
      return BITS[i];
    }
  }
  return 0;
}

/* a base64 digest as integrity= may write it (base64url too, padding or
 * not) the same as ours */
static int sri_same(const char *t, size_t n, const char *ours) {
  size_t k = strlen(ours);
  while (k && ours[k - 1] == '=') {
    k--;
  }
  while (n && t[n - 1] == '=') {
    n--;
  }
  if (n != k) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    char c = t[i] == '-' ? '+' : t[i] == '_' ? '/' : t[i];
    if (c != ours[i]) {
      return 0;
    }
  }
  return 1;
}

int ctui_wm_scripts_integrity(const char *meta, const char *body, size_t len) {
  /* the strongest hash it names decides (Subresource Integrity), any of
   * that kind matching; one naming none we know holds */
  int best = 0;
  for (const char *t = meta; t && *t;) {
    t += strspn(t, " \t\r\n\f");
    size_t n = strcspn(t, " \t\r\n\f");
    int b = sri_bits(t, n);
    best = b > best ? b : best;
    t += n;
  }
  if (!best) {
    return 1;
  }
  unsigned char dg[64];
  size_t dn = (size_t)best / 8;
  if (best == 256) {
    ctui_wm_sha256(body, len, dg);
  } else if (best == 384) {
    ctui_wm_sha384(body, len, dg);
  } else {
    ctui_wm_sha512(body, len, dg);
  }
  char b64[96];
  ctui_util_base64_encode(dg, dn, b64, sizeof b64);
  for (const char *t = meta; *t;) {
    t += strspn(t, " \t\r\n\f");
    size_t n = strcspn(t, " \t\r\n\f");
    if (sri_bits(t, n) == best) {
      /* "sha384-VALUE?options": the value */
      size_t v = strcspn(t + 7, "?");
      if (sri_same(t + 7, v < n - 7 ? v : n - 7, b64)) {
        return 1;
      }
    }
    t += n;
  }
  return 0;
}

/* a linked script's bytes, at (its element) checked against its
 * integrity= and the page's cap, then run as at: 1 if it ran */
static int run_linked(CTUI_WM_SCRIPTS *s, CTUI_WM_DOM_REF at, const char *abs,
                      const char *body, size_t len) {
  const CTUI_WM_DOM *d = dom(s);
  int e = d ? ctui_wm_dom_deref(d, at) : -1;
  const char *sri = e >= 0 ? ctui_wm_dom_attr(d, e, "integrity") : NULL;
  if (sri && !ctui_wm_scripts_integrity(sri, body, len)) {
    s->refused++;
    ctui_wm_page_msg(s->p, CTUI_WM_PAGE_WARN,
                     "script %.200s: not run (its integrity= hash differs)",
                     abs);
    return 0;
  }
  if (s->linked_bytes + len > CTUI_WM_SCRIPTS_LINKED_MAX) {
    /* an app's megabytes: not the documents this runs */
    s->refused++;
    ctui_wm_page_msg(s->p, CTUI_WM_PAGE_WARN,
                     "script %.200s: not run (past %d KB of the page's "
                     "linked scripts: an app's?)",
                     abs, CTUI_WM_SCRIPTS_LINKED_MAX / 1024);
    return 0;
  }
  s->linked_bytes += len;
  s->ran++;
  CTUI_WM_DOM_REF was = s->current;
  s->current = at;
  ctui_wm_scripts_run(s, body, len, abs);
  s->current = was;
  return 1;
}

/* the scripts their code put in whose files are in run, in the order it
 * put them, each one's load / error told (__scriptDone). Its caller
 * holds s (busy). How many */
static int loads_go_on(CTUI_WM_SCRIPTS *s) {
  int n = 0;
  s->load_ready = 0;
  for (int i = 0; i < s->nloads && !s->closed;) {
    const char *body = NULL;
    size_t len = 0;
    int got = ctui_wm_page_script(s->p, s->loads[i].url, &body, &len);
    if (got == 0) {
      i++;
      continue;
    }
    LOAD l = s->loads[i];
    memmove(&s->loads[i], &s->loads[i + 1],
            sizeof *s->loads * (size_t)(s->nloads - i - 1));
    s->nloads--;
    int ok = got > 0 && body && run_linked(s, l.at, l.url, body, len);
    char call[64];
    snprintf(call, sizeof call, "__scriptDone(%d, %d)", l.cookie, ok);
    ctui_wm_scripts_run(s, call, strlen(call), "script load");
    free(l.url);
    n++;
  }
  return n;
}

/* run_page()'s scripts run on from where they stopped: to the end (load
 * told), or to a linked one still coming. Its caller holds s (busy) */
static void go_on(CTUI_WM_SCRIPTS *s) {
  s->waiting = 0;
  for (; s->at < s->nqueue && !s->closed; s->at++) {
    const CTUI_WM_DOM *d = dom(s);
    int e = d ? ctui_wm_dom_deref(d, s->queue[s->at]) : -1;
    if (e < 0) {
      continue;
    }
    const char *src = ctui_wm_dom_attr(d, e, "src");
    if (src) {
      char abs[4096];
      const char *body = NULL;
      size_t len = 0;
      int is = judge_linked(s, src, abs, sizeof abs);
      if (is == CTUI_WM_SCRIPTS_FETCH && filtered(s, src, abs)) {
        continue;
      }
      int got = is == CTUI_WM_SCRIPTS_FETCH
                    ? ctui_wm_page_script(s->p, abs, &body, &len)
                    : -1;
      if (got == 0) {
        s->waiting = 1; /* on again when it's in (tick()) */
        return;
      }
      if (is == CTUI_WM_SCRIPTS_SKIP) {
        continue;
      }
      if (got < 0) {
        s->refused++;
        ctui_wm_page_msg(s->p, CTUI_WM_PAGE_WARN,
                         "script %.200s: not run (only the page's own "
                         "site's scripts are fetched)",
                         src);
      } else if (body) {
        run_linked(s, s->queue[s->at], abs, body, len);
      }
      continue;
    }
    CTUI_BUF b = {0};
    ctui_wm_dom_text_content(d, e, &b);
    char name[32];
    snprintf(name, sizeof name, "<script %d>", s->at + 1);
    s->ran++;
    s->current = s->queue[s->at];
    ctui_wm_scripts_run(s, b.s ? b.s : "", b.len, name);
    s->current.node = -1;
    free(b.s);
  }
  free(s->queue);
  s->queue = NULL;
  s->nqueue = s->at = 0;
  if (!s->running || s->closed) {
    return;
  }
  s->running = 0;
  static const char LOADED[] = "__loaded()";
  ctui_wm_scripts_run(s, LOADED, sizeof LOADED - 1, "load");
  if (!s->closed && s->ops->memory) {
    /* what a page's scripts cost (the engine's heap; ~0.3 MB of it is
     * the engine and prelude.js before any of the page's) */
    ctui_wm_page_msg(s->p, CTUI_WM_PAGE_INFO,
                     "scripts loaded: the engine holds %zu KB",
                     s->ops->memory(s->eng) / 1024);
  }
  /* laid out again: what they listen to is a stop now */
  if (!s->closed) {
    ctui_wm_page_restyle(s->p);
  }
}

/* when a document's script runs (run_page()): as it stands, after the
 * document (defer), whenever it's in (async) -- here: after the defer
 * ones. A linked one's attributes only */
enum { AS_PLAIN, AS_DEFER, AS_ASYNC };
static int run_when(const CTUI_WM_DOM *d, int e) {
  if (!ctui_wm_dom_attr(d, e, "src")) {
    return AS_PLAIN;
  }
  return ctui_wm_dom_attr(d, e, "async")   ? AS_ASYNC
         : ctui_wm_dom_attr(d, e, "defer") ? AS_DEFER
                                           : AS_PLAIN;
}

int ctui_wm_scripts_run_page(CTUI_WM_SCRIPTS *s,
                             int (*linked)(const char *page, const char *src)) {
  const CTUI_WM_DOM *d = dom(s);
  if (!d || s->running) {
    return 0;
  }
  s->linked = linked;
  /* the scripts there are now (one may add more: those aren't run), held
   * by ref: a script can change the tree under the next ones; the linked
   * ones' fetches started as they're met, all at once */
  int cap = 0;
  for (int when = AS_PLAIN; when <= AS_ASYNC; when++) {
    for (int e = 0; (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0;) {
      if (d->nodes[e].type != CTUI_WM_DOM_ELEM ||
          strcmp(ctui_wm_dom_name(d, e), "script") ||
          !classic(ctui_wm_dom_attr(d, e, "type")) || run_when(d, e) != when) {
        continue;
      }
      if (s->nqueue == cap) {
        int more = cap ? cap * 2 : 8;
        CTUI_WM_DOM_REF *x = realloc(s->queue, sizeof *x * (size_t)more);
        if (!x) {
          continue; /* without memory: this one left out */
        }
        s->queue = x;
        cap = more;
      }
      s->queue[s->nqueue++] = ctui_wm_dom_ref(d, e);
      const char *src = ctui_wm_dom_attr(d, e, "src");
      char abs[4096];
      const char *body;
      size_t len;
      if (src &&
          judge_linked(s, src, abs, sizeof abs) == CTUI_WM_SCRIPTS_FETCH) {
        ctui_wm_page_script(s->p, abs, &body, &len);
      }
    }
  }
  s->at = 0;
  s->running = 1;
  /* closed while one runs: freed after the last */
  busy(s);
  go_on(s);
  int still = s->running;
  done(s);
  return still;
}

void ctui_wm_scripts_counts(const CTUI_WM_SCRIPTS *s, int *ran, int *refused) {
  *ran = s ? s->ran : 0;
  *refused = s ? s->refused : 0;
}

int ctui_wm_scripts_loading(const CTUI_WM_SCRIPTS *s) {
  return s && s->running;
}

long ctui_wm_scripts_next_ms(const CTUI_WM_SCRIPTS *s, long long now) {
  long best = s->load_ready ? 0 : -1;
  for (int i = 0; i < s->ntimers; i++) {
    long long w = s->timers[i].due - now;
    w = w < 0 ? 0 : w;
    best = best < 0 || w < best ? (long)w : best;
  }
  return best;
}

int ctui_wm_scripts_tick(CTUI_WM_SCRIPTS *s, long long now) {
  /* not into code that's waiting (a dialog's open inside it) */
  if (!dom(s) || s->busy || s->closed) {
    return 0;
  }
  if (s->waiting) {
    /* the linked script it waits for may be in: on with the page's */
    busy(s);
    go_on(s);
    if (done(s)) {
      return 0;
    }
  }
  uint32_t was = version(s);
  int loaded = 0;
  if (s->nloads) {
    busy(s);
    loaded = loads_go_on(s);
    if (done(s)) {
      return loaded;
    }
  }
  int answered = answer(s);
  if (answered < 0) {
    return 1;
  }
  /* the due ones as they are now (a timer's code can set more) */
  int due[64], n = 0, fired = answered + loaded;
  for (int i = 0; i < s->ntimers && n < 64; i++) {
    if (s->timers[i].due <= now) {
      due[n++] = s->timers[i].id;
    }
  }
  for (int k = 0; k < n; k++) {
    for (int i = 0; i < s->ntimers; i++) {
      TIMER *t = &s->timers[i];
      if (t->id != due[k]) {
        continue;
      }
      int cookie = t->cookie;
      if (t->repeat) {
        t->due = now + t->ms;
      } else {
        *t = s->timers[--s->ntimers];
      }
      busy(s);
      s->ops->timer(s->eng, cookie);
      fired++;
      if (done(s)) {
        return fired;
      }
      break;
    }
  }
  changed(s, was);
  return fired;
}

int ctui_wm_scripts_stale(const CTUI_WM_SCRIPTS *s) { return !dom(s); }

void ctui_wm_scripts_resized(CTUI_WM_SCRIPTS *s) {
  if (!s || s->busy || s->closed || !dom(s)) {
    return;
  }
  static const char RESIZED[] = "__resized()";
  ctui_wm_scripts_run(s, RESIZED, sizeof RESIZED - 1, "resize");
}

void ctui_wm_scripts_close(CTUI_WM_SCRIPTS *s) {
  if (!s || s->closed) {
    return;
  }
  s->closed = 1;
  if (!s->busy) {
    really_close(s);
  }
}

static void really_close(CTUI_WM_SCRIPTS *s) {
  CTUI_WM_DOM *d = dom(s);
  for (int i = 0; i < s->nears; i++) {
    EAR *e = s->ears[i];
    int n = d ? ctui_wm_dom_deref(d, e->at) : -1;
    if (!e->dead && n >= 0) {
      ctui_wm_dom_unlisten(d, n, e->type, heard, e);
    }
    free(e);
  }
  free(s->ears);
  free(s->timers);
  for (int i = 0; i < s->nasks; i++) {
    ctui_wm_page_request_drop(s->p, s->asks[i].id);
    free(s->asks[i].url);
  }
  free(s->asks);
  for (int i = 0; i < s->nloads; i++) {
    free(s->loads[i].url);
  }
  free(s->loads);
  free(s->queue);
  if (s->eng) {
    s->ops->close(s->eng);
  }
  free(s);
}
