#ifndef CTUI_WM_AUDIO_SPOOL_H
#define CTUI_WM_AUDIO_SPOOL_H

#include <stdatomic.h>
#include <stddef.h>

/* ctui-audio's sources: the audio itself, never in the edit operations. A
 * source is an append-only file of interleaved f32 frames at its own rate
 * and channel count (1 or 2) in the spool dir ($XDG_STATE_HOME/ctui-audio/:
 * disk, not the tmpfs /tmp), mapped once for the source's whole life: the
 * mapping reserves room for max_frames up front and the file grows under
 * it (ftruncate), so the pointer never moves and a reader on another
 * thread only has to respect the published frame count. Beside it a small
 * sidecar (ID.json: rate, channels, origin, frames so far), so a crash
 * leaves a take that can be offered back. A source is removed when its
 * document closes, never while editing. */

#define CTUI_WM_AUDIO_PATH 4096

typedef struct {
  int fd;
  float *map;
  size_t map_frames;    /* the mapping's room */
  size_t file_frames;   /* the file's room so far */
  atomic_size_t frames; /* written and published (the producer's release) */
  int rate, channels;
  char path[CTUI_WM_AUDIO_PATH];   /* DIR/ID.f32 */
  char side[CTUI_WM_AUDIO_PATH];   /* DIR/ID.json */
  char origin[CTUI_WM_AUDIO_PATH]; /* the file it came from, "" = recorded */
} CTUI_WM_AUDIO_SOURCE;

/* room reserved when the length isn't known (a recording): address space
 * only, 2^36 bytes (~50 h of 48 kHz stereo) */
#define CTUI_WM_AUDIO_SOURCE_ROOM ((size_t)1 << 36)

/* $XDG_STATE_HOME/ctui-audio (~/.local/state/...), created 0700: 0, or -1 */
int ctui_wm_audio_spool_dir(char *out, size_t cap);

/* a new, empty source in dir for up to max_frames frames (0: the default
 * room above): 0, or -1 (errno; nothing left behind) */
int ctui_wm_audio_source_create(CTUI_WM_AUDIO_SOURCE *source, const char *dir,
                                int rate, int channels, const char *origin,
                                size_t max_frames);

/* the file has room for at least frames frames: 0, or -1 (out of disk, past
 * the mapping) */
int ctui_wm_audio_source_reserve(CTUI_WM_AUDIO_SOURCE *source, size_t frames);

/* frame i's first sample */
static inline float *ctui_wm_audio_source_at(const CTUI_WM_AUDIO_SOURCE *s,
                                             size_t i) {
  return s->map + i * (size_t)s->channels;
}

/* the frames readers may touch */
static inline size_t
ctui_wm_audio_source_frames(const CTUI_WM_AUDIO_SOURCE *s) {
  return atomic_load_explicit(&s->frames, memory_order_acquire);
}

/* frames [0, n) are written (the producer only) */
static inline void ctui_wm_audio_source_publish(CTUI_WM_AUDIO_SOURCE *s,
                                                size_t n) {
  atomic_store_explicit(&s->frames, n, memory_order_release);
}

/* frames [from, to) made ready to be written without a page fault: the
 * file's blocks allocated (reserve) and the pages mapped in, so a realtime
 * thread writing there never waits on the disk or the kernel. 0, or -1 */
int ctui_wm_audio_source_prefault(CTUI_WM_AUDIO_SOURCE *source, size_t from,
                                  size_t to);

/* the sidecar rewritten with the frames so far: 0, or -1 */
int ctui_wm_audio_source_sync(CTUI_WM_AUDIO_SOURCE *source);

/* done writing: the file cut to its frames, the sidecar synced: 0, or -1 */
int ctui_wm_audio_source_finish(CTUI_WM_AUDIO_SOURCE *source);

/* a source left behind, from its sidecar (recovery): its frames are the
 * sidecar's, cut to what the file holds. 0, or -1 (a bad sidecar, a
 * missing file) */
int ctui_wm_audio_source_open(CTUI_WM_AUDIO_SOURCE *source, const char *side);

/* a source left behind (open()ed) made this instance's: its files renamed
 * under this pid, so no other instance's sweep takes it for left behind.
 * 0, or -1 (errno) */
int ctui_wm_audio_source_adopt(CTUI_WM_AUDIO_SOURCE *source);

/* the spools in dir left by ctui-audios no longer running (the pid in the
 * name): an opened file's copy is removed (its file still has it), a
 * recording is kept for recovery. Returns the recordings kept (their
 * sidecars into kept[0..n), up to cap), or -1 if dir can't be read. A
 * running instance's are never touched. */
int ctui_wm_audio_spool_sweep(const char *dir, char kept[][CTUI_WM_AUDIO_PATH],
                              int cap);

/* unmapped and closed; remove: the file and its sidecar deleted too */
void ctui_wm_audio_source_close(CTUI_WM_AUDIO_SOURCE *source, int remove);

#endif
