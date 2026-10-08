#ifndef CTUI_WM_WEB_STYLEEDIT_H
#define CTUI_WM_WEB_STYLEEDIT_H

#include <stddef.h>

/* ctui-web's Edit > Style for This Site... (PLAN.md "ctui-web sites and
 * styles", su3): the file in the user's styles folder (web/userstyles.h)
 * holding the shown page's site's style -- SITE.css (cookies.h's notion
 * of a site) with an empty @-moz-document domain("SITE") block, or, for a
 * local page, local.css with url-prefix("file://") -- made (its folder
 * too) when it isn't there yet. */

/* that file for the page at url in dir, its path into out: 0, or -1 (an
 * address with no site, a path too long, the file can't be made) */
int ctui_wm_web_style_file(const char *dir, const char *url, char *out,
                           size_t cap);

#endif
