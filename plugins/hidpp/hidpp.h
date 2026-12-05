#ifndef CTUI_WM_HIDPP_H
#define CTUI_WM_HIDPP_H

#include "json/json.h"

#include <poll.h>

/* Logitech mice over HID++ 2.0 (the protocol Solaar and G HUB speak), for
 * the hidpp plugin's "mouse" service: sensitivity, report rate, lift-off
 * distance, and onboard profiles vs host mode.
 *
 * The kernel's hid-logitech-dj/-hidpp give every paired or wired device a
 * hidraw node of its own (DRIVER=logitech-hidpp-device); uaccess makes it
 * the seat user's, so no udev rule or root. A request is a long report
 * (0x11, 20 bytes): device index (the n of HID_PHYS "...:n" behind a
 * receiver, 0xff wired), feature index, function << 4 | software id, 16
 * bytes of parameters; the reply echoes the first four, an error comes
 * back as feature 0xff (HID++ 2.0) or a short 0x10 report with 0x8f
 * (HID++ 1.0: the receiver, e.g. for a device that is asleep). Features
 * are found by the root feature (index 0) GetFeature(code). Used here:
 *   0x2202 extended adjustable DPI: 1 caps (Y apart? LOD?), 2 the DPI list
 *          (paged; 0xe000|step then the last value = a range), 5 get,
 *          6 set [sensor, x, y, lod]
 *   0x8061 extended report rate: 1 the rates (bit n = 125 << n Hz),
 *          2 get, 3 set [n]
 *   0x8100 onboard profiles: 1 set mode (1 onboard, 2 host), 2 get mode,
 *          4 the active profile
 *   0x1d4b wireless device status: its event = the mouse (re)connected
 * and, on mice without 0x2202/0x8061 (the G502 X PLUS), the older pair:
 *   0x2201 adjustable DPI: 1 the DPI list [sensor] (one reply, the same
 *          encoding from its second byte), 2 get [sensor] -> [sensor,
 *          dpi, default], 3 set [sensor, dpi]; no Y, no LOD
 *   0x8060 report rate: 0 the rates (bit n = n + 1 ms), 1 get (ms),
 *          2 set [ms]
 * and the lights (Solaar's RGB_EFFECTS code is the reference):
 *   0x8071 RGB effects: 0 info -- [ff ff 00] -> the zone count at [2],
 *          [zone ff 00] -> its effect count at [4], [zone effect 00] ->
 *          the effect's id at [2..3] (0 disabled, 1 static); 1 set an
 *          effect [zone, effect, 10 params (static: r g b), 1]; 5 software
 *          control [1, 3, flags] (flags 4: the mouse tells when it idles,
 *          2: when it's used again) / [1, 0, 0] gives it back; its event 1
 *          = user activity [0 idle, else active]
 *   0x8081 per-key lighting v2 (the G502's 8 LEDs, keys 1-8): 0 [0, page]
 *          -> [0, page, 14 bytes of bitmap] (key k of page n: bit
 *          (n * 14 * 8 + k) of the three pages one after another); 1 [key,
 *          r, g, b] x 4 sets them; 7 [0] shows what was set (a frame).
 *          Only over a static effect, so a zone under LEDs that are set
 *          is static in the light's colour (black when the light is off or
 *          the mouse's own) and each LED gets its colour every frame
 * Taking the lights means host mode too, and the mouse's own idle dimming
 * is then ours: the lights go off when it reports idle and come back when
 * it's used.
 * Only in host mode do the sensor settings stick (in onboard mode the
 * active profile in the mouse's flash rules), and host mode is lost when
 * the mouse powers off: the service keeps what the user set per serial in
 * a state file and sets it again whenever the mouse (re)connects. A mouse
 * nobody changed is left alone, in whatever mode it is in.
 *
 * The store and the messages are plain data (the tests drive them over a
 * socketpair); ctui_wm_hidpp_open() adds the real devices. */

