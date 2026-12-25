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

static int strlist_find(const CTUI_WM_STRLIST *strings, const char *text) {
  for (int i = 0; i < strings->count; i++) {
    if (strcmp(strings->items[i], text) == 0) {
      return i;
    }
  }

  return -1;
}

static void strlist_add(CTUI_WM_STRLIST *strings, const char *text) {
  if (strings->count == strings->cap) {
    strings->cap = strings->cap ? strings->cap * 2 : 8;
    strings->items =
        realloc(strings->items, (size_t)strings->cap * sizeof *strings->items);
  }

  strings->items[strings->count++] = strdup(text);
}

static void strlist_remove_at(CTUI_WM_STRLIST *strings, int i) {
  free(strings->items[i]);
  memmove(&strings->items[i], &strings->items[i + 1],
          (size_t)(strings->count - i - 1) * sizeof *strings->items);
  strings->count--;
}

static void strlist_free(CTUI_WM_STRLIST *strings) {
  while (strings->count) {
    strlist_remove_at(strings, strings->count - 1);
  }

  free(strings->items);
  *strings = (CTUI_WM_STRLIST){0};
}

/* --- the store --- */

void ctui_wm_tray_init(CTUI_WM_TRAY *tray) { *tray = (CTUI_WM_TRAY){0}; }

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

void ctui_wm_tray_clear(CTUI_WM_TRAY *tray) {
  for (int i = 0; i < tray->count; i++) {
    item_free(&tray->items[i]);
  }

  tray->count = 0;
}

