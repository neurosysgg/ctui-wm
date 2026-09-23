#ifndef CTUI_WM_BRIGHTNESS_H
#define CTUI_WM_BRIGHTNESS_H

#include "json.h"

#include <systemd/sd-bus.h>

/* Monitor brightness, the way Plasma's brightness sliders do it:
 * powerdevil's org.kde.ScreenBrightness on the session bus, one object per
 * display (/org/kde/ScreenBrightness/displayN: Label, Brightness,
 * MaxBrightness, IsInternal; SetBrightness). powerdevil drives each one
 * however it can (a laptop panel's backlight, KWin's own dimming, DDC/CI);
 * this only reads and sets the level. Followed with DisplaysDBusNames and
 * the objects' PropertiesChanged; reloaded when powerdevil restarts.
 *
 * Part of the "battery" service (battery.h embeds one); the store is
 * plain data, ctui_wm_brightness_bus() follows powerdevil. */

typedef struct {
  char *name;  /* "display0" */
  char *label; /* "Lenovo Group Limited G27qc-30" */
  int value, max;
  int internal; /* a laptop panel */
  int loaded;
} CTUI_WM_DISPLAY;

typedef struct CTUI_WM_BRIGHTNESS CTUI_WM_BRIGHTNESS;
struct CTUI_WM_BRIGHTNESS {
  CTUI_WM_DISPLAY *displays; /* in powerdevil's order */
  int count;
  void (*changed)(CTUI_WM_BRIGHTNESS *br, void *userdata);
  void *userdata;
  /* set by ctui_wm_brightness_bus() */
  sd_bus *bus;
  char *owner;
  sd_bus_slot *slots[3];
};

void ctui_wm_brightness_init(CTUI_WM_BRIGHTNESS *br);
void ctui_wm_brightness_free(CTUI_WM_BRIGHTNESS *br);

/* the display called name, created empty if missing */
CTUI_WM_DISPLAY *ctui_wm_brightness_display(CTUI_WM_BRIGHTNESS *br,
                                            const char *name);

/* the level as a percentage (0 without a max) */
int ctui_wm_brightness_percent(const CTUI_WM_DISPLAY *d);

/* ,"displays":[{"name","label","percent","internal"}], the loaded ones:
 * a JSON member for battery.h's snapshot */
void ctui_wm_brightness_json(const CTUI_WM_BRIGHTNESS *br, CTUI_WM_BUF *out);

/* follows powerdevil's displays on bus (the session bus). 0 on success. */
int ctui_wm_brightness_bus(CTUI_WM_BRIGHTNESS *br, sd_bus *bus);

/* the user set display (name) to percent (clamped to 0-100). Applied to
 * the store at once (a fast wheel builds on its own steps), then sent;
 * -1 if there's no such display or no powerdevil. */
int ctui_wm_brightness_set(CTUI_WM_BRIGHTNESS *br, const char *name,
                           int percent);

/* ... by delta percent from where the store has it now */
int ctui_wm_brightness_step(CTUI_WM_BRIGHTNESS *br, const char *name,
                            int delta);

#endif