#define CTUI_WM_HIDPP_MAX_DEVS 8
#define CTUI_WM_HIDPP_MAX_QUEUE 48
#define CTUI_WM_HIDPP_MAX_ZONES 4
#define CTUI_WM_HIDPP_MAX_LEDS 16
#define CTUI_WM_HIDPP_MAX_RANGES 16
#define CTUI_WM_HIDPP_SWID 0x0b
#define CTUI_WM_HIDPP_TIMEOUT_MS 1500
#define CTUI_WM_HIDPP_RETRY_MS 10000  /* a device that didn't answer */
#define CTUI_WM_HIDPP_RESCAN_MS 30000 /* /sys/class/hidraw */
#define CTUI_WM_HIDPP_RATES 7         /* 125 Hz .. 8 kHz */

/* a request's purpose, so its reply knows where it goes */
typedef enum {
  CTUI_WM_HIDPP_FEAT_DPI,
  CTUI_WM_HIDPP_FEAT_RATE,
  CTUI_WM_HIDPP_FEAT_DPI_V1,  /* 0x2201, asked when 0x2202 isn't there */
  CTUI_WM_HIDPP_FEAT_RATE_V1, /* 0x8060, when 0x8061 isn't */
  CTUI_WM_HIDPP_FEAT_ONBOARD,
  CTUI_WM_HIDPP_FEAT_RGB,
  CTUI_WM_HIDPP_FEAT_PERKEY,
  CTUI_WM_HIDPP_FEAT_WSTATUS, /* the last feature lookup (a refused one
                               * fails the probe) */
  CTUI_WM_HIDPP_DPI_CAPS,
  CTUI_WM_HIDPP_DPI_LIST,
  CTUI_WM_HIDPP_DPI_GET,
  CTUI_WM_HIDPP_DPI_SET,
  CTUI_WM_HIDPP_RATE_LIST,
  CTUI_WM_HIDPP_RATE_GET,
  CTUI_WM_HIDPP_RATE_SET,
  CTUI_WM_HIDPP_MODE_GET,
  CTUI_WM_HIDPP_MODE_SET,
  CTUI_WM_HIDPP_PROFILE_GET,
  CTUI_WM_HIDPP_RGB_INFO,
  CTUI_WM_HIDPP_RGB_ZONE,
  CTUI_WM_HIDPP_RGB_EFFECT,
  CTUI_WM_HIDPP_RGB_SW,
  CTUI_WM_HIDPP_RGB_SET,
  CTUI_WM_HIDPP_PERKEY_KEYS,
  CTUI_WM_HIDPP_PERKEY_SET,
  CTUI_WM_HIDPP_PERKEY_FRAME,
} CTUI_WM_HIDPP_KIND;

/* a light want: CTUI_WM_HIDPP_LIGHT_* or 0xRRGGBB */
#define CTUI_WM_HIDPP_LIGHT_PROFILE (-2) /* leave them to the mouse */
#define CTUI_WM_HIDPP_LIGHT_OFF (-1)
/* an LED's want: CTUI_WM_HIDPP_LED_SAME (as the light), _OFF or 0xRRGGBB */
#define CTUI_WM_HIDPP_LED_SAME (-2)
#define CTUI_WM_HIDPP_LED_OFF (-1)

typedef struct {
  CTUI_WM_HIDPP_KIND kind;
  unsigned char msg[20];
} CTUI_WM_HIDPP_REQ;

/* the DPI values: from..to by step (a single value: from == to) */
typedef struct {
  int from, to, step;
} CTUI_WM_HIDPP_RANGE;

/* what the user set, kept per serial: host mode with these */
typedef struct {
  char serial[32];
  int dpi;                          /* 0 = leave */
  int rate;                         /* Hz, 0 = leave */
  int lod;                          /* 0-2, -1 = leave */
  int light;                        /* CTUI_WM_HIDPP_LIGHT_*, or a colour */
  int leds[CTUI_WM_HIDPP_MAX_LEDS]; /* CTUI_WM_HIDPP_LED_*, or a colour */
} CTUI_WM_HIDPP_WANT;

