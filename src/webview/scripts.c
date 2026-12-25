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
  CMARKUP_DOM_REF at;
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
  CMARKUP_DOM_REF at;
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
  CMARKUP_DOM_REF *queue;
  int nqueue, at, running, waiting;
  CMARKUP_DOM_REF current; /* the <script> running (node -1: none) */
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

static void really_close(CTUI_WM_SCRIPTS *scripts);

/* around a call into the engine */
static void busy(CTUI_WM_SCRIPTS *scripts) { scripts->busy++; }
/* 1 if `scripts` went (closed while it ran) */
static int done(CTUI_WM_SCRIPTS *scripts) {
  if (--scripts->busy == 0 && scripts->closed) {
    really_close(scripts);
    return 1;
  }

  return 0;
}

static long long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* the tree the scripts were given, NULL once it's gone */
static CMARKUP_DOM *dom(const CTUI_WM_SCRIPTS *scripts) {
  return scripts->p->trees == scripts->tree
             ? cmarkup_dom_edit(scripts->p->view.doc)
             : NULL;
}

static CTUI_WM_SCRIPT_NODE pack(const CMARKUP_DOM *dom, int node) {
  if (!dom || node < 0) {
    return 0;
  }

  CMARKUP_DOM_REF ref = cmarkup_dom_ref(dom, node);
  return (CTUI_WM_SCRIPT_NODE)ref.gen << 32 | (uint32_t)(node + 1);
}

/* the `node` names, -1 gone */
static int unpack(const CMARKUP_DOM *dom, CTUI_WM_SCRIPT_NODE node) {
  if (!dom || !node) {
    return -1;
  }

  CMARKUP_DOM_REF ref = {.node = (int32_t)(uint32_t)node - 1,
                         .gen = (uint32_t)(node >> 32)};
  return cmarkup_dom_deref(dom, ref);
}

#define S ((CTUI_WM_SCRIPTS *)ctx)

/* --- the tree --- */

static CTUI_WM_SCRIPT_NODE h_document(void *ctx) { return pack(dom(S), 0); }

static int h_kind(void *ctx, CTUI_WM_SCRIPT_NODE node) {
  const CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);

  if (count < 0) {
    return CTUI_WM_SCRIPT_GONE;
  }

  switch (tree->nodes[count].type) {
  case CMARKUP_DOM_ELEM:
    return CTUI_WM_SCRIPT_ELEMENT;
  case CMARKUP_DOM_TEXT:
    return CTUI_WM_SCRIPT_TEXT;
  case CMARKUP_DOM_DOC:
    return CTUI_WM_SCRIPT_DOCUMENT;
  default:
    return CTUI_WM_SCRIPT_GONE;
  }
}

static char *h_name(void *ctx, CTUI_WM_SCRIPT_NODE node) {
  const CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);
  return count >= 0 ? strdup(cmarkup_dom_name(tree, count)) : NULL;
}

static CTUI_WM_SCRIPT_NODE h_by_id(void *ctx, const char *id) {
  const CMARKUP_DOM *tree = dom(S);
  for (int elem = 0;
       tree && (elem = cmarkup_dom_next(tree, elem, 0, 0)) >= 0;) {
    const char *value = tree->nodes[elem].type == CMARKUP_DOM_ELEM
                            ? cmarkup_dom_attr(tree, elem, "id")
                            : NULL;
    if (value && !strcmp(value, id)) {
      return pack(tree, elem);
    }
  }

  return 0;
}

static int h_query(void *ctx, CTUI_WM_SCRIPT_NODE root, const char *sel,
                   CTUI_WM_SCRIPT_NODE *out, int cap) {
  const CMARKUP_DOM *tree = dom(S);
  int rc = unpack(tree, root);
  char err[128];
  CMARKUP_CSS_SEL *css_sel =
      rc >= 0 ? cmarkup_css_sel_parse(sel, err, sizeof err) : NULL;

  if (!css_sel) {
    return rc >= 0 ? -1 : 0;
  }

  int *matches = NULL;
  int count = cmarkup_css_select(css_sel, tree, rc, &matches);
  cmarkup_css_sel_free(css_sel);
  int matched = 0;

  /* below root: not root itself */
  for (int i = 0; i < count && matched < cap; i++) {
    if (matches[i] != rc) {
      out[matched++] = pack(tree, matches[i]);
    }
  }

  free(matches);
  return count < 0 ? 0 : matched;
}

static CTUI_WM_SCRIPT_NODE h_rel(void *ctx, CTUI_WM_SCRIPT_NODE node,
                                 int which) {
  const CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);

  if (count < 0) {
    return 0;
  }

  const CMARKUP_DOM_NODE *x = &tree->nodes[count];
  switch (which) {
  case CTUI_WM_SCRIPT_PARENT:
    return pack(tree, x->parent);
  case CTUI_WM_SCRIPT_FIRST:
    return pack(tree, x->first);
  case CTUI_WM_SCRIPT_LAST:
    return pack(tree, x->last);
  case CTUI_WM_SCRIPT_NEXT:
    return pack(tree, x->next);
  case CTUI_WM_SCRIPT_PREV:
    return pack(tree, x->prev);
  default:
    return 0;
  }
}

static char *h_attr(void *ctx, CTUI_WM_SCRIPT_NODE node, const char *name) {
  const CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);
  const char *value = count >= 0 && tree->nodes[count].type == CMARKUP_DOM_ELEM
                          ? cmarkup_dom_attr(tree, count, name)
                          : NULL;

  return value ? strdup(value) : NULL;
}

static int h_set_attr(void *ctx, CTUI_WM_SCRIPT_NODE node, const char *name,
                      const char *value) {
  CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);

  if (count < 0 || !*name || strlen(name) >= 64 ||
      strpbrk(name, " \t\n/=>\"'")) {
    return -1;
  }

  return cmarkup_dom_set_attr(tree, count, name, value);
}

static char *h_attr_names(void *ctx, CTUI_WM_SCRIPT_NODE node) {
  const CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);
  CTUI_BUF buf = {0};

  if (count >= 0 && tree->nodes[count].type == CMARKUP_DOM_ELEM) {
    const CMARKUP_DOM_NODE *x = &tree->nodes[count];
    for (uint32_t attr_at = x->attr; attr_at < x->attr + x->nattr; attr_at++) {
      const char *name = tree->pool.s + tree->attrs[attr_at].name;
      ctui_buf_add(&buf, name, strlen(name) + 1);
    }
  }

  ctui_buf_add(&buf, "", 1);
  return buf.s;
}

