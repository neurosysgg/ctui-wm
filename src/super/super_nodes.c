/* control nodes (the config's "nodes"; notes/nodes.md n3): the shell's
 * state and actions as typed files under ctui-nodefs's mount,
 * $XDG_RUNTIME_DIR/nodes/by-name/ctui-wm/. The daemon is a child of ours,
 * started and stopped like ctui-remote; the table is ctui's (node/node.h),
 * kept up to date where each service already broadcasts its state over
 * the hub, so a file and a widget see the same thing at the same time.
 * Writes go to the same entry points the hub's commands call (the
 * services' own functions), so their errors reach the writer:
 *
 *   reload                                  trigger
 *   notify/new                              trigger "SUMMARY\nBODY" -> id
 *   notify/clear                            trigger
 *   notify/<id>/{app,summary,body,actions}  strings
 *   notify/<id>/urgency                     enum low/normal/critical
 *   notify/<id>/{dismiss,invoke}            triggers (invoke: an action key)
 *   volume/{sink,source}/{level,mute,device} int %, bool, string
 *   media/<player>/{identity,title,artist}  strings
 *   media/<player>/status                   enum Playing/Paused/Stopped
 *   media/<player>/{play,pause,play-pause,next,previous,stop}  triggers
 *   windows/<id>/{app,title,output}         strings
 *   windows/<id>/{focused,minimized}        bools
 *   windows/<id>/{focus,minimize,close}     triggers
 *   zones/<screen>/<zone>/{x,y,w,h}         int px, a batch as one edit
 *   layout/unsaved, layout/{save,revert}    bool, triggers
 *   vpn/state                               enum
 *   vpn/{country,city,hostname,message}     strings
 *   vpn/{on,off,connect,disconnect,reconnect}  triggers
 *
 * Collections are keyed by their owners' ids (a notification's, the
 * window list's, the player's bus name), never by position. */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "base/spawn.h"

#include <errno.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>

/* a dropped daemon (or one just started, not listening yet) is tried
 * again this often */
#define NODES_RETRY_MS 500

/* --- types --- */

static const CTUI_NODE_TYPE T_STR = {.kind = CTUI_NODE_STRING};
static const CTUI_NODE_TYPE T_BOOL = {.kind = CTUI_NODE_BOOL};
static const CTUI_NODE_TYPE T_TRIG = {.kind = CTUI_NODE_TRIGGER,
                                      .flags = CTUI_NODE_WRITABLE};
static const CTUI_NODE_TYPE T_PERCENT = {.kind = CTUI_NODE_INT,
                                         .unit = "%",
                                         .min = 0,
                                         .max = CTUI_WM_VOLUME_LIMIT,
                                         .flags = CTUI_NODE_WRITABLE |
                                                  CTUI_NODE_CLAMP};
static const CTUI_NODE_TYPE T_MUTE = {.kind = CTUI_NODE_BOOL,
                                      .flags = CTUI_NODE_WRITABLE};
/* no range in the type: what fits is the zone's screen's (on_check) */
static const CTUI_NODE_TYPE T_PX = {.kind = CTUI_NODE_INT,
                                    .unit = "px",
                                    .min = 1,
                                    .max = 0,
                                    .flags = CTUI_NODE_WRITABLE};

static const char *const STATUS_LABELS[] = {"Playing", "Paused", "Stopped",
                                            NULL};
static const CTUI_NODE_TYPE T_STATUS = {
    .kind = CTUI_NODE_ENUM, .labels = STATUS_LABELS, .def = 2};
static const char *const URGENCY_LABELS[] = {"low", "normal", "critical", NULL};
static const CTUI_NODE_TYPE T_URGENCY = {
    .kind = CTUI_NODE_ENUM, .labels = URGENCY_LABELS, .def = 1};
static const char *const VPN_LABELS[] = {
    "unknown",       "missing",      "off",        "starting",
    "stopping",      "disconnected", "connecting", "connected",
    "disconnecting", "error",        NULL};
static const CTUI_NODE_TYPE T_VPN = {.kind = CTUI_NODE_ENUM,
                                     .labels = VPN_LABELS};

/* --- paths --- */

/* `text` as one path component: the characters a node name allows
 * ([A-Za-z0-9_.:+@-]) kept, braces dropped (KWin's "{uuid}"), anything
 * else '_'; never empty, never a leading '.' */
static void component(char *out, size_t cap, const char *text) {
  size_t count = 0;
  for (; text && *text && count + 1 < cap && count < CTUI_NODE_NAME_MAX;
       text++) {
    unsigned char ch = (unsigned char)*text;
    if (ch == '{' || ch == '}') {
      continue;
    }

    int ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
             (ch >= '0' && ch <= '9') || strchr("_.:+@-", ch);
    out[count] = ok && !(count == 0 && ch == '.') ? (char)ch : '_';
    count++;
  }

  if (count == 0 && cap > 1) {
    out[count++] = '_';
  }

  out[count] = '\0';
}

