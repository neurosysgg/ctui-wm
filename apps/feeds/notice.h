#ifndef CTUI_WM_FEEDS_NOTICE_H
#define CTUI_WM_FEEDS_NOTICE_H

/* Another process's writes to the state folder, as inotify reports them
 * (i3: the reader follows the watcher, the watcher the reader's read
 * marks). Every write there is a file renamed in, so only renames count
 * (the lock file's opening and closing doesn't); which feed a name is,
 * and whether it's our own write, is store.h's ctui_wm_feeds_changed(). */

typedef struct {
  int fd; /* readable when something changed; -1 = not watching */
  int wd_dir, wd_items;
} CTUI_WM_FEEDS_NOTICE;

typedef void (*CTUI_WM_FEEDS_NOTICE_FN)(const char *name, int in_items,
                                        void *userdata);

/* dir (and dir/items) watched: 0, or -1 (logged; notice->fd -1) */
int ctui_wm_feeds_notice_open(CTUI_WM_FEEDS_NOTICE *notice, const char *dir);
/* what came, each file renamed in handed to fn (a name may come twice) */
void ctui_wm_feeds_notice_read(CTUI_WM_FEEDS_NOTICE *notice,
                               CTUI_WM_FEEDS_NOTICE_FN fn, void *ctx);
void ctui_wm_feeds_notice_close(CTUI_WM_FEEDS_NOTICE *notice);

#endif
