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

/* s as one path component: the characters a node name allows
 * ([A-Za-z0-9_.:+@-]) kept, braces dropped (KWin's "{uuid}"), anything
 * else '_'; never empty, never a leading '.' */
static void component(char *out, size_t cap, const char *s) {
  size_t n = 0;
  for (; s && *s && n + 1 < cap && n < CTUI_NODE_NAME_MAX; s++) {
    unsigned char c = (unsigned char)*s;
    if (c == '{' || c == '}') {
      continue;
    }
    int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
             (c >= '0' && c <= '9') || strchr("_.:+@-", c);
    out[n] = ok && !(n == 0 && c == '.') ? (char)c : '_';
    n++;
  }
  if (n == 0 && cap > 1) {
    out[n++] = '_';
  }
  out[n] = '\0';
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

static CTUI_NODE *find(SUPER *sv, const char *path) {
  return ctui_nodes_find(sv->nodes.ns, path);
}

/* the node at prefix/leaf, published with type and ops if it isn't yet */
static CTUI_NODE *node_at(SUPER *sv, const char *prefix, const char *leaf,
                          const CTUI_NODE_TYPE *t, const CTUI_NODE_OPS *ops) {
  char path[CTUI_NODE_PATH_MAX + 1];
  snprintf(path, sizeof path, "%s/%s", prefix, leaf);
  CTUI_NODE *n = find(sv, path);
  return n ? n : ctui_node_publish(sv->nodes.ns, path, t, ops, sv);
}

/* a string node set to s, cut to a node's size at a UTF-8 boundary */
static void set_str(CTUI_NODE *n, const char *s) {
  if (!n) {
    return;
  }
  s = s ? s : "";
  size_t len = strlen(s);
  if (len <= CTUI_NODE_TEXT_MAX) {
    ctui_node_set_str(n, s);
    return;
  }
  len = CTUI_NODE_TEXT_MAX;
  while (len > 0 && ((unsigned char)s[len] & 0xC0) == 0x80) {
    len--;
  }
  char *cut = strndup(s, len);
  if (cut) {
    ctui_node_set_str(n, cut);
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
    char **v = realloc(ids->v, (size_t)cap * sizeof *v);
    if (!v) {
      return;
    }
    ids->v = v;
    ids->cap = cap;
  }
  char *dup = strdup(id);
  if (dup) {
    ids->v[ids->n++] = dup;
  }
}

/* every item of old missing from now removed (prefix/ID/...), and now
 * kept as the next sync's old */
static void ids_retire(SUPER *sv, const char *prefix,
                       CTUI_WM_SUPER_NODE_IDS *old,
                       CTUI_WM_SUPER_NODE_IDS *now) {
  for (int i = 0; i < old->n; i++) {
    if (!ids_has(now, old->v[i])) {
      char path[CTUI_NODE_PATH_MAX + 1];
      snprintf(path, sizeof path, "%s/%s", prefix, old->v[i]);
      ctui_nodes_remove_under(sv->nodes.ns, path);
    }
  }
  ids_free(old);
  *old = *now;
}

/* --- reload --- */

static int reload_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v, CTUI_BUF *reply,
                        void *user) {
  (void)n;
  (void)v;
  (void)reply;
  (void)user;
  ctui_logf(E_INF, "[CTUI_WM:NODES] - reload asked through the files\n");
  kill(getpid(), SIGHUP);
  return 0;
}
static const CTUI_NODE_OPS RELOAD_OPS = {.on_write = reload_write};

/* --- notifications --- */

static int notify_new_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v,
                            CTUI_BUF *reply, void *user) {
  (void)n;
  SUPER *sv = user;
  if (!sv->notify_on) {
    return ENODEV;
  }
  /* "SUMMARY\nBODY": the first line is the summary */
  const char *nl = memchr(v->s, '\n', v->len);
  char *summary = strndup(v->s, nl ? (size_t)(nl - v->s) : v->len);
  if (!summary) {
    return ENOMEM;
  }
  CTUI_WM_NOTE_SPEC spec = {.app = "nodes",
                            .summary = summary,
                            .body = nl ? nl + 1 : "",
                            .urgency = 1,
                            .timeout_ms = -1};
  unsigned id = ctui_wm_notify_add(&sv->notify, &spec, ctui_wm_super_now_ms());
  free(summary);
  if (reply) {
    char text[16];
    int len = snprintf(text, sizeof text, "%u", id);
    ctui_buf_add(reply, text, (size_t)len);
  }
  return 0;
}
static const CTUI_NODE_OPS NOTIFY_NEW_OPS = {.on_write = notify_new_write};

