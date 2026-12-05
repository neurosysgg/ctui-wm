#ifndef CTUI_WM_HIDPP_INTERNAL_H
#define CTUI_WM_HIDPP_INTERNAL_H

/* what hidpp.c (the store, the probe, the sensor settings) and
 * hidpp_light.c (the lights) share */

#include "hidpp.h"

static inline int ctui_wm_hidpp_be16(const unsigned char *p) {
  return p[0] << 8 | p[1];
}

/* a request queued for d: feature index, function, up to 16 params */
void ctui_wm_hidpp_push(CTUI_WM_HIDPP_DEV *d, CTUI_WM_HIDPP_KIND kind,
                        unsigned char feature, int func,
                        const unsigned char *params, int n);
/* the root's GetFeature(code), its reply going to kind */
void ctui_wm_hidpp_push_feature(CTUI_WM_HIDPP_DEV *d, CTUI_WM_HIDPP_KIND kind,
                                int code);
/* the head of the queue written, if it isn't yet */
void ctui_wm_hidpp_send_head(CTUI_WM_HIDPP_DEV *d, long now_ms);

/* --- hidpp_light.c --- */

/* the lights forgotten (a power cycle gave them back) and looked up again:
 * part of the probe */
void ctui_wm_hidpp_light_probe(CTUI_WM_HIDPP_DEV *d);
/* a reply to one of the lights' requests: 1 if it was one */
int ctui_wm_hidpp_light_reply(CTUI_WM_HIDPP_DEV *d, const CTUI_WM_HIDPP_REQ *q,
                              const unsigned char *p);
/* whether w's lights aren't what d shows (or should be ours and aren't) */
int ctui_wm_hidpp_light_differs(const CTUI_WM_HIDPP_DEV *d,
                                const CTUI_WM_HIDPP_WANT *w);
/* the lights as wanted: taken and lit (or off), or given back; leds: one
 * per CTUI_WM_HIDPP_MAX_LEDS */
void ctui_wm_hidpp_light_set(CTUI_WM_HIDPP_DEV *d, int light, const int *leds);
/* the mouse's user-activity event: the lights off while it's idle */
void ctui_wm_hidpp_light_activity(CTUI_WM_HIDPP_DEV *d, int active,
                                  long now_ms);
/* back to the profile's lights (going onboard) */
void ctui_wm_hidpp_light_give(CTUI_WM_HIDPP_DEV *d);
/* whether any of the n LED wants sets the LED itself */
int ctui_wm_hidpp_leds_set(const int *leds, int n);

#endif
