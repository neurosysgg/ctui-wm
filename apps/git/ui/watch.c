/* ctui-git following the open repo's .git (inotify): its index, HEAD's
 * reflog, the refs; the pages shown read again after a change */
#define _GNU_SOURCE

#include "git_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

#define REFRESH_MS 200 /* .git changing: the status read again after */

enum { WD_GIT, WD_LOGS, WD_COMMON, WD_REFS, WD_HEADS, WD_TAGS, WDS };
int g_inotify = -1;
static int g_wds[WDS] = {-1, -1, -1, -1, -1, -1};
static int g_refs_moved;
static CTUI_TIMER *g_refresh;

/* --- following .git --- */

void ctui_wm_git_watch_repo(void) {
  if (g_inotify < 0) {
    return;
  }
  for (int i = 0; i < WDS; i++) {
    if (g_wds[i] >= 0) {
      inotify_rm_watch(g_inotify, g_wds[i]);
      g_wds[i] = -1;
    }
  }
  CTUI_WM_BUF b = {0};
  const char *args[] = {"rev-parse", "--path-format=absolute", "--git-dir",
                        "--git-common-dir", NULL};
  if (ctui_wm_git_run(g_repo, args, &b) == 0 && b.s) {
    char *common = strchr(b.s, '\n');
    if (common) {
      *common++ = '\0';
      common[strcspn(common, "\n")] = '\0';
      char dir[4200];
      /* the index, HEAD and the refs are replaced by a rename (from their
       * .lock); the reflogs appended to */
      uint32_t ref_ev = IN_MOVED_TO | IN_DELETE | IN_CREATE;
      g_wds[WD_GIT] = inotify_add_watch(g_inotify, b.s,
                                        ref_ev | IN_CLOSE_WRITE);
      snprintf(dir, sizeof dir, "%s/logs", b.s);
      g_wds[WD_LOGS] = inotify_add_watch(g_inotify, dir,
                                         IN_CLOSE_WRITE | IN_MOVED_TO |
                                             IN_CREATE);
      if (strcmp(common, b.s)) {
        g_wds[WD_COMMON] = inotify_add_watch(g_inotify, common, ref_ev);
      }
      const char *sub[] = {"refs", "refs/heads", "refs/tags"};
      for (int i = 0; i < 3; i++) {
        snprintf(dir, sizeof dir, "%s/%s", common, sub[i]);
        g_wds[WD_REFS + i] = inotify_add_watch(g_inotify, dir, ref_ev);
      }
    }
  }
  free(b.s);
}

static int refresh_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_refresh);
  g_refresh = NULL;
  if (g_st_loaded) {
    ctui_wm_git_status_refresh();
  }
  if (g_refs_moved) {
    g_refs_moved = 0;
    if (g_br_loaded) {
      ctui_wm_git_branches_refresh();
    }
    if (g_page == PAGE_LOG && !ctui_wm_git_cv_shown()) {
      ctui_wm_git_log_reload();
    } else {
      g_log_stale = 1;
    }
  }
  return 1;
}

int ctui_wm_git_on_inotify(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
  ssize_t n;
  int any = 0;
  while ((n = read(g_inotify, buf, sizeof buf)) > 0) {
    for (char *p = buf; p < buf + n;) {
      const struct inotify_event *e = (const struct inotify_event *)p;
      p += sizeof *e + e->len;
      const char *name = e->len ? e->name : "";
      size_t nl = strlen(name);
      if (nl > 5 && !strcmp(name + nl - 5, ".lock")) {
        continue; /* a git at work: the rename after it counts */
      }
      int top = e->wd == g_wds[WD_GIT], common = e->wd == g_wds[WD_COMMON];
      if ((top && strcmp(name, "index") && strcmp(name, "HEAD") &&
           strcmp(name, "MERGE_HEAD") && strcmp(name, "packed-refs")) ||
          (common && strcmp(name, "packed-refs"))) {
        continue;
      }
      any = 1;
      g_refs_moved |= !top || !strcmp(name, "HEAD") ||
                      !strcmp(name, "packed-refs");
    }
  }
  if (any && !g_refresh) {
    g_refresh = ctui_timer_register(REFRESH_MS, self, refresh_tick);
  }
  return 0;
}

int ctui_wm_git_on_focus(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_FOCUS_EVENT_DATA *f = ev->event_data;
  /* back from an editor or a shell: files changed there aren't in .git */
  if (f->focused && g_page == PAGE_STATUS && g_repo[0]) {
    ctui_wm_git_status_refresh();
  }
  return 0;
}
