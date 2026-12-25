#ifndef CTUI_WM_AUDIO_PW_H
#define CTUI_WM_AUDIO_PW_H

#include "pwgraph.h"

#include <stdatomic.h>
#include <stddef.h>

/* ctui-audio's one PipeWire connection: a pw_thread_loop (the streams'
 * data runs on its realtime data thread), the core, and the graph
 * (pwgraph.h: the sources to record from, the defaults, the rate). Every
 * pw_* call on it goes under the loop's lock. */

typedef struct {
  struct pw_thread_loop *tl;
  struct pw_context *context;
  struct pw_core *core;
  CTUI_WM_PW_GRAPH *graph;
  atomic_uint serial; /* bumped on the loop's thread by any graph change */
  atomic_int gone;    /* the connection broke (PipeWire went away) */
} CTUI_WM_AUDIO_PW;

/* connected, its thread running: NULL (err set) without a PipeWire */
CTUI_WM_AUDIO_PW *ctui_wm_audio_pw_new(char *err, size_t cap);
/* after the streams on it are gone */
void ctui_wm_audio_pw_free(CTUI_WM_AUDIO_PW *player);

void ctui_wm_audio_pw_lock(CTUI_WM_AUDIO_PW *player);
void ctui_wm_audio_pw_unlock(CTUI_WM_AUDIO_PW *player);

/* a copy of the graph's nodes (up to cap), the default sink's and source's
 * names ("" while unknown; 128 bytes each), the rate (0 while unknown):
 * the node count. Takes the lock itself. */
int ctui_wm_audio_pw_nodes(CTUI_WM_AUDIO_PW *player, CTUI_WM_PW_NODE *out,
                           int cap, char *def_sink, char *def_source,
                           int *rate);

#endif
