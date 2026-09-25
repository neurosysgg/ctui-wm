/* PipeWire's headers use POSIX locale_t: not C11 */
#define _GNU_SOURCE

#include "pwcap.h"

#include <pipewire/extensions/metadata.h>
#include <pipewire/impl-module.h>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <spa/utils/json.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* when PipeWire isn't there or went away: try again this often */
#define RETRY_MS 3000

/* --- the logic --- */

int ctui_wm_viz_pick(const CTUI_WM_VIZ_NODE *nodes, int n, const char *source,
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

int ctui_wm_viz_default_name(const char *json, char *out, size_t cap) {
  if (!json || spa_json_str_object_find(json, strlen(json), "name", out,
                                        cap) <= 0 ||
      !*out) {
    return -1;
  }
  return 0;
}

/* --- the connection --- */

typedef struct {
  CTUI_WM_VIZ_NODE node;
  struct pw_proxy *proxy;
  struct spa_hook listener;
} NODE;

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
  struct pw_registry *registry;
  struct spa_hook registry_listener;
  struct pw_metadata *metadata;
  struct spa_hook metadata_listener;
  int core_gone; /* torn down from the loop's own callbacks: later */

  NODE nodes[CTUI_WM_VIZ_MAX_NODES];
  int node_count;
  char default_sink[128];
  int have_default;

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
  ctui_logf(E_INF, "[CTUI_WM:VIZ] - capturing %s at %d Hz, %u channel(s) @ "
            "tick %d\n", pw->target, pw->rate, info.channels,
            ctui_tick_advance());
}

