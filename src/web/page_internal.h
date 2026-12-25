#ifndef CTUI_WM_WEB_PAGE_INTERNAL_H
#define CTUI_WM_WEB_PAGE_INTERNAL_H

/* A web page's view (page.h), split by concern: page.c (the history,
 * fetching, showing, links and keys), page_sheets.c (the linked style
 * sheets, the scripts' linked scripts), page_pics.c (the pictures),
 * page_console.c (the dev console's logs and styles). What they share; private
 * to src/web/page*.c. */

#include "web/page.h"

#include <stddef.h>

/* the bytes of this many pages behind or ahead are kept; older ones are
 * fetched again (the cache usually answers) */
#define KEEP_BODIES 8
#define KEEP_BYTES (16u << 20)
#define TIMEOUT_MS 20000
#define MAX_PAGE (16u << 20)
/* linked style sheets: each at most, all kept at most, how many kept */
#define MAX_SHEET (4u << 20)
#define KEEP_SHEET_BYTES (12u << 20)
#define KEEP_SHEETS 64
#define SHEET_TIMEOUT_MS 10000
/* the scripts' linked scripts (scripts.h): the same, by the sheets'
 * timeout */
#define MAX_JS (4u << 20)
#define KEEP_JS_BYTES (8u << 20)
#define KEEP_JS 32
/* pictures: each at most (as it comes), all kept at most (decoded), how
 * many kept, how many of a page's are fetched */
#define MAX_PIC (8u << 20)
#define KEEP_PIC_BYTES (96u << 20)
#define KEEP_PICS 160
#define PICS_ASKED 200
#define PIC_TIMEOUT_MS 20000
/* an animation: its frames' size at most, how many, their bytes at most
 * (the animation cut there) */
#define ANIM_MAX 640
#define ANIM_FRAMES 200
#define ANIM_BYTES (32u << 20)

/* what the markup asks for a sheet by: the page shown and what it says */
typedef struct {
  CTUI_WM_PAGE *p;
  const CMARKUP_PAGE *info;
} LINKED;

/* --- page.c --- */
long long ctui_wm_page_now_ms(void);
const char *ctui_wm_page_sub_party(const CTUI_WM_PAGE *page, char *buf);
/* req fetched for p (ctui_wm_fetch_as() with party), each redirect judged
 * by p's lists as type: a part's for the shown page, a document's
 * (DOCUMENT, SUBDOCUMENT) each hop as a page of its own -- a frame's for
 * its top page (p->top). A hop they block
 * ends it (CTUI_WM_FETCHED.blocked: logged by ctui_wm_page_req_done()) */
/* ctui_wm_page_filtered() with the rule into why (cap bytes) */
int ctui_wm_page_filtered_why(CTUI_WM_PAGE *web_page, char kind,
                              const char *url, int type, char *why, size_t cap);
unsigned ctui_wm_page_fetch(CTUI_WM_PAGE *web_page, const CSERVE_HTTP_REQ *req,
                            int cache, const char *party, int type);
size_t ctui_wm_page_no_frag(const char *url);
int ctui_wm_page_type_is(const char *type, const char *what);
int ctui_wm_page_parse_cur(CTUI_WM_PAGE *page, int top, int sel);

/* --- page_console.c --- */
void ctui_wm_page_computed_free(CTUI_WM_PAGE *page);
void ctui_wm_page_logs_clear(CTUI_WM_PAGE *page);
void ctui_wm_page_req_start(CTUI_WM_PAGE *page, char kind, const char *url,
                            unsigned job);
void ctui_wm_page_req_done(CTUI_WM_PAGE *page, const CTUI_WM_FETCHED *fetched);

/* --- page_sheets.c --- */
void ctui_wm_page_sheets_trim(CTUI_WM_PAGE *page);
/* CMARKUP_CSS_LINKED's hide for the shown page (ctx a LINKED): the
 * filter lists' element hiding for its address and tree (kept in
 * p->hide_css, counted in p->hidden), NULL none */
const char *ctui_wm_page_hide_css(void *ctx, const CMARKUP_DOM *dom,
                                  size_t *len);
/* CMARKUP_CSS_LINKED's user for the shown page (ctx a LINKED): the user's
 * own sheets (web/userstyles.h; the folder looked at again with the
 * first), judged on its address */
const char *ctui_wm_page_user_css(void *ctx, int i, size_t *len,
                                  const char **name, const char **page);
const char *ctui_wm_page_linked_get(void *ctx, const char *from,
                                    const char *href, size_t *len,
                                    const char **where);
int ctui_wm_page_sheet_take(CTUI_WM_PAGE *page, CTUI_WM_FETCHED *fetched);
int ctui_wm_page_script_take(CTUI_WM_PAGE *page, CTUI_WM_FETCHED *fetched);

/* --- page_requests.c --- */
int ctui_wm_page_request_take(CTUI_WM_PAGE *page, CTUI_WM_FETCHED *fetched);
void ctui_wm_page_requests_stop(CTUI_WM_PAGE *page);
void ctui_wm_page_requests_free(CTUI_WM_PAGE *page);
int ctui_wm_page_requests_running(const CTUI_WM_PAGE *page);

/* --- page_pics.c --- */
void ctui_wm_page_pics_trim(CTUI_WM_PAGE *page);
void ctui_wm_page_pic_frames_free(CTUI_WM_PAGE_PIC *pic);
int ctui_wm_page_pics_ask(CTUI_WM_PAGE *page);
int ctui_wm_page_pic_take(CTUI_WM_PAGE *page, CTUI_WM_FETCHED *fetched);

#endif
