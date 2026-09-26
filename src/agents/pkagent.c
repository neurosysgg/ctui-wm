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

void ctui_wm_pkagent_unescape(char *s) {
  char *out = s;
  while (*s) {
    if (*s != '\\') {
      *out++ = *s++;
      continue;
    }
    s++;
    if (*s >= '0' && *s <= '7') {
      int v = 0;
      for (int i = 0; i < 3 && *s >= '0' && *s <= '7'; i++) {
        v = v * 8 + (*s++ - '0');
      }
      *out++ = (char)v;
      continue;
    }
    switch (*s) {
    case '\0': /* a lone trailing backslash: g_strcompress() stops too */
      *out = '\0';
      return;
    case 'b': *out++ = '\b'; break;
    case 'f': *out++ = '\f'; break;
    case 'n': *out++ = '\n'; break;
    case 'r': *out++ = '\r'; break;
    case 't': *out++ = '\t'; break;
    case 'v': *out++ = '\v'; break;
    default: *out++ = *s; break; /* \\ \" and anything else: itself */
    }
    s++;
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
    size_t n = strlen(KINDS[i].prefix);
    if (strncmp(line, KINDS[i].prefix, n) == 0) {
      *text = line + n;
      return KINDS[i].kind;
    }
  }
  *text = line;
  return CTUI_WM_PK_UNKNOWN;
}

int ctui_wm_pkagent_pick(const uint32_t *uids, int n, uint32_t self) {
  for (int i = 0; i < n; i++) {
    if (uids[i] == self) {
      return i;
    }
  }
  return n > 0 ? 0 : -1;
}

void ctui_wm_pkagent_label(const char *question, char *out, size_t cap) {
  while (isspace((unsigned char)*question)) {
    question++;
  }
  size_t n = strlen(question);
  while (n && (isspace((unsigned char)question[n - 1]) ||
               question[n - 1] == ':')) {
    n--;
  }
  if (!n) {
    snprintf(out, cap, "Password");
    return;
  }
  snprintf(out, cap, "%.*s", (int)n, question);
}

