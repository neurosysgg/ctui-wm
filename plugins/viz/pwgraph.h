#ifndef CTUI_WM_PW_GRAPH_H
#define CTUI_WM_PW_GRAPH_H

#include <stddef.h>

/* What PipeWire's graph holds, as far as the visualizer and ctui-audio
 * care: the audio sinks and sources (their names, descriptions, channel
 * counts, whether they run), the default sink and source (the "default"
 * metadata) and the graph's rate (the "settings" metadata's clock.rate).
 * Shared by viz.so (on the zone's ctui loop) and ctui-audio (on its
 * pw_thread_loop, reads under that loop's lock): the graph lives on
 * whatever loop the core runs on, and says nothing about streams. */

#define CTUI_WM_PW_MAX_NODES 64

typedef struct {
  unsigned int id;
  char name[128]; /* node.name */
  char desc[128]; /* node.description, else the name */
  int sink;       /* media.class Audio/Sink (else Audio/Source[/Virtual]) */
  int running;    /* its info's state is PW_NODE_STATE_RUNNING */
  int channels;   /* audio.channels, 0 = not said */
} CTUI_WM_PW_NODE;

/* the node.name out of a default.audio.* value ({"name":"..."}): 0, or -1
 * if there's none */
int ctui_wm_pw_default_name(const char *json, char *out, size_t cap);

typedef struct CTUI_WM_PW_GRAPH CTUI_WM_PW_GRAPH;
struct pw_core;

/* follows core's registry; `on_changed` (may be NULL) is called on core's loop
 * after anything above changes. NULL out of memory */
CTUI_WM_PW_GRAPH *ctui_wm_pw_graph_new(struct pw_core *core,
                                       void (*on_changed)(void *data),
                                       void *data);
/* on core's loop (or under its lock), before the core goes */
void ctui_wm_pw_graph_free(CTUI_WM_PW_GRAPH *graph);

/* the nodes known now, up to cap into out: their count */
int ctui_wm_pw_graph_nodes(const CTUI_WM_PW_GRAPH *graph, CTUI_WM_PW_NODE *out,
                           int cap);
/* the default sink's (sink) or source's node.name, NULL while unknown */
const char *ctui_wm_pw_graph_default(const CTUI_WM_PW_GRAPH *graph, int sink);
/* the graph's clock.rate, 0 while unknown */
int ctui_wm_pw_graph_rate(const CTUI_WM_PW_GRAPH *graph);

#endif