typedef struct {
  char serial[32]; /* HID_UNIQ = UPower's Serial: the id */
  char name[64];   /* HID_NAME, "Logitech " dropped */
  char path[64];   /* /dev/hidrawN */
  int fd;          /* -1: closed */
  int index;       /* the device index */
  int online;      /* answered its last request */
  int ready;       /* its settings read (the probe went through) */
  int probing;
  long retry_at; /* offline: when to probe again (0 = not waiting) */

  /* feature indices, 0 = the mouse hasn't got it */
  unsigned char f_dpi, f_rate, f_onboard, f_wstatus, f_rgb, f_perkey;
  int dpi_v1, rate_v1; /* f_dpi is 0x2201's, f_rate 0x8060's */

  int dpi, dpi_y, lod; /* lod: 0-2, -1 = none */
  int has_y, has_lod;
  CTUI_WM_HIDPP_RANGE dpis[CTUI_WM_HIDPP_MAX_RANGES];
  int dpi_n;
  unsigned char dpi_raw[128]; /* the list's pages, gathered */
  int dpi_raw_n;
  unsigned rates; /* bit n: 125 << n Hz */
  int rate;       /* Hz, 0 = unknown */
  int onboard;    /* 1 = onboard profiles rule, 0 = host mode */
  int profile;    /* the active one (onboard) */

  /* the lights: per zone the indices of its static and disabled effects
   * (-1: none) */
  int zone_n;
  int zone_static[CTUI_WM_HIDPP_MAX_ZONES], zone_off[CTUI_WM_HIDPP_MAX_ZONES];
  int light; /* as set: CTUI_WM_HIDPP_LIGHT_* or a colour */
  int sw;    /* the lights are ours (software control) */
  int idle;  /* ours and off because the mouse reported idle */
  /* the LEDs one by one (0x8081): their key ids, and each as set */
  int led_n;
  unsigned char led_id[CTUI_WM_HIDPP_MAX_LEDS];
  int leds[CTUI_WM_HIDPP_MAX_LEDS];

  CTUI_WM_HIDPP_REQ queue[CTUI_WM_HIDPP_MAX_QUEUE];
  int queued;
  long sent_at; /* the head was written then (0: not yet) */
} CTUI_WM_HIDPP_DEV;

typedef struct CTUI_WM_HIDPP CTUI_WM_HIDPP;
struct CTUI_WM_HIDPP {
  CTUI_WM_HIDPP_DEV devs[CTUI_WM_HIDPP_MAX_DEVS];
  int count;

  /* the config ("mouse" object) */
  char state_path[512]; /* where the wants are kept */
  int presets[8];       /* the popup's DPI buttons */
  int preset_n;
  const char *sysfs; /* /sys/class/hidraw; another for tests */

  /* the wants, kept in state_path as {"<serial>": {"dpi","rate","lod",
   * "light","leds"?}} */
  CTUI_WM_HIDPP_WANT wants[CTUI_WM_HIDPP_MAX_DEVS];
  int want_n;

  void (*changed)(CTUI_WM_HIDPP *h, void *userdata);
  void *userdata;

  int epfd; /* every device's fd (-1: not opened) */
  long rescan_at;
};

/* the store from a "mouse" config object; -1 with why in err */
int ctui_wm_hidpp_init(CTUI_WM_HIDPP *h, const CTUI_JSON *settings, char *err,
                       size_t cap);
void ctui_wm_hidpp_free(CTUI_WM_HIDPP *h);

CTUI_WM_HIDPP_DEV *ctui_wm_hidpp_find(CTUI_WM_HIDPP *h, const char *serial);

/* a device on fd (the tests': one end of a socketpair), probed from now:
 * its features, then its settings, then what the user wants for it. The
 * store owns fd. NULL when full */
CTUI_WM_HIDPP_DEV *ctui_wm_hidpp_add(CTUI_WM_HIDPP *h, int fd, int index,
                                     const char *serial, const char *name,
                                     long now_ms);
/* its fd closed and the device dropped (unplugged) */
void ctui_wm_hidpp_remove(CTUI_WM_HIDPP *h, CTUI_WM_HIDPP_DEV *d);

