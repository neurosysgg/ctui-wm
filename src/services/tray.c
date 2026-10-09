/* strdup()/getpid() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/tray.h"

#include "json/json.h"

#include "ctui.h"

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CTUI_WM_WATCHER_NAME "org.kde.StatusNotifierWatcher"
#define CTUI_WM_WATCHER_PATH "/StatusNotifierWatcher"
#define CTUI_WM_WATCHER_IFACE "org.kde.StatusNotifierWatcher"
#define CTUI_WM_ITEM_IFACE "org.kde.StatusNotifierItem"
#define CTUI_WM_ITEM_PATH "/StatusNotifierItem"

/* --- string lists --- */

static int strlist_find(const CTUI_WM_STRLIST *l, const char *s) {
  for (int i = 0; i < l->count; i++) {
    if (strcmp(l->items[i], s) == 0) {
      return i;
    }
  }
  return -1;
}

static void strlist_add(CTUI_WM_STRLIST *l, const char *s) {
  if (l->count == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 8;
    l->items = realloc(l->items, (size_t)l->cap * sizeof *l->items);
  }
  l->items[l->count++] = strdup(s);
}

static void strlist_remove_at(CTUI_WM_STRLIST *l, int i) {
  free(l->items[i]);
  memmove(&l->items[i], &l->items[i + 1],
          (size_t)(l->count - i - 1) * sizeof *l->items);
  l->count--;
}

static void strlist_free(CTUI_WM_STRLIST *l) {
  while (l->count) {
    strlist_remove_at(l, l->count - 1);
  }
  free(l->items);
  *l = (CTUI_WM_STRLIST){0};
}

/* --- the store --- */

void ctui_wm_tray_init(CTUI_WM_TRAY *t) { *t = (CTUI_WM_TRAY){0}; }

static void item_free(CTUI_WM_TRAY_ITEM *item) {
  free(item->key);
  free(item->service);
  free(item->owner);
  free(item->path);
  free(item->id);
  free(item->title);
  free(item->icon);
  free(item->status);
  free(item->category);
  free(item->tooltip);
  free(item->menu);
  free(item->icon_theme_path);
  free(item->pixmap);
  free(item->icon_path);
}

void ctui_wm_tray_clear(CTUI_WM_TRAY *t) {
  for (int i = 0; i < t->count; i++) {
    item_free(&t->items[i]);
  }
  t->count = 0;
}

void ctui_wm_tray_free(CTUI_WM_TRAY *t) {
  if (t->bus) {
    sd_bus_release_name(t->bus, t->host_name);
    sd_bus_release_name(t->bus, CTUI_WM_WATCHER_NAME);
  }
  for (int i = 0; i < CTUI_WM_TRAY_SLOTS; i++) {
    t->slots[i] = sd_bus_slot_unref(t->slots[i]);
  }
  ctui_wm_tray_clear(t);
  free(t->items);
  strlist_free(&t->watched);
  strlist_free(&t->hosts);
  *t = (CTUI_WM_TRAY){0};
}

void ctui_wm_tray_split_key(const char *key, char **service, char **path) {
  const char *slash = strchr(key, '/');
  if (!slash) {
    *service = strdup(key);
    *path = strdup(CTUI_WM_ITEM_PATH);
    return;
  }
  *service = strndup(key, (size_t)(slash - key));
  *path = strdup(slash);
}

CTUI_WM_TRAY_ITEM *ctui_wm_tray_find(CTUI_WM_TRAY *t, const char *key) {
  for (int i = 0; i < t->count; i++) {
    if (strcmp(t->items[i].key, key) == 0) {
      return &t->items[i];
    }
  }
  return NULL;
}

static void changed(CTUI_WM_TRAY *t) {
  if (t->changed) {
    t->changed(t, t->userdata);
  }
}