static int notify_clear_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v,
                              CTUI_BUF *reply, void *user) {
  (void)n;
  (void)v;
  (void)reply;
  SUPER *sv = user;
  if (!sv->notify_on) {
    return ENODEV;
  }
  ctui_wm_notify_clear(&sv->notify);
  return 0;
}
static const CTUI_NODE_OPS NOTIFY_CLEAR_OPS = {.on_write = notify_clear_write};

/* notify/<id>/dismiss and .../invoke (its argument the action's key,
 * empty: "default", clicking the note) */
static int notify_item_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v,
                             CTUI_BUF *reply, void *user) {
  (void)reply;
  SUPER *sv = user;
  char part[32];
  if (!sv->notify_on || path_part(ctui_node_path(n), 1, part, sizeof part)) {
    return ENODEV;
  }
  unsigned id = (unsigned)strtoul(part, NULL, 10);
  if (strcmp(path_leaf(ctui_node_path(n)), "dismiss") == 0) {
    return ctui_wm_notify_close(&sv->notify, id, CTUI_WM_CLOSED_DISMISSED)
               ? ENOENT
               : 0;
  }
  const char *key = v->len ? v->s : "default";
  if (!ctui_wm_notify_get(&sv->notify, id)) {
    return ENOENT;
  }
  ctui_wm_super_dev_note_action(sv, id, key);
  return ctui_wm_notify_invoke(&sv->notify, id, key) ? EINVAL : 0;
}
static const CTUI_NODE_OPS NOTIFY_ITEM_OPS = {.on_write = notify_item_write};

static void sync_notify(SUPER *sv) {
  CTUI_NODES *ns = sv->nodes.ns;
  CTUI_WM_SUPER_NODE_IDS now = {0};
  if (!sv->notify_on) {
    ctui_nodes_remove_under(ns, "notify");
    ids_free(&sv->nodes.notes);
    return;
  }
  node_at(sv, "notify", "new", &T_TRIG, &NOTIFY_NEW_OPS);
  node_at(sv, "notify", "clear", &T_TRIG, &NOTIFY_CLEAR_OPS);
  for (int i = 0; i < sv->notify.count; i++) {
    const CTUI_WM_NOTE *note = &sv->notify.notes[i];
    char id[16], dir[32];
    snprintf(id, sizeof id, "%u", note->id);
    snprintf(dir, sizeof dir, "notify/%s", id);
    ids_add(&now, id);
    set_str(node_at(sv, dir, "app", &T_STR, NULL), note->app);
    set_str(node_at(sv, dir, "summary", &T_STR, NULL), note->summary);
    set_str(node_at(sv, dir, "body", &T_STR, NULL), note->body);
    CTUI_BUF acts = {0};
    for (int a = 0; a < note->action_count; a++) {
      ctui_buf_printf(&acts, "%s%s %s", a ? "\n" : "", note->actions[2 * a],
                      note->actions[2 * a + 1]);
    }
    set_str(node_at(sv, dir, "actions", &T_STR, NULL), acts.s ? acts.s : "");
    free(acts.s);
    CTUI_NODE *u = node_at(sv, dir, "urgency", &T_URGENCY, NULL);
    if (u && note->urgency >= 0 && note->urgency <= 2) {
      ctui_node_set_enum(u, (unsigned)note->urgency);
    }
    node_at(sv, dir, "dismiss", &T_TRIG, &NOTIFY_ITEM_OPS);
    node_at(sv, dir, "invoke", &T_TRIG, &NOTIFY_ITEM_OPS);
  }
  ids_retire(sv, "notify", &sv->nodes.notes, &now);
}

/* --- volume --- */

/* the default device of the kind a volume/KIND/... path names */
static CTUI_WM_AUDIO *volume_device(SUPER *sv, const CTUI_NODE *n) {
  char kind[16];
  if (!sv->volume_on || path_part(ctui_node_path(n), 1, kind, sizeof kind)) {
    return NULL;
  }
  CTUI_WM_AUDIO_KIND k =
      strcmp(kind, "sink") == 0 ? CTUI_WM_AUDIO_SINK : CTUI_WM_AUDIO_SOURCE;
  for (int i = 0; i < sv->volume.count; i++) {
    CTUI_WM_AUDIO *a = &sv->volume.items[i];
    if (a->kind == k && a->is_default) {
      return a;
    }
  }
  return NULL;
}

