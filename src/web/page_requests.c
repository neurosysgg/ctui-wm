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

unsigned ctui_wm_page_request(CTUI_WM_PAGE *page, const CSERVE_HTTP_REQ *req) {
  if (page->nasked == page->capasked) {
    int new_cap = page->capasked ? page->capasked * 2 : 8;
    CTUI_WM_PAGE_ASKED *page_asked =
        realloc(page->asked, (size_t)new_cap * sizeof *page_asked);

    if (!page_asked) {
      return 0;
    }

    page->asked = page_asked;
    page->capasked = new_cap;
  }

  CSERVE_HTTP_REQ http_req = *req;
  http_req.timeout_ms =
      http_req.timeout_ms ? http_req.timeout_ms : SHEET_TIMEOUT_MS;
  http_req.max = MAX_ANSWER;
  char party[256];
  unsigned job = ctui_wm_page_fetch(page, &http_req, 0,
                                    ctui_wm_page_sub_party(page, party),
                                    CTUI_WM_FILTER_XHR);

  if (!job) {
    return 0;
  }

  ctui_wm_page_req_start(page, 'x', req->url, job);
  page->asked[page->nasked++] = (CTUI_WM_PAGE_ASKED){.job = job};
  return job;
}

unsigned ctui_wm_page_request_standin(CTUI_WM_PAGE *page, const char *url,
                                      const char *why, const char *standin) {
  /* its ids from the top down: the fetcher's count up from 1 (process-wide:
   * the pages share fetchers) */
  static unsigned next = 0xfffffff0u;
  const char *body;
  const char *type;
  size_t len;

  if (ctui_wm_filter_resource(standin, &body, &len, &type) != 0) {
    return 0;
  }

  if (page->nasked == page->capasked) {
    int new_cap = page->capasked ? page->capasked * 2 : 8;
    CTUI_WM_PAGE_ASKED *page_asked =
        realloc(page->asked, (size_t)new_cap * sizeof *page_asked);

    if (!page_asked) {
      return 0;
    }

    page->asked = page_asked;
    page->capasked = new_cap;
  }

  CTUI_WM_FETCHED fetched = {.id = next--, .status = 200, .len = len};
  if (!(fetched.body = malloc(len + 1))) {
    return 0;
  }

  memcpy(fetched.body, body, len);
  fetched.body[len] = '\0';
  snprintf(fetched.type, sizeof fetched.type, "%s", type);
  next = next < 0xf0000000u ? 0xfffffff0u : next;
  char said[320];

  snprintf(said, sizeof said, "%s, a stand-in: %s", why, standin);
  ctui_wm_page_blocked_req(page, 'x', url, said);
  ctui_wm_page_msg(page, CTUI_WM_PAGE_INFO, "request %.200s: %s stands in (%s)",
                   url, standin, why);
  page->asked[page->nasked++] =
      (CTUI_WM_PAGE_ASKED){.job = fetched.id, .came = 1, .r = fetched};

  return fetched.id;
}

int ctui_wm_page_answer(CTUI_WM_PAGE *page, unsigned id,
                        CTUI_WM_FETCHED *fetched) {
  for (int i = 0; i < page->nasked; i++) {
    if (page->asked[i].job == id && page->asked[i].came) {
      *fetched = page->asked[i].r;
      page->asked[i] = page->asked[--page->nasked];
      return 1;
    }
  }

  return 0;
}

int ctui_wm_page_wait(CTUI_WM_PAGE *page, unsigned id, int ms,
                      CTUI_WM_FETCHED *fetched) {
  if (ctui_wm_page_answer(page, id, fetched)) {
    return 1;
  }

  int i = 0;
  while (i < page->nasked && page->asked[i].job != id) {
    i++;
  }

  if (i == page->nasked) {
    return -1;
  }

  int rc = ctui_wm_fetch_wait(page->fx, id, ms, fetched);
  if (rc == 1) {
    ctui_wm_page_req_done(page, fetched);
    page->asked[i] = page->asked[--page->nasked];
  }

  return rc;
}

void ctui_wm_page_request_drop(CTUI_WM_PAGE *page, unsigned id) {
  for (int i = 0; i < page->nasked; i++) {
    if (page->asked[i].job == id) {
      if (page->asked[i].came) {
        ctui_wm_fetched_free(&page->asked[i].r);
      }

      else {
        ctui_wm_fetch_cancel(page->fx, id);
      }

      page->asked[i] = page->asked[--page->nasked];
      return;
    }
  }
}

int ctui_wm_page_request_take(CTUI_WM_PAGE *page, CTUI_WM_FETCHED *fetched) {
  for (int i = 0; fetched->id && i < page->nasked; i++) {
    if (page->asked[i].job == fetched->id && !page->asked[i].came) {
      ctui_wm_page_req_done(page, fetched);
      page->asked[i].came = 1;
      page->asked[i].r = *fetched;

      return 1;
    }
  }

  return 0;
}

void ctui_wm_page_requests_stop(CTUI_WM_PAGE *page) {
  for (int i = 0; i < page->nasked; i++) {
    CTUI_WM_PAGE_ASKED *page_asked = &page->asked[i];
    if (!page_asked->came) {
      /* answered as failed: the script hears so */
      ctui_wm_fetch_cancel(page->fx, page_asked->job);
      page_asked->came = 1;
      page_asked->r = (CTUI_WM_FETCHED){.id = page_asked->job};
      strcpy(page_asked->r.err, "stopped");
    }
  }
}

void ctui_wm_page_requests_free(CTUI_WM_PAGE *page) {
  while (page->nasked) {
    ctui_wm_page_request_drop(page, page->asked[page->nasked - 1].job);
  }

  free(page->asked);
  page->asked = NULL;
  page->capasked = 0;
}

int ctui_wm_page_requests_running(const CTUI_WM_PAGE *page) {
  int count = 0;
  for (int i = 0; i < page->nasked; i++) {
    count += !page->asked[i].came;
  }

  return count;
}
