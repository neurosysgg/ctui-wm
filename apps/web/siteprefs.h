#ifndef CTUI_WM_WEB_SITEPREFS_H
#define CTUI_WM_WEB_SITEPREFS_H

/* ctui-web's Sites window's rows (PLAN.md "ctui-web sites and styles",
 * sw2): every site ctui-web holds something about, from its three
 * stores -- the cookie jar (a decision, cookies), the scripts' decisions
 * (script-sites) and the filters' trust (the user's filters file, or a
 * subscribed list's exception) -- one row a site, by name; the rows shown
 * narrowed to those holding what's typed. */

#include "web/cookies.h"
#include "webview/scripts.h"

#include <stddef.h>

/* a row's trust: the filters on, off by the user's file (F), off by a
 * subscribed list (not the user's to undo) */
enum {
  CTUI_WM_WEB_FILTERS_ON = 0,
  CTUI_WM_WEB_FILTERS_TRUSTED,
  CTUI_WM_WEB_FILTERS_LISTED,
};

typedef struct {
  char site[256];
  int cookies;     /* CTUI_WM_COOKIES_* */
  int count;       /* its cookies */
  int wanted;      /* refused one while still to be asked about */
  long long lasts; /* the latest Expires among them, 0 all session ones */
  int scripts;     /* CTUI_WM_SCRIPT_SITE_* */
  int filters;     /* CTUI_WM_WEB_FILTERS_* */
} CTUI_WM_WEB_SITEPREF;

typedef struct {
  CTUI_WM_WEB_SITEPREF *all;
  int nall;
  int *shown; /* indexes into all, those holding the filter */
  int nshown;
  char filter[64];
} CTUI_WM_WEB_SITEPREFS;

/* the rows read (the old ones freed; the filter kept) from jar (NULL:
 * none), the scripts' decisions `sites` (scripts.h; NULL: none) and the user's
 * filters file at filters_path (NULL: none; a subscribed list's trust
 * asked of lists, the app's filters, NULL none), at now: 0, or -1 without
 * memory (empty) */
int ctui_wm_web_siteprefs_load(CTUI_WM_WEB_SITEPREFS *siteprefs,
                               CTUI_WM_COOKIES *jar,
                               const CTUI_WM_SCRIPT_SITES *sites,
                               const CTUI_WM_FILTER *lists,
                               const char *filters_path, long long now);
void ctui_wm_web_siteprefs_free(CTUI_WM_WEB_SITEPREFS *siteprefs);
/* the rows shown: those whose site holds text (no case; "" all) */
void ctui_wm_web_siteprefs_filter(CTUI_WM_WEB_SITEPREFS *siteprefs,
                                  const char *text);
/* the shown row of site, -1 none */
int ctui_wm_web_siteprefs_find(const CTUI_WM_WEB_SITEPREFS *siteprefs,
                               const char *site);
/* shown row i, NULL past them */
const CTUI_WM_WEB_SITEPREF *
ctui_wm_web_siteprefs_row(const CTUI_WM_WEB_SITEPREFS *siteprefs, int i);

/* the words a row's columns say */
const char *ctui_wm_web_siteprefs_cookies_word(int policy);
const char *ctui_wm_web_siteprefs_scripts_word(int policy);
const char *ctui_wm_web_siteprefs_filters_word(int filters);
/* when a cookie (or a site's last one) runs out, for a column: "session"
 * for 0, the date (YYYY-MM-DD, local time) else, "in 5 min" within the
 * hour after now */
void ctui_wm_web_siteprefs_when(long long expires, long long now, char *out,
                                size_t cap);

#endif
