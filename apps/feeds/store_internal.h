#ifndef CTUI_WM_FEEDS_STORE_INTERNAL_H
#define CTUI_WM_FEEDS_STORE_INTERNAL_H

/* store.c's pieces opml.c edits the subscriptions with. Private to
 * apps/feeds/. */

#include "store.h"

#include "json/buf.h"

/* feeds.json's list: url, name, folder */
typedef struct {
  char *url, *name, *folder;
} SUB;

typedef struct {
  SUB *v;
  int n, cap;
} SUBS;

/* the entry with url, or -1 */
int ctui_wm_feeds_subs_find(const SUBS *subs, const char *url);
/* url appended (name, folder: NULL = ""): 0, or -1 without memory */
int ctui_wm_feeds_subs_add(SUBS *subs, const char *url, const char *name,
                           const char *folder);

/* the subscriptions edited: the file reread under the lock, edit run on
 * it (0 = write it; -1 = leave it, err set), written, s made to follow */
typedef int (*EDIT)(SUBS *subs, void *ctx, char *err, size_t err_cap);
int ctui_wm_feeds_subs_edit(CTUI_WM_FEEDS *feeds, EDIT edit, void *ctx,
                            char *err, size_t err_cap);

/* an OPML document's feeds appended to `subs` (opml_import()'s reading,
 * pure): how many were new, or -1 with why in err */
int ctui_wm_feeds_opml_read(const char *doc, size_t len, SUBS *subs, char *err,
                            size_t err_cap);
/* l's entries freed */
void ctui_wm_feeds_subs_free(SUBS *subs);

/* `text` appended to b */
void ctui_wm_feeds_put(CTUI_BUF *buf, const char *text);

/* the state folder's lock (flock, exclusive; never taken twice by one
 * process: a second fd would wait for the first): its fd, or -1 */
int ctui_wm_feeds_lock(const char *dir);
void ctui_wm_feeds_unlock(int fd);
/* path's contents, malloc'd and NUL-terminated: NULL if it can't be read
 * (errno ENOENT: there is none) */
char *ctui_wm_feeds_slurp(const char *path, size_t *len);
/* text[0..len) as path: a temporary file beside it renamed in (its inode into
 * *ino). 0, or -1 */
int ctui_wm_feeds_write_file(const char *path, const char *text, size_t len,
                             unsigned long long *ino);

/* lists.c's part of the state: lists.json read into `feeds` (under the lock the
 * caller holds; a missing one is none), `feeds`'s lists freed, the feeds' gone
 * marks set from them, url's membership dismissed (its feed removed; the
 * lock not held) */
int ctui_wm_feeds_lists_read(CTUI_WM_FEEDS *feeds, char *err, size_t err_cap);
void ctui_wm_feeds_lists_free(CTUI_WM_FEEDS *feeds);
void ctui_wm_feeds_lists_mark(CTUI_WM_FEEDS *feeds);
void ctui_wm_feeds_lists_dismiss(CTUI_WM_FEEDS *feeds, const char *url);

#endif
