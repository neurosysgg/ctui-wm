#ifndef CTUI_WM_DOCS_H
#define CTUI_WM_DOCS_H

#include <stddef.h>

/* `ctui-wm docs [-c CONFIG] [--viewer=CMD] [--path] [PAGE]`: the manual
 * (the .md files in docs/) in a terminal viewer. PAGE is a file name with
 * or without ".md" ("widgets"), default "index". The viewer is --viewer,
 * else the config's "docs": {"viewer": CMD}, else the first of
 * CTUI_WM_DOCS_VIEWERS installed; CMD is a shell command the page's path
 * is appended to ("nvim -R", "glow -p"). A broken config doesn't stop
 * it: that's when the manual's needed most. --path prints the docs directory instead.
 *
 * The launcher offers it as "ctui-wm manual" (contrib/ctui-wm-docs.desktop,
 * Terminal=true: it opens in a new tab of the terminal zone). */

/* tried in order when nothing's configured */
#define CTUI_WM_DOCS_VIEWERS {"frogmouth", "glow -p", "bat", "less", NULL}

/* argv after "docs"; the viewer's exit status (it replaces us), 1 if
 * there's nothing to show */
int ctui_wm_docs_main(int argc, char **argv);

/* where the manual is: $CTUI_WM_DOCS_DIR, else next to the binary --
 * <bin>/../share/doc/ctui-wm (installed) or <bin>/docs (a build in the
 * repo) -- whichever has an index.md. 0 and out filled, or -1 */
int ctui_wm_docs_dir(const char *exe, char *out, size_t cap);

/* PAGE -> its file in dir ("" = index; ".md" optional): 0 and out
 * filled if it exists, else -1 */
int ctui_wm_docs_page(const char *dir, const char *page, char *out,
                      size_t cap);

/* the viewer command to use: configured if set, else the first of
 * CTUI_WM_DOCS_VIEWERS whose program is on path (a $PATH-style list);
 * NULL if none is */
const char *ctui_wm_docs_viewer(const char *configured, const char *path);

#endif
