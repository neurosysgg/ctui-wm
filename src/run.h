#ifndef CTUI_WM_RUN_H
#define CTUI_WM_RUN_H

#include <stddef.h>

/* `ctui-wm run [--name=NAME] -- COMMAND...`: what the supervisor wraps a
 * detached launch in (the launcher's Enter, a pinned app's click). Runs
 * COMMAND with its stderr through a pipe, passed on to ours (the journal
 * under systemd, as before) with the last line kept. If COMMAND fails
 * within CTUI_WM_RUN_QUICK_MS (a non-zero exit, or a crash), `notify-send`
 * says so with that line, instead of the launch failing silently. Stays
 * until COMMAND's stderr is closed (by whatever it started, too), on its
 * own: the supervisor stopping doesn't cut the pipe. */

#define CTUI_WM_RUN_QUICK_MS 10000

/* argv after "run"; returns COMMAND's exit status (128 + a signal) */
int ctui_wm_run_main(int argc, char **argv);

/* whether a command named name that ended with (waitpid) status after
 * lived_ms is worth a note, with last (its last stderr line, may be ""):
 * 1 and the note's summary/body written, else 0 */
int ctui_wm_run_failed(int status, long lived_ms, const char *name,
                       const char *last, char *summary, size_t summary_cap,
                       char *body, size_t body_cap);

#endif
