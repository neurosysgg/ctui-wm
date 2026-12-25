/* PipeWire's audio nodes and defaults, followed through the registry */
/* PipeWire's headers use POSIX locale_t: not C11 */
#define _GNU_SOURCE

#include "pwgraph.h"

#include "ctui.h"

#include <pipewire/extensions/metadata.h>
#include <pipewire/pipewire.h>
#include <spa/utils/json.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  CTUI_WM_PW_NODE node;
  struct pw_proxy *proxy;
  struct spa_hook listener;
  CTUI_WM_PW_GRAPH *g;
} NODE;

typedef struct {
  struct pw_metadata *md;
  struct spa_hook listener;
  CTUI_WM_PW_GRAPH *g;
} META;

struct CTUI_WM_PW_GRAPH {
  struct pw_core *core;
  struct pw_registry *registry;
  struct spa_hook registry_listener;
  META defaults, settings;
  void (*changed)(void *data);
  void *data;

  NODE nodes[CTUI_WM_PW_MAX_NODES];
  int node_count;
  char default_sink[128], default_source[128];
  int rate;
};

int ctui_wm_pw_default_name(const char *json, char *out, size_t cap) {
  if (!json ||
      spa_json_str_object_find(json, strlen(json), "name", out, cap) <= 0 ||
      !*out) {
    return -1;
  }

  return 0;
}

static void changed(CTUI_WM_PW_GRAPH *graph) {
  if (graph->changed) {
    graph->changed(graph->data);
  }
}

static void node_props(CTUI_WM_PW_NODE *node, const struct spa_dict *props) {
  const char *desc = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION);
  const char *ch = spa_dict_lookup(props, PW_KEY_AUDIO_CHANNELS);

  if (desc && *desc) {
    snprintf(node->desc, sizeof node->desc, "%s", desc);
  }

  if (ch) {
    node->channels = atoi(ch);
  }
}

static void on_node_info(void *data, const struct pw_node_info *info) {
  NODE *node = data;
  int running = info->state == PW_NODE_STATE_RUNNING;
  int any = running != node->node.running;

  node->node.running = running;
  if ((info->change_mask & PW_NODE_CHANGE_MASK_PROPS) && info->props) {
    node_props(&node->node, info->props);
    any = 1;
  }

  if (any) {
    changed(node->g);
  }
}

static const struct pw_node_events NODE_EVENTS = {
    PW_VERSION_NODE_EVENTS,
    .info = on_node_info,
};

static int on_defaults(void *data, uint32_t subject, const char *key,
                       const char *type, const char *value) {
  (void)type;
  CTUI_WM_PW_GRAPH *graph = ((META *)data)->g;

  if (subject != PW_ID_CORE) {
    return 0;
  }

  /* a NULL key: everything cleared */
  if (!key || strcmp(key, "default.audio.sink") == 0) {
    if (ctui_wm_pw_default_name(value, graph->default_sink,
                                sizeof graph->default_sink) != 0) {
      graph->default_sink[0] = '\0';
    }
  }

  if (!key || strcmp(key, "default.audio.source") == 0) {
    if (ctui_wm_pw_default_name(value, graph->default_source,
                                sizeof graph->default_source) != 0) {
      graph->default_source[0] = '\0';
    }
  }

  ctui_logf(E_INF, "[CTUI_WM:PW] - default sink %s, source %s @ tick %d\n",
            *graph->default_sink ? graph->default_sink : "(none)",
            *graph->default_source ? graph->default_source : "(none)",
            ctui_tick_advance());
  changed(graph);
  return 0;
}

static int on_settings(void *data, uint32_t subject, const char *key,
                       const char *type, const char *value) {
  (void)type;
  CTUI_WM_PW_GRAPH *graph = ((META *)data)->g;

  if (subject == PW_ID_CORE && (!key || strcmp(key, "clock.rate") == 0)) {
    graph->rate = value ? atoi(value) : 0;
    changed(graph);
  }

  return 0;
}

static const struct pw_metadata_events DEFAULTS_EVENTS = {
    PW_VERSION_METADATA_EVENTS,
    .property = on_defaults,
};

static const struct pw_metadata_events SETTINGS_EVENTS = {
    PW_VERSION_METADATA_EVENTS,
    .property = on_settings,
};

static void meta_bind(CTUI_WM_PW_GRAPH *graph, META *meta, uint32_t id,
                      const char *type,
                      const struct pw_metadata_events *events) {
  if (meta->md) {
    return;
  }

  meta->md =
      pw_registry_bind(graph->registry, id, type, PW_VERSION_METADATA, 0);
  if (meta->md) {
    meta->g = graph;
    pw_metadata_add_listener(meta->md, &meta->listener, events, meta);
  }
}

static void meta_free(META *meta) {
  if (meta->md) {
    spa_hook_remove(&meta->listener);
    pw_proxy_destroy((struct pw_proxy *)meta->md);
    meta->md = NULL;
  }
}

