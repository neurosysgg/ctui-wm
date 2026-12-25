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
static void trim(CTUI_WM_PAGE *page, CTUI_WM_PAGE_SHEET *sheet, int *count,
                 int keep, size_t keep_bytes) {
  for (;;) {
    size_t bytes = 0;
    int victim = -1;

    for (int i = 0; i < *count; i++) {
      const CTUI_WM_PAGE_SHEET *h = &sheet[i];
      bytes += h->len;

      if (!h->job && h->used != page->shows &&
          (victim < 0 || h->used < sheet[victim].used)) {
        victim = i;
      }
    }

    if (victim < 0 || (*count <= keep && bytes <= keep_bytes)) {
      return;
    }

    free(sheet[victim].url);
    free(sheet[victim].body);
    sheet[victim] = sheet[--*count];
  }
}

void ctui_wm_page_sheets_trim(CTUI_WM_PAGE *page) {
  trim(page, page->sheets, &page->nsheets, KEEP_SHEETS, KEEP_SHEET_BYTES);
  trim(page, page->js, &page->njs, KEEP_JS, KEEP_JS_BYTES);
}

/* url's file in a list (*a, *count of *cap) kept, or a new one fetched (kind:
 * the console's; at most max bytes). NULL: no memory, no fetch */
static CTUI_WM_PAGE_SHEET *linked(CTUI_WM_PAGE *page,
                                  CTUI_WM_PAGE_SHEET **sheet, int *count,
                                  int *cap, const char *url, char kind,
                                  size_t max) {
  for (int i = 0; i < *count; i++) {
    if (!strcmp((*sheet)[i].url, url)) {
      return &(*sheet)[i];
    }
  }

  if (*count == *cap) {
    int new_cap = *cap ? *cap * 2 : 16;
    CTUI_WM_PAGE_SHEET *page_sheet =
        realloc(*sheet, (size_t)new_cap * sizeof *page_sheet);

    if (!page_sheet) {
      return NULL;
    }

    *sheet = page_sheet;
    *cap = new_cap;
  }

  CTUI_WM_PAGE_SHEET h = {.url = strdup(url)};
  CSERVE_HTTP_REQ req = {
      .url = url, .timeout_ms = SHEET_TIMEOUT_MS, .max = max};
  char party[256];

  if (!h.url ||
      !(h.job = ctui_wm_page_fetch(
            page, &req, 1, ctui_wm_page_sub_party(page, party),
            kind == 'j' ? CTUI_WM_FILTER_SCRIPT : CTUI_WM_FILTER_STYLESHEET))) {
    free(h.url);
    return NULL;
  }

  ctui_wm_page_req_start(page, kind, url, h.job);
  (*sheet)[*count] = h;
  return &(*sheet)[(*count)++];
}

static CTUI_WM_PAGE_SHEET *sheet_get(CTUI_WM_PAGE *page, const char *url) {
  return linked(page, &page->sheets, &page->nsheets, &page->capsheets, url, 's',
                MAX_SHEET);
}

const char *ctui_wm_page_linked_get(void *ctx, const char *from,
                                    const char *href, size_t *len,
                                    const char **where) {
  LINKED *linked = ctx;
  CTUI_WM_PAGE *page = linked->p;
  char base[4096];
  char url[4096];

  /* an @import is relative to its sheet */
  if (from) {
    snprintf(base, sizeof base, "%s", from);
  }

  else if (!linked->info->base[0] ||
           ctui_wm_url_join(page->cur.url, linked->info->base, base,
                            sizeof base) != 0) {
    snprintf(base, sizeof base, "%s", page->cur.url);
  }

  if (ctui_wm_url_join(base, href, url, sizeof url) != 0 ||
      !ctui_wm_page_may_load(page, url, CTUI_WM_FILTER_STYLESHEET)) {
    return NULL;
  }

  url[ctui_wm_page_no_frag(url)] = '\0';
  CTUI_WM_PAGE_SHEET *h = sheet_get(page, url);

  if (!h) {
    return NULL;
  }

  h->used = page->shows;
  *len = h->len;
  *where = h->url;

  return h->body;
}

