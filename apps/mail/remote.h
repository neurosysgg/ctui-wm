#ifndef CTUI_WM_MAIL_REMOTE_H
#define CTUI_WM_MAIL_REMOTE_H

#include <stddef.h>

/* Remote content in mails (PLAN.md "Next": the web view brought to
 * ctui-mail; the user's choice, Thunderbird's way): a mail's pictures and
 * style sheets on the web are not fetched -- a sender learns from them
 * when, where and whether the mail was read -- until the reader says so,
 * for that mail or always for its sender. The senders said yes to, one
 * address a line (lower case), in $XDG_STATE_HOME/ctui-mail/remote
 * (0600). Pure but for the file. */

typedef struct {
  char **a; /* addresses, lower case */
  int n, cap;
  char path[4096]; /* "" none: kept in memory only */
} CTUI_WM_MAIL_REMOTE;

/* the file's path into out: 0, or -1 (no $HOME) */
int ctui_wm_mail_remote_path(char *out, size_t cap);
/* `remote` read from path (NULL: none, in memory only; a missing file: none
 * yet): 0, or -1 without memory */
int ctui_wm_mail_remote_load(CTUI_WM_MAIL_REMOTE *remote, const char *path);
void ctui_wm_mail_remote_free(CTUI_WM_MAIL_REMOTE *remote);
/* from's first address (a header as msg.h makes it: "Name <a@b>, ...",
 * or bare "a@b") in lower case into out: 0, or -1 if it has none */
int ctui_wm_mail_remote_addr(const char *from, char *out, size_t cap);
/* 1 if from's sender is one said yes to */
int ctui_wm_mail_remote_has(const CTUI_WM_MAIL_REMOTE *remote,
                            const char *from);
/* from's sender said yes to, the file written: 0, or -1 (no address in
 * it, no memory, the file not written) */
int ctui_wm_mail_remote_add(CTUI_WM_MAIL_REMOTE *remote, const char *from);

#endif
