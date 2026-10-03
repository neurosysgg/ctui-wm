#ifndef CTUI_WM_ICONS_H
#define CTUI_WM_ICONS_H

#include "base/json.h"

#include <poll.h>
#include <sys/types.h>

/* Icons as PNG files, for zones to hand to kitty (ctui's
 * ctui_gfx_kitty_place_file(): kitty decodes the PNG itself). The
 * supervisor resolves them once and caches them under
 * $XDG_CACHE_HOME/ctui-wm/icons:
 *  - an icon name (a tray item's IconName, maybe with its IconThemePath):
 *    the theme path first, then the user's icon theme (icontheme.h); an
 *    absolute path is taken as is;
 *  - an app (a window's desktopFileName and resourceClass): the .desktop
 *    file's Icon=, else those names as icon names;
 *  - a pixmap (a tray item's IconPixmap): written as a PNG right here.
 * PNGs are used as they are; SVGs go through rsvg-convert at 64 px with a
 * stylesheet that gives paths without their own fill a light one, so
 * symbolic icons (black by default) show on a dark panel and colored ones
 * don't change.
 *
 * Lookups run in a forked child (the SVG conversion an `sh -c` in it), one
 * at a time, answers kept for the supervisor's lifetime. A lookup that's still
 * running answers NULL; its end calls changed(), so the caller asks again. */

typedef struct {
  char *key;
  char *path; /* NULL = pending, "" = nothing found */
} CTUI_WM_ICON;

/* a filter app icons go through (the look's period filter, look/filter.h;
 * set by the supervisor, which has the look): the icon's pixels in, size x
 * size RGBA out. Each icon is filtered twice: at size, and half again as
 * big into a sibling file (ctui_wm_icons_big_path()) for cells the small
 * one would sit lost in (16 px in 28x30: a zone takes the 24 px one). */
typedef struct {
  void (*fn)(const unsigned char *src, int w, int h, unsigned char *out,
             int size, void *arg);
  void *arg;
  int size;
  unsigned long long key; /* its settings' hash: in the files' names */
  /* hand-made icons that win over filtering: DIR/NAME.png (NAME the
   * icon name or app id); "" = none */
  char overrides[4096];
} CTUI_WM_ICONS_FILTER;

typedef struct CTUI_WM_ICONS CTUI_WM_ICONS;
struct CTUI_WM_ICONS {
  char dir[4096]; /* the cache */
  char css[4096 + 16];
  CTUI_WM_ICON *icons;
  int count;
  int running; /* the icon a child is looking up, -1 = none */
  pid_t pid;
  int fd;
  CTUI_WM_BUF out;
  CTUI_WM_ICONS_FILTER filter; /* fn NULL: none */
  /* called when a lookup has finished */
  void (*changed)(CTUI_WM_ICONS *ic, void *userdata);
  void *userdata;
};

/* cache under dir (created) */
void ctui_wm_icons_init(CTUI_WM_ICONS *ic, const char *dir);
/* stops a running lookup and forgets everything */
void ctui_wm_icons_free(CTUI_WM_ICONS *ic);

/* the PNG for an icon name (theme_path: an item's own icon dir, "" or NULL
 * for none); NULL while it's looked up or if there's none */
const char *ctui_wm_icons_name(CTUI_WM_ICONS *ic, const char *name,
                               const char *theme_path);
/* the PNG for an app: its .desktop file (app, else cls) or those names */
const char *ctui_wm_icons_app(CTUI_WM_ICONS *ic, const char *app,
                              const char *cls);
/* no lookup running or waiting: a NULL answer now means there's none */
int ctui_wm_icons_idle(const CTUI_WM_ICONS *ic);

/* the filter app icons go through from now on (NULL: none); icons
 * filtered before stay on disk, named by their filter */
void ctui_wm_icons_set_filter(CTUI_WM_ICONS *ic, const CTUI_WM_ICONS_FILTER *f);

/* path (an answer from the calls above) as the filter makes it: a
 * hand-made icon for name first (NULL: none), else the filtered PNG in the
 * cache, made now (once: kept on disk, named by the source's path, size,
 * mtime and the filter); path itself without a filter or if it can't be
 * read. NULL for NULL. */
const char *ctui_wm_icons_filtered(CTUI_WM_ICONS *ic, const char *path,
                                   const char *name);

/* where the bigger sibling of a size px icon at path lives: "X.png" ->
 * "X@N.png", N = size * 3 / 2 (a hand-made icon's too, if its maker drew
 * one); its side, 0 if path doesn't end in .png or out is too small */
int ctui_wm_icons_big_path(const char *path, int size, char *out, size_t cap);

/* the PNG for w x h RGBA pixels, written at once (named by their hash);
 * NULL if it can't be written */
const char *ctui_wm_icons_pixmap(CTUI_WM_ICONS *ic, const unsigned char *rgba,
                                 int w, int h);

/* the PNG for a PNG file's bytes (a menu entry's icon-data), written as
 * is (named by their hash); NULL if they aren't a PNG or can't be written */
const char *ctui_wm_icons_png(CTUI_WM_ICONS *ic, const unsigned char *png,
                              size_t len);

/* w x h RGBA as a PNG file (8-bit RGBA, no filtering, ctui's DEFLATE;
 * past its input cap, ~362x362 px, stored blocks uncompressed); 0 on
 * success */
int ctui_wm_icons_write_png(const char *path, const unsigned char *rgba, int w,
                            int h);

/* the supervisor's poll loop: the running lookup's pipe (0 or 1 fds) */
int ctui_wm_icons_prepare(CTUI_WM_ICONS *ic, struct pollfd *pfds, int cap);
void ctui_wm_icons_dispatch(CTUI_WM_ICONS *ic, const struct pollfd *pfds,
                            int n);

#endif
