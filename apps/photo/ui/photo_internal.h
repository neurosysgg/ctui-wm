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

#include <pthread.h>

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

/* the screen's whole state (below) */
typedef struct PHOTO_UI PHOTO_UI;
/* the worker's jobs (jobs.c) */
typedef struct PHOTO_JOB PHOTO_JOB;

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

/* a tool's option by key (the default when it has none) */
double ctui_wm_photo_opt(PHOTO_UI *ui, PHOTO_TOOL tool, const char *key,
                         double def);
void ctui_wm_photo_tools_init(PHOTO_UI *ui);

/* --- layout.c --- */
typedef struct {
  PHOTO_BOX menu, options, tools, doc, status, palettes;
  PHOTO_BOX title;                   /* the document window's title bar */
  PHOTO_BOX canvas;                  /* where the picture shows */
  PHOTO_BOX vscroll, hscroll;        /* its scroll bars */
  PHOTO_BOX pal[CTUI_WM_PHOTO_PALS]; /* each palette's box (rows 0: hidden) */
  PHOTO_BOX swatch;                  /* the colour swatches under the tools */
} PHOTO_LAYOUT;
/* Tab: the options bar, toolbox and palettes hidden; Shift+Tab: the
 * palettes */
void ctui_wm_photo_layout(PHOTO_UI *ui, int rows, int cols);
/* the box's pixels */
int ctui_wm_photo_px(PHOTO_UI *ui, int cells, int across);
int ctui_wm_photo_in(PHOTO_UI *ui, const PHOTO_BOX *box, int px, int py);

/* --- chrome.c --- */
void ctui_wm_photo_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_photo_gfx(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_photo_images_free(PHOTO_UI *ui);
/* text at a cell in a role's colour (on the image under it) */
void ctui_wm_photo_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp, int row, int col,
                        const char *text, int max_cols, int role, int attr);
/* the cells of b emptied (a popup over other text) */
void ctui_wm_photo_blank(PHOTO_UI *ui, CTUI_COMPOSITOR *comp,
                         const PHOTO_BOX *box);
/* a role's colour */
const unsigned char *ctui_wm_photo_role(PHOTO_UI *ui, int role);
/* the chrome canvas while it's painted (NULL otherwise) */
/* a look control painted into the chrome at px (x, y, w, h) */
void ctui_wm_photo_ctl(PHOTO_UI *ui, const CTUI_LOOK_CONTROL *control, int x,
                       int y, int w, int h);
/* a 95 window's title bar over box b's first row (active: the accent) */
void ctui_wm_photo_titlebar(PHOTO_UI *ui, const PHOTO_BOX *box, int active);
/* a raised (or sunken) bevelled box over b, filled with the face */
void ctui_wm_photo_panel(PHOTO_UI *ui, const PHOTO_BOX *box, int sunken);
/* the menu bar's drop-downs (over everything but dialogs) */
void ctui_wm_photo_menus_paint(PHOTO_UI *ui);
void ctui_wm_photo_menus_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp);
/* the options bar's row i: its column and widths (0: it doesn't fit) */
int ctui_wm_photo_options_row(PHOTO_UI *ui, int i, int *col,
                              PHOTO_ROWFMT *format);
/* tool i's button (cells) */
PHOTO_BOX ctui_wm_photo_tool_box(PHOTO_UI *ui, int i);
/* the swatches' part under px: 0 fg, 1 bg, 2 swap, 3 default, -1 none */
int ctui_wm_photo_swatch_at(PHOTO_UI *ui, int px, int py);
/* a press (or a drag after one) on the Navigator's zoom slider (1) */
int ctui_wm_photo_nav_zoom_at(PHOTO_UI *ui, int px, int py, int press);
/* a press in the Navigator: the view centred there (1) */
int ctui_wm_photo_nav_at(PHOTO_UI *ui, int px, int py);
/* the Color palette's R, G, B rows over the foreground */
void ctui_wm_photo_rgb_sync(PHOTO_UI *ui);
int ctui_wm_photo_rgb_row(PHOTO_UI *ui, int i, int *row, int *col,
                          PHOTO_ROWFMT *format);
