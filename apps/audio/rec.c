/* ctui-audio's capture: a PipeWire input stream into a take */
/* PipeWire's headers use POSIX locale_t: not C11 */
#define _GNU_SOURCE

#include "rec.h"

#include "ctui.h"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct CTUI_WM_AUDIO_REC {
  CTUI_WM_AUDIO_PW *pw;
  struct pw_stream *stream;
  struct spa_hook listener;
  CTUI_WM_AUDIO_TAKE *take; /* set before connecting, read by the data thread */
  atomic_int failed;
  char node[128];
};

CTUI_WM_AUDIO_REC *ctui_wm_audio_rec_new(CTUI_WM_AUDIO_PW *pw) {
  CTUI_WM_AUDIO_REC *r = calloc(1, sizeof *r);
  if (r) {
    r->pw = pw;
  }
  return r;
}

/* with the loop locked */
static void stream_drop(CTUI_WM_AUDIO_REC *r) {
  if (r->stream) {
    spa_hook_remove(&r->listener);
    pw_stream_destroy(r->stream);
    r->stream = NULL;
  }
}

void ctui_wm_audio_rec_free(CTUI_WM_AUDIO_REC *r) {
  if (!r) {
    return;
  }
  ctui_wm_audio_rec_stop(r);
  free(r);
}

/* the data thread */
static void on_process(void *data) {
  CTUI_WM_AUDIO_REC *r = data;
  struct pw_buffer *b = pw_stream_dequeue_buffer(r->stream);
  if (!b) {
    return;
  }
  struct spa_data *d = &b->buffer->datas[0];
  if (d->data && d->chunk) {
    uint32_t off = SPA_MIN(d->chunk->offset, d->maxsize);
    uint32_t size = SPA_MIN(d->chunk->size, d->maxsize - off);
    size_t stride = sizeof(float) * (size_t)r->take->channels;
    ctui_wm_audio_take_write(r->take, SPA_PTROFF(d->data, off, const float),
                             size / stride);
  }
  pw_stream_queue_buffer(r->stream, b);
}

static void on_state(void *data, enum pw_stream_state old,
                     enum pw_stream_state state, const char *error) {
  (void)old;
  CTUI_WM_AUDIO_REC *r = data;
  if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED) {
    ctui_logf(E_WRN, "[CTUI_WM:AUDIO] - capture from %s ended: %s\n",
              r->node[0] ? r->node : "the default source",
              error ? error : "unconnected");
    atomic_store(&r->failed, 1);
  }
}

static const struct pw_stream_events STREAM_EVENTS = {
    PW_VERSION_STREAM_EVENTS,
    .state_changed = on_state,
    .process = on_process,
};

int ctui_wm_audio_rec_start(CTUI_WM_AUDIO_REC *r, const char *node, int sink,
                            int rate, CTUI_WM_AUDIO_TAKE *take, char *err,
                            size_t cap) {
  ctui_wm_audio_rec_stop(r);
  pw_thread_loop_lock(r->pw->tl);
  r->take = take;
  snprintf(r->node, sizeof r->node, "%s", node ? node : "");
  atomic_store(&r->failed, 0);
  char latency[32];
  snprintf(latency, sizeof latency, "1024/%d", rate);
  struct pw_properties *props = pw_properties_new(
      PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture",
      PW_KEY_MEDIA_ROLE, "Production", PW_KEY_APP_NAME, "ctui-audio",
      PW_KEY_NODE_NAME, "ctui-audio-rec", PW_KEY_NODE_DESCRIPTION,
      "ctui-audio recording", PW_KEY_NODE_LATENCY, latency,
      /* this node or nothing: never another source mid-take */
      PW_KEY_NODE_DONT_RECONNECT, "true", NULL);
  if (props && node && *node) {
    pw_properties_set(props, PW_KEY_TARGET_OBJECT, node);
    pw_properties_set(props, PW_KEY_STREAM_CAPTURE_SINK,
                      sink ? "true" : "false");
  }
  r->stream = pw_stream_new(r->pw->core, "ctui-audio recording", props);
  if (!r->stream) {
    pw_thread_loop_unlock(r->pw->tl);
    snprintf(err, cap, "can't make a PipeWire stream");
    return -1;
  }
  pw_stream_add_listener(r->stream, &r->listener, &STREAM_EVENTS, r);
  uint8_t buf[1024];
  struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
  struct spa_audio_info_raw info = {.format = SPA_AUDIO_FORMAT_F32,
                                    .rate = (uint32_t)rate,
                                    .channels = (uint32_t)take->channels};
  if (take->channels == 1) {
    info.position[0] = SPA_AUDIO_CHANNEL_MONO;
  } else {
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
  }
  const struct spa_pod *params[1] = {
      spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info)};
  int rc = pw_stream_connect(r->stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                             PW_STREAM_FLAG_AUTOCONNECT |
                                 PW_STREAM_FLAG_MAP_BUFFERS |
                                 PW_STREAM_FLAG_RT_PROCESS,
                             params, 1);
  if (rc < 0) {
    stream_drop(r);
    pw_thread_loop_unlock(r->pw->tl);
    snprintf(err, cap, "can't connect to PipeWire: %s", strerror(-rc));
    return -1;
  }
  pw_thread_loop_unlock(r->pw->tl);
  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - %s %s%s at %d Hz, %d ch @ tick %d\n",
            take->s ? "recording" : "monitoring",
            node && *node ? node : "the default source",
            node && *node && sink ? " (its monitor)" : "", rate, take->channels,
            ctui_tick_advance());
  return 0;
}

void ctui_wm_audio_rec_stop(CTUI_WM_AUDIO_REC *r) {
  if (!r || !r->stream) {
    return;
  }
  pw_thread_loop_lock(r->pw->tl);
  stream_drop(r);
  pw_thread_loop_unlock(r->pw->tl);
  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - capture stopped @ tick %d\n",
            ctui_tick_advance());
}

int ctui_wm_audio_rec_ok(CTUI_WM_AUDIO_REC *r) {
  return r && r->stream && !atomic_load(&r->failed) &&
         !atomic_load(&r->pw->gone);
}
