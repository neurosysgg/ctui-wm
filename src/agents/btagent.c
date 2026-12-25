/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "agents/btagent.h"

#include "agents/prompt.h"

#include "ctui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define BZ_NAME "org.bluez"
#define BZ_AGENT_MANAGER_IFACE "org.bluez.AgentManager1"
#define BZ_DEVICE "org.bluez.Device1"
#define AGENT_IFACE "org.bluez.Agent1"
#define ERR_REJECTED "org.bluez.Error.Rejected"
#define ERR_CANCELED "org.bluez.Error.Canceled"

/* registration retries: after 1, 2, ... s, this many times */
#define REGISTER_RETRIES 5

/* --- what to ask --- */

/* 16-bit service UUIDs (0000XXXX-0000-1000-8000-00805f9b34fb) */
static const struct {
  const char *id, *words;
} SERVICES[] = {
    {"110a", "audio playback to this computer"},
    {"110b", "audio playback"},
    {"110c", "media controls"},
    {"110e", "media controls"},
    {"1108", "headset audio"},
    {"1112", "headset audio"},
    {"111e", "hands-free calls"},
    {"111f", "hands-free calls"},
    {"1124", "input (keyboard, mouse)"},
    {"1812", "input (keyboard, mouse)"},
    {"1105", "sending files"},
    {"1106", "file browsing"},
    {"1115", "network sharing"},
    {"1116", "network sharing"},
    {"112f", "the phone book"},
    {"1132", "messages"},
};

const char *ctui_wm_btagent_service(const char *uuid) {
  if (!uuid || strlen(uuid) != 36 ||
      strcasecmp(uuid + 8, "-0000-1000-8000-00805f9b34fb") != 0 ||
      strncmp(uuid, "0000", 4) != 0) {
    return NULL;
  }

  for (size_t i = 0; i < sizeof SERVICES / sizeof *SERVICES; i++) {
    if (strncasecmp(uuid + 4, SERVICES[i].id, 4) == 0) {
      return SERVICES[i].words;
    }
  }

  return NULL;
}

void ctui_wm_btagent_plan(CTUI_WM_BT_KIND kind, const char *name,
                          const char *code, uint32_t passkey, int entered,
                          const char *uuid, CTUI_WM_BTAGENT_ASK *out) {
  *out = (CTUI_WM_BTAGENT_ASK){0};
  /* the name is the remote device's choice (up to 248 bytes, any bytes):
   * one line, short, and after the facts it could otherwise hide */
  char safe_name[64];
  char safe_code[24];

  name = ctui_wm_prompt_untrusted(name, 40, safe_name, sizeof safe_name);
  code = ctui_wm_prompt_untrusted(code, 16, safe_code, sizeof safe_code);
  snprintf(out->title, sizeof out->title, "Bluetooth pairing");
  snprintf(out->accept, sizeof out->accept, "Pair");

  switch (kind) {
  case CTUI_WM_BT_PIN:
    out->label = "PIN";
    snprintf(out->text, sizeof out->text,
             "\"%s\" asks for a PIN code. Enter the one it shows, or pick "
             "one and enter it on the device too.",
             name);
    break;
  case CTUI_WM_BT_PASSKEY:
    out->label = "Passkey";
    snprintf(out->text, sizeof out->text,
             "\"%s\" asks for a passkey: enter the number it shows.", name);
    break;
  case CTUI_WM_BT_CONFIRM:
    snprintf(out->text, sizeof out->text,
             "Does it show %06u? Pair with \"%s\" only if it does.",
             (unsigned)passkey, name);
    break;
  case CTUI_WM_BT_AUTHORIZE:
    snprintf(out->text, sizeof out->text, "\"%s\" wants to pair.", name);
    break;
  case CTUI_WM_BT_SERVICE: {
    const char *words = ctui_wm_btagent_service(uuid);
    snprintf(out->title, sizeof out->title, "Bluetooth");
    snprintf(out->accept, sizeof out->accept, "Allow");

    if (words) {
      snprintf(out->text, sizeof out->text, "Use of %s, asked by \"%s\".",
               words, name);
    }

    else {
      char safe_uuid[48];
      snprintf(out->text, sizeof out->text,
               "Use of a service (%s), asked by \"%s\".",
               ctui_wm_prompt_untrusted(uuid ? uuid : "?", 36, safe_uuid,
                                        sizeof safe_uuid),
               name);
    }

    break;
  }

  case CTUI_WM_BT_DISPLAY_PIN:
    snprintf(out->accept, sizeof out->accept, "OK");
    snprintf(out->text, sizeof out->text,
             "Type the PIN %s on \"%s\", then press its Enter key.", code,
             name);
    break;
  case CTUI_WM_BT_DISPLAY_PASSKEY:
    snprintf(out->accept, sizeof out->accept, "OK");
    snprintf(out->text, sizeof out->text,
             "Type %06u on \"%s\", then press its Enter key.",
             (unsigned)passkey, name);

    if (entered > 0) {
      size_t len = strlen(out->text);
      snprintf(out->text + len, sizeof out->text - len, " (%d of 6 typed)",
               entered);
    }

    break;
  }
}

