#ifndef CTUI_WM_SETTINGS_LIVE_H
#define CTUI_WM_SETTINGS_LIVE_H

#include "json/json.h"

#include <stddef.h>

/* ctui-settings' Sound, Network, Bluetooth, Power and Mouse pages: the
 * running supervisor's services as the bar widgets see them (the hub's
 * "volume", "network", "bluetooth" and "battery" state), flattened into
 * rows, and the hub commands the pages send back. Nothing here talks to
 * PipeWire, NM, bluez or a mouse itself: the Mouse page is the "mouse"
 * service's (plugins/hidpp) extras in the battery snapshot, and its
 * commands the ones the hidpp popup sends, so one process owns the mouse. */

typedef enum {
  CTUI_WM_LIVE_SOUND,
  CTUI_WM_LIVE_NETWORK,
  CTUI_WM_LIVE_BLUETOOTH,
  CTUI_WM_LIVE_POWER, /* the "battery" service: profiles, sleep, brightness */
  CTUI_WM_LIVE_MOUSE, /* the "mouse" service's mice, by the battery's */
} CTUI_WM_LIVE_PAGE;

typedef enum {
  CTUI_WM_LIVE_HEAD,    /* a section's title */
  CTUI_WM_LIVE_SINK,    /* an output */
  CTUI_WM_LIVE_SOURCE,  /* an input */
  CTUI_WM_LIVE_STREAM,  /* an app playing */
  CTUI_WM_LIVE_WIRED,   /* a wired device */
  CTUI_WM_LIVE_WIFI,    /* the Wi-Fi switch */
  CTUI_WM_LIVE_NET,     /* a Wi-Fi network */
  CTUI_WM_LIVE_ADAPTER, /* the Bluetooth adapter */
  CTUI_WM_LIVE_DEVICE,  /* a Bluetooth device */
  CTUI_WM_LIVE_PROFILE, /* a power profile */
  CTUI_WM_LIVE_BLOCK,   /* "block sleep & lock" */
  CTUI_WM_LIVE_DISPLAY, /* a monitor's brightness */
  CTUI_WM_LIVE_BATTERY, /* a battery (read only) */
  CTUI_WM_LIVE_AWAKE,   /* something else keeping it awake (read only) */
  /* a mouse's (item: its extras entry; its heading has it too) */
  CTUI_WM_LIVE_MOUSE_DPI,
  CTUI_WM_LIVE_MOUSE_RATE,
  CTUI_WM_LIVE_MOUSE_LOD,   /* lift-off distance, when it has one */
  CTUI_WM_LIVE_MOUSE_LIGHT, /* its lights, when it has them */
  CTUI_WM_LIVE_MOUSE_MODE,  /* host / onboard */
  /* the onboard profile's (index: which), when the mouse has one */
  CTUI_WM_LIVE_MOUSE_LEVEL,  /* a DPI level */
  CTUI_WM_LIVE_MOUSE_BUTTON, /* a button's mapping */
} CTUI_WM_LIVE_KIND;

typedef struct {
  CTUI_WM_LIVE_KIND kind;
  const CTUI_JSON *item; /* in the state's doc; NULL for a heading */
  const char *title;     /* a heading's */
  int index;             /* a level's or button's */
} CTUI_WM_LIVE_ROW;

typedef struct {
  CTUI_WM_LIVE_PAGE page;
  CTUI_JSON *doc; /* the state, copied */
  CTUI_WM_LIVE_ROW *rows;
  int count;
  int loaded; /* the service answered (has its data) */
  int got;    /* a state message arrived at all */
  int drawn;  /* controls are drawn over the cells: a mark takes 3 (its
               * button and a gap before the name), not "● " */
} CTUI_WM_LIVE;

/* the hub role and state key of page: "volume", "network", "bluetooth",
 * "battery" (Power and Mouse) */
const char *ctui_wm_live_role(CTUI_WM_LIVE_PAGE page);
/* the config's section for page's service: the role, "mouse" for Mouse */
const char *ctui_wm_live_service(CTUI_WM_LIVE_PAGE page);

/* msg (a hub message) taken in if it's page's state: 1, else 0 */
int ctui_wm_live_take(CTUI_WM_LIVE *live, const CTUI_JSON *msg);
void ctui_wm_live_clear(CTUI_WM_LIVE *live);

/* What a cell's text starts with, for a screen that draws controls (the
 * look): the first `cells` columns of the text are that control showing
 * value of max; the rest of the text stays. */
typedef enum {
  CTUI_WM_LIVE_CTL_NONE,
  CTUI_WM_LIVE_CTL_MARK,   /* "● " / "  ": the one in use (value 1) or not */
  CTUI_WM_LIVE_CTL_BAR,    /* a volume / brightness bar */
  CTUI_WM_LIVE_CTL_SIGNAL, /* Wi-Fi bars */
  CTUI_WM_LIVE_CTL_SWITCH, /* "on" / "off" (padded to cells) */
  CTUI_WM_LIVE_CTL_LOCK,   /* 🔒: a secured network */
} CTUI_WM_LIVE_CTL;

CTUI_WM_LIVE_CTL ctui_wm_live_control(const CTUI_WM_LIVE *live, int i, int col,
                                      int *cells, int *value, int *max);

/* row i's text in column col (0: what, 1: its state, 2: more) */
void ctui_wm_live_cell(const CTUI_WM_LIVE *live, int i, int col, char *out,
                       size_t cap);

/* the command for row i: "enter" (make default / connect / disconnect /
 * pair, whichever fits; a mouse's next DPI preset / rate / lift-off,
 * host <-> onboard), "up" / "down" (volume, brightness, a mouse's row),
 * "mute", "wifi" (the
 * switch), "scan", "forget", "power", "remove". A JSON line in out: 0, or
 * -1 when it doesn't apply to that row. what (may be NULL) gets what it
 * does, for the status line */
int ctui_wm_live_command(const CTUI_WM_LIVE *live, int i, const char *verb,
                         char *out, size_t cap, char *what, size_t what_cap);

/* a mouse's button row i set to want ("default", "left", ...,
 * "key:ctrl+c"), or its level row i to dpi (0: the factory's): the
 * command in out, 0; -1 if row i isn't one. what as above */
int ctui_wm_live_mouse_button(const CTUI_WM_LIVE *live, int i, const char *want,
                              char *out, size_t cap, char *what,
                              size_t what_cap);
int ctui_wm_live_mouse_level(const CTUI_WM_LIVE *live, int i, int dpi,
                             char *out, size_t cap, char *what,
                             size_t what_cap);
/* row i's button: what it does now, its factory binding and the want
 * (names as the service gives them; "" if row i isn't a button) */
void ctui_wm_live_mouse_binding(const CTUI_WM_LIVE *live, int i, char *now,
                                char *factory, char *want, size_t cap);

/* the first row the cursor can be on at or after i (dir 1) or before
 * (dir -1): headings are skipped; -1 if none */
int ctui_wm_live_next(const CTUI_WM_LIVE *live, int i, int dir);

#endif
