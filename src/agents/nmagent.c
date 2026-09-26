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

int ctui_wm_nmagent_plan(const CTUI_WM_NMAGENT_CONN *c, const char *setting,
                         unsigned flags, CTUI_WM_NMAGENT_ASK *out) {
  *out = (CTUI_WM_NMAGENT_ASK){0};
  snprintf(out->accept, sizeof out->accept, "Connect");
  if (!(flags & CTUI_WM_NMAGENT_ALLOW_INTERACTION) || !setting) {
    return 0;
  }
  int wifi = eq(c->type, "802-11-wireless");
  /* an SSID is whatever the access point broadcasts */
  char name[64];
  ctui_wm_prompt_untrusted(c->ssid && c->ssid[0] ? c->ssid
                           : c->id                ? c->id
                                                  : "",
                           40, name, sizeof name);
  const char *km = c->key_mgmt ? c->key_mgmt : "wpa-psk";
  if (strcmp(setting, "802-11-wireless-security") == 0) {
    if (eq(km, "wpa-psk") || eq(km, "sae")) {
      add(out, "psk", "Password");
    } else if (eq(km, "none")) {
      add(out, "wep-key0", "WEP key");
    } else if (eq(km, "ieee8021x") && eq(c->auth_alg, "leap")) {
      add(out, "leap-password", "Password");
    } else {
      return 0; /* wpa-eap asks for "802-1x"; owe has no secret */
    }
    snprintf(out->title, sizeof out->title, "Wi-Fi password");
    snprintf(out->text, sizeof out->text,
             "The Wi-Fi network \"%s\" needs a password.", name);
  } else if (strcmp(setting, "802-1x") == 0) {
    if (eq(c->eap, "tls")) {
      add(out, "private-key-password", "Key password");
      snprintf(out->text, sizeof out->text,
               "The %snetwork \"%s\" needs the password of your private key.",
               wifi ? "Wi-Fi " : "", name);
    } else {
      add(out, "password", "Password");
      snprintf(out->text, sizeof out->text,
               "The %snetwork \"%s\" needs your password.",
               wifi ? "Wi-Fi " : "", name);
    }
    snprintf(out->title, sizeof out->title, "%s login",
             wifi ? "Wi-Fi" : "Network");
  } else if (strcmp(setting, "gsm") == 0 || strcmp(setting, "cdma") == 0 ||
             strcmp(setting, "pppoe") == 0 || strcmp(setting, "adsl") == 0) {
    add(out, "password", "Password");
    snprintf(out->title, sizeof out->title, "%s password",
             setting[0] == 'g' || setting[0] == 'c' ? "Mobile broadband"
                                                    : "DSL");
    snprintf(out->text, sizeof out->text,
             "The connection \"%s\" needs a password.", name);
  } else {
    return 0; /* "vpn" (the plugin's own dialog), "wireguard", ... */
  }
  if (flags & CTUI_WM_NMAGENT_REQUEST_NEW) {
    snprintf(out->error, sizeof out->error,
             "The saved password didn't work.");
  }
  return out->count;
}

static int all_hex(const char *s) {
  for (; *s; s++) {
    if (!isxdigit((unsigned char)*s)) {
      return 0;
    }
  }
  return 1;
}

const char *ctui_wm_nmagent_check(const CTUI_WM_NMAGENT_CONN *c,
                                  const char *key, const char *value) {
  size_t len = strlen(value);
  if (!len) {
    return "Nothing entered.";
  }
  if (strcmp(key, "psk") == 0 && !eq(c->key_mgmt, "sae") &&
      (len < 8 || len > 64 || (len == 64 && !all_hex(value)))) {
    return "A WPA password has 8 to 63 characters.";
  }
  return NULL;
}

/* --- the bus side --- */

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static int from_nm(const CTUI_WM_NMAGENT *a, sd_bus_message *m) {
  const char *sender = sd_bus_message_get_sender(m);
  return a->owner && sender && strcmp(sender, a->owner) == 0;
}

