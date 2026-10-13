/* The requests a page's scripts make (page.h: XMLHttpRequest, fetch() --
 * notes/js-subset.md j1b): sent like the page's sheets (its site's
 * cookies), never cached, kept by the page until the scripts take their
 * results. */
#define _POSIX_C_SOURCE 200809L

#include "web/page_internal.h"

#include "web/filter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the most a reply to one may be */
#define MAX_ANSWER (8u << 20)

unsigned ctui_wm_page_request(CTUI_WM_PAGE *p, const CTUI_WM_HTTP_REQ *req) {
  if (p->nasked == p->capasked) {
    int c = p->capasked ? p->capasked * 2 : 8;
    CTUI_WM_PAGE_ASKED *a = realloc(p->asked, (size_t)c * sizeof *a);
    if (!a) {
      return 0;
    }
    p->asked = a;
    p->capasked = c;
  }
  CTUI_WM_HTTP_REQ r = *req;
  r.timeout_ms = r.timeout_ms ? r.timeout_ms : SHEET_TIMEOUT_MS;
  r.max = MAX_ANSWER;
  char party[256];
  unsigned job = ctui_wm_page_fetch(p, &r, 0, ctui_wm_page_sub_party(p, party),
                                    CTUI_WM_FILTER_XHR);
  if (!job) {
    return 0;
  }
  ctui_wm_page_req_start(p, 'x', req->url, job);
  p->asked[p->nasked++] = (CTUI_WM_PAGE_ASKED){.job = job};
  return job;
}

unsigned ctui_wm_page_request_standin(CTUI_WM_PAGE *p, const char *url,
                                      const char *why, const char *standin) {
  /* its ids from the top down: the fetcher's count up from 1 (process-wide:
   * the pages share fetchers) */
  static unsigned next = 0xfffffff0u;
  const char *body, *type;
  size_t len;
  if (ctui_wm_filter_resource(standin, &body, &len, &type) != 0) {
    return 0;
  }
  if (p->nasked == p->capasked) {
    int c = p->capasked ? p->capasked * 2 : 8;
    CTUI_WM_PAGE_ASKED *a = realloc(p->asked, (size_t)c * sizeof *a);
    if (!a) {
      return 0;
    }
    p->asked = a;
    p->capasked = c;
  }
  CTUI_WM_FETCHED r = {.id = next--, .status = 200, .len = len};
  if (!(r.body = malloc(len + 1))) {
    return 0;
  }
  memcpy(r.body, body, len);
  r.body[len] = '\0';
  snprintf(r.type, sizeof r.type, "%s", type);
  next = next < 0xf0000000u ? 0xfffffff0u : next;
  char said[320];
  snprintf(said, sizeof said, "%s, a stand-in: %s", why, standin);
  ctui_wm_page_blocked_req(p, 'x', url, said);
  ctui_wm_page_msg(p, CTUI_WM_PAGE_INFO, "request %.200s: %s stands in (%s)",
                   url, standin, why);
  p->asked[p->nasked++] = (CTUI_WM_PAGE_ASKED){.job = r.id, .came = 1, .r = r};
  return r.id;
}

int ctui_wm_page_answer(CTUI_WM_PAGE *p, unsigned id, CTUI_WM_FETCHED *r) {
  for (int i = 0; i < p->nasked; i++) {
    if (p->asked[i].job == id && p->asked[i].came) {
      *r = p->asked[i].r;
      p->asked[i] = p->asked[--p->nasked];
      return 1;
    }
  }
  return 0;
}

int ctui_wm_page_wait(CTUI_WM_PAGE *p, unsigned id, int ms,
                      CTUI_WM_FETCHED *r) {
  if (ctui_wm_page_answer(p, id, r)) {
    return 1;
  }
  int i = 0;
  while (i < p->nasked && p->asked[i].job != id) {
    i++;
  }
  if (i == p->nasked) {
    return -1;
  }
  int rc = ctui_wm_fetch_wait(p->fx, id, ms, r);
  if (rc == 1) {
    ctui_wm_page_req_done(p, r);
    p->asked[i] = p->asked[--p->nasked];
  }
  return rc;
}

void ctui_wm_page_request_drop(CTUI_WM_PAGE *p, unsigned id) {
  for (int i = 0; i < p->nasked; i++) {
    if (p->asked[i].job == id) {
      if (p->asked[i].came) {
        ctui_wm_fetched_free(&p->asked[i].r);
      } else {
        ctui_wm_fetch_cancel(p->fx, id);
      }
      p->asked[i] = p->asked[--p->nasked];
      return;
    }
  }
}

int ctui_wm_page_request_take(CTUI_WM_PAGE *p, CTUI_WM_FETCHED *r) {
  for (int i = 0; r->id && i < p->nasked; i++) {
    if (p->asked[i].job == r->id && !p->asked[i].came) {
      ctui_wm_page_req_done(p, r);
      p->asked[i].came = 1;
      p->asked[i].r = *r;
      return 1;
    }
  }
  return 0;
}

void ctui_wm_page_requests_stop(CTUI_WM_PAGE *p) {
  for (int i = 0; i < p->nasked; i++) {
    CTUI_WM_PAGE_ASKED *a = &p->asked[i];
    if (!a->came) {
      /* answered as failed: the script hears so */
      ctui_wm_fetch_cancel(p->fx, a->job);
      a->came = 1;
      a->r = (CTUI_WM_FETCHED){.id = a->job};
      strcpy(a->r.err, "stopped");
    }
  }
}

void ctui_wm_page_requests_free(CTUI_WM_PAGE *p) {
  while (p->nasked) {
    ctui_wm_page_request_drop(p, p->asked[p->nasked - 1].job);
  }
  free(p->asked);
  p->asked = NULL;
  p->capasked = 0;
}

int ctui_wm_page_requests_running(const CTUI_WM_PAGE *p) {
  int n = 0;
  for (int i = 0; i < p->nasked; i++) {
    n += !p->asked[i].came;
  }
  return n;
}
