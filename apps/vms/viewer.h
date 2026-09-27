#ifndef CTUI_WM_VMS_VIEWER_H
#define CTUI_WM_VMS_VIEWER_H

#include "base/json.h"

#include <stddef.h>

/* The command that shows a domain's screen (ctui-vms only manages; a
 * guest's screen is another program's): the config's
 * "vms": {"viewers": {"NAME": "...", "*": "..."}} -- the domain's name,
 * else "*" -- else looking-glass-client for a domain with a looking-glass
 * region, else virt-viewer, else virt-manager's console, the first of them
 * installed (path: $PATH). {name}, {uuid} and {uri} in a command become
 * the domain's, shell-quoted; the result runs through sh -c.
 * 0, or -1 when there's nothing to run (none of them installed) */
int ctui_wm_vms_viewer(const CTUI_WM_JSON *viewers, const char *name,
                       const char *uuid, const char *uri, int looking_glass,
                       const char *path, char *out, size_t cap);

/* runs cmd through sh -c, detached (its own session, no terminal, a
 * grandchild: nothing to reap). 0, or -1 */
int ctui_wm_vms_spawn(const char *cmd);

#endif