const char *ctui_wm_btagent_check(CTUI_WM_BT_KIND kind, const char *value) {
  size_t len = strlen(value);
  if (kind == CTUI_WM_BT_PIN) {
    return len >= 1 && len <= 16 ? NULL : "A PIN has 1 to 16 characters.";
  }

  if (kind == CTUI_WM_BT_PASSKEY) {
    for (size_t i = 0; i < len; i++) {
      if (!isdigit((unsigned char)value[i])) {
        return "A passkey is a number.";
      }
    }

    return len >= 1 && len <= 6 ? NULL : "A passkey has up to 6 digits.";
  }

  return NULL;
}

/* --- the bus side --- */

struct CTUI_WM_BTAGENT_REQ {
  CTUI_WM_BTAGENT *a;
  sd_bus_message *call; /* to answer; NULL for a Display* (answered) */
  CTUI_WM_BT_KIND kind;
  char *device; /* its path */
  char *code, *uuid;
  char *alias; /* the device's name, once looked up */
  uint32_t passkey;
  int entered;
  unsigned prompt;   /* 0 while its name is being looked up */
  sd_bus_slot *name; /* that lookup */
};

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

static int from_bluez(const CTUI_WM_BTAGENT *agent, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return agent->owner && sender && strcmp(sender, agent->owner) == 0;
}

static CTUI_WM_BTAGENT_REQ *req_of_prompt(CTUI_WM_BTAGENT *agent, unsigned id) {
  for (int i = 0; i < agent->req_count; i++) {
    if (agent->reqs[i]->prompt == id) {
      return agent->reqs[i];
    }
  }

  return NULL;
}

/* drops a request and its prompt; error: the answer it gets first (NULL:
 * none, it was answered or bluez gave up on it) */
static void req_drop(CTUI_WM_BTAGENT_REQ *req, const char *error,
                     const char *why) {
  CTUI_WM_BTAGENT *agent = req->a;
  if (req->call && error) {
    sd_bus_reply_method_errorf(req->call, error, "%s", why);
  }

  for (int i = 0; i < agent->req_count; i++) {
    if (agent->reqs[i] == req) {
      memmove(&agent->reqs[i], &agent->reqs[i + 1],
              sizeof *agent->reqs * (size_t)(agent->req_count - i - 1));
      agent->req_count--;
      break;
    }
  }

  if (req->prompt) {
    ctui_wm_prompts_remove(agent->prompts, req->prompt);
  }

  sd_bus_slot_unref(req->name);
  sd_bus_message_unref(req->call);
  free(req->device);
  free(req->code);
  free(req->uuid);
  free(req->alias);
  free(req);
}

static void drop_all(CTUI_WM_BTAGENT *agent, const char *error,
                     const char *why) {
  while (agent->req_count) {
    req_drop(agent->reqs[0], error, why);
  }
}