/* path's component i (0-based) into out; 0, or -1 if there's none */
static int path_part(const char *path, int i, char *out, size_t cap) {
  for (; i > 0 && path; i--) {
    path = strchr(path, '/');
    path = path ? path + 1 : NULL;
  }

  if (!path) {
    return -1;
  }

  size_t len = strcspn(path, "/");
  if (len >= cap) {
    return -1;
  }

  memcpy(out, path, len);
  out[len] = '\0';
  return 0;
}

/* the last component */
static const char *path_leaf(const char *path) {
  const char *slash = strrchr(path, '/');
  return slash ? slash + 1 : path;
}

/* --- the table --- */

static CTUI_NODE *find(SUPER *super, const char *path) {
  return ctui_nodes_find(super->nodes.ns, path);
}

/* the node at prefix/leaf, published with type and ops if it isn't yet */
static CTUI_NODE *node_at(SUPER *super, const char *prefix, const char *leaf,
                          const CTUI_NODE_TYPE *type,
                          const CTUI_NODE_OPS *ops) {
  char path[CTUI_NODE_PATH_MAX + 1];
  snprintf(path, sizeof path, "%s/%s", prefix, leaf);
  CTUI_NODE *node = find(super, path);

  return node ? node
              : ctui_node_publish(super->nodes.ns, path, type, ops, super);
}

/* a string node set to `text`, cut to a node's size at a UTF-8 boundary */
static void set_str(CTUI_NODE *node, const char *text) {
  if (!node) {
    return;
  }

  text = text ? text : "";
  size_t len = strlen(text);

  if (len <= CTUI_NODE_TEXT_MAX) {
    ctui_node_set_str(node, text);
    return;
  }

  len = CTUI_NODE_TEXT_MAX;
  while (len > 0 && ((unsigned char)text[len] & 0xC0) == 0x80) {
    len--;
  }

  char *cut = strndup(text, len);
  if (cut) {
    ctui_node_set_str(node, cut);
    free(cut);
  }
}

/* the ids a collection had at its last sync, to remove the ones gone */
static void ids_free(CTUI_WM_SUPER_NODE_IDS *ids) {
  for (int i = 0; i < ids->n; i++) {
    free(ids->v[i]);
  }

  free(ids->v);
  memset(ids, 0, sizeof *ids);
}

static int ids_has(const CTUI_WM_SUPER_NODE_IDS *ids, const char *id) {
  for (int i = 0; i < ids->n; i++) {
    if (strcmp(ids->v[i], id) == 0) {
      return 1;
    }
  }

  return 0;
}

static void ids_add(CTUI_WM_SUPER_NODE_IDS *ids, const char *id) {
  if (ids_has(ids, id)) {
    return;
  }

  if (ids->n == ids->cap) {
    int cap = ids->cap ? ids->cap * 2 : 16;
    char **values = realloc(ids->v, (size_t)cap * sizeof *values);

    if (!values) {
      return;
    }

    ids->v = values;
    ids->cap = cap;
  }

  char *dup = strdup(id);
  if (dup) {
    ids->v[ids->n++] = dup;
  }
}

/* every item of old missing from now removed (prefix/ID/...), and now
 * kept as the next sync's old */
static void ids_retire(SUPER *super, const char *prefix,
                       CTUI_WM_SUPER_NODE_IDS *old,
                       CTUI_WM_SUPER_NODE_IDS *now) {
  for (int i = 0; i < old->n; i++) {
    if (!ids_has(now, old->v[i])) {
      char path[CTUI_NODE_PATH_MAX + 1];
      snprintf(path, sizeof path, "%s/%s", prefix, old->v[i]);
      ctui_nodes_remove_under(super->nodes.ns, path);
    }
  }

  ids_free(old);
  *old = *now;
}

/* --- reload --- */

static int reload_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                        CTUI_BUF *reply, void *user) {
  (void)node;
  (void)value;
  (void)reply;
  (void)user;
  ctui_logf(E_INF, "[CTUI_WM:NODES] - reload asked through the files\n");
  kill(getpid(), SIGHUP);

  return 0;
}
static const CTUI_NODE_OPS RELOAD_OPS = {.on_write = reload_write};

/* --- notifications --- */

static int notify_new_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                            CTUI_BUF *reply, void *user) {
  (void)node;
  SUPER *super = user;

  if (!super->notify_on) {
    return ENODEV;
  }

  /* "SUMMARY\nBODY": the first line is the summary */
  const char *newline = memchr(value->s, '\n', value->len);
  char *summary =
      strndup(value->s, newline ? (size_t)(newline - value->s) : value->len);

  if (!summary) {
    return ENOMEM;
  }

  CTUI_WM_NOTE_SPEC spec = {.app = "nodes",
                            .summary = summary,
                            .body = newline ? newline + 1 : "",
                            .urgency = 1,
                            .timeout_ms = -1};
  unsigned id =
      ctui_wm_notify_add(&super->notify, &spec, ctui_wm_super_now_ms());

  free(summary);
  if (reply) {
    char text[16];
    int len = snprintf(text, sizeof text, "%u", id);

    ctui_buf_add(reply, text, (size_t)len);
  }

  return 0;
}
static const CTUI_NODE_OPS NOTIFY_NEW_OPS = {.on_write = notify_new_write};

