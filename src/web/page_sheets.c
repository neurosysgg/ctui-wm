/* a web page's linked style sheets: fetched, kept within a budget, handed
 * to the markup, the page parsed again once they're in -- and its scripts'
 * linked scripts, fetched and kept the same way (page_internal.h) */
#define _POSIX_C_SOURCE 200809L

#include "web/page_internal.h"

#include "markup/dom.h"
#include "web/filter.h"
#include "web/url.h"
#include "web/userstyles.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* --- linked style sheets --- */

/* the files of a list (sheets, scripts) past the budget dropped, those
 * the shown page didn't ask for first (the oldest of them first); a
 * running one stays */
static void trim(CTUI_WM_PAGE *p, CTUI_WM_PAGE_SHEET *a, int *n, int keep,
                 size_t keep_bytes) {
  for (;;) {
    size_t bytes = 0;
    int victim = -1;
    for (int i = 0; i < *n; i++) {
      const CTUI_WM_PAGE_SHEET *h = &a[i];
      bytes += h->len;
      if (!h->job && h->used != p->shows &&
          (victim < 0 || h->used < a[victim].used)) {
        victim = i;
      }
    }
    if (victim < 0 || (*n <= keep && bytes <= keep_bytes)) {
      return;
    }
    free(a[victim].url);
    free(a[victim].body);
    a[victim] = a[--*n];
  }
}

void ctui_wm_page_sheets_trim(CTUI_WM_PAGE *p) {
  trim(p, p->sheets, &p->nsheets, KEEP_SHEETS, KEEP_SHEET_BYTES);
  trim(p, p->js, &p->njs, KEEP_JS, KEEP_JS_BYTES);
}

/* url's file in a list (*a, *n of *cap) kept, or a new one fetched (kind:
 * the console's; at most max bytes). NULL: no memory, no fetch */
static CTUI_WM_PAGE_SHEET *linked(CTUI_WM_PAGE *p, CTUI_WM_PAGE_SHEET **a,
                                  int *n, int *cap, const char *url, char kind,
                                  size_t max) {
  for (int i = 0; i < *n; i++) {
    if (!strcmp((*a)[i].url, url)) {
      return &(*a)[i];
    }
  }
  if (*n == *cap) {
    int c = *cap ? *cap * 2 : 16;
    CTUI_WM_PAGE_SHEET *g = realloc(*a, (size_t)c * sizeof *g);
    if (!g) {
      return NULL;
    }
    *a = g;
    *cap = c;
  }
  CTUI_WM_PAGE_SHEET h = {.url = strdup(url)};
  CTUI_WM_HTTP_REQ req = {
      .url = url, .timeout_ms = SHEET_TIMEOUT_MS, .max = max};
  char party[256];
  if (!h.url ||
      !(h.job = ctui_wm_page_fetch(p, &req, 1, ctui_wm_page_sub_party(p, party),
                                   kind == 'j' ? CTUI_WM_FILTER_SCRIPT
                                               : CTUI_WM_FILTER_STYLESHEET))) {
    free(h.url);
    return NULL;
  }
  ctui_wm_page_req_start(p, kind, url, h.job);
  (*a)[*n] = h;
  return &(*a)[(*n)++];
}

static CTUI_WM_PAGE_SHEET *sheet_get(CTUI_WM_PAGE *p, const char *url) {
  return linked(p, &p->sheets, &p->nsheets, &p->capsheets, url, 's', MAX_SHEET);
}

const char *ctui_wm_page_linked_get(void *ctx, const char *from,
                                    const char *href, size_t *len,
                                    const char **where) {
  LINKED *l = ctx;
  CTUI_WM_PAGE *p = l->p;
  char base[4096], url[4096];
  /* an @import is relative to its sheet */
  if (from) {
    snprintf(base, sizeof base, "%s", from);
  } else if (!l->info->base[0] || ctui_wm_url_join(p->cur.url, l->info->base,
                                                   base, sizeof base) != 0) {
    snprintf(base, sizeof base, "%s", p->cur.url);
  }
  if (ctui_wm_url_join(base, href, url, sizeof url) != 0 ||
      !ctui_wm_page_may_load(p, url, CTUI_WM_FILTER_STYLESHEET)) {
    return NULL;
  }
  url[ctui_wm_page_no_frag(url)] = '\0';
  CTUI_WM_PAGE_SHEET *h = sheet_get(p, url);
  if (!h) {
    return NULL;
  }
  h->used = p->shows;
  *len = h->len;
  *where = h->url;
  return h->body;
}

