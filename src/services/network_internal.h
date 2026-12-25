#ifndef CTUI_WM_NETWORK_INTERNAL_H
#define CTUI_WM_NETWORK_INTERNAL_H

#include "services/network.h"

/* what network.c and network_wg.c share: the async calls, the change
 * callback, and the WireGuard settings read from GetSettings */

#define CTUI_WM_NM_NAME "org.freedesktop.NetworkManager"
#define CTUI_WM_NM_PATH "/org/freedesktop/NetworkManager"
#define CTUI_WM_NM_SETTINGS CTUI_WM_NM_PATH "/Settings"
#define CTUI_WM_NM_SAVED CTUI_WM_NM_NAME ".Settings.Connection"

/* an async call's context: dropped if the store has been freed/re-joined
 * since. what: a path (GetSettings) or what the user asked (logging). wg:
 * a refusal goes to wg_message. */
typedef struct {
  CTUI_WM_NETWORK *n;
  unsigned generation;
  int wg;
  char what[];
} CTUI_WM_NET_CALL;

/* the changed callback, as the store calls it */
void ctui_wm_network_changed(CTUI_WM_NETWORK *network);

/* a method call on NM that may ask polkit (and its agent) for permission;
 * NULL on failure */
sd_bus_message *ctui_wm_network_method(CTUI_WM_NETWORK *network,
                                       const char *path, const char *iface,
                                       const char *member);
/* sends `msg` (unref'd; `result`: how building it went), what for the log; 0
 * or -1 */
int ctui_wm_network_send(CTUI_WM_NETWORK *network, sd_bus_message *msg,
                         int result, const char *what, int wg_kind);

/* network_wg.c: a saved connection's WireGuard fields forgotten (before
 * GetSettings is read again), one setting read from it (1 if it was one,
 * 0 not ours, < 0 malformed; the variant consumed when > 0), a call refused */
void ctui_wm_network_wg_reset(CTUI_WM_NET_SAVED *saved);
int ctui_wm_network_wg_setting(CTUI_WM_NET_SAVED *saved, const char *group,
                               const char *key, const char *type,
                               sd_bus_message *msg);
void ctui_wm_network_wg_refused(CTUI_WM_NETWORK *network, const char *what,
                                const sd_bus_error *err);

#endif