static char *h_text(void *ctx, CTUI_WM_SCRIPT_NODE node) {
  const CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);

  if (count < 0) {
    return NULL;
  }

  CTUI_BUF buf = {0};
  cmarkup_dom_text_content(tree, count, &buf);
  return buf.s ? buf.s : strdup("");
}

static int h_set_text(void *ctx, CTUI_WM_SCRIPT_NODE node, const char *text) {
  CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);
  return count > 0 ? cmarkup_dom_set_text(tree, count, text) : -1;
}

static char *h_html(void *ctx, CTUI_WM_SCRIPT_NODE node) {
  const CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);

  if (count < 0) {
    return NULL;
  }

  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "", 0);

  for (int c = tree->nodes[count].first; c >= 0; c = tree->nodes[c].next) {
    cmarkup_dom_html(tree, c, &buf);
  }

  return buf.s ? buf.s : strdup("");
}

static int h_set_html(void *ctx, CTUI_WM_SCRIPT_NODE node, const char *html) {
  CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);

  if (count < 0 || tree->nodes[count].type == CMARKUP_DOM_TEXT ||
      cmarkup_dom_void(tree, count)) {
    return -1;
  }

  CMARKUP_DOM *fragment = cmarkup_dom_parse(html, strlen(html));
  if (!fragment) {
    return -1;
  }

  while (tree->nodes[count].first >= 0) {
    cmarkup_dom_remove(tree, tree->nodes[count].first);
  }

  for (int c = fragment->nodes[0].first; c >= 0; c = fragment->nodes[c].next) {
    int elem = cmarkup_dom_import(tree, fragment, c);
    if (elem >= 0 && cmarkup_dom_insert(tree, elem, count, -1) != 0) {
      cmarkup_dom_remove(tree, elem);
    }
  }

  cmarkup_dom_free(fragment);
  return 0;
}

static CTUI_WM_SCRIPT_NODE h_create(void *ctx, const char *tag) {
  CMARKUP_DOM *tree = dom(S);
  return tree ? pack(tree, cmarkup_dom_create(tree, tag)) : 0;
}

static CTUI_WM_SCRIPT_NODE h_create_text(void *ctx, const char *text) {
  CMARKUP_DOM *tree = dom(S);
  return tree ? pack(tree, cmarkup_dom_create_text(tree, text)) : 0;
}

static int h_insert(void *ctx, CTUI_WM_SCRIPT_NODE node,
                    CTUI_WM_SCRIPT_NODE parent, CTUI_WM_SCRIPT_NODE before) {
  CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);
  int parent_elem = unpack(tree, parent);
  int before_elem = before ? unpack(tree, before) : -1;

  if (count < 0 || parent_elem < 0 || (before && before_elem < 0)) {
    return -1;
  }

  return cmarkup_dom_insert(tree, count, parent_elem, before_elem);
}

/* taken out, kept: a script can put it back */
static int h_remove(void *ctx, CTUI_WM_SCRIPT_NODE node) {
  CMARKUP_DOM *tree = dom(S);
  int count = unpack(tree, node);
  return count > 0 ? cmarkup_dom_detach(tree, count) : -1;
}

/* --- events --- */

static void heard(void *ctx, CMARKUP_DOM *tree, CMARKUP_DOM_EVENT *event) {
  EAR *ear = ctx;
  CTUI_WM_SCRIPTS *scripts = ear->s;

  if (ear->dead || !scripts->eng || dom(scripts) != tree) {
    return;
  }

  if (scripts->closed) {
    return;
  }

  busy(scripts);
  /* px as the page's @media are told: a cell 8 x 16 */
  CTUI_WM_SCRIPT_EVENT x = {.type = event->type,
                            .target = pack(tree, event->target),
                            .current = pack(tree, event->node),
                            .key = event->key,
                            .mods = event->mods,
                            .button = event->button,
                            .x = event->x >= 0 ? event->x * 8 : -1,
                            .y = event->y >= 0 ? event->y * 16 : -1,
                            .serial = event->serial};
  scripts->hearing++;
  int result = scripts->ops->hear_ev
                   ? scripts->ops->hear_ev(scripts->eng, ear->cookie, &x)
                   : scripts->ops->hear(scripts->eng, ear->cookie, event->type,
                                        x.target, x.current, event->key);

  scripts->hearing--;
  if (done(scripts)) {
    return;
  }

  event->cancel |= (result & CTUI_WM_SCRIPT_CANCEL) != 0;
  event->stop |= (result & CTUI_WM_SCRIPT_STOP) != 0;
}

static int h_listen(void *ctx, CTUI_WM_SCRIPT_NODE node, const char *type,
                    int cookie) {
  CTUI_WM_SCRIPTS *scripts = S;
  CMARKUP_DOM *tree = dom(scripts);
  int count = unpack(tree, node);

  if (count < 0 || strlen(type) >= sizeof((EAR){0}).type) {
    return -1;
  }

  if (scripts->nears == scripts->capears) {
    int cap = scripts->capears ? scripts->capears * 2 : 16;
    EAR **x = realloc(scripts->ears, sizeof *x * (size_t)cap);

    if (!x) {
      return -1;
    }

    scripts->ears = x;
    scripts->capears = cap;
  }

  EAR *ear = calloc(1, sizeof *ear);
  if (!ear) {
    return -1;
  }

  *ear =
      (EAR){.s = scripts, .cookie = cookie, .at = cmarkup_dom_ref(tree, count)};
  snprintf(ear->type, sizeof ear->type, "%s", type);

  if (cmarkup_dom_listen(tree, count, type, heard, ear) != 0) {
    free(ear);
    return -1;
  }

  scripts->ears[scripts->nears++] = ear;
  return 0;
}

static void h_unlisten(void *ctx, CTUI_WM_SCRIPT_NODE node, const char *type,
                       int cookie) {
  CTUI_WM_SCRIPTS *scripts = S;
  CMARKUP_DOM *tree = dom(scripts);
  int count = unpack(tree, node);

  for (int i = 0; count >= 0 && i < scripts->nears; i++) {
    EAR *ear = scripts->ears[i];
    if (!ear->dead && ear->cookie == cookie && !strcmp(ear->type, type) &&
        cmarkup_dom_deref(tree, ear->at) == count) {
      cmarkup_dom_unlisten(tree, count, type, heard, ear);
      ear->dead = 1;
    }
  }
}

