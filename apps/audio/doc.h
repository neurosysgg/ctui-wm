#ifndef CTUI_WM_AUDIO_DOC_H
#define CTUI_WM_AUDIO_DOC_H

#include "summary.h"

#include <stddef.h>

/* ctui-audio's document: a list of pieces, each a stretch of a source
 * played at a gain. Cut, copy, paste and delete only split and move
 * pieces; gain, fades, normalize and silence only set gains and ramps: no
 * edit writes audio, and saving renders the list. The sources are the
 * app's (an array the pieces index into), the list is plain data: copying
 * it is a snapshot (undo, the player's). */

enum {
  CTUI_WM_AUDIO_LINEAR = 0,
  CTUI_WM_AUDIO_EQUAL_POWER, /* sin/cos quarter waves: fades that keep the
                                loudness even across a crossfade */
};

/* a fade: the gain going from a to b over len frames. A piece holds its
 * stretch of it, from frame at on, so splitting a piece splits the ramp
 * exactly (either curve) and one fade spans several pieces. */
typedef struct {
  float a, b;
  int curve;
  size_t len; /* the whole ramp's frames */
  size_t at;  /* the piece's first frame's place in it */
} CTUI_WM_AUDIO_RAMP;

#define CTUI_WM_AUDIO_RAMPS 4 /* fades one frame can be under */

typedef struct {
  int source;   /* index into the sources */
  size_t start; /* its first frame in the source */
  size_t len;   /* frames */
  float gain;   /* flat: gain, normalize and silence multiply it */
  int nramp;    /* ramps, multiplied in too */
  CTUI_WM_AUDIO_RAMP ramp[CTUI_WM_AUDIO_RAMPS];
} CTUI_WM_AUDIO_PIECE;

typedef struct {
  CTUI_WM_AUDIO_PIECE *p;
  int n, cap;
} CTUI_WM_AUDIO_PIECES;

/* appended (a copy): 0, or -1 out of memory */
int ctui_wm_audio_pieces_add(CTUI_WM_AUDIO_PIECES *pieces,
                             const CTUI_WM_AUDIO_PIECE *piece);
/* dst = a copy of src (dst's old list freed): 0, or -1 */
int ctui_wm_audio_pieces_copy(CTUI_WM_AUDIO_PIECES *dst,
                              const CTUI_WM_AUDIO_PIECES *src);
void ctui_wm_audio_pieces_free(CTUI_WM_AUDIO_PIECES *pieces);

/* the frames the list plays */
size_t ctui_wm_audio_pieces_frames(const CTUI_WM_AUDIO_PIECES *pieces);

/* the piece holding frame at (and frame's offset in it), or -1 past the
 * end */
int ctui_wm_audio_pieces_find(const CTUI_WM_AUDIO_PIECES *pieces, size_t at,
                              size_t *offset);

/* `piece` (a copy) inserted at document frame at (past the end: appended), the
 * piece holding at split in two around it: `piece`'s index, or -1 out of
 * memory */
int ctui_wm_audio_pieces_insert(CTUI_WM_AUDIO_PIECES *pieces, size_t at,
                                const CTUI_WM_AUDIO_PIECE *piece);

/* a piece's gain at its frame i: its flat gain times its ramps' */
float ctui_wm_audio_piece_gain(const CTUI_WM_AUDIO_PIECE *piece, size_t i);
/* a ramp's gain at its frame i */
float ctui_wm_audio_ramp_gain(const CTUI_WM_AUDIO_RAMP *ramp, size_t i);

/* --- edits: document frames [a, b); every one leaves the list merged
 * (below). 0, or -1 out of memory: the list is then as it was, or only
 * split (which plays the same). --- */

/* the piece holding at split in two there: the index of the piece that
 * now starts at at (pieces->n at or past the end), or -1 out of memory */
int ctui_wm_audio_pieces_split(CTUI_WM_AUDIO_PIECES *pieces, size_t at);
/* neighbours that carry on from each other (the same source, contiguous,
 * the same gain and ramps) joined, empty pieces dropped: what splitting
 * left behind */
void ctui_wm_audio_pieces_merge(CTUI_WM_AUDIO_PIECES *pieces);