void ctui_wm_pkagent_plan(const char *message, const char *action,
                          const char *program, const char *user,
                          int other_user, CTUI_WM_PKAGENT_ASK *out) {
  *out = (CTUI_WM_PKAGENT_ASK){0};
  snprintf(out->title, sizeof out->title, "Authentication required");
  snprintf(out->accept, sizeof out->accept, "Authenticate");
  /* the message can quote the caller too (pkexec's "$(program)") */
  char safe_msg[400];
  int n = snprintf(out->text, sizeof out->text, "%s\n",
                   message && message[0]
                       ? ctui_wm_prompt_untrusted(message, 360, safe_msg,
                                                  sizeof safe_msg)
                       : "Something needs your password to go on.");
  size_t at = n < 0 ? 0 : (size_t)n < sizeof out->text ? (size_t)n
                                                         : sizeof out->text;
  /* the facts before the program: its command line is the caller's
   * choice (pkexec's arguments), so one line, short, and last */
  if (action && action[0] && at < sizeof out->text) {
    n = snprintf(out->text + at, sizeof out->text - at, "\nAction: %s",
                 action);
    at += n < 0 ? 0 : (size_t)n;
  }
  if (other_user && at < sizeof out->text) {
    n = snprintf(out->text + at, sizeof out->text - at,
                 "\nThe password asked for is %s's.", user ? user : "?");
    at += n < 0 ? 0 : (size_t)n;
  }
  if (program && program[0] && at < sizeof out->text) {
    char safe[200];
    n = snprintf(out->text + at, sizeof out->text - at, "\nAsked by: %s",
                 ctui_wm_prompt_untrusted(program, 160, safe, sizeof safe));
    at += n < 0 ? 0 : (size_t)n;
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
  int fd;     /* the helper connection of this try, -1 = none */
  char buf[4096];
  size_t len;
  int asking;   /* a PAM question waits for the user */
  int answered; /* this try got an answer (so a failure was a wrong one) */
  int stuck;    /* a try failed on its own: "Try again" starts another */
  char error[256]; /* PAM's last error message in this try */
};

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static int from_polkit(const CTUI_WM_PKAGENT *a, sd_bus_message *m) {
  const char *sender = sd_bus_message_get_sender(m);
  return a->owner && sender && strcmp(sender, a->owner) == 0;
}

static CTUI_WM_PKAGENT_REQ *req_of_prompt(CTUI_WM_PKAGENT *a, unsigned id) {
  for (int i = 0; i < a->req_count; i++) {
    if (a->reqs[i]->prompt == id) {
      return a->reqs[i];
    }
  }
  return NULL;
}

static void helper_close(CTUI_WM_PKAGENT_REQ *r) {
  if (r->fd >= 0) {
    close(r->fd);
    r->fd = -1;
  }
  explicit_bzero(r->buf, sizeof r->buf);
  r->len = 0;
  r->asking = 0;
}

/* ends r: error is BeginAuthentication's answer (NULL: a plain return --
 * polkitd has heard from the helper whether it worked) */
static void req_drop(CTUI_WM_PKAGENT_REQ *r, const char *error,
                     const char *why) {
  CTUI_WM_PKAGENT *a = r->a;
  if (r->call) {
    if (error) {
      sd_bus_reply_method_errorf(r->call, error, "%s", why);
    } else {
      sd_bus_reply_method_return(r->call, "");
    }
  }
  for (int i = 0; i < a->req_count; i++) {
    if (a->reqs[i] == r) {
      memmove(&a->reqs[i], &a->reqs[i + 1],
              sizeof *a->reqs * (size_t)(a->req_count - i - 1));
      a->req_count--;
      break;
    }
  }
  helper_close(r);
  if (r->prompt) {
    ctui_wm_prompts_remove(a->prompts, r->prompt);
  }
  sd_bus_message_unref(r->call);
  free(r->cookie);
  free(r->text);
  free(r);
}

static void drop_all(CTUI_WM_PKAGENT *a, const char *error, const char *why) {
  while (a->req_count) {
    req_drop(a->reqs[0], error, why);
  }
}

/* no helper to talk to: the prompt says why and offers another try */
static void req_stuck(CTUI_WM_PKAGENT_REQ *r, const char *why) {
  CTUI_WM_PROMPTS *p = r->a->prompts;
  helper_close(r);
  r->stuck = 1;
  ctui_wm_prompts_clear_fields(p, r->prompt);
  ctui_wm_prompts_set_error(p, r->prompt, why);
  ctui_wm_prompts_set_accept(p, r->prompt, "Try again");
  ctui_wm_prompts_set_busy(p, r->prompt, 0);
  ctui_wm_prompts_new_round(p, r->prompt);
}

static int send_all(int fd, const char *s, size_t n) {
  while (n) {
    ssize_t w = send(fd, s, n, MSG_NOSIGNAL);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w <= 0) {
      return -1;
    }
    s += w;
    n -= (size_t)w;
  }
  return 0;
}

/* a new try: a helper connection, told who and which cookie */
static void helper_start(CTUI_WM_PKAGENT_REQ *r) {
  helper_close(r);
  r->answered = 0;
  r->error[0] = '\0';
  r->stuck = 0;
  ctui_wm_prompts_set_busy(r->a->prompts, r->prompt, 1);
  struct sockaddr_un sa = {.sun_family = AF_UNIX};
  snprintf(sa.sun_path, sizeof sa.sun_path, "%s", r->a->helper);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0 || connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
    char why[160];
    snprintf(why, sizeof why, "No polkit helper: %s.",
             strerror(errno));
    ctui_logf(E_WRN, "[CTUI_WM:PKAGENT] - %s: %s\n", r->a->helper,
              strerror(errno));
    if (fd >= 0) {
      close(fd);
    }
    req_stuck(r, why);
    return;
  }
  char hello[64 + 256];
  int n = snprintf(hello, sizeof hello, "%s\n%s\n", r->user, r->cookie);
  if (n < 0 || (size_t)n >= sizeof hello ||
      send_all(fd, hello, (size_t)n) < 0) {
    close(fd);
    req_stuck(r, "polkit's helper hung up.");
    return;
  }
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  r->fd = fd;
}

/* the try is over without SUCCESS */
static void try_failed(CTUI_WM_PKAGENT_REQ *r) {
  CTUI_WM_PROMPTS *p = r->a->prompts;
  if (!r->answered) { /* not the user's doing: don't loop on it */
    ctui_logf(E_WRN, "[CTUI_WM:PKAGENT] - the helper failed: %s\n",
              r->error[0] ? r->error : "(no reason)");
    req_stuck(r, r->error[0] ? r->error : "Authentication failed.");
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - authentication failed @ tick %d\n",
            ctui_tick_advance());
  char error[256];
  snprintf(error, sizeof error, "%s",
           r->error[0] ? r->error : "That didn't work. Try again.");
  helper_start(r); /* clears r->error */
  if (r->fd >= 0) {
    ctui_wm_prompts_set_error(p, r->prompt, error);
  }
}

