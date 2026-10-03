/* a web page's linked style sheets: fetched, kept within a budget, handed
 * to the markup, the page parsed again once they're in (page_internal.h) */
#define _POSIX_C_SOURCE 200809L

#include "web/page_internal.h"

#include "web/url.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- linked style sheets --- */

/* the sheets past the budget dropped, those the shown page didn't ask for
 * first (the oldest of them first); a running one stays */
void ctui_wm_page_sheets_trim(CTUI_WM_PAGE *p) {
  for (;;) {
    size_t bytes = 0;
    int victim = -1;
    for (int i = 0; i < p->nsheets; i++) {
      const CTUI_WM_PAGE_SHEET *h = &p->sheets[i];
      bytes += h->len;
      if (!h->job && h->used != p->shows &&
          (victim < 0 || h->used < p->sheets[victim].used)) {
        victim = i;
      }
    }
    if (victim < 0 ||
        (p->nsheets <= KEEP_SHEETS && bytes <= KEEP_SHEET_BYTES)) {
      return;
    }
    free(p->sheets[victim].url);
    free(p->sheets[victim].body);
    p->sheets[victim] = p->sheets[--p->nsheets];
  }
}

/* url's sheet kept, or a new one fetched (NULL: no memory, no fetch) */
static CTUI_WM_PAGE_SHEET *sheet_get(CTUI_WM_PAGE *p, const char *url) {
  for (int i = 0; i < p->nsheets; i++) {
    if (!strcmp(p->sheets[i].url, url)) {
      return &p->sheets[i];
    }
  }
  if (p->nsheets == p->capsheets) {
    int c = p->capsheets ? p->capsheets * 2 : 16;
    CTUI_WM_PAGE_SHEET *g = realloc(p->sheets, (size_t)c * sizeof *g);
    if (!g) {
      return NULL;
    }
    p->sheets = g;
    p->capsheets = c;
  }
  CTUI_WM_PAGE_SHEET h = {.url = strdup(url)};
  CTUI_WM_HTTP_REQ req = {
      .url = url, .timeout_ms = SHEET_TIMEOUT_MS, .max = MAX_SHEET};
  char party[256];
  if (!h.url || !(h.job = ctui_wm_fetch_as(
                      p->fx, &req, 1, ctui_wm_page_sub_party(p, party), p))) {
    free(h.url);
    return NULL;
  }
  ctui_wm_page_req_start(p, 's', url, h.job);
  p->sheets[p->nsheets] = h;
  return &p->sheets[p->nsheets++];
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
      !ctui_wm_page_may_load(p, url)) {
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
  if (p->sheets_came && !sheets_waiting(p) && p->cur.body) {
    /* where it was put, unless the reader has moved since */
    int moved = p->view.top != p->placed_top || p->view.sel != p->placed_sel;
    int refreshes = p->refreshes;
    ctui_wm_page_parse_cur(p, moved ? p->view.top : p->shown_top,
                           moved ? p->view.sel : p->shown_sel);
    p->refreshes = refreshes;
  }
  return 1;
}