static CTUI_WM_NMAGENT_REQ *req_of_prompt(CTUI_WM_NMAGENT *a, unsigned id) {
  for (int i = 0; i < a->req_count; i++) {
    if (a->reqs[i].prompt == id) {
      return &a->reqs[i];
    }
  }
  return NULL;
}

/* drops a request (answered already, or never to be) and its prompt */
static void req_drop(CTUI_WM_NMAGENT *a, CTUI_WM_NMAGENT_REQ *r) {
  unsigned prompt = r->prompt;
  sd_bus_message_unref(r->call);
  free(r->conn_path);
  free(r->setting);
  free(r->key_mgmt);
  int i = (int)(r - a->reqs);
  memmove(r, r + 1, sizeof *r * (size_t)(a->req_count - i - 1));
  a->req_count--;
  ctui_wm_prompts_remove(a->prompts, prompt);
}

static void req_fail(CTUI_WM_NMAGENT *a, CTUI_WM_NMAGENT_REQ *r,
                     const char *error, const char *why) {
  sd_bus_reply_method_errorf(r->call, error, "%s", why);
  req_drop(a, r);
}

/* {setting: {key: value, ...}} back to NM. The message is marked
 * sensitive: sd-bus wipes it when it's freed. */
static int reply_secrets(CTUI_WM_NMAGENT_REQ *r, const char *const *values) {
  sd_bus_message *m = NULL;
  int rc = sd_bus_message_new_method_return(r->call, &m);
  if (rc >= 0) {
    rc = sd_bus_message_sensitive(m);
  }
  if (rc >= 0) {
    rc = sd_bus_message_open_container(m, 'a', "{sa{sv}}");
  }
  if (rc >= 0) {
    rc = sd_bus_message_open_container(m, 'e', "sa{sv}");
  }
  if (rc >= 0) {
    rc = sd_bus_message_append(m, "s", r->setting);
  }
  if (rc >= 0) {
    rc = sd_bus_message_open_container(m, 'a', "{sv}");
  }
  for (int i = 0; rc >= 0 && i < r->ask.count; i++) {
    rc = sd_bus_message_append(m, "{sv}", r->ask.keys[i], "s", values[i]);
  }
  for (int i = 0; rc >= 0 && i < 3; i++) {
    rc = sd_bus_message_close_container(m);
  }
  if (rc >= 0) {
    rc = sd_bus_send(NULL, m, NULL);
  }
  sd_bus_message_unref(m);
  return rc;
}

