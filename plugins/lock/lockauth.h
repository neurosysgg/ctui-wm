#ifndef CTUI_WM_LOCKAUTH_H
#define CTUI_WM_LOCKAUTH_H

#include <stddef.h>
#include <sys/types.h>

/* The lock screen's password check: a child forked before the screen
 * locks (a fork later could fail when memory is short), which runs PAM
 * for the user, one attempt at a time. Parent and child talk over a
 * SOCK_SEQPACKET socketpair: the password goes one way, [ok byte][what
 * PAM said] comes back. Both sides wipe the password after use; the
 * child is not dumpable and dies with its parent. */

/* checks one attempt: 1 = right; msg gets what PAM said (may be "") */
typedef int (*CTUI_WM_LOCKAUTH_CHECK)(const char *service, const char *user,
                                      const char *password, char *msg,
                                      size_t cap);

typedef struct {
  pid_t pid;
  int fd;      /* the parent's end: poll it for the answer */
  int waiting; /* an attempt is out */
} CTUI_WM_LOCKAUTH;

/* PAM: pam_authenticate() for user through service, PAM's messages
 * (faillock's "account locked", ...) into msg */
int ctui_wm_lockauth_pam(const char *service, const char *user,
                         const char *password, char *msg, size_t cap);

/* 1 if /etc/pam.d (or /usr/lib/pam.d) has service: without it PAM
 * falls back to "other", which denies everything on most systems */
int ctui_wm_lockauth_service_ok(const char *service);

/* forks the checker (check NULL = ctui_wm_lockauth_pam): 0, or -1 */
int ctui_wm_lockauth_start(CTUI_WM_LOCKAUTH *lockauth, const char *service,
                           CTUI_WM_LOCKAUTH_CHECK check);
/* hands password to the checker: 0, or -1 (it's gone) */
int ctui_wm_lockauth_send(CTUI_WM_LOCKAUTH *lockauth, const char *password);
/* reads the answer once a->fd is readable: 1 and *ok/msg, or -1 if the
 * checker is gone (reaped; start it again) */
int ctui_wm_lockauth_read(CTUI_WM_LOCKAUTH *lockauth, int *ok, char *msg,
                          size_t cap);
/* ends the checker and reaps it */
void ctui_wm_lockauth_stop(CTUI_WM_LOCKAUTH *lockauth);

#endif