static int volume_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v, CTUI_BUF *reply,
                        void *user) {
  (void)reply;
  SUPER *sv = user;
  CTUI_WM_AUDIO *a = volume_device(sv, n);
  if (!a) {
    return ENODEV;
  }
  const char *kind = a->kind == CTUI_WM_AUDIO_SINK ? "sink" : "source";
  char *name = strdup(a->name); /* the command may change the store */
  if (!name) {
    return ENOMEM;
  }
  int r;
  if (strcmp(path_leaf(ctui_node_path(n)), "mute") == 0) {
    r = !v->b == !a->mute
            ? 0
            : ctui_wm_volume_command(&sv->volume, "mute", kind, name, 0, 0);
  } else {
    r = ctui_wm_volume_command(&sv->volume, "set", kind, name, (int)v->i, 0);
  }
  free(name);
  return r ? EINVAL : 0;
}
static const CTUI_NODE_OPS VOLUME_OPS = {.on_write = volume_write};

static void sync_volume_kind(SUPER *sv, CTUI_WM_AUDIO_KIND k, const char *dir) {
  const CTUI_WM_AUDIO *def = NULL;
  for (int i = 0; sv->volume_on && i < sv->volume.count && !def; i++) {
    const CTUI_WM_AUDIO *a = &sv->volume.items[i];
    def = a->kind == k && a->is_default ? a : NULL;
  }
  if (!def) {
    ctui_nodes_remove_under(sv->nodes.ns, dir);
    return;
  }
  int pct = def->percent < 0                      ? 0
            : def->percent > CTUI_WM_VOLUME_LIMIT ? CTUI_WM_VOLUME_LIMIT
                                                  : def->percent;
  CTUI_NODE *level = node_at(sv, dir, "level", &T_PERCENT, &VOLUME_OPS);
  if (level) {
    ctui_node_set_int(level, pct);
  }
  CTUI_NODE *mute = node_at(sv, dir, "mute", &T_MUTE, &VOLUME_OPS);
  if (mute) {
    ctui_node_set_bool(mute, def->mute);
  }
  set_str(node_at(sv, dir, "device", &T_STR, NULL), def->label);
}

static void sync_volume(SUPER *sv) {
  sync_volume_kind(sv, CTUI_WM_AUDIO_SINK, "volume/sink");
  sync_volume_kind(sv, CTUI_WM_AUDIO_SOURCE, "volume/source");
}

/* --- media players --- */

#define MPRIS_PREFIX "org.mpris.MediaPlayer2."

static void player_component(const CTUI_WM_PLAYER *p, char *out, size_t cap) {
  const char *name = p->name ? p->name : "";
  if (strncmp(name, MPRIS_PREFIX, strlen(MPRIS_PREFIX)) == 0) {
    name += strlen(MPRIS_PREFIX);
  }
  component(out, cap, name);
}

static int media_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v, CTUI_BUF *reply,
                       void *user) {
  (void)v;
  (void)reply;
  SUPER *sv = user;
  char part[CTUI_NODE_NAME_MAX + 1], mine[CTUI_NODE_NAME_MAX + 1];
  if (!sv->media_on || path_part(ctui_node_path(n), 1, part, sizeof part)) {
    return ENODEV;
  }
  for (int i = 0; i < sv->media.count; i++) {
    player_component(&sv->media.players[i], mine, sizeof mine);
    if (strcmp(mine, part) == 0) {
      return ctui_wm_media_action(&sv->media, sv->media.players[i].name,
                                  path_leaf(ctui_node_path(n)))
                 ? EINVAL
                 : 0;
    }
  }
  return ENOENT;
}
static const CTUI_NODE_OPS MEDIA_OPS = {.on_write = media_write};

