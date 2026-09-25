#ifndef CTUI_WM_RUN_H
#define CTUI_WM_RUN_H

#include <stddef.h>

/* `ctui-wm run [--name=NAME] [--app=ID] -- COMMAND...`: what the supervisor wraps a
 * detached launch in (the launcher's Enter, a pinned app's click). Runs
 * COMMAND with its stderr through a pipe, passed on to ours (the journal
 * under systemd, as before) with the last line kept. If COMMAND fails
 * within CTUI_WM_RUN_QUICK_MS (a non-zero exit, or a crash), a note
 * (org.freedesktop.Notifications, as notify-send) says so with that line,
 * instead of the launch failing silently. Stays
 * until COMMAND's stderr is closed (by whatever it started, too), on its
 * own: the supervisor stopping doesn't cut the pipe.
 *
 * First it moves itself (so COMMAND too) out of ctui-wm's cgroup into a
 * systemd scope of its own, app-ctui\x2dwm-<APP>-<pid>.scope, the way
 * desktop launchers do: under ctui-wm.service, stopping or restarting the
 * unit would otherwise kill every app launched from it. Outside a
 * ctui-wm*.service cgroup (a supervisor run by hand, the tests) it just
 * runs. --app=ID names the scope (a desktop id, or
 * the command's name; default: COMMAND's). */

#define CTUI_WM_RUN_QUICK_MS 10000

/* argv after "run" ([--name=NAME] [--app=ID] -- COMMAND...); returns
 * COMMAND's exit status (128 + a signal) */
int ctui_wm_run_main(int argc, char **argv);

/* whether a command named name that ended with (waitpid) status after
 * lived_ms is worth a note, with last (its last stderr line, may be ""):
 * 1 and the note's summary/body written, else 0 */
int ctui_wm_run_failed(int status, long lived_ms, const char *name,
                       const char *last, char *summary, size_t summary_cap,
                       char *body, size_t body_cap);

/* the scope unit for a launch of app (a desktop id, ".desktop" dropped,
 * or a command name) by pid: "app-ctui\x2dwm-<app, escaped>-<pid>.scope"
 * into out; 0, or -1 if it doesn't fit */
int ctui_wm_run_scope_name(const char *app, long pid, char *out, size_t cap);

#endif