static int notify_clear_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                              CTUI_BUF *reply, void *user) {
  (void)node;
  (void)value;
  (void)reply;
  SUPER *super = user;

  if (!super->notify_on) {
    return ENODEV;
  }

  ctui_wm_notify_clear(&super->notify);
  return 0;
}
static const CTUI_NODE_OPS NOTIFY_CLEAR_OPS = {.on_write = notify_clear_write};

/* notify/<id>/dismiss and .../invoke (its argument the action's key,
 * empty: "default", clicking the note) */
static int notify_item_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                             CTUI_BUF *reply, void *user) {
  (void)reply;
  SUPER *super = user;
  char part[32];

  if (!super->notify_on ||
      path_part(ctui_node_path(node), 1, part, sizeof part)) {
    return ENODEV;
  }

  unsigned id = (unsigned)strtoul(part, NULL, 10);
  if (strcmp(path_leaf(ctui_node_path(node)), "dismiss") == 0) {
    return ctui_wm_notify_close(&super->notify, id, CTUI_WM_CLOSED_DISMISSED)
               ? ENOENT
               : 0;
  }

  const char *key = value->len ? value->s : "default";
  if (!ctui_wm_notify_get(&super->notify, id)) {
    return ENOENT;
  }

  ctui_wm_super_dev_note_action(super, id, key);
  return ctui_wm_notify_invoke(&super->notify, id, key) ? EINVAL : 0;
}
static const CTUI_NODE_OPS NOTIFY_ITEM_OPS = {.on_write = notify_item_write};

static void sync_notify(SUPER *super) {
  CTUI_NODES *ns = super->nodes.ns;
  CTUI_WM_SUPER_NODE_IDS now = {0};

  if (!super->notify_on) {
    ctui_nodes_remove_under(ns, "notify");
    ids_free(&super->nodes.notes);
    return;
  }

  node_at(super, "notify", "new", &T_TRIG, &NOTIFY_NEW_OPS);
  node_at(super, "notify", "clear", &T_TRIG, &NOTIFY_CLEAR_OPS);

  for (int i = 0; i < super->notify.count; i++) {
    const CTUI_WM_NOTE *note = &super->notify.notes[i];
    char id[16];
    char dir[32];

    snprintf(id, sizeof id, "%u", note->id);
    snprintf(dir, sizeof dir, "notify/%s", id);
    ids_add(&now, id);
    set_str(node_at(super, dir, "app", &T_STR, NULL), note->app);
    set_str(node_at(super, dir, "summary", &T_STR, NULL), note->summary);
    set_str(node_at(super, dir, "body", &T_STR, NULL), note->body);
    CTUI_BUF acts = {0};

    for (int action_at = 0; action_at < note->action_count; action_at++) {
      ctui_buf_printf(&acts, "%s%s %s", action_at ? "\n" : "",
                      note->actions[2 * action_at],
                      note->actions[2 * action_at + 1]);
    }

    set_str(node_at(super, dir, "actions", &T_STR, NULL), acts.s ? acts.s : "");
    free(acts.s);
    CTUI_NODE *node = node_at(super, dir, "urgency", &T_URGENCY, NULL);

    if (node && note->urgency >= 0 && note->urgency <= 2) {
      ctui_node_set_enum(node, (unsigned)note->urgency);
    }

    node_at(super, dir, "dismiss", &T_TRIG, &NOTIFY_ITEM_OPS);
    node_at(super, dir, "invoke", &T_TRIG, &NOTIFY_ITEM_OPS);
  }

  ids_retire(super, "notify", &super->nodes.notes, &now);
}

/* --- volume --- */

/* the default device of the kind a volume/KIND/... path names */
static CTUI_WM_AUDIO *volume_device(SUPER *super, const CTUI_NODE *node) {
  char kind[16];
  if (!super->volume_on ||
      path_part(ctui_node_path(node), 1, kind, sizeof kind)) {
    return NULL;
  }

  CTUI_WM_AUDIO_KIND audio_kind =
      strcmp(kind, "sink") == 0 ? CTUI_WM_AUDIO_SINK : CTUI_WM_AUDIO_SOURCE;
  for (int i = 0; i < super->volume.count; i++) {
    CTUI_WM_AUDIO *item = &super->volume.items[i];
    if (item->kind == audio_kind && item->is_default) {
      return item;
    }
  }

  return NULL;
}

static int volume_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                        CTUI_BUF *reply, void *user) {
  (void)reply;
  SUPER *super = user;
  CTUI_WM_AUDIO *audio = volume_device(super, node);

  if (!audio) {
    return ENODEV;
  }

  const char *kind = audio->kind == CTUI_WM_AUDIO_SINK ? "sink" : "source";
  char *name = strdup(audio->name); /* the command may change the store */

  if (!name) {
    return ENOMEM;
  }

  int result;
  if (strcmp(path_leaf(ctui_node_path(node)), "mute") == 0) {
    result =
        !value->b == !audio->mute
            ? 0
            : ctui_wm_volume_command(&super->volume, "mute", kind, name, 0, 0);
  }

  else {
    result = ctui_wm_volume_command(&super->volume, "set", kind, name,
                                    (int)value->i, 0);
  }

  free(name);
  return result ? EINVAL : 0;
}
static const CTUI_NODE_OPS VOLUME_OPS = {.on_write = volume_write};

