#ifndef CTUI_WM_PHOTO_CATALOG_H
#define CTUI_WM_PHOTO_CATALOG_H

#include "json/buf.h"

/* The Filter menu's and Image > Adjustments' items as the engine lists
 * them (plugin.h's photo->catalog(): ctuirs/photo.h), and the dialogs'
 * parameters -- the same rows serve ctui-photo's own dialogs (New, Image
 * Size, JPEG Options, Feather...). An item is applied by sending its base
 * JSON with each parameter's key set to its value. */

typedef enum {
  CTUI_WM_PHOTO_NUM,
  CTUI_WM_PHOTO_CHOICE,
  CTUI_WM_PHOTO_BOOL,
} CTUI_WM_PHOTO_KIND;

#define CTUI_WM_PHOTO_CHOICES 24

typedef struct {
  char key[32], label[48], unit[16];
  CTUI_WM_PHOTO_KIND kind;
  double min, max, step, def;
  double value; /* NUM the number, CHOICE the index, BOOL 0 / 1 */
  int nchoices;
  char choice[CTUI_WM_PHOTO_CHOICES][2][40]; /* value, label */
} CTUI_WM_PHOTO_PARAM;

typedef struct {
  char id[48], label[64];
  int sep;    /* a line between groups, nothing else */
  int global; /* previewed on the whole picture scaled down, not a crop */
  char *base; /* the JSON sent, malloc'd */
  CTUI_WM_PHOTO_PARAM *params;
  int nparams;
} CTUI_WM_PHOTO_ITEM;

typedef struct {
  char name[32];
  CTUI_WM_PHOTO_ITEM *items;
  int n;
} CTUI_WM_PHOTO_MENU;

typedef struct {
  CTUI_WM_PHOTO_MENU *filters; /* Filter's submenus */
  int nfilters;
  CTUI_WM_PHOTO_ITEM *adjust; /* Image > Adjustments */
  int nadjust;
} CTUI_WM_PHOTO_CATALOG;

/* json (the engine's catalog) into `catalog`: 0, or -1 with why in err */
int ctui_wm_photo_catalog_parse(CTUI_WM_PHOTO_CATALOG *catalog,
                                const char *json, char *err, size_t err_cap);
void ctui_wm_photo_catalog_free(CTUI_WM_PHOTO_CATALOG *catalog);
/* the item called id (Filter's or Adjustments'), or NULL */
CTUI_WM_PHOTO_ITEM *ctui_wm_photo_catalog_find(CTUI_WM_PHOTO_CATALOG *catalog,
                                               const char *id);

/* its parameters back to their defaults */
void ctui_wm_photo_item_reset(CTUI_WM_PHOTO_ITEM *item);
/* what to send: its base with each parameter's value, into out (reset
 * first). 0, or -1 (its base isn't an object) */
int ctui_wm_photo_item_json(const CTUI_WM_PHOTO_ITEM *item, CTUI_BUF *out);
/* a parameter's value as the dialog's field shows it ("1.5", "Spin",
 * "on") into out */
void ctui_wm_photo_param_text(const CTUI_WM_PHOTO_PARAM *param, char *out,
                              size_t cap);
/* a number typed or dragged to: clamped to the range, on the step */
double ctui_wm_photo_param_snap(const CTUI_WM_PHOTO_PARAM *param, double value);

/* a parameter made by hand (ctui-photo's own dialogs) */
CTUI_WM_PHOTO_PARAM ctui_wm_photo_param_num(const char *key, const char *label,
                                            double min, double max, double def,
                                            double step, const char *unit);
CTUI_WM_PHOTO_PARAM ctui_wm_photo_param_bool(const char *key, const char *label,
                                             int def);
/* choices: value / label pairs, NULL-ended */
CTUI_WM_PHOTO_PARAM ctui_wm_photo_param_choice(const char *key,
                                               const char *label,
                                               const char *const *choices);

#endif
