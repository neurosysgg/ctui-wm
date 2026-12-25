/* explicit_bzero() and getpwuid_r() */
#define _GNU_SOURCE

#include "agents/pkagent.h"

#include "agents/prompt.h"

#include "ctui.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define PK_NAME "org.freedesktop.PolicyKit1"
#define PK_AUTHORITY_PATH "/org/freedesktop/PolicyKit1/Authority"
#define PK_AUTHORITY_IFACE "org.freedesktop.PolicyKit1.Authority"
#define AGENT_IFACE "org.freedesktop.PolicyKit1.AuthenticationAgent"
#define ERR_CANCELLED "org.freedesktop.PolicyKit1.Error.Cancelled"
#define ERR_FAILED "org.freedesktop.PolicyKit1.Error.Failed"

/* registration retries: after 1, 2, ... s, this many times */
#define REGISTER_RETRIES 5
/* the helper reads answers with fgets() into PAM_MAX_RESP_SIZE (512)
 * bytes: a longer one would be split into two answers */
#define MAX_ANSWER 510

/* --- the helper's lines --- */

void ctui_wm_pkagent_unescape(char *text) {
  char *out = text;
  while (*text) {
    if (*text != '\\') {
      *out++ = *text++;
      continue;
    }

    text++;
    if (*text >= '0' && *text <= '7') {
      int value = 0;
      for (int i = 0; i < 3 && *text >= '0' && *text <= '7'; i++) {
        value = value * 8 + (*text++ - '0');
      }

      *out++ = (char)value;
      continue;
    }

    switch (*text) {
    case '\0': /* a lone trailing backslash: g_strcompress() stops too */
      *out = '\0';
      return;
    case 'b':
      *out++ = '\b';
      break;
    case 'f':
      *out++ = '\f';
      break;
    case 'n':
      *out++ = '\n';
      break;
    case 'r':
      *out++ = '\r';
      break;
    case 't':
      *out++ = '\t';
      break;
    case 'v':
      *out++ = '\v';
      break;
    default:
      *out++ = *text;
      break; /* \\ \" and anything else: itself */
    }

    text++;
  }

  *out = '\0';
}

CTUI_WM_PK_LINE ctui_wm_pkagent_line(char *line, const char **text) {
  static const struct {
    const char *prefix;
    CTUI_WM_PK_LINE kind;
  } KINDS[] = {{"PAM_PROMPT_ECHO_OFF ", CTUI_WM_PK_ECHO_OFF},
               {"PAM_PROMPT_ECHO_ON ", CTUI_WM_PK_ECHO_ON},
               {"PAM_ERROR_MSG ", CTUI_WM_PK_ERROR},
               {"PAM_TEXT_INFO ", CTUI_WM_PK_INFO},
               {"SUCCESS", CTUI_WM_PK_SUCCESS},
               {"FAILURE", CTUI_WM_PK_FAILURE}};
  ctui_wm_pkagent_unescape(line);

  for (size_t i = 0; i < sizeof KINDS / sizeof *KINDS; i++) {
    size_t len = strlen(KINDS[i].prefix);
    if (strncmp(line, KINDS[i].prefix, len) == 0) {
      *text = line + len;
      return KINDS[i].kind;
    }
  }

  *text = line;
  return CTUI_WM_PK_UNKNOWN;
}

int ctui_wm_pkagent_pick(const uint32_t *uids, int count, uint32_t self) {
  for (int i = 0; i < count; i++) {
    if (uids[i] == self) {
      return i;
    }
  }

  return count > 0 ? 0 : -1;
}

void ctui_wm_pkagent_label(const char *question, char *out, size_t cap) {
  while (isspace((unsigned char)*question)) {
    question++;
  }

  size_t len = strlen(question);
  while (len && (isspace((unsigned char)question[len - 1]) ||
                 question[len - 1] == ':')) {
    len--;
  }

  if (!len) {
    snprintf(out, cap, "Password");
    return;
  }

  snprintf(out, cap, "%.*s", (int)len, question);
}

