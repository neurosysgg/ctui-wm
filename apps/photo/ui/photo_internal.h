#ifndef CTUI_WM_PHOTO_INTERNAL_H
#define CTUI_WM_PHOTO_INTERNAL_H

/* ctui-photo's screen, split by concern: main.c (setup, the state, open /
 * save), layout.c (where everything is, in cells), chrome.c (the window's
 * pixels under the text, and the text: menu bar, options bar, toolbox,
 * palettes, the document's window, the status bar), canvas.c (the
 * picture's image: the view, the selection's ants, a tool's outline),
 * input.c (keys, the mouse, helpers the others share), tools.c (the
 * tools: their options, their work on the picture), actions.c (the
 * menus' actions; the engine's work as history steps), rows.c (a
 * parameter's row: the options bar's, a dialog's, the Color palette's),
 * dialogs.c (the modal boxes: a filter's or adjustment's with its
 * preview, the app's own, messages), curves.c (Curves' graph), image.c
 * (what the app's dialogs do: New, Image Size, Canvas Size, Modify,
 * Fill), raw.c (Camera Raw), jobs.c (the worker thread).
 *
 * The screen is one root widget: its render() writes the text cells (on
 * the terminal's own background), its gfx renderer commits two kitty
 * images under them -- the chrome (the whole window, painted in the
 * look's colours, clear where the picture is) and the picture (the view,
 * at the document window's cells) -- so menus and dialogs over the picture
 * are the chrome's. Everything is hit-tested in pixels (the mouse in
 * pixels, ctui_mouse_pixels_enable()). */

#include "photocatalog.h"
#include "photodoc.h"
#include "photoicons.h"
#include "photomenus.h"
#include "photosel.h"
#include "photoview.h"

#include "app/appshell.h"
#include "base/plugin.h"

#include "ctui.h"
#include "look/control.h"
#include "look/look.h"
#include "look/paint.h"

#define PHOTO_IMG_CHROME 0x50480001u
#define PHOTO_IMG_PIC 0x50480002u

/* a box in cells */
typedef struct {
  int col, row, cols, rows;
} PHOTO_BOX;

/* how wide a parameter row's parts are (cells; rows.c) */
typedef struct {
  int label, slider, value; /* 0: not shown */
} PHOTO_ROWFMT;

/* --- the tools --- */
typedef enum {
  PHOTO_TOOL_MARQUEE,
  PHOTO_TOOL_ELLIPSE,
  PHOTO_TOOL_LASSO,
  PHOTO_TOOL_POLYGON,
  PHOTO_TOOL_WAND,
  PHOTO_TOOL_CROP,
  PHOTO_TOOL_HEAL,
  PHOTO_TOOL_CLONE,
  PHOTO_TOOL_TONE, /* Dodge / Burn / Sponge: one slot, as in Photoshop 5 */
  PHOTO_TOOL_BRUSH,
  PHOTO_TOOL_PENCIL,
  PHOTO_TOOL_ERASER,
  PHOTO_TOOL_GRADIENT,
  PHOTO_TOOL_BUCKET,
  PHOTO_TOOL_EYEDROPPER,
  PHOTO_TOOL_HAND,
  PHOTO_TOOL_ZOOM,
  PHOTO_TOOLS,
} PHOTO_TOOL;

#define PHOTO_OPTS 6

typedef struct {
  const char *name, *key; /* "Brush Tool", "B" */
  char hint[96];          /* what the status bar says while it's picked */
  CTUI_WM_PHOTO_PARAM opt[PHOTO_OPTS]; /* its options bar */
  int nopt;
} PHOTO_TOOLDEF;

extern PHOTO_TOOLDEF g_tools[PHOTO_TOOLS];
extern PHOTO_TOOL g_tool;
/* a tool's option by key (the default when it has none) */
double ctui_wm_photo_opt(PHOTO_TOOL t, const char *key, double def);
void ctui_wm_photo_tools_init(void);