static void on_answer(CTUI_WM_PROMPTS *prompts, unsigned id,
                      const char *const *values, void *userdata) {
  CTUI_WM_BTAGENT *agent = userdata;
  CTUI_WM_BTAGENT_REQ *req = req_of_prompt(agent, id);

  if (!req) {
    ctui_wm_prompts_remove(prompts, id);
    return;
  }

  if (!req->call) {
    /* a Display*: OK or Esc just closes it */
    req_drop(req, NULL, NULL);
    return;
  }

  if (!values) {
    ctui_logf(E_INF, "[CTUI_WM:BTAGENT] - %s: rejected @ tick %d\n",
              req->device, ctui_tick_advance());
    req_drop(req, ERR_REJECTED, "rejected by the user");
    return;
  }

  const char *error =
      req->kind == CTUI_WM_BT_PIN || req->kind == CTUI_WM_BT_PASSKEY
          ? ctui_wm_btagent_check(req->kind, values[0])
          : NULL;
  if (error) {
    ctui_wm_prompts_set_error(prompts, id, error);
    ctui_wm_prompts_new_round(prompts, id);
    return;
  }

  int rc = req->kind == CTUI_WM_BT_PIN
               ? sd_bus_reply_method_return(req->call, "s", values[0])
           : req->kind == CTUI_WM_BT_PASSKEY
               ? sd_bus_reply_method_return(
                     req->call, "u", (uint32_t)strtoul(values[0], NULL, 10))
               : sd_bus_reply_method_return(req->call, "");
  ctui_logf(rc >= 0 ? E_INF : E_WRN,
            "[CTUI_WM:BTAGENT] - %s: accepted (%s) @ tick %d\n", req->device,
            rc >= 0 ? "ok" : strerror(-rc), ctui_tick_advance());
  req_drop(req, NULL, NULL);
}

/* shows (or, a DisplayPasskey update, refreshes) `req`'s prompt, once its
 * alias is known */
static void req_show(CTUI_WM_BTAGENT_REQ *req) {
  CTUI_WM_BTAGENT_ASK ask;
  ctui_wm_btagent_plan(req->kind, req->alias, req->code, req->passkey,
                       req->entered, req->uuid, &ask);

  if (req->prompt) {
    /* only a DisplayPasskey's text changes */
    ctui_wm_prompts_set_text(req->a->prompts, req->prompt, ask.text);
    return;
  }

  req->prompt = ctui_wm_prompts_add(req->a->prompts, ask.title, ask.text,
                                    ask.accept, on_answer, req->a);
  if (ask.label) {
    ctui_wm_prompts_field(req->a->prompts, req->prompt, ask.label, NULL, 0);
  }
}

/* the device's Alias came (or didn't: its address from the path) */
static int name_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BTAGENT_REQ *req = userdata;
  req->name = sd_bus_slot_unref(req->name);
  const char *alias = NULL;

  if (!sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_read(msg, "v", "s", &alias) < 0) {
    alias = NULL;
  }

  char fallback[64];
  if (!alias) {
    const char *dev = strstr(req->device, "/dev_");
    snprintf(fallback, sizeof fallback, "%s", dev ? dev + 5 : req->device);

    for (char *c = fallback; *c; c++) {
      *c = *c == '_' ? ':' : *c;
    }

    alias = fallback;
  }

  req->alias = strdup(alias);
  req_show(req);
  return 0;
}

static CTUI_WM_BTAGENT_REQ *req_new(CTUI_WM_BTAGENT *agent, sd_bus_message *msg,
                                    CTUI_WM_BT_KIND kind, const char *device,
                                    int reply_later) {
  CTUI_WM_BTAGENT_REQ *req = calloc(1, sizeof *req);
  *req = (CTUI_WM_BTAGENT_REQ){.a = agent,
                               .call =
                                   reply_later ? sd_bus_message_ref(msg) : NULL,
                               .kind = kind,
                               .device = strdup(device)};
  agent->reqs = realloc(agent->reqs,
                        sizeof *agent->reqs * (size_t)(agent->req_count + 1));
  agent->reqs[agent->req_count++] = req;

  return req;
}