CTUI_WM_TRAY_ITEM *ctui_wm_tray_add(CTUI_WM_TRAY *t, const char *key) {
  CTUI_WM_TRAY_ITEM *item = ctui_wm_tray_find(t, key);
  if (item) {
    return item;
  }
  if (t->count == t->cap) {
    t->cap = t->cap ? t->cap * 2 : 8;
    t->items = realloc(t->items, (size_t)t->cap * sizeof *t->items);
  }
  item = &t->items[t->count++];
  *item = (CTUI_WM_TRAY_ITEM){.key = strdup(key)};
  ctui_wm_tray_split_key(key, &item->service, &item->path);
  return item;
}

int ctui_wm_tray_remove(CTUI_WM_TRAY *t, const char *key) {
  for (int i = 0; i < t->count; i++) {
    if (strcmp(t->items[i].key, key) == 0) {
      item_free(&t->items[i]);
      memmove(&t->items[i], &t->items[i + 1],
              (size_t)(t->count - i - 1) * sizeof *t->items);
      t->count--;
      return 0;
    }
  }
  return -1;
}

void ctui_wm_tray_set(CTUI_WM_TRAY_ITEM *item, const char *prop,
                      const char *value) {
  static const struct {
    const char *name;
    size_t offset;
  } props[] = {
      {"Id", offsetof(CTUI_WM_TRAY_ITEM, id)},
      {"Title", offsetof(CTUI_WM_TRAY_ITEM, title)},
      {"IconName", offsetof(CTUI_WM_TRAY_ITEM, icon)},
      {"Status", offsetof(CTUI_WM_TRAY_ITEM, status)},
      {"Category", offsetof(CTUI_WM_TRAY_ITEM, category)},
      {"ToolTip", offsetof(CTUI_WM_TRAY_ITEM, tooltip)},
      {"Menu", offsetof(CTUI_WM_TRAY_ITEM, menu)},
      {"IconThemePath", offsetof(CTUI_WM_TRAY_ITEM, icon_theme_path)},
  };
  for (size_t i = 0; i < sizeof props / sizeof *props; i++) {
    if (strcmp(prop, props[i].name) == 0) {
      char **field = (char **)((char *)item + props[i].offset);
      free(*field);
      *field = strdup(value ? value : "");
      return;
    }
  }
}

static void json_field(CTUI_BUF *out, const char *name, const char *v) {
  ctui_buf_printf(out, ",\"%s\":", name);
  ctui_json_quote(out, v ? v : "");
}

int ctui_wm_tray_has_menu(const CTUI_WM_TRAY_ITEM *item) {
  /* "/NO_DBUSMENU" is what some toolkits say when there's none */
  return item->menu && item->menu[0] && strcmp(item->menu, "/") != 0 &&
         strcmp(item->menu, "/NO_DBUSMENU") != 0;
}

void ctui_wm_tray_json(const CTUI_WM_TRAY *t, CTUI_BUF *out) {
  ctui_buf_add(out, "{\"tray\":[", 9);
  int first = 1;
  for (int i = 0; i < t->count; i++) {
    const CTUI_WM_TRAY_ITEM *item = &t->items[i];
    if (!item->loaded) {
      continue;
    }
    ctui_buf_add(out, first ? "{\"key\":" : ",{\"key\":", first ? 7 : 8);
    first = 0;
    ctui_json_quote(out, item->key);
    json_field(out, "id", item->id);
    json_field(out, "title", item->title);
    json_field(out, "icon", item->icon);
    json_field(out, "icon_path", item->icon_path);
    json_field(out, "status", item->status);
    json_field(out, "category", item->category);
    json_field(out, "tooltip", item->tooltip);
    ctui_buf_printf(out, ",\"menu\":%s}",
                    ctui_wm_tray_has_menu(item) ? "true" : "false");
  }
  ctui_buf_add(out, "]}", 2);
}

/* --- host: items and their properties --- */

/* an async call's context; generation drops replies that belong to an
 * earlier watcher (or an earlier ctui_wm_tray_bus()) */