/* the prompt's answer (or cancel) */
static void on_answer(CTUI_WM_PROMPTS *p, unsigned id,
                      const char *const *values, void *userdata) {
  CTUI_WM_NMAGENT *a = userdata;
  CTUI_WM_NMAGENT_REQ *r = req_of_prompt(a, id);
  if (!r) {
    ctui_wm_prompts_remove(p, id);
    return;
  }
  if (!values) {
    ctui_logf(E_INF, "[CTUI_WM:NMAGENT] - %s: cancelled @ tick %d\n",
              r->setting, ctui_tick_advance());
    req_fail(a, r, ERR_USER_CANCELED, "cancelled by the user");
    return;
  }
  CTUI_WM_NMAGENT_CONN c = {.key_mgmt = r->key_mgmt};
  for (int i = 0; i < r->ask.count; i++) {
    const char *error = ctui_wm_nmagent_check(&c, r->ask.keys[i], values[i]);
    if (error) {
      ctui_wm_prompts_set_error(p, id, error);
      ctui_wm_prompts_new_round(p, id);
      return;
    }
  }
  int rc = reply_secrets(r, values);
  ctui_logf(rc >= 0 ? E_INF : E_WRN,
            "[CTUI_WM:NMAGENT] - %s: secrets sent (%s) @ tick %d\n",
            r->setting, rc >= 0 ? "ok" : strerror(-rc), ctui_tick_advance());
  req_drop(a, r);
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

/* a variant holding s, ay (an SSID) or as (its first string) */
static int read_value(sd_bus_message *m, char **out) {
  char type;
  const char *contents;
  int r = sd_bus_message_peek_type(m, &type, &contents);
  if (r < 0 || (r = sd_bus_message_enter_container(m, 'v', contents)) < 0) {
    return r;
  }
  if (strcmp(contents, "s") == 0) {
    const char *s;
    if ((r = sd_bus_message_read(m, "s", &s)) >= 0) {
      *out = strdup(s);
    }
  } else if (strcmp(contents, "ay") == 0) {
    const void *bytes;
    size_t len;
    if ((r = sd_bus_message_read_array(m, 'y', &bytes, &len)) >= 0) {
      *out = ctui_wm_network_ssid(bytes, len);
    }
  } else if (strcmp(contents, "as") == 0) {
    char **list = NULL;
    if ((r = sd_bus_message_read_strv(m, &list)) >= 0 && list && list[0]) {
      *out = strdup(list[0]);
    }
    for (int i = 0; list && list[i]; i++) {
      free(list[i]);
    }
    free(list);
  } else {
    r = sd_bus_message_skip(m, contents);
  }
  if (r >= 0) {
    r = sd_bus_message_exit_container(m);
  }
  return r;
}

static int read_connection(sd_bus_message *m, char **store) {
  int r = sd_bus_message_enter_container(m, 'a', "{sa{sv}}");
  while (r >= 0 && (r = sd_bus_message_enter_container(m, 'e', "sa{sv}")) > 0) {
    const char *group;
    if ((r = sd_bus_message_read(m, "s", &group)) < 0 ||
        (r = sd_bus_message_enter_container(m, 'a', "{sv}")) < 0) {
      break;
    }
    while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
      const char *key;
      int f = -1;
      if ((r = sd_bus_message_read(m, "s", &key)) < 0) {
        break;
      }
      for (int i = 0; i < F_COUNT; i++) {
        if (strcmp(group, FIELDS[i].group) == 0 &&
            strcmp(key, FIELDS[i].key) == 0 && !store[i]) {
          f = i;
        }
      }
      r = f >= 0 ? read_value(m, &store[f]) : sd_bus_message_skip(m, "v");
      if (r < 0 || (r = sd_bus_message_exit_container(m)) < 0) {
        break;
      }
    }
    if (r < 0 || (r = sd_bus_message_exit_container(m)) < 0 ||
        (r = sd_bus_message_exit_container(m)) < 0) {
      break;
    }
  }
  if (r >= 0) {
    r = sd_bus_message_exit_container(m);
  }
  return r;
}

