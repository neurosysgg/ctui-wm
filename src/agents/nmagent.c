/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "agents/nmagent.h"

#include "agents/prompt.h"

#include "services/network.h"

#include "ctui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NM_NAME "org.freedesktop.NetworkManager"
#define NM_AGENT_MANAGER "/org/freedesktop/NetworkManager/AgentManager"
#define NM_AGENT_MANAGER_IFACE "org.freedesktop.NetworkManager.AgentManager"
#define AGENT_IFACE "org.freedesktop.NetworkManager.SecretAgent"
#define ERR_NO_SECRETS AGENT_IFACE ".NoSecrets"
#define ERR_USER_CANCELED AGENT_IFACE ".UserCanceled"
#define ERR_AGENT_CANCELED AGENT_IFACE ".AgentCanceled"

/* registration retries: after 1, 2, ... s, this many times */
#define REGISTER_RETRIES 5

/* --- what to ask --- */

static int eq(const char *a, const char *b) { return a && strcmp(a, b) == 0; }

static void add(CTUI_WM_NMAGENT_ASK *out, const char *key, const char *label) {
  out->keys[out->count] = key;
  out->labels[out->count] = label;
  out->count++;
}

int ctui_wm_nmagent_plan(const CTUI_WM_NMAGENT_CONN *conn, const char *setting,
                         unsigned flags, CTUI_WM_NMAGENT_ASK *out) {
  *out = (CTUI_WM_NMAGENT_ASK){0};
  snprintf(out->accept, sizeof out->accept, "Connect");

  if (!(flags & CTUI_WM_NMAGENT_ALLOW_INTERACTION) || !setting) {
    return 0;
  }

  int wifi = eq(conn->type, "802-11-wireless");
  /* an SSID is whatever the access point broadcasts */
  char name[64];
  ctui_wm_prompt_untrusted(conn->ssid && conn->ssid[0] ? conn->ssid
                           : conn->id                  ? conn->id
                                                       : "",
                           40, name, sizeof name);
  const char *keymap_text = conn->key_mgmt ? conn->key_mgmt : "wpa-psk";

  if (strcmp(setting, "802-11-wireless-security") == 0) {
    if (eq(keymap_text, "wpa-psk") || eq(keymap_text, "sae")) {
      add(out, "psk", "Password");
    }

    else if (eq(keymap_text, "none")) {
      add(out, "wep-key0", "WEP key");
    }

    else if (eq(keymap_text, "ieee8021x") && eq(conn->auth_alg, "leap")) {
      add(out, "leap-password", "Password");
    }

    else {
      return 0; /* wpa-eap asks for "802-1x"; owe has no secret */
    }

    snprintf(out->title, sizeof out->title, "Wi-Fi password");
    snprintf(out->text, sizeof out->text,
             "The Wi-Fi network \"%s\" needs a password.", name);
  }

  else if (strcmp(setting, "802-1x") == 0) {
    if (eq(conn->eap, "tls")) {
      add(out, "private-key-password", "Key password");
      snprintf(out->text, sizeof out->text,
               "The %snetwork \"%s\" needs the password of your private key.",
               wifi ? "Wi-Fi " : "", name);
    }

    else {
      add(out, "password", "Password");
      snprintf(out->text, sizeof out->text,
               "The %snetwork \"%s\" needs your password.",
               wifi ? "Wi-Fi " : "", name);
    }

    snprintf(out->title, sizeof out->title, "%s login",
             wifi ? "Wi-Fi" : "Network");
  }

  else if (strcmp(setting, "gsm") == 0 || strcmp(setting, "cdma") == 0 ||
           strcmp(setting, "pppoe") == 0 || strcmp(setting, "adsl") == 0) {
    add(out, "password", "Password");
    snprintf(out->title, sizeof out->title, "%s password",
             setting[0] == 'g' || setting[0] == 'c' ? "Mobile broadband"
                                                    : "DSL");
    snprintf(out->text, sizeof out->text,
             "The connection \"%s\" needs a password.", name);
  }

  else {
    return 0; /* "vpn" (the plugin's own dialog), "wireguard", ... */
  }

  if (flags & CTUI_WM_NMAGENT_REQUEST_NEW) {
    snprintf(out->error, sizeof out->error, "The saved password didn't work.");
  }

  return out->count;
}

static int all_hex(const char *text) {
  for (; *text; text++) {
    if (!isxdigit((unsigned char)*text)) {
      return 0;
    }
  }

  return 1;
}