/* one line from the helper; 1 if r is gone or on another try */
static int helper_line(CTUI_WM_PKAGENT_REQ *r, char *line) {
  CTUI_WM_PROMPTS *p = r->a->prompts;
  const char *text;
  CTUI_WM_PK_LINE kind = ctui_wm_pkagent_line(line, &text);
  switch (kind) {
  case CTUI_WM_PK_ECHO_OFF:
  case CTUI_WM_PK_ECHO_ON: {
    char label[128];
    ctui_wm_pkagent_label(text, label, sizeof label);
    ctui_wm_prompts_clear_fields(p, r->prompt);
    ctui_wm_prompts_field(p, r->prompt, label, NULL,
                          kind == CTUI_WM_PK_ECHO_OFF);
    ctui_wm_prompts_set_busy(p, r->prompt, 0);
    ctui_wm_prompts_new_round(p, r->prompt);
    r->asking = 1;
    return 0;
  }
  case CTUI_WM_PK_ERROR:
    snprintf(r->error, sizeof r->error, "%s", text);
    ctui_wm_prompts_set_error(p, r->prompt, text);
    return 0;
  case CTUI_WM_PK_INFO: {
    size_t n = strlen(r->text) + strlen(text) + 3;
    char *full = malloc(n);
    snprintf(full, n, "%s\n\n%s", r->text, text);
    ctui_wm_prompts_set_text(p, r->prompt, full);
    free(full);
    return 0;
  }
  case CTUI_WM_PK_SUCCESS:
    ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - authenticated as %s @ tick %d\n",
              r->user, ctui_tick_advance());
    req_drop(r, NULL, NULL);
    return 1;
  case CTUI_WM_PK_FAILURE:
    try_failed(r);
    return 1;
  case CTUI_WM_PK_UNKNOWN:
    break;
  }
  ctui_logf(E_WRN, "[CTUI_WM:PKAGENT] - unknown line from the helper\n");
  snprintf(r->error, sizeof r->error, "polkit's helper said something odd.");
  r->answered = 0;
  try_failed(r);
  return 1;
}

static void helper_read(CTUI_WM_PKAGENT_REQ *r) {
  for (;;) {
    ssize_t n = read(r->fd, r->buf + r->len, sizeof r->buf - 1 - r->len);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return;
    }
    if (n <= 0) { /* closed without a verdict */
      try_failed(r);
      return;
    }
    r->len += (size_t)n;
    r->buf[r->len] = '\0';
    char *nl;
    while ((nl = memchr(r->buf, '\n', r->len))) {
      *nl = '\0';
      size_t used = (size_t)(nl - r->buf) + 1;
      char line[sizeof r->buf];
      memcpy(line, r->buf, used);
      memmove(r->buf, r->buf + used, r->len - used);
      r->len -= used;
      if (helper_line(r, line)) {
        return;
      }
    }
    if (r->len == sizeof r->buf - 1) {
      snprintf(r->error, sizeof r->error, "polkit's helper said too much.");
      r->answered = 0;
      try_failed(r);
      return;
    }
  }
}

static void on_answer(CTUI_WM_PROMPTS *p, unsigned id,
                      const char *const *values, void *userdata) {
  CTUI_WM_PKAGENT *a = userdata;
  CTUI_WM_PKAGENT_REQ *r = req_of_prompt(a, id);
  if (!r) {
    ctui_wm_prompts_remove(p, id);
    return;
  }
  if (!values) {
    ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - cancelled by the user @ tick %d\n",
              ctui_tick_advance());
    req_drop(r, ERR_CANCELLED, "cancelled by the user");
    return;
  }
  if (r->stuck) {
    ctui_wm_prompts_set_accept(p, id, "Authenticate");
    ctui_wm_prompts_set_error(p, id, NULL);
    helper_start(r);
    return;
  }
  if (r->fd < 0 || !r->asking) {
    return;
  }
  const char *error = strchr(values[0], '\n') ? "It can't have a line break."
                      : strlen(values[0]) > MAX_ANSWER ? "That's too long."
                                                       : NULL;
  if (error) {
    ctui_wm_prompts_set_error(p, id, error);
    ctui_wm_prompts_new_round(p, id);
    return;
  }
  char line[MAX_ANSWER + 2];
  size_t n = strlen(values[0]);
  memcpy(line, values[0], n);
  line[n++] = '\n';
  int rc = send_all(r->fd, line, n);
  explicit_bzero(line, sizeof line);
  r->asking = 0;
  r->answered = 1;
  r->error[0] = '\0';
  ctui_wm_prompts_set_error(p, id, NULL);
  ctui_wm_prompts_set_busy(p, id, 1);
  if (rc < 0) { /* it's gone: its EOF comes next, or call it now */
    try_failed(r);
  }
}