typedef struct {
  CTUI_WM_TRAY *t;
  unsigned generation;
  int activate; /* an Activate call: its failure means "show the menu" */
  char key[];
} CALL;

/* bumped when the calls in flight go stale (the service gone, the state
 * freed); process-wide on purpose: the async calls are floating and point
 * at the state, which a reload frees and inits again in place -- a count
 * kept in it would start over and match a late reply from before */
static unsigned g_generation;

static CALL *call_new(CTUI_WM_TRAY *t, const char *key) {
  size_t len = key ? strlen(key) : 0;
  CALL *c = malloc(sizeof(*c) + len + 1);
  c->t = t;
  c->generation = g_generation;
  c->activate = 0;
  memcpy(c->key, key ? key : "", len + 1);
  return c;
}

/* the call is still wanted: same bus session, same watcher */
static int call_live(const CALL *c) {
  return c->t->bus && c->generation == g_generation;
}

/* IconPixmap: a(iiay), each ARGB32 in network byte order. Keeps the
 * biggest up to 64 px (else the smallest) as RGBA. */
static int read_pixmaps(sd_bus_message *m, CTUI_WM_TRAY_ITEM *item) {
  free(item->pixmap);
  item->pixmap = NULL;
  item->pixmap_w = item->pixmap_h = 0;
  int r = sd_bus_message_enter_container(m, 'v', "a(iiay)");
  if (r >= 0) {
    r = sd_bus_message_enter_container(m, 'a', "(iiay)");
  }
  while (r >= 0 && (r = sd_bus_message_enter_container(m, 'r', "iiay")) > 0) {
    int32_t w, h;
    const void *argb;
    size_t len;
    if ((r = sd_bus_message_read(m, "ii", &w, &h)) < 0 ||
        (r = sd_bus_message_read_array(m, 'y', &argb, &len)) < 0) {
      break;
    }
    int better = !item->pixmap || (w <= 64 && w > item->pixmap_w) ||
                 (item->pixmap_w > 64 && w < item->pixmap_w);
    if (w > 0 && h > 0 && w <= 1024 && h <= 1024 &&
        len == (size_t)w * (size_t)h * 4 && better) {
      const unsigned char *src = argb;
      unsigned char *rgba = malloc(len);
      for (size_t i = 0; i < len; i += 4) {
        rgba[i] = src[i + 1];
        rgba[i + 1] = src[i + 2];
        rgba[i + 2] = src[i + 3];
        rgba[i + 3] = src[i];
      }
      free(item->pixmap);
      item->pixmap = rgba;
      item->pixmap_w = w;
      item->pixmap_h = h;
    }
    r = sd_bus_message_exit_container(m);
  }
  if (r >= 0 && (r = sd_bus_message_exit_container(m)) >= 0) {
    r = sd_bus_message_exit_container(m);
  }
  return r;
}

/* reads a GetAll a{sv} reply into item; returns <0 on a malformed one */
static int read_props(sd_bus_message *m, CTUI_WM_TRAY_ITEM *item) {
  int r = sd_bus_message_enter_container(m, 'a', "{sv}");
  if (r < 0) {
    return r;
  }
  while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
    const char *key, *contents;
    char type;
    if ((r = sd_bus_message_read(m, "s", &key)) < 0 ||
        (r = sd_bus_message_peek_type(m, &type, &contents)) < 0) {
      return r;
    }
    if (strcmp(contents, "s") == 0 || strcmp(contents, "o") == 0) {
      const char *v;
      if ((r = sd_bus_message_read(m, "v", contents, &v)) >= 0) {
        ctui_wm_tray_set(item, key, v);
      }
    } else if (strcmp(key, "IconPixmap") == 0 &&
               strcmp(contents, "a(iiay)") == 0) {
      r = read_pixmaps(m, item);
    } else if (strcmp(key, "ItemIsMenu") == 0 && strcmp(contents, "b") == 0) {
      r = sd_bus_message_read(m, "v", "b", &item->item_is_menu);
    } else if (strcmp(key, "ToolTip") == 0 &&
               strcmp(contents, "(sa(iiay)ss)") == 0) {
      /* (icon name, icon pixmaps, title, description): the title, or the
       * description if there's no title */
      const char *title, *desc;
      if ((r = sd_bus_message_enter_container(m, 'v', contents)) >= 0 &&
          (r = sd_bus_message_enter_container(m, 'r', "sa(iiay)ss")) >= 0 &&
          (r = sd_bus_message_skip(m, "sa(iiay)")) >= 0 &&
          (r = sd_bus_message_read(m, "ss", &title, &desc)) >= 0) {
        ctui_wm_tray_set(item, "ToolTip", title[0] ? title : desc);
        if ((r = sd_bus_message_exit_container(m)) >= 0) {
          r = sd_bus_message_exit_container(m);
        }
      }
    } else {
      r = sd_bus_message_skip(m, "v");
    }
    if (r < 0 || (r = sd_bus_message_exit_container(m)) < 0) {
      return r;
    }
  }
  return r < 0 ? r : sd_bus_message_exit_container(m);
}

