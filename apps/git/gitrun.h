#ifndef CTUI_WM_GIT_RUN_H
#define CTUI_WM_GIT_RUN_H

#include "json/buf.h"

#include "ctui.h"

#include <sys/types.h>

/* ctui-git's git: every call is a child, `git -C REPO ARGS...` with the
 * user's own config but no colours, raw UTF-8 paths and
 * GIT_OPTIONAL_LOCKS=0 (a read never takes the index lock from a git
 * running in the terminal beside it), no prompts, stdin /dev/null. Its
 * stdout and stderr are read on ctui's loop (fd watches); the job says
 * when bytes arrived (a stream: the log) and when it's done. */

typedef struct CTUI_WM_GIT_JOB CTUI_WM_GIT_JOB;
typedef void (*CTUI_WM_GIT_FN)(CTUI_WM_GIT_JOB *job);

struct CTUI_WM_GIT_JOB {
  pid_t pid; /* 0 = not running */
  int fd, err_fd;
  CTUI_IO_WATCH *w, *ew;
  CTUI_WIDGET self; /* the watches' widget: widget_data = the job */
  CTUI_BUF out;     /* stdout not yet taken (on_data takes from it) */
  size_t out_max;   /* > 0: stop reading past it (the rest is cut) */
  int cut;
  char err[512]; /* stderr's start */
  size_t err_len;
  char tail[512]; /* and its end (git's progress, a clone's "fatal:") */
  size_t tail_len;
  int status;             /* the exit status once done; -1 if it didn't exit */
  CTUI_WM_GIT_FN on_data; /* optional */
  CTUI_WM_GIT_FN on_err;  /* optional: stderr arrived (tail has it) */
  CTUI_WM_GIT_FN on_done;
  void *ctx;
};

/* starts `git -C repo args...` (args NULL-terminated): 0, or -1 (logged,
 * err says why). A job still running is killed first. */
int ctui_wm_git_start(CTUI_WM_GIT_JOB *job, const char *repo,
                      const char *const *args);
/* the same for `gh args...` (GitHub's CLI: no prompts, no colours, no
 * pager); not installed: -1 with err "gh isn't installed" */
int ctui_wm_gh_start(CTUI_WM_GIT_JOB *job, const char *const *args);
/* stops reading stdout (git blocks on the full pipe) or goes on */
void ctui_wm_git_pause(CTUI_WM_GIT_JOB *job, int paused);
/* kills a running job and reaps it; on_done isn't called */
void ctui_wm_git_kill(CTUI_WM_GIT_JOB *job);
/* drops the first `count` bytes of job->out (after on_data parsed them) */
void ctui_wm_git_take(CTUI_WM_GIT_JOB *job, size_t count);
/* after a job: its stdout's buffer freed */
void ctui_wm_git_clear(CTUI_WM_GIT_JOB *job);

/* the same call, waited for: stdout into out (NUL-terminated, the
 * caller's to free). The exit status, or -1 if git couldn't run. For
 * small things before the UI is up (where a repo's top is). */
int ctui_wm_git_run(const char *repo, const char *const *args, CTUI_BUF *out);

#endif
