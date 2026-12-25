#ifndef CTUI_WM_ZONE_INTERNAL_H
#define CTUI_WM_ZONE_INTERNAL_H

/* the zone process's pieces, shared between the zone/ sources (zone.c: the zone
 * app; build.c: ctui_wm_build() and what it adds to a widget; builders.c:
 * the built-in widgets; overlay.c: the popups). Private: nothing else
 * includes this; the public side is zone/zone.h. */

#include "zone/zone.h"

#include "link/link.h"
#include "look/drawn.h"
#include "look/look.h"

/* a one-row widget that pops up its full form when clicked (build.c) */
#define CTUI_WM_ZONE_OPENERS 16
typedef struct {
  CTUI_WIDGET *widget;
  const char *name; /* one of build.c's POPUP_WIDGETS */
  int index;        /* its content's, in the zone */
} CTUI_WM_ZONE_OPENER;

/* the zone process's state, one object: a process runs one zone (or one
 * popup), and the builders (CTUI_WM_BUILDER, a plugin's widget slot) have
 * no context to carry it. Where the tree being built runs -- the config
 * (what a plugin widget's plugin gets), the screen and zone (for builders
 * that need to know) -- and what building it and running it keep */
typedef struct {
  const CTUI_WM_CONFIG *cfg;
  const char *screen, *zone;
  char where[160]; /* "SCREEN/ZONE", the widgets' name for it */
  /* build.c: the content objects built so far (the next one's index for
   * ctui_wm_content_nth()), the popup openers */
  int build_count;
  CTUI_WM_ZONE_OPENER openers[CTUI_WM_ZONE_OPENERS];
  int opener_count;
  /* builders.c: building a "wells" split's children (a window list
   * leaves its own list box out: the well is one) */
  int in_well;
  /* zone.c: what the root's layout was (a split's: it runs after the
   * root fills the panel); the box's and the window's size (logical px,
   * 0 = unknown / from the cells; scale 0 = none given); the face drawn
   * under the root (its own render, its bar's sides), or as the window's
   * background image (background: redrawn when the box changes) */
  void (*root_layout)(CTUI_WIDGET *, CTUI_COMPOSITOR *);
  struct {
    int w, h;
    double scale;
  } box, window;
  struct {
    void (*render)(CTUI_WIDGET *, CTUI_COMPOSITOR *);
    CTUI_DRAWN_UNDER under;
    int sides; /* CTUI_LOOK_CTL_BAR's */
    int background;
    int pad[4]; /* the zone's padding in logical px (a link's host insets
                 * the cells by it): top, right, bottom, left */
  } face;
  /* zone.c: drawn through ctui's link (fd >= 0, ctui_wm_zone_set_link()),
   * open once the run starts; its first grid */
  struct {
    int fd;
    CTUI_LINK *link;
    int rows, cols;
  } link;
} CTUI_WM_ZONE_HERE;
extern CTUI_WM_ZONE_HERE ctui_wm_zone_here;

/* the link on ctui_wm_zone_here.link.fd opened in ctui_init()'s place (an
 * overlay's too): its first grid, images through it as a kitty's. 0, or
 * -1 (logged) */
int ctui_wm_zone_link_open(const char *screen, const char *zone, int verbosity);

/* a fresh build of screen/zone from `config`: sets ctui_wm_zone_here, restarts
 * the content count (ctui_wm_content_nth()) and the popup openers */
void ctui_wm_zone_begin(const CTUI_WM_CONFIG *config, const char *screen,
                        const char *zone);

/* the config's "look" as this process's (widgets/drawn.h): what
 * ctui_wm_zone_begin() does for a zone, the overlays call it alone */
void ctui_wm_zone_set_look(const CTUI_WM_CONFIG *config);
/* our kitty window in the look's colours (OSC 11 / 10: the `role` as its
 * background, the look's text; its padding and every cell on the default
 * take them): the look, or NULL without one (or kitty's images) -- the
 * bars and the backdrop in the face, the popups' frames on the dark
 * (zone.c) */
const CTUI_LOOK *ctui_wm_zone_look_colours(int role);
/* the window ctui_wm_zone_parse_window() was given: 0, or -1 (none) */
int ctui_wm_zone_window(int *w, int *h, double *scale);

/* a built-in widget's name -> its builder (zone/builders.c) */
typedef struct {
  const char *name;
  CTUI_WM_BUILDER build;
} CTUI_WM_ZONE_BUILDER;
extern const CTUI_WM_ZONE_BUILDER ctui_wm_zone_builders[];
extern const size_t ctui_wm_zone_builder_count;

/* whether content uses a plugin widget anywhere: those may draw kitty
 * pixels, so the zone negotiates kitty graphics for them */
int ctui_wm_zone_uses_plugin(const CTUI_JSON *value);

/* a heap widget around data (no layout, no free) */
CTUI_WIDGET *ctui_wm_zone_new_widget(void *data,
                                     void (*render)(CTUI_WIDGET *,
                                                    CTUI_COMPOSITOR *));
/* word-wrapped text; also how a zone shows its error */
CTUI_WIDGET *ctui_wm_zone_make_text(const char *text, unsigned char fg,
                                    unsigned char bg, int center);
/* the notification list and the clipboard history, as a zone's widget
 * (popup 0) or the popup's (1) */
CTUI_WIDGET *ctui_wm_zone_make_notelist(const CTUI_JSON *section, int popup);
CTUI_WIDGET *ctui_wm_zone_make_clipview(const CTUI_JSON *section, int popup);
/* a screen's backdrop zone (widgets/backdrop.h) */
CTUI_WIDGET *ctui_wm_zone_build_backdrop(const CTUI_WM_CONFIG *config,
                                         const char *screen,
                                         const CTUI_WM_ZONE *zone, char *err,
                                         size_t cap);

/* runs root as the whole app until quit/EOF (zone/zone.c) */
int ctui_wm_zone_run_root(CTUI_WIDGET *root);

#endif