static void sync_media(SUPER *sv) {
  static const char *const ACTIONS[] = {"play", "pause",    "play-pause",
                                        "next", "previous", "stop"};
  CTUI_WM_SUPER_NODE_IDS now = {0};
  for (int i = 0; sv->media_on && i < sv->media.count; i++) {
    const CTUI_WM_PLAYER *p = &sv->media.players[i];
    char id[CTUI_NODE_NAME_MAX + 1], dir[CTUI_NODE_PATH_MAX + 1];
    player_component(p, id, sizeof id);
    if (ids_has(&now, id)) {
      continue; /* two names that read alike: the first one */
    }
    ids_add(&now, id);
    snprintf(dir, sizeof dir, "media/%s", id);
    set_str(node_at(sv, dir, "identity", &T_STR, NULL), p->identity);
    set_str(node_at(sv, dir, "title", &T_STR, NULL), p->title);
    set_str(node_at(sv, dir, "artist", &T_STR, NULL), p->artist);
    CTUI_NODE *st = node_at(sv, dir, "status", &T_STATUS, NULL);
    const char *s = p->status ? p->status : "";
    if (st) {
      ctui_node_set_enum(st, strcmp(s, "Playing") == 0  ? 0
                             : strcmp(s, "Paused") == 0 ? 1
                                                        : 2);
    }
    for (size_t a = 0; a < sizeof ACTIONS / sizeof *ACTIONS; a++) {
      node_at(sv, dir, ACTIONS[a], &T_TRIG, &MEDIA_OPS);
    }
  }
  ids_retire(sv, "media", &sv->nodes.players, &now);
}

/* --- windows --- */

static int window_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v, CTUI_BUF *reply,
                        void *user) {
  (void)v;
  (void)reply;
  SUPER *sv = user;
  char part[CTUI_NODE_NAME_MAX + 1], mine[CTUI_NODE_NAME_MAX + 1];
  if (!sv->windows_on || path_part(ctui_node_path(n), 1, part, sizeof part)) {
    return ENODEV;
  }
  const char *leaf = path_leaf(ctui_node_path(n));
  const char *action = strcmp(leaf, "focus") == 0 ? "activate" : leaf;
  for (int i = 0; i < sv->windows.count; i++) {
    component(mine, sizeof mine, sv->windows.windows[i].id);
    if (strcmp(mine, part) == 0) {
      return ctui_wm_windows_command(&sv->windows, action,
                                     sv->windows.windows[i].id)
                 ? EOPNOTSUPP
                 : 0;
    }
  }
  return ENOENT;
}
static const CTUI_NODE_OPS WINDOW_OPS = {.on_write = window_write};

static void sync_windows(SUPER *sv) {
  CTUI_WM_SUPER_NODE_IDS now = {0};
  const CTUI_WM_WINDOWS *ws = &sv->windows;
  for (int i = 0; sv->windows_on && i < ws->count; i++) {
    const CTUI_WM_WINDOW *w = &ws->windows[i];
    char id[CTUI_NODE_NAME_MAX + 1], dir[CTUI_NODE_PATH_MAX + 1];
    component(id, sizeof id, w->id);
    if (ids_has(&now, id)) {
      continue;
    }
    ids_add(&now, id);
    snprintf(dir, sizeof dir, "windows/%s", id);
    set_str(node_at(sv, dir, "app", &T_STR, NULL),
            w->app && w->app[0] ? w->app : w->cls);
    set_str(node_at(sv, dir, "title", &T_STR, NULL), w->caption);
    set_str(node_at(sv, dir, "output", &T_STR, NULL), w->output);
    CTUI_NODE *f = node_at(sv, dir, "focused", &T_BOOL, NULL);
    if (f) {
      ctui_node_set_bool(f, !ws->term_focused && ws->active &&
                                strcmp(ws->active, w->id) == 0);
    }
    CTUI_NODE *m = node_at(sv, dir, "minimized", &T_BOOL, NULL);
    if (m) {
      ctui_node_set_bool(m, w->minimized);
    }
    node_at(sv, dir, "focus", &T_TRIG, &WINDOW_OPS);
    node_at(sv, dir, "minimize", &T_TRIG, &WINDOW_OPS);
    node_at(sv, dir, "close", &T_TRIG, &WINDOW_OPS);
  }
  ids_retire(sv, "windows", &sv->nodes.windows, &now);
}

/* --- zones and the layout --- */

static const char *const ZONE_FIELDS[] = {"x", "y", "w", "h"};