/* a sheet the shown page asked for still coming */
static int sheets_waiting(const CTUI_WM_PAGE *p) {
  for (int i = 0; i < p->nsheets; i++) {
    if (p->sheets[i].job && p->sheets[i].used == p->shows) {
      return 1;
    }
  }
  return 0;
}

/* a linked sheet's fetch result: kept, and the shown page parsed again
 * once the last one it waits for is here. 1 if it was one */
int ctui_wm_page_sheet_take(CTUI_WM_PAGE *p, CTUI_WM_FETCHED *r) {
  CTUI_WM_PAGE_SHEET *h = NULL;
  for (int i = 0; r->id && i < p->nsheets && !h; i++) {
    h = p->sheets[i].job == r->id ? &p->sheets[i] : NULL;
  }
  if (!h) {
    return 0;
  }
  h->job = 0;
  ctui_wm_page_req_done(p, r);
  /* a missing sheet's error page isn't CSS */
  if (r->status == 200 && r->body &&
      !ctui_wm_page_type_is(r->type, "text/html")) {
    h->body = r->body;
    h->len = r->len;
    r->body = NULL;
  } else if (r->status == 200) {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN,
                     "stylesheet %.200s: an HTML page, not CSS", h->url);
  } else if (r->status) {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "stylesheet %.200s: HTTP %d", h->url,
                     r->status);
  } else {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "stylesheet %.200s: %s", h->url,
                     r->err[0] ? r->err : "failed");
  }
  ctui_wm_fetched_free(r);
  if (h->used == p->shows && h->body) {
    p->sheets_came = 1;
  }
  if (p->sheets_came && !sheets_waiting(p) && p->cur.body && p->scripted &&
      ctui_wm_markup_dom(p->view.doc)) {
    /* its scripts hold the tree (and what they did to it): restyled
     * from it, not parsed again (they'd run again on a new one) */
    p->sheets_came = 0;
    ctui_wm_page_restyle(p);
  } else if (p->sheets_came && !sheets_waiting(p) && p->cur.body) {
    /* where it was put, unless the reader has moved since */
    int moved = p->view.top != p->placed_top || p->view.sel != p->placed_sel;
    int refreshes = p->refreshes;
    ctui_wm_page_parse_cur(p, moved ? p->view.top : p->shown_top,
                           moved ? p->view.sel : p->shown_sel);
    p->refreshes = refreshes;
  }
  return 1;
}

/* --- element hiding --- */

const char *ctui_wm_page_hide_css(void *ctx, const CTUI_WM_DOM *d,
                                  size_t *len) {
  LINKED *l = ctx;
  CTUI_WM_PAGE *p = l->p;
  const CTUI_WM_FILTER *f = ctui_wm_filter_app(p->filters);
  free(p->hide_css.s);
  p->hide_css = (CTUI_BUF){0};
  p->hidden = 0;
  const char *page = p->cur.url;
  if (!f || !page || strncasecmp(page, "http", 4)) {
    return NULL;
  }
  /* the tree's ids and classes, as "#id" / ".class" */
  CTUI_BUF nb = {0};
  int n = 0;
  for (int e = ctui_wm_dom_next(d, 0, 0, 0); e >= 0;
       e = ctui_wm_dom_next(d, e, 0, 0)) {
    const char *id = ctui_wm_dom_attr(d, e, "id");
    if (id && *id) {
      ctui_buf_printf(&nb, "#%s%c", id, 0);
      n++;
    }
    const char *cl = ctui_wm_dom_attr(d, e, "class");
    while (cl && *cl) {
      size_t sp = strspn(cl, " \t\n\r\f");
      cl += sp;
      size_t w = strcspn(cl, " \t\n\r\f");
      if (w) {
        ctui_buf_printf(&nb, ".%.*s%c", (int)w, cl, 0);
        n++;
      }
      cl += w;
    }
  }
  const char **names = n ? malloc(sizeof *names * (size_t)n) : NULL;
  for (int i = 0, at = 0; names && i < n; i++) {
    names[i] = nb.s + at;
    at += (int)strlen(nb.s + at) + 1;
  }
  p->hidden = ctui_wm_filter_hide(f, page, names, names ? n : 0, &p->hide_css);
  free(names);
  free(nb.s);
  *len = p->hide_css.len;
  return p->hidden ? p->hide_css.s : NULL;
}