static void on_global(void *data, uint32_t id, uint32_t permissions,
                      const char *type, uint32_t version,
                      const struct spa_dict *props) {
  (void)permissions;
  (void)version;
  CTUI_WM_PW_GRAPH *graph = data;

  if (!props) {
    return;
  }

  if (strcmp(type, PW_TYPE_INTERFACE_Metadata) == 0) {
    const char *name = spa_dict_lookup(props, PW_KEY_METADATA_NAME);
    if (name && strcmp(name, "default") == 0) {
      meta_bind(graph, &graph->defaults, id, type, &DEFAULTS_EVENTS);
    }

    else if (name && strcmp(name, "settings") == 0) {
      meta_bind(graph, &graph->settings, id, type, &SETTINGS_EVENTS);
    }

    return;
  }

  if (strcmp(type, PW_TYPE_INTERFACE_Node) != 0) {
    return;
  }

  const char *cls = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
  const char *name = spa_dict_lookup(props, PW_KEY_NODE_NAME);

  /* Audio/Source/Virtual: a loopback's or a null sink's end, recorded
   * from like a mic */
  if (!cls || !name ||
      (strcmp(cls, "Audio/Sink") != 0 && strcmp(cls, "Audio/Source") != 0 &&
       strcmp(cls, "Audio/Source/Virtual") != 0)) {
    return;
  }

  int slot = 0;
  while (slot < graph->node_count && graph->nodes[slot].proxy) {
    slot++;
  }

  if (slot == CTUI_WM_PW_MAX_NODES) {
    return;
  }

  NODE *node = &graph->nodes[slot];
  memset(node, 0, sizeof *node);
  node->proxy = pw_registry_bind(graph->registry, id, type, PW_VERSION_NODE, 0);

  if (!node->proxy) {
    return;
  }

  node->g = graph;
  node->node.id = id;
  snprintf(node->node.name, sizeof node->node.name, "%s", name);
  snprintf(node->node.desc, sizeof node->node.desc, "%s", name);
  node->node.sink = strcmp(cls, "Audio/Sink") == 0;
  node_props(&node->node, props);
  pw_proxy_add_object_listener(node->proxy, &node->listener, &NODE_EVENTS,
                               node);

  if (slot == graph->node_count) {
    graph->node_count++;
  }

  changed(graph);
}

static void node_free(NODE *node) {
  if (!node->proxy) {
    return;
  }

  spa_hook_remove(&node->listener);
  pw_proxy_destroy(node->proxy);
  node->proxy = NULL;
}

static void on_global_remove(void *data, uint32_t id) {
  CTUI_WM_PW_GRAPH *graph = data;
  for (int i = 0; i < graph->node_count; i++) {
    if (graph->nodes[i].proxy && graph->nodes[i].node.id == id) {
      node_free(&graph->nodes[i]);
      changed(graph);
    }
  }
}

static const struct pw_registry_events REGISTRY_EVENTS = {
    PW_VERSION_REGISTRY_EVENTS,
    .global = on_global,
    .global_remove = on_global_remove,
};

CTUI_WM_PW_GRAPH *ctui_wm_pw_graph_new(struct pw_core *core,
                                       void (*on_changed)(void *data),
                                       void *data) {
  CTUI_WM_PW_GRAPH *graph = calloc(1, sizeof *graph);
  if (!graph) {
    return NULL;
  }

  graph->core = core;
  graph->changed = on_changed;
  graph->data = data;
  graph->registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);

  if (!graph->registry) {
    free(graph);
    return NULL;
  }

  pw_registry_add_listener(graph->registry, &graph->registry_listener,
                           &REGISTRY_EVENTS, graph);
  return graph;
}

void ctui_wm_pw_graph_free(CTUI_WM_PW_GRAPH *graph) {
  if (!graph) {
    return;
  }

  for (int i = 0; i < graph->node_count; i++) {
    node_free(&graph->nodes[i]);
  }

  meta_free(&graph->defaults);
  meta_free(&graph->settings);
  spa_hook_remove(&graph->registry_listener);
  pw_proxy_destroy((struct pw_proxy *)graph->registry);
  free(graph);
}

int ctui_wm_pw_graph_nodes(const CTUI_WM_PW_GRAPH *graph, CTUI_WM_PW_NODE *out,
                           int cap) {
  int count = 0;
  for (int i = 0; i < graph->node_count && count < cap; i++) {
    if (graph->nodes[i].proxy) {
      out[count++] = graph->nodes[i].node;
    }
  }

  return count;
}

const char *ctui_wm_pw_graph_default(const CTUI_WM_PW_GRAPH *graph, int sink) {
  const char *text = sink ? graph->default_sink : graph->default_source;
  return *text ? text : NULL;
}

int ctui_wm_pw_graph_rate(const CTUI_WM_PW_GRAPH *graph) { return graph->rate; }