static void sync_volume_kind(SUPER *super, CTUI_WM_AUDIO_KIND audio_kind,
                             const char *dir) {
  const CTUI_WM_AUDIO *def = NULL;
  for (int i = 0; super->volume_on && i < super->volume.count && !def; i++) {
    const CTUI_WM_AUDIO *item = &super->volume.items[i];
    def = item->kind == audio_kind && item->is_default ? item : NULL;
  }

  if (!def) {
    ctui_nodes_remove_under(super->nodes.ns, dir);
    return;
  }

  int pct = def->percent < 0                      ? 0
            : def->percent > CTUI_WM_VOLUME_LIMIT ? CTUI_WM_VOLUME_LIMIT
                                                  : def->percent;
  CTUI_NODE *level = node_at(super, dir, "level", &T_PERCENT, &VOLUME_OPS);

  if (level) {
    ctui_node_set_int(level, pct);
  }

  CTUI_NODE *mute = node_at(super, dir, "mute", &T_MUTE, &VOLUME_OPS);
  if (mute) {
    ctui_node_set_bool(mute, def->mute);
  }

  set_str(node_at(super, dir, "device", &T_STR, NULL), def->label);
}

static void sync_volume(SUPER *super) {
  sync_volume_kind(super, CTUI_WM_AUDIO_SINK, "volume/sink");
  sync_volume_kind(super, CTUI_WM_AUDIO_SOURCE, "volume/source");
}

/* --- media players --- */

#define MPRIS_PREFIX "org.mpris.MediaPlayer2."

static void player_component(const CTUI_WM_PLAYER *player, char *out,
                             size_t cap) {
  const char *name = player->name ? player->name : "";
  if (strncmp(name, MPRIS_PREFIX, strlen(MPRIS_PREFIX)) == 0) {
    name += strlen(MPRIS_PREFIX);
  }

  component(out, cap, name);
}

static int media_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                       CTUI_BUF *reply, void *user) {
  (void)value;
  (void)reply;
  SUPER *super = user;
  char part[CTUI_NODE_NAME_MAX + 1];
  char mine[CTUI_NODE_NAME_MAX + 1];

  if (!super->media_on ||
      path_part(ctui_node_path(node), 1, part, sizeof part)) {
    return ENODEV;
  }

  for (int i = 0; i < super->media.count; i++) {
    player_component(&super->media.players[i], mine, sizeof mine);
    if (strcmp(mine, part) == 0) {
      return ctui_wm_media_action(&super->media, super->media.players[i].name,
                                  path_leaf(ctui_node_path(node)))
                 ? EINVAL
                 : 0;
    }
  }

  return ENOENT;
}
static const CTUI_NODE_OPS MEDIA_OPS = {.on_write = media_write};

static void sync_media(SUPER *super) {
  static const char *const ACTIONS[] = {"play", "pause",    "play-pause",
                                        "next", "previous", "stop"};
  CTUI_WM_SUPER_NODE_IDS now = {0};

  for (int i = 0; super->media_on && i < super->media.count; i++) {
    const CTUI_WM_PLAYER *player = &super->media.players[i];
    char id[CTUI_NODE_NAME_MAX + 1];
    char dir[CTUI_NODE_PATH_MAX + 1];

    player_component(player, id, sizeof id);
    if (ids_has(&now, id)) {
      continue; /* two names that read alike: the first one */
    }

    ids_add(&now, id);
    snprintf(dir, sizeof dir, "media/%s", id);
    set_str(node_at(super, dir, "identity", &T_STR, NULL), player->identity);
    set_str(node_at(super, dir, "title", &T_STR, NULL), player->title);
    set_str(node_at(super, dir, "artist", &T_STR, NULL), player->artist);
    CTUI_NODE *st = node_at(super, dir, "status", &T_STATUS, NULL);
    const char *text = player->status ? player->status : "";

    if (st) {
      ctui_node_set_enum(st, strcmp(text, "Playing") == 0  ? 0
                             : strcmp(text, "Paused") == 0 ? 1
                                                           : 2);
    }

    for (size_t art_at = 0; art_at < sizeof ACTIONS / sizeof *ACTIONS;
         art_at++) {
      node_at(super, dir, ACTIONS[art_at], &T_TRIG, &MEDIA_OPS);
    }
  }

  ids_retire(super, "media", &super->nodes.players, &now);
}

/* --- windows --- */

static int window_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                        CTUI_BUF *reply, void *user) {
  (void)value;
  (void)reply;
  SUPER *super = user;
  char part[CTUI_NODE_NAME_MAX + 1];
  char mine[CTUI_NODE_NAME_MAX + 1];

  if (!super->windows_on ||
      path_part(ctui_node_path(node), 1, part, sizeof part)) {
    return ENODEV;
  }

  const char *leaf = path_leaf(ctui_node_path(node));
  const char *action = strcmp(leaf, "focus") == 0 ? "activate" : leaf;

  for (int i = 0; i < super->windows.count; i++) {
    component(mine, sizeof mine, super->windows.windows[i].id);
    if (strcmp(mine, part) == 0) {
      return ctui_wm_windows_command(&super->windows, action,
                                     super->windows.windows[i].id)
                 ? EOPNOTSUPP
                 : 0;
    }
  }

  return ENOENT;
}
static const CTUI_NODE_OPS WINDOW_OPS = {.on_write = window_write};