const char *ctui_wm_nmagent_check(const CTUI_WM_NMAGENT_CONN *conn,
                                  const char *key, const char *value) {
  size_t len = strlen(value);
  if (!len) {
    return "Nothing entered.";
  }

  if (strcmp(key, "psk") == 0 && !eq(conn->key_mgmt, "sae") &&
      (len < 8 || len > 64 || (len == 64 && !all_hex(value)))) {
    return "A WPA password has 8 to 63 characters.";
  }

  return NULL;
}

/* --- the bus side --- */

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

static int from_nm(const CTUI_WM_NMAGENT *agent, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return agent->owner && sender && strcmp(sender, agent->owner) == 0;
}

static CTUI_WM_NMAGENT_REQ *req_of_prompt(CTUI_WM_NMAGENT *agent, unsigned id) {
  for (int i = 0; i < agent->req_count; i++) {
    if (agent->reqs[i].prompt == id) {
      return &agent->reqs[i];
    }
  }

  return NULL;
}

/* drops a request (answered already, or never to be) and its prompt */
static void req_drop(CTUI_WM_NMAGENT *agent, CTUI_WM_NMAGENT_REQ *req) {
  unsigned prompt = req->prompt;
  sd_bus_message_unref(req->call);
  free(req->conn_path);
  free(req->setting);
  free(req->key_mgmt);
  int i = (int)(req - agent->reqs);

  memmove(req, req + 1, sizeof *req * (size_t)(agent->req_count - i - 1));
  agent->req_count--;
  ctui_wm_prompts_remove(agent->prompts, prompt);
}

static void req_fail(CTUI_WM_NMAGENT *agent, CTUI_WM_NMAGENT_REQ *req,
                     const char *error, const char *why) {
  sd_bus_reply_method_errorf(req->call, error, "%s", why);
  req_drop(agent, req);
}

/* {setting: {key: value, ...}} back to NM. The message is marked
 * sensitive: sd-bus wipes it when it's freed. */
static int reply_secrets(CTUI_WM_NMAGENT_REQ *req, const char *const *values) {
  sd_bus_message *msg = NULL;
  int rc = sd_bus_message_new_method_return(req->call, &msg);

  if (rc >= 0) {
    rc = sd_bus_message_sensitive(msg);
  }

  if (rc >= 0) {
    rc = sd_bus_message_open_container(msg, 'a', "{sa{sv}}");
  }

  if (rc >= 0) {
    rc = sd_bus_message_open_container(msg, 'e', "sa{sv}");
  }

  if (rc >= 0) {
    rc = sd_bus_message_append(msg, "s", req->setting);
  }

  if (rc >= 0) {
    rc = sd_bus_message_open_container(msg, 'a', "{sv}");
  }

  for (int i = 0; rc >= 0 && i < req->ask.count; i++) {
    rc = sd_bus_message_append(msg, "{sv}", req->ask.keys[i], "s", values[i]);
  }

  for (int i = 0; rc >= 0 && i < 3; i++) {
    rc = sd_bus_message_close_container(msg);
  }

  if (rc >= 0) {
    rc = sd_bus_send(NULL, msg, NULL);
  }

  sd_bus_message_unref(msg);
  return rc;
}

/* the prompt's answer (or cancel) */
static void on_answer(CTUI_WM_PROMPTS *prompts, unsigned id,
                      const char *const *values, void *userdata) {
  CTUI_WM_NMAGENT *agent = userdata;
  CTUI_WM_NMAGENT_REQ *req = req_of_prompt(agent, id);

  if (!req) {
    ctui_wm_prompts_remove(prompts, id);
    return;
  }

  if (!values) {
    ctui_logf(E_INF, "[CTUI_WM:NMAGENT] - %s: cancelled @ tick %d\n",
              req->setting, ctui_tick_advance());
    req_fail(agent, req, ERR_USER_CANCELED, "cancelled by the user");
    return;
  }

  CTUI_WM_NMAGENT_CONN conn = {.key_mgmt = req->key_mgmt};
  for (int i = 0; i < req->ask.count; i++) {
    const char *error =
        ctui_wm_nmagent_check(&conn, req->ask.keys[i], values[i]);
    if (error) {
      ctui_wm_prompts_set_error(prompts, id, error);
      ctui_wm_prompts_new_round(prompts, id);
      return;
    }
  }

  int rc = reply_secrets(req, values);
  ctui_logf(rc >= 0 ? E_INF : E_WRN,
            "[CTUI_WM:NMAGENT] - %s: secrets sent (%s) @ tick %d\n",
            req->setting, rc >= 0 ? "ok" : strerror(-rc), ctui_tick_advance());
  req_drop(agent, req);
}

