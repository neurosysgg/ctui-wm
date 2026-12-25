#ifndef CTUI_WM_QOBUZ_FLAC_H
#define CTUI_WM_QOBUZ_FLAC_H

#include "json/buf.h"

#include <stddef.h>

/* A FLAC file's tags written as it is downloaded: its metadata blocks
 * (the head) gathered, the Vorbis comment rewritten, then the audio
 * passed through as it comes. Comments of fields not given are kept;
 * padding is dropped and 4 KiB put last (room for a tag editor). */

#define CTUI_WM_QOBUZ_FLAC_HEAD_MAX (16u << 20) /* pictures included */

/* buf (`text_len` bytes, a file's start) as a whole head with tags
 * ("FIELD=value", NULL-ended; empty values skipped) appended to out: the
 * head's length in buf (the audio starts there), 0 when buf holds only part
 * of it, -1 with why in err (not FLAC, a broken block, too big) */
long ctui_wm_qobuz_flac_retag(const unsigned char *buf, size_t text_len,
                              const char *const *tags, CTUI_BUF *out, char *err,
                              size_t err_cap);

typedef struct {
  /* the caller's */
  const char *const *tags;
  int (*out)(void *ctx, const char *buf, size_t len); /* non-zero: failed */
  void *ctx;
  /* its own */
  int state; /* 0 the head, 1 the audio, -1 failed */
  CTUI_BUF head;
} CTUI_WM_QOBUZ_FLAC;

/* `text_len` more bytes of the file: 0, or -1 with why in err */
int ctui_wm_qobuz_flac_feed(CTUI_WM_QOBUZ_FLAC *flac, const char *buf,
                            size_t text_len, char *err, size_t err_cap);
/* the file ended: 0, or -1 with why in err (it ended inside the head) */
int ctui_wm_qobuz_flac_end(CTUI_WM_QOBUZ_FLAC *flac, char *err, size_t err_cap);
void ctui_wm_qobuz_flac_free(CTUI_WM_QOBUZ_FLAC *flac);

#endif