/* the running (non-backdrop) zone a zones/SCREEN/ZONE/... path names */
static CHILD *zone_child(SUPER *sv, const CTUI_NODE *n) {
  char screen[CTUI_NODE_NAME_MAX + 1], zone[CTUI_NODE_NAME_MAX + 1];
  char mine[CTUI_NODE_NAME_MAX + 1];
  if (path_part(ctui_node_path(n), 1, screen, sizeof screen) ||
      path_part(ctui_node_path(n), 2, zone, sizeof zone)) {
    return NULL;
  }
  for (int i = 0; i < sv->child_count; i++) {
    CHILD *c = &sv->children[i];
    if (c->cfg->backdrop || c->parked) {
      continue;
    }
    char s[CTUI_NODE_NAME_MAX + 1];
    component(s, sizeof s, c->screen);
    component(mine, sizeof mine, c->zone);
    if (strcmp(s, screen) == 0 && strcmp(mine, zone) == 0) {
      return c;
    }
  }
  return NULL;
}

static int zone_field(const CTUI_NODE *n) {
  const char *leaf = path_leaf(ctui_node_path(n));
  for (int i = 0; i < 4; i++) {
    if (strcmp(leaf, ZONE_FIELDS[i]) == 0) {
      return i;
    }
  }
  return -1;
}

/* the rect a zone will have once the edits owed so far are applied */
static CTUI_WM_RECT zone_planned(const SUPER *sv, const CHILD *c) {
  for (int i = 0; i < sv->nodes.edit_count; i++) {
    if (sv->nodes.edits[i].child == c) {
      return sv->nodes.edits[i].rect;
    }
  }
  return c->rect;
}

static int *rect_field(CTUI_WM_RECT *r, int f) {
  return f == 0 ? &r->x : f == 1 ? &r->y : f == 2 ? &r->w : &r->h;
}

/* each field on its own: inside the zone's screen, at least a pixel wide
 * and high. The rect as a whole is fitted once a dispatch's writes are in
 * (zones_flush): a batch moving and shrinking a zone is checked line by
 * line before any of it is applied, so a check can't see the rest */
static int zone_check(CTUI_NODE *n, const CTUI_NODE_VALUE *v, void *user) {
  SUPER *sv = user;
  const CHILD *c = zone_child(sv, n);
  int f = zone_field(n);
  if (!c || f < 0) {
    return ENOENT;
  }
  return v->i < (f < 2 ? 0 : 1) || v->i > (f % 2 ? c->out_h : c->out_w) ? ERANGE
                                                                        : 0;
}

static int zone_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v, CTUI_BUF *reply,
                      void *user) {
  (void)reply;
  SUPER *sv = user;
  int err = zone_check(n, v, user);
  if (err) {
    return err;
  }
  CHILD *c = zone_child(sv, n);
  int at = 0;
  while (at < sv->nodes.edit_count && sv->nodes.edits[at].child != c) {
    at++;
  }
  if (at == sv->nodes.edit_count) {
    if (sv->nodes.edit_count >= CTUI_WM_SUPER_NODE_EDITS) {
      return EBUSY; /* more zones in one write than a screen holds */
    }
    sv->nodes.edits[at].child = c;
    sv->nodes.edits[at].rect = c->rect;
    sv->nodes.edit_count++;
  }
  *rect_field(&sv->nodes.edits[at].rect, zone_field(n)) = (int)v->i;
  return 0;
}
static const CTUI_NODE_OPS ZONE_OPS = {.on_write = zone_write,
                                       .on_check = zone_check};

/* the edits a dispatch collected, as one layout edit per screen: what the
 * layout editor sends ({"cmd":"layout","action":"set","screen","zones"}) */