void ctui_wm_tray_free(CTUI_WM_TRAY *tray) {
  if (tray->bus) {
    sd_bus_release_name(tray->bus, tray->host_name);
    sd_bus_release_name(tray->bus, CTUI_WM_WATCHER_NAME);
  }

  for (int i = 0; i < CTUI_WM_TRAY_SLOTS; i++) {
    tray->slots[i] = sd_bus_slot_unref(tray->slots[i]);
  }

  ctui_wm_tray_clear(tray);
  free(tray->items);
  strlist_free(&tray->watched);
  strlist_free(&tray->hosts);
  *tray = (CTUI_WM_TRAY){0};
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

CTUI_WM_TRAY_ITEM *ctui_wm_tray_find(CTUI_WM_TRAY *tray, const char *key) {
  for (int i = 0; i < tray->count; i++) {
    if (strcmp(tray->items[i].key, key) == 0) {
      return &tray->items[i];
    }
  }

  return NULL;
}

static void changed(CTUI_WM_TRAY *tray) {
  if (tray->changed) {
    tray->changed(tray, tray->userdata);
  }
}

CTUI_WM_TRAY_ITEM *ctui_wm_tray_add(CTUI_WM_TRAY *tray, const char *key) {
  CTUI_WM_TRAY_ITEM *item = ctui_wm_tray_find(tray, key);
  if (item) {
    return item;
  }

  if (tray->count == tray->cap) {
    tray->cap = tray->cap ? tray->cap * 2 : 8;
    tray->items = realloc(tray->items, (size_t)tray->cap * sizeof *tray->items);
  }

  item = &tray->items[tray->count++];
  *item = (CTUI_WM_TRAY_ITEM){.key = strdup(key)};
  ctui_wm_tray_split_key(key, &item->service, &item->path);

  return item;
}

int ctui_wm_tray_remove(CTUI_WM_TRAY *tray, const char *key) {
  for (int i = 0; i < tray->count; i++) {
    if (strcmp(tray->items[i].key, key) == 0) {
      item_free(&tray->items[i]);
      memmove(&tray->items[i], &tray->items[i + 1],
              (size_t)(tray->count - i - 1) * sizeof *tray->items);
      tray->count--;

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

static void json_field(CTUI_BUF *out, const char *name, const char *value) {
  ctui_buf_printf(out, ",\"%s\":", name);
  ctui_json_quote(out, value ? value : "");
}

int ctui_wm_tray_has_menu(const CTUI_WM_TRAY_ITEM *item) {
  /* "/NO_DBUSMENU" is what some toolkits say when there's none */
  return item->menu && item->menu[0] && strcmp(item->menu, "/") != 0 &&
         strcmp(item->menu, "/NO_DBUSMENU") != 0;
}

void ctui_wm_tray_json(const CTUI_WM_TRAY *tray, CTUI_BUF *out) {
  ctui_buf_add(out, "{\"tray\":[", 9);
  int first = 1;

  for (int i = 0; i < tray->count; i++) {
    const CTUI_WM_TRAY_ITEM *item = &tray->items[i];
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

static CALL *call_new(CTUI_WM_TRAY *tray, const char *key) {
  size_t len = key ? strlen(key) : 0;
  CALL *call = malloc(sizeof(*call) + len + 1);

  call->t = tray;
  call->generation = g_generation;
  call->activate = 0;
  memcpy(call->key, key ? key : "", len + 1);

  return call;
}

/* the call is still wanted: same bus session, same watcher */
static int call_live(const CALL *call) {
  return call->t->bus && call->generation == g_generation;
}

/* IconPixmap: a(iiay), each ARGB32 in network byte order. Keeps the
 * biggest up to 64 px (else the smallest) as RGBA. */
static int read_pixmaps(sd_bus_message *msg, CTUI_WM_TRAY_ITEM *item) {
  free(item->pixmap);
  item->pixmap = NULL;
  item->pixmap_w = item->pixmap_h = 0;
  int rc = sd_bus_message_enter_container(msg, 'v', "a(iiay)");

  if (rc >= 0) {
    rc = sd_bus_message_enter_container(msg, 'a', "(iiay)");
  }

  while (rc >= 0 &&
         (rc = sd_bus_message_enter_container(msg, 'r', "iiay")) > 0) {
    int32_t w;
    int32_t h;
    const void *argb;
    size_t len;

    if ((rc = sd_bus_message_read(msg, "ii", &w, &h)) < 0 ||
        (rc = sd_bus_message_read_array(msg, 'y', &argb, &len)) < 0) {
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

    rc = sd_bus_message_exit_container(msg);
  }

  if (rc >= 0 && (rc = sd_bus_message_exit_container(msg)) >= 0) {
    rc = sd_bus_message_exit_container(msg);
  }

  return rc;
}

/* reads a GetAll a{sv} reply into item; returns <0 on a malformed one */
static int read_props(sd_bus_message *msg, CTUI_WM_TRAY_ITEM *item) {
  int rc = sd_bus_message_enter_container(msg, 'a', "{sv}");
  if (rc < 0) {
    return rc;
  }

  while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key;
    const char *contents;
    char type;

    if ((rc = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (rc = sd_bus_message_peek_type(msg, &type, &contents)) < 0) {
      return rc;
    }

    if (strcmp(contents, "s") == 0 || strcmp(contents, "o") == 0) {
      const char *value;
      if ((rc = sd_bus_message_read(msg, "v", contents, &value)) >= 0) {
        ctui_wm_tray_set(item, key, value);
      }
    }

    else if (strcmp(key, "IconPixmap") == 0 &&
             strcmp(contents, "a(iiay)") == 0) {
      rc = read_pixmaps(msg, item);
    }

    else if (strcmp(key, "ItemIsMenu") == 0 && strcmp(contents, "b") == 0) {
      rc = sd_bus_message_read(msg, "v", "b", &item->item_is_menu);
    }

    else if (strcmp(key, "ToolTip") == 0 &&
             strcmp(contents, "(sa(iiay)ss)") == 0) {
      /* (icon name, icon pixmaps, title, description): the title, or the
       * description if there's no title */
      const char *title;
      const char *desc;

      if ((rc = sd_bus_message_enter_container(msg, 'v', contents)) >= 0 &&
          (rc = sd_bus_message_enter_container(msg, 'r', "sa(iiay)ss")) >= 0 &&
          (rc = sd_bus_message_skip(msg, "sa(iiay)")) >= 0 &&
          (rc = sd_bus_message_read(msg, "ss", &title, &desc)) >= 0) {
        ctui_wm_tray_set(item, "ToolTip", title[0] ? title : desc);
        if ((rc = sd_bus_message_exit_container(msg)) >= 0) {
          rc = sd_bus_message_exit_container(msg);
        }
      }
    }

    else {
      rc = sd_bus_message_skip(msg, "v");
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }
  }

  return rc < 0 ? rc : sd_bus_message_exit_container(msg);
}

static int props_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_TRAY_ITEM *item =
      call_live(call) ? ctui_wm_tray_find(call->t, call->key) : NULL;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (item && bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:TRAY] - can't read %s: %s\n", call->key,
              bus_err->message);
  }

  else if (item) {
    const char *owner = sd_bus_message_get_sender(msg);
    if (item->service[0] != ':' && owner &&
        (!item->owner || strcmp(item->owner, owner) != 0)) {
      free(item->owner);
      item->owner = strdup(owner);
    }

    int rc = read_props(msg, item);
    if (rc < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:TRAY] - %s sent malformed properties: %s\n",
                call->key, strerror(-rc));
    }

    else {
      if (!item->loaded) {
        ctui_logf(E_INF, "[CTUI_WM:TRAY] - item %s: \"%s\" (%s) @ tick %d\n",
                  call->key, item->title ? item->title : "",
                  item->id ? item->id : "", ctui_tick_advance());
      }

      item->loaded = 1;
      changed(call->t);
    }
  }

  free(call);
  return 0;
}

static void fetch_props(CTUI_WM_TRAY *tray, CTUI_WM_TRAY_ITEM *item) {
  CALL *call = call_new(tray, item->key);
  int rc = sd_bus_call_method_async(tray->bus, NULL, item->service, item->path,
                                    "org.freedesktop.DBus.Properties", "GetAll",
                                    props_reply, call, "s", CTUI_WM_ITEM_IFACE);

  if (rc < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TRAY] - can't ask %s: %s\n", item->key,
              strerror(-rc));
    free(call);
  }
}