/* a sheet the shown page asked for still coming */
static int sheets_waiting(const CTUI_WM_PAGE *page) {
  for (int i = 0; i < page->nsheets; i++) {
    if (page->sheets[i].job && page->sheets[i].used == page->shows) {
      return 1;
    }
  }

  return 0;
}

/* a linked sheet's fetch result: kept, and the shown page parsed again
 * once the last one it waits for is here. 1 if it was one */
int ctui_wm_page_sheet_take(CTUI_WM_PAGE *page, CTUI_WM_FETCHED *fetched) {
  CTUI_WM_PAGE_SHEET *h = NULL;
  for (int i = 0; fetched->id && i < page->nsheets && !h; i++) {
    h = page->sheets[i].job == fetched->id ? &page->sheets[i] : NULL;
  }

  if (!h) {
    return 0;
  }

  h->job = 0;
  ctui_wm_page_req_done(page, fetched);

  /* a missing sheet's error page isn't CSS */
  if (fetched->status == 200 && fetched->body &&
      !ctui_wm_page_type_is(fetched->type, "text/html")) {
    h->body = fetched->body;
    h->len = fetched->len;
    fetched->body = NULL;
  }

  else if (fetched->status == 200) {
    ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN,
                     "stylesheet %.200s: an HTML page, not CSS", h->url);
  }

  else if (fetched->status) {
    ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN, "stylesheet %.200s: HTTP %d",
                     h->url, fetched->status);
  }

  else {
    ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN, "stylesheet %.200s: %s", h->url,
                     fetched->err[0] ? fetched->err : "failed");
  }

  ctui_wm_fetched_free(fetched);
  if (h->used == page->shows && h->body) {
    page->sheets_came = 1;
  }

  if (page->sheets_came && !sheets_waiting(page) && page->cur.body &&
      page->scripted && cmarkup_dom(page->view.doc)) {
    /* its scripts hold the tree (and what they did to it): restyled
     * from it, not parsed again (they'd run again on a new one) */
    page->sheets_came = 0;
    ctui_wm_page_restyle(page);
  }

  else if (page->sheets_came && !sheets_waiting(page) && page->cur.body) {
    /* where it was put, unless the reader has moved since */
    int moved = page->view.top != page->placed_top ||
                page->view.sel != page->placed_sel;
    int refreshes = page->refreshes;

    ctui_wm_page_parse_cur(page, moved ? page->view.top : page->shown_top,
                           moved ? page->view.sel : page->shown_sel);
    page->refreshes = refreshes;
  }

  return 1;
}

/* --- element hiding --- */

const char *ctui_wm_page_hide_css(void *ctx, const CMARKUP_DOM *dom,
                                  size_t *len) {
  LINKED *linked = ctx;
  CTUI_WM_PAGE *web_page = linked->p;
  const CTUI_WM_FILTER *filter = ctui_wm_filter_app(web_page->filters);

  free(web_page->hide_css.s);
  web_page->hide_css = (CTUI_BUF){0};
  web_page->hidden = 0;
  const char *page = web_page->cur.url;

  if (!filter || !page || strncasecmp(page, "http", 4)) {
    return NULL;
  }

  /* the tree's ids and classes, as "#id" / ".class" */
  CTUI_BUF names_buf = {0};
  int count = 0;

  for (int elem = cmarkup_dom_next(dom, 0, 0, 0); elem >= 0;
       elem = cmarkup_dom_next(dom, elem, 0, 0)) {
    const char *id = cmarkup_dom_attr(dom, elem, "id");
    if (id && *id) {
      ctui_buf_printf(&names_buf, "#%s%c", id, 0);
      count++;
    }

    const char *closing = cmarkup_dom_attr(dom, elem, "class");
    while (closing && *closing) {
      size_t text_len = strspn(closing, " \t\n\r\f");
      closing += text_len;
      size_t w = strcspn(closing, " \t\n\r\f");

      if (w) {
        ctui_buf_printf(&names_buf, ".%.*s%c", (int)w, closing, 0);
        count++;
      }

      closing += w;
    }
  }

  const char **names = count ? malloc(sizeof *names * (size_t)count) : NULL;
  for (int i = 0, at = 0; names && i < count; i++) {
    names[i] = names_buf.s + at;
    at += (int)strlen(names_buf.s + at) + 1;
  }

  web_page->hidden = ctui_wm_filter_hide(filter, page, names, names ? count : 0,
                                         &web_page->hide_css);
  free(names);
  free(names_buf.s);
  *len = web_page->hide_css.len;

  return web_page->hidden ? web_page->hide_css.s : NULL;
}

