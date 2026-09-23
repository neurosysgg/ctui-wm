#ifndef CTUI_WM_HUBCONN_H
#define CTUI_WM_HUBCONN_H

#include "json.h"

#include "ctui.h"

/* A zone process's connection to the supervisor's hub (hub.h), run from
 * ctui's own loop via an fd watch. Says hello as `role` on every
 * (re)connect, hands each incoming message to on_message, and keeps
 * retrying while the supervisor is away (restart, reload), so a widget
 * never has to care. */

typedef struct CTUI_WM_HUBCONN CTUI_WM_HUBCONN;
struct CTUI_WM_HUBCONN {
  const char *role;
  CTUI_WIDGET *widget; /* whose handlers the watch/timer run as */
  /* returns 1 if the message changed something visible. msg == NULL: the
   * connection dropped (show stale/empty state) */
  int (*on_message)(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg);
  void *userdata;

  /* internal */
  int fd;
  CTUI_IO_WATCH *watch;
  CTUI_TIMER *retry;
  char *in;
  size_t len, cap;
};

/* connects now (or starts retrying); call after ctui_app_init(). conn
 * must stay put while it runs; a process can run a few of them (ctui's
 * handlers only carry the widget, so they're found by it -- one conn per
 * widget) */
void ctui_wm_hubconn_start(CTUI_WM_HUBCONN *conn);

/* sends one message (a JSON object, no newline); -1 if not connected */
int ctui_wm_hubconn_send(CTUI_WM_HUBCONN *conn, const char *line);

int ctui_wm_hubconn_connected(const CTUI_WM_HUBCONN *conn);

#endif
