/* the state folder watched (notice.h) */
#define _GNU_SOURCE

#include "notice.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

int ctui_wm_feeds_notice_open(CTUI_WM_FEEDS_NOTICE *n, const char *dir) {
  n->wd_dir = n->wd_items = -1;
  n->fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (n->fd < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - no inotify: %s\n", strerror(errno));
    return -1;
  }
  char items[4200];
  snprintf(items, sizeof items, "%s/items", dir);
  n->wd_dir = inotify_add_watch(n->fd, dir, IN_MOVED_TO | IN_ONLYDIR);
  n->wd_items = inotify_add_watch(n->fd, items, IN_MOVED_TO | IN_ONLYDIR);
  if (n->wd_dir < 0 || n->wd_items < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - can't watch %s: %s\n", dir,
              strerror(errno));
    ctui_wm_feeds_notice_close(n);
    return -1;
  }
  return 0;
}

void ctui_wm_feeds_notice_read(CTUI_WM_FEEDS_NOTICE *n,
                               CTUI_WM_FEEDS_NOTICE_FN fn, void *ud) {
  if (n->fd < 0) {
    return;
  }
  char buf[8192] __attribute__((aligned(__alignof__(struct inotify_event))));
  for (;;) {
    ssize_t len = read(n->fd, buf, sizeof buf);
    if (len <= 0) {
      return;
    }
    for (ssize_t at = 0; at + (ssize_t)sizeof(struct inotify_event) <= len;) {
      const struct inotify_event *e = (const void *)(buf + at);
      at += (ssize_t)sizeof *e + (ssize_t)e->len;
      if (e->len && at <= len && (e->mask & IN_MOVED_TO)) {
        fn(e->name, e->wd == n->wd_items, ud);
      }
    }
  }
}

void ctui_wm_feeds_notice_close(CTUI_WM_FEEDS_NOTICE *n) {
  if (n->fd >= 0) {
    close(n->fd);
  }
  n->fd = n->wd_dir = n->wd_items = -1;
}
