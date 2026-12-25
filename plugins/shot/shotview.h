#ifndef CTUI_WM_SHOT_SHOTVIEW_H
#define CTUI_WM_SHOT_SHOTVIEW_H

#include "base/hubconn.h"
#include "shot.h"
#include "json/json.h"

#include "ctui.h"

// clang-format off: the toolbar below is drawn to scale
/* `"widget": "shot"`: a screenshot's popup (shot.h). Its panel lies
 * exactly over the captured area; the capture fills it at its own pixel
 * size (a kitty image under the text), so it looks like the screen with a
 * toolbar laid on it:
 *
 *   saved Screenshot_2026-09-25_21-40-03.png   Copy  Delete  Save as…  Folder  ✕
 *
 * A polaroid-like frame (light edges, a soft shadow inside; "frame" is
 * its colour) sets it off from the screen, the toolbar on the bottom row
 * being its wide bottom edge. With
 * "autosave" (default) the shot is saved as the popup opens; without,
 * "Save" takes Delete's place. "Save as…" edits the path in the toolbar
 * (Enter saves, Esc goes back). Copy puts the PNG on the clipboard (the
 * supervisor's, which serves it after the popup is gone) and closes.
 * Keys: Enter or c = copy, s = save, a = save as, d = delete, o = the
 * folder, Esc = close. */
// clang-format on

typedef enum {
  CTUI_WM_SHOT_COPY,
  CTUI_WM_SHOT_SAVE,
  CTUI_WM_SHOT_DELETE,
  CTUI_WM_SHOT_SAVE_AS,
  CTUI_WM_SHOT_FOLDER,
  CTUI_WM_SHOT_CLOSE,
  CTUI_WM_SHOT_BUTTONS
} CTUI_WM_SHOT_BUTTON;

typedef struct {
  CTUI_WM_SHOT_CFG cfg;
  char file[4096];  /* the capture (the supervisor's tmp file) */
  char saved[4096]; /* where it's saved, "" = not saved */
  char status[256];
  int img_w, img_h; /* px, from the PNG header */
  /* "Save as…": the path being edited */
  int editing;
  char edit[4096];
  size_t edit_len;
  /* the toolbar's buttons as last drawn (widget-relative), col1 exclusive */
  struct {
    int col0, col1;
  } hits[CTUI_WM_SHOT_BUTTONS];
  int bar_row;
  /* the toolbar's inks (RGB: the frame is light whatever the theme) */
  unsigned char fg[3], dim_fg[3], sel_fg[3];
  unsigned char bar[4]; /* the frame's RGBA, the toolbar's row too */
  int frame_w, frame_h; /* the frame as last sent (device px) */
  int kitty;            /* kitty graphics negotiated: show the capture */
  int placed;           /* the image was sent to kitty */
  int quit;             /* done: the widget asks the app to end */

  CTUI_WM_HUBCONN conn;
} CTUI_WM_SHOTVIEW;

/* file's PNG size (its IHDR); 0, or -1 if it isn't a PNG */
int ctui_wm_shot_png_size(const char *file, int *w, int *h);

/* copies src to dst, making dst's directory; 0, or -1 (errno) */
int ctui_wm_shot_copy_file(const char *src, const char *dst);

/* what a button does, with its effects: files saved/deleted here, the hub
 * command for the supervisor (copy) in out (1 if one), view->quit set when
 * the popup should close */
int ctui_wm_shotview_press(CTUI_WM_SHOTVIEW *view, CTUI_WM_SHOT_BUTTON button,
                           char *out, size_t cap);
/* a key: the same (1 and out for a hub command) */
int ctui_wm_shotview_key(CTUI_WM_SHOTVIEW *view, int type, uint32_t ch,
                         unsigned mods, char *out, size_t cap);
/* the button at widget-relative (row, col), or -1 */
int ctui_wm_shotview_hit(const CTUI_WM_SHOTVIEW *view, int row, int col);

void ctui_wm_shotview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the plugin's widget slot; `section` {"file": ...} plus the config's
 * "screenshot" object from `config` (NULL: defaults) */
CTUI_WIDGET *ctui_wm_shotview_build(const CTUI_JSON *section,
                                    const CTUI_WM_CONFIG *config, char *err,
                                    size_t cap);

#endif
