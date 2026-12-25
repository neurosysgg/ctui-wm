#ifndef CTUI_WM_APEX_APEX_H
#define CTUI_WM_APEX_APEX_H

#include "json/json.h"

#include <poll.h>
#include <stddef.h>
#include <time.h>

/* The SteelSeries Apex Pro (the original full-size one, USB 1038:1610),
 * for the apex plugin's "keyboard" service: what its OLED shows and its
 * per-key colours. keyboardctl.md has the recon and the plan.
 *
 * No self-describing protocol: bare vendor HID reports, known from
 * apex-tux (the OLED) and OpenRGB (the colours), checked on this board
 * (firmware 4.16.6). Its five hidraw nodes are the seat user's (uaccess);
 * which is which comes from HID_PHYS's "inputN":
 *   0 boot keyboard, 2 NKRO keyboard, 3 the media roller: read here only
 *     as activity (when a report came, never what it says);
 *   1 vendor page 0xffc0, no report ids: 64-byte input/output reports and
 *     a 642-byte feature report. Used here:
 *       feature 0x61 + 640 bytes: an OLED frame (volatile)
 *       feature 0x00 0x3a n, then n x (HID usage, R, G, B), 643 bytes: the
 *         keys' colours ("direct", volatile)
 *       output 0x3b: the board's own lighting back
 *       output 0x90 -> input "4.16.6": the firmware (a read)
 *   4 vendor page 0xffc1, 64-byte input: undecoded; logged to learn it.
 * The frame is 128x40, 1 bit a pixel, row-major, 16 bytes a row, the
 * leftmost pixel in the top bit. The board takes ~250 frames/s.
 *
 * Nothing here writes the keyboard's flash (keyboardctl.md's rule): the
 * frame and the direct colours are gone at the next power-up, and 0x3b
 * only hands the lighting back to what the flash already says.
 *
 * The store and the reports are plain data; the tests drive the service
 * with their own send() and fds. ctui_wm_apex_open() adds the real
 * board. */

#define CTUI_WM_APEX_W 128
#define CTUI_WM_APEX_H 40
#define CTUI_WM_APEX_ROW (CTUI_WM_APEX_W / 8)
#define CTUI_WM_APEX_FRAME (CTUI_WM_APEX_ROW * CTUI_WM_APEX_H) /* 640 */
#define CTUI_WM_APEX_OLED_REPORT 642
#define CTUI_WM_APEX_RGB_REPORT 643
#define CTUI_WM_APEX_RGB_KEYS ((CTUI_WM_APEX_RGB_REPORT - 3) / 4) /* 160 */
#define CTUI_WM_APEX_OUT_REPORT 65 /* report id 0 + 64 */
#define CTUI_WM_APEX_MAX_FDS 5
#define CTUI_WM_APEX_RESCAN_MS 30000
#define CTUI_WM_APEX_BLANK_S                                                   \
  300                           /* no key for this long: the OLED goes dark    \
                                 */
#define CTUI_WM_APEX_SHIFT_S 60 /* the picture moves by a pixel this often */
#define CTUI_WM_APEX_EVENTS 16  /* iface 4's report kinds logged */

enum {
  CTUI_WM_APEX_VENDOR = 0x1038,
  CTUI_WM_APEX_PRODUCT = 0x1610,
  CTUI_WM_APEX_OLED_ID = 0x61,
  CTUI_WM_APEX_DIRECT = 0x3a,
  CTUI_WM_APEX_ONBOARD = 0x3b,
  CTUI_WM_APEX_FIRMWARE = 0x90,
};

/* what the OLED shows (1 = lit) */
typedef struct {
  unsigned char px[CTUI_WM_APEX_FRAME];
} CTUI_WM_APEX_BITS;

void ctui_wm_apex_px(CTUI_WM_APEX_BITS *bits, int x, int y, int on);
int ctui_wm_apex_px_get(const CTUI_WM_APEX_BITS *bits, int x, int y);
/* the rectangle x,y w*h filled with on (clipped) */
void ctui_wm_apex_fill(CTUI_WM_APEX_BITS *bits, int x, int y, int w, int h,
                       int on);
/* the time as HH:MM in big digits, centred (step 1's only program) */
void ctui_wm_apex_clock(CTUI_WM_APEX_BITS *bits, int hour, int minute);

/* the burn-in shift for `step`: an offset within one pixel, going round
 * the eight neighbours and the centre */
void ctui_wm_apex_shift(int step, int *dx, int *dy);

/* the OLED report for b moved by dx,dy (what leaves the screen is lost) */
void ctui_wm_apex_oled_report(const CTUI_WM_APEX_BITS *bits, int dx, int dy,
                              unsigned char out[CTUI_WM_APEX_OLED_REPORT]);