void ctui_wm_pkagent_plan(const char *message, const char *action,
                          const char *program, const char *user, int other_user,
                          CTUI_WM_PKAGENT_ASK *out) {
  *out = (CTUI_WM_PKAGENT_ASK){0};
  snprintf(out->title, sizeof out->title, "Authentication required");
  snprintf(out->accept, sizeof out->accept, "Authenticate");
  /* the message can quote the caller too (pkexec's "$(program)") */
  char safe_msg[400];
  int written = snprintf(
      out->text, sizeof out->text, "%s\n",
      message && message[0]
          ? ctui_wm_prompt_untrusted(message, 360, safe_msg, sizeof safe_msg)
          : "Something needs your password to go on.");
  size_t at = written < 0                          ? 0
              : (size_t)written < sizeof out->text ? (size_t)written
                                                   : sizeof out->text;

  /* the facts before the program: its command line is the caller's
   * choice (pkexec's arguments), so one line, short, and last */
  if (action && action[0] && at < sizeof out->text) {
    written =
        snprintf(out->text + at, sizeof out->text - at, "\nAction: %s", action);
    at += written < 0 ? 0 : (size_t)written;
  }

  if (other_user && at < sizeof out->text) {
    written = snprintf(out->text + at, sizeof out->text - at,
                       "\nThe password asked for is %s's.", user ? user : "?");
    at += written < 0 ? 0 : (size_t)written;
  }

  if (program && program[0] && at < sizeof out->text) {
    char safe[200];
    written =
        snprintf(out->text + at, sizeof out->text - at, "\nAsked by: %s",
                 ctui_wm_prompt_untrusted(program, 160, safe, sizeof safe));
    at += written < 0 ? 0 : (size_t)written;
  }
}

/* --- one authentication --- */

struct CTUI_WM_PKAGENT_REQ {
  CTUI_WM_PKAGENT *a;
  sd_bus_message *call; /* BeginAuthentication, answered when it's over */
  char *cookie;
  char user[64];
  char *text; /* the prompt's text without PAM's info lines */
  unsigned prompt;
  int fd; /* the helper connection of this try, -1 = none */
  char buf[4096];
  size_t len;
  int asking;      /* a PAM question waits for the user */
  int answered;    /* this try got an answer (so a failure was a wrong one) */
  int stuck;       /* a try failed on its own: "Try again" starts another */
  char error[256]; /* PAM's last error message in this try */
};

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

static int from_polkit(const CTUI_WM_PKAGENT *agent, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return agent->owner && sender && strcmp(sender, agent->owner) == 0;
}

static CTUI_WM_PKAGENT_REQ *req_of_prompt(CTUI_WM_PKAGENT *agent, unsigned id) {
  for (int i = 0; i < agent->req_count; i++) {
    if (agent->reqs[i]->prompt == id) {
      return agent->reqs[i];
    }
  }

  return NULL;
}

static void helper_close(CTUI_WM_PKAGENT_REQ *req) {
  if (req->fd >= 0) {
    close(req->fd);
    req->fd = -1;
  }

  explicit_bzero(req->buf, sizeof req->buf);
  req->len = 0;
  req->asking = 0;
}

/* ends `req`: error is BeginAuthentication's answer (NULL: a plain return --
 * polkitd has heard from the helper whether it worked) */
static void req_drop(CTUI_WM_PKAGENT_REQ *req, const char *error,
                     const char *why) {
  CTUI_WM_PKAGENT *agent = req->a;
  if (req->call) {
    if (error) {
      sd_bus_reply_method_errorf(req->call, error, "%s", why);
    }

    else {
      sd_bus_reply_method_return(req->call, "");
    }
  }

  for (int i = 0; i < agent->req_count; i++) {
    if (agent->reqs[i] == req) {
      memmove(&agent->reqs[i], &agent->reqs[i + 1],
              sizeof *agent->reqs * (size_t)(agent->req_count - i - 1));
      agent->req_count--;
      break;
    }
  }

  helper_close(req);
  if (req->prompt) {
    ctui_wm_prompts_remove(agent->prompts, req->prompt);
  }

  sd_bus_message_unref(req->call);
  free(req->cookie);
  free(req->text);
  free(req);
}