/* --- the user's own sheets --- */

const char *ctui_wm_page_user_css(void *ctx, int i, size_t *len,
                                  const char **name, const char **page) {
  LINKED *l = ctx;
  const char *url = l->p->cur.url;
  CTUI_WM_USERSTYLES *us = l->p->styles;
  if (!url || !us) {
    return NULL;
  }
  if (i == 0) {
    ctui_wm_userstyles_refresh(us);
  }
  *page = url;
  return ctui_wm_userstyles_get(us, i, len, name);
}

/* --- the scripts' linked scripts --- */

int ctui_wm_page_script(CTUI_WM_PAGE *p, const char *url, const char **body,
                        size_t *len) {
  char u[4096];
  snprintf(u, sizeof u, "%s", url);
  u[ctui_wm_page_no_frag(u)] = '\0';
  /* blocked, with a stand-in: it instead (the trackers' calls a page's
   * own code makes find something) */
  char why[256];
  const char *standin =
      ctui_wm_filter_redirect(ctui_wm_filter_app(p->filters), u, p->cur.url,
                              CTUI_WM_FILTER_SCRIPT, why, sizeof why);
  const char *type;
  if (standin && ctui_wm_filter_resource(standin, body, len, &type) == 0 &&
      strstr(type, "javascript")) {
    char said[320];
    snprintf(said, sizeof said, "%s, a stand-in: %s", why, standin);
    if (ctui_wm_page_blocked_req(p, 'j', u, said)) {
      ctui_wm_page_msg(p, CTUI_WM_PAGE_INFO, "script %.200s: %s stands in (%s)",
                       u, standin, why);
    }
    return 1;
  }
  if (!ctui_wm_page_may_load(p, u, CTUI_WM_FILTER_SCRIPT)) {
    return -1;
  }
  CTUI_WM_PAGE_SHEET *h = linked(p, &p->js, &p->njs, &p->capjs, u, 'j', MAX_JS);
  if (!h) {
    return -1;
  }
  h->used = p->shows;
  if (h->job) {
    return 0;
  }
  *body = h->body;
  *len = h->len;
  return 1;
}

int ctui_wm_page_script_take(CTUI_WM_PAGE *p, CTUI_WM_FETCHED *r) {
  CTUI_WM_PAGE_SHEET *h = NULL;
  for (int i = 0; r->id && i < p->njs && !h; i++) {
    h = p->js[i].job == r->id ? &p->js[i] : NULL;
  }
  if (!h) {
    return 0;
  }
  h->job = 0;
  ctui_wm_page_req_done(p, r);
  /* a missing file's error page isn't JavaScript */
  if (r->status == 200 && r->body &&
      !ctui_wm_page_type_is(r->type, "text/html")) {
    h->body = r->body;
    h->len = r->len;
    r->body = NULL;
  } else if (r->status == 200) {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN,
                     "script %.200s: an HTML page, not JavaScript", h->url);
  } else if (r->status) {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "script %.200s: HTTP %d", h->url,
                     r->status);
  } else {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "script %.200s: %s", h->url,
                     r->err[0] ? r->err : "failed");
  }
  ctui_wm_fetched_free(r);
  return 1;
}
