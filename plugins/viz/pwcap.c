/* PipeWire's headers use POSIX locale_t: not C11 */
#define _GNU_SOURCE

#include "pwcap.h"

#include <pipewire/impl-module.h>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* when PipeWire isn't there or went away: try again this often */
#define RETRY_MS 3000

/* --- the logic --- */

int ctui_wm_viz_pick(const CTUI_WM_PW_NODE *nodes, int count,
                     const char *source, const char *default_sink) {
  const char *want = source && *source ? source : default_sink;
  if (!want) {
    return -1;
  }

  for (int i = 0; i < count; i++) {
    /* the default sink is a sink; a named source may be either */
    if (strcmp(nodes[i].name, want) == 0 &&
        (nodes[i].sink || (source && *source))) {
      return nodes[i].running ? i : -1;
    }
  }

  return -1;
}

/* --- the connection --- */

struct CTUI_WM_VIZ_PW {
  char source[128];
  CTUI_WM_VIZ_PW_CB cb;
  CTUI_WIDGET *widget;

  struct pw_loop *loop;
  CTUI_IO_WATCH *watch;
  CTUI_TIMER *retry;

  struct pw_context *context;
  struct pw_core *core;
  struct spa_hook core_listener;
  CTUI_WM_PW_GRAPH *graph;
  int core_gone; /* torn down from the loop's own callbacks: later */

  struct pw_stream *stream;
  struct spa_hook stream_listener;
  char target[128]; /* what the stream captures */
  int rate;
  int capturing; /* told cb.capturing */
};

static void stream_destroy(CTUI_WM_VIZ_PW *capture) {
  if (capture->stream) {
    spa_hook_remove(&capture->stream_listener);
    pw_stream_destroy(capture->stream);
    capture->stream = NULL;
    ctui_logf(E_INF, "[CTUI_WM:VIZ] - stopped capturing %s @ tick %d\n",
              capture->target, ctui_tick_advance());
  }

  capture->target[0] = '\0';
  if (capture->capturing) {
    capture->capturing = 0;
    capture->cb.capturing(capture->cb.data, 0);
  }
}

static void on_process(void *data) {
  CTUI_WM_VIZ_PW *capture = data;
  struct pw_buffer *pw_buf = pw_stream_dequeue_buffer(capture->stream);

  if (!pw_buf) {
    return;
  }

  struct spa_data *data_at = &pw_buf->buffer->datas[0];
  if (data_at->data && data_at->chunk && capture->rate > 0) {
    uint32_t off = SPA_MIN(data_at->chunk->offset, data_at->maxsize);
    uint32_t size = SPA_MIN(data_at->chunk->size, data_at->maxsize - off);

    capture->cb.samples(capture->cb.data,
                        SPA_PTROFF(data_at->data, off, const float),
                        size / sizeof(float), capture->rate);
  }

  pw_stream_queue_buffer(capture->stream, pw_buf);
}

static void on_param_changed(void *data, uint32_t id,
                             const struct spa_pod *param) {
  CTUI_WM_VIZ_PW *capture = data;
  struct spa_audio_info_raw info = {0};

  if (id != SPA_PARAM_Format || !param ||
      spa_format_audio_raw_parse(param, &info) < 0) {
    return;
  }

  capture->rate = (int)info.rate;
  ctui_logf(E_INF,
            "[CTUI_WM:VIZ] - capturing %s at %d Hz, %u channel(s) @ "
            "tick %d\n",
            capture->target, capture->rate, info.channels, ctui_tick_advance());
}

static void on_stream_state(void *data, enum pw_stream_state old,
                            enum pw_stream_state state, const char *error) {
  (void)old;
  CTUI_WM_VIZ_PW *capture = data;

  if (state == PW_STREAM_STATE_ERROR) {
    ctui_logf(E_WRN, "[CTUI_WM:VIZ] - stream error: %s\n", error ? error : "?");
  }

  int on = state == PW_STREAM_STATE_STREAMING;
  if (on != capture->capturing) {
    capture->capturing = on;
    capture->cb.capturing(capture->cb.data, on);
  }
}

static const struct pw_stream_events STREAM_EVENTS = {
    PW_VERSION_STREAM_EVENTS,
    .state_changed = on_stream_state,
    .param_changed = on_param_changed,
    .process = on_process,
};

