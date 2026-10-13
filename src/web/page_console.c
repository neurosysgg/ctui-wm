/* a web page's dev console: its requests and messages logged, and why an
 * element looks as it does (page_internal.h) */
#define _POSIX_C_SOURCE 200809L

#include "web/page_internal.h"

#include "web/filter.h"
#include "web/url.h"
#include "json/buf.h"

#include "ctui.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- the dev console's logs --- */

void ctui_wm_page_logs_clear(CTUI_WM_PAGE *p) {
  for (int i = 0; i < p->nreqs; i++) {
    free(p->reqs[i].url);
    free(p->reqs[i].rule);
  }
  p->nreqs = p->nmsgs = 0;
  p->filtered = 0;
}

/* a request started (job 0: failed at once) */
void ctui_wm_page_req_start(CTUI_WM_PAGE *p, char kind, const char *url,
                            unsigned job) {
  if (p->nreqs == CTUI_WM_PAGE_LOG_MAX) {
    free(p->reqs[0].url);
    free(p->reqs[0].rule);
    memmove(p->reqs, p->reqs + 1, sizeof *p->reqs * (size_t)(p->nreqs - 1));
    p->nreqs--;
  }
  if (p->nreqs == p->capreqs) {
    int c = p->capreqs ? p->capreqs * 2 : 32;
    CTUI_WM_PAGE_REQ *g = realloc(p->reqs, sizeof *g * (size_t)c);
    if (!g) {
      return;
    }
    p->reqs = g;
    p->capreqs = c;
  }
  p->reqs[p->nreqs++] = (CTUI_WM_PAGE_REQ){.url = strdup(url),
                                           .job = job,
                                           .kind = kind,
                                           .t0 = ctui_wm_page_now_ms(),
                                           .done = !job};
}

/* a request's answer (r before it's freed) */
void ctui_wm_page_req_done(CTUI_WM_PAGE *p, const CTUI_WM_FETCHED *r) {
  for (int i = p->nreqs - 1; i >= 0; i--) {
    CTUI_WM_PAGE_REQ *q = &p->reqs[i];
    if (q->job == r->id && !q->done) {
      q->job = 0;
      q->done = 1;
      q->status = r->status;
      q->from = r->from;
      q->len = r->body ? r->len : 0;
      q->ms = ctui_wm_page_now_ms() - q->t0;
      snprintf(q->type, sizeof q->type, "%s", r->type);
      /* stopped at a redirect the lists block: that hop's row beside */
      if (r->blocked &&
          ctui_wm_page_blocked_req(p, q->kind, r->blocked, r->blocked_why)) {
        ctui_wm_page_msg(p, CTUI_WM_PAGE_INFO,
                         "%.200s: redirected to %.200s, blocked (filter %s)",
                         p->reqs[i].url ? p->reqs[i].url : "", r->blocked,
                         r->blocked_why);
      }
      return;
    }
  }
}

unsigned ctui_wm_page_fetch(CTUI_WM_PAGE *p, const CTUI_WM_HTTP_REQ *req,
                            int cache, const char *party, int type) {
  const char *page = p->cur.url ? p->cur.url : p->want;
  int doc =
      type == CTUI_WM_FILTER_DOCUMENT || type == CTUI_WM_FILTER_SUBDOCUMENT;
  CTUI_WM_FETCH_JUDGE j = {.filter = ctui_wm_filter_app(p->filters),
                           .page = doc ? p->top : page,
                           .type = type};
  return ctui_wm_fetch_judged(p->fx, req, cache, party, &j, p);
}

int ctui_wm_page_blocked_req(CTUI_WM_PAGE *p, char kind, const char *url,
                             const char *why) {
  /* once an address: a sheet or a picture is asked for at each showing */
  for (int i = 0; i < p->nreqs; i++) {
    if (p->reqs[i].rule && p->reqs[i].kind == kind && p->reqs[i].url &&
        !strcmp(p->reqs[i].url, url)) {
      return 0;
    }
  }
  ctui_wm_page_req_start(p, kind, url, 0);
  CTUI_WM_PAGE_REQ *q = p->nreqs ? &p->reqs[p->nreqs - 1] : NULL;
  if (q && q->url && !strcmp(q->url, url) && !q->rule) {
    q->rule = strdup(why);
  }
  p->filtered++;
  return 1;
}

int ctui_wm_page_filtered(CTUI_WM_PAGE *p, char kind, const char *url,
                          int type) {
  char why[256];
  return ctui_wm_page_filtered_why(p, kind, url, type, why, sizeof why);
}

int ctui_wm_page_filtered_why(CTUI_WM_PAGE *p, char kind, const char *url,
                              int type, char *why, size_t cap) {
  const char *page = p->cur.url ? p->cur.url : p->want;
  if (!type || !ctui_wm_filter_match(ctui_wm_filter_app(p->filters), url, page,
                                     type, why, cap)) {
    return 0;
  }
  if (ctui_wm_page_blocked_req(p, kind, url, why)) {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_INFO, "%.200s: blocked (filter %s)", url,
                     why);
  }
  return 1;
}

void ctui_wm_page_msg(CTUI_WM_PAGE *p, int level, const char *fmt, ...) {
  char text[sizeof p->msgs->text];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(text, sizeof text, fmt, ap);
  va_end(ap);
  ctui_logf(level == CTUI_WM_PAGE_ERROR  ? E_WRN
            : level == CTUI_WM_PAGE_WARN ? E_INF
                                         : E_DBG,
            "[CTUI_WM:WEB] - %s\n", text);
  if (p->nmsgs == CTUI_WM_PAGE_LOG_MAX) {
    memmove(p->msgs, p->msgs + 1, sizeof *p->msgs * (size_t)(p->nmsgs - 1));
    p->nmsgs--;
  }
  if (p->nmsgs == p->capmsgs) {
    int c = p->capmsgs ? p->capmsgs * 2 : 32;
    CTUI_WM_PAGE_MSG *g = realloc(p->msgs, sizeof *g * (size_t)c);
    if (!g) {
      return;
    }
    p->msgs = g;
    p->capmsgs = c;
  }
  CTUI_WM_PAGE_MSG *m = &p->msgs[p->nmsgs++];
  m->level = level;
  memcpy(m->text, text, sizeof text);
}