/* --- the state --- */
extern CTUI_WM_APPSHELL g_sh;
extern CTUI_APP g_app;
extern CTUI_WIDGET g_root;
extern const CTUI_WM_PHOTO_OPS *g_ops;
extern CTUI_WM_PHOTO_CATALOG g_cat;
extern CTUI_WM_PHOTO_MENUBAR g_menus;
extern CTUI_LOOK g_look;
extern int g_cw, g_ch; /* a cell in px */
extern int g_rows, g_cols;

extern CTUI_WM_PHOTO_DOC g_doc;
extern int g_have_doc;
extern CTUI_WM_PHOTO_VIEW g_view;
extern CTUI_WM_PHOTO_PYRAMID g_pyr;
extern int g_fitted; /* the view is Fit on Screen: kept on resize */
extern int g_edges;  /* selection edges shown (Ctrl+H) */
extern int g_ants;   /* the ants' phase */
extern unsigned char g_fg[3], g_bg[3]; /* the foreground / background colours */
extern int g_pal[CTUI_WM_PHOTO_PALS];  /* palettes shown */
extern char
    g_status[160]; /* the status bar's message (a tool's hint when "") */
extern char g_last_filter[48]; /* Filter > Last Filter's item id */
extern int g_info_x, g_info_y; /* the pointer over the picture (-1 off it) */

/* what needs repainting: the chrome's pixels, the picture's image (whole
 * or g_pic_box of the picture) */
extern int g_chrome_dirty, g_pic_dirty;

/* --- layout.c --- */
typedef struct {
  PHOTO_BOX menu, options, tools, doc, status, palettes;
  PHOTO_BOX title;                   /* the document window's title bar */
  PHOTO_BOX canvas;                  /* where the picture shows */
  PHOTO_BOX vscroll, hscroll;        /* its scroll bars */
  PHOTO_BOX pal[CTUI_WM_PHOTO_PALS]; /* each palette's box (rows 0: hidden) */
  PHOTO_BOX swatch;                  /* the colour swatches under the tools */
} PHOTO_LAYOUT;
extern PHOTO_LAYOUT g_lay;
/* Tab: the options bar, toolbox and palettes hidden; Shift+Tab: the
 * palettes */
extern int g_hide_all, g_hide_pals;
void ctui_wm_photo_layout(int rows, int cols);
/* the box's pixels */
int ctui_wm_photo_px(int cells, int across);
int ctui_wm_photo_in(const PHOTO_BOX *b, int px, int py);

