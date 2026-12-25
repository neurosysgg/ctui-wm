#ifndef CTUI_WM_WEB_OPENTABS_H
#define CTUI_WM_WEB_OPENTABS_H

#include "json/buf.h"

#include <stddef.h>

/* ctui-web's open tabs, kept for the next start (PLAN.md "ctui-web tabs,
 * after v1"; the user's call, session 209: always reopened):
 * $XDG_STATE_HOME/ctui-web/tabs, written whole (atomically, 0600) while
 * ctui-web runs, whenever what it says changed. A line a tab or a page:
 *
 *   ctui-web tabs 1
 *   tab   SHOWN  NAME          the tab shown (1) or not; its window name
 *   back  TOP  SEL  URL  TITLE its pages back, the oldest first,
 *   here  TOP  SEL  URL  TITLE the page it shows,
 *   fwd   TOP  SEL  URL  TITLE its pages forward, the farthest first
 *
 * fields split by tabs (a field's own tabs and line breaks as spaces);
 * TOP / SEL the place left (-1 none). Only the pages' addresses: their
 * bytes are fetched again when they're shown. Two ctui-webs running: the
 * last one to write wins. */

#define CTUI_WM_WEB_OPENTABS_MAX 32   /* tabs read (the browser's most) */
#define CTUI_WM_WEB_OPENTABS_STOPS 50 /* pages each way a tab keeps */

typedef struct {
  char *url, *title;
  int top, sel;
} CTUI_WM_WEB_OPENPAGE;

typedef struct {
  char name[64];
  /* back pages (the oldest first), the one shown, forward ones (the
   * farthest first): pages[here] is the shown one */
  CTUI_WM_WEB_OPENPAGE *pages;
  int n, here;
} CTUI_WM_WEB_OPENTAB;

typedef struct {
  CTUI_WM_WEB_OPENTAB tabs[CTUI_WM_WEB_OPENTABS_MAX];
  int n;
  int shown; /* the tab shown, an index into tabs */
} CTUI_WM_WEB_OPENTABS;

/* $XDG_STATE_HOME/ctui-web/tabs (~/.local/state/... without it) into
 * out: 0, or -1 */
int ctui_wm_web_opentabs_path(char *out, size_t cap);

/* the file's text made a line at a time: its first line, then each tab's
 * line followed by its pages' (where: -1 back, 0 here, 1 forward) */
void ctui_wm_web_opentabs_begin(CTUI_BUF *buf);
void ctui_wm_web_opentabs_tab(CTUI_BUF *buf, int shown, const char *name);
void ctui_wm_web_opentabs_page(CTUI_BUF *buf, int where, const char *url,
                               const char *title, int top, int sel);

/* text[0..len) read into `opentabs` (zeroed to start; what it held freed
 * first): a tab without a page it shows, a line it doesn't know and a file of
 * another version skipped */
void ctui_wm_web_opentabs_parse(CTUI_WM_WEB_OPENTABS *opentabs,
                                const char *text, size_t len);
/* path read into `opentabs` (none: no tabs) */
void ctui_wm_web_opentabs_load(CTUI_WM_WEB_OPENTABS *opentabs,
                               const char *path);
void ctui_wm_web_opentabs_free(CTUI_WM_WEB_OPENTABS *opentabs);
/* text written to path (its folders made, 0700): 0, or -1 */
int ctui_wm_web_opentabs_save(const char *path, const char *text, size_t len);

#endif
