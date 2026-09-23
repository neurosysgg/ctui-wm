#ifndef CTUI_WM_OSD_H
#define CTUI_WM_OSD_H

#include "json.h"

#include <systemd/sd-bus.h>

/* The on-screen display: org.kde.osdService at /org/kde/osdService on the
 * name org.kde.plasmashell, run by the supervisor. Without plasmashell,
 * kded6 still calls it -- plasma-pa's audioshortcutsservice on volume
 * keys (volumeChanged, microphoneVolumeChanged, showText), the keyboard
 * module on layout switches (kbdLayoutChanged), powerdevil on brightness
 * keys -- and nothing shows up. ctui-wm answers those calls with an overlay
 * popup ("ctui-wm osd", launched like the notification popup).
 *
 * The name is plasmashell's own, which it claims as a unique KDBusService
 * without replacing anyone: holding it when plasmashell starts would make
 * the new plasmashell think it's already running. So ctui-wm only wants
 * the name while plasmashell's systemd unit is down, and lets go the
 * moment the unit starts activating (before plasmashell runs). Without
 * systemd on the bus (a private test bus) it simply queues for it.
 *
 * Like notify.h, the state is plain data (the tests drive it via
 * ctui_wm_osd_call()); ctui_wm_osd_bus() puts it on a bus. */

typedef struct {
  int visible;
  char icon[64];   /* freedesktop icon name, as the caller sent it */
  char label[64];  /* "Volume", "Microphone", ... ("" for plain text) */
  char text[256];  /* the text of a text OSD, or extra info */
  int value, max;  /* a progress OSD: value of max; value -1 = text only */
  long until_ms;   /* monotonic ms when it hides */
  unsigned seq;    /* bumps on every show, so a repeat still counts */
  int timeout_ms;  /* from the config's "osd" object */

  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(void *userdata);
  void *userdata;

  /* set by ctui_wm_osd_bus() */
  sd_bus *bus;
  sd_bus_slot *slots[6];
  char unit_path[256]; /* plasmashell's systemd unit, "" = no systemd */
  char unit_state[32]; /* its last ActiveState */
  int want_name;       /* 1 while we hold or queue for org.kde.plasmashell */
} CTUI_WM_OSD;

/* arguments of one osdService call, however it's typed */
#define CTUI_WM_OSD_MAX_ARGS 4
typedef struct {
  int ints[CTUI_WM_OSD_MAX_ARGS], int_count;
  const char *strs[CTUI_WM_OSD_MAX_ARGS];
  int str_count;
  int bools[CTUI_WM_OSD_MAX_ARGS], bool_count;
} CTUI_WM_OSD_ARGS;

void ctui_wm_osd_init(CTUI_WM_OSD *o);
/* drops the name/object/matches (if any), silently */
void ctui_wm_osd_free(CTUI_WM_OSD *o);

/* one osdService method (member = its name, e.g. "volumeChanged") ->
 * what the OSD shows. 0 if it showed/hid something, -1 for a method it
 * doesn't know. */
int ctui_wm_osd_call(CTUI_WM_OSD *o, const char *member,
                     const CTUI_WM_OSD_ARGS *args, long now_ms);
/* hides it once its time is up; returns 1 if that changed anything */
int ctui_wm_osd_tick(CTUI_WM_OSD *o, long now_ms);
/* ms until it hides, or -1 if it isn't showing */
long ctui_wm_osd_next_ms(const CTUI_WM_OSD *o, long now_ms);

/* {"osd":{"visible","icon","label","text","value","max","seq"}} */
void ctui_wm_osd_json(const CTUI_WM_OSD *o, CTUI_WM_BUF *out);

/* exports /org/kde/osdService and starts following plasmashell's unit to
 * know when to (un)claim org.kde.plasmashell. 0 on success. */
int ctui_wm_osd_bus(CTUI_WM_OSD *o, sd_bus *bus);

#endif