/* --- chrome.c --- */
void ctui_wm_photo_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_photo_gfx(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_photo_images_free(void);
/* text at a cell in a role's colour (on the image under it) */
void ctui_wm_photo_text(CTUI_COMPOSITOR *comp, int row, int col, const char *s,
                        int max_cols, int role, int attr);
/* the cells of b emptied (a popup over other text) */
void ctui_wm_photo_blank(CTUI_COMPOSITOR *comp, const PHOTO_BOX *b);
/* a role's colour */
const unsigned char *ctui_wm_photo_role(int role);
/* the chrome canvas while it's painted (NULL otherwise) */
extern CTUI_LOOK_CANVAS *g_cv;
/* a look control painted into the chrome at px (x, y, w, h) */
void ctui_wm_photo_ctl(const CTUI_LOOK_CONTROL *c, int x, int y, int w, int h);
/* a 95 window's title bar over box b's first row (active: the accent) */
void ctui_wm_photo_titlebar(const PHOTO_BOX *b, int active);
/* a raised (or sunken) bevelled box over b, filled with the face */
void ctui_wm_photo_panel(const PHOTO_BOX *b, int sunken);
/* the menu bar's drop-downs (over everything but dialogs) */
void ctui_wm_photo_menus_paint(void);
void ctui_wm_photo_menus_text(CTUI_COMPOSITOR *comp);
/* the options bar's row i: its column and widths (0: it doesn't fit) */
int ctui_wm_photo_options_row(int i, int *col, PHOTO_ROWFMT *f);
/* tool i's button (cells) */
PHOTO_BOX ctui_wm_photo_tool_box(int i);
/* the swatches' part under px: 0 fg, 1 bg, 2 swap, 3 default, -1 none */
int ctui_wm_photo_swatch_at(int px, int py);
/* a press (or a drag after one) on the Navigator's zoom slider (1) */
int ctui_wm_photo_nav_zoom_at(int px, int py, int press);
/* a press in the Navigator: the view centred there (1) */
int ctui_wm_photo_nav_at(int px, int py);
/* the Color palette's R, G, B rows over the foreground */
extern CTUI_WM_PHOTO_PARAM g_rgb[3];
void ctui_wm_photo_rgb_sync(void);
int ctui_wm_photo_rgb_row(int i, int *row, int *col, PHOTO_ROWFMT *f);
/* the History palette's first shown state; how many rows show */
int ctui_wm_photo_history_rows(int *first);
/* where level k's list is (cells); 0 when not shown */
int ctui_wm_photo_menu_box(int k, PHOTO_BOX *b);
/* a title's column on the bar and its width */
int ctui_wm_photo_title_col(int i, int *w);

/* --- canvas.c --- */
/* the picture's image painted into px (w x h, the canvas box's pixels) */
void ctui_wm_photo_canvas_paint(unsigned char *px, int w, int h);
/* the view's size from the canvas box, refit if it was fitted */
void ctui_wm_photo_canvas_resize(void);
/* the picture changed in r (w 0: all of it): the pyramid updated */
void ctui_wm_photo_changed(CTUI_WM_PHOTO_RECT r);
/* a new picture (opened, cropped, resized): pyramid, view fitted */
void ctui_wm_photo_reset_view(void);
/* the picture point under the screen pixel (px, py of the window) */
void ctui_wm_photo_to_pic(int px, int py, double *ix, double *iy);

/* the overlay a tool draws over the view while dragging */
typedef enum {
  PHOTO_OVER_NONE,
  PHOTO_OVER_RECT, /* marquee, crop: x0..x1 */
  PHOTO_OVER_ELLIPSE,
  PHOTO_OVER_PATH, /* lasso: the points */
  PHOTO_OVER_LINE, /* gradient */
} PHOTO_OVER;
extern PHOTO_OVER g_over;
extern double g_ox0, g_oy0, g_ox1, g_oy1; /* picture coordinates */
extern double *g_path;                    /* lasso points (x, y pairs) */
extern int g_npath, g_cappath;
extern int g_brush_x, g_brush_y; /* the brush's outline (screen px of the
                                  * canvas; -1 none) */
extern int g_crop;               /* a crop box is up (Enter / Esc) */
/* the Clone Stamp's source: set (Alt+click), and its offset from the
 * brush (picture px) */
extern int g_clone_set;
extern double g_clone_dx, g_clone_dy;

/* --- rows.c: a parameter's row --- */
/* p painted / its text over cells at row, col (fmt's widths) */
void ctui_wm_photo_row_paint(const CTUI_WM_PHOTO_PARAM *p, int row, int col,
                             const PHOTO_ROWFMT *f, int focused);
void ctui_wm_photo_row_text(CTUI_COMPOSITOR *comp, const CTUI_WM_PHOTO_PARAM *p,
                            int row, int col, const PHOTO_ROWFMT *f,
                            int focused, const char *editing);
/* a press / drag at pixel px over the row: the value changed (1) or not;
 * *part: 0 label, 1 slider, 2 value */
int ctui_wm_photo_row_mouse(CTUI_WM_PHOTO_PARAM *p, int row, int col,
                            const PHOTO_ROWFMT *f, int px, int press,
                            int *part);
/* the row's cells */
int ctui_wm_photo_row_cols(const PHOTO_ROWFMT *f);
/* a key on a focused row: left / right step it (shift: 10 steps), space
 * flips a check: 1 when it changed */
int ctui_wm_photo_row_key(CTUI_WM_PHOTO_PARAM *p,
                          const CTUI_KEYPRESS_EVENT_DATA *kp);

/* --- dialogs.c --- */
/* what a dialog is for */
typedef enum {
  PHOTO_DLG_NONE,
  PHOTO_DLG_ITEM, /* a catalog item: a filter, an adjustment */
  PHOTO_DLG_NEW,
  PHOTO_DLG_SIZE,   /* Image Size */
  PHOTO_DLG_CANVAS, /* Canvas Size */
  PHOTO_DLG_MODIFY, /* Select > Modify's */
  PHOTO_DLG_FILL,
  PHOTO_DLG_JPEG,    /* JPEG Options, on a save */
  PHOTO_DLG_MESSAGE, /* text and buttons */
  PHOTO_DLG_KEYS,    /* Help's keys */
} PHOTO_DLG_KIND;

int ctui_wm_photo_dlg_open(void); /* a dialog is up */
void ctui_wm_photo_dlg_item(CTUI_WM_PHOTO_ITEM *it);
void ctui_wm_photo_dlg_kind(PHOTO_DLG_KIND kind, int arg);
/* a message box: title, text, up to 3 buttons ("OK" when none); on picks
 * calls done(button index, -1 for Esc) */
void ctui_wm_photo_dlg_message(const char *title, const char *text,
                               const char *b0, const char *b1, const char *b2,
                               void (*done)(int));
void ctui_wm_photo_dlg_paint(void);
void ctui_wm_photo_dlg_text(CTUI_COMPOSITOR *comp);
int ctui_wm_photo_dlg_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_photo_dlg_mouse(const CTUI_MOUSE_EVENT_DATA *m, int px, int py);
/* an adjustment's preview: the view's pixels adjusted (NULL: none) */
extern unsigned char *g_proxy;
extern int g_proxy_w, g_proxy_h;
/* what the finished dialogs do (input.c) */
void ctui_wm_photo_fill(const char *label, const unsigned char rgb[3],
                        double opacity);
void ctui_wm_photo_crop_to(CTUI_WM_PHOTO_RECT r, const char *label);
void ctui_wm_photo_save_jpeg(int quality);

/* --- curves.c: Curves' graph --- */
void ctui_wm_photo_curves_reset(void);
/* every channel's points as the adjustment's JSON, into b */
void ctui_wm_photo_curves_json(CTUI_BUF *b);
/* the graph over box b (cells), channel c (0 RGB, 1-3 red, green, blue) */
void ctui_wm_photo_curves_paint(const PHOTO_BOX *b, int c);
/* a press (or a drag after one) at window pixel mx, my */
void ctui_wm_photo_curves_mouse(const PHOTO_BOX *b, int c, int mx, int my,
                                int press);

/* --- image.c: what the dialogs ask for, from their rows --- */
/* New: w, h, contents (white / background / transparent) */
void ctui_wm_photo_image_new(const CTUI_WM_PHOTO_PARAM *P);
/* Image Size: w, h; Canvas Size: w, h, anchor */
void ctui_wm_photo_image_size(const CTUI_WM_PHOTO_PARAM *P);
void ctui_wm_photo_canvas_size(const CTUI_WM_PHOTO_PARAM *P);
/* Select > Modify: 0 border, 1 smooth, 2 expand, 3 contract, 4 feather */
void ctui_wm_photo_modify(int how, double r);
/* Edit > Fill: use, opacity */
void ctui_wm_photo_fill_use(const CTUI_WM_PHOTO_PARAM *P);

/* --- raw.c: Camera Raw --- */
/* opens it over a file's bytes (a RAW being opened: OK makes the
 * document) or over the picture (the filter): 0, or -1 */
int ctui_wm_photo_raw_file(const char *path, unsigned char *data, size_t len);
int ctui_wm_photo_raw_filter(void);
int ctui_wm_photo_raw_open(void);
void ctui_wm_photo_raw_paint(void);
void ctui_wm_photo_raw_text(CTUI_COMPOSITOR *comp);
/* the preview's place (cells) and image, for the picture's image */
int ctui_wm_photo_raw_preview(PHOTO_BOX *b);
void ctui_wm_photo_raw_pic(unsigned char *px, int w, int h);
int ctui_wm_photo_raw_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_photo_raw_mouse(const CTUI_MOUSE_EVENT_DATA *m, int px, int py);
void ctui_wm_photo_raw_done(void *result); /* a render the worker made */

/* --- input.c --- */
int ctui_wm_photo_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_photo_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);
/* a menu's (or a key's) action */
void ctui_wm_photo_act(int act, int arg);
int ctui_wm_photo_tick(CTUI_WIDGET *self, CTUI_EVENT *ev);