static void sync_windows(SUPER *super) {
  CTUI_WM_SUPER_NODE_IDS now = {0};
  const CTUI_WM_WINDOWS *windows = &super->windows;

  for (int i = 0; super->windows_on && i < windows->count; i++) {
    const CTUI_WM_WINDOW *w = &windows->windows[i];
    char id[CTUI_NODE_NAME_MAX + 1];
    char dir[CTUI_NODE_PATH_MAX + 1];

    component(id, sizeof id, w->id);
    if (ids_has(&now, id)) {
      continue;
    }

    ids_add(&now, id);
    snprintf(dir, sizeof dir, "windows/%s", id);
    set_str(node_at(super, dir, "app", &T_STR, NULL),
            w->app && w->app[0] ? w->app : w->cls);
    set_str(node_at(super, dir, "title", &T_STR, NULL), w->caption);
    set_str(node_at(super, dir, "output", &T_STR, NULL), w->output);
    CTUI_NODE *node = node_at(super, dir, "focused", &T_BOOL, NULL);

    if (node) {
      ctui_node_set_bool(node, !windows->term_focused && windows->active &&
                                   strcmp(windows->active, w->id) == 0);
    }

    CTUI_NODE *minimized = node_at(super, dir, "minimized", &T_BOOL, NULL);
    if (minimized) {
      ctui_node_set_bool(minimized, w->minimized);
    }

    node_at(super, dir, "focus", &T_TRIG, &WINDOW_OPS);
    node_at(super, dir, "minimize", &T_TRIG, &WINDOW_OPS);
    node_at(super, dir, "close", &T_TRIG, &WINDOW_OPS);
  }

  ids_retire(super, "windows", &super->nodes.windows, &now);
}

/* --- zones and the layout --- */

static const char *const ZONE_FIELDS[] = {"x", "y", "w", "h"};

/* the running (non-backdrop) zone a zones/SCREEN/ZONE/... path names */
static CHILD *zone_child(SUPER *super, const CTUI_NODE *node) {
  char screen[CTUI_NODE_NAME_MAX + 1];
  char zone[CTUI_NODE_NAME_MAX + 1];
  char mine[CTUI_NODE_NAME_MAX + 1];

  if (path_part(ctui_node_path(node), 1, screen, sizeof screen) ||
      path_part(ctui_node_path(node), 2, zone, sizeof zone)) {
    return NULL;
  }

  for (int i = 0; i < super->child_count; i++) {
    CHILD *child = &super->children[i];
    if (child->cfg->backdrop || child->parked) {
      continue;
    }

    char text[CTUI_NODE_NAME_MAX + 1];
    component(text, sizeof text, child->screen);
    component(mine, sizeof mine, child->zone);

    if (strcmp(text, screen) == 0 && strcmp(mine, zone) == 0) {
      return child;
    }
  }

  return NULL;
}

static int zone_field(const CTUI_NODE *node) {
  const char *leaf = path_leaf(ctui_node_path(node));
  for (int i = 0; i < 4; i++) {
    if (strcmp(leaf, ZONE_FIELDS[i]) == 0) {
      return i;
    }
  }

  return -1;
}

/* the rect a zone will have once the edits owed so far are applied */
static CTUI_WM_RECT zone_planned(const SUPER *super, const CHILD *child) {
  for (int i = 0; i < super->nodes.edit_count; i++) {
    if (super->nodes.edits[i].child == child) {
      return super->nodes.edits[i].rect;
    }
  }

  return child->rect;
}

static int *rect_field(CTUI_WM_RECT *rect, int field) {
  return field == 0   ? &rect->x
         : field == 1 ? &rect->y
         : field == 2 ? &rect->w
                      : &rect->h;
}

/* each field on its own: inside the zone's screen, at least a pixel wide
 * and high. The rect as a whole is fitted once a dispatch's writes are in
 * (zones_flush): a batch moving and shrinking a zone is checked line by
 * line before any of it is applied, so a check can't see the rest */
static int zone_check(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                      void *user) {
  SUPER *super = user;
  const CHILD *child = zone_child(super, node);
  int field = zone_field(node);

  if (!child || field < 0) {
    return ENOENT;
  }

  return value->i < (field < 2 ? 0 : 1) ||
                 value->i > (field % 2 ? child->out_h : child->out_w)
             ? ERANGE
             : 0;
}