static void drop_all(CTUI_WM_PKAGENT *agent, const char *error,
                     const char *why) {
  while (agent->req_count) {
    req_drop(agent->reqs[0], error, why);
  }
}

/* no helper to talk to: the prompt says why and offers another try */
static void req_stuck(CTUI_WM_PKAGENT_REQ *req, const char *why) {
  CTUI_WM_PROMPTS *prompts = req->a->prompts;
  helper_close(req);
  req->stuck = 1;
  ctui_wm_prompts_clear_fields(prompts, req->prompt);
  ctui_wm_prompts_set_error(prompts, req->prompt, why);
  ctui_wm_prompts_set_accept(prompts, req->prompt, "Try again");
  ctui_wm_prompts_set_busy(prompts, req->prompt, 0);
  ctui_wm_prompts_new_round(prompts, req->prompt);
}

static int send_all(int fd, const char *text, size_t len) {
  while (len) {
    ssize_t w = send(fd, text, len, MSG_NOSIGNAL);
    if (w < 0 && errno == EINTR) {
      continue;
    }

    if (w <= 0) {
      return -1;
    }

    text += w;
    len -= (size_t)w;
  }

  return 0;
}

/* a new try: a helper connection, told who and which cookie */
static void helper_start(CTUI_WM_PKAGENT_REQ *req) {
  helper_close(req);
  req->answered = 0;
  req->error[0] = '\0';
  req->stuck = 0;
  ctui_wm_prompts_set_busy(req->a->prompts, req->prompt, 1);
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", req->a->helper);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
    char why[160];
    snprintf(why, sizeof why, "No polkit helper: %s.", strerror(errno));
    ctui_logf(E_WRN, "[CTUI_WM:PKAGENT] - %s: %s\n", req->a->helper,
              strerror(errno));

    if (fd >= 0) {
      close(fd);
    }

    req_stuck(req, why);
    return;
  }

  char hello[64 + 256];
  int written =
      snprintf(hello, sizeof hello, "%s\n%s\n", req->user, req->cookie);

  if (written < 0 || (size_t)written >= sizeof hello ||
      send_all(fd, hello, (size_t)written) < 0) {
    close(fd);
    req_stuck(req, "polkit's helper hung up.");
    return;
  }

  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  req->fd = fd;
}

/* the try is over without SUCCESS */
static void try_failed(CTUI_WM_PKAGENT_REQ *req) {
  CTUI_WM_PROMPTS *prompts = req->a->prompts;
  if (!req->answered) {
    /* not the user's doing: don't loop on it */
    ctui_logf(E_WRN, "[CTUI_WM:PKAGENT] - the helper failed: %s\n",
              req->error[0] ? req->error : "(no reason)");
    req_stuck(req, req->error[0] ? req->error : "Authentication failed.");
    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - authentication failed @ tick %d\n",
            ctui_tick_advance());
  char error[256];

  snprintf(error, sizeof error, "%s",
           req->error[0] ? req->error : "That didn't work. Try again.");
  helper_start(req); /* clears req->error */

  if (req->fd >= 0) {
    ctui_wm_prompts_set_error(prompts, req->prompt, error);
  }
}

