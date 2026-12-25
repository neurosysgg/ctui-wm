#ifndef CTUI_WM_MAIL_HCACHE_H
#define CTUI_WM_MAIL_HCACHE_H

#include "accounts.h"
#include "folders.h"
#include "msg.h"

/* ctui-mail's header cache (PLAN.md "ctui-mail", b2): per account a folder
 * under $XDG_CACHE_HOME/ctui-mail/ holding its folder list with the last
 * counts seen ("folders"), and per mailbox what the reader last knew of it
 * (a file named by the mailbox's hash, the name inside: a collision is a
 * miss) -- UIDVALIDITY, HIGHESTMODSEQ, UIDNEXT, every UID in it and the list
 * lines fetched so far -- so the reader shows them at once and only asks
 * the server what changed. Text, a record per line; written to a temporary
 * file and renamed in (0600 in 0700 folders: subjects and senders are the
 * user's). Parsing is pure (fuzzed). */

typedef struct {
  long long validity, modseq, uidnext; /* -1 not known (modseq 0: none) */
  unsigned *uids; /* ascending, malloc'd: sequence number i + 1 = uids[i] */
  int n;
  CTUI_WM_MAIL_SUMMARY *sums; /* the lines known, UIDs ascending (seq 0) */
  int nsums;
} CTUI_WM_MAIL_BOX;

void ctui_wm_mail_box_free(CTUI_WM_MAIL_BOX *box);

/* where the account's cache lives: $XDG_CACHE_HOME/ctui-mail/USER@HOST
 * (~/.cache without it; '/' and control bytes as '_'): 0, or -1 */
int ctui_wm_mail_hcache_dir(const CTUI_WM_MAIL_ACCOUNT *account, char *out,
                            size_t cap);

/* b as mailbox's file appended to out */
void ctui_wm_mail_hcache_box_format(const char *mailbox,
                                    const CTUI_WM_MAIL_BOX *box, CTUI_BUF *out);
/* a file (`text_len` bytes) into b (free with box_free): 0, or -1 if it isn't
 * one or is another mailbox's (b empty); a bad line is skipped */
int ctui_wm_mail_hcache_box_parse(const char *text, size_t text_len,
                                  const char *mailbox, CTUI_WM_MAIL_BOX *box);

void ctui_wm_mail_hcache_folders_format(const CTUI_WM_MAIL_FOLDER *folder,
                                        int count, CTUI_BUF *out);
/* a folders file into *folder (malloc'd, the reader's order): 0, or -1 */
int ctui_wm_mail_hcache_folders_parse(const char *text, size_t text_len,
                                      CTUI_WM_MAIL_FOLDER **folder,
                                      int *field_count);

/* mailbox's file in dir: 1 with b filled, 0 if there's none (b empty) */
int ctui_wm_mail_hcache_box_load(const char *dir, const char *mailbox,
                                 CTUI_WM_MAIL_BOX *box);
/* 0, or -1 (logged) */
int ctui_wm_mail_hcache_box_save(const char *dir, const char *mailbox,
                                 const CTUI_WM_MAIL_BOX *box);
/* 1 with *folder, *field_count filled, 0 if there's none */
int ctui_wm_mail_hcache_folders_load(const char *dir,
                                     CTUI_WM_MAIL_FOLDER **folder,
                                     int *field_count);
int ctui_wm_mail_hcache_folders_save(const char *dir,
                                     const CTUI_WM_MAIL_FOLDER *folder,
                                     int count);
/* the files of mailboxes not among mail_folder[0..count) removed: how many
 * were */
int ctui_wm_mail_hcache_prune(const char *dir,
                              const CTUI_WM_MAIL_FOLDER *mail_folder,
                              int count);

#endif