static int zone_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                      CTUI_BUF *reply, void *user) {
  (void)reply;
  SUPER *super = user;
  int err = zone_check(node, value, user);

  if (err) {
    return err;
  }

  CHILD *child = zone_child(super, node);
  int at = 0;

  while (at < super->nodes.edit_count &&
         super->nodes.edits[at].child != child) {
    at++;
  }

  if (at == super->nodes.edit_count) {
    if (super->nodes.edit_count >= CTUI_WM_SUPER_NODE_EDITS) {
      return EBUSY; /* more zones in one write than a screen holds */
    }

    super->nodes.edits[at].child = child;
    super->nodes.edits[at].rect = child->rect;
    super->nodes.edit_count++;
  }

  *rect_field(&super->nodes.edits[at].rect, zone_field(node)) = (int)value->i;
  return 0;
}
static const CTUI_NODE_OPS ZONE_OPS = {.on_write = zone_write,
                                       .on_check = zone_check};

/* the edits a dispatch collected, as one layout edit per screen: what the
 * layout editor sends ({"cmd":"layout","action":"set","screen","zones"}) */
static void zones_flush(SUPER *super) {
  while (super->nodes.edit_count > 0) {
    const char *screen = super->nodes.edits[0].child->screen;
    CTUI_BUF buf = {0};

    ctui_buf_printf(&buf, "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":");
    ctui_json_quote(&buf, screen);
    ctui_buf_printf(&buf, ",\"zones\":[");
    int first = 1;

    for (int i = 0; i < super->child_count; i++) {
      const CHILD *child = &super->children[i];
      if (child->cfg->backdrop || strcmp(child->screen, screen) != 0) {
        continue;
      }

      CTUI_WM_RECT rect = zone_planned(super, child);
      if (rect.x + rect.w > child->out_w || rect.y + rect.h > child->out_h) {
        rect.w =
            rect.x + rect.w > child->out_w ? child->out_w - rect.x : rect.w;
        rect.h =
            rect.y + rect.h > child->out_h ? child->out_h - rect.y : rect.h;
        ctui_logf(E_WRN,
                  "[CTUI_WM:NODES] - %s/%s past its screen's edge: %dx%d\n",
                  child->screen, child->zone, rect.w, rect.h);
      }

      ctui_buf_printf(&buf, "%s{\"name\":", first ? "" : ",");
      ctui_json_quote(&buf, child->zone);
      ctui_buf_printf(&buf, ",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}", rect.x,
                      rect.y, rect.w, rect.h);
      first = 0;
    }

    ctui_buf_printf(&buf, "]}");
    /* this screen's edits done, the others kept for the next round */
    int keep = 0;

    for (int i = 0; i < super->nodes.edit_count; i++) {
      if (strcmp(super->nodes.edits[i].child->screen, screen) != 0) {
        super->nodes.edits[keep++] = super->nodes.edits[i];
      }
    }

    super->nodes.edit_count = keep;
    CTUI_JSON *msg = ctui_json_parse(buf.s, NULL, 0);

    free(buf.s);
    if (msg) {
      ctui_wm_super_layout_command(super, -1, msg);
      ctui_json_free(msg);
    }
  }
}

static int layout_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                        CTUI_BUF *reply, void *user) {
  (void)value;
  (void)reply;
  SUPER *super = user;
  const char *leaf = path_leaf(ctui_node_path(node));

  if (strcmp(leaf, "save") == 0 && !super->layout_text) {
    return 0; /* nothing unsaved */
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"layout\",\"action\":\"%s\"}", leaf);
  CTUI_JSON *msg = ctui_json_parse(buf.s, NULL, 0);

  free(buf.s);
  if (!msg) {
    return ENOMEM;
  }

  ctui_wm_super_layout_command(super, -1, msg);
  ctui_json_free(msg);
  return 0;
}
static const CTUI_NODE_OPS LAYOUT_OPS = {.on_write = layout_write};

static void sync_zones(SUPER *super) {
  CTUI_WM_SUPER_NODE_IDS now = {0};
  for (int i = 0; i < super->child_count; i++) {
    const CHILD *child = &super->children[i];
    if (child->cfg->backdrop || child->parked) {
      continue;
    }

    char text[CTUI_NODE_NAME_MAX + 1];
    char z[CTUI_NODE_NAME_MAX + 1];
    char id[2 * CTUI_NODE_NAME_MAX + 2];
    char dir[CTUI_NODE_PATH_MAX + 1];

    component(text, sizeof text, child->screen);
    component(z, sizeof z, child->zone);
    snprintf(id, sizeof id, "%s/%s", text, z);

    if (ids_has(&now, id)) {
      continue;
    }

    ids_add(&now, id);
    snprintf(dir, sizeof dir, "zones/%s", id);
    const int vals[4] = {child->rect.x, child->rect.y, child->rect.w,
                         child->rect.h};

    for (int field = 0; field < 4; field++) {
      CTUI_NODE *node =
          node_at(super, dir, ZONE_FIELDS[field], &T_PX, &ZONE_OPS);
      if (node) {
        ctui_node_set_int(node, vals[field]);
      }
    }
  }

  ids_retire(super, "zones", &super->nodes.zones, &now);
  CTUI_NODE *unsaved = node_at(super, "layout", "unsaved", &T_BOOL, NULL);

  if (unsaved) {
    ctui_node_set_bool(unsaved, super->layout_text != NULL);
  }

  node_at(super, "layout", "save", &T_TRIG, &LAYOUT_OPS);
  node_at(super, "layout", "revert", &T_TRIG, &LAYOUT_OPS);
}

