#ifndef CTUI_WM_WEB_HOME_H
#define CTUI_WM_WEB_HOME_H

#include "bookmarks.h"
#include "recent.h"

#include "base/sites.h"
#include "json/buf.h"

#include <stddef.h>

/* ctui-web's home page (PLAN.md n7), about:home: the user's own
 * ~/.config/ctui-web/home.html (plain HTML and CSS, the GeoCities way),
 * else a shipped one. A few made-up elements are expanded into plain
 * HTML before it's parsed, so the rest of the page is free-form:
 *   <ctui-search [site=KEY] [size=N]>   a form: the site searches in a
 *       drop-down (the default one chosen) and a field, sent by GET to
 *       about:search?site=KEY&q=WORDS, which goes to the site's search
 *   <ctui-bookmarks [folder="Title"]>   the bookmarks as nested lists
 *       (one folder's alone)
 *   <ctui-recent [n=10]>                the pages visited lately, newest
 *       first, their site and when
 *   <ctui-counter [digits=6]>           a hit counter (every showing
 *       counts, as theirs did; a reload too)
 * (their closing tags dropped). With the page's folder given, a
 * stylesheet <link> and an <img> by a relative name are read from it
 * (no "..", 2 MB at most) and put in the page: a <style>, a data: URI;
 * a <base> of its folder goes first (unless it has one), so its links
 * reach pages of one's own beside it (file:// URLs). */

typedef struct {
  const CTUI_WM_BOOKMARK *bookmarks;
  int nbookmarks;
  const CTUI_WM_SITES *sites;       /* NULL: a search of no sites */
  const CTUI_WM_WEB_RECENT *recent; /* NULL: none */
  /* <ctui-counter>'s: the count in hits_path, one more each time one is
   * expanded (NULL: hits as it is) */
  const char *hits_path;
  long long hits;
  long long now;   /* Unix seconds: "2 h ago" */
  const char *dir; /* the page's folder, NULL: none */
} CTUI_WM_WEB_HOME;

/* the shipped home page, and the 1997 one to copy from (about:home-90s) */
extern const char ctui_wm_web_home_default[];
extern const char ctui_wm_web_home_90s[];

/* $XDG_CONFIG_HOME/ctui-web/NAME (~/.config/... without it) into out: 0,
 * or -1 */
int ctui_wm_web_home_path(const char *name, char *out, size_t cap);

/* html[0..len) with the elements above expanded, appended to out */
void ctui_wm_web_home_expand(const char *html, size_t len,
                             const CTUI_WM_WEB_HOME *h, CTUI_BUF *out);

/* about:search?site=KEY&q=WORDS (urlencoded, as a form sends it) as the
 * site's search URL into out (no site=, or an unknown one: the default
 * site's): 0, or -1 (not one, no site) */
int ctui_wm_web_home_search(const char *url, const CTUI_WM_SITES *sites,
                            char *out, size_t cap);

/* the counter in path (a number), one more, written back: the new count
 * (1 for a missing or broken file; written or not) */
long long ctui_wm_web_home_hit(const char *path);

#endif