static void stream_connect(CTUI_WM_VIZ_PW *capture,
                           const CTUI_WM_PW_NODE *node) {
  struct pw_properties *props = pw_properties_new(
      PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture",
      PW_KEY_MEDIA_ROLE, "Music", PW_KEY_APP_NAME, "ctui-wm", PW_KEY_NODE_NAME,
      "ctui-wm-viz", PW_KEY_NODE_DESCRIPTION, "ctui-wm visualizer",
      PW_KEY_TARGET_OBJECT, node->name, PW_KEY_STREAM_CAPTURE_SINK,
      node->sink ? "true" : "false",
      /* never what keeps a sink or a mic running */
      PW_KEY_NODE_PASSIVE, "true",
      /* we pick the node ourselves, again on every change */
      PW_KEY_NODE_DONT_RECONNECT, "true",
      /* asks for no smaller a quantum than the players already run at */
      PW_KEY_NODE_LATENCY, "4096/48000", NULL);
  capture->stream = pw_stream_new(capture->core, "ctui-wm visualizer", props);

  if (!capture->stream) {
    ctui_logf(E_WRN, "[CTUI_WM:VIZ] - can't make a stream: %s\n",
              strerror(errno));
    return;
  }

  snprintf(capture->target, sizeof capture->target, "%s", node->name);
  capture->rate = 0;
  pw_stream_add_listener(capture->stream, &capture->stream_listener,
                         &STREAM_EVENTS, capture);
  uint8_t buf[256];
  struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(buf, sizeof buf);
  /* no rate: the graph's */
  struct spa_audio_info_raw raw = {.format = SPA_AUDIO_FORMAT_F32,
                                   .channels = 1};
  raw.position[0] = SPA_AUDIO_CHANNEL_MONO;
  const struct spa_pod *params[1] = {
      spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &raw)};

  if (pw_stream_connect(capture->stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                        PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS,
                        params, 1) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:VIZ] - can't capture %s\n", node->name);
    stream_destroy(capture);
    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:VIZ] - capturing %s (%s) @ tick %d\n", node->name,
            node->sink ? "a sink's monitor" : "a source", ctui_tick_advance());
}

/* the stream follows what ctui_wm_viz_pick() says, after any change */
static void update(CTUI_WM_VIZ_PW *capture) {
  CTUI_WM_PW_NODE nodes[CTUI_WM_PW_MAX_NODES];
  int count =
      ctui_wm_pw_graph_nodes(capture->graph, nodes, CTUI_WM_PW_MAX_NODES);
  int i = ctui_wm_viz_pick(nodes, count, capture->source,
                           ctui_wm_pw_graph_default(capture->graph, 1));
  const char *want = i >= 0 ? nodes[i].name : NULL;

  if (capture->stream && (!want || strcmp(want, capture->target) != 0)) {
    stream_destroy(capture);
  }

  if (want && !capture->stream) {
    stream_connect(capture, &nodes[i]);
  }
}

static void on_core_error(void *data, uint32_t id, int seq, int res,
                          const char *message) {
  (void)seq;
  CTUI_WM_VIZ_PW *capture = data;

  if (id == PW_ID_CORE && res == -EPIPE) {
    capture->core_gone = 1;
  }

  ctui_logf(E_WRN, "[CTUI_WM:VIZ] - PipeWire error on %u: %s\n", id,
            message ? message : "?");
}

static const struct pw_core_events CORE_EVENTS = {
    PW_VERSION_CORE_EVENTS,
    .error = on_core_error,
};

static void disconnect(CTUI_WM_VIZ_PW *capture) {
  stream_destroy(capture);
  ctui_wm_pw_graph_free(capture->graph);
  capture->graph = NULL;

  if (capture->core) {
    spa_hook_remove(&capture->core_listener);
    pw_core_disconnect(capture->core);
    capture->core = NULL;
  }

  capture->core_gone = 0;
}

static int retry_tick(CTUI_WIDGET *self, CTUI_EVENT *event);

static void schedule_retry(CTUI_WM_VIZ_PW *capture) {
  if (!capture->retry) {
    capture->retry = ctui_timer_register(RETRY_MS, capture->widget, retry_tick);
  }
}