static int props_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_TRAY_ITEM *item =
      call_live(c) ? ctui_wm_tray_find(c->t, c->key) : NULL;
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (item && e) {
    ctui_logf(E_WRN, "[CTUI_WM:TRAY] - can't read %s: %s\n", c->key,
              e->message);
  } else if (item) {
    const char *owner = sd_bus_message_get_sender(m);
    if (item->service[0] != ':' && owner &&
        (!item->owner || strcmp(item->owner, owner) != 0)) {
      free(item->owner);
      item->owner = strdup(owner);
    }
    int r = read_props(m, item);
    if (r < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:TRAY] - %s sent malformed properties: %s\n",
                c->key, strerror(-r));
    } else {
      if (!item->loaded) {
        ctui_logf(E_INF, "[CTUI_WM:TRAY] - item %s: \"%s\" (%s) @ tick %d\n",
                  c->key, item->title ? item->title : "",
                  item->id ? item->id : "", ctui_tick_advance());
      }
      item->loaded = 1;
      changed(c->t);
    }
  }
  free(c);
  return 0;
}

static void fetch_props(CTUI_WM_TRAY *t, CTUI_WM_TRAY_ITEM *item) {
  CALL *c = call_new(t, item->key);
  int r = sd_bus_call_method_async(t->bus, NULL, item->service, item->path,
                                   "org.freedesktop.DBus.Properties", "GetAll",
                                   props_reply, c, "s", CTUI_WM_ITEM_IFACE);
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TRAY] - can't ask %s: %s\n", item->key,
              strerror(-r));
    free(c);
  }
}

static void item_registered(CTUI_WM_TRAY *t, const char *key) {
  if (ctui_wm_tray_find(t, key)) {
    return;
  }
  fetch_props(t, ctui_wm_tray_add(t, key));
}

/* key may be the item's own key, freed by the removal: log first */
static void item_unregistered(CTUI_WM_TRAY *t, const char *key) {
  if (!ctui_wm_tray_find(t, key)) {
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:TRAY] - item %s gone @ tick %d\n", key,
            ctui_tick_advance());
  ctui_wm_tray_remove(t, key);
  changed(t);
}

static int items_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_TRAY *t = c->t;
  int live = call_live(c);
  free(c);
  if (!live) {
    return 0;
  }
  const sd_bus_error *e = sd_bus_message_get_error(m);
  char **keys = NULL;
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:TRAY] - can't list items: %s\n", e->message);
    return 0;
  }
  if (sd_bus_message_enter_container(m, 'v', "as") < 0 ||
      sd_bus_message_read_strv(m, &keys) < 0) {
    ctui_log(E_WRN, "[CTUI_WM:TRAY] - malformed item list\n");
    return 0;
  }
  int n = 0;
  for (char **k = keys; k && *k; k++, n++) {
    item_registered(t, *k);
    free(*k);
  }
  free(keys);
  ctui_logf(E_INF, "[CTUI_WM:TRAY] - watcher lists %d item(s) @ tick %d\n", n,
            ctui_tick_advance());
  return 0;
}