/* one line from the helper; 1 if `req` is gone or on another try */
static int helper_line(CTUI_WM_PKAGENT_REQ *req, char *line) {
  CTUI_WM_PROMPTS *prompts = req->a->prompts;
  const char *text;
  CTUI_WM_PK_LINE kind = ctui_wm_pkagent_line(line, &text);

  switch (kind) {
  case CTUI_WM_PK_ECHO_OFF:
  case CTUI_WM_PK_ECHO_ON: {
    char label[128];
    ctui_wm_pkagent_label(text, label, sizeof label);
    ctui_wm_prompts_clear_fields(prompts, req->prompt);
    ctui_wm_prompts_field(prompts, req->prompt, label, NULL,
                          kind == CTUI_WM_PK_ECHO_OFF);
    ctui_wm_prompts_set_busy(prompts, req->prompt, 0);
    ctui_wm_prompts_new_round(prompts, req->prompt);
    req->asking = 1;

    return 0;
  }

  case CTUI_WM_PK_ERROR:
    snprintf(req->error, sizeof req->error, "%s", text);
    ctui_wm_prompts_set_error(prompts, req->prompt, text);
    return 0;
  case CTUI_WM_PK_INFO: {
    size_t len = strlen(req->text) + strlen(text) + 3;
    char *full = malloc(len);

    snprintf(full, len, "%s\n\n%s", req->text, text);
    ctui_wm_prompts_set_text(prompts, req->prompt, full);
    free(full);

    return 0;
  }

  case CTUI_WM_PK_SUCCESS:
    ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - authenticated as %s @ tick %d\n",
              req->user, ctui_tick_advance());
    req_drop(req, NULL, NULL);
    return 1;
  case CTUI_WM_PK_FAILURE:
    try_failed(req);
    return 1;
  case CTUI_WM_PK_UNKNOWN:
    break;
  }

  ctui_logf(E_WRN, "[CTUI_WM:PKAGENT] - unknown line from the helper\n");
  snprintf(req->error, sizeof req->error,
           "polkit's helper said something odd.");
  req->answered = 0;
  try_failed(req);

  return 1;
}

static void helper_read(CTUI_WM_PKAGENT_REQ *req) {
  for (;;) {
    ssize_t got =
        read(req->fd, req->buf + req->len, sizeof req->buf - 1 - req->len);
    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return;
    }

    if (got <= 0) {
      /* closed without a verdict */
      try_failed(req);
      return;
    }

    req->len += (size_t)got;
    req->buf[req->len] = '\0';
    char *newline;

    while ((newline = memchr(req->buf, '\n', req->len))) {
      *newline = '\0';
      size_t used = (size_t)(newline - req->buf) + 1;
      char line[sizeof req->buf];

      memcpy(line, req->buf, used);
      memmove(req->buf, req->buf + used, req->len - used);
      req->len -= used;

      if (helper_line(req, line)) {
        return;
      }
    }

    if (req->len == sizeof req->buf - 1) {
      snprintf(req->error, sizeof req->error, "polkit's helper said too much.");
      req->answered = 0;
      try_failed(req);

      return;
    }
  }
}

static void on_answer(CTUI_WM_PROMPTS *prompts, unsigned id,
                      const char *const *values, void *userdata) {
  CTUI_WM_PKAGENT *agent = userdata;
  CTUI_WM_PKAGENT_REQ *req = req_of_prompt(agent, id);

  if (!req) {
    ctui_wm_prompts_remove(prompts, id);
    return;
  }

  if (!values) {
    ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - cancelled by the user @ tick %d\n",
              ctui_tick_advance());
    req_drop(req, ERR_CANCELLED, "cancelled by the user");
    return;
  }

  if (req->stuck) {
    ctui_wm_prompts_set_accept(prompts, id, "Authenticate");
    ctui_wm_prompts_set_error(prompts, id, NULL);
    helper_start(req);

    return;
  }

  if (req->fd < 0 || !req->asking) {
    return;
  }

  const char *error = strchr(values[0], '\n') ? "It can't have a line break."
                      : strlen(values[0]) > MAX_ANSWER ? "That's too long."
                                                       : NULL;
  if (error) {
    ctui_wm_prompts_set_error(prompts, id, error);
    ctui_wm_prompts_new_round(prompts, id);
    return;
  }

  char line[MAX_ANSWER + 2];
  size_t len = strlen(values[0]);

  memcpy(line, values[0], len);
  line[len++] = '\n';
  int rc = send_all(req->fd, line, len);

  explicit_bzero(line, sizeof line);
  req->asking = 0;
  req->answered = 1;
  req->error[0] = '\0';
  ctui_wm_prompts_set_error(prompts, id, NULL);
  ctui_wm_prompts_set_busy(prompts, id, 1);

  if (rc < 0) {
    /* it's gone: its EOF comes next, or call it now */
    try_failed(req);
  }
}

