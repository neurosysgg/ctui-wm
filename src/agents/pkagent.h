#ifndef CTUI_WM_PKAGENT_H
#define CTUI_WM_PKAGENT_H

#include "agents/prompt.h"
#include "base/bus.h"

#include <poll.h>
#include <stddef.h>
#include <stdint.h>

/* polkit's authentication agent (polkit-kde-agent's job under KDE): when
 * something asks polkitd for an action that needs the user to prove who
 * they are (an admin action: `systemctl restart`, pkexec, mounting a
 * system disk, ...), polkitd calls BeginAuthentication on the agent of the
 * asker's session, and this one asks for the password through the prompt
 * popup (prompt.h).
 *
 * The password never goes to polkitd: the agent hands it to polkit's
 * helper (polkit-agent-helper-1), which runs PAM as root and tells polkitd
 * itself. Since polkit 126 the helper is socket-activated at
 * /run/polkit/agent-helper.socket; the conversation over it (polkit's
 * polkitagentsession.c and polkitagenthelper-pam.c):
 *
 *   agent  -> helper   the user's name, '\n', the cookie, '\n'
 *   helper -> agent    lines, each escaped like g_strescape() (C escapes,
 *                      bytes >= 0x7f as \ooo):
 *                        PAM_PROMPT_ECHO_OFF <question>  a secret answer
 *                        PAM_PROMPT_ECHO_ON <question>   a plain one
 *                        PAM_ERROR_MSG <text>, PAM_TEXT_INFO <text>
 *                        SUCCESS / FAILURE               the end (it closes)
 *   agent  -> helper   one answer line per PAM_PROMPT_*
 *
 * One helper connection is one PAM try; a failed one gets another (the
 * cookie stays good until BeginAuthentication returns). polkitd believes
 * the helper, not us: BeginAuthentication's reply only says we're done.
 * The setuid-helper fallback of libpolkit-agent-1 isn't here (polkit on
 * systemd ships the socket).
 *
 * Registered for this login session (a unix-session subject: ours, or the
 * user's graphical one as polkitd sees it for processes outside any
 * session, like a user service) whenever polkitd (re)appears; polkitd
 * takes one agent per session, so polkit-kde-agent must be stopped first
 * (a refusal is retried like the NM agent's). Only polkitd's calls
 * count. */

#define CTUI_WM_PKAGENT_PATH "/org/ctui_wm/PolkitAgent"
#define CTUI_WM_PKAGENT_HELPER "/run/polkit/agent-helper.socket"
/* authentications at once (polkitd queues per action, rarely > 1) */
#define CTUI_WM_PKAGENT_MAX 4

/* a helper line, unescaped in place: its kind, and *text the rest */
typedef enum {
  CTUI_WM_PK_ECHO_OFF, /* PAM_PROMPT_ECHO_OFF: ask, answer hidden */
  CTUI_WM_PK_ECHO_ON,  /* PAM_PROMPT_ECHO_ON: ask, answer shown */
  CTUI_WM_PK_ERROR,    /* PAM_ERROR_MSG */
  CTUI_WM_PK_INFO,     /* PAM_TEXT_INFO */
  CTUI_WM_PK_SUCCESS,
  CTUI_WM_PK_FAILURE,
  CTUI_WM_PK_UNKNOWN,
} CTUI_WM_PK_LINE;

/* undoes g_strescape() in place (g_strcompress()) */
void ctui_wm_pkagent_unescape(char *text);
CTUI_WM_PK_LINE ctui_wm_pkagent_line(char *line, const char **text);

/* which of the identities polkitd offers (unix users' uids) to
 * authenticate as: self if it's there, else the first; -1 if none */
int ctui_wm_pkagent_pick(const uint32_t *uids, int count, uint32_t self);

/* a PAM question as a field label: "Password: " -> "Password" */
void ctui_wm_pkagent_label(const char *question, char *out, size_t cap);

typedef struct {
  char title[128], text[1024], accept[32];
} CTUI_WM_PKAGENT_ASK;

/* the prompt for polkitd's message about action (its id), asked by
 * program (pkexec's command line, else the asking process's name; NULL =
 * unknown), to be answered as user (other_user: not the one logged in) */
void ctui_wm_pkagent_plan(const char *message, const char *action,
                          const char *program, const char *user, int other_user,
                          CTUI_WM_PKAGENT_ASK *out);

typedef struct CTUI_WM_PKAGENT_REQ CTUI_WM_PKAGENT_REQ;

typedef struct {
  sd_bus *bus;
  CTUI_WM_PROMPTS *prompts;
  const char *helper; /* the helper's socket, CTUI_WM_PKAGENT_HELPER */
  char *owner;        /* polkitd's unique name, NULL while it's not running */
  char *session;      /* the logind session registered for */
  int registered;
  long retry_at; /* when to register again (monotonic ms), 0 = no retry */
  int retries;
  CTUI_WM_PKAGENT_REQ *reqs[CTUI_WM_PKAGENT_MAX];
  int req_count;
  /* the object, the NameOwnerChanged match, the register call in flight */
  sd_bus_slot *object, *owner_match, *call;
} CTUI_WM_PKAGENT;

/* exports the agent on bus (the system bus) and registers it with polkitd
 * once polkitd is there; its questions go to prompts. 0 on success. The
 * helper socket is $CTUI_WM_POLKIT_HELPER if set (tests), else
 * CTUI_WM_PKAGENT_HELPER. */
int ctui_wm_pkagent_start(CTUI_WM_PKAGENT *agent, sd_bus *bus,
                          CTUI_WM_PROMPTS *prompts);
/* unregisters, cancels running authentications and drops their prompts */
void ctui_wm_pkagent_stop(CTUI_WM_PKAGENT *agent);

/* the helper connections to poll (at most CTUI_WM_PKAGENT_MAX), and
 * reading them; pfds from an earlier prepare may be stale (a connection
 * closed since): they're matched by fd */
int ctui_wm_pkagent_prepare(CTUI_WM_PKAGENT *agent, struct pollfd *pfds,
                            int cap);
void ctui_wm_pkagent_dispatch(CTUI_WM_PKAGENT *agent, const struct pollfd *pfds,
                              int count);

/* the ms until a registration retry is due (-1: none), and doing it */
long ctui_wm_pkagent_next_ms(const CTUI_WM_PKAGENT *agent, long now);
void ctui_wm_pkagent_tick(CTUI_WM_PKAGENT *agent, long now);

#endif
