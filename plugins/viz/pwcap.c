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

int ctui_wm_viz_pick(const CTUI_WM_PW_NODE *nodes, int n, const char *source,
                     const char *default_sink) {
  const char *want = source && *source ? source : default_sink;
  if (!want) {
    return -1;
  }
  for (int i = 0; i < n; i++) {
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

static void stream_destroy(CTUI_WM_VIZ_PW *pw) {
  if (pw->stream) {
    spa_hook_remove(&pw->stream_listener);
    pw_stream_destroy(pw->stream);
    pw->stream = NULL;
    ctui_logf(E_INF, "[CTUI_WM:VIZ] - stopped capturing %s @ tick %d\n",
              pw->target, ctui_tick_advance());
  }
  pw->target[0] = '\0';
  if (pw->capturing) {
    pw->capturing = 0;
    pw->cb.capturing(pw->cb.data, 0);
  }
}

static void on_process(void *data) {
  CTUI_WM_VIZ_PW *pw = data;
  struct pw_buffer *b = pw_stream_dequeue_buffer(pw->stream);
  if (!b) {
    return;
  }
  struct spa_data *d = &b->buffer->datas[0];
  if (d->data && d->chunk && pw->rate > 0) {
    uint32_t off = SPA_MIN(d->chunk->offset, d->maxsize);
    uint32_t size = SPA_MIN(d->chunk->size, d->maxsize - off);
    pw->cb.samples(pw->cb.data, SPA_PTROFF(d->data, off, const float),
                   size / sizeof(float), pw->rate);
  }
  pw_stream_queue_buffer(pw->stream, b);
}

static void on_param_changed(void *data, uint32_t id,
                             const struct spa_pod *param) {
  CTUI_WM_VIZ_PW *pw = data;
  struct spa_audio_info_raw info = {0};
  if (id != SPA_PARAM_Format || !param ||
      spa_format_audio_raw_parse(param, &info) < 0) {
    return;
  }
  pw->rate = (int)info.rate;
  ctui_logf(E_INF,
            "[CTUI_WM:VIZ] - capturing %s at %d Hz, %u channel(s) @ "
            "tick %d\n",
            pw->target, pw->rate, info.channels, ctui_tick_advance());
}

static void on_stream_state(void *data, enum pw_stream_state old,
                            enum pw_stream_state state, const char *error) {
  (void)old;
  CTUI_WM_VIZ_PW *pw = data;
  if (state == PW_STREAM_STATE_ERROR) {
    ctui_logf(E_WRN, "[CTUI_WM:VIZ] - stream error: %s\n", error ? error : "?");
  }
  int on = state == PW_STREAM_STATE_STREAMING;
  if (on != pw->capturing) {
    pw->capturing = on;
    pw->cb.capturing(pw->cb.data, on);
  }
}

static const struct pw_stream_events STREAM_EVENTS = {
    PW_VERSION_STREAM_EVENTS,
    .state_changed = on_stream_state,
    .param_changed = on_param_changed,
    .process = on_process,
};

static void stream_connect(CTUI_WM_VIZ_PW *pw, const CTUI_WM_PW_NODE *n) {
  struct pw_properties *props = pw_properties_new(
      PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture",
      PW_KEY_MEDIA_ROLE, "Music", PW_KEY_APP_NAME, "ctui-wm", PW_KEY_NODE_NAME,
      "ctui-wm-viz", PW_KEY_NODE_DESCRIPTION, "ctui-wm visualizer",
      PW_KEY_TARGET_OBJECT, n->name, PW_KEY_STREAM_CAPTURE_SINK,
      n->sink ? "true" : "false",
      /* never what keeps a sink or a mic running */
      PW_KEY_NODE_PASSIVE, "true",
      /* we pick the node ourselves, again on every change */
      PW_KEY_NODE_DONT_RECONNECT, "true",
      /* asks for no smaller a quantum than the players already run at */
      PW_KEY_NODE_LATENCY, "4096/48000", NULL);
  pw->stream = pw_stream_new(pw->core, "ctui-wm visualizer", props);
  if (!pw->stream) {
    ctui_logf(E_WRN, "[CTUI_WM:VIZ] - can't make a stream: %s\n",
              strerror(errno));
    return;
  }
  snprintf(pw->target, sizeof pw->target, "%s", n->name);
  pw->rate = 0;
  pw_stream_add_listener(pw->stream, &pw->stream_listener, &STREAM_EVENTS, pw);
  uint8_t buf[256];
  struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
  /* no rate: the graph's */
  struct spa_audio_info_raw raw = {.format = SPA_AUDIO_FORMAT_F32,
                                   .channels = 1};
  raw.position[0] = SPA_AUDIO_CHANNEL_MONO;
  const struct spa_pod *params[1] = {
      spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &raw)};
  if (pw_stream_connect(pw->stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                        PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS,
                        params, 1) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:VIZ] - can't capture %s\n", n->name);
    stream_destroy(pw);
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:VIZ] - capturing %s (%s) @ tick %d\n", n->name,
            n->sink ? "a sink's monitor" : "a source", ctui_tick_advance());
}

/* the stream follows what ctui_wm_viz_pick() says, after any change */
static void update(CTUI_WM_VIZ_PW *pw) {
  CTUI_WM_PW_NODE nodes[CTUI_WM_PW_MAX_NODES];
  int count = ctui_wm_pw_graph_nodes(pw->graph, nodes, CTUI_WM_PW_MAX_NODES);
  int i = ctui_wm_viz_pick(nodes, count, pw->source,
                           ctui_wm_pw_graph_default(pw->graph, 1));
  const char *want = i >= 0 ? nodes[i].name : NULL;
  if (pw->stream && (!want || strcmp(want, pw->target) != 0)) {
    stream_destroy(pw);
  }
  if (want && !pw->stream) {
    stream_connect(pw, &nodes[i]);
  }
}

