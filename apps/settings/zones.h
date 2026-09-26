#ifndef CTUI_WM_SETTINGS_ZONES_H
#define CTUI_WM_SETTINGS_ZONES_H

#include "json.h"

#include <stddef.h>

/* ctui-settings' Zones page: every screen's zones, and the widgets in one
 * (a row or column's children, into nested ones), each change one
 * in-place edit of the config (jsonedit.h: a widget's comment lines move
 * and go with it). Where a zone is on screen is the layout editor's. */

typedef struct {
  char screen[64], zone[64];
  char where[96];  /* "top edge, 28px", "435px, 40px, 2115px × 1360px" */
  char holds[256]; /* "column: windowlist, notifications, ..." */
  int edge;        /* an edge strip ("reserve" applies) */
  int container;   /* its content is a row or a column */
  int terminal;    /* its content is a terminal */
} CTUI_WM_ZONE_ITEM;

typedef struct {
  CTUI_WM_ZONE_ITEM *items;
  int count;
} CTUI_WM_ZONE_LIST;

/* doc's zones, screen by screen, in the config's order. 0 or -1 */
int ctui_wm_zones_load(const CTUI_WM_JSON *doc, CTUI_WM_ZONE_LIST *out);
void ctui_wm_zones_free(CTUI_WM_ZONE_LIST *l);

/* a path into the config (jsonedit.h's: keys and "[N]" items), held
 * whole, so it copies */
#define CTUI_WM_ZPATH_MAX 24

typedef struct {
  char el[CTUI_WM_ZPATH_MAX][64];
  int n;
} CTUI_WM_ZPATH;

/* screen's zone's "content" */
void ctui_wm_zpath_content(CTUI_WM_ZPATH *z, const char *screen,
                           const char *zone);
/* z one element further: a key, or item i (key NULL) */
void ctui_wm_zpath_push(CTUI_WM_ZPATH *z, const char *key, int item);
void ctui_wm_zpath_pop(CTUI_WM_ZPATH *z);

typedef struct {
  char widget[32];
  char size[16];     /* as written; "" = an even share */
  char options[256]; /* the rest, "location: Göttingen, graph: pixels" */
  int container;     /* a row or column itself */
} CTUI_WM_WIDGET_ITEM;

typedef struct {
  CTUI_WM_WIDGET_ITEM *items;
  int count;
  int container; /* 1: items are at's children; 0: the one widget at at */
  char kind[32]; /* at's widget ("column", "terminal") */
} CTUI_WM_WIDGET_LIST;

/* the widgets at (a widget object's path, see CTUI_WM_ZPATH): a row or
 * column's children, else that one widget. 0, or -1 if at isn't a widget */
int ctui_wm_widgets_load(const CTUI_WM_JSON *doc, const CTUI_WM_ZPATH *at,
                         CTUI_WM_WIDGET_LIST *out);
void ctui_wm_widgets_free(CTUI_WM_WIDGET_LIST *l);

/* edits of the container at's children: a new string, or NULL with err */
char *ctui_wm_widgets_insert(const char *text, const CTUI_WM_ZPATH *at,
                             int i, const CTUI_WM_JSON *widget, char *err,
                             size_t cap);
char *ctui_wm_widgets_remove(const char *text, const CTUI_WM_ZPATH *at,
                             int i, char *err, size_t cap);
char *ctui_wm_widgets_swap(const char *text, const CTUI_WM_ZPATH *at, int i,
                           char *err, size_t cap);
/* child i's "size": "8" (cells, written as a number), "45%", "3px"; ""
 * = none (an even share) */
char *ctui_wm_widgets_size(const char *text, const CTUI_WM_ZPATH *at, int i,
                           const char *size, char *err, size_t cap);
/* a size as the container takes it: 0, or -1 with why */
int ctui_wm_widgets_check_size(const char *size, char *err, size_t cap);

/* the widgets one can add, with what each needs asked first */
typedef struct {
  const char *name;
  const char *about;
  const char *needs;  /* a key that must be given ("text"), or NULL */
  const char *prompt; /* what to ask for it */
} CTUI_WM_WIDGET_KIND;

extern const CTUI_WM_WIDGET_KIND ctui_wm_widget_kinds[];
extern const int ctui_wm_widget_kind_count;

#endif
