#ifndef CTUI_WM_BTAGENT_H
#define CTUI_WM_BTAGENT_H

#include "agents/prompt.h"
#include "base/bus.h"

#include <stdint.h>

/* bluez's pairing agent (bluedevil's job under KDE): bluetoothd calls the
 * default agent when pairing needs the user -- a PIN or passkey to enter,
 * a passkey to compare, an incoming pairing or service to allow, a code to
 * type on the device -- and this one asks through the prompt popup
 * (prompt.h).
 *
 * Capability "KeyboardDisplay" (it can show and take codes).
 * RegisterAgent + RequestDefaultAgent whenever bluez (re)appears, with the
 * NM agent's retries (nmagent.h). Only bluez's calls count. The Display*
 * requests are answered at once; their prompt (text, OK) goes when the
 * user closes it, bluez cancels, or the device turns up paired or
 * connected. */

#define CTUI_WM_BTAGENT_PATH "/org/ctui_wm/BluezAgent"

/* what bluez asks */
typedef enum {
  CTUI_WM_BT_PIN,             /* RequestPinCode: a PIN to enter */
  CTUI_WM_BT_PASSKEY,         /* RequestPasskey: a 6-digit passkey */
  CTUI_WM_BT_CONFIRM,         /* RequestConfirmation: does it show this? */
  CTUI_WM_BT_AUTHORIZE,       /* RequestAuthorization: allow pairing */
  CTUI_WM_BT_SERVICE,         /* AuthorizeService: allow a service */
  CTUI_WM_BT_DISPLAY_PIN,     /* DisplayPinCode: type this on the device */
  CTUI_WM_BT_DISPLAY_PASSKEY, /* DisplayPasskey: ditto, with progress */
} CTUI_WM_BT_KIND;

typedef struct {
  char title[128], text[512], accept[32];
  const char *label; /* the one field's label, NULL = none */
} CTUI_WM_BTAGENT_ASK;

/* the prompt for kind, about the device called name: code is the PIN
 * (DISPLAY_PIN), passkey the passkey (CONFIRM, DISPLAY_PASSKEY) and
 * entered the digits typed so far (DISPLAY_PASSKEY), uuid the service
 * (SERVICE) */
void ctui_wm_btagent_plan(CTUI_WM_BT_KIND kind, const char *name,
                          const char *code, uint32_t passkey, int entered,
                          const char *uuid, CTUI_WM_BTAGENT_ASK *out);

/* an answer bluez would refuse: the error to show, NULL if value will do
 * (a PIN: 1-16 characters; a passkey: a number up to 999999) */
const char *ctui_wm_btagent_check(CTUI_WM_BT_KIND kind, const char *value);

/* a service UUID as words ("audio playback"), NULL if it isn't known */
const char *ctui_wm_btagent_service(const char *uuid);

typedef struct CTUI_WM_BTAGENT_REQ CTUI_WM_BTAGENT_REQ;

typedef struct {
  sd_bus *bus;
  CTUI_WM_PROMPTS *prompts;
  char *owner; /* bluez's unique name, NULL while it's not running */
  int registered;
  long retry_at; /* when to register again (monotonic ms), 0 = no retry */
  int retries;
  CTUI_WM_BTAGENT_REQ **reqs;
  int req_count;
  /* the object, the NameOwnerChanged and device PropertiesChanged
   * matches, the register call in flight */
  sd_bus_slot *object, *owner_match, *props_match, *call;
} CTUI_WM_BTAGENT;

/* exports the agent on bus (the system bus) and registers it with bluez
 * once bluez is there; its questions go to prompts. 0 on success. */
int ctui_wm_btagent_start(CTUI_WM_BTAGENT *agent, sd_bus *bus,
                          CTUI_WM_PROMPTS *prompts);
/* unregisters, rejects pending requests and drops their prompts */
void ctui_wm_btagent_stop(CTUI_WM_BTAGENT *agent);

/* the ms until a registration retry is due (-1: none), and doing it */
long ctui_wm_btagent_next_ms(const CTUI_WM_BTAGENT *agent, long now);
void ctui_wm_btagent_tick(CTUI_WM_BTAGENT *agent, long now);

#endif
