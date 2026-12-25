#ifndef CTUI_WM_MAIL_MSG_H
#define CTUI_WM_MAIL_MSG_H

#include "imap.h"
#include "parts.h"

/* A message as the reader shows it, from a FETCH's data: its line in the
 * list (flags, ENVELOPE, INTERNALDATE, RFC822.SIZE) and, once opened, its
 * headers and parts (ENVELOPE, BODYSTRUCTURE). Pure. */

enum {
  CTUI_WM_MAIL_SEEN = 1,
  CTUI_WM_MAIL_ANSWERED = 2,
  CTUI_WM_MAIL_FLAGGED = 4,
  CTUI_WM_MAIL_DELETED = 8,
  CTUI_WM_MAIL_DRAFT = 16,
  CTUI_WM_MAIL_FORWARDED = 32, /* $Forwarded */
};

/* a FLAGS list's CTUI_WM_MAIL_* bits */
unsigned ctui_wm_mail_flags(const CTUI_WM_IMAP_VAL *list);

typedef struct {
  unsigned seq, uid;
  unsigned flags;
  long long date; /* the Date header's, else INTERNALDATE's; -1 none */
  long long size; /* -1 not known */
  char from[128]; /* the sender's name, else its address; UTF-8 */
  char to[128];   /* the first recipient's, the same way (+ "+N") */
  char subject[256];
} CTUI_WM_MAIL_SUMMARY;

/* a FETCH response's data list (seq: its number) into `summary`: 1 if it had a
 * UID and an ENVELOPE, else 0 */
int ctui_wm_mail_summary(long long seq, const CTUI_WM_IMAP_VAL *fetch,
                         CTUI_WM_MAIL_SUMMARY *summary);

/* an ENVELOPE address list ((name adl mailbox host) ...) appended to out,
 * ", " between: "Name <a@b>" (names_only: the name, else the address);
 * group markers left out. How many addresses. */
int ctui_wm_mail_addresses(const CTUI_WM_IMAP_VAL *list, int names_only,
                           CTUI_BUF *out);

typedef struct {
  unsigned uid;
  char *from, *to, *cc, *reply_to, *subject; /* UTF-8, "" when none */
  char *message_id;                          /* as sent, "" when none */
  long long date;                            /* -1 none */
  CTUI_WM_MAIL_PARTS parts;
} CTUI_WM_MAIL_HEAD;

/* a FETCH's data list with UID, ENVELOPE and BODYSTRUCTURE into h: 0, or
 * -1 if one is missing (h empty) */
int ctui_wm_mail_head(const CTUI_WM_IMAP_VAL *fetch, CTUI_WM_MAIL_HEAD *h);
void ctui_wm_mail_head_free(CTUI_WM_MAIL_HEAD *h);

/* size (bytes) as "340 B", "12 kB", "1.2 MB" */
void ctui_wm_mail_size(long long size, char *out, size_t cap);

#endif
