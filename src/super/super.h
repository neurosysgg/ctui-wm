#ifndef CTUI_WM_SUPER_H
#define CTUI_WM_SUPER_H

#include "base/config.h"

/* the supervisor: one per session. Resolves every configured zone on every
 * connected output to a `kitten panel` command line, spawns them, restarts
 * any that die (with backoff, giving up on a zone that keeps crashing),
 * reloads the config on SIGHUP and tears everything down on
 * SIGTERM/SIGINT. Later phases also make it the session's DBus owner. */

/* runs until SIGTERM/SIGINT; returns an exit code. SIGHUP reloads the
 * config -- or, once the binary it was started from has been replaced, re-
 * execs into the new one, as SIGUSR2 always does: the zones keep running
 * (and a terminal zone's shells with them), zone processes re-exec in
 * place. handoff_fd: what the old binary handed over (--handoff), else -1 */
int ctui_wm_super_run(const char *config_path, int verbosity, int handoff_fd);

/* prints each zone's resolved rect and full panel command line without
 * spawning anything -- `ctui-wm check` */
int ctui_wm_super_check(const char *config_path);

#endif
