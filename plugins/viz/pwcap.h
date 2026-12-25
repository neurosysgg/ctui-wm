#ifndef CTUI_WM_VIZ_PWCAP_H
#define CTUI_WM_VIZ_PWCAP_H

#include "ctui.h"
#include "pwgraph.h"

#include <stddef.h>

/* The visualizer's audio: PipeWire, natively, on the zone's own ctui loop
 * (the pw_loop's fd is ctui_io_watch()ed; no data thread: the context is
 * made with context.num-data-loops = 0). It follows the default sink (the
 * "default" metadata's default.audio.sink) or the node named by "source"
 * (a sink: its monitor, what it plays; a source: a mic), and captures only
 * while that node is running: when nothing plays, no stream exists and the
 * sink can suspend. The stream is passive (it never keeps a node awake),
 * F32 mono at the graph's rate, PipeWire downmixing. */

/* --- which node to capture: the part that's plain logic (the nodes and
 * the default sink come from pwgraph.h, shared with ctui-audio) --- */

/* the node to capture right now: the one named source (NULL/"" = the
 * default sink, default_sink being its node.name, or NULL while unknown),
 * if it exists and runs. Its index in nodes, or -1 */
int ctui_wm_viz_pick(const CTUI_WM_PW_NODE *nodes, int count,
                     const char *source, const char *default_sink);

/* --- the connection --- */

typedef struct CTUI_WM_VIZ_PW CTUI_WM_VIZ_PW;

typedef struct {
  /* `len` new mono samples at rate Hz */
  void (*samples)(void *data, const float *samples, size_t len, int rate);
  /* capturing began (1) or ended (0) */
  void (*capturing)(void *data, int is_on);
  void *data;
} CTUI_WM_VIZ_PW_CB;

/* connects to PipeWire, watching its fd for widget (call after
 * ctui_app_init()). source as for ctui_wm_viz_pick() (copied). Retries
 * every few seconds if PipeWire isn't there or goes away. NULL only if
 * PipeWire can't be set up at all */
CTUI_WM_VIZ_PW *ctui_wm_viz_pw_start(const char *source,
                                     const CTUI_WM_VIZ_PW_CB *callbacks,
                                     CTUI_WIDGET *widget);
void ctui_wm_viz_pw_stop(CTUI_WM_VIZ_PW *capture);

#endif