static void zones_flush(SUPER *sv) {
  while (sv->nodes.edit_count > 0) {
    const char *screen = sv->nodes.edits[0].child->screen;
    CTUI_BUF b = {0};
    ctui_buf_printf(&b, "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":");
    ctui_json_quote(&b, screen);
    ctui_buf_printf(&b, ",\"zones\":[");
    int first = 1;
    for (int i = 0; i < sv->child_count; i++) {
      const CHILD *c = &sv->children[i];
      if (c->cfg->backdrop || strcmp(c->screen, screen) != 0) {
        continue;
      }
      CTUI_WM_RECT r = zone_planned(sv, c);
      if (r.x + r.w > c->out_w || r.y + r.h > c->out_h) {
        r.w = r.x + r.w > c->out_w ? c->out_w - r.x : r.w;
        r.h = r.y + r.h > c->out_h ? c->out_h - r.y : r.h;
        ctui_logf(E_WRN,
                  "[CTUI_WM:NODES] - %s/%s past its screen's edge: %dx%d\n",
                  c->screen, c->zone, r.w, r.h);
      }
      ctui_buf_printf(&b, "%s{\"name\":", first ? "" : ",");
      ctui_json_quote(&b, c->zone);
      ctui_buf_printf(&b, ",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}", r.x, r.y,
                      r.w, r.h);
      first = 0;
    }
    ctui_buf_printf(&b, "]}");
    /* this screen's edits done, the others kept for the next round */
    int keep = 0;
    for (int i = 0; i < sv->nodes.edit_count; i++) {
      if (strcmp(sv->nodes.edits[i].child->screen, screen) != 0) {
        sv->nodes.edits[keep++] = sv->nodes.edits[i];
      }
    }
    sv->nodes.edit_count = keep;
    CTUI_JSON *msg = ctui_json_parse(b.s, NULL, 0);
    free(b.s);
    if (msg) {
      ctui_wm_super_layout_command(sv, -1, msg);
      ctui_json_free(msg);
    }
  }
}

static int layout_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v, CTUI_BUF *reply,
                        void *user) {
  (void)v;
  (void)reply;
  SUPER *sv = user;
  const char *leaf = path_leaf(ctui_node_path(n));
  if (strcmp(leaf, "save") == 0 && !sv->layout_text) {
    return 0; /* nothing unsaved */
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"layout\",\"action\":\"%s\"}", leaf);
  CTUI_JSON *msg = ctui_json_parse(b.s, NULL, 0);
  free(b.s);
  if (!msg) {
    return ENOMEM;
  }
  ctui_wm_super_layout_command(sv, -1, msg);
  ctui_json_free(msg);
  return 0;
}
static const CTUI_NODE_OPS LAYOUT_OPS = {.on_write = layout_write};

static void sync_zones(SUPER *sv) {
  CTUI_WM_SUPER_NODE_IDS now = {0};
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (c->cfg->backdrop || c->parked) {
      continue;
    }
    char s[CTUI_NODE_NAME_MAX + 1], z[CTUI_NODE_NAME_MAX + 1];
    char id[2 * CTUI_NODE_NAME_MAX + 2], dir[CTUI_NODE_PATH_MAX + 1];
    component(s, sizeof s, c->screen);
    component(z, sizeof z, c->zone);
    snprintf(id, sizeof id, "%s/%s", s, z);
    if (ids_has(&now, id)) {
      continue;
    }
    ids_add(&now, id);
    snprintf(dir, sizeof dir, "zones/%s", id);
    const int vals[4] = {c->rect.x, c->rect.y, c->rect.w, c->rect.h};
    for (int f = 0; f < 4; f++) {
      CTUI_NODE *n = node_at(sv, dir, ZONE_FIELDS[f], &T_PX, &ZONE_OPS);
      if (n) {
        ctui_node_set_int(n, vals[f]);
      }
    }
  }
  ids_retire(sv, "zones", &sv->nodes.zones, &now);
  CTUI_NODE *u = node_at(sv, "layout", "unsaved", &T_BOOL, NULL);
  if (u) {
    ctui_node_set_bool(u, sv->layout_text != NULL);
  }
  node_at(sv, "layout", "save", &T_TRIG, &LAYOUT_OPS);
  node_at(sv, "layout", "revert", &T_TRIG, &LAYOUT_OPS);
}

/* --- the VPN --- */

static int vpn_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v, CTUI_BUF *reply,
                     void *user) {
  (void)v;
  SUPER *sv = user;
  if (!sv->vpn_on) {
    return ENODEV;
  }
  if (ctui_wm_vpn_command(&sv->vpn, path_leaf(ctui_node_path(n)), "", "", "")) {
    /* why, when the service says (lockdown mode, no daemon, ...) */
    if (reply && sv->vpn.message && sv->vpn.message[0]) {
      ctui_buf_printf(reply, "%s", sv->vpn.message);
    }
    return EBUSY;
  }
  return 0;
}
static const CTUI_NODE_OPS VPN_OPS = {.on_write = vpn_write};

/* the daemon's side and the tunnel's as one of VPN_LABELS */
static unsigned vpn_state(const CTUI_WM_VPN *v) {
  const char *d = v->daemon, *s = v->state;
  const char *label = !v->loaded                       ? "unknown"
                      : strcmp(d, "missing") == 0      ? "missing"
                      : strcmp(d, "activating") == 0   ? "starting"
                      : strcmp(d, "deactivating") == 0 ? "stopping"
                      : strcmp(d, "active") != 0       ? "off"
                      : s[0]                           ? s
                                                       : "unknown";
  for (unsigned i = 0; VPN_LABELS[i]; i++) {
    if (strcmp(VPN_LABELS[i], label) == 0) {
      return i;
    }
  }
  return 0;
}