static void item_registered(CTUI_WM_TRAY *tray, const char *key) {
  if (ctui_wm_tray_find(tray, key)) {
    return;
  }

  fetch_props(tray, ctui_wm_tray_add(tray, key));
}

/* key may be the item's own key, freed by the removal: log first */
static void item_unregistered(CTUI_WM_TRAY *tray, const char *key) {
  if (!ctui_wm_tray_find(tray, key)) {
    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:TRAY] - item %s gone @ tick %d\n", key,
            ctui_tick_advance());
  ctui_wm_tray_remove(tray, key);
  changed(tray);
}

static int items_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_TRAY *tray = call->t;
  int live = call_live(call);

  free(call);
  if (!live) {
    return 0;
  }

  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  char **keys = NULL;

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:TRAY] - can't list items: %s\n",
              bus_err->message);
    return 0;
  }

  if (sd_bus_message_enter_container(msg, 'v', "as") < 0 ||
      sd_bus_message_read_strv(msg, &keys) < 0) {
    ctui_log(E_WRN, "[CTUI_WM:TRAY] - malformed item list\n");
    return 0;
  }

  int count = 0;
  for (char **k = keys; k && *k; k++, count++) {
    item_registered(tray, *k);
    free(*k);
  }

  free(keys);
  ctui_logf(E_INF, "[CTUI_WM:TRAY] - watcher lists %d item(s) @ tick %d\n",
            count, ctui_tick_advance());
  return 0;
}

static int host_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_TRAY *tray = call->t;
  int live = call_live(call);

  free(call);
  if (!live) {
    return 0;
  }

  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  if (bus_err) {
    /* no watcher yet: NameOwnerChanged brings us back once there is one
     * (ours, if nobody else shows up) */
    ctui_logf(E_INF, "[CTUI_WM:TRAY] - no watcher to register with (%s)\n",
              bus_err->message);
    return 0;
  }

  ctui_logf(E_INF, "[CTUI_WM:TRAY] - registered as %s @ tick %d\n",
            tray->host_name, ctui_tick_advance());
  call = call_new(tray, NULL);

  if (sd_bus_call_method_async(
          tray->bus, NULL, CTUI_WM_WATCHER_NAME, CTUI_WM_WATCHER_PATH,
          "org.freedesktop.DBus.Properties", "Get", items_reply, call, "ss",
          CTUI_WM_WATCHER_IFACE, "RegisteredStatusNotifierItems") < 0) {
    free(call);
  }

  return 0;
}

