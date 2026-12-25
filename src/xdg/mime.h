#ifndef CTUI_WM_MIME_H
#define CTUI_WM_MIME_H

#include "xdg/apps.h"

#include <stddef.h>

/* Opening a file, directory or URL in its default app, instead of
 * xdg-open (which, outside KDE and GNOME, is a shell script guessing at
 * the desktop). The type comes from the target itself (a URL's scheme,
 * a directory) or shared-mime-info's globs2 by name, then a look at the
 * content (text or not); the app from the XDG mime-apps spec's
 * mimeapps.list files (Default Applications, then Added Associations
 * minus Removed ones), then mimeinfo.cache, then the desktop entries'
 * MimeType=, then the type's parents (the subclasses file; text/plain for
 * every text/ type). Used by the launcher (a path), the devices widget
 * (a drive), and `ctui-wm open`. */

/* 1 for "scheme:..." (https:, mailto:, file:, ...), 0 for a path */
int ctui_wm_mime_is_url(const char *target);

/* target's type into out: "x-scheme-handler/https", "inode/directory",
 * "image/png", "text/plain", "application/octet-stream". 0, or -1 for a
 * path that doesn't exist (or doesn't fit). A file: URL counts as its
 * path. */
int ctui_wm_mime_type(const char *target, char *out, size_t cap);

/* name's type by its name alone (shared-mime-info's globs; no look at a
 * file): 0, or -1 if no glob matched */
int ctui_wm_mime_type_of_name(const char *name, char *out, size_t cap);

/* each glob globs2 gives a type matching type_glob ("image/png", or a
 * glob over types: image/ followed by a star), in the files' order, to fn */
void ctui_wm_mime_globs_of(const char *type_glob,
                           void (*fn)(const char *glob, void *userdata),
                           void *ctx);

/* the icon names for type, the best first: shared-mime-info's icons file,
 * the type as "media-subtype", its generic-icons entry or
 * "media-x-generic"; how many were written (at most cap) */
int ctui_wm_mime_icons(const char *type, char out[][64], int cap);

/* the default app for type among apps (installed ones only), or NULL */
const CTUI_WM_APP *ctui_wm_mime_default(const CTUI_WM_APPS *apps,
                                        const char *type);

/* what opening target runs: its default app's Exec with target filled in
 * (*app set; a file: URL passed as its path) or, with no app for it,
 * `xdg-open target` (*app NULL). Free with ctui_wm_apps_argv_free(); NULL
 * for a path that doesn't exist. */
char **ctui_wm_mime_open_argv(const CTUI_WM_APPS *apps, const char *target,
                              const CTUI_WM_APP **app);

/* `ctui-wm open [--print] TARGET`: execs what opening TARGET runs (with
 * --print, prints the type, the app and the command instead) */
int ctui_wm_mime_main(int argc, char **argv);

#endif