/* the asking process as words: "name (pid N)", from /proc */
static void program_of(const char *pid, char *out, size_t cap) {
  out[0] = '\0';
  char path[64];
  char comm[64] = "";

  if (!pid || !pid[0] || strspn(pid, "0123456789") != strlen(pid)) {
    return;
  }

  snprintf(path, sizeof path, "/proc/%s/comm", pid);
  FILE *file = fopen(path, "r");

  if (file) {
    if (fgets(comm, sizeof comm, file)) {
      comm[strcspn(comm, "\n")] = '\0';
    }

    fclose(file);
  }

  if (comm[0]) {
    snprintf(out, cap, "%s (pid %s)", comm, pid);
  }

  else {
    snprintf(out, cap, "pid %s", pid);
  }
}

/* identities a(sa{sv}): the unix users' uids, up to cap */
static int read_identities(sd_bus_message *msg, uint32_t *uids, int cap) {
  int count = 0;
  if (sd_bus_message_enter_container(msg, 'a', "(sa{sv})") < 0) {
    return -1;
  }

  while (sd_bus_message_enter_container(msg, 'r', "sa{sv}") > 0) {
    const char *kind;
    if (sd_bus_message_read(msg, "s", &kind) < 0 ||
        sd_bus_message_enter_container(msg, 'a', "{sv}") < 0) {
      return -1;
    }

    while (sd_bus_message_enter_container(msg, 'e', "sv") > 0) {
      const char *key;
      uint32_t uid;

      if (sd_bus_message_read(msg, "s", &key) < 0) {
        return -1;
      }

      if (strcmp(kind, "unix-user") == 0 && strcmp(key, "uid") == 0 &&
          sd_bus_message_read(msg, "v", "u", &uid) >= 0) {
        if (count < cap) {
          uids[count++] = uid;
        }
      }

      else if (sd_bus_message_skip(msg, "v") < 0) {
        return -1;
      }

      sd_bus_message_exit_container(msg);
    }

    sd_bus_message_exit_container(msg);
    sd_bus_message_exit_container(msg);
  }

  sd_bus_message_exit_container(msg);
  return count;
}

static int method_begin(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CTUI_WM_PKAGENT *agent = userdata;

  if (!from_polkit(agent, msg)) {
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only polkitd asks");
  }

  const char *action;
  const char *message;
  const char *icon;
  const char *cookie;
  const char *command = NULL;
  const char *pid = NULL;
  int rc = sd_bus_message_read(msg, "sss", &action, &message, &icon);

  if (rc < 0 || (rc = sd_bus_message_enter_container(msg, 'a', "{ss}")) < 0) {
    return rc;
  }

  const char *key;
  const char *value;

  while ((rc = sd_bus_message_read(msg, "{ss}", &key, &value)) > 0) {
    if (strcmp(key, "command_line") == 0) {
      /* pkexec's */
      command = value;
    }

    else if (strcmp(key, "polkit.subject-pid") == 0) {
      pid = value;
    }
  }

  if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0 ||
      (rc = sd_bus_message_read(msg, "s", &cookie)) < 0) {
    return rc;
  }

  uint32_t uids[32];
  int count = read_identities(msg, uids, 32);
  int pick =
      ctui_wm_pkagent_pick(uids, count < 0 ? 0 : count, (uint32_t)getuid());
  char user[64] = "";

  if (pick >= 0) {
    struct passwd user_entry;
    struct passwd *res = NULL;
    char pwbuf[1024];

    if (getpwuid_r(uids[pick], &user_entry, pwbuf, sizeof pwbuf, &res) == 0 &&
        res) {
      snprintf(user, sizeof user, "%s", user_entry.pw_name);
    }
  }

  ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - %s asked, as %s @ tick %d\n", action,
            user[0] ? user : "?", ctui_tick_advance());
  if (!user[0]) {
    return sd_bus_reply_method_errorf(msg, ERR_FAILED,
                                      "no user to authenticate as");
  }

  if (agent->req_count >= CTUI_WM_PKAGENT_MAX) {
    return sd_bus_reply_method_errorf(msg, ERR_FAILED,
                                      "too many authentications at once");
  }

  char program[160];
  if (command) {
    snprintf(program, sizeof program, "%s", command);
  }

  else {
    program_of(pid, program, sizeof program);
  }

  CTUI_WM_PKAGENT_ASK ask;
  ctui_wm_pkagent_plan(message, action, program, user,
                       uids[pick] != (uint32_t)getuid(), &ask);

  CTUI_WM_PKAGENT_REQ *req = calloc(1, sizeof *req);
  *req = (CTUI_WM_PKAGENT_REQ){.a = agent,
                               .call = sd_bus_message_ref(msg),
                               .cookie = strdup(cookie),
                               .text = strdup(ask.text),
                               .fd = -1};
  snprintf(req->user, sizeof req->user, "%s", user);
  agent->reqs[agent->req_count++] = req;
  req->prompt = ctui_wm_prompts_add(agent->prompts, ask.title, ask.text,
                                    ask.accept, on_answer, agent);
  helper_start(req);

  return 1;
}