/* --- the VPN --- */

static int vpn_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                     CTUI_BUF *reply, void *user) {
  (void)value;
  SUPER *super = user;

  if (!super->vpn_on) {
    return ENODEV;
  }

  if (ctui_wm_vpn_command(&super->vpn, path_leaf(ctui_node_path(node)), "", "",
                          "")) {
    /* why, when the service says (lockdown mode, no daemon, ...) */
    if (reply && super->vpn.message && super->vpn.message[0]) {
      ctui_buf_printf(reply, "%s", super->vpn.message);
    }

    return EBUSY;
  }

  return 0;
}
static const CTUI_NODE_OPS VPN_OPS = {.on_write = vpn_write};

/* the daemon's side and the tunnel's as one of VPN_LABELS */
static unsigned vpn_state(const CTUI_WM_VPN *vpn) {
  const char *daemon = vpn->daemon;
  const char *text = vpn->state;
  const char *label = !vpn->loaded                          ? "unknown"
                      : strcmp(daemon, "missing") == 0      ? "missing"
                      : strcmp(daemon, "activating") == 0   ? "starting"
                      : strcmp(daemon, "deactivating") == 0 ? "stopping"
                      : strcmp(daemon, "active") != 0       ? "off"
                      : text[0]                             ? text
                                                            : "unknown";

  for (unsigned i = 0; VPN_LABELS[i]; i++) {
    if (strcmp(VPN_LABELS[i], label) == 0) {
      return i;
    }
  }

  return 0;
}

static void sync_vpn(SUPER *super) {
  if (!super->vpn_on) {
    ctui_nodes_remove_under(super->nodes.ns, "vpn");
    return;
  }

  CTUI_NODE *st = node_at(super, "vpn", "state", &T_VPN, NULL);
  if (st) {
    ctui_node_set_enum(st, vpn_state(&super->vpn));
  }

  set_str(node_at(super, "vpn", "country", &T_STR, NULL), super->vpn.country);
  set_str(node_at(super, "vpn", "city", &T_STR, NULL), super->vpn.city);
  set_str(node_at(super, "vpn", "hostname", &T_STR, NULL), super->vpn.hostname);
  set_str(node_at(super, "vpn", "message", &T_STR, NULL), super->vpn.message);
  static const char *const ACTIONS[] = {"on", "off", "connect", "disconnect",
                                        "reconnect"};

  for (size_t addr_at = 0; addr_at < sizeof ACTIONS / sizeof *ACTIONS;
       addr_at++) {
    node_at(super, "vpn", ACTIONS[addr_at], &T_TRIG, &VPN_OPS);
  }
}

/* --- what the services call --- */

void ctui_wm_super_nodes_changed(SUPER *super, CTUI_WM_SUPER_NODES_WHAT what) {
  if (!super->nodes.ns) {
    return;
  }

  ctui_nodes_begin(super->nodes.ns);
  switch (what) {
  case CTUI_WM_SUPER_NODES_NOTIFY:
    sync_notify(super);
    break;
  case CTUI_WM_SUPER_NODES_VOLUME:
    sync_volume(super);
    break;
  case CTUI_WM_SUPER_NODES_MEDIA:
    sync_media(super);
    break;
  case CTUI_WM_SUPER_NODES_WINDOWS:
    sync_windows(super);
    break;
  case CTUI_WM_SUPER_NODES_ZONES:
    sync_zones(super);
    break;
  case CTUI_WM_SUPER_NODES_VPN:
    sync_vpn(super);
    break;
  }

  ctui_nodes_commit(super->nodes.ns);
}

static void sync_all(SUPER *super) {
  for (int w = 0; w <= CTUI_WM_SUPER_NODES_VPN; w++) {
    ctui_wm_super_nodes_changed(super, (CTUI_WM_SUPER_NODES_WHAT)w);
  }
}

/* --- the daemon --- */

static void daemon_start(SUPER *super) {
  char exe_path[4096 + 16];
  char cwd[4096 + 16];

  ctui_wm_super_sibling_exe(super, "ctui-nodefs", exe_path, sizeof exe_path);
  snprintf(cwd, sizeof cwd, "%s/nodes", super->state_dir);

  if (mkdir(cwd, 0700) != 0 && errno != EEXIST) {
    snprintf(cwd, sizeof cwd, "%s", super->state_dir);
  }

  const CTUI_JSON *cfg = super->cfg->nodes;
  const char *mount = ctui_json_str(ctui_json_get(cfg, "mount"), NULL);
  const char *argv[] = {exe_path, mount ? "--mount" : NULL, mount, NULL};
  CTUI_WM_SPAWN spawn = {.argv = argv,
                         .cwd = cwd,
                         .err = CTUI_WM_SPAWN_INHERIT,
                         .flags = CTUI_WM_SPAWN_TIED};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:NODES] - %s: %s\n", exe_path, strerror(errno));
    super->nodes.respawn_at_ms = 0;
    return;
  }

  super->nodes.pid = proc.pid;
  super->nodes.started_ms = ctui_wm_super_now_ms();
  super->nodes.respawn_at_ms = 0;
  super->nodes.retry_at_ms = super->nodes.started_ms + 50;
  ctui_logf(E_INF, "[CTUI_WM:NODES] - started %s (pid %d)\n", exe_path,
            (int)proc.pid);
}

