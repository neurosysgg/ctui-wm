#ifndef CTUI_WM_WEB_RECENT_H
#define CTUI_WM_WEB_RECENT_H

#include <stddef.h>

/* The pages visited lately, with their titles, for the home page's
 * <ctui-recent> (PLAN.md n7; the visited file keeps no titles):
 * $XDG_STATE_HOME/ctui-web/recent, a line a page, newest first
 * ("SECONDS\tURL\tTITLE"), at most CTUI_WM_WEB_RECENT_MAX, a URL once
 * (its latest visit). Each add reads the file again and writes it whole
 * (atomically, 0600): another ctui-web's adds meanwhile are kept. */

#define CTUI_WM_WEB_RECENT_MAX 100

typedef struct {
  long long when; /* Unix seconds */
  char *url, *title;
} CTUI_WM_WEB_RECENT_PAGE;

typedef struct {
  CTUI_WM_WEB_RECENT_PAGE p[CTUI_WM_WEB_RECENT_MAX];
  int n;
  char path[4096]; /* "" = memory only */
} CTUI_WM_WEB_RECENT;

/* $XDG_STATE_HOME/ctui-web/recent (~/.local/state/... without it) into
 * out: 0, or -1 */
int ctui_wm_web_recent_path(char *out, size_t cap);

/* `recent` loaded from path (NULL: memory only; a missing file is none) */
void ctui_wm_web_recent_open(CTUI_WM_WEB_RECENT *recent, const char *path);
void ctui_wm_web_recent_free(CTUI_WM_WEB_RECENT *recent);
/* text[0..len) (the file's lines) read into `recent` (emptied first) */
void ctui_wm_web_recent_parse(CTUI_WM_WEB_RECENT *recent, const char *text,
                              size_t len);

/* url (its fragment dropped) visited at now, titled title (NULL or "":
 * the URL): on top, its older visit gone, the oldest past the most
 * dropped; written. 0, or -1 (no memory, not written) */
int ctui_wm_web_recent_add(CTUI_WM_WEB_RECENT *recent, const char *url,
                           const char *title, long long now);

/* pages (another browser's history: in[0..count), their times their last
 * visits) merged into the file as it is now: by time, newest first, a URL
 * once (its latest), the most kept; written once. 0, or -1 (no memory,
 * not written) */
int ctui_wm_web_recent_merge(CTUI_WM_WEB_RECENT *recent,
                             const CTUI_WM_WEB_RECENT_PAGE *in, int count);

#endif
