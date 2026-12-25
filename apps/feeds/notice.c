/* the state folder watched (notice.h) */
#define _GNU_SOURCE

#include "notice.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

int ctui_wm_feeds_notice_open(CTUI_WM_FEEDS_NOTICE *notice, const char *dir) {
  notice->wd_dir = notice->wd_items = -1;
  notice->fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);

  if (notice->fd < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - no inotify: %s\n", strerror(errno));
    return -1;
  }

  char items[4200];
  snprintf(items, sizeof items, "%s/items", dir);
  notice->wd_dir = inotify_add_watch(notice->fd, dir, IN_MOVED_TO | IN_ONLYDIR);
  notice->wd_items =
      inotify_add_watch(notice->fd, items, IN_MOVED_TO | IN_ONLYDIR);

  if (notice->wd_dir < 0 || notice->wd_items < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - can't watch %s: %s\n", dir,
              strerror(errno));
    ctui_wm_feeds_notice_close(notice);
    return -1;
  }

  return 0;
}

void ctui_wm_feeds_notice_read(CTUI_WM_FEEDS_NOTICE *notice,
                               CTUI_WM_FEEDS_NOTICE_FN fn, void *ctx) {
  if (notice->fd < 0) {
    return;
  }

  char buf[8192] __attribute__((aligned(__alignof__(struct inotify_event))));
  for (;;) {
    ssize_t len = read(notice->fd, buf, sizeof buf);
    if (len <= 0) {
      return;
    }

    for (ssize_t at = 0; at + (ssize_t)sizeof(struct inotify_event) <= len;) {
      const struct inotify_event *event = (const void *)(buf + at);
      at += (ssize_t)sizeof *event + (ssize_t)event->len;

      if (event->len && at <= len && (event->mask & IN_MOVED_TO)) {
        fn(event->name, event->wd == notice->wd_items, ctx);
      }
    }
  }
}

void ctui_wm_feeds_notice_close(CTUI_WM_FEEDS_NOTICE *notice) {
  if (notice->fd >= 0) {
    close(notice->fd);
  }

  notice->fd = notice->wd_dir = notice->wd_items = -1;
}
