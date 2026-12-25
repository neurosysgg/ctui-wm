#ifndef CTUI_WM_AUDIO_TAKE_H
#define CTUI_WM_AUDIO_TAKE_H

#include "spool.h"

#include <stdatomic.h>
#include <stddef.h>

/* A take being recorded: the spool is the ring (PLAN.md "ctui-audio").
 * The realtime thread copies each buffer PipeWire hands it straight into
 * the source's mapping (the one copy PipeWire's recycled buffers need) and
 * publishes the frames; the UI thread keeps the stretch ahead of it ready
 * (the file's blocks allocated, the pages mapped in: take_prepare), so
 * the realtime thread never waits on a page fault or the disk. Past what's
 * ready, frames are dropped and counted -- a dropout the status line
 * shows, never silent. Without a source it only meters (monitoring). */

typedef struct {
  CTUI_WM_AUDIO_SOURCE *s; /* NULL: monitoring, nothing kept */
  int channels;
  atomic_size_t ready;   /* frames writable without a fault (UI's release) */
  atomic_size_t dropped; /* frames that didn't fit */
  atomic_uint drops;     /* buffers that didn't all fit */
  /* the meter, per channel, as float bits: the loudest sample since the
   * UI last took it, the last buffer's RMS */
  atomic_uint peak[2], rms[2];
} CTUI_WM_AUDIO_TAKE;

/* monitoring (`source` NULL) or recording into `source` at channels
 * (`source`'s) */
void ctui_wm_audio_take_init(CTUI_WM_AUDIO_TAKE *take,
                             CTUI_WM_AUDIO_SOURCE *source, int channels);

/* the realtime side: `count` interleaved frames in. Returns those kept */
size_t ctui_wm_audio_take_write(CTUI_WM_AUDIO_TAKE *take, const float *x,
                                size_t count);

/* the UI side, often: at least ahead frames past the written ones made
 * ready (in steps, once less than half of ahead is left). 0, or -1 (out of
 * disk, past the mapping's room: the take can't grow) */
int ctui_wm_audio_take_prepare(CTUI_WM_AUDIO_TAKE *take, size_t ahead);

/* the meter's peak since the last call (and reset), and the last RMS */
void ctui_wm_audio_take_meter(CTUI_WM_AUDIO_TAKE *take, float peak[2],
                              float rms[2]);

#endif