/* the asking process as words: "name (pid N)", from /proc */
static void program_of(const char *pid, char *out, size_t cap) {
  out[0] = '\0';
  char path[64], comm[64] = "";
  if (!pid || !pid[0] || strspn(pid, "0123456789") != strlen(pid)) {
    return;
  }
  snprintf(path, sizeof path, "/proc/%s/comm", pid);
  FILE *f = fopen(path, "r");
  if (f) {
    if (fgets(comm, sizeof comm, f)) {
      comm[strcspn(comm, "\n")] = '\0';
    }
    fclose(f);
  }
  if (comm[0]) {
    snprintf(out, cap, "%s (pid %s)", comm, pid);
  } else {
    snprintf(out, cap, "pid %s", pid);
  }
}

/* identities a(sa{sv}): the unix users' uids, up to cap */
static int read_identities(sd_bus_message *m, uint32_t *uids, int cap) {
  int n = 0;
  if (sd_bus_message_enter_container(m, 'a', "(sa{sv})") < 0) {
    return -1;
  }
  while (sd_bus_message_enter_container(m, 'r', "sa{sv}") > 0) {
    const char *kind;
    if (sd_bus_message_read(m, "s", &kind) < 0 ||
        sd_bus_message_enter_container(m, 'a', "{sv}") < 0) {
      return -1;
    }
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
      const char *key;
      uint32_t uid;
      if (sd_bus_message_read(m, "s", &key) < 0) {
        return -1;
      }
      if (strcmp(kind, "unix-user") == 0 && strcmp(key, "uid") == 0 &&
          sd_bus_message_read(m, "v", "u", &uid) >= 0) {
        if (n < cap) {
          uids[n++] = uid;
        }
      } else if (sd_bus_message_skip(m, "v") < 0) {
        return -1;
      }
      sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    sd_bus_message_exit_container(m);
  }
  sd_bus_message_exit_container(m);
  return n;
}

static int method_begin(sd_bus_message *m, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CTUI_WM_PKAGENT *a = userdata;
  if (!from_polkit(a, m)) {
    return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only polkitd asks");
  }
  const char *action, *message, *icon, *cookie;
  const char *command = NULL, *pid = NULL;
  int r = sd_bus_message_read(m, "sss", &action, &message, &icon);
  if (r < 0 || (r = sd_bus_message_enter_container(m, 'a', "{ss}")) < 0) {
    return r;
  }
  const char *key, *value;
  while ((r = sd_bus_message_read(m, "{ss}", &key, &value)) > 0) {
    if (strcmp(key, "command_line") == 0) { /* pkexec's */
      command = value;
    } else if (strcmp(key, "polkit.subject-pid") == 0) {
      pid = value;
    }
  }
  if (r < 0 || (r = sd_bus_message_exit_container(m)) < 0 ||
      (r = sd_bus_message_read(m, "s", &cookie)) < 0) {
    return r;
  }
  uint32_t uids[32];
  int n = read_identities(m, uids, 32);
  int pick = ctui_wm_pkagent_pick(uids, n < 0 ? 0 : n, (uint32_t)getuid());
  char user[64] = "";
  if (pick >= 0) {
    struct passwd pw, *res = NULL;
    char pwbuf[1024];
    if (getpwuid_r(uids[pick], &pw, pwbuf, sizeof pwbuf, &res) == 0 && res) {
      snprintf(user, sizeof user, "%s", pw.pw_name);
    }
  }
  ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - %s asked, as %s @ tick %d\n", action,
            user[0] ? user : "?", ctui_tick_advance());
  if (!user[0]) {
    return sd_bus_reply_method_errorf(m, ERR_FAILED,
                                      "no user to authenticate as");
  }
  if (a->req_count >= CTUI_WM_PKAGENT_MAX) {
    return sd_bus_reply_method_errorf(m, ERR_FAILED,
                                      "too many authentications at once");
  }

  char program[160];
  if (command) {
    snprintf(program, sizeof program, "%s", command);
  } else {
    program_of(pid, program, sizeof program);
  }
  CTUI_WM_PKAGENT_ASK ask;
  ctui_wm_pkagent_plan(message, action, program, user,
                       uids[pick] != (uint32_t)getuid(), &ask);
  CTUI_WM_PKAGENT_REQ *q = calloc(1, sizeof *q);
  *q = (CTUI_WM_PKAGENT_REQ){.a = a,
                             .call = sd_bus_message_ref(m),
                             .cookie = strdup(cookie),
                             .text = strdup(ask.text),
                             .fd = -1};
  snprintf(q->user, sizeof q->user, "%s", user);
  a->reqs[a->req_count++] = q;
  q->prompt = ctui_wm_prompts_add(a->prompts, ask.title, ask.text,
                                  ask.accept, on_answer, a);
  helper_start(q);
  return 1;
}

