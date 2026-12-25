#ifndef CTUI_WM_HIDPP_INTERNAL_H
#define CTUI_WM_HIDPP_INTERNAL_H

/* what hidpp.c (the store, the probe, the sensor settings), hidpp_cmd.c
 * (the state file, extras, commands), hidpp_light.c (the lights) and
 * hidpp_profile.c (the onboard memory) share */

#include "hidpp.h"

static inline int ctui_wm_hidpp_be16(const unsigned char *p) {
  return p[0] << 8 | p[1];
}

/* a request queued for `dev`: feature index, function, up to 16 params */
void ctui_wm_hidpp_push(CTUI_WM_HIDPP_DEV *dev, CTUI_WM_HIDPP_KIND kind,
                        unsigned char feature, int func,
                        const unsigned char *params, int len);
/* the root's GetFeature(code), its reply going to kind */
void ctui_wm_hidpp_push_feature(CTUI_WM_HIDPP_DEV *dev, CTUI_WM_HIDPP_KIND kind,
                                int code);
/* the head of the queue written, if it isn't yet */
void ctui_wm_hidpp_send_head(CTUI_WM_HIDPP_DEV *dev, long now_ms);

/* the wants applied to `dev`: host mode or our onboard profile, the sensor,
 * the lights (queued, sent) */
void ctui_wm_hidpp_apply(CTUI_WM_HIDPP_DEV *dev, const CTUI_WM_HIDPP_WANT *w,
                         long now_ms);
/* a report rate's bit (125 Hz = 0, ...), -1 if it isn't one */
int ctui_wm_hidpp_rate_bit(int hz);
/* the DPI / rate read again (queued) */
void ctui_wm_hidpp_push_dpi_get(CTUI_WM_HIDPP_DEV *dev);
void ctui_wm_hidpp_push_rate_get(CTUI_WM_HIDPP_DEV *dev);
/* the lowest / highest DPI the mouse offers */
int ctui_wm_hidpp_dpi_min(const CTUI_WM_HIDPP_DEV *dev);
int ctui_wm_hidpp_dpi_max(const CTUI_WM_HIDPP_DEV *dev);

/* --- hidpp_light.c --- */

/* the lights forgotten (a power cycle gave them back) and looked up again:
 * part of the probe */
void ctui_wm_hidpp_light_probe(CTUI_WM_HIDPP_DEV *dev);
/* a reply to one of the lights' requests: 1 if it was one */
int ctui_wm_hidpp_light_reply(CTUI_WM_HIDPP_DEV *dev,
                              const CTUI_WM_HIDPP_REQ *req,
                              const unsigned char *bytes);
/* whether w's lights aren't what `dev` shows (or should be ours and aren't) */
int ctui_wm_hidpp_light_differs(const CTUI_WM_HIDPP_DEV *dev,
                                const CTUI_WM_HIDPP_WANT *w);
/* the lights as wanted: taken and lit (or off), or given back; leds: one
 * per CTUI_WM_HIDPP_MAX_LEDS */
void ctui_wm_hidpp_light_set(CTUI_WM_HIDPP_DEV *dev, int light,
                             const int *leds);
/* the mouse's user-activity event: the lights off while it's idle */
void ctui_wm_hidpp_light_activity(CTUI_WM_HIDPP_DEV *dev, int active,
                                  long now_ms);
/* back to the profile's lights (going onboard) */
void ctui_wm_hidpp_light_give(CTUI_WM_HIDPP_DEV *dev);
/* whether any of the `count` LED wants sets the LED itself */
int ctui_wm_hidpp_leds_set(const int *leds, int count);
/* what's wanted lit again (after the mouse's DPI indicator took the LEDs),
 * if the lights are ours and lit */
void ctui_wm_hidpp_light_reshow(CTUI_WM_HIDPP_DEV *dev);

/* --- hidpp_profile.c --- */

/* the onboard memory forgotten and read again (after 0x8100 is found) */
void ctui_wm_hidpp_profile_probe(CTUI_WM_HIDPP_DEV *dev);
/* a reply to one of the profiles' requests: 1 if it was one */
int ctui_wm_hidpp_profile_reply(CTUI_WM_HIDPP_DEV *dev,
                                const CTUI_WM_HIDPP_REQ *req,
                                const unsigned char *bytes);
/* whether the memory was read (the ROM profile at least) */
int ctui_wm_hidpp_profile_ready(const CTUI_WM_HIDPP_DEV *dev);
/* whether w asks for a profile of ours (a button or a DPI level set) */
int ctui_wm_hidpp_profile_wanted(const CTUI_WM_HIDPP_DEV *dev,
                                 const CTUI_WM_HIDPP_WANT *w);
/* the ROM profile with w's changes and its CRC, dev->prof_size bytes */
void ctui_wm_hidpp_profile_build(const CTUI_WM_HIDPP_DEV *dev,
                                 const CTUI_WM_HIDPP_WANT *w,
                                 unsigned char *out);
/* w's profile: written into slot 1 if it isn't there, the mouse onboard
 * on it, w's level picked (only if it isn't); 0 if w wants none (or the
 * mouse can't), 2 if the mouse's DPI indicator will play (the lights to be
 * sent again after it), else 1 */
int ctui_wm_hidpp_profile_apply(CTUI_WM_HIDPP_DEV *dev,
                                const CTUI_WM_HIDPP_WANT *w);
/* whether the mouse runs on our profile now (onboard, slot 1) */
int ctui_wm_hidpp_profile_ours(const CTUI_WM_HIDPP_DEV *dev);
/* the level whose DPI is nearest dpi (-1: not read) */
int ctui_wm_hidpp_profile_level_of(const CTUI_WM_HIDPP_DEV *dev, int dpi);
/* ours given up: slot 1 unlisted (a directory write), the ROM profile
 * picked */
void ctui_wm_hidpp_profile_drop(CTUI_WM_HIDPP_DEV *dev);
/* the DPI level i picked (0x8100 fn 0xc, no flash write) */
void ctui_wm_hidpp_profile_level(CTUI_WM_HIDPP_DEV *dev, int level);
/* level's DPI in the profile in use (0: not read) */
int ctui_wm_hidpp_profile_level_dpi(const CTUI_WM_HIDPP_DEV *dev, int level);
/* the extras' ,"profile":{...} (nothing before the memory is read) */
void ctui_wm_hidpp_profile_extras(const CTUI_WM_HIDPP_DEV *dev,
                                  const CTUI_WM_HIDPP_WANT *w, CTUI_BUF *out);

#endif
