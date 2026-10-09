#ifndef CTUI_WM_WEB_USERSTYLES_H
#define CTUI_WM_WEB_USERSTYLES_H

#include <stddef.h>

/* The user's own style sheets (PLAN.md "ctui-web sites and styles", su2):
 * the *.css files of a folder (ctui-web's $XDG_CONFIG_HOME/ctui-web/
 * styles), in name order, added after a page's own sheets as the page's
 * own origin -- Stylus's way: a plain rule of theirs wins at equal
 * specificity, an !important one over the page's plain ones -- each one's
 * @-moz-document blocks judged on the page's address (markup/css.h). The
 * app's: only an app that opened the folder has any (ctui-web; not
 * ctui-mail). A file changed, added or removed is noticed at the next
 * refresh() (a page shown). */

/* $XDG_CONFIG_HOME/ctui-web/styles (~/.config/... without it) into out: 0,
 * or -1 (it doesn't fit, no home) */
int ctui_wm_userstyles_path(char *out, size_t cap);

/* the app's sheets (zeroed to start; its pages point to it) */
typedef struct {
  char *dir;
  struct CTUI_WM_USERSHEET *v;
  int n;
  int off;
} CTUI_WM_USERSTYLES;

/* dir's sheets read into us (missing: none yet), the old ones forgotten:
 * 0, or -1 without memory */
int ctui_wm_userstyles_open(CTUI_WM_USERSTYLES *us, const char *dir);
void ctui_wm_userstyles_close(CTUI_WM_USERSTYLES *us);
/* the folder looked at again: changed, new and removed files taken in.
 * 1 if any did, 0 none (or none opened) */
int ctui_wm_userstyles_refresh(CTUI_WM_USERSTYLES *us);
/* sheet i (from 0, in name order): its text (len bytes; until the next
 * refresh), its file name in *name; NULL past the last, or while they're
 * off */
const char *ctui_wm_userstyles_get(const CTUI_WM_USERSTYLES *us, int i,
                                   size_t *len, const char **name);
/* the sheets on (1, as opened) or off for the session (comparing) */
void ctui_wm_userstyles_set_on(CTUI_WM_USERSTYLES *us, int on);
int ctui_wm_userstyles_on(const CTUI_WM_USERSTYLES *us);
/* how many sheets are read (on or off) */
int ctui_wm_userstyles_count(const CTUI_WM_USERSTYLES *us);

#endif
