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

CTUI_WM_AUDIO_PLAY *ctui_wm_audio_play_new(CTUI_WM_AUDIO_PW *player) {
  CTUI_WM_AUDIO_PLAY *play = calloc(1, sizeof *play);
  if (play) {
    play->pw = player;
    play->tl = player->tl;
    play->core = player->core;
  }

  return play;
}

/* with the loop locked */
static void stream_drop(CTUI_WM_AUDIO_PLAY *play) {
  if (play->stream) {
    spa_hook_remove(&play->listener);
    pw_stream_destroy(play->stream);
    play->stream = NULL;
  }

  ctui_wm_audio_pieces_free(&play->pieces);
}

void ctui_wm_audio_play_free(CTUI_WM_AUDIO_PLAY *play) {
  if (!play) {
    return;
  }

  pw_thread_loop_lock(play->tl);
  stream_drop(play);
  pw_thread_loop_unlock(play->tl);
  free(play);
}

/* the data thread */
static void on_process(void *data) {
  CTUI_WM_AUDIO_PLAY *play = data;
  struct pw_buffer *pw_buf = pw_stream_dequeue_buffer(play->stream);

  if (!pw_buf) {
    return;
  }

  struct spa_data *data_at = &pw_buf->buffer->datas[0];
  float *dst = data_at->data;

  if (!dst) {
    pw_stream_queue_buffer(play->stream, pw_buf);
    return;
  }

  uint32_t stride = (uint32_t)(sizeof(float) * (size_t)play->channels);
  uint32_t want = data_at->maxsize / stride;

  if (pw_buf->requested && pw_buf->requested < want) {
    want = (uint32_t)pw_buf->requested;
  }

  size_t pos = atomic_load_explicit(&play->pos, memory_order_relaxed);
  size_t left = pos < play->to ? play->to - pos : 0;

  left = left > want ? want : left;
  if (left) {
    ctui_wm_audio_render(&play->pieces, play->src, play->channels, pos, dst,
                         left);
  }

  memset(dst + left * (size_t)play->channels, 0, (want - left) * stride);
  atomic_store_explicit(&play->pos, pos + left, memory_order_relaxed);
  atomic_fetch_add_explicit(&play->out, want, memory_order_relaxed);
  data_at->chunk->offset = 0;
  data_at->chunk->stride = (int32_t)stride;
  data_at->chunk->size = want * stride;
  pw_stream_queue_buffer(play->stream, pw_buf);
}

static void on_state(void *data, enum pw_stream_state old,
                     enum pw_stream_state state, const char *error) {
  (void)old;
  CTUI_WM_AUDIO_PLAY *play = data;

  if (state == PW_STREAM_STATE_ERROR) {
    ctui_logf(E_WRN, "[CTUI_WM:AUDIO] - playback stream error: %s\n",
              error ? error : "?");
    atomic_store(&play->failed, 1);
  }
}

static const struct pw_stream_events stream_events = {
    PW_VERSION_STREAM_EVENTS,
    .state_changed = on_state,
    .process = on_process,
};

int ctui_wm_audio_play_start(CTUI_WM_AUDIO_PLAY *play,
                             const CTUI_WM_AUDIO_PIECES *pieces,
                             CTUI_WM_AUDIO_SOURCE *const *src, int rate,
                             int channels, size_t from, size_t to, char *err,
                             size_t cap) {
  ctui_wm_audio_play_stop(play);
  if (from >= to) {
    snprintf(err, cap, "nothing to play");
    return -1;
  }

  pw_thread_loop_lock(play->tl);
  if (ctui_wm_audio_pieces_copy(&play->pieces, pieces) != 0) {
    pw_thread_loop_unlock(play->tl);
    snprintf(err, cap, "out of memory");
    return -1;
  }

  play->src = src;
  play->rate = rate;
  play->channels = channels;
  play->to = to;
  play->from = from;
  atomic_store(&play->pos, from);
  atomic_store(&play->out, 0);
  atomic_store(&play->failed, 0);
  char latency[32];
  snprintf(latency, sizeof latency, "2048/%d", rate);
  struct pw_properties *props = pw_properties_new(
      PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback",
      PW_KEY_MEDIA_ROLE, "Music", PW_KEY_APP_NAME, "ctui-audio",
      PW_KEY_NODE_NAME, "ctui-audio", PW_KEY_NODE_LATENCY, latency, NULL);

  play->stream = pw_stream_new(play->core, "ctui-audio playback", props);
  if (!play->stream) {
    ctui_wm_audio_pieces_free(&play->pieces);
    pw_thread_loop_unlock(play->tl);
    snprintf(err, cap, "can't make a PipeWire stream");

    return -1;
  }

  pw_stream_add_listener(play->stream, &play->listener, &stream_events, play);
  uint8_t buf[1024];
  struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(buf, sizeof buf);
  struct spa_audio_info_raw info = {.format = SPA_AUDIO_FORMAT_F32,
                                    .rate = (uint32_t)rate,
                                    .channels = (uint32_t)channels};

  if (channels == 1) {
    info.position[0] = SPA_AUDIO_CHANNEL_MONO;
  }

  else {
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
  }

  const struct spa_pod *params[1] = {
      spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info)};
  int rc = pw_stream_connect(play->stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                             PW_STREAM_FLAG_AUTOCONNECT |
                                 PW_STREAM_FLAG_MAP_BUFFERS |
                                 PW_STREAM_FLAG_RT_PROCESS,
                             params, 1);

  if (rc < 0) {
    stream_drop(play);
    pw_thread_loop_unlock(play->tl);
    snprintf(err, cap, "can't connect to PipeWire: %s", strerror(-rc));

    return -1;
  }

  pw_thread_loop_unlock(play->tl);
  ctui_logf(E_INF,
            "[CTUI_WM:AUDIO] - playing frames %zu..%zu at %d Hz, %d ch\n", from,
            to, rate, channels);
  return 0;
}

void ctui_wm_audio_play_stop(CTUI_WM_AUDIO_PLAY *play) {
  if (!play || !play->stream) {
    return;
  }

  pw_thread_loop_lock(play->tl);
  stream_drop(play);
  pw_thread_loop_unlock(play->tl);
}

int ctui_wm_audio_play_where(CTUI_WM_AUDIO_PLAY *play, size_t *pos) {
  if (!play || !play->stream) {
    return 0;
  }

  size_t out = atomic_load_explicit(&play->out, memory_order_relaxed);
  size_t behind = 0;
  struct pw_time pw_now;
  pw_thread_loop_lock(play->tl);
  int have = pw_stream_get_time_n(play->stream, &pw_now, sizeof pw_now) == 0;

  pw_thread_loop_unlock(play->tl);
  if (have && pw_now.rate.denom) {
    /* the graph's delay (in its ticks) plus what's queued in our buffers */
    double delay =
        (double)pw_now.delay * pw_now.rate.num / pw_now.rate.denom * play->rate;
    behind =
        (size_t)(delay > 0 ? delay : 0) +
        (size_t)(pw_now.queued / (sizeof(float) * (size_t)play->channels)) +
        (size_t)pw_now.buffered;
  }

  size_t heard = play->from + (out > behind ? out - behind : 0);
  *pos = heard < play->to ? heard : play->to;
  return !atomic_load(&play->failed) && heard < play->to;
}