static int method_get_secrets(sd_bus_message *m, void *userdata,
                              sd_bus_error *err) {
  (void)err;
  CTUI_WM_NMAGENT *a = userdata;
  if (!from_nm(a, m)) {
    return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only NetworkManager asks");
  }
  char *store[F_COUNT] = {0};
  const char *path, *setting;
  unsigned flags;
  int r = read_connection(m, store);
  if (r >= 0) {
    r = sd_bus_message_read(m, "os", &path, &setting);
  }
  if (r >= 0) {
    r = sd_bus_message_skip(m, "as"); /* hints: our table knows the keys */
  }
  if (r >= 0) {
    r = sd_bus_message_read(m, "u", &flags);
  }
  CTUI_WM_NMAGENT_CONN c = {.id = store[F_ID],
                            .type = store[F_TYPE],
                            .ssid = store[F_SSID],
                            .key_mgmt = store[F_KEY_MGMT],
                            .auth_alg = store[F_AUTH_ALG],
                            .eap = store[F_EAP]};
  CTUI_WM_NMAGENT_ASK ask;
  if (r < 0) {
    r = sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS,
                                   "unreadable request");
  } else if (!ctui_wm_nmagent_plan(&c, setting, flags, &ask)) {
    ctui_logf(E_INF, "[CTUI_WM:NMAGENT] - no secrets to ask for %s of \"%s\" "
              "(flags %#x)\n", setting, c.id ? c.id : "", flags);
    r = sd_bus_reply_method_errorf(m, ERR_NO_SECRETS,
                                   "ctui-wm can't ask for %s", setting);
  } else {
    ctui_logf(E_INF, "[CTUI_WM:NMAGENT] - asking for %s of \"%s\" (flags "
              "%#x) @ tick %d\n", setting, c.id ? c.id : "", flags,
              ctui_tick_advance());
    a->reqs = realloc(a->reqs, sizeof *a->reqs * (size_t)(a->req_count + 1));
    CTUI_WM_NMAGENT_REQ *q = &a->reqs[a->req_count++];
    *q = (CTUI_WM_NMAGENT_REQ){.call = sd_bus_message_ref(m),
                               .conn_path = strdup(path),
                               .setting = strdup(setting),
                               .key_mgmt = c.key_mgmt ? strdup(c.key_mgmt)
                                                      : NULL,
                               .ask = ask};
    /* the prompt last: adding it announces it */
    unsigned id = ctui_wm_prompts_add(a->prompts, ask.title, ask.text,
                                      ask.accept, on_answer, a);
    q->prompt = id;
    for (int i = 0; i < ask.count; i++) {
      ctui_wm_prompts_field(a->prompts, id, ask.labels[i], NULL, 1);
    }
    if (ask.error[0]) {
      ctui_wm_prompts_set_error(a->prompts, id, ask.error);
    }
    r = 1; /* answered later, from on_answer */
  }
  for (int i = 0; i < F_COUNT; i++) {
    free(store[i]);
  }
  return r;
}

static int method_cancel(sd_bus_message *m, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CTUI_WM_NMAGENT *a = userdata;
  const char *path, *setting;
  if (!from_nm(a, m)) {
    return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only NetworkManager asks");
  }
  int r = sd_bus_message_read(m, "os", &path, &setting);
  if (r < 0) {
    return r;
  }
  for (int i = 0; i < a->req_count; i++) {
    if (strcmp(a->reqs[i].conn_path, path) == 0 &&
        strcmp(a->reqs[i].setting, setting) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:NMAGENT] - %s: NM cancelled @ tick %d\n",
                setting, ctui_tick_advance());
      req_fail(a, &a->reqs[i], ERR_AGENT_CANCELED, "cancelled by NM");
      break;
    }
  }
  return sd_bus_reply_method_return(m, "");
}

/* SaveSecrets / DeleteSecrets: NM keeps them, nothing here to do */
static int method_nothing(sd_bus_message *m, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  if (!from_nm(userdata, m)) {
    return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only NetworkManager asks");
  }
  return sd_bus_reply_method_return(m, "");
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
static void fail_all(CTUI_WM_NMAGENT *a, const char *error, const char *why) {
  while (a->req_count) {
    req_fail(a, &a->reqs[0], error, why);
  }
}

static int register_reply(sd_bus_message *m, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_NMAGENT *a = userdata;
  a->call = sd_bus_slot_unref(a->call);
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (!e) {
    ctui_logf(E_INF, "[CTUI_WM:NMAGENT] - registered with NM @ tick %d\n",
              ctui_tick_advance());
    a->registered = 1;
    a->retries = 0;
    return 0;
  }
  ctui_logf(E_WRN, "[CTUI_WM:NMAGENT] - NM refused the agent: %s\n",
            e->message);
  if (a->retries < REGISTER_RETRIES) {
    a->retries++;
    a->retry_at = now_ms() + 1000L * a->retries;
  }
  return 0;
}

static void register_now(CTUI_WM_NMAGENT *a) {
  a->retry_at = 0;
  if (!a->owner) {
    return;
  }
  a->call = sd_bus_slot_unref(a->call);
  if (sd_bus_call_method_async(a->bus, &a->call, a->owner, NM_AGENT_MANAGER,
                               NM_AGENT_MANAGER_IFACE,
                               "RegisterWithCapabilities", register_reply, a,
                               "su", CTUI_WM_NMAGENT_ID, 0u) < 0) {
    ctui_log(E_WRN, "[CTUI_WM:NMAGENT] - can't call NM's AgentManager\n");
  }
}

static void nm_owner(CTUI_WM_NMAGENT *a, const char *owner) {
  free(a->owner);
  a->owner = owner && owner[0] ? strdup(owner) : NULL;
  a->registered = 0;
  a->retries = 0;
  /* the old NM's requests die with it */
  while (a->req_count) {
    req_drop(a, &a->reqs[0]);
  }
  register_now(a);
}

static int owner_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_NMAGENT *a = userdata;
  a->call = sd_bus_slot_unref(a->call);
  const char *owner;
  if (!sd_bus_message_is_method_error(m, NULL) &&
      sd_bus_message_read(m, "s", &owner) >= 0) {
    nm_owner(userdata, owner);
  }
  return 0;
}