/* looks the device's name up, then shows the prompt */
static void req_ask(CTUI_WM_BTAGENT_REQ *req) {
  CTUI_WM_BTAGENT *agent = req->a;
  ctui_logf(E_INF, "[CTUI_WM:BTAGENT] - request %d for %s @ tick %d\n",
            (int)req->kind, req->device, ctui_tick_advance());

  if (sd_bus_call_method_async(agent->bus, &req->name, agent->owner,
                               req->device, "org.freedesktop.DBus.Properties",
                               "Get", name_reply, req, "ss", BZ_DEVICE,
                               "Alias") < 0) {
    req->alias = strdup(req->device);
    req_show(req);
  }
}

/* a new request for a device replaces what's shown for it (bluez asks one
 * thing per device at a time; a Display* prompt of a finished step stays
 * otherwise) */
static void drop_device(CTUI_WM_BTAGENT *agent, const char *device) {
  for (int i = agent->req_count - 1; i >= 0; i--) {
    if (strcmp(agent->reqs[i]->device, device) == 0) {
      req_drop(agent->reqs[i], ERR_CANCELED, "superseded");
    }
  }
}

static int method_request(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_BTAGENT *agent = userdata;

  if (!from_bluez(agent, msg)) {
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only bluez asks");
  }

  const char *member = sd_bus_message_get_member(msg);
  const char *device;
  int rc = sd_bus_message_read(msg, "o", &device);

  if (rc < 0) {
    return rc;
  }

  static const struct {
    const char *member;
    CTUI_WM_BT_KIND kind;
  } KINDS[] = {{"RequestPinCode", CTUI_WM_BT_PIN},
               {"RequestPasskey", CTUI_WM_BT_PASSKEY},
               {"RequestConfirmation", CTUI_WM_BT_CONFIRM},
               {"RequestAuthorization", CTUI_WM_BT_AUTHORIZE},
               {"AuthorizeService", CTUI_WM_BT_SERVICE},
               {"DisplayPinCode", CTUI_WM_BT_DISPLAY_PIN},
               {"DisplayPasskey", CTUI_WM_BT_DISPLAY_PASSKEY}};
  CTUI_WM_BT_KIND kind = CTUI_WM_BT_PIN;

  for (size_t i = 0; i < sizeof KINDS / sizeof *KINDS; i++) {
    if (strcmp(member, KINDS[i].member) == 0) {
      kind = KINDS[i].kind;
    }
  }

  uint32_t passkey = 0;
  uint16_t entered = 0;
  const char *str = NULL;

  if (kind == CTUI_WM_BT_CONFIRM) {
    rc = sd_bus_message_read(msg, "u", &passkey);
  }

  else if (kind == CTUI_WM_BT_DISPLAY_PASSKEY) {
    rc = sd_bus_message_read(msg, "uq", &passkey, &entered);
  }

  else if (kind == CTUI_WM_BT_SERVICE || kind == CTUI_WM_BT_DISPLAY_PIN) {
    rc = sd_bus_message_read(msg, "s", &str);
  }

  if (rc < 0) {
    return rc;
  }

  if (kind == CTUI_WM_BT_DISPLAY_PASSKEY) {
    /* called again as digits get typed: update the prompt shown */
    for (int i = 0; i < agent->req_count; i++) {
      CTUI_WM_BTAGENT_REQ *req = agent->reqs[i];
      if (req->kind == kind && strcmp(req->device, device) == 0 &&
          req->passkey == passkey) {
        req->entered = entered;
        if (req->alias) {
          /* else the lookup's reply shows the new count */
          req_show(req);
        }

        return sd_bus_reply_method_return(msg, "");
      }
    }
  }

  drop_device(agent, device);
  int display =
      kind == CTUI_WM_BT_DISPLAY_PIN || kind == CTUI_WM_BT_DISPLAY_PASSKEY;
  CTUI_WM_BTAGENT_REQ *btagent_req =
      req_new(agent, msg, kind, device, !display);

  btagent_req->passkey = passkey;
  btagent_req->entered = entered;

  if (kind == CTUI_WM_BT_SERVICE) {
    btagent_req->uuid = strdup(str);
  }

  else if (kind == CTUI_WM_BT_DISPLAY_PIN) {
    btagent_req->code = strdup(str);
  }

  req_ask(btagent_req);
  return display ? sd_bus_reply_method_return(msg, "") : 1;
}

/* Cancel: bluez gave up on the request in flight (a timeout, the device
 * went away); it wants no answer to it */
