/* ctui-audio's playback: a PipeWire stream on a thread loop */
/* PipeWire's headers use POSIX locale_t: not C11 */
#define _GNU_SOURCE

#include "play.h"

#include "ctui.h"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct CTUI_WM_AUDIO_PLAY {
  CTUI_WM_AUDIO_PW *pw;
  struct pw_thread_loop *tl;
  struct pw_core *core;

  struct pw_stream *stream;
  struct spa_hook listener;
  /* the playback's own, read by the data thread: set before the stream is
   * connected, freed after it's destroyed */
  CTUI_WM_AUDIO_PIECES pieces;
  CTUI_WM_AUDIO_SOURCE *const *src;
  int rate, channels;
  size_t to;
  size_t from;
  atomic_size_t pos; /* the next frame to render */
  atomic_size_t out; /* frames handed out, the silence after the end too */
  atomic_int failed;
};

CTUI_WM_AUDIO_PLAY *ctui_wm_audio_play_new(CTUI_WM_AUDIO_PW *pw) {
  CTUI_WM_AUDIO_PLAY *p = calloc(1, sizeof *p);
  if (p) {
    p->pw = pw;
    p->tl = pw->tl;
    p->core = pw->core;
  }
  return p;
}

/* with the loop locked */
static void stream_drop(CTUI_WM_AUDIO_PLAY *p) {
  if (p->stream) {
    spa_hook_remove(&p->listener);
    pw_stream_destroy(p->stream);
    p->stream = NULL;
  }
  ctui_wm_audio_pieces_free(&p->pieces);
}

void ctui_wm_audio_play_free(CTUI_WM_AUDIO_PLAY *p) {
  if (!p) {
    return;
  }
  pw_thread_loop_lock(p->tl);
  stream_drop(p);
  pw_thread_loop_unlock(p->tl);
  free(p);
}

/* the data thread */
static void on_process(void *data) {
  CTUI_WM_AUDIO_PLAY *p = data;
  struct pw_buffer *b = pw_stream_dequeue_buffer(p->stream);
  if (!b) {
    return;
  }
  struct spa_data *d = &b->buffer->datas[0];
  float *dst = d->data;
  if (!dst) {
    pw_stream_queue_buffer(p->stream, b);
    return;
  }
  uint32_t stride = (uint32_t)(sizeof(float) * (size_t)p->channels);
  uint32_t n = d->maxsize / stride;
  if (b->requested && b->requested < n) {
    n = (uint32_t)b->requested;
  }
  size_t pos = atomic_load_explicit(&p->pos, memory_order_relaxed);
  size_t m = pos < p->to ? p->to - pos : 0;
  m = m > n ? n : m;
  if (m) {
    ctui_wm_audio_render(&p->pieces, p->src, p->channels, pos, dst, m);
  }
  memset(dst + m * (size_t)p->channels, 0, (n - m) * stride);
  atomic_store_explicit(&p->pos, pos + m, memory_order_relaxed);
  atomic_fetch_add_explicit(&p->out, n, memory_order_relaxed);
  d->chunk->offset = 0;
  d->chunk->stride = (int32_t)stride;
  d->chunk->size = n * stride;
  pw_stream_queue_buffer(p->stream, b);
}

static void on_state(void *data, enum pw_stream_state old,
                     enum pw_stream_state state, const char *error) {
  (void)old;
  CTUI_WM_AUDIO_PLAY *p = data;
  if (state == PW_STREAM_STATE_ERROR) {
    ctui_logf(E_WRN, "[CTUI_WM:AUDIO] - playback stream error: %s\n",
              error ? error : "?");
    atomic_store(&p->failed, 1);
  }
}

static const struct pw_stream_events stream_events = {
    PW_VERSION_STREAM_EVENTS,
    .state_changed = on_state,
    .process = on_process,
};