/* a GetSecrets connection dict's fields that matter, read into c (the
 * strings owned by store[]) */
enum { F_ID, F_TYPE, F_SSID, F_KEY_MGMT, F_AUTH_ALG, F_EAP, F_COUNT };
static const struct {
  const char *group, *key;
} FIELDS[F_COUNT] = {
    [F_ID] = {"connection", "id"},
    [F_TYPE] = {"connection", "type"},
    [F_SSID] = {"802-11-wireless", "ssid"},
    [F_KEY_MGMT] = {"802-11-wireless-security", "key-mgmt"},
    [F_AUTH_ALG] = {"802-11-wireless-security", "auth-alg"},
    [F_EAP] = {"802-1x", "eap"},
};

/* a variant holding `text`, ay (an SSID) or as (its first string) */
static int read_value(sd_bus_message *msg, char **out) {
  char type;
  const char *contents;
  int rc = sd_bus_message_peek_type(msg, &type, &contents);

  if (rc < 0 || (rc = sd_bus_message_enter_container(msg, 'v', contents)) < 0) {
    return rc;
  }

  if (strcmp(contents, "s") == 0) {
    const char *text;
    if ((rc = sd_bus_message_read(msg, "s", &text)) >= 0) {
      *out = strdup(text);
    }
  }

  else if (strcmp(contents, "ay") == 0) {
    const void *bytes;
    size_t len;

    if ((rc = sd_bus_message_read_array(msg, 'y', &bytes, &len)) >= 0) {
      *out = ctui_wm_network_ssid(bytes, len);
    }
  }

  else if (strcmp(contents, "as") == 0) {
    char **list = NULL;
    if ((rc = sd_bus_message_read_strv(msg, &list)) >= 0 && list && list[0]) {
      *out = strdup(list[0]);
    }

    for (int i = 0; list && list[i]; i++) {
      free(list[i]);
    }

    free(list);
  }

  else {
    rc = sd_bus_message_skip(msg, contents);
  }

  if (rc >= 0) {
    rc = sd_bus_message_exit_container(msg);
  }

  return rc;
}

static int read_connection(sd_bus_message *msg, char **store) {
  int rc = sd_bus_message_enter_container(msg, 'a', "{sa{sv}}");
  while (rc >= 0 &&
         (rc = sd_bus_message_enter_container(msg, 'e', "sa{sv}")) > 0) {
    const char *group;
    if ((rc = sd_bus_message_read(msg, "s", &group)) < 0 ||
        (rc = sd_bus_message_enter_container(msg, 'a', "{sv}")) < 0) {
      break;
    }

    while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
      const char *key;
      int field = -1;

      if ((rc = sd_bus_message_read(msg, "s", &key)) < 0) {
        break;
      }

      for (int i = 0; i < F_COUNT; i++) {
        if (strcmp(group, FIELDS[i].group) == 0 &&
            strcmp(key, FIELDS[i].key) == 0 && !store[i]) {
          field = i;
        }
      }

      rc = field >= 0 ? read_value(msg, &store[field])
                      : sd_bus_message_skip(msg, "v");
      if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
        break;
      }
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0 ||
        (rc = sd_bus_message_exit_container(msg)) < 0) {
      break;
    }
  }

  if (rc >= 0) {
    rc = sd_bus_message_exit_container(msg);
  }

  return rc;
}

