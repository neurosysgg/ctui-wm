/* A shown page's scripts (scripts.h): the host's table (plugin.h) over
 * the page's tree, its listeners, timers, dialogs and storage. */
#define _POSIX_C_SOURCE 200809L

#include "webview/scripts.h"

#include "markup/css.h"
#include "markup/markup.h"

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
  CTUI_WM_BUF b = {0};
  if (n >= 0 && d->nodes[n].type == CTUI_WM_DOM_ELEM) {
    const CTUI_WM_DOM_NODE *x = &d->nodes[n];
    for (uint32_t a = x->attr; a < x->attr + x->nattr; a++) {
      const char *nm = d->pool.s + d->attrs[a].name;
      ctui_wm_buf_add(&b, nm, strlen(nm) + 1);
    }
  }
  ctui_wm_buf_add(&b, "", 1);
  return b.s;
}

static char *h_text(void *ctx, CTUI_WM_SCRIPT_NODE h) {
  const CTUI_WM_DOM *d = dom(S);
  int n = unpack(d, h);
  if (n < 0) {
    return NULL;
  }
  CTUI_WM_BUF b = {0};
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
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, "", 0);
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
  int r = s->ops->hear(s->eng, e->cookie, ev->type, pack(d, ev->target),
                       pack(d, ev->node), ev->key);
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

static void h_go(void *ctx, const char *url) {
  char abs[4096];
  if (S->ui.go && ctui_wm_page_resolve(S->p, url, abs, sizeof abs) == 0) {
    ctui_wm_page_msg(S->p, CTUI_WM_PAGE_INFO, "script opens %.200s", abs);
    S->ui.go(S->ui.ctx, abs);
  }
}

/* --- localStorage: the session's, by origin --- */

typedef struct {
  char *origin, *key, *value;
} ITEM;

static ITEM *g_items;
static int g_nitems, g_capitems;

static ITEM *item(const char *origin, const char *key) {
  for (int i = 0; i < g_nitems; i++) {
    if (!strcmp(g_items[i].origin, origin) && !strcmp(g_items[i].key, key)) {
      return &g_items[i];
    }
  }
  return NULL;
}

static char *h_store_get(void *ctx, const char *key) {
  ITEM *it = item(S->origin, key);
  return it ? strdup(it->value) : NULL;
}