/* --- the dev console's styles --- */

/* a sheet the shown page links to, if it's kept (none fetched) */
static const char *kept_get(void *ctx, const char *from, const char *href,
                            size_t *len, const char **where) {
  LINKED *l = ctx;
  CTUI_WM_PAGE *p = l->p;
  char base[4096], url[4096];
  if (from) {
    snprintf(base, sizeof base, "%s", from);
  } else {
    snprintf(base, sizeof base, "%s", p->base);
  }
  if (ctui_wm_url_join(base, href, url, sizeof url) != 0) {
    return NULL;
  }
  url[ctui_wm_page_no_frag(url)] = '\0';
  for (int i = 0; i < p->nsheets; i++) {
    if (!strcmp(p->sheets[i].url, url) && p->sheets[i].body) {
      *len = p->sheets[i].len;
      *where = p->sheets[i].url;
      return p->sheets[i].body;
    }
  }
  return NULL;
}

void ctui_wm_page_computed_free(CTUI_WM_PAGE *p) {
  if (p->computed) {
    ctui_wm_css_styles_free(p->computed);
    free(p->computed);
    p->computed = NULL;
  }
}

int ctui_wm_page_computed(CTUI_WM_PAGE *p, int node, CTUI_BUF *out) {
  const CTUI_WM_DOM *d = p->view.doc ? ctui_wm_markup_dom(p->view.doc) : NULL;
  if (!d || node <= 0 || node >= d->nnodes ||
      d->nodes[node].type != CTUI_WM_DOM_ELEM) {
    return -1;
  }
  if (!p->computed || p->computed_tree != p->trees ||
      p->computed_version != d->version) {
    ctui_wm_page_computed_free(p);
    CTUI_WM_MARKUP_PAGE info = {0};
    LINKED l = {.p = p, .info = &info};
    CTUI_WM_CSS_LINKED linked = {
        .get = kept_get, .ctx = &l, .user = ctui_wm_page_user_css};
    CTUI_WM_CSS_MEDIA media = ctui_wm_markup_media();
    CTUI_WM_CSS_SHEET **sheets = NULL;
    int n = ctui_wm_css_page_sheets(d, &media, &linked, &sheets);
    p->computed = n >= 0 ? calloc(1, sizeof *p->computed) : NULL;
    int rc = p->computed
                 ? ctui_wm_css_cascade(d, sheets, n, &media, p->computed)
                 : -1;
    if (n >= 0) {
      ctui_wm_css_sheets_free(sheets, n);
    }
    if (rc != 0) {
      free(p->computed);
      p->computed = NULL;
      return -1;
    }
    p->computed_tree = p->trees;
    p->computed_version = d->version;
  }
  if (node >= p->computed->n) {
    return -1;
  }
  const CTUI_WM_CSS_STYLE *st = &p->computed->el[node];
  static const char *const DISPLAY[] = {"inline",     "block",    "list-item",
                                        "table-cell", "contents", "none"};
  const char *disp = st->display < 6 ? DISPLAY[st->display] : "block";
  if (st->atomic && st->display == CTUI_WM_CSS_INLINE) {
    disp = "inline-block";
  }
  static const char *const WS[] = {"normal", "nowrap", "pre", "pre-line"};
  static const char *const ALIGN[] = {"start", "center", "end"};
  char line[512];
  snprintf(line, sizeof line,
           "display: %s; visibility: %s; color: rgb(%u, %u, %u); "
           "background-color: rgb(%u, %u, %u); font-size: %gpx; "
           "font-weight: %s; font-style: %s; white-space: %s; "
           "text-align: %s",
           disp, st->hidden ? "hidden" : "visible", st->color >> 16 & 255,
           st->color >> 8 & 255, st->color & 255, st->bg >> 16 & 255,
           st->bg >> 8 & 255, st->bg & 255, (double)st->size,
           st->attr & CTUI_ATTR_BOLD ? "700" : "400",
           st->attr & CTUI_ATTR_ITALIC ? "italic" : "normal",
           WS[st->ws < 4 ? st->ws : 0], ALIGN[st->align < 3 ? st->align : 0]);
  ctui_buf_add(out, line, strlen(line));
  return 0;
}

int ctui_wm_page_explain(CTUI_WM_PAGE *p, int node, CTUI_BUF *out) {
  const CTUI_WM_DOM *d = p->view.doc ? ctui_wm_markup_dom(p->view.doc) : NULL;
  if (!d) {
    return -1;
  }
  CTUI_WM_MARKUP_PAGE info = {0};
  LINKED l = {.p = p, .info = &info};
  CTUI_WM_CSS_LINKED linked = {
      .get = kept_get, .ctx = &l, .user = ctui_wm_page_user_css};
  CTUI_WM_CSS_MEDIA media = ctui_wm_markup_media();
  CTUI_WM_CSS_SHEET **sheets = NULL;
  int n = ctui_wm_css_page_sheets(d, &media, &linked, &sheets);
  if (n < 0) {
    return -1;
  }
  int rc = ctui_wm_css_explain(d, sheets, n, &media, node, out);
  ctui_wm_css_sheets_free(sheets, n);
  return rc;
}