/* a report read from d's fd: a reply to the request in flight (the next
 * one is written), an error, or an event. 1 if anything shown changed */
int ctui_wm_hidpp_input(CTUI_WM_HIDPP *h, CTUI_WM_HIDPP_DEV *d,
                        const unsigned char *r, int n, long now_ms);

/* the DPI list's bytes (0xe000|step, last = a range; 0 ends it) as
 * ranges; the count */
int ctui_wm_hidpp_dpi_ranges(const unsigned char *raw, int n,
                             CTUI_WM_HIDPP_RANGE *out, int cap);
/* the value of d's list nearest dpi (dpi itself when there's no list) */
int ctui_wm_hidpp_dpi_snap(const CTUI_WM_HIDPP_DEV *d, int dpi);
/* the next value from dpi in d's list, dir +1/-1, on a grid of 50 below
 * 1000, 100 up to 5000, then 500 (the list itself goes in steps of 1-5) */
int ctui_wm_hidpp_dpi_step(const CTUI_WM_HIDPP_DEV *d, int dpi, int dir);

/* the battery widget's extras for the mice: {"serial","note":"1600 dpi",
 * "widget":"hidpp","arg":serial,"mouse":{...}} each after a ',' when *n is
 * non-zero (counted up); "mouse": name, online, ready, mode "host" |
 * "onboard", profile, dpi, dpi_min, dpi_max, rate, rates [Hz...], lod
 * (-1 none), presets, lights (true: it has them), light (as set: -2 the
 * mouse's own, -1 off, else 0xRRGGBB), and with LEDs of its own leds [one
 * per LED, as set: -2 as the light, -1 off, else 0xRRGGBB] */
void ctui_wm_hidpp_extras(const CTUI_WM_HIDPP *h, CTUI_BUF *out, int *n);

/* a widget's {"cmd":"mouse","serial","action":"set","dpi"?|"dpi_step"?
 * (+1/-1),"rate"?,"lod"?,"light"? (-2 the mouse's own, -1 off, a colour),
 * "leds"? [each LED's: -2 as the light, -1 off, a colour], "led"? [index,
 * the same]}
 * (host mode with these: kept and sent) or
 * {"action":"onboard"} (back to the mouse's own profiles, the wants forgotten):
 * 1 if it was one of ours. The wants are saved (state_path) */
int ctui_wm_hidpp_command(CTUI_WM_HIDPP *h, const CTUI_JSON *msg, long now_ms);

/* the wants kept for serial, or NULL (the mouse is left alone) */
const CTUI_WM_HIDPP_WANT *ctui_wm_hidpp_want(const CTUI_WM_HIDPP *h,
                                             const char *serial);
/* the wants from / into state_path; 0, or -1 */
int ctui_wm_hidpp_load(CTUI_WM_HIDPP *h);
int ctui_wm_hidpp_save(const CTUI_WM_HIDPP *h);

/* --- the devices --- */

/* finds the hidraw devices and starts on them; 0, or -1 */
int ctui_wm_hidpp_open(CTUI_WM_HIDPP *h, long now_ms);
/* a /sys/class/hidraw/<node>/device/uevent's text: 1 and the device's
 * index, serial and name if it is one for us */
int ctui_wm_hidpp_uevent(const char *text, int *index, char *serial,
                         size_t serial_cap, char *name, size_t name_cap);
int ctui_wm_hidpp_prepare(CTUI_WM_HIDPP *h, struct pollfd *pfd);
void ctui_wm_hidpp_dispatch(CTUI_WM_HIDPP *h, const struct pollfd *pfd,
                            long now_ms);
/* reads whatever d's fd has (the tests call it for their devices) */
void ctui_wm_hidpp_read(CTUI_WM_HIDPP *h, CTUI_WM_HIDPP_DEV *d, long now_ms);
long ctui_wm_hidpp_next_ms(const CTUI_WM_HIDPP *h, long now_ms);
void ctui_wm_hidpp_tick(CTUI_WM_HIDPP *h, long now_ms);

#endif