/* (re)starts talking to whoever the watcher is now: every item from the
 * previous one is dropped, since a new watcher starts empty and items
 * re-register with it */
static void host_connect(CTUI_WM_TRAY *tray) {
  g_generation++;
  if (tray->count) {
    ctui_wm_tray_clear(tray);
    changed(tray);
  }

  CALL *call = call_new(tray, NULL);
  if (sd_bus_call_method_async(tray->bus, NULL, CTUI_WM_WATCHER_NAME,
                               CTUI_WM_WATCHER_PATH, CTUI_WM_WATCHER_IFACE,
                               "RegisterStatusNotifierHost", host_reply, call,
                               "s", tray->host_name) < 0) {
    free(call);
  }
}

static int on_watcher_signal(sd_bus_message *msg, void *userdata,
                             sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = userdata;
  const char *member = sd_bus_message_get_member(msg);
  const char *key;

  if (sd_bus_message_read(msg, "s", &key) < 0) {
    return 0;
  }

  if (strcmp(member, "StatusNotifierItemRegistered") == 0) {
    item_registered(tray, key);
  }

  else if (strcmp(member, "StatusNotifierItemUnregistered") == 0) {
    item_unregistered(tray, key);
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
static int on_item_signal(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = userdata;
  const char *sender = sd_bus_message_get_sender(msg);
  const char *path = sd_bus_message_get_path(msg);

  for (int i = 0; sender && path && i < tray->count; i++) {
    CTUI_WM_TRAY_ITEM *item = &tray->items[i];
    if (ctui_wm_tray_item_sent(item, sender, path)) {
      fetch_props(tray, item);
      break;
    }
  }

  return 0;
}

/* --- the fallback watcher --- */

static void watcher_changed(CTUI_WM_TRAY *tray, const char *prop) {
  sd_bus_emit_properties_changed(tray->bus, CTUI_WM_WATCHER_PATH,
                                 CTUI_WM_WATCHER_IFACE, prop, NULL);
}

static int method_register_item(sd_bus_message *msg, void *userdata,
                                sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = userdata;
  const char *arg;
  int rc = sd_bus_message_read(msg, "s", &arg);

  if (rc < 0) {
    return rc;
  }

  /* "/path" or a bus name; either way the item lives on the sender, and
   * keying it by the sender's unique name is what lets on_item_signal()
   * and a vanished owner find it */
  const char *sender = sd_bus_message_get_sender(msg);
  char key[512];

  snprintf(key, sizeof key, "%s%s", sender ? sender : arg,
           arg[0] == '/' ? arg : CTUI_WM_ITEM_PATH);
  if (strlist_find(&tray->watched, key) < 0) {
    strlist_add(&tray->watched, key);
    ctui_logf(E_INF, "[CTUI_WM:TRAY] - watcher: %s registered @ tick %d\n", key,
              ctui_tick_advance());
    sd_bus_emit_signal(tray->bus, CTUI_WM_WATCHER_PATH, CTUI_WM_WATCHER_IFACE,
                       "StatusNotifierItemRegistered", "s", key);
    watcher_changed(tray, "RegisteredStatusNotifierItems");
  }

  return sd_bus_reply_method_return(msg, "");
}

static int method_register_host(sd_bus_message *msg, void *userdata,
                                sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = userdata;
  const char *sender = sd_bus_message_get_sender(msg);

  if (sender && strlist_find(&tray->hosts, sender) < 0) {
    strlist_add(&tray->hosts, sender);
    sd_bus_emit_signal(tray->bus, CTUI_WM_WATCHER_PATH, CTUI_WM_WATCHER_IFACE,
                       "StatusNotifierHostRegistered", "");

    if (tray->hosts.count == 1) {
      watcher_changed(tray, "IsStatusNotifierHostRegistered");
    }
  }

  return sd_bus_reply_method_return(msg, "");
}

static int get_items(sd_bus *bus, const char *path, const char *iface,
                     const char *prop, sd_bus_message *reply, void *userdata,
                     sd_bus_error *err) {
  (void)bus;
  (void)path;
  (void)iface;
  (void)prop;
  (void)err;
  CTUI_WM_TRAY *tray = userdata;
  int rc = sd_bus_message_open_container(reply, 'a', "s");

  for (int i = 0; rc >= 0 && i < tray->watched.count; i++) {
    rc = sd_bus_message_append(reply, "s", tray->watched.items[i]);
  }

  return rc < 0 ? rc : sd_bus_message_close_container(reply);
}

static int get_host_registered(sd_bus *bus, const char *path, const char *iface,
                               const char *prop, sd_bus_message *reply,
                               void *userdata, sd_bus_error *err) {
  (void)bus;
  (void)path;
  (void)iface;
  (void)prop;
  (void)err;
  CTUI_WM_TRAY *tray = userdata;

  return sd_bus_message_append(reply, "b", tray->hosts.count > 0);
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
static void watcher_forget(CTUI_WM_TRAY *tray, const char *owner) {
  size_t len = strlen(owner);
  for (int i = 0; i < tray->watched.count;) {
    const char *key = tray->watched.items[i];
    if (strncmp(key, owner, len) == 0 && key[len] == '/') {
      ctui_logf(E_INF, "[CTUI_WM:TRAY] - watcher: %s gone @ tick %d\n", key,
                ctui_tick_advance());
      sd_bus_emit_signal(tray->bus, CTUI_WM_WATCHER_PATH, CTUI_WM_WATCHER_IFACE,
                         "StatusNotifierItemUnregistered", "s", key);
      strlist_remove_at(&tray->watched, i);
      watcher_changed(tray, "RegisteredStatusNotifierItems");
    }

    else {
      i++;
    }
  }

  int h = strlist_find(&tray->hosts, owner);
  if (h >= 0) {
    strlist_remove_at(&tray->hosts, h);
    sd_bus_emit_signal(tray->bus, CTUI_WM_WATCHER_PATH, CTUI_WM_WATCHER_IFACE,
                       "StatusNotifierHostUnregistered", "");

    if (!tray->hosts.count) {
      watcher_changed(tray, "IsStatusNotifierHostRegistered");
    }
  }
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = userdata;
  const char *name;
  const char *old;
  const char *owner;

  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0) {
    return 0;
  }

  if (strcmp(name, CTUI_WM_WATCHER_NAME) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:TRAY] - watcher is now %s @ tick %d\n",
              owner[0] ? owner : "(nobody)", ctui_tick_advance());
    if (owner[0]) {
      host_connect(tray);
    }

    else {
      g_generation++;
      ctui_wm_tray_clear(tray);
      changed(tray);
    }

    return 0;
  }

  if (name[0] == ':' && !owner[0]) {
    if (tray->watching) {
      watcher_forget(tray, name);
    }

    /* don't wait for the watcher's word: an item whose owner left is gone */
    for (int i = tray->count - 1; i >= 0; i--) {
      if (strcmp(tray->items[i].service, name) == 0) {
        item_unregistered(tray, tray->items[i].key);
      }
    }
  }

  return 0;
}