/* polkitd gave up (the asker went away, it timed out): no more asking */
static int method_cancel(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CTUI_WM_PKAGENT *agent = userdata;

  if (!from_polkit(agent, msg)) {
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only polkitd asks");
  }

  const char *cookie;
  int rc = sd_bus_message_read(msg, "s", &cookie);

  if (rc < 0) {
    return rc;
  }

  for (int i = 0; i < agent->req_count; i++) {
    if (strcmp(agent->reqs[i]->cookie, cookie) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - polkitd cancelled @ tick %d\n",
                ctui_tick_advance());
      req_drop(agent->reqs[i], ERR_CANCELLED, "cancelled by polkitd");
      break;
    }
  }

  return sd_bus_reply_method_return(msg, "");
}

static const sd_bus_vtable AGENT_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("BeginAuthentication", "sssa{ss}sa(sa{sv})", "", method_begin,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("CancelAuthentication", "s", "", method_cancel,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};

/* --- registration --- */

static const char *locale_name(void) {
  static const char *const VARS[] = {"LC_ALL", "LC_MESSAGES", "LANG"};
  for (size_t i = 0; i < sizeof VARS / sizeof *VARS; i++) {
    const char *value = getenv(VARS[i]);
    if (value && value[0]) {
      return value;
    }
  }

  return "C";
}

static int register_reply(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_PKAGENT *agent = userdata;
  agent->call = sd_bus_slot_unref(agent->call);
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:PKAGENT] - polkitd refused the agent: %s\n",
              bus_err->message);
    if (agent->retries < REGISTER_RETRIES) {
      agent->retries++;
      agent->retry_at = now_ms() + 1000L * agent->retries;
    }

    return 0;
  }

  ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - registered for session %s @ tick %d\n",
            agent->session, ctui_tick_advance());
  agent->registered = 1;
  agent->retries = 0;

  return 0;
}

static void register_now(CTUI_WM_PKAGENT *agent) {
  agent->retry_at = 0;
  if (!agent->owner) {
    return;
  }

  agent->call = sd_bus_slot_unref(agent->call);
  if (sd_bus_call_method_async(
          agent->bus, &agent->call, agent->owner, PK_AUTHORITY_PATH,
          PK_AUTHORITY_IFACE, "RegisterAuthenticationAgent", register_reply,
          agent, "(sa{sv})ss", "unix-session", 1, "session-id", "s",
          agent->session, locale_name(), CTUI_WM_PKAGENT_PATH) < 0) {
    ctui_log(E_WRN, "[CTUI_WM:PKAGENT] - can't call polkitd's Authority\n");
  }
}

static void polkit_owner(CTUI_WM_PKAGENT *agent, const char *owner) {
  free(agent->owner);
  agent->owner = owner && owner[0] ? strdup(owner) : NULL;
  agent->registered = 0;
  agent->retries = 0;
  /* the old polkitd's authentications died with it */
  drop_all(agent, ERR_CANCELLED, "polkitd went away");
  register_now(agent);
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_PKAGENT *agent = userdata;
  agent->call = sd_bus_slot_unref(agent->call);
  const char *owner;

  if (!sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_read(msg, "s", &owner) >= 0) {
    polkit_owner(agent, owner);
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
      strcmp(name, PK_NAME) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - polkitd %s @ tick %d\n",
              owner[0] ? "appeared" : "gone", ctui_tick_advance());
    polkit_owner(userdata, owner);
  }

  return 0;
}

