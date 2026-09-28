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

static void changed(CTUI_WM_PW_GRAPH *g) {
  if (g->changed) {
    g->changed(g->data);
  }
}

static void node_props(CTUI_WM_PW_NODE *n, const struct spa_dict *props) {
  const char *desc = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION);
  const char *ch = spa_dict_lookup(props, PW_KEY_AUDIO_CHANNELS);
  if (desc && *desc) {
    snprintf(n->desc, sizeof n->desc, "%s", desc);
  }
  if (ch) {
    n->channels = atoi(ch);
  }
}

static void on_node_info(void *data, const struct pw_node_info *info) {
  NODE *n = data;
  int running = info->state == PW_NODE_STATE_RUNNING;
  int any = running != n->node.running;
  n->node.running = running;
  if ((info->change_mask & PW_NODE_CHANGE_MASK_PROPS) && info->props) {
    node_props(&n->node, info->props);
    any = 1;
  }
  if (any) {
    changed(n->g);
  }
}

static const struct pw_node_events NODE_EVENTS = {
    PW_VERSION_NODE_EVENTS,
    .info = on_node_info,
};

static int on_defaults(void *data, uint32_t subject, const char *key,
                       const char *type, const char *value) {
  (void)type;
  CTUI_WM_PW_GRAPH *g = ((META *)data)->g;
  if (subject != PW_ID_CORE) {
    return 0;
  }
  /* a NULL key: everything cleared */
  if (!key || strcmp(key, "default.audio.sink") == 0) {
    if (ctui_wm_pw_default_name(value, g->default_sink,
                                sizeof g->default_sink) != 0) {
      g->default_sink[0] = '\0';
    }
  }
  if (!key || strcmp(key, "default.audio.source") == 0) {
    if (ctui_wm_pw_default_name(value, g->default_source,
                                sizeof g->default_source) != 0) {
      g->default_source[0] = '\0';
    }
  }
  ctui_logf(E_INF, "[CTUI_WM:PW] - default sink %s, source %s @ tick %d\n",
            *g->default_sink ? g->default_sink : "(none)",
            *g->default_source ? g->default_source : "(none)",
            ctui_tick_advance());
  changed(g);
  return 0;
}

static int on_settings(void *data, uint32_t subject, const char *key,
                       const char *type, const char *value) {
  (void)type;
  CTUI_WM_PW_GRAPH *g = ((META *)data)->g;
  if (subject == PW_ID_CORE && (!key || strcmp(key, "clock.rate") == 0)) {
    g->rate = value ? atoi(value) : 0;
    changed(g);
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

static void meta_bind(CTUI_WM_PW_GRAPH *g, META *m, uint32_t id,
                      const char *type,
                      const struct pw_metadata_events *events) {
  if (m->md) {
    return;
  }
  m->md = pw_registry_bind(g->registry, id, type, PW_VERSION_METADATA, 0);
  if (m->md) {
    m->g = g;
    pw_metadata_add_listener(m->md, &m->listener, events, m);
  }
}

static void meta_free(META *m) {
  if (m->md) {
    spa_hook_remove(&m->listener);
    pw_proxy_destroy((struct pw_proxy *)m->md);
    m->md = NULL;
  }
}

static void on_global(void *data, uint32_t id, uint32_t permissions,
                      const char *type, uint32_t version,
                      const struct spa_dict *props) {
  (void)permissions;
  (void)version;
  CTUI_WM_PW_GRAPH *g = data;
  if (!props) {
    return;
  }
  if (strcmp(type, PW_TYPE_INTERFACE_Metadata) == 0) {
    const char *name = spa_dict_lookup(props, PW_KEY_METADATA_NAME);
    if (name && strcmp(name, "default") == 0) {
      meta_bind(g, &g->defaults, id, type, &DEFAULTS_EVENTS);
    } else if (name && strcmp(name, "settings") == 0) {
      meta_bind(g, &g->settings, id, type, &SETTINGS_EVENTS);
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
  while (slot < g->node_count && g->nodes[slot].proxy) {
    slot++;
  }
  if (slot == CTUI_WM_PW_MAX_NODES) {
    return;
  }
  NODE *n = &g->nodes[slot];
  memset(n, 0, sizeof *n);
  n->proxy = pw_registry_bind(g->registry, id, type, PW_VERSION_NODE, 0);
  if (!n->proxy) {
    return;
  }
  n->g = g;
  n->node.id = id;
  snprintf(n->node.name, sizeof n->node.name, "%s", name);
  snprintf(n->node.desc, sizeof n->node.desc, "%s", name);
  n->node.sink = strcmp(cls, "Audio/Sink") == 0;
  node_props(&n->node, props);
  pw_proxy_add_object_listener(n->proxy, &n->listener, &NODE_EVENTS, n);
  if (slot == g->node_count) {
    g->node_count++;
  }
  changed(g);
}

static void node_free(NODE *n) {
  if (!n->proxy) {
    return;
  }
  spa_hook_remove(&n->listener);
  pw_proxy_destroy(n->proxy);
  n->proxy = NULL;
}

static void on_global_remove(void *data, uint32_t id) {
  CTUI_WM_PW_GRAPH *g = data;
  for (int i = 0; i < g->node_count; i++) {
    if (g->nodes[i].proxy && g->nodes[i].node.id == id) {
      node_free(&g->nodes[i]);
      changed(g);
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
  CTUI_WM_PW_GRAPH *g = calloc(1, sizeof *g);
  if (!g) {
    return NULL;
  }
  g->core = core;
  g->changed = on_changed;
  g->data = data;
  g->registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
  if (!g->registry) {
    free(g);
    return NULL;
  }
  pw_registry_add_listener(g->registry, &g->registry_listener, &REGISTRY_EVENTS,
                           g);
  return g;
}

void ctui_wm_pw_graph_free(CTUI_WM_PW_GRAPH *g) {
  if (!g) {
    return;
  }
  for (int i = 0; i < g->node_count; i++) {
    node_free(&g->nodes[i]);
  }
  meta_free(&g->defaults);
  meta_free(&g->settings);
  spa_hook_remove(&g->registry_listener);
  pw_proxy_destroy((struct pw_proxy *)g->registry);
  free(g);
}

int ctui_wm_pw_graph_nodes(const CTUI_WM_PW_GRAPH *g, CTUI_WM_PW_NODE *out,
                           int cap) {
  int n = 0;
  for (int i = 0; i < g->node_count && n < cap; i++) {
    if (g->nodes[i].proxy) {
      out[n++] = g->nodes[i].node;
    }
  }
  return n;
}

const char *ctui_wm_pw_graph_default(const CTUI_WM_PW_GRAPH *g, int sink) {
  const char *s = sink ? g->default_sink : g->default_source;
  return *s ? s : NULL;
}

int ctui_wm_pw_graph_rate(const CTUI_WM_PW_GRAPH *g) { return g->rate; }