/* NameAcquired/NameLost for the watcher name */
static int on_name(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = userdata;
  const char *name;

  if (sd_bus_message_read(msg, "s", &name) < 0 ||
      strcmp(name, CTUI_WM_WATCHER_NAME) != 0) {
    return 0;
  }

  int acquired = strcmp(sd_bus_message_get_member(msg), "NameAcquired") == 0;
  ctui_logf(E_INF, "[CTUI_WM:TRAY] - %s the fallback watcher @ tick %d\n",
            acquired ? "now" : "no longer", ctui_tick_advance());
  tray->watching = acquired;

  if (!acquired) {
    strlist_free(&tray->watched);
    strlist_free(&tray->hosts);
  }

  return 0;
}

int ctui_wm_tray_bus(CTUI_WM_TRAY *tray, sd_bus *bus) {
  tray->bus = bus;
  g_generation++;
  snprintf(tray->host_name, sizeof tray->host_name,
           "org.kde.StatusNotifierHost-%d", (int)getpid());
  int result = 0;
  int slot_at = 0;

  if (result >= 0) {
    result = sd_bus_add_match(bus, &tray->slots[slot_at++],
                              "type='signal',sender='org.freedesktop.DBus',"
                              "interface='org.freedesktop.DBus',"
                              "member='NameOwnerChanged'",
                              on_owner_changed, tray);
  }

  if (result >= 0) {
    result = sd_bus_match_signal(bus, &tray->slots[slot_at++], NULL, NULL,
                                 CTUI_WM_WATCHER_IFACE, NULL, on_watcher_signal,
                                 tray);
  }

  if (result >= 0) {
    result =
        sd_bus_match_signal(bus, &tray->slots[slot_at++], NULL, NULL,
                            CTUI_WM_ITEM_IFACE, NULL, on_item_signal, tray);
  }

  if (result >= 0) {
    result = sd_bus_match_signal(
        bus, &tray->slots[slot_at++], "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameAcquired",
        on_name, tray);
  }

  if (result >= 0) {
    result =
        sd_bus_match_signal(bus, &tray->slots[slot_at++],
                            "org.freedesktop.DBus", "/org/freedesktop/DBus",
                            "org.freedesktop.DBus", "NameLost", on_name, tray);
  }

  if (result >= 0) {
    result = sd_bus_add_object_vtable(
        bus, &tray->slots[slot_at++], CTUI_WM_WATCHER_PATH,
        CTUI_WM_WATCHER_IFACE, WATCHER_VTABLE, tray);
  }

  if (result >= 0) {
    result =
        sd_bus_request_name_async(bus, NULL, tray->host_name, 0, NULL, NULL);
  }

  if (result >= 0) {
    /* queued like the notification name: kded6 keeps serving while it's
     * there, and gets the name back (replace) if it restarts */
    result = sd_bus_request_name_async(
        bus, NULL, CTUI_WM_WATCHER_NAME,
        SD_BUS_NAME_QUEUE | SD_BUS_NAME_ALLOW_REPLACEMENT, NULL, NULL);
  }

  if (result < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:TRAY] - can't join the bus: %s\n",
              strerror(-result));
    ctui_wm_tray_free(tray);
    return -1;
  }

  host_connect(tray);
  return 0;
}