static void sync_vpn(SUPER *sv) {
  if (!sv->vpn_on) {
    ctui_nodes_remove_under(sv->nodes.ns, "vpn");
    return;
  }
  CTUI_NODE *st = node_at(sv, "vpn", "state", &T_VPN, NULL);
  if (st) {
    ctui_node_set_enum(st, vpn_state(&sv->vpn));
  }
  set_str(node_at(sv, "vpn", "country", &T_STR, NULL), sv->vpn.country);
  set_str(node_at(sv, "vpn", "city", &T_STR, NULL), sv->vpn.city);
  set_str(node_at(sv, "vpn", "hostname", &T_STR, NULL), sv->vpn.hostname);
  set_str(node_at(sv, "vpn", "message", &T_STR, NULL), sv->vpn.message);
  static const char *const ACTIONS[] = {"on", "off", "connect", "disconnect",
                                        "reconnect"};
  for (size_t a = 0; a < sizeof ACTIONS / sizeof *ACTIONS; a++) {
    node_at(sv, "vpn", ACTIONS[a], &T_TRIG, &VPN_OPS);
  }
}

/* --- what the services call --- */

void ctui_wm_super_nodes_changed(SUPER *sv, CTUI_WM_SUPER_NODES_WHAT what) {
  if (!sv->nodes.ns) {
    return;
  }
  ctui_nodes_begin(sv->nodes.ns);
  switch (what) {
  case CTUI_WM_SUPER_NODES_NOTIFY:
    sync_notify(sv);
    break;
  case CTUI_WM_SUPER_NODES_VOLUME:
    sync_volume(sv);
    break;
  case CTUI_WM_SUPER_NODES_MEDIA:
    sync_media(sv);
    break;
  case CTUI_WM_SUPER_NODES_WINDOWS:
    sync_windows(sv);
    break;
  case CTUI_WM_SUPER_NODES_ZONES:
    sync_zones(sv);
    break;
  case CTUI_WM_SUPER_NODES_VPN:
    sync_vpn(sv);
    break;
  }
  ctui_nodes_commit(sv->nodes.ns);
}

static void sync_all(SUPER *sv) {
  for (int w = 0; w <= CTUI_WM_SUPER_NODES_VPN; w++) {
    ctui_wm_super_nodes_changed(sv, (CTUI_WM_SUPER_NODES_WHAT)w);
  }
}

/* --- the daemon --- */

static void daemon_start(SUPER *sv) {
  char exe[4096 + 16], cwd[4096 + 16];
  ctui_wm_super_sibling_exe(sv, "ctui-nodefs", exe, sizeof exe);
  snprintf(cwd, sizeof cwd, "%s/nodes", sv->state_dir);
  if (mkdir(cwd, 0700) != 0 && errno != EEXIST) {
    snprintf(cwd, sizeof cwd, "%s", sv->state_dir);
  }
  const CTUI_JSON *cfg = sv->cfg->nodes;
  const char *mount = ctui_json_str(ctui_json_get(cfg, "mount"), NULL);
  const char *argv[] = {exe, mount ? "--mount" : NULL, mount, NULL};
  CTUI_WM_SPAWN s = {.argv = argv,
                     .cwd = cwd,
                     .err = CTUI_WM_SPAWN_INHERIT,
                     .flags = CTUI_WM_SPAWN_TIED};
  CTUI_WM_PROC p;
  if (ctui_wm_spawn(&s, &p) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:NODES] - %s: %s\n", exe, strerror(errno));
    sv->nodes.respawn_at_ms = 0;
    return;
  }
  sv->nodes.pid = p.pid;
  sv->nodes.started_ms = ctui_wm_super_now_ms();
  sv->nodes.respawn_at_ms = 0;
  sv->nodes.retry_at_ms = sv->nodes.started_ms + 50;
  ctui_logf(E_INF, "[CTUI_WM:NODES] - started %s (pid %d)\n", exe, (int)p.pid);
}