/* the History palette's first shown state; how many rows show */
int ctui_wm_photo_history_rows(PHOTO_UI *ui, int *first);
/* where level k's list is (cells); 0 when not shown */
int ctui_wm_photo_menu_box(PHOTO_UI *ui, int level, PHOTO_BOX *box);
/* a title's column on the bar and its width */
int ctui_wm_photo_title_col(int i, int *w);

/* --- canvas.c --- */
/* the picture's image painted into px (w x h, the canvas box's pixels) */
void ctui_wm_photo_canvas_paint(PHOTO_UI *ui, unsigned char *px, int w, int h);
/* the view's size from the canvas box, refit if it was fitted */
void ctui_wm_photo_canvas_resize(PHOTO_UI *ui);
/* the picture changed in `rect` (w 0: all of it): the pyramid updated */
void ctui_wm_photo_changed(PHOTO_UI *ui, CTUI_WM_PHOTO_RECT rect);
/* a new picture (opened, cropped, resized): pyramid, view fitted */
void ctui_wm_photo_reset_view(PHOTO_UI *ui);
/* the picture point under the screen pixel (px, py of the window) */
void ctui_wm_photo_to_pic(PHOTO_UI *ui, int px, int py, double *image_x,
                          double *image_y);

/* the overlay a tool draws over the view while dragging */
typedef enum {
  PHOTO_OVER_NONE,
  PHOTO_OVER_RECT, /* marquee, crop: x0..x1 */
  PHOTO_OVER_ELLIPSE,
  PHOTO_OVER_PATH, /* lasso: the points */
  PHOTO_OVER_LINE, /* gradient */
} PHOTO_OVER;

/* --- rows.c: a parameter's row --- */
/* `param` painted / its text over cells at row, col (fmt's widths) */
void ctui_wm_photo_row_paint(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *param,
                             int row, int col, const PHOTO_ROWFMT *format,
                             int focused);
void ctui_wm_photo_row_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp,
                            const CTUI_WM_PHOTO_PARAM *param, int row, int col,
                            const PHOTO_ROWFMT *format, int focused,
                            const char *editing);
/* a press / drag at pixel px over the row: the value changed (1) or not;
 * *part: 0 label, 1 slider, 2 value */
int ctui_wm_photo_row_mouse(PHOTO_UI *ui, CTUI_WM_PHOTO_PARAM *param, int row,
                            int col, const PHOTO_ROWFMT *format, int px,
                            int press, int *part);
/* the row's cells */
int ctui_wm_photo_row_cols(const PHOTO_ROWFMT *format);
/* a key on a focused row: left / right step it (shift: 10 steps), space
 * flips a check: 1 when it changed */
int ctui_wm_photo_row_key(CTUI_WM_PHOTO_PARAM *param,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress);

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

int ctui_wm_photo_dlg_open(PHOTO_UI *ui); /* a dialog is up */
void ctui_wm_photo_dlg_item(PHOTO_UI *ui, CTUI_WM_PHOTO_ITEM *photo_item);
void ctui_wm_photo_dlg_kind(PHOTO_UI *ui, PHOTO_DLG_KIND kind, int arg);
/* a message box: title, text, up to 3 buttons ("OK" when none); on picks
 * calls done(button index, -1 for Esc) */
void ctui_wm_photo_dlg_message(PHOTO_UI *ui, const char *title,
                               const char *text, const char *b0, const char *b1,
                               const char *b2,
                               void (*done)(PHOTO_UI *ui, int button));