static void daemon_stop(SUPER *super) {
  pid_t pid = super->nodes.pid;
  super->nodes.pid = 0;
  super->nodes.respawn_at_ms = 0;

  if (pid <= 0) {
    return;
  }

  kill(pid, SIGTERM);
  /* it unmounts on its way out */
  for (int i = 0; i < 30; i++) {
    if (waitpid(pid, NULL, WNOHANG) == pid) {
      return;
    }

    usleep(50000);
  }

  kill(pid, SIGKILL);
  waitpid(pid, NULL, 0);
}

void ctui_wm_super_nodes_stop(SUPER *super) {
  daemon_stop(super);
  if (super->nodes.ns) {
    ctui_nodes_close(super->nodes.ns);
    super->nodes.ns = NULL;
  }

  ids_free(&super->nodes.notes);
  ids_free(&super->nodes.players);
  ids_free(&super->nodes.windows);
  ids_free(&super->nodes.zones);
  super->nodes.edit_count = 0;
  free(super->nodes.sig);
  super->nodes.sig = NULL;
  super->nodes.crashes = 0;
}

void ctui_wm_super_nodes_apply(SUPER *super) {
  char *sig = NULL;
  if (super->cfg->nodes) {
    CTUI_BUF buf = {0};
    ctui_json_write(&buf, super->cfg->nodes);
    sig = buf.s;
  }

  if (sig && super->nodes.sig && strcmp(sig, super->nodes.sig) == 0) {
    free(sig);
    sync_all(super); /* the zones may have moved */
    return;
  }

  ctui_wm_super_nodes_stop(super);
  if (!sig) {
    return;
  }

  super->nodes.sig = sig;
  super->nodes.ns = ctui_nodes_open("ctui-wm", CTUI_NODES_SINGLE);

  if (!super->nodes.ns) {
    return;
  }

  ctui_node_publish(super->nodes.ns, "reload", &T_TRIG, &RELOAD_OPS, super);
  sync_all(super);

  /* "daemon": false -- one started elsewhere (a test's, by hand) */
  if (ctui_json_bool(ctui_json_get(super->cfg->nodes, "daemon"), 1)) {
    daemon_start(super);
  }
}

int ctui_wm_super_nodes_reaped(SUPER *super, pid_t pid, int status) {
  if (pid <= 0 || pid != super->nodes.pid) {
    return 0;
  }

  super->nodes.pid = 0;
  char what[64];

  snprintf(what, sizeof what, "ctui-nodefs (status %d)",
           WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
  ctui_wm_super_backoff(what, super->nodes.started_ms, &super->nodes.crashes,
                        &super->nodes.respawn_at_ms);
  return 1;
}

/* --- the main loop's side --- */

int ctui_wm_super_nodes_prepare(SUPER *super, struct pollfd *poll_fds) {
  int fd = super->nodes.ns ? ctui_nodes_fd(super->nodes.ns) : -1;
  if (fd < 0) {
    return 0;
  }

  *poll_fds = (struct pollfd){
      .fd = fd,
      .events = (short)(POLLIN |
                        (ctui_nodes_pending(super->nodes.ns) ? POLLOUT : 0))};
  return 1;
}

void ctui_wm_super_nodes_dispatch(SUPER *super, const struct pollfd *poll_fds) {
  if (!super->nodes.ns || !poll_fds->revents) {
    return;
  }

  ctui_nodes_dispatch(super->nodes.ns);
  zones_flush(super);

  if (ctui_nodes_fd(super->nodes.ns) < 0) {
    super->nodes.retry_at_ms = ctui_wm_super_now_ms() + NODES_RETRY_MS;
  }
}

long ctui_wm_super_nodes_next_ms(const SUPER *super, long now) {
  long next = -1;
  if (super->nodes.ns && ctui_nodes_fd(super->nodes.ns) < 0) {
    next = super->nodes.retry_at_ms > now ? super->nodes.retry_at_ms - now : 0;
  }

  if (super->nodes.sig && !super->nodes.pid && super->nodes.respawn_at_ms) {
    long at =
        super->nodes.respawn_at_ms > now ? super->nodes.respawn_at_ms - now : 0;
    next = next < 0 || at < next ? at : next;
  }

  return next;
}

void ctui_wm_super_nodes_tick(SUPER *super, long now) {
  if (super->nodes.sig && !super->nodes.pid && super->nodes.respawn_at_ms &&
      now >= super->nodes.respawn_at_ms) {
    daemon_start(super);
  }

  if (super->nodes.ns && ctui_nodes_fd(super->nodes.ns) < 0 &&
      now >= super->nodes.retry_at_ms) {
    if (ctui_nodes_connect(super->nodes.ns) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:NODES] - published (%d nodes)\n",
                ctui_nodes_count(super->nodes.ns));
    }

    else {
      super->nodes.retry_at_ms = now + NODES_RETRY_MS;
    }
  }
}
