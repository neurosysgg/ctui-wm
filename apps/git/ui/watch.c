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
_Static_assert(WDS == GIT_WDS, "git_internal.h's count");

/* --- following .git --- */

void ctui_wm_git_watch_repo(GIT_UI *ui) {
  if (ui->inotify < 0) {
    return;
  }

  for (int i = 0; i < WDS; i++) {
    if (ui->wds[i] >= 0) {
      inotify_rm_watch(ui->inotify, ui->wds[i]);
      ui->wds[i] = -1;
    }
  }

  CTUI_BUF buf = {0};
  const char *args[] = {"rev-parse", "--path-format=absolute", "--git-dir",
                        "--git-common-dir", NULL};

  if (ctui_wm_git_run(ui->repo, args, &buf) == 0 && buf.s) {
    char *common = strchr(buf.s, '\n');
    if (common) {
      *common++ = '\0';
      common[strcspn(common, "\n")] = '\0';
      char dir[4200];
      /* the index, HEAD and the refs are replaced by a rename (from their
       * .lock); the reflogs appended to */
      uint32_t ref_ev = IN_MOVED_TO | IN_DELETE | IN_CREATE;

      ui->wds[WD_GIT] =
          inotify_add_watch(ui->inotify, buf.s, ref_ev | IN_CLOSE_WRITE);
      snprintf(dir, sizeof dir, "%s/logs", buf.s);
      ui->wds[WD_LOGS] = inotify_add_watch(
          ui->inotify, dir, IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);

      if (strcmp(common, buf.s)) {
        ui->wds[WD_COMMON] = inotify_add_watch(ui->inotify, common, ref_ev);
      }

      const char *sub[] = {"refs", "refs/heads", "refs/tags"};
      for (int i = 0; i < 3; i++) {
        snprintf(dir, sizeof dir, "%s/%s", common, sub[i]);
        ui->wds[WD_REFS + i] = inotify_add_watch(ui->inotify, dir, ref_ev);
      }
    }
  }

  free(buf.s);
}

static int refresh_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  GIT_UI *ui = self->widget_data;
  (void)event;
  ctui_timer_cancel(ui->refresh);
  ui->refresh = NULL;

  if (ui->st_loaded) {
    ctui_wm_git_status_refresh(ui);
  }

  if (ui->refs_moved) {
    ui->refs_moved = 0;
    if (ui->br_loaded) {
      ctui_wm_git_branches_refresh(ui);
    }

    if (ui->page == PAGE_LOG && !ctui_wm_git_cv_shown(ui)) {
      ctui_wm_git_log_reload(ui);
    }

    else {
      ui->log_stale = 1;
    }
  }

  return 1;
}

int ctui_wm_git_on_inotify(CTUI_WIDGET *self, CTUI_EVENT *event) {
  GIT_UI *ui = self->widget_data;
  (void)event;
  char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
  ssize_t got;
  int any = 0;

  while ((got = read(ui->inotify, buf, sizeof buf)) > 0) {
    for (char *cur = buf; cur < buf + got;) {
      const struct inotify_event *notice = (const struct inotify_event *)cur;
      cur += sizeof *notice + notice->len;
      const char *name = notice->len ? notice->name : "";
      size_t nl = strlen(name);

      if (nl > 5 && !strcmp(name + nl - 5, ".lock")) {
        continue; /* a git at work: the rename after it counts */
      }

      int top = notice->wd == ui->wds[WD_GIT];
      int common = notice->wd == ui->wds[WD_COMMON];

      if ((top && strcmp(name, "index") && strcmp(name, "HEAD") &&
           strcmp(name, "MERGE_HEAD") && strcmp(name, "packed-refs")) ||
          (common && strcmp(name, "packed-refs"))) {
        continue;
      }

      any = 1;
      ui->refs_moved |=
          !top || !strcmp(name, "HEAD") || !strcmp(name, "packed-refs");
    }
  }

  if (any && !ui->refresh) {
    ui->refresh = ctui_timer_register(REFRESH_MS, self, refresh_tick);
  }

  return 0;
}

int ctui_wm_git_on_focus(CTUI_WIDGET *self, CTUI_EVENT *event) {
  GIT_UI *ui = self->widget_data;
  const CTUI_FOCUS_EVENT_DATA *data = event->event_data;

  /* back from an editor or a shell: files changed there aren't in .git */
  if (data->focused && ui->page == PAGE_STATUS && ui->repo[0]) {
    ctui_wm_git_status_refresh(ui);
  }

  return 0;
}