static void on_core_error(void *data, uint32_t id, int seq, int res,
                          const char *message) {
  (void)seq;
  CTUI_WM_VIZ_PW *pw = data;
  if (id == PW_ID_CORE && res == -EPIPE) {
    pw->core_gone = 1;
  }
  ctui_logf(E_WRN, "[CTUI_WM:VIZ] - PipeWire error on %u: %s\n", id,
            message ? message : "?");
}

static const struct pw_core_events CORE_EVENTS = {
    PW_VERSION_CORE_EVENTS,
    .error = on_core_error,
};

static void disconnect(CTUI_WM_VIZ_PW *pw) {
  stream_destroy(pw);
  ctui_wm_pw_graph_free(pw->graph);
  pw->graph = NULL;
  if (pw->core) {
    spa_hook_remove(&pw->core_listener);
    pw_core_disconnect(pw->core);
    pw->core = NULL;
  }
  pw->core_gone = 0;
}

static int retry_tick(CTUI_WIDGET *self, CTUI_EVENT *ev);

static void schedule_retry(CTUI_WM_VIZ_PW *pw) {
  if (!pw->retry) {
    pw->retry = ctui_timer_register(RETRY_MS, pw->widget, retry_tick);
  }
}

static int connect_core(CTUI_WM_VIZ_PW *pw) {
  pw->core = pw_context_connect(pw->context, NULL, 0);
  if (!pw->core) {
    return -1;
  }
  pw_core_add_listener(pw->core, &pw->core_listener, &CORE_EVENTS, pw);
  /* no callback: update() runs after every round of the loop anyway */
  pw->graph = ctui_wm_pw_graph_new(pw->core, NULL, NULL);
  if (!pw->graph) {
    spa_hook_remove(&pw->core_listener);
    pw_core_disconnect(pw->core);
    pw->core = NULL;
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:VIZ] - connected to PipeWire @ tick %d\n",
            ctui_tick_advance());
  return 0;
}

/* the one visualizer per process whose timer this is */
static CTUI_WM_VIZ_PW *g_pw;

static int retry_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  CTUI_WM_VIZ_PW *pw = g_pw;
  if (pw && connect_core(pw) == 0) {
    ctui_timer_cancel(pw->retry);
    pw->retry = NULL;
  }
  return 0;
}

static int on_readable(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  CTUI_WM_VIZ_PW *pw = g_pw;
  if (!pw) {
    return 0;
  }
  pw_loop_enter(pw->loop);
  pw_loop_iterate(pw->loop, 0);
  pw_loop_leave(pw->loop);
  if (pw->core_gone) {
    ctui_log(E_WRN, "[CTUI_WM:VIZ] - PipeWire went away; retrying\n");
    disconnect(pw);
    schedule_retry(pw);
  } else if (pw->core) {
    update(pw);
  }
  return 0;
}

CTUI_WM_VIZ_PW *ctui_wm_viz_pw_start(const char *source,
                                     const CTUI_WM_VIZ_PW_CB *cb,
                                     CTUI_WIDGET *widget) {
  if (g_pw) {
    ctui_log(E_WRN, "[CTUI_WM:VIZ] - one visualizer per zone\n");
    return NULL;
  }
  pw_init(NULL, NULL);
  CTUI_WM_VIZ_PW *pw = calloc(1, sizeof *pw);
  snprintf(pw->source, sizeof pw->source, "%s", source ? source : "");
  pw->cb = *cb;
  pw->widget = widget;
  pw->loop = pw_loop_new(NULL);
  if (pw->loop) {
    /* no data thread: the stream runs on this loop, i.e. ctui's. No
     * client.conf either: of its modules a capture needs these four
     * (module-rt would add a thread and RTKit for nothing) */
    pw->context =
        pw_context_new(pw->loop,
                       pw_properties_new("context.num-data-loops", "0",
                                         PW_KEY_CONFIG_NAME, "null", NULL),
                       0);
  }
  static const char *const MODULES[] = {
      "libpipewire-module-protocol-native", "libpipewire-module-client-node",
      "libpipewire-module-adapter", "libpipewire-module-metadata"};
  for (size_t i = 0; pw->context && i < SPA_N_ELEMENTS(MODULES); i++) {
    if (!pw_context_load_module(pw->context, MODULES[i], NULL, NULL)) {
      ctui_logf(E_ERR, "[CTUI_WM:VIZ] - no %s: %s\n", MODULES[i],
                strerror(errno));
      pw_context_destroy(pw->context);
      pw->context = NULL;
    }
  }
  if (!pw->context) {
    ctui_logf(E_ERR, "[CTUI_WM:VIZ] - can't set up PipeWire: %s\n",
              strerror(errno));
    if (pw->loop) {
      pw_loop_destroy(pw->loop);
    }
    free(pw);
    return NULL;
  }
  g_pw = pw;
  pw->watch = ctui_io_watch(pw_loop_get_fd(pw->loop), CTUI_IO_READ, widget,
                            on_readable);
  if (connect_core(pw) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:VIZ] - no PipeWire (%s); retrying\n",
              strerror(errno));
    schedule_retry(pw);
  }
  return pw;
}

void ctui_wm_viz_pw_stop(CTUI_WM_VIZ_PW *pw) {
  if (!pw) {
    return;
  }
  disconnect(pw);
  if (pw->retry) {
    ctui_timer_cancel(pw->retry);
  }
  ctui_io_unwatch(pw->watch);
  pw_context_destroy(pw->context);
  pw_loop_destroy(pw->loop);
  g_pw = NULL;
  free(pw);
}
