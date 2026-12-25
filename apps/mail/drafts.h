#ifndef CTUI_WM_MAIL_DRAFTS_H
#define CTUI_WM_MAIL_DRAFTS_H

#include <stddef.h>

/* Mails being written, kept as they're typed (the compose screen saves a
 * few seconds after typing stops): one JSON file each in
 * $XDG_STATE_HOME/ctui-mail/drafts/ (0600), gone once the mail is sent or
 * thrown away. One left behind (a crash, a closed tab) is offered back at
 * the next compose. */

enum {
  CTUI_WM_MAIL_DRAFT_NEW,
  CTUI_WM_MAIL_DRAFT_REPLY,
  CTUI_WM_MAIL_DRAFT_FORWARD,
};

typedef struct {
  char account[64];                     /* the account's id ("account1") */
  char *to, *cc, *bcc, *subject, *body; /* never NULL once loaded */
  char *in_reply_to, *references;
  int kind;           /* CTUI_WM_MAIL_DRAFT_* */
  char orig_box[512]; /* a reply's or forward's message: where it is */
  unsigned orig_uid;
  long long saved; /* when (seconds since the epoch) */
} CTUI_WM_MAIL_UNSENT;

/* the drafts' folder (made if missing) into out: 0, or -1 */
int ctui_wm_mail_drafts_dir(char *out, size_t cap);
/* a new draft's file name in dir into out ("dir/TIME-PID-N.json") */
void ctui_wm_mail_draft_path(const char *dir, char *out, size_t cap);
/* `unsent` written to path (a temporary file renamed over it): 0, or -1 */
int ctui_wm_mail_draft_save(const char *path,
                            const CTUI_WM_MAIL_UNSENT *unsent);
/* path read into `unsent` (zeroed first): 0, or -1 */
int ctui_wm_mail_draft_load(const char *path, CTUI_WM_MAIL_UNSENT *unsent);
void ctui_wm_mail_draft_free(CTUI_WM_MAIL_UNSENT *unsent);
/* the drafts in dir: how many, the newest one's path into out ("" none) */
int ctui_wm_mail_drafts_newest(const char *dir, char *out, size_t cap);

#endif