void ctui_wm_photo_dlg_paint(PHOTO_UI *ui);
void ctui_wm_photo_dlg_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp);
int ctui_wm_photo_dlg_key(PHOTO_UI *ui,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_photo_dlg_mouse(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse,
                            int px, int py);
/* an adjustment's preview: the view's pixels adjusted (NULL: none) */
/* what the finished dialogs do (input.c) */
void ctui_wm_photo_fill(PHOTO_UI *ui, const char *label,
                        const unsigned char rgb[3], double opacity);
void ctui_wm_photo_crop_to(PHOTO_UI *ui, CTUI_WM_PHOTO_RECT rect,
                           const char *label);
void ctui_wm_photo_save_jpeg(PHOTO_UI *ui, int quality);

/* --- curves.c: Curves' graph --- */
void ctui_wm_photo_curves_reset(PHOTO_UI *ui);
/* every channel's points as the adjustment's JSON, into b */
void ctui_wm_photo_curves_json(PHOTO_UI *ui, CTUI_BUF *buf);
/* the graph over box b (cells), `channel` (0 RGB, 1-3 red, green, blue) */
void ctui_wm_photo_curves_paint(PHOTO_UI *ui, const PHOTO_BOX *box,
                                int channel);
/* a press (or a drag after one) at window pixel mx, my */
void ctui_wm_photo_curves_mouse(PHOTO_UI *ui, const PHOTO_BOX *box, int channel,
                                int mx, int my, int press);

/* --- image.c: what the dialogs ask for, from their rows --- */
/* New: w, h, contents (white / background / transparent) */
void ctui_wm_photo_image_new(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *param);
/* Image Size: w, h; Canvas Size: w, h, anchor */
void ctui_wm_photo_image_size(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *param);
void ctui_wm_photo_canvas_size(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *param);
/* Select > Modify: 0 border, 1 smooth, 2 expand, 3 contract, 4 feather */
void ctui_wm_photo_modify(PHOTO_UI *ui, int how, double radius);
/* Edit > Fill: use, opacity */
void ctui_wm_photo_fill_use(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *param);

/* --- raw.c: Camera Raw --- */
/* opens it over a file's bytes (a RAW being opened: OK makes the
 * document) or over the picture (the filter): 0, or -1 */
int ctui_wm_photo_raw_file(PHOTO_UI *ui, const char *path, unsigned char *data,
                           size_t len);
int ctui_wm_photo_raw_filter(PHOTO_UI *ui);
int ctui_wm_photo_raw_open(PHOTO_UI *ui);
void ctui_wm_photo_raw_paint(PHOTO_UI *ui);
void ctui_wm_photo_raw_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp);
/* the preview's place (cells) and image, for the picture's image */
int ctui_wm_photo_raw_preview(PHOTO_UI *ui, PHOTO_BOX *box);
void ctui_wm_photo_raw_pic(PHOTO_UI *ui, unsigned char *px, int w, int h);
int ctui_wm_photo_raw_key(PHOTO_UI *ui,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_photo_raw_mouse(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse,
                            int px, int py);
void ctui_wm_photo_raw_done(void *result); /* a render the worker made */

/* --- input.c --- */
int ctui_wm_photo_on_key(CTUI_WIDGET *self, CTUI_EVENT *event);
int ctui_wm_photo_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event);
/* a menu's (or a key's) action */
void ctui_wm_photo_act(PHOTO_UI *ui, int act, int arg);
int ctui_wm_photo_tick(CTUI_WIDGET *self, CTUI_EVENT *event);

/* --- main.c: the document's life --- */
int ctui_wm_photo_open(PHOTO_UI *ui, const char *path);
/* a picture as the document (taken over), its first state's label */
void ctui_wm_photo_set_doc(PHOTO_UI *ui, unsigned char *px, int w, int h,
                           const char *path, const char *first);
int ctui_wm_photo_save(PHOTO_UI *ui, const char *path, int quality);
void ctui_wm_photo_title_set(PHOTO_UI *ui);
/* the picture's name for titles ("Untitled-1") */
const char *ctui_wm_photo_name(PHOTO_UI *ui);
void ctui_wm_photo_say(PHOTO_UI *ui, const char *fmt, ...);
/* runs fn(arg) before quitting / opening when the picture is unsaved:
 * asks first */
