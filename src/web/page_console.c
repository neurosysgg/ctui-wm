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

void ctui_wm_page_logs_clear(CTUI_WM_PAGE *page) {
  for (int i = 0; i < page->nreqs; i++) {
    free(page->reqs[i].url);
    free(page->reqs[i].rule);
  }

  page->nreqs = page->nmsgs = 0;
  page->filtered = 0;
}

/* a request started (job 0: failed at once) */
void ctui_wm_page_req_start(CTUI_WM_PAGE *page, char kind, const char *url,
                            unsigned job) {
  if (page->nreqs == CTUI_WM_PAGE_LOG_MAX) {
    free(page->reqs[0].url);
    free(page->reqs[0].rule);
    memmove(page->reqs, page->reqs + 1,
            sizeof *page->reqs * (size_t)(page->nreqs - 1));
    page->nreqs--;
  }

  if (page->nreqs == page->capreqs) {
    int new_cap = page->capreqs ? page->capreqs * 2 : 32;
    CTUI_WM_PAGE_REQ *req = realloc(page->reqs, sizeof *req * (size_t)new_cap);

    if (!req) {
      return;
    }

    page->reqs = req;
    page->capreqs = new_cap;
  }

  page->reqs[page->nreqs++] = (CTUI_WM_PAGE_REQ){.url = strdup(url),
                                                 .job = job,
                                                 .kind = kind,
                                                 .t0 = ctui_wm_page_now_ms(),
                                                 .done = !job};
}

/* a request's answer (`fetched` before it's freed) */
void ctui_wm_page_req_done(CTUI_WM_PAGE *page, const CTUI_WM_FETCHED *fetched) {
  for (int i = page->nreqs - 1; i >= 0; i--) {
    CTUI_WM_PAGE_REQ *req = &page->reqs[i];
    if (req->job == fetched->id && !req->done) {
      req->job = 0;
      req->done = 1;
      req->status = fetched->status;
      req->from = fetched->from;
      req->len = fetched->body ? fetched->len : 0;
      req->ms = ctui_wm_page_now_ms() - req->t0;
      snprintf(req->type, sizeof req->type, "%s", fetched->type);

      /* stopped at a redirect the lists block: that hop's row beside */
      if (fetched->blocked &&
          ctui_wm_page_blocked_req(page, req->kind, fetched->blocked,
                                   fetched->blocked_why)) {
        ctui_wm_page_msg(page, CTUI_WM_PAGE_INFO,
                         "%.200s: redirected to %.200s, blocked (filter %s)",
                         page->reqs[i].url ? page->reqs[i].url : "",
                         fetched->blocked, fetched->blocked_why);
      }

      return;
    }
  }
}

unsigned ctui_wm_page_fetch(CTUI_WM_PAGE *web_page, const CSERVE_HTTP_REQ *req,
                            int cache, const char *party, int type) {
  const char *page = web_page->cur.url ? web_page->cur.url : web_page->want;
  int doc =
      type == CTUI_WM_FILTER_DOCUMENT || type == CTUI_WM_FILTER_SUBDOCUMENT;
  CTUI_WM_FETCH_JUDGE j = {.filter = ctui_wm_filter_app(web_page->filters),
                           .page = doc ? web_page->top : page,
                           .type = type};

  return ctui_wm_fetch_judged(web_page->fx, req, cache, party, &j, web_page);
}

int ctui_wm_page_blocked_req(CTUI_WM_PAGE *page, char kind, const char *url,
                             const char *why) {
  /* once an address: a sheet or a picture is asked for at each showing */
  for (int i = 0; i < page->nreqs; i++) {
    if (page->reqs[i].rule && page->reqs[i].kind == kind && page->reqs[i].url &&
        !strcmp(page->reqs[i].url, url)) {
      return 0;
    }
  }

  ctui_wm_page_req_start(page, kind, url, 0);
  CTUI_WM_PAGE_REQ *req = page->nreqs ? &page->reqs[page->nreqs - 1] : NULL;

  if (req && req->url && !strcmp(req->url, url) && !req->rule) {
    req->rule = strdup(why);
  }

  page->filtered++;
  return 1;
}

int ctui_wm_page_filtered(CTUI_WM_PAGE *page, char kind, const char *url,
                          int type) {
  char why[256];
  return ctui_wm_page_filtered_why(page, kind, url, type, why, sizeof why);
}

int ctui_wm_page_filtered_why(CTUI_WM_PAGE *web_page, char kind,
                              const char *url, int type, char *why,
                              size_t cap) {
  const char *page = web_page->cur.url ? web_page->cur.url : web_page->want;
  if (!type || !ctui_wm_filter_match(ctui_wm_filter_app(web_page->filters), url,
                                     page, type, why, cap)) {
    return 0;
  }

  if (ctui_wm_page_blocked_req(web_page, kind, url, why)) {
    ctui_wm_page_msg(web_page, CTUI_WM_PAGE_INFO, "%.200s: blocked (filter %s)",
                     url, why);
  }

  return 1;
}