/* out = a copy of [a, b) (out's old list freed) */
int ctui_wm_audio_pieces_slice(const CTUI_WM_AUDIO_PIECES *pieces, size_t a,
                               size_t b, CTUI_WM_AUDIO_PIECES *out);
/* [a, b) removed */
int ctui_wm_audio_pieces_delete(CTUI_WM_AUDIO_PIECES *pieces, size_t a,
                                size_t b);
/* ins's pieces (copies) inserted at at (past the end: appended) */
int ctui_wm_audio_pieces_paste(CTUI_WM_AUDIO_PIECES *pieces, size_t at,
                               const CTUI_WM_AUDIO_PIECES *ins);
/* [a, b)'s gain times `gain` (0: silence) */
int ctui_wm_audio_pieces_gain(CTUI_WM_AUDIO_PIECES *pieces, size_t a, size_t b,
                              float gain);
/* a ramp from `gain_from` at a to `gain_to` at b - 1 laid over [a, b), times
 * what's there: 0, -1 out of memory, or -2 (nothing changed) when a frame
 * there is already under CTUI_WM_AUDIO_RAMPS fades */
int ctui_wm_audio_pieces_fade(CTUI_WM_AUDIO_PIECES *pieces, size_t a, size_t b,
                              float gain_from, float gain_to, int curve);

/* --- undo: a snapshot of the list per edit (a few hundred bytes: the
 * sources never change), with the selection it had --- */

typedef struct {
  CTUI_WM_AUDIO_PIECES pieces;
  size_t a, b; /* the selection (or the cursor at a, b <= a) */
} CTUI_WM_AUDIO_STATE;

typedef struct {
  CTUI_WM_AUDIO_STATE *undo, *redo;
  int nundo, nredo, cap; /* cap: the snapshots kept each way */
} CTUI_WM_AUDIO_HISTORY;

/* before an edit: `audio_pieces` and the selection kept to go back to, redo
 * dropped, the oldest snapshot dropped past cap. 0, or -1 out of memory */
int ctui_wm_audio_history_push(CTUI_WM_AUDIO_HISTORY *h,
                               const CTUI_WM_AUDIO_PIECES *audio_pieces,
                               size_t a, size_t b);
/* the last push taken back (the edit after it didn't happen) */
void ctui_wm_audio_history_drop(CTUI_WM_AUDIO_HISTORY *h);
/* `pieces` (and *a, *b) back to the snapshot before the last edit, the current
 * state kept for redo: 1, 0 nothing to undo, -1 out of memory (nothing
 * changed) */
int ctui_wm_audio_history_undo(CTUI_WM_AUDIO_HISTORY *h,
                               CTUI_WM_AUDIO_PIECES *pieces, size_t *a,
                               size_t *b);
int ctui_wm_audio_history_redo(CTUI_WM_AUDIO_HISTORY *h,
                               CTUI_WM_AUDIO_PIECES *pieces, size_t *a,
                               size_t *b);
void ctui_wm_audio_history_free(CTUI_WM_AUDIO_HISTORY *h);

/* frames [from, from + count) of the list, rendered interleaved at channels (1
 * or 2) into out (count * channels floats): each piece's frames times its
 * ramp, a mono source doubled into stereo, a stereo one averaged into mono.
 * Past the end (or past what a source has published) is silence. Returns
 * the frames that were inside the list. Plain reads of the mapped sources
 * and the pieces: safe on a realtime thread. */
size_t ctui_wm_audio_render(const CTUI_WM_AUDIO_PIECES *pieces,
                            CTUI_WM_AUDIO_SOURCE *const *src, int channels,
                            size_t from, float *out, size_t count);

/* the peak |sample| of [a, b) as the list plays it, over the sources'
 * channels (the first two): from the summaries where whole blocks of a
 * piece without ramps lie inside (sums per source; NULL: the samples
 * throughout), from the samples elsewhere */
float ctui_wm_audio_pieces_peak(const CTUI_WM_AUDIO_PIECES *pieces,
                                CTUI_WM_AUDIO_SOURCE *const *src,
                                CTUI_WM_AUDIO_SUMS *const *sums, size_t a,
                                size_t b);

#endif