/* --- main.c: the document's life --- */
int ctui_wm_photo_open(const char *path);
/* a picture as the document (taken over), its first state's label */
void ctui_wm_photo_set_doc(unsigned char *px, int w, int h, const char *path,
                           const char *first);
int ctui_wm_photo_save(const char *path, int quality);
void ctui_wm_photo_title_set(void);
/* the picture's name for titles ("Untitled-1") */
const char *ctui_wm_photo_name(void);
void ctui_wm_photo_say(const char *fmt, ...);
/* runs fn(arg) before quitting / opening when the picture is unsaved:
 * asks first */
void ctui_wm_photo_unsaved_then(void (*fn)(void));

/* --- input.c's helpers, shared with tools.c and actions.c --- */
extern int g_undo_toggled; /* Ctrl+Z just undid: again redoes */
void ctui_wm_photo_dirty_all(void);
/* the whole picture / the selection's box (else the whole picture) */
CTUI_WM_PHOTO_RECT ctui_wm_photo_full_rect(void);
CTUI_WM_PHOTO_RECT ctui_wm_photo_work_rect(void);
void ctui_wm_photo_path_add(double x, double y);
/* a selection step: mask (taken over; NULL clears) met with the one there
 * by mode, feathered by the tool's option */
void ctui_wm_photo_select_with(const char *label, unsigned char *mask,
                               CTUI_WM_PHOTO_SEL_MODE mode);
