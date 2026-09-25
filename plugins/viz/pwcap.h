#ifndef CTUI_WM_VIZ_PWCAP_H
#define CTUI_WM_VIZ_PWCAP_H

#include "ctui.h"

#include <stddef.h>

/* The visualizer's audio: PipeWire, natively, on the zone's own ctui loop
 * (the pw_loop's fd is ctui_io_watch()ed; no data thread: the context is
 * made with context.num-data-loops = 0). It follows the default sink (the
 * "default" metadata's default.audio.sink) or the node named by "source"
 * (a sink: its monitor, what it plays; a source: a mic), and captures only
 * while that node is running: when nothing plays, no stream exists and the
 * sink can suspend. The stream is passive (it never keeps a node awake),
 * F32 mono at the graph's rate, PipeWire downmixing. */

/* --- which node to capture: the part that's plain logic --- */

#define CTUI_WM_VIZ_MAX_NODES 64

typedef struct {
  unsigned int id;
  char name[128];  /* node.name */
  int sink;        /* media.class Audio/Sink (else Audio/Source) */
  int running;     /* its info's state is PW_NODE_STATE_RUNNING */
} CTUI_WM_VIZ_NODE;

/* the node to capture right now: the one named source (NULL/"" = the
 * default sink, default_sink being its node.name, or NULL while unknown),
 * if it exists and runs. Its index in nodes, or -1 */
int ctui_wm_viz_pick(const CTUI_WM_VIZ_NODE *nodes, int n, const char *source,
                     const char *default_sink);

/* the node.name out of a default.audio.sink value ({"name":"..."}): 0, or
 * -1 if there's none */
int ctui_wm_viz_default_name(const char *json, char *out, size_t cap);

/* --- the connection --- */

typedef struct CTUI_WM_VIZ_PW CTUI_WM_VIZ_PW;

typedef struct {
  /* n new mono samples at rate Hz */
  void (*samples)(void *data, const float *s, size_t n, int rate);
  /* capturing began (1) or ended (0) */
  void (*capturing)(void *data, int on);
  void *data;
} CTUI_WM_VIZ_PW_CB;

/* connects to PipeWire, watching its fd for widget (call after
 * ctui_app_init()). source as for ctui_wm_viz_pick() (copied). Retries
 * every few seconds if PipeWire isn't there or goes away. NULL only if
 * PipeWire can't be set up at all */
CTUI_WM_VIZ_PW *ctui_wm_viz_pw_start(const char *source,
                                     const CTUI_WM_VIZ_PW_CB *cb,
                                     CTUI_WIDGET *widget);
void ctui_wm_viz_pw_stop(CTUI_WM_VIZ_PW *pw);

#endif
