#ifndef CTUI_WM_SUPER_H
#define CTUI_WM_SUPER_H

#include "config.h"

/* the supervisor: one per session. Resolves every configured zone on every
 * connected output to a `kitten panel` command line, spawns them, restarts
 * any that die (with backoff, giving up on a zone that keeps crashing),
 * reloads the config on SIGHUP and tears everything down on
 * SIGTERM/SIGINT. Later phases also make it the session's DBus owner. */

/* runs until SIGTERM/SIGINT; returns an exit code */
int ctui_wm_super_run(const char *config_path, int verbosity);

/* prints each zone's resolved rect and full panel command line without
 * spawning anything -- `ctui-wm check` */
int ctui_wm_super_check(const char *config_path);

#endif
