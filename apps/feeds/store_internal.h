#ifndef CTUI_WM_FEEDS_STORE_INTERNAL_H
#define CTUI_WM_FEEDS_STORE_INTERNAL_H

/* store.c's pieces opml.c edits the subscriptions with. Private to
 * apps/feeds/. */

#include "store.h"

#include "base/json.h"

/* feeds.json's list: url, name, folder */
typedef struct {
  char *url, *name, *folder;
} SUB;

typedef struct {
  SUB *v;
  int n, cap;
} SUBS;

/* the entry with url, or -1 */
int ctui_wm_feeds_subs_find(const SUBS *l, const char *url);
/* url appended (name, folder: NULL = ""): 0, or -1 without memory */
int ctui_wm_feeds_subs_add(SUBS *l, const char *url, const char *name,
                           const char *folder);

/* the subscriptions edited: the file reread under the lock, edit run on
 * it (0 = write it; -1 = leave it, err set), written, s made to follow */
typedef int (*EDIT)(SUBS *l, void *ctx, char *err, size_t err_cap);
int ctui_wm_feeds_subs_edit(CTUI_WM_FEEDS *s, EDIT edit, void *ctx, char *err,
                            size_t err_cap);

/* an OPML document's feeds appended to l (opml_import()'s reading,
 * pure): how many were new, or -1 with why in err */
int ctui_wm_feeds_opml_read(const char *doc, size_t n, SUBS *l, char *err,
                            size_t err_cap);
/* l's entries freed */
void ctui_wm_feeds_subs_free(SUBS *l);

/* s appended to b */
void ctui_wm_feeds_put(CTUI_WM_BUF *b, const char *s);

/* the state folder's lock (flock, exclusive; never taken twice by one
 * process: a second fd would wait for the first): its fd, or -1 */
int ctui_wm_feeds_lock(const char *dir);
void ctui_wm_feeds_unlock(int fd);
/* path's contents, malloc'd and NUL-terminated: NULL if it can't be read
 * (errno ENOENT: there is none) */
char *ctui_wm_feeds_slurp(const char *path, size_t *len);
/* s[0..n) as path: a temporary file beside it renamed in (its inode into
 * *ino). 0, or -1 */
int ctui_wm_feeds_write_file(const char *path, const char *s, size_t n,
                             unsigned long long *ino);

/* lists.c's part of the state: lists.json read into s (under the lock the
 * caller holds; a missing one is none), s's lists freed, the feeds' gone
 * marks set from them, url's membership dismissed (its feed removed; the
 * lock not held) */
int ctui_wm_feeds_lists_read(CTUI_WM_FEEDS *s, char *err, size_t err_cap);
void ctui_wm_feeds_lists_free(CTUI_WM_FEEDS *s);
void ctui_wm_feeds_lists_mark(CTUI_WM_FEEDS *s);
void ctui_wm_feeds_lists_dismiss(CTUI_WM_FEEDS *s, const char *url);

#endif