/* --- timers --- */

static int h_set_timer(void *ctx, int ms, int repeat, int cookie) {
  CTUI_WM_SCRIPTS *scripts = S;
  if (scripts->ntimers == scripts->captimers) {
    int cap = scripts->captimers ? scripts->captimers * 2 : 8;
    TIMER *timer = realloc(scripts->timers, sizeof *timer * (size_t)cap);

    if (!timer) {
      return -1;
    }

    scripts->timers = timer;
    scripts->captimers = cap;
  }

  /* an interval of 0 would spin: browsers clamp nested timers to 4 ms */
  ms = repeat && ms < 4 ? 4 : ms;
  int id = ++scripts->next_id;

  scripts->timers[scripts->ntimers++] = (TIMER){.id = id,
                                                .cookie = cookie,
                                                .repeat = repeat,
                                                .ms = ms,
                                                .due = now_ms() + ms};
  return id;
}

static void h_clear_timer(void *ctx, int id) {
  CTUI_WM_SCRIPTS *scripts = S;
  for (int i = 0; i < scripts->ntimers; i++) {
    if (scripts->timers[i].id == id) {
      scripts->timers[i] = scripts->timers[--scripts->ntimers];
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
  const CMARKUP_DOM *tree = dom(S);
  return S->current.node >= 0 && tree
             ? pack(tree, cmarkup_dom_deref(tree, S->current))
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
  }

  else if (ctui_wm_page_resolve(S->p, url, abs, sizeof abs) == 0) {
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
static int same_site(const CTUI_WM_SCRIPTS *scripts, const char *url) {
  char a[128];
  char b[128];
  const char *page = scripts->p->cur.url;

  return page && web(page) && web(url) &&
         ctui_wm_cookies_url_site(page, a, sizeof a) == 0 &&
         ctui_wm_cookies_url_site(url, b, sizeof b) == 0 && !strcmp(a, b);
}

/* a header a script may not set (the fetch standard's forbidden ones:
 * the browser's own, or the user's) */
static int forbidden(const char *name, size_t len) {
  static const char *const NAMES[] = {"accept-charset", "accept-encoding",
                                      "connection",     "content-length",
                                      "cookie",         "cookie2",
                                      "date",           "dnt",
                                      "expect",         "host",
                                      "keep-alive",     "origin",
                                      "referer",        "te",
                                      "trailer",        "transfer-encoding",
                                      "upgrade",        "via",
                                      "user-agent",     NULL};
  for (int i = 0; NAMES[i]; i++) {
    if (strlen(NAMES[i]) == len && !strncasecmp(name, NAMES[i], len)) {
      return 1;
    }
  }

  return (len >= 6 && !strncasecmp(name, "proxy-", 6)) ||
         (len >= 4 && !strncasecmp(name, "sec-", 4));
}

/* a method that's a token, GET when none; its upper case into out: 0,
 * or -1 (not one, or one never sent: CONNECT, TRACE, TRACK) */
static int method_of(const char *msg, char *out, size_t cap) {
  msg = msg && *msg ? msg : "GET";
  size_t len = strlen(msg);

  if (len >= cap) {
    return -1;
  }

  for (size_t i = 0; i <= len; i++) {
    char ch = msg[i];
    if (i < len && !((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                     ch == '-' || ch == '_')) {
      return -1;
    }

    out[i] = (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch);
  }

  return strcmp(out, "CONNECT") && strcmp(out, "TRACE") && strcmp(out, "TRACK")
             ? 0
             : -1;
}

static int h_request(void *ctx, const char *method, const char *url,
                     const char *headers, const char *body, size_t len,
                     int cookie) {
  CTUI_WM_SCRIPTS *scripts = S;
  char abs[4096];
  char msg[16];

  if (!dom(scripts) || scripts->closed) {
    return -1;
  }

  if (ctui_wm_page_resolve(scripts->p, url, abs, sizeof abs) != 0 ||
      !same_site(scripts, abs)) {
    ctui_wm_page_msg(scripts->p, CTUI_WM_PAGE_WARN,
                     "request %.200s: refused (only the page's own site "
                     "is asked)",
                     url);
    return -1;
  }

  char why[160];
  /* blocked, but a stand-in answers it (noop.txt, noop.json): the script
   * hears "200, empty" rather than a failure it may not expect */
  const char *standin = ctui_wm_filter_redirect(
      ctui_wm_filter_app(scripts->p->filters), abs, scripts->p->cur.url,
      CTUI_WM_FILTER_XHR, why, sizeof why);
  const char *sbody;
  const char *stype;
  size_t slen;

  if (standin && ctui_wm_filter_resource(standin, &sbody, &slen, &stype) != 0) {
    standin = NULL;
  }

  if (!standin && ctui_wm_filter_match(ctui_wm_filter_app(scripts->p->filters),
                                       abs, scripts->p->cur.url,
                                       CTUI_WM_FILTER_XHR, why, sizeof why)) {
    ctui_wm_page_msg(scripts->p, CTUI_WM_PAGE_WARN,
                     "request %.200s: refused (filter %s)", abs, why);
    ctui_wm_page_blocked_req(scripts->p, 'x', abs, why);
    return -1;
  }

  if (method_of(method, msg, sizeof msg) != 0 || scripts->nasks >= ASKS_MAX) {
    ctui_wm_page_msg(
        scripts->p, CTUI_WM_PAGE_WARN, "request %.200s: refused (%s)", url,
        scripts->nasks >= ASKS_MAX ? "too many at once" : "not a method sent");
    return -1;
  }

  /* its headers: the forbidden ones and a broken line left out, the
   * type as the request's own */
  char *copy = strdup(headers ? headers : "");
  const char *lines[33];
  const char *type = NULL;
  int nl = 0;

  for (char *line = copy, *end; line && *line && nl < 32;
       line = end ? end + 1 : NULL) {
    end = strchr(line, '\n');
    if (end) {
      *end = '\0';
    }

    const char *colon = strchr(line, ':');
    if (!colon || colon == line || strchr(line, '\r') ||
        forbidden(line, (size_t)(colon - line))) {
      continue;
    }

    if (colon - line == 12 && !strncasecmp(line, "content-type", 12)) {
      type = colon + 1 + strspn(colon + 1, " \t");
      continue;
    }

    lines[nl++] = line;
  }

  lines[nl] = NULL;
  int has_body = body && strcmp(msg, "GET") && strcmp(msg, "HEAD");
  CSERVE_HTTP_REQ req = {
      .method = msg,
      .url = abs,
      .content_type =
          has_body ? (type ? type : "text/plain;charset=UTF-8") : NULL,
      .body = has_body ? body : NULL,
      .body_len = has_body ? len : 0,
      .headers = lines,
  };

  if (scripts->nasks == scripts->capasks) {
    int new_cap = scripts->capasks ? scripts->capasks * 2 : 4;
    ASK *x = realloc(scripts->asks, sizeof *x * (size_t)new_cap);

    if (!x) {
      free(copy);
      return -1;
    }

    scripts->asks = x;
    scripts->capasks = new_cap;
  }

  char *text = strdup(abs);
  unsigned id =
      !copy || !text ? 0
      : standin ? ctui_wm_page_request_standin(scripts->p, abs, why, standin)
                : ctui_wm_page_request(scripts->p, &req);

  free(copy);
  if (!id) {
    free(text);
    return -1;
  }

  scripts->asks[scripts->nasks++] =
      (ASK){.id = id, .cookie = cookie, .url = text};
  return 0;
}

static void deliver(CTUI_WM_SCRIPTS *scripts, ASK *ask,
                    CTUI_WM_FETCHED *fetched);

static int h_wait(void *ctx, int cookie, int ms) {
  CTUI_WM_SCRIPTS *scripts = S;
  int i = 0;

  while (i < scripts->nasks && scripts->asks[i].cookie != cookie) {
    i++;
  }

  if (i == scripts->nasks) {
    return -1;
  }

  CTUI_WM_FETCHED fetched;
  int rc = ctui_wm_page_wait(scripts->p, scripts->asks[i].id,
                             ms > 0 && ms < SYNC_MAX_MS ? ms : SYNC_MAX_MS,
                             &fetched);

  if (rc != 1) {
    return rc;
  }

  ASK ask = scripts->asks[i];
  scripts->asks[i] = scripts->asks[--scripts->nasks];
  deliver(scripts, &ask, &fetched); /* inside their run: busy already */

  return 1;
}

static void h_post(void *ctx, const char *url, const char *type,
                   const char *body, size_t len) {
  CTUI_WM_SCRIPTS *scripts = S;
  char abs[4096];

  if (!scripts->ui.post ||
      ctui_wm_page_resolve(scripts->p, url, abs, sizeof abs) != 0 ||
      !same_site(scripts, abs)) {
    ctui_wm_page_msg(scripts->p, CTUI_WM_PAGE_WARN,
                     "form.submit() to %.200s: not sent (only the page's own "
                     "site is sent to)",
                     url);
    return;
  }

  if (ctui_wm_page_post_set(scripts->p, abs, type, body, len) == 0) {
    ctui_wm_page_msg(scripts->p, CTUI_WM_PAGE_INFO,
                     "script sends a form to %.200s", abs);
    scripts->ui.post(scripts->ui.ctx, scripts->p);
  }
}

static void h_focus(void *ctx, CTUI_WM_SCRIPT_NODE node) {
  CTUI_WM_SCRIPTS *scripts = S;
  const CMARKUP_DOM *tree = dom(scripts);
  int count = unpack(tree, node);

  /* only from a field being typed into (Vue's box made again under the
   * typing): otherwise the keys stay the app's -- BeamNG's login box,
   * focused as the page loads, would take `p` */
  if (count > 0 && !scripts->closed && scripts->p->field > 0) {
    scripts->p->focus = cmarkup_dom_ref(tree, count);
    scripts->p->focus_set = 1;
    ctui_wm_page_restyle(scripts->p);
  }
}

static void h_history(void *ctx, int depth) {
  S->pushed = depth > 0 ? depth : 0;
}

static int judge_linked(CTUI_WM_SCRIPTS *scripts, const char *src, char *abs,
                        size_t cap);
static int filtered(CTUI_WM_SCRIPTS *scripts, const char *src, const char *abs);

static int h_load(void *ctx, CTUI_WM_SCRIPT_NODE node, const char *src,
                  int cookie) {
  CTUI_WM_SCRIPTS *scripts = S;
  const CMARKUP_DOM *tree = dom(scripts);
  int count = unpack(tree, node);
  char abs[4096];
  const char *body;
  size_t len;

  if (count < 0 || scripts->closed) {
    return -1;
  }

  int item_count = judge_linked(scripts, src, abs, sizeof abs);
  if (item_count != CTUI_WM_SCRIPTS_FETCH) {
    if (item_count != CTUI_WM_SCRIPTS_SKIP) {
      scripts->refused++;
      ctui_wm_page_msg(scripts->p, CTUI_WM_PAGE_WARN,
                       "script %.200s: not run (only the page's own site's "
                       "scripts are fetched)",
                       src);
    }

    return -1;
  }

  if (filtered(scripts, src, abs)) {
    return -1;
  }

  if (scripts->nloads == scripts->caploads) {
    int new_cap = scripts->caploads ? scripts->caploads * 2 : 8;
    LOAD *x = realloc(scripts->loads, sizeof *x * (size_t)new_cap);

    if (!x) {
      return -1;
    }

    scripts->loads = x;
    scripts->caploads = new_cap;
  }

  char *copy = strdup(abs);
  int got = copy ? ctui_wm_page_script(scripts->p, abs, &body, &len) : -1;

  if (got < 0) {
    free(copy);
    return -1;
  }

  scripts->loads[scripts->nloads++] =
      (LOAD){.at = cmarkup_dom_ref(tree, count), .cookie = cookie, .url = copy};
  scripts->load_ready |= got > 0;
  return 0;
}

static void h_abort(void *ctx, int cookie) {
  CTUI_WM_SCRIPTS *scripts = S;
  for (int i = 0; i < scripts->nasks; i++) {
    if (scripts->asks[i].cookie == cookie) {
      ctui_wm_page_request_drop(scripts->p, scripts->asks[i].id);
      free(scripts->asks[i].url);
      scripts->asks[i] = scripts->asks[--scripts->nasks];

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

  size_t len = (size_t)(h + 3 - url) + strcspn(h + 3, "/?#");
  if (len >= cap) {
    return -1;
  }

  for (size_t i = 0; i < len; i++) {
    out[i] = (char)(url[i] >= 'A' && url[i] <= 'Z' ? url[i] + 32 : url[i]);
  }

  out[len] = '\0';
  return 0;
}

static int h_set_address(void *ctx, const char *url) {
  CTUI_WM_PAGE *page = S->p;
  char abs[4096];
  char page_origin[512];
  char new_origin[512];

  if (!page->cur.url || ctui_wm_page_resolve(page, url, abs, sizeof abs) != 0 ||
      origin_of(page->cur.url, page_origin, sizeof page_origin) != 0 ||
      origin_of(abs, new_origin, sizeof new_origin) != 0 ||
      strcmp(page_origin, new_origin)) {
    ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN,
                     "history: %.200s refused (not the page's origin)", url);
    return -1;
  }

  char *copy = strdup(abs);
  if (!copy) {
    return -1;
  }

  /* its links resolve against it now, unless a <base> says otherwise */
  if (!strcmp(page->base, page->cur.url)) {
    snprintf(page->base, sizeof page->base, "%s", copy);
  }

  free(page->cur.url);
  page->cur.url = copy;
  return 0;
}

/* the media as scripts see them: the viewport in 100 px steps (down, 100
 * at least), its size and matchMedia() alike -- a window's exact size
 * tells it from the crowd's; the page's own @media rules see it whole */
static CMARKUP_CSS_MEDIA script_media(void) {
  CMARKUP_CSS_MEDIA media = cmarkup_media();
  media.width = media.width < 200 ? 100 : media.width / 100 * 100;
  media.height = media.height < 200 ? 100 : media.height / 100 * 100;

  return media;
}

static void h_viewport(void *ctx, int *w, int *h) {
  (void)ctx;
  CMARKUP_CSS_MEDIA media = script_media();

  *w = media.width;
  *h = media.height;
}

static int h_media(void *ctx, const char *query) {
  (void)ctx;
  CMARKUP_CSS_MEDIA media = script_media();
  return cmarkup_css_media_match(query, strlen(query), &media);
}

static char *h_computed(void *ctx, CTUI_WM_SCRIPT_NODE node) {
  CTUI_BUF buf = {0};
  const CMARKUP_DOM *tree = dom(S);
  int count = tree ? unpack(tree, node) : -1;

  if (count < 0 || ctui_wm_page_computed(S->p, count, &buf) != 0) {
    free(buf.s);
    return NULL;
  }

  return buf.s;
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

  CTUI_BUF buf = {0};
  for (const char *line = h; *line;) {
    size_t len = strcspn(line, "\n");
    if (strncasecmp(line, "set-cookie", 10) ||
        (line[10] != ':' && strncasecmp(line + 10, "2:", 2))) {
      ctui_buf_add(&buf, line, len);
      ctui_buf_add(&buf, "\n", 1);
    }

    line += len + (line[len] == '\n');
  }

  if (!buf.s) {
    return strdup("");
  }

  return buf.s;
}

/* request a's result `fetched` handed to the engine (the engine's reply() with
 * the headers, else answer()); a and `fetched` freed */
static void deliver(CTUI_WM_SCRIPTS *scripts, ASK *ask,
                    CTUI_WM_FETCHED *fetched) {
  char *h = scripts->ops->reply ? script_headers(fetched->headers) : NULL;
  if (scripts->ops->reply) {
    CTUI_WM_SCRIPT_REPLY script_reply = {
        .status = fetched->status,
        .type = fetched->type,
        .body = fetched->body ? fetched->body : "",
        .n = fetched->body ? fetched->len : 0,
        .url = fetched->url ? fetched->url : ask->url,
        .err = fetched->err,
        .headers = h};
    scripts->ops->reply(scripts->eng, ask->cookie, &script_reply);
  }

  else if (scripts->ops->answer) {
    scripts->ops->answer(scripts->eng, ask->cookie, fetched->status,
                         fetched->type, fetched->body ? fetched->body : "",
                         fetched->body ? fetched->len : 0,
                         fetched->url ? fetched->url : ask->url, fetched->err);
  }

  free(h);
  ctui_wm_fetched_free(fetched);
  free(ask->url);
}

/* the answers that came handed to their scripts: how many. Its caller
 * holds nothing: `scripts` may be closed by the time it returns (-1) */
static int answer(CTUI_WM_SCRIPTS *scripts) {
  int count = 0;
  for (int i = 0; i < scripts->nasks && !scripts->closed;) {
    CTUI_WM_FETCHED fetched;
    if (!ctui_wm_page_answer(scripts->p, scripts->asks[i].id, &fetched)) {
      i++;
      continue;
    }

    ASK ask = scripts->asks[i];
    scripts->asks[i] = scripts->asks[--scripts->nasks];

    if (!scripts->ops->reply && !scripts->ops->answer) {
      ctui_wm_fetched_free(&fetched);
      free(ask.url);
      continue;
    }

    busy(scripts);
    deliver(scripts, &ask, &fetched);
    count++;

    if (done(scripts)) {
      return -1;
    }
  }

  return count;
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
  ITEM *stored = st ? item(st, S->origin, key) : NULL;
  return stored ? strdup(stored->value) : NULL;
}

static void h_store_set(void *ctx, const char *key, const char *value) {
  CTUI_WM_SCRIPT_STORAGE *st = S->ui.storage;
  if (!st) {
    return;
  }

  ITEM *stored = item(st, S->origin, key);
  if (!value) {
    if (stored) {
      free(stored->origin);
      free(stored->key);
      free(stored->value);
      *stored = st->items[--st->n];
    }

    return;
  }

  char *copy = strdup(value);
  if (!copy) {
    return;
  }

  if (stored) {
    free(stored->value);
    stored->value = copy;
    return;
  }

  if (st->n == st->cap) {
    int cap = st->cap ? st->cap * 2 : 16;
    ITEM *x = realloc(st->items, sizeof *x * (size_t)cap);

    if (!x) {
      free(copy);
      return;
    }

    st->items = x;
    st->cap = cap;
  }

  ITEM *new_item = &st->items[st->n];
  new_item->value = copy;
  new_item->origin = strdup(S->origin);
  new_item->key = strdup(key);

  if (!new_item->origin || !new_item->key) {
    free(new_item->origin);
    free(new_item->key);
    free(new_item->value);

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
static void changed(CTUI_WM_SCRIPTS *scripts, uint32_t was) {
  const CMARKUP_DOM *tree = dom(scripts);
  if (tree && tree->version != was) {
    ctui_wm_page_restyle(scripts->p);
  }
}

static uint32_t version(const CTUI_WM_SCRIPTS *scripts) {
  const CMARKUP_DOM *tree = dom(scripts);
  return tree ? tree->version : 0;
}

CTUI_WM_SCRIPTS *ctui_wm_scripts_open(CTUI_WM_PAGE *page,
                                      const CTUI_WM_SCRIPT_OPS *ops,
                                      const CTUI_WM_SCRIPT_UI *ui,
                                      const char *origin, int budget_ms) {
  if (!ops || !cmarkup_dom(page->view.doc)) {
    return NULL;
  }

  CTUI_WM_SCRIPTS *scripts = calloc(1, sizeof *scripts);
  if (!scripts) {
    return NULL;
  }

  scripts->p = page;
  scripts->tree = page->trees;
  scripts->current.node = -1;
  scripts->ops = ops;

  if (ui) {
    scripts->ui = *ui;
  }

  snprintf(scripts->origin, sizeof scripts->origin, "%s", origin ? origin : "");
  CTUI_WM_SCRIPT_HOST host = {
      .ctx = scripts,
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
  cmarkup_state_make(page->view.doc, &page->form);
  uint32_t was = version(scripts);

  scripts->eng = ops->open(&host, budget_ms > 0 ? budget_ms : 1000);
  if (!scripts->eng) {
    free(scripts);
    return NULL;
  }

  changed(scripts, was);
  return scripts;
}

int ctui_wm_scripts_run(CTUI_WM_SCRIPTS *scripts, const char *src, size_t len,
                        const char *name) {
  if (!dom(scripts) || scripts->closed) {
    return -1;
  }

  uint32_t was = version(scripts);
  busy(scripts);
  int rc = scripts->ops->run(scripts->eng, src, len, name);

  if (done(scripts)) {
    return -1;
  }

  changed(scripts, was);
  return rc;
}

int ctui_wm_scripts_history(const CTUI_WM_SCRIPTS *scripts) {
  return scripts && !scripts->closed && dom(scripts) ? scripts->pushed : 0;
}

int ctui_wm_scripts_back(CTUI_WM_SCRIPTS *scripts) {
  if (!ctui_wm_scripts_history(scripts)) {
    return 0;
  }

  static const char BACK[] = "__historyBack()";
  ctui_wm_scripts_run(scripts, BACK, sizeof BACK - 1, "history");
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

/* what a linked script is to `scripts`: CTUI_WM_SCRIPTS_* of its linked(), -1
 * when its address doesn't resolve; abs: it made absolute */
static int judge_linked(CTUI_WM_SCRIPTS *scripts, const char *src, char *abs,
                        size_t cap) {
  return ctui_wm_page_resolve(scripts->p, src, abs, cap) != 0 ? -1
         : scripts->linked
             ? scripts->linked(scripts->p->cur.url ? scripts->p->cur.url : "",
                               abs)
             : CTUI_WM_SCRIPTS_REFUSE;
}

/* a linked script the filter lists refuse (counted, logged): 1 */
static int filtered(CTUI_WM_SCRIPTS *scripts, const char *src,
                    const char *abs) {
  char why[160];
  const char *standin = ctui_wm_filter_redirect(
      ctui_wm_filter_app(scripts->p->filters), abs, scripts->p->cur.url,
      CTUI_WM_FILTER_SCRIPT, why, sizeof why);
  const char *buf;
  const char *text;
  size_t len;

  if (standin && ctui_wm_filter_resource(standin, &buf, &len, &text) == 0 &&
      strstr(text, "javascript")) {
    return 0; /* its stand-in runs (ctui_wm_page_script() serves it) */
  }

  if (!ctui_wm_filter_match(ctui_wm_filter_app(scripts->p->filters), abs,
                            scripts->p->cur.url, CTUI_WM_FILTER_SCRIPT, why,
                            sizeof why)) {
    return 0;
  }

  scripts->refused++;
  ctui_wm_page_msg(scripts->p, CTUI_WM_PAGE_WARN,
                   "script %.200s: not run (filter %s)", src, why);
  ctui_wm_page_blocked_req(scripts->p, 'j', abs, why);

  return 1;
}

/* the bits of an integrity= hash's name ("sha384-..."), 0 not one */
static int sri_bits(const char *text, size_t len) {
  static const int BITS[] = {256, 384, 512};
  for (int i = 0; i < 3; i++) {
    char name[8];
    snprintf(name, sizeof name, "sha%d-", BITS[i]);

    if (len > 7 && !strncasecmp(text, name, 7)) {
      return BITS[i];
    }
  }

  return 0;
}

/* a base64 digest as integrity= may write it (base64url too, padding or
 * not) the same as ours */
static int sri_same(const char *text, size_t len, const char *ours) {
  size_t text_len = strlen(ours);
  while (text_len && ours[text_len - 1] == '=') {
    text_len--;
  }

  while (len && text[len - 1] == '=') {
    len--;
  }

  if (len != text_len) {
    return 0;
  }

  for (size_t i = 0; i < len; i++) {
    char ch = text[i] == '-' ? '+' : text[i] == '_' ? '/' : text[i];
    if (ch != ours[i]) {
      return 0;
    }
  }

  return 1;
}

int ctui_wm_scripts_integrity(const char *meta, const char *body, size_t len) {
  /* the strongest hash it names decides (Subresource Integrity), any of
   * that kind matching; one naming none we know holds */
  int best = 0;
  for (const char *text = meta; text && *text;) {
    text += strspn(text, " \t\r\n\f");
    size_t text_len = strcspn(text, " \t\r\n\f");
    int bits = sri_bits(text, text_len);

    best = bits > best ? bits : best;
    text += text_len;
  }

  if (!best) {
    return 1;
  }

  unsigned char digest[64];
  size_t dir_len = (size_t)best / 8;

  if (best == 256) {
    ctui_wm_sha256(body, len, digest);
  }

  else if (best == 384) {
    ctui_wm_sha384(body, len, digest);
  }

  else {
    ctui_wm_sha512(body, len, digest);
  }

  char b64[96];
  ctui_util_base64_encode(digest, dir_len, b64, sizeof b64);

  for (const char *text = meta; *text;) {
    text += strspn(text, " \t\r\n\f");
    size_t size = strcspn(text, " \t\r\n\f");

    if (sri_bits(text, size) == best) {
      /* "sha384-VALUE?options": the value */
      size_t value = strcspn(text + 7, "?");
      if (sri_same(text + 7, value < size - 7 ? value : size - 7, b64)) {
        return 1;
      }
    }

    text += size;
  }

  return 0;
}

/* a linked script's bytes, at (its element) checked against its
 * integrity= and the page's cap, then run as at: 1 if it ran */
static int run_linked(CTUI_WM_SCRIPTS *scripts, CMARKUP_DOM_REF at,
                      const char *abs, const char *body, size_t len) {
  const CMARKUP_DOM *tree = dom(scripts);
  int elem = tree ? cmarkup_dom_deref(tree, at) : -1;
  const char *sri =
      elem >= 0 ? cmarkup_dom_attr(tree, elem, "integrity") : NULL;

  if (sri && !ctui_wm_scripts_integrity(sri, body, len)) {
    scripts->refused++;
    ctui_wm_page_msg(scripts->p, CTUI_WM_PAGE_WARN,
                     "script %.200s: not run (its integrity= hash differs)",
                     abs);
    return 0;
  }

  if (scripts->linked_bytes + len > CTUI_WM_SCRIPTS_LINKED_MAX) {
    /* an app's megabytes: not the documents this runs */
    scripts->refused++;
    ctui_wm_page_msg(scripts->p, CTUI_WM_PAGE_WARN,
                     "script %.200s: not run (past %d KB of the page's "
                     "linked scripts: an app's?)",
                     abs, CTUI_WM_SCRIPTS_LINKED_MAX / 1024);
    return 0;
  }

  scripts->linked_bytes += len;
  scripts->ran++;
  CMARKUP_DOM_REF was = scripts->current;

  scripts->current = at;
  ctui_wm_scripts_run(scripts, body, len, abs);
  scripts->current = was;

  return 1;
}

/* the scripts their code put in whose files are in run, in the order it
 * put them, each one's load / error told (__scriptDone). Its caller
 * holds `scripts` (busy). How many */
static int loads_go_on(CTUI_WM_SCRIPTS *scripts) {
  int count = 0;
  scripts->load_ready = 0;

  for (int i = 0; i < scripts->nloads && !scripts->closed;) {
    const char *body = NULL;
    size_t len = 0;
    int got =
        ctui_wm_page_script(scripts->p, scripts->loads[i].url, &body, &len);

    if (got == 0) {
      i++;
      continue;
    }

    LOAD load = scripts->loads[i];
    memmove(&scripts->loads[i], &scripts->loads[i + 1],
            sizeof *scripts->loads * (size_t)(scripts->nloads - i - 1));
    scripts->nloads--;
    int ok =
        got > 0 && body && run_linked(scripts, load.at, load.url, body, len);
    char call[64];

    snprintf(call, sizeof call, "__scriptDone(%d, %d)", load.cookie, ok);
    ctui_wm_scripts_run(scripts, call, strlen(call), "script load");
    free(load.url);
    count++;
  }

  return count;
}

/* run_page()'s scripts run on from where they stopped: to the end (load
 * told), or to a linked one still coming. Its caller holds `scripts` (busy) */
static void go_on(CTUI_WM_SCRIPTS *scripts) {
  scripts->waiting = 0;
  for (; scripts->at < scripts->nqueue && !scripts->closed; scripts->at++) {
    const CMARKUP_DOM *tree = dom(scripts);
    int elem = tree ? cmarkup_dom_deref(tree, scripts->queue[scripts->at]) : -1;

    if (elem < 0) {
      continue;
    }

    const char *src = cmarkup_dom_attr(tree, elem, "src");
    if (src) {
      char abs[4096];
      const char *body = NULL;
      size_t len = 0;
      int item_count = judge_linked(scripts, src, abs, sizeof abs);

      if (item_count == CTUI_WM_SCRIPTS_FETCH && filtered(scripts, src, abs)) {
        continue;
      }

      int got = item_count == CTUI_WM_SCRIPTS_FETCH
                    ? ctui_wm_page_script(scripts->p, abs, &body, &len)
                    : -1;
      if (got == 0) {
        scripts->waiting = 1; /* on again when it's in (tick()) */
        return;
      }

      if (item_count == CTUI_WM_SCRIPTS_SKIP) {
        continue;
      }

      if (got < 0) {
        scripts->refused++;
        ctui_wm_page_msg(scripts->p, CTUI_WM_PAGE_WARN,
                         "script %.200s: not run (only the page's own "
                         "site's scripts are fetched)",
                         src);
      }

      else if (body) {
        run_linked(scripts, scripts->queue[scripts->at], abs, body, len);
      }

      continue;
    }

    CTUI_BUF buf = {0};
    cmarkup_dom_text_content(tree, elem, &buf);
    char name[32];

    snprintf(name, sizeof name, "<script %d>", scripts->at + 1);
    scripts->ran++;
    scripts->current = scripts->queue[scripts->at];
    ctui_wm_scripts_run(scripts, buf.s ? buf.s : "", buf.len, name);
    scripts->current.node = -1;
    free(buf.s);
  }

  free(scripts->queue);
  scripts->queue = NULL;
  scripts->nqueue = scripts->at = 0;

  if (!scripts->running || scripts->closed) {
    return;
  }

  scripts->running = 0;
  static const char LOADED[] = "__loaded()";

  ctui_wm_scripts_run(scripts, LOADED, sizeof LOADED - 1, "load");
  if (!scripts->closed && scripts->ops->memory) {
    /* what a page's scripts cost (the engine's heap; ~0.3 MB of it is
     * the engine and prelude.js before any of the page's) */
    ctui_wm_page_msg(scripts->p, CTUI_WM_PAGE_INFO,
                     "scripts loaded: the engine holds %zu KB",
                     scripts->ops->memory(scripts->eng) / 1024);
  }

  /* laid out again: what they listen to is a stop now */
  if (!scripts->closed) {
    ctui_wm_page_restyle(scripts->p);
  }
}

/* when a document's script runs (run_page()): as it stands, after the
 * document (defer), whenever it's in (async) -- here: after the defer
 * ones. A linked one's attributes only */
enum { AS_PLAIN, AS_DEFER, AS_ASYNC };
static int run_when(const CMARKUP_DOM *dom, int elem) {
  if (!cmarkup_dom_attr(dom, elem, "src")) {
    return AS_PLAIN;
  }

  return cmarkup_dom_attr(dom, elem, "async")   ? AS_ASYNC
         : cmarkup_dom_attr(dom, elem, "defer") ? AS_DEFER
                                                : AS_PLAIN;
}

int ctui_wm_scripts_run_page(CTUI_WM_SCRIPTS *scripts,
                             int (*linked)(const char *page, const char *src)) {
  const CMARKUP_DOM *tree = dom(scripts);
  if (!tree || scripts->running) {
    return 0;
  }

  scripts->linked = linked;
  /* the scripts there are now (one may add more: those aren't run), held
   * by ref: a script can change the tree under the next ones; the linked
   * ones' fetches started as they're met, all at once */
  int cap = 0;

  for (int when = AS_PLAIN; when <= AS_ASYNC; when++) {
    for (int elem = 0; (elem = cmarkup_dom_next(tree, elem, 0, 0)) >= 0;) {
      if (tree->nodes[elem].type != CMARKUP_DOM_ELEM ||
          strcmp(cmarkup_dom_name(tree, elem), "script") ||
          !classic(cmarkup_dom_attr(tree, elem, "type")) ||
          run_when(tree, elem) != when) {
        continue;
      }

      if (scripts->nqueue == cap) {
        int more = cap ? cap * 2 : 8;
        CMARKUP_DOM_REF *x = realloc(scripts->queue, sizeof *x * (size_t)more);

        if (!x) {
          continue; /* without memory: this one left out */
        }

        scripts->queue = x;
        cap = more;
      }

      scripts->queue[scripts->nqueue++] = cmarkup_dom_ref(tree, elem);
      const char *src = cmarkup_dom_attr(tree, elem, "src");
      char abs[4096];
      const char *body;
      size_t len;

      if (src && judge_linked(scripts, src, abs, sizeof abs) ==
                     CTUI_WM_SCRIPTS_FETCH) {
        ctui_wm_page_script(scripts->p, abs, &body, &len);
      }
    }
  }

  scripts->at = 0;
  scripts->running = 1;
  /* closed while one runs: freed after the last */
  busy(scripts);
  go_on(scripts);
  int still = scripts->running;

  done(scripts);
  return still;
}

void ctui_wm_scripts_counts(const CTUI_WM_SCRIPTS *scripts, int *ran,
                            int *refused) {
  *ran = scripts ? scripts->ran : 0;
  *refused = scripts ? scripts->refused : 0;
}

int ctui_wm_scripts_loading(const CTUI_WM_SCRIPTS *scripts) {
  return scripts && scripts->running;
}

long ctui_wm_scripts_next_ms(const CTUI_WM_SCRIPTS *scripts, long long now) {
  long best = scripts->load_ready ? 0 : -1;
  for (int i = 0; i < scripts->ntimers; i++) {
    long long w = scripts->timers[i].due - now;
    w = w < 0 ? 0 : w;
    best = best < 0 || w < best ? (long)w : best;
  }

  return best;
}

int ctui_wm_scripts_tick(CTUI_WM_SCRIPTS *scripts, long long now) {
  /* not into code that's waiting (a dialog's open inside it) */
  if (!dom(scripts) || scripts->busy || scripts->closed) {
    return 0;
  }

  if (scripts->waiting) {
    /* the linked script it waits for may be in: on with the page's */
    busy(scripts);
    go_on(scripts);

    if (done(scripts)) {
      return 0;
    }
  }

  uint32_t was = version(scripts);
  int loaded = 0;

  if (scripts->nloads) {
    busy(scripts);
    loaded = loads_go_on(scripts);

    if (done(scripts)) {
      return loaded;
    }
  }

  int answered = answer(scripts);
  if (answered < 0) {
    return 1;
  }

  /* the due ones as they are now (a timer's code can set more) */
  int due[64];
  int count = 0;
  int fired = answered + loaded;

  for (int i = 0; i < scripts->ntimers && count < 64; i++) {
    if (scripts->timers[i].due <= now) {
      due[count++] = scripts->timers[i].id;
    }
  }

  for (int k = 0; k < count; k++) {
    for (int i = 0; i < scripts->ntimers; i++) {
      TIMER *timer = &scripts->timers[i];
      if (timer->id != due[k]) {
        continue;
      }

      int cookie = timer->cookie;
      if (timer->repeat) {
        timer->due = now + timer->ms;
      }

      else {
        *timer = scripts->timers[--scripts->ntimers];
      }

      busy(scripts);
      scripts->ops->timer(scripts->eng, cookie);
      fired++;

      if (done(scripts)) {
        return fired;
      }

      break;
    }
  }

  changed(scripts, was);
  return fired;
}

int ctui_wm_scripts_stale(const CTUI_WM_SCRIPTS *scripts) {
  return !dom(scripts);
}

void ctui_wm_scripts_resized(CTUI_WM_SCRIPTS *scripts) {
  if (!scripts || scripts->busy || scripts->closed || !dom(scripts)) {
    return;
  }

  static const char RESIZED[] = "__resized()";
  ctui_wm_scripts_run(scripts, RESIZED, sizeof RESIZED - 1, "resize");
}

void ctui_wm_scripts_close(CTUI_WM_SCRIPTS *scripts) {
  if (!scripts || scripts->closed) {
    return;
  }

  scripts->closed = 1;
  if (!scripts->busy) {
    really_close(scripts);
  }
}

static void really_close(CTUI_WM_SCRIPTS *scripts) {
  CMARKUP_DOM *tree = dom(scripts);
  for (int i = 0; i < scripts->nears; i++) {
    EAR *ear = scripts->ears[i];
    int elem = tree ? cmarkup_dom_deref(tree, ear->at) : -1;

    if (!ear->dead && elem >= 0) {
      cmarkup_dom_unlisten(tree, elem, ear->type, heard, ear);
    }

    free(ear);
  }

  free(scripts->ears);
  free(scripts->timers);

  for (int i = 0; i < scripts->nasks; i++) {
    ctui_wm_page_request_drop(scripts->p, scripts->asks[i].id);
    free(scripts->asks[i].url);
  }

  free(scripts->asks);
  for (int i = 0; i < scripts->nloads; i++) {
    free(scripts->loads[i].url);
  }

  free(scripts->loads);
  free(scripts->queue);

  if (scripts->eng) {
    scripts->ops->close(scripts->eng);
  }

  free(scripts);
}