void ctui_wm_photo_unsaved_then(PHOTO_UI *ui, void (*fn)(PHOTO_UI *ui));

/* --- input.c's helpers, shared with tools.c and actions.c --- */
void ctui_wm_photo_dirty_all(PHOTO_UI *ui);
/* the whole picture / the selection's box (else the whole picture) */
CTUI_WM_PHOTO_RECT ctui_wm_photo_full_rect(PHOTO_UI *ui);
CTUI_WM_PHOTO_RECT ctui_wm_photo_work_rect(PHOTO_UI *ui);
void ctui_wm_photo_path_add(PHOTO_UI *ui, double x, double y);
/* a selection step: mask (taken over; NULL clears) met with the one there
 * by mode, feathered by the tool's option */
void ctui_wm_photo_select_with(PHOTO_UI *ui, const char *label,
                               unsigned char *mask,
                               CTUI_WM_PHOTO_SEL_MODE mode);
void ctui_wm_photo_set_tool(PHOTO_UI *ui, PHOTO_TOOL photo_tool);
void ctui_wm_photo_zoom_to(PHOTO_UI *ui, double z, double sx, double sy);
void ctui_wm_photo_zoom_step(PHOTO_UI *ui, int dir);

/* --- tools.c: the tools on the picture --- */
/* the picture pixel under the window pixel: 1 when it's on the picture */
int ctui_wm_photo_pic_xy(PHOTO_UI *ui, int px, int py, int *x, int *y);
void ctui_wm_photo_tool_press(PHOTO_UI *ui, int px, int py, int mods,
                              int button);
void ctui_wm_photo_tool_drag(PHOTO_UI *ui, int px, int py);
void ctui_wm_photo_tool_release(PHOTO_UI *ui, int px, int py);
/* the Dodge slot's name now: Dodge, Burn or Sponge */
const char *ctui_wm_photo_tone_name(PHOTO_UI *ui);
/* the polygonal lasso's corners as a selection */
void ctui_wm_photo_polygon_close(PHOTO_UI *ui);

/* --- actions.c: the engine's work as history steps --- */
/* Content-Aware Fill inside mask (taken over) as a step called label */
void ctui_wm_photo_fill_aware(PHOTO_UI *ui, const char *label,
                              unsigned char *mask);
/* the running item's progress, per mille (-1: none running) */
/* the menus greyed, checked and named for now (each frame) */
void ctui_wm_photo_menus_sync(PHOTO_UI *ui);
/* the crop tool's box cropped to */
void ctui_wm_photo_crop_box(PHOTO_UI *ui);
/* a catalog item's JSON on the picture (inside the selection), as a step
 * called label, on the worker; Esc cancels */
void ctui_wm_photo_run_item(PHOTO_UI *ui, const char *label, const char *json);

/* --- jobs.c: the worker thread --- */
/* fn(arg) on the worker; done(arg) on the UI thread once it's finished.
 * A job is queued behind the running one; *cancel is what fn may watch. */
int ctui_wm_photo_job(PHOTO_UI *ui,
                      void (*fn)(PHOTO_UI *ui, void *arg, const int *cancel),
                      void (*done)(PHOTO_UI *ui, void *arg), void *arg,
                      int heavy);
/* the running heavy job asked to stop (Esc) */
void ctui_wm_photo_job_cancel(PHOTO_UI *ui);
/* a heavy job is running (the status bar's "Working...", input waits) */
int ctui_wm_photo_busy(PHOTO_UI *ui);
void ctui_wm_photo_jobs_init(PHOTO_UI *ui);
void ctui_wm_photo_jobs_stop(PHOTO_UI *ui);

/* --- the state --- */

