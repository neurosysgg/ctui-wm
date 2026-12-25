#ifndef CTUI_WM_HUB_H
#define CTUI_WM_HUB_H

#include "json/json.h"

#include <poll.h>

/* The supervisor's state hub: a unix stream socket
 * (ctui_wm_hub_socket()) carrying one JSON object per line, both ways.
 * Zone processes (the notification popup and history, later the window
 * list, ...) connect, introduce themselves with {"hello": "<role>"}, and
 * get the state they care about pushed to them; they send commands
 * ({"cmd": "dismiss", "id": 3}) back. The hub itself only frames and
 * routes -- what the messages mean is up to its owner's callback.
 *
 * Lines are ASCII-only JSON (ctui_json_quote()), so a newline never
 * occurs inside a message. */

/* every hub widget, popup and the wm holds one: the live config uses ~25 */
#define CTUI_WM_HUB_MAX_CLIENTS 128

typedef struct CTUI_WM_HUB CTUI_WM_HUB;

/* a client said something (msg != NULL; its "hello" role is already
 * recorded when this runs) or went away (msg == NULL) */
typedef void (*CTUI_WM_HUB_FN)(CTUI_WM_HUB *hub, int client,
                               const CTUI_JSON *msg, void *userdata);

/* 1 if something listens on path (another supervisor's hub), 0 for no
 * socket or a stale one */
int ctui_wm_hub_alive(const char *path);

/* listens on path (replacing a stale socket); NULL (logged) on failure */
CTUI_WM_HUB *ctui_wm_hub_open(const char *path, CTUI_WM_HUB_FN fn,
                              void *userdata);
void ctui_wm_hub_close(CTUI_WM_HUB *hub);

/* fills up to cap pollfds (the listener plus every client); returns how
 * many */
int ctui_wm_hub_prepare(CTUI_WM_HUB *hub, struct pollfd *pfds, int cap);
/* handles whatever poll() reported on the pollfds prepare() filled */
void ctui_wm_hub_dispatch(CTUI_WM_HUB *hub, const struct pollfd *pfds,
                          int count);

/* sends line (without the newline) to one client / every client that
 * said hello as role (NULL = everyone). What its socket won't take yet
 * waits, and goes out as it drains (up to 8 MiB: a client further behind
 * is dropped, and gets a fresh snapshot when it reconnects). These and
 * ctui_wm_hub_count() take a NULL hub (one that failed to open) as a hub nobody
 * is connected to. */
void ctui_wm_hub_send(CTUI_WM_HUB *hub, int client, const char *line);
void ctui_wm_hub_broadcast(CTUI_WM_HUB *hub, const char *role,
                           const char *line);
/* how many connected clients said hello as role */
int ctui_wm_hub_count(const CTUI_WM_HUB *hub, const char *role);
/* client's role ("" before its hello) */
const char *ctui_wm_hub_role(const CTUI_WM_HUB *hub, int client);

/* for one-shot commands from outside (`ctui-wm clipboard`): connects to
 * the hub at path, sends line, hangs up. 0 on success, -1 if there's no
 * supervisor listening. */
int ctui_wm_hub_tell(const char *path, const char *line);

#endif