static int method_get_secrets(sd_bus_message *msg, void *userdata,
                              sd_bus_error *err) {
  (void)err;
  CTUI_WM_NMAGENT *agent = userdata;

  if (!from_nm(agent, msg)) {
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only NetworkManager asks");
  }

  char *store[F_COUNT] = {0};
  const char *path;
  const char *setting;
  unsigned flags;
  int rc = read_connection(msg, store);

  if (rc >= 0) {
    rc = sd_bus_message_read(msg, "os", &path, &setting);
  }

  if (rc >= 0) {
    rc = sd_bus_message_skip(msg, "as"); /* hints: our table knows the keys */
  }

  if (rc >= 0) {
    rc = sd_bus_message_read(msg, "u", &flags);
  }

  CTUI_WM_NMAGENT_CONN conn = {.id = store[F_ID],
                               .type = store[F_TYPE],
                               .ssid = store[F_SSID],
                               .key_mgmt = store[F_KEY_MGMT],
                               .auth_alg = store[F_AUTH_ALG],
                               .eap = store[F_EAP]};
  CTUI_WM_NMAGENT_ASK ask;

  if (rc < 0) {
    rc = sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_INVALID_ARGS,
                                    "unreadable request");
  }

  else if (!ctui_wm_nmagent_plan(&conn, setting, flags, &ask)) {
    ctui_logf(E_INF,
              "[CTUI_WM:NMAGENT] - no secrets to ask for %s of \"%s\" "
              "(flags %#x)\n",
              setting, conn.id ? conn.id : "", flags);
    rc = sd_bus_reply_method_errorf(msg, ERR_NO_SECRETS,
                                    "ctui-wm can't ask for %s", setting);
  }

  else {
    ctui_logf(E_INF,
              "[CTUI_WM:NMAGENT] - asking for %s of \"%s\" (flags "
              "%#x) @ tick %d\n",
              setting, conn.id ? conn.id : "", flags, ctui_tick_advance());
    agent->reqs = realloc(agent->reqs,
                          sizeof *agent->reqs * (size_t)(agent->req_count + 1));
    CTUI_WM_NMAGENT_REQ *req = &agent->reqs[agent->req_count++];
    *req = (CTUI_WM_NMAGENT_REQ){
        .call = sd_bus_message_ref(msg),
        .conn_path = strdup(path),
        .setting = strdup(setting),
        .key_mgmt = conn.key_mgmt ? strdup(conn.key_mgmt) : NULL,
        .ask = ask};
    /* the prompt last: adding it announces it */
    unsigned id = ctui_wm_prompts_add(agent->prompts, ask.title, ask.text,
                                      ask.accept, on_answer, agent);

    req->prompt = id;
    for (int i = 0; i < ask.count; i++) {
      ctui_wm_prompts_field(agent->prompts, id, ask.labels[i], NULL, 1);
    }

    if (ask.error[0]) {
      ctui_wm_prompts_set_error(agent->prompts, id, ask.error);
    }

    rc = 1; /* answered later, from on_answer */
  }

  for (int i = 0; i < F_COUNT; i++) {
    free(store[i]);
  }

  return rc;
}

static int method_cancel(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CTUI_WM_NMAGENT *agent = userdata;
  const char *path;
  const char *setting;

  if (!from_nm(agent, msg)) {
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only NetworkManager asks");
  }

  int rc = sd_bus_message_read(msg, "os", &path, &setting);
  if (rc < 0) {
    return rc;
  }

  for (int i = 0; i < agent->req_count; i++) {
    if (strcmp(agent->reqs[i].conn_path, path) == 0 &&
        strcmp(agent->reqs[i].setting, setting) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:NMAGENT] - %s: NM cancelled @ tick %d\n",
                setting, ctui_tick_advance());
      req_fail(agent, &agent->reqs[i], ERR_AGENT_CANCELED, "cancelled by NM");
      break;
    }
  }

  return sd_bus_reply_method_return(msg, "");
}

/* SaveSecrets / DeleteSecrets: NM keeps them, nothing here to do */
static int method_nothing(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  if (!from_nm(userdata, msg)) {
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only NetworkManager asks");
  }

  return sd_bus_reply_method_return(msg, "");
}

