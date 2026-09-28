#ifndef CTUI_WM_AUDIO_DOC_H
#define CTUI_WM_AUDIO_DOC_H

#include "spool.h"

#include <stddef.h>

/* ctui-audio's document: a list of pieces, each a stretch of a source
 * played with a gain ramp from gain_a to gain_b. Cut, copy, paste and
 * delete only split and move pieces; gain, fades, normalize and silence
 * only set ramps (step d): no edit writes audio, and saving renders the
 * list. The sources are the app's (an array the pieces index into), the
 * list is plain data: copying it is a snapshot (undo, the player's). */

enum {
  CTUI_WM_AUDIO_LINEAR = 0,
  CTUI_WM_AUDIO_EQUAL_POWER, /* sin/cos quarter waves: fades that keep the
                                loudness even across a crossfade */
};

typedef struct {
  int source;   /* index into the sources */
  size_t start; /* its first frame in the source */
  size_t len;   /* frames */
  float gain_a, gain_b;
  int curve;
} CTUI_WM_AUDIO_PIECE;

typedef struct {
  CTUI_WM_AUDIO_PIECE *p;
  int n, cap;
} CTUI_WM_AUDIO_PIECES;

/* appended (a copy): 0, or -1 out of memory */
int ctui_wm_audio_pieces_add(CTUI_WM_AUDIO_PIECES *l,
                             const CTUI_WM_AUDIO_PIECE *p);
/* dst = a copy of src (dst's old list freed): 0, or -1 */
int ctui_wm_audio_pieces_copy(CTUI_WM_AUDIO_PIECES *dst,
                              const CTUI_WM_AUDIO_PIECES *src);
void ctui_wm_audio_pieces_free(CTUI_WM_AUDIO_PIECES *l);

/* the frames the list plays */
size_t ctui_wm_audio_pieces_frames(const CTUI_WM_AUDIO_PIECES *l);

/* the piece holding frame at (and frame's offset in it), or -1 past the
 * end */
int ctui_wm_audio_pieces_find(const CTUI_WM_AUDIO_PIECES *l, size_t at,
                              size_t *offset);

/* p (a copy) inserted at document frame at (past the end: appended), the
 * piece holding at split in two around it: p's index, or -1 out of
 * memory */
int ctui_wm_audio_pieces_insert(CTUI_WM_AUDIO_PIECES *l, size_t at,
                                const CTUI_WM_AUDIO_PIECE *p);

/* a piece's gain at its frame i */
float ctui_wm_audio_piece_gain(const CTUI_WM_AUDIO_PIECE *p, size_t i);

/* frames [from, from + n) of the list, rendered interleaved at channels (1
 * or 2) into out (n * channels floats): each piece's frames times its
 * ramp, a mono source doubled into stereo, a stereo one averaged into mono.
 * Past the end (or past what a source has published) is silence. Returns
 * the frames that were inside the list. Plain reads of the mapped sources
 * and the pieces: safe on a realtime thread. */
size_t ctui_wm_audio_render(const CTUI_WM_AUDIO_PIECES *l,
                            CTUI_WM_AUDIO_SOURCE *const *src, int channels,
                            size_t from, float *out, size_t n);

#endif
