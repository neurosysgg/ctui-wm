#ifndef CTUI_WM_WLSEL_H
#define CTUI_WM_WLSEL_H

#include <stddef.h>

/* The clipboard for the built-in apps (ctui-files' copy and paste of
 * files): one-shot calls over ext-data-control-v1, the protocol the
 * supervisor's clipboard history follows (wlclip.h), with no loop to
 * join. Works under any compositor offering it, with or without ctui-wm.
 *
 * Setting the selection means serving it until someone else takes it, so
 * that's a detached child's job, the way wl-copy does it: the app can
 * quit and the files stay pasteable. */

/* one type of a selection being set */
typedef struct {
  const char *mime;
  const char *data;
  size_t len;
} CTUI_WM_WLSEL_ITEM;

/* the selection's data under the first of want[] it offers: 0 with *out
 * (malloc'd, NUL-terminated), *len and *which (its index in want); -1
 * without a compositor or the protocol, when none of want is offered, or
 * without an answer within timeout_ms */
int ctui_wm_wlsel_get(const char *const *want, int nwant, int timeout_ms,
                      char **out, size_t *len, int *which);

/* makes items the selection, served by a detached child until something
 * else takes it; 0 once the child holds it, else -1 */
int ctui_wm_wlsel_serve(const CTUI_WM_WLSEL_ITEM *items, int count);

/* empties the selection: 0, or -1 */
int ctui_wm_wlsel_clear(void);

#endif
