/* explicit_bzero(), prctl flags: not C11 */
#define _GNU_SOURCE

#include "lockauth.h"

#include "base/libc.h"
#include "base/spawn.h"

#include "ctui.h"

#include <errno.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

/* the longest password and PAM message that cross the socket */
#define PASS_MAX 256
#define MSG_MAX 256

typedef struct {
  const char *password;
  char *msg;
  size_t cap;
} CONV;

static int conv(int n, const struct pam_message **msgs,
                struct pam_response **out, void *data) {
  CONV *c = data;
  struct pam_response *res = calloc((size_t)n, sizeof *res);
  if (!res) {
    return PAM_BUF_ERR;
  }
  for (int i = 0; i < n; i++) {
    switch (msgs[i]->msg_style) {
    case PAM_PROMPT_ECHO_OFF:
    case PAM_PROMPT_ECHO_ON:
      res[i].resp = strdup(c->password);
      if (!res[i].resp) {
        for (int k = 0; k < i; k++) {
          if (res[k].resp) {
            explicit_bzero(res[k].resp, strlen(res[k].resp));
            free(res[k].resp);
          }
        }
        free(res);
        return PAM_BUF_ERR;
      }
      break;
    case PAM_ERROR_MSG:
    case PAM_TEXT_INFO:
      /* the last one said is what's shown (faillock speaks up once) */
      if (msgs[i]->msg && *msgs[i]->msg) {
        snprintf(c->msg, c->cap, "%s", msgs[i]->msg);
      }
      break;
    }
  }
  *out = res;
  return PAM_SUCCESS;
}

int ctui_wm_lockauth_pam(const char *service, const char *user,
                         const char *password, char *msg, size_t cap) {
  CONV c = {password, msg, cap};
  struct pam_conv pc = {conv, &c};
  pam_handle_t *h = NULL;
  msg[0] = '\0';
  int rc = pam_start(service, user, &pc, &h);
  if (rc == PAM_SUCCESS) {
    rc = pam_authenticate(h, 0);
    if (rc == PAM_SUCCESS) {
      pam_setcred(h, PAM_REFRESH_CRED);
    } else if (!msg[0] && rc != PAM_AUTH_ERR) {
      snprintf(msg, cap, "%s", pam_strerror(h, rc));
    }
  }
  pam_end(h, rc);
  return rc == PAM_SUCCESS;
}

int ctui_wm_lockauth_service_ok(const char *service) {
  static const char *const DIRS[] = {"/etc/pam.d", "/usr/lib/pam.d"};
  for (size_t i = 0; i < sizeof DIRS / sizeof *DIRS; i++) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", DIRS[i], service);
    if (access(path, R_OK) == 0) {
      return 1;
    }
  }
  return 0;
}

typedef struct {
  const char *service;
  CTUI_WM_LOCKAUTH_CHECK check;
} CHECKER;

/* the checker: passwords in on fd 3, verdicts out */
static int checker(void *arg) {
  const CHECKER *c = arg;
  const char *service = c->service;
  CTUI_WM_LOCKAUTH_CHECK check = c->check;
  int fd = 3;
  prctl(PR_SET_DUMPABLE, 0);
  /* fixed and mlock()ed: a typed password never reaches swap */
  static char password[PASS_MAX + 1];
  static char reply[1 + MSG_MAX];
  mlock(password, sizeof password);
  /* who we run as, not $USER or the login name (no tty here) */
  struct passwd *pw = getpwuid(getuid());
  const char *user = pw ? pw->pw_name : NULL;
  for (;;) {
    ssize_t n = recv(fd, password, PASS_MAX, 0);
    if (n <= 0) {
      if (n < 0 && errno == EINTR) {
        continue;
      }
      break;
    }
    password[n] = '\0';
    reply[0] =
        (char)check(service, user ? user : "", password, reply + 1, MSG_MAX);
    explicit_bzero(password, sizeof password);
    if (send(fd, reply, 1 + strlen(reply + 1), 0) < 0) {
      break;
    }
  }
  explicit_bzero(password, sizeof password);
  _exit(0);
}

int ctui_wm_lockauth_start(CTUI_WM_LOCKAUTH *a, const char *service,
                           CTUI_WM_LOCKAUTH_CHECK check) {
  int sv[2];
  *a = (CTUI_WM_LOCKAUTH){.pid = -1, .fd = -1};
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:LOCK] - socketpair: %s\n", strerror(errno));
    return -1;
  }
  CHECKER c = {service, check ? check : ctui_wm_lockauth_pam};
  /* nothing inherited but stdio and our socket, its fd 3 (not the ready
   * fd, not the log) */
  CTUI_WM_SPAWN s = {.fn = checker,
                     .arg = &c,
                     .in = CTUI_WM_SPAWN_INHERIT,
                     .out = CTUI_WM_SPAWN_INHERIT,
                     .err = CTUI_WM_SPAWN_INHERIT,
                     .pass_fd = sv[1],
                     .flags = CTUI_WM_SPAWN_TIED};
  CTUI_WM_PROC p;
  int rc = ctui_wm_spawn(&s, &p);
  close(sv[1]);
  if (rc != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:LOCK] - can't fork the checker: %s\n",
              strerror(errno));
    close(sv[0]);
    return -1;
  }
  pid_t pid = p.pid;
  a->pid = pid;
  a->fd = sv[0];
  ctui_logf(E_INF, "[CTUI_WM:LOCK] - checker %d for PAM service %s @ tick %d\n",
            (int)pid, service, ctui_tick_advance());
  return 0;
}

int ctui_wm_lockauth_send(CTUI_WM_LOCKAUTH *a, const char *password) {
  size_t len = strlen(password);
  if (a->fd < 0) {
    return -1;
  }
  if (len > PASS_MAX) {
    len = PASS_MAX;
  }
  if (send(a->fd, password, len, MSG_NOSIGNAL) < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:LOCK] - the checker is gone: %s\n",
              strerror(errno));
    return -1;
  }
  a->waiting = 1;
  return 0;
}

int ctui_wm_lockauth_read(CTUI_WM_LOCKAUTH *a, int *ok, char *msg, size_t cap) {
  char reply[1 + MSG_MAX + 1];
  ssize_t n;
  do {
    n = recv(a->fd, reply, sizeof reply - 1, 0);
  } while (n < 0 && errno == EINTR);
  if (n <= 0) {
    ctui_log(E_ERR, "[CTUI_WM:LOCK] - the checker went away\n");
    ctui_wm_lockauth_stop(a);
    return -1;
  }
  reply[n] = '\0';
  a->waiting = 0;
  *ok = reply[0] == 1;
  snprintf(msg, cap, "%s", reply + 1);
  ctui_logf(E_INF, "[CTUI_WM:LOCK] - attempt %s%s%s @ tick %d\n",
            *ok ? "right" : "wrong", msg[0] ? ": " : "", msg,
            ctui_tick_advance());
  return 1;
}

void ctui_wm_lockauth_stop(CTUI_WM_LOCKAUTH *a) {
  if (a->fd >= 0) {
    close(a->fd); /* the child's recv() sees the end and exits */
  }
  if (a->pid > 0) {
    int status;
    while (waitpid(a->pid, &status, 0) < 0 && errno == EINTR) {
    }
  }
  *a = (CTUI_WM_LOCKAUTH){.pid = -1, .fd = -1};
}