static int host_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_TRAY *t = c->t;
  int live = call_live(c);
  free(c);
  if (!live) {
    return 0;
  }
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (e) {
    /* no watcher yet: NameOwnerChanged brings us back once there is one
     * (ours, if nobody else shows up) */
    ctui_logf(E_INF, "[CTUI_WM:TRAY] - no watcher to register with (%s)\n",
              e->message);
    return 0;
  }
  ctui_logf(E_INF, "[CTUI_WM:TRAY] - registered as %s @ tick %d\n",
            t->host_name, ctui_tick_advance());
  c = call_new(t, NULL);
  if (sd_bus_call_method_async(
          t->bus, NULL, CTUI_WM_WATCHER_NAME, CTUI_WM_WATCHER_PATH,
          "org.freedesktop.DBus.Properties", "Get", items_reply, c, "ss",
          CTUI_WM_WATCHER_IFACE, "RegisteredStatusNotifierItems") < 0) {
    free(c);
  }
  return 0;
}

/* (re)starts talking to whoever the watcher is now: every item from the
 * previous one is dropped, since a new watcher starts empty and items
 * re-register with it */
static void host_connect(CTUI_WM_TRAY *t) {
  g_generation++;
  if (t->count) {
    ctui_wm_tray_clear(t);
    changed(t);
  }
  CALL *c = call_new(t, NULL);
  if (sd_bus_call_method_async(t->bus, NULL, CTUI_WM_WATCHER_NAME,
                               CTUI_WM_WATCHER_PATH, CTUI_WM_WATCHER_IFACE,
                               "RegisterStatusNotifierHost", host_reply, c, "s",
                               t->host_name) < 0) {
    free(c);
  }
}

static int on_watcher_signal(sd_bus_message *m, void *userdata,
                             sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = userdata;
  const char *member = sd_bus_message_get_member(m), *key;
  if (sd_bus_message_read(m, "s", &key) < 0) {
    return 0;
  }
  if (strcmp(member, "StatusNotifierItemRegistered") == 0) {
    item_registered(t, key);
  } else if (strcmp(member, "StatusNotifierItemUnregistered") == 0) {
    item_unregistered(t, key);
  }
  return 0;
}

int ctui_wm_tray_item_sent(const CTUI_WM_TRAY_ITEM *item, const char *sender,
                           const char *path) {
  return (strcmp(item->service, sender) == 0 ||
          (item->owner && strcmp(item->owner, sender) == 0)) &&
         strcmp(item->path, path) == 0;
}

/* NewTitle, NewIcon, NewStatus, ...: re-read the item */
static int on_item_signal(sd_bus_message *m, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = userdata;
  const char *sender = sd_bus_message_get_sender(m);
  const char *path = sd_bus_message_get_path(m);
  for (int i = 0; sender && path && i < t->count; i++) {
    CTUI_WM_TRAY_ITEM *item = &t->items[i];
    if (ctui_wm_tray_item_sent(item, sender, path)) {
      fetch_props(t, item);
      break;
    }
  }
  return 0;
}

/* --- the fallback watcher --- */

static void watcher_changed(CTUI_WM_TRAY *t, const char *prop) {
  sd_bus_emit_properties_changed(t->bus, CTUI_WM_WATCHER_PATH,
                                 CTUI_WM_WATCHER_IFACE, prop, NULL);
}