static void on_stream_state(void *data, enum pw_stream_state old,
                            enum pw_stream_state state, const char *error) {
  (void)old;
  CTUI_WM_VIZ_PW *pw = data;
  if (state == PW_STREAM_STATE_ERROR) {
    ctui_logf(E_WRN, "[CTUI_WM:VIZ] - stream error: %s\n",
              error ? error : "?");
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

static void stream_connect(CTUI_WM_VIZ_PW *pw, const CTUI_WM_VIZ_NODE *n) {
  struct pw_properties *props = pw_properties_new(
      PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture",
      PW_KEY_MEDIA_ROLE, "Music", PW_KEY_APP_NAME, "ctui-wm",
      PW_KEY_NODE_NAME, "ctui-wm-viz", PW_KEY_NODE_DESCRIPTION,
      "ctui-wm visualizer", PW_KEY_TARGET_OBJECT, n->name,
      PW_KEY_STREAM_CAPTURE_SINK, n->sink ? "true" : "false",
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
  pw_stream_add_listener(pw->stream, &pw->stream_listener, &STREAM_EVENTS,
                         pw);
  uint8_t buf[256];
  struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
  /* no rate: the graph's */
  struct spa_audio_info_raw raw = {.format = SPA_AUDIO_FORMAT_F32,
                                   .channels = 1};
  raw.position[0] = SPA_AUDIO_CHANNEL_MONO;
  const struct spa_pod *params[1] = {
      spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &raw)};
  if (pw_stream_connect(pw->stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                        PW_STREAM_FLAG_AUTOCONNECT |
                            PW_STREAM_FLAG_MAP_BUFFERS,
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
  CTUI_WM_VIZ_NODE nodes[CTUI_WM_VIZ_MAX_NODES];
  int count = 0;
  for (int i = 0; i < pw->node_count; i++) {
    if (pw->nodes[i].proxy) {
      nodes[count++] = pw->nodes[i].node;
    }
  }
  int i = ctui_wm_viz_pick(nodes, count, pw->source,
                           pw->have_default ? pw->default_sink : NULL);
  const char *want = i >= 0 ? nodes[i].name : NULL;
  if (pw->stream && (!want || strcmp(want, pw->target) != 0)) {
    stream_destroy(pw);
  }
  if (want && !pw->stream) {
    stream_connect(pw, &nodes[i]);
  }
}

static void on_node_info(void *data, const struct pw_node_info *info) {
  NODE *n = data;
  n->node.running = info->state == PW_NODE_STATE_RUNNING;
}

static const struct pw_node_events NODE_EVENTS = {
    PW_VERSION_NODE_EVENTS,
    .info = on_node_info,
};

static int on_metadata(void *data, uint32_t subject, const char *key,
                       const char *type, const char *value) {
  (void)type;
  CTUI_WM_VIZ_PW *pw = data;
  if (subject == PW_ID_CORE && (!key || strcmp(key, "default.audio.sink") == 0)) {
    pw->have_default = ctui_wm_viz_default_name(value, pw->default_sink,
                                                sizeof pw->default_sink) == 0;
    ctui_logf(E_INF, "[CTUI_WM:VIZ] - default sink: %s @ tick %d\n",
              pw->have_default ? pw->default_sink : "(none)",
              ctui_tick_advance());
  }
  return 0;
}

static const struct pw_metadata_events METADATA_EVENTS = {
    PW_VERSION_METADATA_EVENTS,
    .property = on_metadata,
};

static void on_global(void *data, uint32_t id, uint32_t permissions,
                      const char *type, uint32_t version,
                      const struct spa_dict *props) {
  (void)permissions;
  (void)version;
  CTUI_WM_VIZ_PW *pw = data;
  if (!props) {
    return;
  }
  if (strcmp(type, PW_TYPE_INTERFACE_Metadata) == 0) {
    const char *name = spa_dict_lookup(props, PW_KEY_METADATA_NAME);
    if (!pw->metadata && name && strcmp(name, "default") == 0) {
      pw->metadata = pw_registry_bind(pw->registry, id, type,
                                      PW_VERSION_METADATA, 0);
      if (pw->metadata) {
        pw_metadata_add_listener(pw->metadata, &pw->metadata_listener,
                                 &METADATA_EVENTS, pw);
      }
    }
    return;
  }
  if (strcmp(type, PW_TYPE_INTERFACE_Node) != 0) {
    return;
  }
  const char *cls = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
  const char *name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
  if (!cls || !name ||
      (strcmp(cls, "Audio/Sink") != 0 && strcmp(cls, "Audio/Source") != 0)) {
    return;
  }
  int slot = 0;
  while (slot < pw->node_count && pw->nodes[slot].proxy) {
    slot++;
  }
  if (slot == CTUI_WM_VIZ_MAX_NODES) {
    return;
  }
  NODE *n = &pw->nodes[slot];
  memset(n, 0, sizeof *n);
  n->proxy = pw_registry_bind(pw->registry, id, type, PW_VERSION_NODE, 0);
  if (!n->proxy) {
    return;
  }
  n->node.id = id;
  snprintf(n->node.name, sizeof n->node.name, "%s", name);
  n->node.sink = strcmp(cls, "Audio/Sink") == 0;
  pw_proxy_add_object_listener(n->proxy, &n->listener, &NODE_EVENTS, n);
  if (slot == pw->node_count) {
    pw->node_count++;
  }
}

static void node_free(NODE *n) {
  if (!n->proxy) {
    return;
  }
  spa_hook_remove(&n->listener);
  pw_proxy_destroy(n->proxy);
}

static void on_global_remove(void *data, uint32_t id) {
  CTUI_WM_VIZ_PW *pw = data;
  for (int i = 0; i < pw->node_count; i++) {
    if (pw->nodes[i].proxy && pw->nodes[i].node.id == id) {
      node_free(&pw->nodes[i]);
      pw->nodes[i].proxy = NULL;
    }
  }
}

static const struct pw_registry_events REGISTRY_EVENTS = {
    PW_VERSION_REGISTRY_EVENTS,
    .global = on_global,
    .global_remove = on_global_remove,
};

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
  for (int i = 0; i < pw->node_count; i++) {
    node_free(&pw->nodes[i]);
  }
  pw->node_count = 0;
  pw->have_default = 0;
  if (pw->metadata) {
    spa_hook_remove(&pw->metadata_listener);
    pw_proxy_destroy((struct pw_proxy *)pw->metadata);
    pw->metadata = NULL;
  }
  if (pw->registry) {
    spa_hook_remove(&pw->registry_listener);
    pw_proxy_destroy((struct pw_proxy *)pw->registry);
    pw->registry = NULL;
  }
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
  pw->registry = pw_core_get_registry(pw->core, PW_VERSION_REGISTRY, 0);
  pw_registry_add_listener(pw->registry, &pw->registry_listener,
                           &REGISTRY_EVENTS, pw);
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
    pw->context = pw_context_new(
        pw->loop,
        pw_properties_new("context.num-data-loops", "0", PW_KEY_CONFIG_NAME,
                          "null", NULL),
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