/* the direct-colour report: key i (a HID usage) gets rgb[i]. The count
 * sent (at most CTUI_WM_APEX_RGB_KEYS) */
int ctui_wm_apex_rgb_report(const unsigned char *keys,
                            const unsigned char (*rgb)[3], int count,
                            unsigned char out[CTUI_WM_APEX_RGB_REPORT]);
/* the board's keys as HID usages (OpenRGB's gen-1 list: the full size,
 * both layouts); their count */
int ctui_wm_apex_keys(const unsigned char **keys);

/* "#rrggbb" into rgb: 0, or -1 */
int ctui_wm_apex_color(const char *text, unsigned char rgb[3]);

/* a /sys/class/hidraw/<node>/device/uevent's text: the interface number
 * if it is one of the board's nodes, else -1 */
int ctui_wm_apex_uevent(const char *text);

/* what's on the OLED */
typedef enum {
  CTUI_WM_APEX_SHOW_CLOCK,
  CTUI_WM_APEX_SHOW_NONE,
} CTUI_WM_APEX_SHOW;

typedef struct CTUI_WM_APEX CTUI_WM_APEX;
struct CTUI_WM_APEX {
  /* the config ("keyboard" object) */
  CTUI_WM_APEX_SHOW show;
  long blank_ms; /* 0: never */
  long shift_ms; /* 0: never */
  int has_color; /* "color": every key this colour (else the board's own) */
  unsigned char color[3];
  const char *sysfs; /* /sys/class/hidraw; another for tests */

  /* the board: fds[1] the command node (-1: not there), the rest read
   * for activity (0, 2, 3) and events (4) */
  int fds[CTUI_WM_APEX_MAX_FDS];
  char firmware[32];
  /* a report to the command node: feature (HIDIOCSFEATURE) or output
   * (write); 0, or -1. The tests replace it */
  int (*send)(CTUI_WM_APEX *apex, int feature, const unsigned char *buf,
              size_t len);
  void *send_data;
  /* the wall clock (the clock's time); NULL: time() */
  time_t (*wall)(void);

  /* the OLED */
  int blanked;      /* dark: no key for blank_ms, or "blank" */
  int held_dark;    /* "blank": dark until "wake", keys or not */
  long last_key;    /* the last activity report */
  long shift_at;    /* the next shift (and resend) */
  int shift_n;      /* the shift step */
  long minute_at;   /* the clock's next minute */
  int shown_minute; /* the minute drawn (-1: none) */
  int lit_rgb;      /* direct colours were sent: 0x3b at the end */
  unsigned char event_kinds[CTUI_WM_APEX_EVENTS][4]; /* iface 4's, logged */
  int event_n;

  int epfd; /* every node's fd (-1: not opened) */
  long rescan_at;
};

/* the store from a "keyboard" config object; -1 with why in err */
int ctui_wm_apex_init(CTUI_WM_APEX *apex, const CTUI_JSON *settings, char *err,
                      size_t cap);
/* the OLED dark and the lighting handed back (if the board is there), the
 * nodes closed */
void ctui_wm_apex_free(CTUI_WM_APEX *apex);

/* the board is there (the command node on fds[1]): the lighting and the
 * OLED set up from now */
void ctui_wm_apex_attach(CTUI_WM_APEX *apex, long now_ms);
/* a report from node iface: activity (0, 2, 3) or an event (4) */
void ctui_wm_apex_input(CTUI_WM_APEX *apex, int iface,
                        const unsigned char *report, int len, long now_ms);
/* the frame due now sent (or the dark one), if the board is there */
void ctui_wm_apex_draw(CTUI_WM_APEX *apex, long now_ms);

/* a widget's or the shell's {"cmd":"keyboard","action":...}: "blank" (dark
 * until "wake"), "wake", "show" + "what" ("clock" | "none"), "color" +
 * "value" ("#rrggbb": every key; "" or none: the board's own lighting
 * back). 1 if it was one of ours */
int ctui_wm_apex_command(CTUI_WM_APEX *apex, const CTUI_JSON *msg, long now_ms);

/* --- the board --- */

/* finds the board's nodes and starts on them; 0, or -1 */
int ctui_wm_apex_open(CTUI_WM_APEX *apex, long now_ms);
int ctui_wm_apex_prepare(CTUI_WM_APEX *apex, struct pollfd *poll_fds);
void ctui_wm_apex_dispatch(CTUI_WM_APEX *apex, const struct pollfd *poll_fds,
                           long now_ms);
long ctui_wm_apex_next_ms(const CTUI_WM_APEX *apex, long now_ms);
void ctui_wm_apex_tick(CTUI_WM_APEX *apex, long now_ms);

#endif