static int method_register_item(sd_bus_message *m, void *userdata,
                                sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = userdata;
  const char *arg;
  int r = sd_bus_message_read(m, "s", &arg);
  if (r < 0) {
    return r;
  }
  /* "/path" or a bus name; either way the item lives on the sender, and
   * keying it by the sender's unique name is what lets on_item_signal()
   * and a vanished owner find it */
  const char *sender = sd_bus_message_get_sender(m);
  char key[512];
  snprintf(key, sizeof key, "%s%s", sender ? sender : arg,
           arg[0] == '/' ? arg : CTUI_WM_ITEM_PATH);
  if (strlist_find(&t->watched, key) < 0) {
    strlist_add(&t->watched, key);
    ctui_logf(E_INF, "[CTUI_WM:TRAY] - watcher: %s registered @ tick %d\n", key,
              ctui_tick_advance());
    sd_bus_emit_signal(t->bus, CTUI_WM_WATCHER_PATH, CTUI_WM_WATCHER_IFACE,
                       "StatusNotifierItemRegistered", "s", key);
    watcher_changed(t, "RegisteredStatusNotifierItems");
  }
  return sd_bus_reply_method_return(m, "");
}

static int method_register_host(sd_bus_message *m, void *userdata,
                                sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = userdata;
  const char *sender = sd_bus_message_get_sender(m);
  if (sender && strlist_find(&t->hosts, sender) < 0) {
    strlist_add(&t->hosts, sender);
    sd_bus_emit_signal(t->bus, CTUI_WM_WATCHER_PATH, CTUI_WM_WATCHER_IFACE,
                       "StatusNotifierHostRegistered", "");
    if (t->hosts.count == 1) {
      watcher_changed(t, "IsStatusNotifierHostRegistered");
    }
  }
  return sd_bus_reply_method_return(m, "");
}

static int get_items(sd_bus *bus, const char *path, const char *iface,
                     const char *prop, sd_bus_message *reply, void *userdata,
                     sd_bus_error *err) {
  (void)bus;
  (void)path;
  (void)iface;
  (void)prop;
  (void)err;
  CTUI_WM_TRAY *t = userdata;
  int r = sd_bus_message_open_container(reply, 'a', "s");
  for (int i = 0; r >= 0 && i < t->watched.count; i++) {
    r = sd_bus_message_append(reply, "s", t->watched.items[i]);
  }
  return r < 0 ? r : sd_bus_message_close_container(reply);
}

static int get_host_registered(sd_bus *bus, const char *path, const char *iface,
                               const char *prop, sd_bus_message *reply,
                               void *userdata, sd_bus_error *err) {
  (void)bus;
  (void)path;
  (void)iface;
  (void)prop;
  (void)err;
  CTUI_WM_TRAY *t = userdata;
  return sd_bus_message_append(reply, "b", t->hosts.count > 0);
}

static int get_version(sd_bus *bus, const char *path, const char *iface,
                       const char *prop, sd_bus_message *reply, void *userdata,
                       sd_bus_error *err) {
  (void)bus;
  (void)path;
  (void)iface;
  (void)prop;
  (void)userdata;
  (void)err;
  return sd_bus_message_append(reply, "i", 0);
}