void ctui_wm_page_msg(CTUI_WM_PAGE *page, int level, const char *fmt, ...) {
  char text[sizeof page->msgs->text];
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(text, sizeof text, fmt, ap);
  va_end(ap);
  ctui_logf(level == CTUI_WM_PAGE_ERROR  ? E_WRN
            : level == CTUI_WM_PAGE_WARN ? E_INF
                                         : E_DBG,
            "[CTUI_WM:WEB] - %s\n", text);

  if (page->nmsgs == CTUI_WM_PAGE_LOG_MAX) {
    memmove(page->msgs, page->msgs + 1,
            sizeof *page->msgs * (size_t)(page->nmsgs - 1));
    page->nmsgs--;
  }

  if (page->nmsgs == page->capmsgs) {
    int new_cap = page->capmsgs ? page->capmsgs * 2 : 32;
    CTUI_WM_PAGE_MSG *msg = realloc(page->msgs, sizeof *msg * (size_t)new_cap);

    if (!msg) {
      return;
    }

    page->msgs = msg;
    page->capmsgs = new_cap;
  }

  CTUI_WM_PAGE_MSG *page_msg = &page->msgs[page->nmsgs++];
  page_msg->level = level;
  memcpy(page_msg->text, text, sizeof text);
}

/* --- the dev console's styles --- */

/* a sheet the shown page links to, if it's kept (none fetched) */
static const char *kept_get(void *ctx, const char *from, const char *href,
                            size_t *len, const char **where) {
  LINKED *linked = ctx;
  CTUI_WM_PAGE *page = linked->p;
  char base[4096];
  char url[4096];

  if (from) {
    snprintf(base, sizeof base, "%s", from);
  }

  else {
    snprintf(base, sizeof base, "%s", page->base);
  }

  if (ctui_wm_url_join(base, href, url, sizeof url) != 0) {
    return NULL;
  }

  url[ctui_wm_page_no_frag(url)] = '\0';
  for (int i = 0; i < page->nsheets; i++) {
    if (!strcmp(page->sheets[i].url, url) && page->sheets[i].body) {
      *len = page->sheets[i].len;
      *where = page->sheets[i].url;
      return page->sheets[i].body;
    }
  }

  return NULL;
}

void ctui_wm_page_computed_free(CTUI_WM_PAGE *page) {
  if (page->computed) {
    cmarkup_css_styles_free(page->computed);
    free(page->computed);
    page->computed = NULL;
  }
}

int ctui_wm_page_computed(CTUI_WM_PAGE *page, int node, CTUI_BUF *out) {
  const CMARKUP_DOM *dom = page->view.doc ? cmarkup_dom(page->view.doc) : NULL;
  if (!dom || node <= 0 || node >= dom->nnodes ||
      dom->nodes[node].type != CMARKUP_DOM_ELEM) {
    return -1;
  }

  if (!page->computed || page->computed_tree != page->trees ||
      page->computed_version != dom->version) {
    ctui_wm_page_computed_free(page);
    CMARKUP_PAGE info = {0};
    LINKED link_at = {.p = page, .info = &info};
    CMARKUP_CSS_LINKED linked = {
        .get = kept_get, .ctx = &link_at, .user = ctui_wm_page_user_css};
    CMARKUP_CSS_MEDIA media = cmarkup_media();
    CMARKUP_CSS_SHEET **sheets = NULL;
    int count = cmarkup_css_page_sheets(dom, &media, &linked, &sheets);
    page->computed = count >= 0 ? calloc(1, sizeof *page->computed) : NULL;
    int rc = page->computed ? cmarkup_css_cascade(dom, sheets, count, &media,
                                                  page->computed)
                            : -1;

    if (count >= 0) {
      cmarkup_css_sheets_free(sheets, count);
    }

    if (rc != 0) {
      free(page->computed);
      page->computed = NULL;
      return -1;
    }

    page->computed_tree = page->trees;
    page->computed_version = dom->version;
  }

  if (node >= page->computed->n) {
    return -1;
  }

  const CMARKUP_CSS_STYLE *st = &page->computed->el[node];
  static const char *const DISPLAY[] = {"inline",     "block",    "list-item",
                                        "table-cell", "contents", "none"};
  const char *disp = st->display < 6 ? DISPLAY[st->display] : "block";

  if (st->atomic && st->display == CMARKUP_CSS_INLINE) {
    disp = "inline-block";
  }

  static const char *const WHITE_SPACE[] = {"normal", "nowrap", "pre",
                                            "pre-line"};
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
           WHITE_SPACE[st->ws < 4 ? st->ws : 0],
           ALIGN[st->align < 3 ? st->align : 0]);
  ctui_buf_add(out, line, strlen(line));
  return 0;
}

int ctui_wm_page_explain(CTUI_WM_PAGE *page, int node, CTUI_BUF *out) {
  const CMARKUP_DOM *dom = page->view.doc ? cmarkup_dom(page->view.doc) : NULL;
  if (!dom) {
    return -1;
  }

  CMARKUP_PAGE info = {0};
  LINKED link_at = {.p = page, .info = &info};
  CMARKUP_CSS_LINKED linked = {
      .get = kept_get, .ctx = &link_at, .user = ctui_wm_page_user_css};
  CMARKUP_CSS_MEDIA media = cmarkup_media();
  CMARKUP_CSS_SHEET **sheets = NULL;
  int count = cmarkup_css_page_sheets(dom, &media, &linked, &sheets);

  if (count < 0) {
    return -1;
  }

  int rc = cmarkup_css_explain(dom, sheets, count, &media, node, out);
  cmarkup_css_sheets_free(sheets, count);
  return rc;
}