static const sd_bus_vtable AGENT_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("GetSecrets", "a{sa{sv}}osasu", "a{sa{sv}}",
                  method_get_secrets, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("CancelGetSecrets", "os", "", method_cancel,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SaveSecrets", "a{sa{sv}}o", "", method_nothing,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DeleteSecrets", "a{sa{sv}}o", "", method_nothing,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};

/* every pending request answered with error and dropped */
static void fail_all(CTUI_WM_NMAGENT *agent, const char *error,
                     const char *why) {
  while (agent->req_count) {
    req_fail(agent, &agent->reqs[0], error, why);
  }
}

static int register_reply(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_NMAGENT *agent = userdata;
  agent->call = sd_bus_slot_unref(agent->call);
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (!bus_err) {
    ctui_logf(E_INF, "[CTUI_WM:NMAGENT] - registered with NM @ tick %d\n",
              ctui_tick_advance());
    agent->registered = 1;
    agent->retries = 0;

    return 0;
  }

  ctui_logf(E_WRN, "[CTUI_WM:NMAGENT] - NM refused the agent: %s\n",
            bus_err->message);
  if (agent->retries < REGISTER_RETRIES) {
    agent->retries++;
    agent->retry_at = now_ms() + 1000L * agent->retries;
  }

  return 0;
}

static void register_now(CTUI_WM_NMAGENT *agent) {
  agent->retry_at = 0;
  if (!agent->owner) {
    return;
  }

  agent->call = sd_bus_slot_unref(agent->call);
  if (sd_bus_call_method_async(agent->bus, &agent->call, agent->owner,
                               NM_AGENT_MANAGER, NM_AGENT_MANAGER_IFACE,
                               "RegisterWithCapabilities", register_reply,
                               agent, "su", CTUI_WM_NMAGENT_ID, 0u) < 0) {
    ctui_log(E_WRN, "[CTUI_WM:NMAGENT] - can't call NM's AgentManager\n");
  }
}

static void nm_owner(CTUI_WM_NMAGENT *agent, const char *owner) {
  free(agent->owner);
  agent->owner = owner && owner[0] ? strdup(owner) : NULL;
  agent->registered = 0;
  agent->retries = 0;

  /* the old NM's requests die with it */
  while (agent->req_count) {
    req_drop(agent, &agent->reqs[0]);
  }

  register_now(agent);
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_NMAGENT *agent = userdata;
  agent->call = sd_bus_slot_unref(agent->call);
  const char *owner;

  if (!sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_read(msg, "s", &owner) >= 0) {
    nm_owner(userdata, owner);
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
      strcmp(name, NM_NAME) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:NMAGENT] - NM %s @ tick %d\n",
              owner[0] ? "appeared" : "gone", ctui_tick_advance());
    nm_owner(userdata, owner);
  }

  return 0;
}

int ctui_wm_nmagent_start(CTUI_WM_NMAGENT *agent, sd_bus *bus,
                          CTUI_WM_PROMPTS *prompts) {
  *agent = (CTUI_WM_NMAGENT){.bus = bus, .prompts = prompts};
  int rc = sd_bus_add_object_vtable(bus, &agent->object, CTUI_WM_NMAGENT_PATH,
                                    AGENT_IFACE, AGENT_VTABLE, agent);

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &agent->owner_match,
                          "type='signal',sender='org.freedesktop.DBus',"
                          "interface='org.freedesktop.DBus',"
                          "member='NameOwnerChanged',arg0='" NM_NAME "'",
                          on_owner_changed, agent);
  }

  if (rc >= 0) {
    rc = sd_bus_call_method_async(bus, &agent->call, "org.freedesktop.DBus",
                                  "/org/freedesktop/DBus",
                                  "org.freedesktop.DBus", "GetNameOwner",
                                  owner_reply, agent, "s", NM_NAME);
  }

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:NMAGENT] - can't start: %s\n", strerror(-rc));
    ctui_wm_nmagent_stop(agent);
    return -1;
  }

  return 0;
}

void ctui_wm_nmagent_stop(CTUI_WM_NMAGENT *agent) {
  /* NoSecrets, not UserCanceled: NM may still ask another agent */
  fail_all(agent, ERR_NO_SECRETS, "the agent is going");
  if (agent->registered && agent->owner) {
    sd_bus_call_method_async(agent->bus, NULL, agent->owner, NM_AGENT_MANAGER,
                             NM_AGENT_MANAGER_IFACE, "Unregister", NULL, NULL,
                             "");
  }

  agent->object = sd_bus_slot_unref(agent->object);
  agent->owner_match = sd_bus_slot_unref(agent->owner_match);
  agent->call = sd_bus_slot_unref(agent->call);
  free(agent->reqs);
  free(agent->owner);
  *agent = (CTUI_WM_NMAGENT){0};
}

long ctui_wm_nmagent_next_ms(const CTUI_WM_NMAGENT *agent, long now) {
  if (!agent->retry_at) {
    return -1;
  }

  return agent->retry_at > now ? agent->retry_at - now : 0;
}

void ctui_wm_nmagent_tick(CTUI_WM_NMAGENT *agent, long now) {
  if (agent->retry_at && now >= agent->retry_at) {
    register_now(agent);
  }
}