void ctui_wm_photo_set_tool(PHOTO_TOOL t);
void ctui_wm_photo_zoom_to(double z, double sx, double sy);
void ctui_wm_photo_zoom_step(int dir);

/* --- tools.c: the tools on the picture --- */
/* the picture pixel under the window pixel: 1 when it's on the picture */
int ctui_wm_photo_pic_xy(int px, int py, int *x, int *y);
void ctui_wm_photo_tool_press(int px, int py, int mods, int button);
void ctui_wm_photo_tool_drag(int px, int py);
void ctui_wm_photo_tool_release(int px, int py);
/* the Dodge slot's name now: Dodge, Burn or Sponge */
const char *ctui_wm_photo_tone_name(void);
/* the polygonal lasso's corners as a selection */
void ctui_wm_photo_polygon_close(void);

/* --- actions.c: the engine's work as history steps --- */
/* Content-Aware Fill inside mask (taken over) as a step called label */
void ctui_wm_photo_fill_aware(const char *label, unsigned char *mask);
/* the running item's progress, per mille (-1: none running) */
extern int g_progress;
/* the menus greyed, checked and named for now (each frame) */
void ctui_wm_photo_menus_sync(void);
/* the crop tool's box cropped to */
void ctui_wm_photo_crop_box(void);
/* a catalog item's JSON on the picture (inside the selection), as a step
 * called label, on the worker; Esc cancels */
void ctui_wm_photo_run_item(const char *label, const char *json);

/* --- jobs.c: the worker thread --- */
typedef struct PHOTO_JOB PHOTO_JOB;
/* fn(arg) on the worker; done(arg) on the UI thread once it's finished.
 * A job is queued behind the running one; *cancel is what fn may watch. */
int ctui_wm_photo_job(void (*fn)(void *arg, const int *cancel),
                      void (*done)(void *arg), void *arg, int heavy);
/* the running heavy job asked to stop (Esc) */
void ctui_wm_photo_job_cancel(void);
/* a heavy job is running (the status bar's "Working...", input waits) */
int ctui_wm_photo_busy(void);
void ctui_wm_photo_jobs_init(void);
void ctui_wm_photo_jobs_stop(void);

#endif