int ctui_wm_audio_play_start(CTUI_WM_AUDIO_PLAY *p,
                             const CTUI_WM_AUDIO_PIECES *pieces,
                             CTUI_WM_AUDIO_SOURCE *const *src, int rate,
                             int channels, size_t from, size_t to, char *err,
                             size_t cap) {
  ctui_wm_audio_play_stop(p);
  if (from >= to) {
    snprintf(err, cap, "nothing to play");
    return -1;
  }
  pw_thread_loop_lock(p->tl);
  if (ctui_wm_audio_pieces_copy(&p->pieces, pieces) != 0) {
    pw_thread_loop_unlock(p->tl);
    snprintf(err, cap, "out of memory");
    return -1;
  }
  p->src = src;
  p->rate = rate;
  p->channels = channels;
  p->to = to;
  p->from = from;
  atomic_store(&p->pos, from);
  atomic_store(&p->out, 0);
  atomic_store(&p->failed, 0);
  char latency[32];
  snprintf(latency, sizeof latency, "2048/%d", rate);
  struct pw_properties *props = pw_properties_new(
      PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback",
      PW_KEY_MEDIA_ROLE, "Music", PW_KEY_APP_NAME, "ctui-audio",
      PW_KEY_NODE_NAME, "ctui-audio", PW_KEY_NODE_LATENCY, latency, NULL);
  p->stream = pw_stream_new(p->core, "ctui-audio playback", props);
  if (!p->stream) {
    ctui_wm_audio_pieces_free(&p->pieces);
    pw_thread_loop_unlock(p->tl);
    snprintf(err, cap, "can't make a PipeWire stream");
    return -1;
  }
  pw_stream_add_listener(p->stream, &p->listener, &stream_events, p);
  uint8_t buf[1024];
  struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
  struct spa_audio_info_raw info = {.format = SPA_AUDIO_FORMAT_F32,
                                    .rate = (uint32_t)rate,
                                    .channels = (uint32_t)channels};
  if (channels == 1) {
    info.position[0] = SPA_AUDIO_CHANNEL_MONO;
  } else {
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
  }
  const struct spa_pod *params[1] = {
      spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info)};
  int rc = pw_stream_connect(p->stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                             PW_STREAM_FLAG_AUTOCONNECT |
                                 PW_STREAM_FLAG_MAP_BUFFERS |
                                 PW_STREAM_FLAG_RT_PROCESS,
                             params, 1);
  if (rc < 0) {
    stream_drop(p);
    pw_thread_loop_unlock(p->tl);
    snprintf(err, cap, "can't connect to PipeWire: %s", strerror(-rc));
    return -1;
  }
  pw_thread_loop_unlock(p->tl);
  ctui_logf(E_INF,
            "[CTUI_WM:AUDIO] - playing frames %zu..%zu at %d Hz, %d ch\n", from,
            to, rate, channels);
  return 0;
}

void ctui_wm_audio_play_stop(CTUI_WM_AUDIO_PLAY *p) {
  if (!p || !p->stream) {
    return;
  }
  pw_thread_loop_lock(p->tl);
  stream_drop(p);
  pw_thread_loop_unlock(p->tl);
}

int ctui_wm_audio_play_where(CTUI_WM_AUDIO_PLAY *p, size_t *pos) {
  if (!p || !p->stream) {
    return 0;
  }
  size_t out = atomic_load_explicit(&p->out, memory_order_relaxed);
  size_t behind = 0;
  struct pw_time t;
  pw_thread_loop_lock(p->tl);
  int have = pw_stream_get_time_n(p->stream, &t, sizeof t) == 0;
  pw_thread_loop_unlock(p->tl);
  if (have && t.rate.denom) {
    /* the graph's delay (in its ticks) plus what's queued in our buffers */
    double delay = (double)t.delay * t.rate.num / t.rate.denom * p->rate;
    behind = (size_t)(delay > 0 ? delay : 0) +
             (size_t)(t.queued / (sizeof(float) * (size_t)p->channels)) +
             (size_t)t.buffered;
  }
  size_t heard = p->from + (out > behind ? out - behind : 0);
  *pos = heard < p->to ? heard : p->to;
  return !atomic_load(&p->failed) && heard < p->to;
}
