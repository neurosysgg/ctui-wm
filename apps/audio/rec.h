#ifndef CTUI_WM_AUDIO_REC_H
#define CTUI_WM_AUDIO_REC_H

#include "pw.h"
#include "take.h"

#include <stddef.h>

/* Capture: a PipeWire input stream on pw.h's connection, its data on the
 * realtime thread straight into a take (take.h: the spool, or only the
 * meter). Active, unlike the visualizer's: it keeps the source awake. It
 * asks for F32 at the take's rate and channels and PipeWire converts. It
 * stays on the node it was started on: if that goes away, it fails (and
 * says so) instead of moving to another source mid-take. */

typedef struct CTUI_WM_AUDIO_REC CTUI_WM_AUDIO_REC;

/* NULL out of memory */
CTUI_WM_AUDIO_REC *ctui_wm_audio_rec_new(CTUI_WM_AUDIO_PW *player);
/* stopped and freed (before pw) */
void ctui_wm_audio_rec_free(CTUI_WM_AUDIO_REC *rec);

/* captures node (a node.name; sink: that sink's monitor, what it plays;
 * NULL: the default source) at rate into take (the caller's, kept until
 * stop): 0, or -1 (err set). A capture already running is stopped first */
int ctui_wm_audio_rec_start(CTUI_WM_AUDIO_REC *rec, const char *node, int sink,
                            int rate, CTUI_WM_AUDIO_TAKE *take, char *err,
                            size_t cap);
/* the stream gone: the take gets no more frames */
void ctui_wm_audio_rec_stop(CTUI_WM_AUDIO_REC *rec);

/* 1 while the stream runs (or is getting there), 0 once it failed */
int ctui_wm_audio_rec_ok(CTUI_WM_AUDIO_REC *rec);

#endif