static void h_store_set(void *ctx, const char *key, const char *value) {
  ITEM *it = item(S->origin, key);
  if (!value) {
    if (it) {
      free(it->origin);
      free(it->key);
      free(it->value);
      *it = g_items[--g_nitems];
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
  if (g_nitems == g_capitems) {
    int cap = g_capitems ? g_capitems * 2 : 16;
    ITEM *x = realloc(g_items, sizeof *x * (size_t)cap);
    if (!x) {
      free(v);
      return;
    }
    g_items = x;
    g_capitems = cap;
  }
  ITEM *n = &g_items[g_nitems];
  n->value = v;
  n->origin = strdup(S->origin);
  n->key = strdup(key);
  if (!n->origin || !n->key) {
    free(n->origin);
    free(n->key);
    free(n->value);
    return;
  }
  g_nitems++;
}

void ctui_wm_scripts_storage_clear(void) {
  for (int i = 0; i < g_nitems; i++) {
    free(g_items[i].origin);
    free(g_items[i].key);
    free(g_items[i].value);
  }
  free(g_items);
  g_items = NULL;
  g_nitems = g_capitems = 0;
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

int ctui_wm_scripts_run_page(CTUI_WM_SCRIPTS *s, int (*skip)(const char *src)) {
  const CTUI_WM_DOM *d = dom(s);
  if (!d) {
    return 0;
  }
  /* the scripts there are now (one may add more: those aren't run), held
   * by ref: a script can change the tree under the next ones */
  CTUI_WM_DOM_REF *list = NULL;
  int n = 0, cap = 0;
  for (int e = 0; (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0;) {
    if (d->nodes[e].type != CTUI_WM_DOM_ELEM ||
        strcmp(ctui_wm_dom_name(d, e), "script") ||
        !classic(ctui_wm_dom_attr(d, e, "type"))) {
      continue;
    }
    if (n == cap) {
      cap = cap ? cap * 2 : 8;
      CTUI_WM_DOM_REF *x = realloc(list, sizeof *x * (size_t)cap);
      if (!x) {
        break;
      }
      list = x;
    }
    list[n++] = ctui_wm_dom_ref(d, e);
  }
  int ran = 0;
  /* closed while one runs: freed after the last */
  busy(s);
  for (int i = 0; i < n && !s->closed; i++) {
    d = dom(s);
    int e = d ? ctui_wm_dom_deref(d, list[i]) : -1;
    if (e < 0) {
      continue;
    }
    const char *src = ctui_wm_dom_attr(d, e, "src");
    if (src) {
      if (!skip || !skip(src)) {
        ctui_wm_page_msg(s->p, CTUI_WM_PAGE_WARN,
                         "script %.200s: not run (linked scripts aren't "
                         "fetched yet)",
                         src);
      }
      continue;
    }
    CTUI_WM_BUF b = {0};
    ctui_wm_dom_text_content(d, e, &b);
    char name[32];
    snprintf(name, sizeof name, "<script %d>", i + 1);
    ran += ctui_wm_scripts_run(s, b.s ? b.s : "", b.len, name) == 0;
    free(b.s);
  }
  free(list);
  static const char LOADED[] = "__loaded()";
  ctui_wm_scripts_run(s, LOADED, sizeof LOADED - 1, "load");
  /* laid out again: what they listen to is a stop now */
  if (!s->closed) {
    ctui_wm_page_restyle(s->p);
  }
  done(s);
  return ran;
}

long ctui_wm_scripts_next_ms(const CTUI_WM_SCRIPTS *s, long long now) {
  long best = -1;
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
  uint32_t was = version(s);
  /* the due ones as they are now (a timer's code can set more) */
  int due[64], n = 0, fired = 0;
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
  if (s->eng) {
    s->ops->close(s->eng);
  }
  free(s);
}

/* --- a page's scripts as one thing to keep (a frame's, the top page's) --- */

/* url's host (lower case) into host, and where its path starts (*path):
 * 0, or -1 for no scheme://host */
static int url_host(const char *url, char *host, size_t cap,
                    const char **path) {
  const char *h = strstr(url, "://");
  if (!h) {
    return -1;
  }
  h += 3;
  size_t n = strcspn(h, "/?#");
  size_t hn = strcspn(h, ":/?#");
  if (hn == 0 || hn >= cap) {
    return -1;
  }
  for (size_t i = 0; i < hn; i++) {
    host[i] = (char)(h[i] >= 'A' && h[i] <= 'Z' ? h[i] + 32 : h[i]);
  }
  host[hn] = '\0';
  *path = h + n;
  return 0;
}

int ctui_wm_scripts_wikidot_block(const char *url) {
  char host[256];
  const char *path;
  if (!url || url_host(url, host, sizeof host, &path) != 0) {
    return 0;
  }
  size_t n = strlen(host);
  return n > 12 && !strcmp(host + n - 12, ".wdfiles.com") &&
         !strncmp(path, "/local--html/", 13);
}

/* p's document has scripts (a <script>, an on...= attribute) */
static int has_scripts(const CTUI_WM_PAGE *p) {
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  for (int e = 0; d && (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0;) {
    if (d->nodes[e].type != CTUI_WM_DOM_ELEM) {
      continue;
    }
    if (!strcmp(ctui_wm_dom_name(d, e), "script")) {
      return 1;
    }
    const CTUI_WM_DOM_NODE *x = &d->nodes[e];
    for (uint32_t a = x->attr; a < x->attr + x->nattr; a++) {
      if (!strncmp(d->pool.s + d->attrs[a].name, "on", 2)) {
        return 1;
      }
    }
  }
  return 0;
}

/* Wikidot's own script in every block: it tells the page round the frame
 * the frame's height, which we lay out ourselves */
static int skip(const char *src) {
  return strstr(src, "html-block-iframe.js") != NULL;
}

/* the slot back to nothing (its scripts closed) */
void ctui_wm_scripts_slot_drop(CTUI_WM_SCRIPTS_SLOT *slot) {
  ctui_wm_scripts_close(slot->s);
  *slot = (CTUI_WM_SCRIPTS_SLOT){0};
}

int ctui_wm_scripts_slot_judge(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p) {
  if (slot->body != p->cur.body) {
    /* another document shown: judged anew (and asked anew) */
    ctui_wm_scripts_slot_drop(slot);
    slot->body = p->cur.body;
  }
  if (slot->are == CTUI_WM_SCRIPTS_UNJUDGED && p->cur.body && !p->job) {
    /* one shown as "an app" has scripts by what made it one */
    slot->are =
        ctui_wm_scripts_wikidot_block(p->cur.url) && (p->app || has_scripts(p))
            ? CTUI_WM_SCRIPTS_WAITING
            : CTUI_WM_SCRIPTS_NONE;
  }
  return slot->are == CTUI_WM_SCRIPTS_WAITING;
}

/* slot's scripts opened on p (parsed as a scripted page) and run */
static void slot_start(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p) {
  char origin[256] = "", host[200];
  const char *path;
  if (url_host(p->cur.url, host, sizeof host, &path) == 0) {
    snprintf(origin, sizeof origin, "%s://%s",
             strncmp(p->cur.url, "http:", 5) ? "https" : "http", host);
  }
  slot->s = ctui_wm_scripts_open(p, slot->ops, &slot->ui, origin, 1000);
  if (slot->s) {
    ctui_wm_scripts_run_page(slot->s, skip);
  } else {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_ERROR, "scripts: the engine didn't start");
  }
}

void ctui_wm_scripts_slot_decide(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p,
                                 int yes, const CTUI_WM_SCRIPT_OPS *ops,
                                 const CTUI_WM_SCRIPT_UI *ui) {
  if (slot->are != CTUI_WM_SCRIPTS_WAITING) {
    return;
  }
  if (!yes || !ops) {
    slot->are = CTUI_WM_SCRIPTS_DECLINED;
    return;
  }
  slot->are = CTUI_WM_SCRIPTS_RUN;
  slot->ops = ops;
  if (ui) {
    slot->ui = *ui;
  }
  /* parsed again as its markup says (not "an app"), its buttons live */
  p->scripted = 1;
  ctui_wm_page_set_reader(p, p->reader);
  slot->body = p->cur.body;
  slot_start(slot, p);
}

long ctui_wm_scripts_slot_tick(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p,
                               long long now_ms, int *fired) {
  if (slot->are != CTUI_WM_SCRIPTS_RUN || !slot->s) {
    return -1;
  }
  if (slot->body != p->cur.body) {
    /* another document: not this one's scripts */
    ctui_wm_scripts_slot_drop(slot);
    return -1;
  }
  if (ctui_wm_scripts_stale(slot->s)) {
    /* parsed again (a sheet came): it starts over on the new tree -- its
     * scripts run in there, so nothing more now (slot may be gone) */
    ctui_wm_scripts_close(slot->s);
    slot->s = NULL;
    slot_start(slot, p);
    return 0;
  }
  /* a timer's code can open a dialog, and while it waits the slot's owner
   * may go (another page shown): neither touched after the call */
  CTUI_WM_SCRIPTS *s = slot->s;
  long next = ctui_wm_scripts_next_ms(s, now_ms);
  *fired += ctui_wm_scripts_tick(s, now_ms);
  return next;
}