/* polkitd gave up (the asker went away, it timed out): no more asking */
static int method_cancel(sd_bus_message *m, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CTUI_WM_PKAGENT *a = userdata;
  if (!from_polkit(a, m)) {
    return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_ACCESS_DENIED,
                                      "only polkitd asks");
  }
  const char *cookie;
  int r = sd_bus_message_read(m, "s", &cookie);
  if (r < 0) {
    return r;
  }
  for (int i = 0; i < a->req_count; i++) {
    if (strcmp(a->reqs[i]->cookie, cookie) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - polkitd cancelled @ tick %d\n",
                ctui_tick_advance());
      req_drop(a->reqs[i], ERR_CANCELLED, "cancelled by polkitd");
      break;
    }
  }
  return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable AGENT_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("BeginAuthentication", "sssa{ss}sa(sa{sv})", "",
                  method_begin, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("CancelAuthentication", "s", "", method_cancel,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};

/* --- registration --- */

static const char *locale_name(void) {
  static const char *const VARS[] = {"LC_ALL", "LC_MESSAGES", "LANG"};
  for (size_t i = 0; i < sizeof VARS / sizeof *VARS; i++) {
    const char *v = getenv(VARS[i]);
    if (v && v[0]) {
      return v;
    }
  }
  return "C";
}

static int register_reply(sd_bus_message *m, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_PKAGENT *a = userdata;
  a->call = sd_bus_slot_unref(a->call);
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:PKAGENT] - polkitd refused the agent: %s\n",
              e->message);
    if (a->retries < REGISTER_RETRIES) {
      a->retries++;
      a->retry_at = now_ms() + 1000L * a->retries;
    }
    return 0;
  }
  ctui_logf(E_INF,
            "[CTUI_WM:PKAGENT] - registered for session %s @ tick %d\n",
            a->session, ctui_tick_advance());
  a->registered = 1;
  a->retries = 0;
  return 0;
}

static void register_now(CTUI_WM_PKAGENT *a) {
  a->retry_at = 0;
  if (!a->owner) {
    return;
  }
  a->call = sd_bus_slot_unref(a->call);
  if (sd_bus_call_method_async(
          a->bus, &a->call, a->owner, PK_AUTHORITY_PATH, PK_AUTHORITY_IFACE,
          "RegisterAuthenticationAgent", register_reply, a, "(sa{sv})ss",
          "unix-session", 1, "session-id", "s", a->session, locale_name(),
          CTUI_WM_PKAGENT_PATH) < 0) {
    ctui_log(E_WRN, "[CTUI_WM:PKAGENT] - can't call polkitd's Authority\n");
  }
}

static void polkit_owner(CTUI_WM_PKAGENT *a, const char *owner) {
  free(a->owner);
  a->owner = owner && owner[0] ? strdup(owner) : NULL;
  a->registered = 0;
  a->retries = 0;
  /* the old polkitd's authentications died with it */
  drop_all(a, ERR_CANCELLED, "polkitd went away");
  register_now(a);
}

static int owner_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_PKAGENT *a = userdata;
  a->call = sd_bus_slot_unref(a->call);
  const char *owner;
  if (!sd_bus_message_is_method_error(m, NULL) &&
      sd_bus_message_read(m, "s", &owner) >= 0) {
    polkit_owner(a, owner);
  }
  return 0;
}