static const sd_bus_vtable WATCHER_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("RegisterStatusNotifierItem", "s", "", method_register_item,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RegisterStatusNotifierHost", "s", "", method_register_host,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_PROPERTY("RegisteredStatusNotifierItems", "as", get_items, 0,
                    SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("IsStatusNotifierHostRegistered", "b", get_host_registered,
                    0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("ProtocolVersion", "i", get_version, 0,
                    SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_SIGNAL("StatusNotifierItemRegistered", "s", 0),
    SD_BUS_SIGNAL("StatusNotifierItemUnregistered", "s", 0),
    SD_BUS_SIGNAL("StatusNotifierHostRegistered", "", 0),
    SD_BUS_SIGNAL("StatusNotifierHostUnregistered", "", 0),
    SD_BUS_VTABLE_END};

/* a unique name left the bus: whatever it registered with our watcher
 * goes with it */
static void watcher_forget(CTUI_WM_TRAY *t, const char *owner) {
  size_t len = strlen(owner);
  for (int i = 0; i < t->watched.count;) {
    const char *key = t->watched.items[i];
    if (strncmp(key, owner, len) == 0 && key[len] == '/') {
      ctui_logf(E_INF, "[CTUI_WM:TRAY] - watcher: %s gone @ tick %d\n", key,
                ctui_tick_advance());
      sd_bus_emit_signal(t->bus, CTUI_WM_WATCHER_PATH, CTUI_WM_WATCHER_IFACE,
                         "StatusNotifierItemUnregistered", "s", key);
      strlist_remove_at(&t->watched, i);
      watcher_changed(t, "RegisteredStatusNotifierItems");
    } else {
      i++;
    }
  }
  int h = strlist_find(&t->hosts, owner);
  if (h >= 0) {
    strlist_remove_at(&t->hosts, h);
    sd_bus_emit_signal(t->bus, CTUI_WM_WATCHER_PATH, CTUI_WM_WATCHER_IFACE,
                       "StatusNotifierHostUnregistered", "");
    if (!t->hosts.count) {
      watcher_changed(t, "IsStatusNotifierHostRegistered");
    }
  }
}

static int on_owner_changed(sd_bus_message *m, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = userdata;
  const char *name, *old, *owner;
  if (sd_bus_message_read(m, "sss", &name, &old, &owner) < 0) {
    return 0;
  }
  if (strcmp(name, CTUI_WM_WATCHER_NAME) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:TRAY] - watcher is now %s @ tick %d\n",
              owner[0] ? owner : "(nobody)", ctui_tick_advance());
    if (owner[0]) {
      host_connect(t);
    } else {
      g_generation++;
      ctui_wm_tray_clear(t);
      changed(t);
    }
    return 0;
  }
  if (name[0] == ':' && !owner[0]) {
    if (t->watching) {
      watcher_forget(t, name);
    }
    /* don't wait for the watcher's word: an item whose owner left is gone */
    for (int i = t->count - 1; i >= 0; i--) {
      if (strcmp(t->items[i].service, name) == 0) {
        item_unregistered(t, t->items[i].key);
      }
    }
  }
  return 0;
}

/* NameAcquired/NameLost for the watcher name */
static int on_name(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = userdata;
  const char *name;
  if (sd_bus_message_read(m, "s", &name) < 0 ||
      strcmp(name, CTUI_WM_WATCHER_NAME) != 0) {
    return 0;
  }
  int acquired = strcmp(sd_bus_message_get_member(m), "NameAcquired") == 0;
  ctui_logf(E_INF, "[CTUI_WM:TRAY] - %s the fallback watcher @ tick %d\n",
            acquired ? "now" : "no longer", ctui_tick_advance());
  t->watching = acquired;
  if (!acquired) {
    strlist_free(&t->watched);
    strlist_free(&t->hosts);
  }
  return 0;
}

