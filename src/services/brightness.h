#ifndef CTUI_WM_BRIGHTNESS_H
#define CTUI_WM_BRIGHTNESS_H

#include "base/bus.h"
#include "json/buf.h"

/* Monitor brightness, the way Plasma's brightness sliders do it:
 * powerdevil's org.kde.ScreenBrightness on the session bus, one object per
 * display (/org/kde/ScreenBrightness/displayN: Label, Brightness,
 * MaxBrightness, IsInternal; SetBrightness). powerdevil drives each one
 * however it can (a laptop panel's backlight, KWin's own dimming, DDC/CI);
 * this only reads and sets the level. Followed with DisplaysDBusNames and
 * the objects' PropertiesChanged; reloaded when powerdevil restarts.
 *
 * Without powerdevil (after CTUI_WM_BRIGHTNESS_LOCAL_MS, so a powerdevil
 * restart doesn't trigger it), the displays are driven locally instead:
 *  - monitors over DDC/CI through `ddcutil` (CTUI_WM_DDCUTIL names another
 *    program): `detect` once, then `getvcp 10` per monitor and `setvcp
 *    10` for a change, one child at a time, async (the pipe's EOF ends a
 *    job). A wheel's steps collapse into the latest level while a set is
 *    in flight. Named by connector ("DP-1"); a monitor that won't tell
 *    its brightness is dropped.
 *  - laptop panels from /sys/class/backlight (CTUI_WM_BACKLIGHT_DIR for
 *    another dir): read there (again every CTUI_WM_BRIGHTNESS_REREAD_MS:
 *    brightness keys change it behind our back), set through logind's
 *    Session.SetBrightness on the system bus (no root needed).
 * powerdevil turning up stops all of it.
 *
 * Part of the "battery" service (battery.h embeds one); the store is
 * plain data, ctui_wm_brightness_bus() follows powerdevil. */

#include <poll.h>
#include <sys/types.h>

#define CTUI_WM_BRIGHTNESS_LOCAL_MS 3000
#define CTUI_WM_BRIGHTNESS_REREAD_MS 5000

typedef struct {
  char *name;  /* "display0" */
  char *label; /* "Lenovo Group Limited G27qc-30" */
  int value, max;
  int internal; /* a laptop panel */
  int loaded;
  /* driven locally: the monitor's /dev/i2c-N, or -1 for a backlight
   * (name = its /sys/class/backlight entry); a level to send once the one
   * in flight is done, else -1 */
  int i2c, want;
} CTUI_WM_DISPLAY;

typedef struct CTUI_WM_BRIGHTNESS CTUI_WM_BRIGHTNESS;
struct CTUI_WM_BRIGHTNESS {
  CTUI_WM_DISPLAY *displays; /* in powerdevil's order */
  int count;
  void (*changed)(CTUI_WM_BRIGHTNESS *brightness, void *userdata);
  void *userdata;
  /* more rows after the monitors' (a plugin's lights): display objects,
   * each after a ',' when *count_out is non-zero (counted up) */
  void (*more)(CTUI_BUF *out, int *count_out, void *userdata);
  void *more_data;
  /* set by ctui_wm_brightness_bus() */
  sd_bus *bus;
  char *owner;
  sd_bus_slot *slots[3];
  /* without powerdevil: logind's bus (for a backlight), set by the
   * caller; local_at_ms: when to go local (0: not due); local: driven
   * locally; job: the ddcutil child running (0: none) */
  sd_bus *system;
  long local_at_ms, reread_at_ms;
  int local, job, job_fd;
  int job_pidfd; /* a pidfd: the supervisor's waitpid(-1) may reap it */
  char *job_display;
  CTUI_BUF job_out;
};

void ctui_wm_brightness_init(CTUI_WM_BRIGHTNESS *brightness);
void ctui_wm_brightness_free(CTUI_WM_BRIGHTNESS *brightness);

/* the display called name, created empty if missing */
CTUI_WM_DISPLAY *ctui_wm_brightness_display(CTUI_WM_BRIGHTNESS *brightness,
                                            const char *name);

/* the level as a percentage (0 without a max) */
int ctui_wm_brightness_percent(const CTUI_WM_DISPLAY *display);

/* ,"displays":[{"name","label","percent","internal"}], the loaded ones:
 * a JSON member for battery.h's snapshot */
void ctui_wm_brightness_json(const CTUI_WM_BRIGHTNESS *brightness,
                             CTUI_BUF *out);

/* follows powerdevil's displays on bus (the session bus). 0 on success. */
int ctui_wm_brightness_bus(CTUI_WM_BRIGHTNESS *brightness, sd_bus *bus);

/* the user set display (name) to percent (clamped to 0-100). Applied to
 * the store at once (a fast wheel builds on its own steps), then sent;
 * -1 if there's no such display or no powerdevil. */
int ctui_wm_brightness_set(CTUI_WM_BRIGHTNESS *brightness, const char *name,
                           int percent);

/* ... by delta percent from where the store has it now */
int ctui_wm_brightness_step(CTUI_WM_BRIGHTNESS *brightness, const char *name,
                            int delta);

/* the local side's poll loop: the ddcutil child's pipe (1 if `poll_fds` was
 * filled), reading it, and the timers (ms until due, -1: none) */
int ctui_wm_brightness_prepare(CTUI_WM_BRIGHTNESS *brightness,
                               struct pollfd *poll_fds);
void ctui_wm_brightness_dispatch(CTUI_WM_BRIGHTNESS *brightness,
                                 const struct pollfd *poll_fds, long now_ms);
long ctui_wm_brightness_next_ms(const CTUI_WM_BRIGHTNESS *brightness,
                                long now_ms);
void ctui_wm_brightness_tick(CTUI_WM_BRIGHTNESS *brightness, long now_ms);

/* `ddcutil detect --brief` into the store (monitors, unloaded) and a
 * `getvcp 10 --terse` reply into d: 0, or -1 if it isn't one */
int ctui_wm_brightness_parse_detect(CTUI_WM_BRIGHTNESS *brightness,
                                    const char *out);
int ctui_wm_brightness_parse_vcp(CTUI_WM_DISPLAY *display, const char *out);

#endif