static void daemon_stop(SUPER *sv) {
  pid_t pid = sv->nodes.pid;
  sv->nodes.pid = 0;
  sv->nodes.respawn_at_ms = 0;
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

void ctui_wm_super_nodes_stop(SUPER *sv) {
  daemon_stop(sv);
  if (sv->nodes.ns) {
    ctui_nodes_close(sv->nodes.ns);
    sv->nodes.ns = NULL;
  }
  ids_free(&sv->nodes.notes);
  ids_free(&sv->nodes.players);
  ids_free(&sv->nodes.windows);
  ids_free(&sv->nodes.zones);
  sv->nodes.edit_count = 0;
  free(sv->nodes.sig);
  sv->nodes.sig = NULL;
  sv->nodes.crashes = 0;
}

void ctui_wm_super_nodes_apply(SUPER *sv) {
  char *sig = NULL;
  if (sv->cfg->nodes) {
    CTUI_BUF b = {0};
    ctui_json_write(&b, sv->cfg->nodes);
    sig = b.s;
  }
  if (sig && sv->nodes.sig && strcmp(sig, sv->nodes.sig) == 0) {
    free(sig);
    sync_all(sv); /* the zones may have moved */
    return;
  }
  ctui_wm_super_nodes_stop(sv);
  if (!sig) {
    return;
  }
  sv->nodes.sig = sig;
  sv->nodes.ns = ctui_nodes_open("ctui-wm", CTUI_NODES_SINGLE);
  if (!sv->nodes.ns) {
    return;
  }
  ctui_node_publish(sv->nodes.ns, "reload", &T_TRIG, &RELOAD_OPS, sv);
  sync_all(sv);
  /* "daemon": false -- one started elsewhere (a test's, by hand) */
  if (ctui_json_bool(ctui_json_get(sv->cfg->nodes, "daemon"), 1)) {
    daemon_start(sv);
  }
}

int ctui_wm_super_nodes_reaped(SUPER *sv, pid_t pid, int status) {
  if (pid <= 0 || pid != sv->nodes.pid) {
    return 0;
  }
  sv->nodes.pid = 0;
  char what[64];
  snprintf(what, sizeof what, "ctui-nodefs (status %d)",
           WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
  ctui_wm_super_backoff(what, sv->nodes.started_ms, &sv->nodes.crashes,
                        &sv->nodes.respawn_at_ms);
  return 1;
}

/* --- the main loop's side --- */

int ctui_wm_super_nodes_prepare(SUPER *sv, struct pollfd *pfd) {
  int fd = sv->nodes.ns ? ctui_nodes_fd(sv->nodes.ns) : -1;
  if (fd < 0) {
    return 0;
  }
  *pfd = (struct pollfd){
      .fd = fd,
      .events =
          (short)(POLLIN | (ctui_nodes_pending(sv->nodes.ns) ? POLLOUT : 0))};
  return 1;
}

void ctui_wm_super_nodes_dispatch(SUPER *sv, const struct pollfd *pfd) {
  if (!sv->nodes.ns || !pfd->revents) {
    return;
  }
  ctui_nodes_dispatch(sv->nodes.ns);
  zones_flush(sv);
  if (ctui_nodes_fd(sv->nodes.ns) < 0) {
    sv->nodes.retry_at_ms = ctui_wm_super_now_ms() + NODES_RETRY_MS;
  }
}

long ctui_wm_super_nodes_next_ms(const SUPER *sv, long now) {
  long next = -1;
  if (sv->nodes.ns && ctui_nodes_fd(sv->nodes.ns) < 0) {
    next = sv->nodes.retry_at_ms > now ? sv->nodes.retry_at_ms - now : 0;
  }
  if (sv->nodes.sig && !sv->nodes.pid && sv->nodes.respawn_at_ms) {
    long at = sv->nodes.respawn_at_ms > now ? sv->nodes.respawn_at_ms - now : 0;
    next = next < 0 || at < next ? at : next;
  }
  return next;
}

void ctui_wm_super_nodes_tick(SUPER *sv, long now) {
  if (sv->nodes.sig && !sv->nodes.pid && sv->nodes.respawn_at_ms &&
      now >= sv->nodes.respawn_at_ms) {
    daemon_start(sv);
  }
  if (sv->nodes.ns && ctui_nodes_fd(sv->nodes.ns) < 0 &&
      now >= sv->nodes.retry_at_ms) {
    if (ctui_nodes_connect(sv->nodes.ns) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:NODES] - published (%d nodes)\n",
                ctui_nodes_count(sv->nodes.ns));
    } else {
      sv->nodes.retry_at_ms = now + NODES_RETRY_MS;
    }
  }
}