int ctui_wm_pkagent_start(CTUI_WM_PKAGENT *agent, sd_bus *bus,
                          CTUI_WM_PROMPTS *prompts) {
  *agent = (CTUI_WM_PKAGENT){
      .bus = bus, .prompts = prompts, .helper = CTUI_WM_PKAGENT_HELPER};
  const char *helper = getenv("CTUI_WM_POLKIT_HELPER");

  if (helper && helper[0]) {
    ctui_logf(E_WRN,
              "[CTUI_WM:PKAGENT] - CTUI_WM_POLKIT_HELPER: the helper "
              "is %s\n",
              helper);
    agent->helper = helper;
  }

  /* this process's session, or (a user service is in none) the user's
   * graphical one: what polkitd will find for us */
  char *session = NULL;
  if (ctui_wm_bus_login_session(bus, &session) < 0) {
    ctui_log(E_ERR, "[CTUI_WM:PKAGENT] - no login session to register for\n");
    return -1;
  }

  agent->session = session;
  int rc = sd_bus_add_object_vtable(bus, &agent->object, CTUI_WM_PKAGENT_PATH,
                                    AGENT_IFACE, AGENT_VTABLE, agent);

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &agent->owner_match,
                          "type='signal',sender='org.freedesktop.DBus',"
                          "interface='org.freedesktop.DBus',"
                          "member='NameOwnerChanged',arg0='" PK_NAME "'",
                          on_owner_changed, agent);
  }

  if (rc >= 0) {
    rc = sd_bus_call_method_async(bus, &agent->call, "org.freedesktop.DBus",
                                  "/org/freedesktop/DBus",
                                  "org.freedesktop.DBus", "GetNameOwner",
                                  owner_reply, agent, "s", PK_NAME);
  }

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:PKAGENT] - can't start: %s\n", strerror(-rc));
    ctui_wm_pkagent_stop(agent);
    return -1;
  }

  return 0;
}

void ctui_wm_pkagent_stop(CTUI_WM_PKAGENT *agent) {
  drop_all(agent, ERR_CANCELLED, "the agent is going");
  if (agent->registered && agent->owner) {
    sd_bus_call_method_async(agent->bus, NULL, agent->owner, PK_AUTHORITY_PATH,
                             PK_AUTHORITY_IFACE,
                             "UnregisterAuthenticationAgent", NULL, NULL,
                             "(sa{sv})s", "unix-session", 1, "session-id", "s",
                             agent->session, CTUI_WM_PKAGENT_PATH);
  }

  agent->object = sd_bus_slot_unref(agent->object);
  agent->owner_match = sd_bus_slot_unref(agent->owner_match);
  agent->call = sd_bus_slot_unref(agent->call);
  free(agent->owner);
  free(agent->session);
  *agent = (CTUI_WM_PKAGENT){0};
}

int ctui_wm_pkagent_prepare(CTUI_WM_PKAGENT *agent, struct pollfd *pfds,
                            int cap) {
  int count = 0;
  for (int i = 0; i < agent->req_count && count < cap; i++) {
    if (agent->reqs[i]->fd >= 0) {
      pfds[count++] =
          (struct pollfd){.fd = agent->reqs[i]->fd, .events = POLLIN};
    }
  }

  return count;
}

void ctui_wm_pkagent_dispatch(CTUI_WM_PKAGENT *agent, const struct pollfd *pfds,
                              int count) {
  for (int i = 0; i < count; i++) {
    if (!pfds[i].revents) {
      continue;
    }

    for (int j = 0; j < agent->req_count; j++) {
      if (agent->reqs[j]->fd == pfds[i].fd) {
        helper_read(agent->reqs[j]); /* nonblocking: a stale fd reads nothing */
        break;
      }
    }
  }
}

long ctui_wm_pkagent_next_ms(const CTUI_WM_PKAGENT *agent, long now) {
  if (!agent->retry_at) {
    return -1;
  }

  return agent->retry_at > now ? agent->retry_at - now : 0;
}

void ctui_wm_pkagent_tick(CTUI_WM_PKAGENT *agent, long now) {
  if (agent->retry_at && now >= agent->retry_at) {
    register_now(agent);
  }
}