static int connect_core(CTUI_WM_VIZ_PW *capture) {
  capture->core = pw_context_connect(capture->context, NULL, 0);
  if (!capture->core) {
    return -1;
  }

  pw_core_add_listener(capture->core, &capture->core_listener, &CORE_EVENTS,
                       capture);
  /* no callback: update() runs after every round of the loop anyway */
  capture->graph = ctui_wm_pw_graph_new(capture->core, NULL, NULL);

  if (!capture->graph) {
    spa_hook_remove(&capture->core_listener);
    pw_core_disconnect(capture->core);
    capture->core = NULL;

    return -1;
  }

  ctui_logf(E_INF, "[CTUI_WM:VIZ] - connected to PipeWire @ tick %d\n",
            ctui_tick_advance());
  return 0;
}

/* the one visualizer per process whose timer this is */
static CTUI_WM_VIZ_PW *g_pw;

static int retry_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  (void)event;
  CTUI_WM_VIZ_PW *capture = g_pw;

  if (capture && connect_core(capture) == 0) {
    ctui_timer_cancel(capture->retry);
    capture->retry = NULL;
  }

  return 0;
}

static int on_readable(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  (void)event;
  CTUI_WM_VIZ_PW *capture = g_pw;

  if (!capture) {
    return 0;
  }

  pw_loop_enter(capture->loop);
  pw_loop_iterate(capture->loop, 0);
  pw_loop_leave(capture->loop);

  if (capture->core_gone) {
    ctui_log(E_WRN, "[CTUI_WM:VIZ] - PipeWire went away; retrying\n");
    disconnect(capture);
    schedule_retry(capture);
  }

  else if (capture->core) {
    update(capture);
  }

  return 0;
}

CTUI_WM_VIZ_PW *ctui_wm_viz_pw_start(const char *source,
                                     const CTUI_WM_VIZ_PW_CB *callbacks,
                                     CTUI_WIDGET *widget) {
  if (g_pw) {
    ctui_log(E_WRN, "[CTUI_WM:VIZ] - one visualizer per zone\n");
    return NULL;
  }

  pw_init(NULL, NULL);
  CTUI_WM_VIZ_PW *capture = calloc(1, sizeof *capture);

  snprintf(capture->source, sizeof capture->source, "%s", source ? source : "");
  capture->cb = *callbacks;
  capture->widget = widget;
  capture->loop = pw_loop_new(NULL);

  if (capture->loop) {
    /* no data thread: the stream runs on this loop, i.e. ctui's. No
     * client.conf either: of its modules a capture needs these four
     * (module-rt would add a thread and RTKit for nothing) */
    capture->context =
        pw_context_new(capture->loop,
                       pw_properties_new("context.num-data-loops", "0",
                                         PW_KEY_CONFIG_NAME, "null", NULL),
                       0);
  }

  static const char *const MODULES[] = {
      "libpipewire-module-protocol-native", "libpipewire-module-client-node",
      "libpipewire-module-adapter", "libpipewire-module-metadata"};
  for (size_t i = 0; capture->context && i < SPA_N_ELEMENTS(MODULES); i++) {
    if (!pw_context_load_module(capture->context, MODULES[i], NULL, NULL)) {
      ctui_logf(E_ERR, "[CTUI_WM:VIZ] - no %s: %s\n", MODULES[i],
                strerror(errno));
      pw_context_destroy(capture->context);
      capture->context = NULL;
    }
  }

  if (!capture->context) {
    ctui_logf(E_ERR, "[CTUI_WM:VIZ] - can't set up PipeWire: %s\n",
              strerror(errno));
    if (capture->loop) {
      pw_loop_destroy(capture->loop);
    }

    free(capture);
    return NULL;
  }

  g_pw = capture;
  capture->watch = ctui_io_watch(pw_loop_get_fd(capture->loop), CTUI_IO_READ,
                                 widget, on_readable);

  if (connect_core(capture) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:VIZ] - no PipeWire (%s); retrying\n",
              strerror(errno));
    schedule_retry(capture);
  }

  return capture;
}

void ctui_wm_viz_pw_stop(CTUI_WM_VIZ_PW *capture) {
  if (!capture) {
    return;
  }

  disconnect(capture);
  if (capture->retry) {
    ctui_timer_cancel(capture->retry);
  }

  ctui_io_unwatch(capture->watch);
  pw_context_destroy(capture->context);
  pw_loop_destroy(capture->loop);
  g_pw = NULL;
  free(capture);
}