static int on_owner_changed(sd_bus_message *m, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  const char *name, *old, *owner;
  if (sd_bus_message_read(m, "sss", &name, &old, &owner) >= 0 &&
      strcmp(name, PK_NAME) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:PKAGENT] - polkitd %s @ tick %d\n",
              owner[0] ? "appeared" : "gone", ctui_tick_advance());
    polkit_owner(userdata, owner);
  }
  return 0;
}

int ctui_wm_pkagent_start(CTUI_WM_PKAGENT *a, sd_bus *bus,
                          CTUI_WM_PROMPTS *prompts) {
  *a = (CTUI_WM_PKAGENT){.bus = bus, .prompts = prompts,
                         .helper = CTUI_WM_PKAGENT_HELPER};
  const char *helper = getenv("CTUI_WM_POLKIT_HELPER");
  if (helper && helper[0]) {
    ctui_logf(E_WRN, "[CTUI_WM:PKAGENT] - CTUI_WM_POLKIT_HELPER: the helper "
                     "is %s\n", helper);
    a->helper = helper;
  }
  /* this process's session, or (a user service is in none) the user's
   * graphical one: what polkitd will find for us */
  char *session = NULL;
  if (ctui_wm_bus_login_session(bus, &session) < 0) {
    ctui_log(E_ERR, "[CTUI_WM:PKAGENT] - no login session to register for\n");
    return -1;
  }
  a->session = session;
  int r = sd_bus_add_object_vtable(bus, &a->object, CTUI_WM_PKAGENT_PATH,
                                   AGENT_IFACE, AGENT_VTABLE, a);
  if (r >= 0) {
    r = sd_bus_add_match(bus, &a->owner_match,
                         "type='signal',sender='org.freedesktop.DBus',"
                         "interface='org.freedesktop.DBus',"
                         "member='NameOwnerChanged',arg0='" PK_NAME "'",
                         on_owner_changed, a);
  }
  if (r >= 0) {
    r = sd_bus_call_method_async(bus, &a->call, "org.freedesktop.DBus",
                                 "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "GetNameOwner",
                                 owner_reply, a, "s", PK_NAME);
  }
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:PKAGENT] - can't start: %s\n", strerror(-r));
    ctui_wm_pkagent_stop(a);
    return -1;
  }
  return 0;
}

void ctui_wm_pkagent_stop(CTUI_WM_PKAGENT *a) {
  drop_all(a, ERR_CANCELLED, "the agent is going");
  if (a->registered && a->owner) {
    sd_bus_call_method_async(a->bus, NULL, a->owner, PK_AUTHORITY_PATH,
                             PK_AUTHORITY_IFACE,
                             "UnregisterAuthenticationAgent", NULL, NULL,
                             "(sa{sv})s", "unix-session", 1, "session-id",
                             "s", a->session, CTUI_WM_PKAGENT_PATH);
  }
  a->object = sd_bus_slot_unref(a->object);
  a->owner_match = sd_bus_slot_unref(a->owner_match);
  a->call = sd_bus_slot_unref(a->call);
  free(a->owner);
  free(a->session);
  *a = (CTUI_WM_PKAGENT){0};
}

int ctui_wm_pkagent_prepare(CTUI_WM_PKAGENT *a, struct pollfd *pfds,
                            int cap) {
  int n = 0;
  for (int i = 0; i < a->req_count && n < cap; i++) {
    if (a->reqs[i]->fd >= 0) {
      pfds[n++] = (struct pollfd){.fd = a->reqs[i]->fd, .events = POLLIN};
    }
  }
  return n;
}

void ctui_wm_pkagent_dispatch(CTUI_WM_PKAGENT *a, const struct pollfd *pfds,
                              int n) {
  for (int i = 0; i < n; i++) {
    if (!pfds[i].revents) {
      continue;
    }
    for (int j = 0; j < a->req_count; j++) {
      if (a->reqs[j]->fd == pfds[i].fd) {
        helper_read(a->reqs[j]); /* nonblocking: a stale fd reads nothing */
        break;
      }
    }
  }
}

long ctui_wm_pkagent_next_ms(const CTUI_WM_PKAGENT *a, long now) {
  if (!a->retry_at) {
    return -1;
  }
  return a->retry_at > now ? a->retry_at - now : 0;
}

void ctui_wm_pkagent_tick(CTUI_WM_PKAGENT *a, long now) {
  if (a->retry_at && now >= a->retry_at) {
    register_now(a);
  }
}