/* --- the user's own sheets --- */

const char *ctui_wm_page_user_css(void *ctx, int i, size_t *len,
                                  const char **name, const char **page) {
  LINKED *linked = ctx;
  const char *url = linked->p->cur.url;
  CTUI_WM_USERSTYLES *us = linked->p->styles;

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

int ctui_wm_page_script(CTUI_WM_PAGE *page, const char *url, const char **body,
                        size_t *len) {
  char url_copy[4096];
  snprintf(url_copy, sizeof url_copy, "%s", url);
  url_copy[ctui_wm_page_no_frag(url_copy)] = '\0';
  /* blocked, with a stand-in: it instead (the trackers' calls a page's
   * own code makes find something) */
  char why[256];
  const char *standin = ctui_wm_filter_redirect(
      ctui_wm_filter_app(page->filters), url_copy, page->cur.url,
      CTUI_WM_FILTER_SCRIPT, why, sizeof why);
  const char *type;

  if (standin && ctui_wm_filter_resource(standin, body, len, &type) == 0 &&
      strstr(type, "javascript")) {
    char said[320];
    snprintf(said, sizeof said, "%s, a stand-in: %s", why, standin);

    if (ctui_wm_page_blocked_req(page, 'j', url_copy, said)) {
      ctui_wm_page_msg(page, CTUI_WM_PAGE_INFO,
                       "script %.200s: %s stands in (%s)", url_copy, standin,
                       why);
    }

    return 1;
  }

  if (!ctui_wm_page_may_load(page, url_copy, CTUI_WM_FILTER_SCRIPT)) {
    return -1;
  }

  CTUI_WM_PAGE_SHEET *h =
      linked(page, &page->js, &page->njs, &page->capjs, url_copy, 'j', MAX_JS);
  if (!h) {
    return -1;
  }

  h->used = page->shows;
  if (h->job) {
    return 0;
  }

  *body = h->body;
  *len = h->len;
  return 1;
}

int ctui_wm_page_script_take(CTUI_WM_PAGE *page, CTUI_WM_FETCHED *fetched) {
  CTUI_WM_PAGE_SHEET *h = NULL;
  for (int i = 0; fetched->id && i < page->njs && !h; i++) {
    h = page->js[i].job == fetched->id ? &page->js[i] : NULL;
  }

  if (!h) {
    return 0;
  }

  h->job = 0;
  ctui_wm_page_req_done(page, fetched);

  /* a missing file's error page isn't JavaScript */
  if (fetched->status == 200 && fetched->body &&
      !ctui_wm_page_type_is(fetched->type, "text/html")) {
    h->body = fetched->body;
    h->len = fetched->len;
    fetched->body = NULL;
  }

  else if (fetched->status == 200) {
    ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN,
                     "script %.200s: an HTML page, not JavaScript", h->url);
  }

  else if (fetched->status) {
    ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN, "script %.200s: HTTP %d", h->url,
                     fetched->status);
  }

  else {
    ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN, "script %.200s: %s", h->url,
                     fetched->err[0] ? fetched->err : "failed");
  }

  ctui_wm_fetched_free(fetched);
  return 1;
}