static int method_cancel(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CTUI_WM_BTAGENT *agent = userdata;

  if (!from_bluez(agent, msg)) {
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only bluez asks");
  }

  ctui_logf(E_INF, "[CTUI_WM:BTAGENT] - bluez cancelled @ tick %d\n",
            ctui_tick_advance());
  drop_all(agent, NULL, NULL);
  return sd_bus_reply_method_return(msg, "");
}

/* Release: bluez dropped the agent (unregistered, or it's going) */
static int method_release(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_BTAGENT *agent = userdata;

  if (!from_bluez(agent, msg)) {
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only bluez asks");
  }

  ctui_logf(E_INF, "[CTUI_WM:BTAGENT] - released by bluez @ tick %d\n",
            ctui_tick_advance());
  drop_all(agent, NULL, NULL);
  agent->registered = 0;

  return sd_bus_reply_method_return(msg, "");
}

static const sd_bus_vtable AGENT_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Release", "", "", method_release,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestPinCode", "o", "s", method_request,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DisplayPinCode", "os", "", method_request,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestPasskey", "o", "u", method_request,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DisplayPasskey", "ouq", "", method_request,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestConfirmation", "ou", "", method_request,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestAuthorization", "o", "", method_request,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("AuthorizeService", "os", "", method_request,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Cancel", "", "", method_cancel, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};

/* a device turned up paired or connected: its Display* prompts are done */
static int on_props(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BTAGENT *agent = userdata;
  const char *iface;
  const char *path = sd_bus_message_get_path(msg);

  if (!from_bluez(agent, msg) || !path ||
      sd_bus_message_read(msg, "s", &iface) < 0 ||
      strcmp(iface, BZ_DEVICE) != 0 ||
      sd_bus_message_enter_container(msg, 'a', "{sv}") < 0) {
    return 0;
  }

  int done = 0;
  while (sd_bus_message_enter_container(msg, 'e', "sv") > 0) {
    const char *key;
    int value = 0;

    if (sd_bus_message_read(msg, "s", &key) < 0) {
      break;
    }

    if ((strcmp(key, "Paired") == 0 || strcmp(key, "Connected") == 0) &&
        sd_bus_message_read(msg, "v", "b", &value) >= 0) {
      done |= value;
    }

    else if (sd_bus_message_skip(msg, "v") < 0) {
      break;
    }

    sd_bus_message_exit_container(msg);
  }

  for (int i = agent->req_count - 1; done && i >= 0; i--) {
    CTUI_WM_BTAGENT_REQ *req = agent->reqs[i];
    if (!req->call && strcmp(req->device, path) == 0) {
      req_drop(req, NULL, NULL);
    }
  }

  return 0;
}

static int default_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CTUI_WM_BTAGENT *agent = userdata;
  agent->call = sd_bus_slot_unref(agent->call);
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BTAGENT] - not the default agent: %s\n",
              bus_err->message);
  }

  else {
    ctui_logf(E_INF, "[CTUI_WM:BTAGENT] - the default agent @ tick %d\n",
              ctui_tick_advance());
  }

  return 0;
}

static int register_reply(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_BTAGENT *agent = userdata;
  agent->call = sd_bus_slot_unref(agent->call);
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BTAGENT] - bluez refused the agent: %s\n",
              bus_err->message);
    if (agent->retries < REGISTER_RETRIES) {
      agent->retries++;
      agent->retry_at = now_ms() + 1000L * agent->retries;
    }

    return 0;
  }

  ctui_logf(E_INF, "[CTUI_WM:BTAGENT] - registered with bluez @ tick %d\n",
            ctui_tick_advance());
  agent->registered = 1;
  agent->retries = 0;
  sd_bus_call_method_async(agent->bus, &agent->call, agent->owner, "/org/bluez",
                           BZ_AGENT_MANAGER_IFACE, "RequestDefaultAgent",
                           default_reply, agent, "o", CTUI_WM_BTAGENT_PATH);

  return 0;
}

