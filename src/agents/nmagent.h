#ifndef CTUI_WM_NMAGENT_H
#define CTUI_WM_NMAGENT_H

#include "agents/prompt.h"
#include "base/bus.h"

/* NetworkManager's secret agent (plasma-nm's job under KDE): when NM needs
 * a password it has no copy of -- a new Wi-Fi network, a wrong or changed
 * password, a connection whose secrets aren't saved -- it calls
 * GetSecrets on the agents registered with its AgentManager, and this one
 * asks the user through the prompt popup (prompt.h).
 *
 * Nothing is stored here: the answer goes back to NM, which keeps it (or
 * not) according to the connection's *-flags, like `nmcli --ask` does. So
 * without ALLOW_INTERACTION there's nothing to give (NoSecrets), and
 * Save/DeleteSecrets do nothing. VPN secrets need the VPN plugin's own
 * dialog: not offered (NoSecrets; capabilities 0 tells NM as much).
 *
 * Only NM's calls count (the sender is checked against its unique name).
 * The agent re-registers when NM restarts, and retries a registration NM
 * refused (an agent of ours from before a re-exec not yet dropped). */

#define CTUI_WM_NMAGENT_PATH "/org/freedesktop/NetworkManager/SecretAgent"
#define CTUI_WM_NMAGENT_ID "ctui-wm"

/* GetSecrets flags (NMSecretAgentGetSecretsFlags) */
enum {
  CTUI_WM_NMAGENT_ALLOW_INTERACTION = 0x1,
  CTUI_WM_NMAGENT_REQUEST_NEW = 0x2,
  CTUI_WM_NMAGENT_USER_REQUESTED = 0x4,
};

/* what GetSecrets says about the connection, as far as asking goes */
typedef struct {
  const char *id;       /* connection.id */
  const char *type;     /* connection.type: "802-11-wireless", ... */
  const char *ssid;     /* 802-11-wireless.ssid, as text */
  const char *key_mgmt; /* 802-11-wireless-security.key-mgmt */
  const char *auth_alg; /* 802-11-wireless-security.auth-alg */
  const char *eap;      /* 802-1x.eap's first method */
} CTUI_WM_NMAGENT_CONN;

/* what to ask for one GetSecrets: the secrets (keys of the setting) with
 * their field labels, and the prompt's texts */
typedef struct {
  char title[128], text[512], error[160], accept[32];
  const char *keys[CTUI_WM_PROMPT_MAX_FIELDS];
  const char *labels[CTUI_WM_PROMPT_MAX_FIELDS];
  int count;
} CTUI_WM_NMAGENT_ASK;

/* fills out for setting (the setting_name NM asks about) of `conn`; returns
 * how many secrets to ask for: 0 = nothing this agent can ask (VPN, an
 * unknown setting, no ALLOW_INTERACTION in flags) */
int ctui_wm_nmagent_plan(const CTUI_WM_NMAGENT_CONN *conn, const char *setting,
                         unsigned flags, CTUI_WM_NMAGENT_ASK *out);

/* an answer NM would refuse (a WPA password of 7 characters): the error
 * to show, NULL if value will do for key */
const char *ctui_wm_nmagent_check(const CTUI_WM_NMAGENT_CONN *conn,
                                  const char *key, const char *value);

typedef struct {
  sd_bus_message *call; /* the GetSecrets to answer */
  unsigned prompt;
  char *conn_path, *setting;
  char *key_mgmt; /* for ctui_wm_nmagent_check() */
  CTUI_WM_NMAGENT_ASK ask;
} CTUI_WM_NMAGENT_REQ;

typedef struct {
  sd_bus *bus;
  CTUI_WM_PROMPTS *prompts;
  char *owner; /* NM's unique name, NULL while it's not running */
  int registered;
  long retry_at; /* when to register again (monotonic ms), 0 = no retry */
  int retries;
  CTUI_WM_NMAGENT_REQ *reqs;
  int req_count;
  /* the object, the NameOwnerChanged match, and the GetNameOwner /
   * register call in flight (dropped with the agent) */
  sd_bus_slot *object, *owner_match, *call;
} CTUI_WM_NMAGENT;

/* exports the agent on bus (the system bus) and registers it with NM
 * once NM is there; its questions go to prompts. 0 on success. */
int ctui_wm_nmagent_start(CTUI_WM_NMAGENT *agent, sd_bus *bus,
                          CTUI_WM_PROMPTS *prompts);
/* unregisters, answers pending requests with NoSecrets (NM may ask
 * another agent) and drops their prompts */
void ctui_wm_nmagent_stop(CTUI_WM_NMAGENT *agent);

/* the ms until a registration retry is due (-1: none), and doing it */
long ctui_wm_nmagent_next_ms(const CTUI_WM_NMAGENT *agent, long now);
void ctui_wm_nmagent_tick(CTUI_WM_NMAGENT *agent, long now);

#endif
