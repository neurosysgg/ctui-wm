#ifndef CTUI_WM_WIZ_WIZVIEW_H
#define CTUI_WM_WIZ_WIZVIEW_H

#include "base/hubconn.h"
#include "base/json.h"

#include "ctui.h"

/* `"widget": "wiz"`: the smart lights' full controls, one light at a
 * time -- the popup a light's name opens in the brightness rows (batview),
 * or a zone of its own. Fed the battery snapshot's light rows by the hub
 * (the supervisor's wiz service, wiz.h):
 *
 *   ‹ Desk lamp 1/3 ›                     ● on
 *   brightness ━━━━━━━━━━━━━━━──────────  70%
 *   white      ━━━━━━━━━━━━━━━━━━━━━━━━━ 3200K
 *   colour     ██ ██ ██ ██ ██ ██ ██ ██ ██
 *   scene      ‹ Fireplace ›
 *
 * Mouse: ‹ › (or the wheel on the first row) = the other lights; "● on"
 * = switch; a click on a bar sets it, dragging keeps setting it, the
 * wheel on its row steps it; a swatch = that colour; the scene's ‹ › (or
 * the wheel) pick one, a click on its name applies it. Keys: up/down pick
 * a row, left/right step it, space/enter switch the light or apply the
 * scene, tab = the next light. "arg": the light to start on ("wiz:<mac>");
 * colours as the battery widget's. */

#define CTUI_WM_WIZVIEW_MAX 32
#define CTUI_WM_WIZVIEW_MAX_HITS 48

typedef struct {
  char *id, *label;
  int on, online, dimming, temp, temp_min, temp_max;
  char scene[32];
  unsigned char rgb[3];
} CTUI_WM_WIZVIEW_LIGHT;

typedef enum {
  CTUI_WM_WIZVIEW_PREV,
  CTUI_WM_WIZVIEW_NEXT,
  CTUI_WM_WIZVIEW_SWITCH,
  CTUI_WM_WIZVIEW_DIM,   /* bars: a click sets, a drag keeps setting */
  CTUI_WM_WIZVIEW_TEMP,
  CTUI_WM_WIZVIEW_SWATCH, /* index: the colour */
  CTUI_WM_WIZVIEW_SCENE_PREV,
  CTUI_WM_WIZVIEW_SCENE_NEXT,
  CTUI_WM_WIZVIEW_SCENE, /* its name: apply */
} CTUI_WM_WIZVIEW_WHAT;

typedef struct {
  int row, col0, col1; /* widget-relative, col1 exclusive */
  CTUI_WM_WIZVIEW_WHAT what;
  int index;
} CTUI_WM_WIZVIEW_HIT;

/* the rows up/down move between */
enum { WIZVIEW_ROW_DIM, WIZVIEW_ROW_TEMP, WIZVIEW_ROW_COLOUR,
       WIZVIEW_ROW_SCENE, WIZVIEW_ROWS };

typedef struct {
  unsigned char fg, bg, dim_fg, sel_fg;
  char *want; /* "arg": the light to show once it's there */

  CTUI_WM_WIZVIEW_LIGHT lights[CTUI_WM_WIZVIEW_MAX];
  int count;
  int at;        /* the light shown */
  int row;       /* the row the keys act on */
  int scene;     /* the scene the scene row offers, 1-32 */
  int swatch;    /* the colour the colour row's keys are on */

  CTUI_WM_WIZVIEW_HIT hits[CTUI_WM_WIZVIEW_MAX_HITS];
  int hit_count;
  CTUI_WM_WIZVIEW_HIT drag; /* the bar being dragged (what < 0: none) */
  int dragging, drag_value;

  CTUI_WM_HUBCONN conn;
} CTUI_WM_WIZVIEW;

CTUI_WM_WIZVIEW ctui_wm_wizview_make(void);
void ctui_wm_wizview_clear(CTUI_WM_WIZVIEW *v);

/* the light rows ("kind": "light") of a {"battery": {"displays": [...]}}
 * snapshot; 1 if it was one */
int ctui_wm_wizview_load(CTUI_WM_WIZVIEW *v, const CTUI_WM_JSON *msg);

void ctui_wm_wizview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* a press (button 0) or the wheel (+1 up, -1 down) at widget-relative
 * (row, col), or a drag (action CTUI_MOUSE_MOTION/RELEASE after a press
 * on a bar): 1 and a hub command in out, 0 if none (the view may still
 * have changed: redraw). Uses the last render's layout. */
int ctui_wm_wizview_mouse(CTUI_WM_WIZVIEW *v, int action, int row, int col,
                          int wheel, char *out, size_t cap);
/* a key (CTUI_KEY_*, ch for a character): the same */
int ctui_wm_wizview_key(CTUI_WM_WIZVIEW *v, int type, uint32_t ch, char *out,
                        size_t cap);

/* the widget, for the plugin's `widget` slot */
CTUI_WIDGET *ctui_wm_wizview_build(const CTUI_WM_JSON *settings, char *err,
                                   size_t cap);

#endif