/* what a press started and the drag carries on (input.c) */
typedef enum {
  DRAG_NONE,
  DRAG_OPTION,  /* an options bar row: in.drag_i */
  DRAG_RGB,     /* a Color palette row */
  DRAG_NAV,     /* the Navigator's box */
  DRAG_NAVZOOM, /* its zoom slider */
  DRAG_VSCROLL,
  DRAG_HSCROLL,
  DRAG_TOOL, /* the tool on the picture */
  DRAG_PAN,  /* the hand, or the middle button */
} DRAG;

#define PHOTO_MAX_PARAMS 24 /* a dialog's rows (dialogs.c) */
#define PHOTO_MAX_CTL 160   /* Camera Raw's controls (raw.c) */

/* a Camera Raw control (raw.c) */
typedef struct {
  CTUI_WM_PHOTO_PARAM p;
  char section[24];
  char section_label[32];
} PHOTO_CTL;

/* the screen's whole state: one, made in main(), handed to every function
 * here as `ui` (the widgets', the worker's and the dialogs' callbacks get
 * it) */
struct PHOTO_UI {
  CTUI_WM_APPSHELL sh;
  CTUI_APP app;
  CTUI_WIDGET root, gfx_w;
  const CTUI_WM_PHOTO_OPS *ops;
  CTUI_WM_PHOTO_CATALOG cat;
  CTUI_WM_PHOTO_MENUBAR menus;
  CTUI_LOOK look;
  int cw, ch; /* a cell in px */
  int rows, cols;
  /* the document */
  CTUI_WM_PHOTO_DOC doc;
  int have_doc;
  int untitled;               /* Untitled-N's N */
  char untitled_name[64];     /* ctui_wm_photo_name()'s */
  void (*then)(PHOTO_UI *ui); /* after the unsaved question */
  CTUI_WM_PHOTO_VIEW view;
  CTUI_WM_PHOTO_PYRAMID pyr;
  int fitted;                  /* the view is Fit on Screen: kept on resize */
  int edges;                   /* selection edges shown (Ctrl+H) */
  int ants;                    /* the ants' phase */
  unsigned char fg[3], bg[3];  /* the foreground / background colours */
  int pal[CTUI_WM_PHOTO_PALS]; /* palettes shown */
  char status[160];     /* the status bar's message (a tool's hint when "") */
  char last_filter[48]; /* Filter > Last Filter's item id */
  int info_x, info_y;   /* the pointer over the picture (-1 off it) */
  /* what needs repainting: the chrome's pixels, the picture's image */
  int chrome_dirty, pic_dirty;
  /* the tools (tools.c) */
  PHOTO_TOOLDEF tools[PHOTO_TOOLS];
  PHOTO_TOOL tool;
  int drag_mods;
  CTUI_WM_PHOTO_RECT stroke;
  double sx, sy;
  /* the Clone Stamp's source: set (Alt+click), and its offset from the
   * brush (picture px) */
  int clone_set;
  double clone_dx, clone_dy;
  double clone_ax, clone_ay; /* the source picked (Alt+click) */
  int clone_started;         /* aligned: the offset kept */
  /* the layout (layout.c); Tab: the options bar, toolbox and palettes
   * hidden; Shift+Tab: the palettes */
  PHOTO_LAYOUT lay;
  int hide_all, hide_pals;
  /* the chrome (chrome.c) */
  CTUI_LOOK_CANVAS *cv;
  CTUI_GFX_KITTY_IMAGE *chrome_img, *pic_img;
  int chrome_w, chrome_h; /* the last committed chrome's size */
  PHOTO_BOX pic_at;       /* where the picture's image was put */
  int pic_shown;
  CTUI_WM_PHOTO_PARAM rgb[3]; /* the Color palette's rows */
  /* the view's overlay and the canvas (canvas.c) */
  PHOTO_OVER over;
  double ox0, oy0, ox1, oy1; /* picture coordinates */
  double *path;              /* lasso points (x, y pairs) */
  int npath, cappath;
  int brush_x, brush_y; /* the brush's outline (screen px of the canvas;
                         * -1 none) */
  int crop;             /* a crop box is up (Enter / Esc) */
  /* the view's raster, kept while nothing it shows changed: the brush's
   * outline moving over it is then a copy, not a render */
  struct {
    unsigned char *base;
    const unsigned char *base_px, *base_proxy;
    int base_w, base_h, base_gen;
    CTUI_WM_PHOTO_VIEW base_view;
    int gen; /* the picture's changes */
    unsigned char *px;
    int w, h;
  } canvas;
  /* Curves' graph (curves.c) */
  struct {
    int pts[4][16][2];
    int npts[4];
    int pt; /* the point being dragged, -1 none */
  } curves;
  /* keys and the mouse (input.c) */
  struct {
    DRAG drag;
    int drag_i;
    double pan_cx, pan_cy; /* the view's centre at the press */
    int pan_px, pan_py;
  } in;
  int undo_toggled; /* Ctrl+Z just undid: again redoes */
  /* the running item's progress, per mille (-1: none running) (actions.c) */
  int progress;
  int save_quality;
  char save_path[CTUI_WM_PHOTO_PATH];
  /* the dialog (dialogs.c) */
  struct {
    PHOTO_DLG_KIND kind;
    int arg;
    char title[80];
    CTUI_WM_PHOTO_ITEM *item;
    CTUI_WM_PHOTO_PARAM own[PHOTO_MAX_PARAMS];
    CTUI_WM_PHOTO_PARAM *params;
    int nparams;
    int adjust;  /* an adjustment: previewed on the picture */
    int boxed;   /* a filter: the preview square */
    int preview; /* "Preview" ticked */
    int focus;   /* a row, then preview's check, then the buttons */
    int editing;
    char edit[32];
    const char *buttons[3];
    int nbuttons;
    char text[1536];
    void (*done)(PHOTO_UI *ui, int button);
    /* the preview square: its picture, the point it's centred on */
    unsigned char *prev;
    int pw, ph;
    double pcx, pcy;
    int gen, running, wanted;
    int dragging, drag_row; /* a slider being dragged: its row */
    int drag_px, drag_py;
    double drag_cx, drag_cy;
    PHOTO_BOX box;
    int graph; /* Curves: its graph (curves.c) in the preview's place */
  } dlg;
  /* the rows as the dialog closed with them (New runs later, after a
   * question about unsaved changes) */
  CTUI_WM_PHOTO_PARAM params[PHOTO_MAX_PARAMS];
  /* an adjustment's preview: the view's pixels adjusted (NULL: none) */
  unsigned char *proxy;
  int proxy_w, proxy_h;
  /* Camera Raw (raw.c) */
  struct {
    int open;
    int filter; /* over the picture (else a file being opened) */
    char path[CTUI_WM_PHOTO_PATH];
    unsigned char *data; /* the file's bytes */
    size_t len;
    CTUI_WM_PHOTO_DEV *dev; /* the preview's session (the worker's) */
    int loading;
    PHOTO_CTL ctl[PHOTO_MAX_CTL];
    int nctl;
    int tab, cur, scroll;
    int dragging; /* a slider's index + 1 */
    /* the preview */
    unsigned char *prev;
    int pw, ph;
    unsigned hist[1024];
    int gen, running, wanted, wanted_draft;
    int src_w, src_h, raw;
    char note[160];
    int finishing;
    int restored; /* the file's remembered settings were put back */
  } raw;
  /* the worker thread (jobs.c) */
  struct {
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    PHOTO_JOB *queue, *finished; /* waiting / done, in order */
    PHOTO_JOB *running;
    int cancel, stop, started;
    int pipe[2];
    int heavy; /* heavy jobs queued or running (the UI's thread only) */
    CTUI_IO_WATCH *watch;
  } jobs;
};

#endif