static void register_now(CTUI_WM_BTAGENT *agent) {
  agent->retry_at = 0;
  if (!agent->owner) {
    return;
  }

  agent->call = sd_bus_slot_unref(agent->call);
  if (sd_bus_call_method_async(agent->bus, &agent->call, agent->owner,
                               "/org/bluez", BZ_AGENT_MANAGER_IFACE,
                               "RegisterAgent", register_reply, agent, "os",
                               CTUI_WM_BTAGENT_PATH, "KeyboardDisplay") < 0) {
    ctui_log(E_WRN, "[CTUI_WM:BTAGENT] - can't call bluez's AgentManager\n");
  }
}

static void bluez_owner(CTUI_WM_BTAGENT *agent, const char *owner) {
  free(agent->owner);
  agent->owner = owner && owner[0] ? strdup(owner) : NULL;
  agent->registered = 0;
  agent->retries = 0;
  drop_all(agent, NULL, NULL); /* the old bluez's requests die with it */
  register_now(agent);
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BTAGENT *agent = userdata;
  agent->call = sd_bus_slot_unref(agent->call);
  const char *owner;

  if (!sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_read(msg, "s", &owner) >= 0) {
    bluez_owner(agent, owner);
  }

  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  const char *name;
  const char *old;
  const char *owner;

  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) >= 0 &&
      strcmp(name, BZ_NAME) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:BTAGENT] - bluez %s @ tick %d\n",
              owner[0] ? "appeared" : "gone", ctui_tick_advance());
    bluez_owner(userdata, owner);
  }

  return 0;
}

int ctui_wm_btagent_start(CTUI_WM_BTAGENT *agent, sd_bus *bus,
                          CTUI_WM_PROMPTS *prompts) {
  *agent = (CTUI_WM_BTAGENT){.bus = bus, .prompts = prompts};
  int rc = sd_bus_add_object_vtable(bus, &agent->object, CTUI_WM_BTAGENT_PATH,
                                    AGENT_IFACE, AGENT_VTABLE, agent);

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &agent->owner_match,
                          "type='signal',sender='org.freedesktop.DBus',"
                          "interface='org.freedesktop.DBus',"
                          "member='NameOwnerChanged',arg0='" BZ_NAME "'",
                          on_owner_changed, agent);
  }

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &agent->props_match,
                          "type='signal',"
                          "interface='org.freedesktop.DBus.Properties',"
                          "member='PropertiesChanged',"
                          "arg0='" BZ_DEVICE "'",
                          on_props, agent);
  }

  if (rc >= 0) {
    rc = sd_bus_call_method_async(bus, &agent->call, "org.freedesktop.DBus",
                                  "/org/freedesktop/DBus",
                                  "org.freedesktop.DBus", "GetNameOwner",
                                  owner_reply, agent, "s", BZ_NAME);
  }

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:BTAGENT] - can't start: %s\n", strerror(-rc));
    ctui_wm_btagent_stop(agent);
    return -1;
  }

  return 0;
}

void ctui_wm_btagent_stop(CTUI_WM_BTAGENT *agent) {
  drop_all(agent, ERR_REJECTED, "the agent is going");
  if (agent->registered && agent->owner) {
    sd_bus_call_method_async(agent->bus, NULL, agent->owner, "/org/bluez",
                             BZ_AGENT_MANAGER_IFACE, "UnregisterAgent", NULL,
                             NULL, "o", CTUI_WM_BTAGENT_PATH);
  }

  agent->object = sd_bus_slot_unref(agent->object);
  agent->owner_match = sd_bus_slot_unref(agent->owner_match);
  agent->props_match = sd_bus_slot_unref(agent->props_match);
  agent->call = sd_bus_slot_unref(agent->call);
  free(agent->reqs);
  free(agent->owner);
  *agent = (CTUI_WM_BTAGENT){0};
}

long ctui_wm_btagent_next_ms(const CTUI_WM_BTAGENT *agent, long now) {
  if (!agent->retry_at) {
    return -1;
  }

  return agent->retry_at > now ? agent->retry_at - now : 0;
}

void ctui_wm_btagent_tick(CTUI_WM_BTAGENT *agent, long now) {
  if (agent->retry_at && now >= agent->retry_at) {
    register_now(agent);
  }
}
