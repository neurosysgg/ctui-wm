#ifndef CTUI_WM_AUDIO_PLAY_H
#define CTUI_WM_AUDIO_PLAY_H

#include "doc.h"
#include "pw.h"

#include <stddef.h>

/* Playback: a PipeWire output stream to the default sink on pw.h's
 * connection, its data on the realtime thread, the pieces rendered straight
 * into the buffers PipeWire hands out, from a snapshot of the list taken at
 * start (the sources are mapped and never move). The stream runs at the
 * document's rate and channels; PipeWire resamples to the graph. */

typedef struct CTUI_WM_AUDIO_PLAY CTUI_WM_AUDIO_PLAY;

/* a player on pw's connection: NULL out of memory */
CTUI_WM_AUDIO_PLAY *ctui_wm_audio_play_new(CTUI_WM_AUDIO_PW *player);
/* stopped and freed (before pw) */
void ctui_wm_audio_play_free(CTUI_WM_AUDIO_PLAY *play);

/* plays document frames [from, to) of pieces (copied): 0, or -1 (err set).
 * A playback already running is stopped first. */
int ctui_wm_audio_play_start(CTUI_WM_AUDIO_PLAY *play,
                             const CTUI_WM_AUDIO_PIECES *pieces,
                             CTUI_WM_AUDIO_SOURCE *const *src, int rate,
                             int channels, size_t from, size_t to, char *err,
                             size_t cap);
void ctui_wm_audio_play_stop(CTUI_WM_AUDIO_PLAY *play);

/* whether it's playing (the end reached counts as stopped), and the
 * document frame being heard now (what's rendered minus what's still
 * queued ahead of the speakers) */
int ctui_wm_audio_play_where(CTUI_WM_AUDIO_PLAY *play, size_t *pos);

#endif
