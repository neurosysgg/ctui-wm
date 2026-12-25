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

CTUI_WM_AUDIO_REC *ctui_wm_audio_rec_new(CTUI_WM_AUDIO_PW *player) {
  CTUI_WM_AUDIO_REC *rec = calloc(1, sizeof *rec);
  if (rec) {
    rec->pw = player;
  }

  return rec;
}

/* with the loop locked */
static void stream_drop(CTUI_WM_AUDIO_REC *rec) {
  if (rec->stream) {
    spa_hook_remove(&rec->listener);
    pw_stream_destroy(rec->stream);
    rec->stream = NULL;
  }
}

void ctui_wm_audio_rec_free(CTUI_WM_AUDIO_REC *rec) {
  if (!rec) {
    return;
  }

  ctui_wm_audio_rec_stop(rec);
  free(rec);
}

/* the data thread */
static void on_process(void *data) {
  CTUI_WM_AUDIO_REC *rec = data;
  struct pw_buffer *pw_buf = pw_stream_dequeue_buffer(rec->stream);

  if (!pw_buf) {
    return;
  }

  struct spa_data *data_at = &pw_buf->buffer->datas[0];
  if (data_at->data && data_at->chunk) {
    uint32_t off = SPA_MIN(data_at->chunk->offset, data_at->maxsize);
    uint32_t size = SPA_MIN(data_at->chunk->size, data_at->maxsize - off);
    size_t stride = sizeof(float) * (size_t)rec->take->channels;

    ctui_wm_audio_take_write(
        rec->take, SPA_PTROFF(data_at->data, off, const float), size / stride);
  }

  pw_stream_queue_buffer(rec->stream, pw_buf);
}

static void on_state(void *data, enum pw_stream_state old,
                     enum pw_stream_state state, const char *error) {
  (void)old;
  CTUI_WM_AUDIO_REC *rec = data;

  if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED) {
    ctui_logf(E_WRN, "[CTUI_WM:AUDIO] - capture from %s ended: %s\n",
              rec->node[0] ? rec->node : "the default source",
              error ? error : "unconnected");
    atomic_store(&rec->failed, 1);
  }
}

static const struct pw_stream_events STREAM_EVENTS = {
    PW_VERSION_STREAM_EVENTS,
    .state_changed = on_state,
    .process = on_process,
};

int ctui_wm_audio_rec_start(CTUI_WM_AUDIO_REC *rec, const char *node, int sink,
                            int rate, CTUI_WM_AUDIO_TAKE *take, char *err,
                            size_t cap) {
  ctui_wm_audio_rec_stop(rec);
  pw_thread_loop_lock(rec->pw->tl);
  rec->take = take;
  snprintf(rec->node, sizeof rec->node, "%s", node ? node : "");
  atomic_store(&rec->failed, 0);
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

  rec->stream = pw_stream_new(rec->pw->core, "ctui-audio recording", props);
  if (!rec->stream) {
    pw_thread_loop_unlock(rec->pw->tl);
    snprintf(err, cap, "can't make a PipeWire stream");
    return -1;
  }

  pw_stream_add_listener(rec->stream, &rec->listener, &STREAM_EVENTS, rec);
  uint8_t buf[1024];
  struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(buf, sizeof buf);
  struct spa_audio_info_raw info = {.format = SPA_AUDIO_FORMAT_F32,
                                    .rate = (uint32_t)rate,
                                    .channels = (uint32_t)take->channels};

  if (take->channels == 1) {
    info.position[0] = SPA_AUDIO_CHANNEL_MONO;
  }

  else {
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
  }

  const struct spa_pod *params[1] = {
      spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info)};
  int rc = pw_stream_connect(rec->stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                             PW_STREAM_FLAG_AUTOCONNECT |
                                 PW_STREAM_FLAG_MAP_BUFFERS |
                                 PW_STREAM_FLAG_RT_PROCESS,
                             params, 1);

  if (rc < 0) {
    stream_drop(rec);
    pw_thread_loop_unlock(rec->pw->tl);
    snprintf(err, cap, "can't connect to PipeWire: %s", strerror(-rc));

    return -1;
  }

  pw_thread_loop_unlock(rec->pw->tl);
  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - %s %s%s at %d Hz, %d ch @ tick %d\n",
            take->s ? "recording" : "monitoring",
            node && *node ? node : "the default source",
            node && *node && sink ? " (its monitor)" : "", rate, take->channels,
            ctui_tick_advance());
  return 0;
}

void ctui_wm_audio_rec_stop(CTUI_WM_AUDIO_REC *rec) {
  if (!rec || !rec->stream) {
    return;
  }

  pw_thread_loop_lock(rec->pw->tl);
  stream_drop(rec);
  pw_thread_loop_unlock(rec->pw->tl);
  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - capture stopped @ tick %d\n",
            ctui_tick_advance());
}

int ctui_wm_audio_rec_ok(CTUI_WM_AUDIO_REC *rec) {
  return rec && rec->stream && !atomic_load(&rec->failed) &&
         !atomic_load(&rec->pw->gone);
}