static int on_owner_changed(sd_bus_message *m, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  const char *name, *old, *owner;
  if (sd_bus_message_read(m, "sss", &name, &old, &owner) >= 0 &&
      strcmp(name, NM_NAME) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:NMAGENT] - NM %s @ tick %d\n",
              owner[0] ? "appeared" : "gone", ctui_tick_advance());
    nm_owner(userdata, owner);
  }
  return 0;
}

int ctui_wm_nmagent_start(CTUI_WM_NMAGENT *a, sd_bus *bus,
                          CTUI_WM_PROMPTS *prompts) {
  *a = (CTUI_WM_NMAGENT){.bus = bus, .prompts = prompts};
  int r = sd_bus_add_object_vtable(bus, &a->object, CTUI_WM_NMAGENT_PATH,
                                   AGENT_IFACE, AGENT_VTABLE, a);
  if (r >= 0) {
    r = sd_bus_add_match(bus, &a->owner_match,
                         "type='signal',sender='org.freedesktop.DBus',"
                         "interface='org.freedesktop.DBus',"
                         "member='NameOwnerChanged',arg0='" NM_NAME "'",
                         on_owner_changed, a);
  }
  if (r >= 0) {
    r = sd_bus_call_method_async(bus, &a->call, "org.freedesktop.DBus",
                                 "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "GetNameOwner",
                                 owner_reply, a, "s", NM_NAME);
  }
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:NMAGENT] - can't start: %s\n", strerror(-r));
    ctui_wm_nmagent_stop(a);
    return -1;
  }
  return 0;
}

void ctui_wm_nmagent_stop(CTUI_WM_NMAGENT *a) {
  /* NoSecrets, not UserCanceled: NM may still ask another agent */
  fail_all(a, ERR_NO_SECRETS, "the agent is going");
  if (a->registered && a->owner) {
    sd_bus_call_method_async(a->bus, NULL, a->owner, NM_AGENT_MANAGER,
                             NM_AGENT_MANAGER_IFACE, "Unregister", NULL, NULL,
                             "");
  }
  a->object = sd_bus_slot_unref(a->object);
  a->owner_match = sd_bus_slot_unref(a->owner_match);
  a->call = sd_bus_slot_unref(a->call);
  free(a->reqs);
  free(a->owner);
  *a = (CTUI_WM_NMAGENT){0};
}

long ctui_wm_nmagent_next_ms(const CTUI_WM_NMAGENT *a, long now) {
  if (!a->retry_at) {
    return -1;
  }
  return a->retry_at > now ? a->retry_at - now : 0;
}

void ctui_wm_nmagent_tick(CTUI_WM_NMAGENT *a, long now) {
  if (a->retry_at && now >= a->retry_at) {
    register_now(a);
  }
}
