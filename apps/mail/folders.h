#ifndef CTUI_WM_MAIL_FOLDERS_H
#define CTUI_WM_MAIL_FOLDERS_H

#include "imap.h"

/* An account's folders from LIST (RFC 9051 7.3.1) with their special uses
 * (RFC 6154: \Sent, \Drafts, ...; a known name where the server doesn't
 * say), in the order the reader lists them: a tree, INBOX first, then
 * Drafts, Sent, Archive, Junk, Trash, the rest by name. Pure. */

enum {
  CTUI_WM_MAIL_F_INBOX = 1,
  CTUI_WM_MAIL_F_DRAFTS,
  CTUI_WM_MAIL_F_SENT,
  CTUI_WM_MAIL_F_ARCHIVE,
  CTUI_WM_MAIL_F_JUNK,
  CTUI_WM_MAIL_F_TRASH,
  CTUI_WM_MAIL_F_ALL,
  CTUI_WM_MAIL_F_FLAGGED,
  CTUI_WM_MAIL_F_OTHER, /* 0 in special; the rank of the rest */
};

typedef struct {
  char name[512];  /* as the server has it (modified UTF-7): what commands
                    * take */
  char label[256]; /* its last level as UTF-8 ("Inbox" for INBOX) */
  char delim;      /* the hierarchy's separator, 0 = flat */
  int depth;       /* levels above it */
  int special;     /* CTUI_WM_MAIL_F_*, 0 = none */
  int noselect;    /* \Noselect / \NonExistent: only a level of the tree */
  long long messages, unseen; /* -1: not known yet */
} CTUI_WM_MAIL_FOLDER;

/* a LIST response into `folder`: 1, or 0 if `resp` isn't one */
int ctui_wm_mail_folder_from(const CTUI_WM_IMAP_RESP *resp,
                             CTUI_WM_MAIL_FOLDER *folder);

/* folder[0..count) into the reader's order (above) */
void ctui_wm_mail_folders_sort(CTUI_WM_MAIL_FOLDER *folder, int count);

/* a mailbox name in IMAP's modified UTF-7 (RFC 3501 5.1.3: "Entw&APw-rfe")
 * as UTF-8 appended to out; a bad shift sequence is kept as it is */
void ctui_wm_mail_mutf7(const char *text, CTUI_BUF *out);

#endif