int ctui_wm_tray_bus(CTUI_WM_TRAY *t, sd_bus *bus) {
  t->bus = bus;
  g_generation++;
  snprintf(t->host_name, sizeof t->host_name, "org.kde.StatusNotifierHost-%d",
           (int)getpid());
  int r = 0, s = 0;
  if (r >= 0) {
    r = sd_bus_add_match(bus, &t->slots[s++],
                         "type='signal',sender='org.freedesktop.DBus',"
                         "interface='org.freedesktop.DBus',"
                         "member='NameOwnerChanged'",
                         on_owner_changed, t);
  }
  if (r >= 0) {
    r = sd_bus_match_signal(bus, &t->slots[s++], NULL, NULL,
                            CTUI_WM_WATCHER_IFACE, NULL, on_watcher_signal, t);
  }
  if (r >= 0) {
    r = sd_bus_match_signal(bus, &t->slots[s++], NULL, NULL, CTUI_WM_ITEM_IFACE,
                            NULL, on_item_signal, t);
  }
  if (r >= 0) {
    r = sd_bus_match_signal(bus, &t->slots[s++], "org.freedesktop.DBus",
                            "/org/freedesktop/DBus", "org.freedesktop.DBus",
                            "NameAcquired", on_name, t);
  }
  if (r >= 0) {
    r = sd_bus_match_signal(bus, &t->slots[s++], "org.freedesktop.DBus",
                            "/org/freedesktop/DBus", "org.freedesktop.DBus",
                            "NameLost", on_name, t);
  }
  if (r >= 0) {
    r = sd_bus_add_object_vtable(bus, &t->slots[s++], CTUI_WM_WATCHER_PATH,
                                 CTUI_WM_WATCHER_IFACE, WATCHER_VTABLE, t);
  }
  if (r >= 0) {
    r = sd_bus_request_name_async(bus, NULL, t->host_name, 0, NULL, NULL);
  }
  if (r >= 0) {
    /* queued like the notification name: kded6 keeps serving while it's
     * there, and gets the name back (replace) if it restarts */
    r = sd_bus_request_name_async(
        bus, NULL, CTUI_WM_WATCHER_NAME,
        SD_BUS_NAME_QUEUE | SD_BUS_NAME_ALLOW_REPLACEMENT, NULL, NULL);
  }
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:TRAY] - can't join the bus: %s\n", strerror(-r));
    ctui_wm_tray_free(t);
    return -1;
  }
  host_connect(t);
  return 0;
}

/* --- clicks --- */

static void want_menu(CTUI_WM_TRAY *t, CTUI_WM_TRAY_ITEM *item) {
  ctui_logf(E_INF, "[CTUI_WM:TRAY] - menu of %s @ tick %d\n", item->key,
            ctui_tick_advance());
  if (t->menu) {
    t->menu(t, item, t->userdata);
  }
}

static int action_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const sd_bus_error *e = sd_bus_message_get_error(m);
  CTUI_WM_TRAY_ITEM *item =
      e && call_live(c) ? ctui_wm_tray_find(c->t, c->key) : NULL;
  if (item && c->activate && ctui_wm_tray_has_menu(item)) {
    /* libayatana items have no Activate: their menu is all there is */
    want_menu(c->t, item);
  } else if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:TRAY] - %s refused: %s\n", c->key, e->message);
  }
  free(c);
  return 0;
}

int ctui_wm_tray_action(CTUI_WM_TRAY *t, const char *key, const char *action,
                        int delta) {
  CTUI_WM_TRAY_ITEM *item = t->bus ? ctui_wm_tray_find(t, key) : NULL;
  if (!item) {
    return -1;
  }
  /* an ItemIsMenu item wants its menu on a plain click, not Activate */
  if (strcmp(action, "activate") == 0 && item->item_is_menu) {
    action = "context";
  }
  if (strcmp(action, "context") == 0 && ctui_wm_tray_has_menu(item)) {
    want_menu(t, item);
    return 0;
  }
  static const struct {
    const char *action, *method;
  } methods[] = {{"activate", "Activate"},
                 {"secondary", "SecondaryActivate"},
                 {"context", "ContextMenu"}};
  const char *method = NULL;
  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    if (strcmp(action, methods[i].action) == 0) {
      method = methods[i].method;
    }
  }
  if (!method && strcmp(action, "scroll") != 0) {
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:TRAY] - %s %s @ tick %d\n", action, key,
            ctui_tick_advance());
  CALL *c = call_new(t, key);
  c->activate = strcmp(action, "activate") == 0;
  /* x/y are where a menu/window would open; a cell grid has no good
   * answer, and Wayland clients mostly ignore them anyway */
  int r = method ? sd_bus_call_method_async(t->bus, NULL, item->service,
                                            item->path, CTUI_WM_ITEM_IFACE,
                                            method, action_reply, c, "ii", 0, 0)
                 : sd_bus_call_method_async(t->bus, NULL, item->service,
                                            item->path, CTUI_WM_ITEM_IFACE,
                                            "Scroll", action_reply, c, "is",
                                            delta, "vertical");
  if (r < 0) {
    free(c);
    return -1;
  }
  return 0;
}