/* --- clicks --- */

static void want_menu(CTUI_WM_TRAY *tray, CTUI_WM_TRAY_ITEM *item) {
  ctui_logf(E_INF, "[CTUI_WM:TRAY] - menu of %s @ tick %d\n", item->key,
            ctui_tick_advance());
  if (tray->menu) {
    tray->menu(tray, item, tray->userdata);
  }
}

static int action_reply(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  CTUI_WM_TRAY_ITEM *item =
      bus_err && call_live(call) ? ctui_wm_tray_find(call->t, call->key) : NULL;

  if (item && call->activate && ctui_wm_tray_has_menu(item)) {
    /* libayatana items have no Activate: their menu is all there is */
    want_menu(call->t, item);
  }

  else if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:TRAY] - %s refused: %s\n", call->key,
              bus_err->message);
  }

  free(call);
  return 0;
}

int ctui_wm_tray_action(CTUI_WM_TRAY *tray, const char *key, const char *action,
                        int delta) {
  CTUI_WM_TRAY_ITEM *item = tray->bus ? ctui_wm_tray_find(tray, key) : NULL;
  if (!item) {
    return -1;
  }

  /* an ItemIsMenu item wants its menu on a plain click, not Activate */
  if (strcmp(action, "activate") == 0 && item->item_is_menu) {
    action = "context";
  }

  if (strcmp(action, "context") == 0 && ctui_wm_tray_has_menu(item)) {
    want_menu(tray, item);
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
  CALL *call = call_new(tray, key);
  call->activate = strcmp(action, "activate") == 0;
  /* x/y are where a menu/window would open; a cell grid has no good
   * answer, and Wayland clients mostly ignore them anyway */
  int rc =
      method
          ? sd_bus_call_method_async(tray->bus, NULL, item->service, item->path,
                                     CTUI_WM_ITEM_IFACE, method, action_reply,
                                     call, "ii", 0, 0)
          : sd_bus_call_method_async(tray->bus, NULL, item->service, item->path,
                                     CTUI_WM_ITEM_IFACE, "Scroll", action_reply,
                                     call, "is", delta, "vertical");

  if (rc < 0) {
    free(call);
    return -1;
  }

  return 0;
}
