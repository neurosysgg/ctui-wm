/* a background app's tray item, menu and notifications (tray.h) */
#define _GNU_SOURCE

#include "app/tray.h"

#include "base/spawn.h"
#include "json/buf.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ITEM_PATH "/StatusNotifierItem"
#define ITEM_IFACE "org.kde.StatusNotifierItem"
#define MENU_PATH "/MenuBar"
#define MENU_IFACE "com.canonical.dbusmenu"
#define SNW_NAME "org.kde.StatusNotifierWatcher"

#define ID_ROOT 0

static const CTUI_WM_TRAY_ENTRY *entry(const CTUI_WM_TRAY *tray, int id) {
  for (int i = 0; i < tray->nentries; i++) {
    if (tray->entries[i].id == id) {
      return &tray->entries[i];
    }
  }

  return NULL;
}

/* --- org.kde.StatusNotifierItem --- */

static int append_pixmaps(CTUI_WM_TRAY *tray, sd_bus_message *reply) {
  int rc = sd_bus_message_open_container(reply, 'a', "(iiay)");
  static const int sizes[] = {22, 44};

  for (size_t k = 0;
       tray->pixmap && rc >= 0 && k < sizeof sizes / sizeof *sizes; k++) {
    int size = sizes[k];
    unsigned char px[44 * 44 * 4];

    memset(px, 0, sizeof px);
    tray->pixmap(tray, px, size);
    rc = sd_bus_message_open_container(reply, 'r', "iiay");

    if (rc >= 0) {
      rc = sd_bus_message_append(reply, "ii", size, size);
    }

    if (rc >= 0) {
      rc = sd_bus_message_append_array(reply, 'y', px, (size_t)size * size * 4);
    }

    if (rc >= 0) {
      rc = sd_bus_message_close_container(reply);
    }
  }

  return rc < 0 ? rc : sd_bus_message_close_container(reply);
}

static int get_prop(sd_bus *bus, const char *path, const char *iface,
                    const char *prop, sd_bus_message *reply, void *ctx,
                    sd_bus_error *err) {
  (void)bus;
  (void)path;
  (void)iface;
  (void)err;
  CTUI_WM_TRAY *tray = ctx;

  if (!strcmp(prop, "Category")) {
    return sd_bus_message_append(
        reply, "s", tray->category ? tray->category : "ApplicationStatus");
  }

  if (!strcmp(prop, "Id")) {
    return sd_bus_message_append(reply, "s", tray->id);
  }

  if (!strcmp(prop, "Title")) {
    return sd_bus_message_append(reply, "s", tray->title);
  }

  if (!strcmp(prop, "Status")) {
    return sd_bus_message_append(reply, "s", tray->status);
  }

  if (!strcmp(prop, "IconName")) {
    return sd_bus_message_append(reply, "s", tray->icon);
  }

  if (!strcmp(prop, "AttentionIconName")) {
    return sd_bus_message_append(
        reply, "s", tray->attention[0] ? tray->attention : tray->icon);
  }

  if (!strcmp(prop, "IconThemePath")) {
    return sd_bus_message_append(reply, "s", "");
  }

  if (!strcmp(prop, "IconPixmap") || !strcmp(prop, "AttentionIconPixmap")) {
    return append_pixmaps(tray, reply);
  }

  if (!strcmp(prop, "ItemIsMenu")) {
    return sd_bus_message_append(reply, "b", 0);
  }

  if (!strcmp(prop, "Menu")) {
    return sd_bus_message_append(reply, "o", MENU_PATH);
  }

  if (!strcmp(prop, "WindowId")) {
    return sd_bus_message_append(reply, "i", 0);
  }

  if (!strcmp(prop, "ToolTip")) {
    int rc = sd_bus_message_open_container(reply, 'r', "sa(iiay)ss");
    if (rc >= 0) {
      rc = sd_bus_message_append(reply, "sa(iiay)ss", tray->icon, 0,
                                 tray->tip_title, tray->tip);
    }

    return rc < 0 ? rc : sd_bus_message_close_container(reply);
  }

  return -ENOENT;
}

static int m_activate(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = ctx;

  if (tray->activate) {
    tray->activate(tray);
  }

  return sd_bus_reply_method_return(msg, "");
}

static int m_secondary(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = ctx;

  if (tray->secondary) {
    tray->secondary(tray);
  }

  return sd_bus_reply_method_return(msg, "");
}

static int m_ignore(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)ctx;
  (void)err;
  return sd_bus_reply_method_return(msg, "");
}

static const sd_bus_vtable ITEM_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("Category", "s", get_prop, 0, 0),
    SD_BUS_PROPERTY("Id", "s", get_prop, 0, 0),
    SD_BUS_PROPERTY("Title", "s", get_prop, 0, 0),
    SD_BUS_PROPERTY("Status", "s", get_prop, 0, 0),
    SD_BUS_PROPERTY("WindowId", "i", get_prop, 0, 0),
    SD_BUS_PROPERTY("IconName", "s", get_prop, 0, 0),
    SD_BUS_PROPERTY("IconPixmap", "a(iiay)", get_prop, 0, 0),
    SD_BUS_PROPERTY("AttentionIconName", "s", get_prop, 0, 0),
    SD_BUS_PROPERTY("AttentionIconPixmap", "a(iiay)", get_prop, 0, 0),
    SD_BUS_PROPERTY("IconThemePath", "s", get_prop, 0, 0),
    SD_BUS_PROPERTY("ToolTip", "(sa(iiay)ss)", get_prop, 0, 0),
    SD_BUS_PROPERTY("ItemIsMenu", "b", get_prop, 0, 0),
    SD_BUS_PROPERTY("Menu", "o", get_prop, 0, 0),
    SD_BUS_METHOD("Activate", "ii", "", m_activate, 0),
    SD_BUS_METHOD("SecondaryActivate", "ii", "", m_secondary, 0),
    SD_BUS_METHOD("ContextMenu", "ii", "", m_ignore, 0),
    SD_BUS_METHOD("Scroll", "is", "", m_ignore, 0),
    SD_BUS_SIGNAL("NewTitle", "", 0),
    SD_BUS_SIGNAL("NewIcon", "", 0),
    SD_BUS_SIGNAL("NewAttentionIcon", "", 0),
    SD_BUS_SIGNAL("NewToolTip", "", 0),
    SD_BUS_SIGNAL("NewStatus", "s", 0),
    SD_BUS_VTABLE_END};

/* --- com.canonical.dbusmenu --- */

static int prop_s(sd_bus_message *msg, const char *key, const char *value) {
  return sd_bus_message_append(msg, "{sv}", key, "s", value);
}

static int item_props(const CTUI_WM_TRAY *tray, sd_bus_message *msg, int id) {
  int rc = sd_bus_message_open_container(msg, 'a', "{sv}");
  if (rc < 0) {
    return rc;
  }

  const CTUI_WM_TRAY_ENTRY *tray_entry = entry(tray, id);
  if (id == ID_ROOT) {
    rc = prop_s(msg, "children-display", "submenu");
  }

  else if (tray_entry && tray_entry->id == CTUI_WM_TRAY_SEP) {
    rc = prop_s(msg, "type", "separator");
  }

  else if (tray_entry) {
    rc = prop_s(msg, "label", tray_entry->label);
    if (rc >= 0 && tray_entry->icon[0]) {
      rc = prop_s(msg, "icon-name", tray_entry->icon);
    }

    if (rc >= 0 && tray_entry->disabled) {
      rc = sd_bus_message_append(msg, "{sv}", "enabled", "b", 0);
    }
  }

  return rc < 0 ? rc : sd_bus_message_close_container(msg);
}

/* separators share an id: each one's position in the menu is its id
 * instead, above the entries' ids */
#define SEP_ID 0x40000000
static int menu_id(const CTUI_WM_TRAY *tray, int slot) {
  return tray->entries[slot].id == CTUI_WM_TRAY_SEP ? SEP_ID + slot
                                                    : tray->entries[slot].id;
}

static int known_id(const CTUI_WM_TRAY *tray, int id) {
  if (id == ID_ROOT) {
    return 1;
  }

  for (int k = 0; k < tray->nentries; k++) {
    if (menu_id(tray, k) == id) {
      return 1;
    }
  }

  return 0;
}

/* an id's props (a separator's by its position) */
static int props_of(const CTUI_WM_TRAY *tray, sd_bus_message *msg, int id) {
  if (id >= SEP_ID && id - SEP_ID < tray->nentries) {
    return item_props(tray, msg, CTUI_WM_TRAY_SEP);
  }

  return item_props(tray, msg, id);
}

/* (ia{sv}av): id's item, with its children if it's the root */
static int layout(const CTUI_WM_TRAY *tray, sd_bus_message *msg, int id) {
  int rc = sd_bus_message_open_container(msg, 'r', "ia{sv}av");
  if (rc >= 0) {
    rc = sd_bus_message_append(msg, "i", id);
  }

  if (rc >= 0) {
    rc = props_of(tray, msg, id);
  }

  if (rc >= 0) {
    rc = sd_bus_message_open_container(msg, 'a', "v");
  }

  for (int k = 0; rc >= 0 && id == ID_ROOT && k < tray->nentries; k++) {
    rc = sd_bus_message_open_container(msg, 'v', "(ia{sv}av)");
    if (rc >= 0) {
      rc = layout(tray, msg, menu_id(tray, k));
    }

    if (rc >= 0) {
      rc = sd_bus_message_close_container(msg);
    }
  }

  if (rc >= 0) {
    rc = sd_bus_message_close_container(msg);
  }

  return rc < 0 ? rc : sd_bus_message_close_container(msg);
}

static int m_get_layout(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  CTUI_WM_TRAY *tray = ctx;
  int parent = 0;
  int depth = 0;
  int rc = sd_bus_message_read(msg, "ii", &parent, &depth);

  if (rc < 0) {
    return rc;
  }

  if (!known_id(tray, parent)) {
    return sd_bus_error_setf(err, "org.freedesktop.DBus.Error.InvalidArgs",
                             "no item %d", parent);
  }

  sd_bus_message *reply = NULL;
  rc = sd_bus_message_new_method_return(msg, &reply);

  if (rc >= 0) {
    rc = sd_bus_message_append(reply, "u", tray->revision);
  }

  if (rc >= 0) {
    rc = layout(tray, reply, parent);
  }

  if (rc >= 0) {
    rc = sd_bus_send(NULL, reply, NULL);
  }

  sd_bus_message_unref(reply);
  return rc;
}

static int m_group_props(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = ctx;
  int *ids = NULL;
  size_t len = 0;
  int rc = sd_bus_message_read_array(msg, 'i', (const void **)&ids, &len);

  if (rc < 0) {
    return rc;
  }

  size_t size = len / sizeof(int);
  sd_bus_message *reply = NULL;

  rc = sd_bus_message_new_method_return(msg, &reply);
  if (rc >= 0) {
    rc = sd_bus_message_open_container(reply, 'a', "(ia{sv})");
  }

  for (size_t i = 0; rc >= 0 && i < size; i++) {
    int id;
    memcpy(&id, (const char *)ids + i * sizeof id, sizeof id);

    if (!known_id(tray, id)) {
      continue;
    }

    rc = sd_bus_message_open_container(reply, 'r', "ia{sv}");
    if (rc >= 0) {
      rc = sd_bus_message_append(reply, "i", id);
    }

    if (rc >= 0) {
      rc = props_of(tray, reply, id);
    }

    if (rc >= 0) {
      rc = sd_bus_message_close_container(reply);
    }
  }

  if (rc >= 0) {
    rc = sd_bus_message_close_container(reply);
  }

  if (rc >= 0) {
    rc = sd_bus_send(NULL, reply, NULL);
  }

  sd_bus_message_unref(reply);
  return rc;
}

static void menu_event(CTUI_WM_TRAY *tray, int id, const char *what) {
  const CTUI_WM_TRAY_ENTRY *tray_entry =
      id > 0 && id < SEP_ID ? entry(tray, id) : NULL;
  if (!strcmp(what, "clicked") && tray_entry && !tray_entry->disabled &&
      tray->menu) {
    tray->menu(tray, id);
  }
}

static int m_event(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)err;
  int id = 0;
  const char *what = "";
  int rc = sd_bus_message_read(msg, "is", &id, &what);

  if (rc < 0) {
    return rc;
  }

  /* replied first: the handler may be a long one (a terminal started) */
  rc = sd_bus_reply_method_return(msg, "");
  menu_event(ctx, id, what);
  return rc;
}

static int m_event_group(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)err;
  int rc = sd_bus_message_enter_container(msg, 'a', "(isvu)");

  while (rc > 0 &&
         (rc = sd_bus_message_enter_container(msg, 'r', "isvu")) > 0) {
    int id = 0;
    const char *what = "";

    rc = sd_bus_message_read(msg, "is", &id, &what);
    if (rc >= 0) {
      menu_event(ctx, id, what);
      rc = sd_bus_message_skip(msg, "vu");
    }

    if (rc >= 0) {
      rc = sd_bus_message_exit_container(msg);
    }

    if (rc >= 0) {
      rc = 1;
    }
  }

  if (rc < 0) {
    return rc;
  }

  return sd_bus_reply_method_return(msg, "ai", 0);
}

static int m_about_to_show(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)ctx;
  (void)err;
  return sd_bus_reply_method_return(msg, "b", 0);
}

static int m_about_to_show_group(sd_bus_message *msg, void *ctx,
                                 sd_bus_error *err) {
  (void)ctx;
  (void)err;
  return sd_bus_reply_method_return(msg, "aiai", 0, 0);
}

static int m_get_property(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  CTUI_WM_TRAY *tray = ctx;
  int id = 0;
  const char *name = "";
  int rc = sd_bus_message_read(msg, "is", &id, &name);

  if (rc < 0) {
    return rc;
  }

  const CTUI_WM_TRAY_ENTRY *tray_entry =
      id > 0 && id < SEP_ID ? entry(tray, id) : NULL;
  if (tray_entry && !strcmp(name, "label")) {
    return sd_bus_reply_method_return(msg, "v", "s", tray_entry->label);
  }

  return sd_bus_error_setf(err, "org.freedesktop.DBus.Error.InvalidArgs",
                           "no property %s on %d", name, id);
}

static int get_menu_prop(sd_bus *bus, const char *path, const char *iface,
                         const char *prop, sd_bus_message *reply, void *ctx,
                         sd_bus_error *err) {
  (void)bus;
  (void)path;
  (void)iface;
  (void)ctx;
  (void)err;

  if (!strcmp(prop, "Version")) {
    return sd_bus_message_append(reply, "u", 3);
  }

  if (!strcmp(prop, "TextDirection")) {
    return sd_bus_message_append(reply, "s", "ltr");
  }

  if (!strcmp(prop, "Status")) {
    return sd_bus_message_append(reply, "s", "normal");
  }

  if (!strcmp(prop, "IconThemePath")) {
    return sd_bus_message_append(reply, "as", 0);
  }

  return -ENOENT;
}

static const sd_bus_vtable MENU_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("Version", "u", get_menu_prop, 0, 0),
    SD_BUS_PROPERTY("TextDirection", "s", get_menu_prop, 0, 0),
    SD_BUS_PROPERTY("Status", "s", get_menu_prop, 0, 0),
    SD_BUS_PROPERTY("IconThemePath", "as", get_menu_prop, 0, 0),
    SD_BUS_METHOD("GetLayout", "iias", "u(ia{sv}av)", m_get_layout, 0),
    SD_BUS_METHOD("GetGroupProperties", "aias", "a(ia{sv})", m_group_props, 0),
    SD_BUS_METHOD("GetProperty", "is", "v", m_get_property, 0),
    SD_BUS_METHOD("Event", "isvu", "", m_event, 0),
    SD_BUS_METHOD("EventGroup", "a(isvu)", "ai", m_event_group, 0),
    SD_BUS_METHOD("AboutToShow", "i", "b", m_about_to_show, 0),
    SD_BUS_METHOD("AboutToShowGroup", "ai", "aiai", m_about_to_show_group, 0),
    SD_BUS_SIGNAL("ItemsPropertiesUpdated", "a(ia{sv})a(ias)", 0),
    SD_BUS_SIGNAL("LayoutUpdated", "ui", 0),
    SD_BUS_SIGNAL("ItemActivationRequested", "iu", 0),
    SD_BUS_VTABLE_END};

/* --- registration, the tray and logind coming and going --- */

static int registered(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = ctx;

  if (sd_bus_message_is_method_error(msg, NULL)) {
    const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
    ctui_logf(E_WRN, "[CTUI_WM:TRAY] - %s: no tray to show in yet: %s\n",
              tray->id, bus_err && bus_err->message ? bus_err->message : "?");
  }

  else {
    ctui_logf(E_INF, "[CTUI_WM:TRAY] - %s in the tray as %s\n", tray->id,
              tray->item_name);
  }

  return 0;
}

static void register_item(CTUI_WM_TRAY *tray) {
  sd_bus_call_method_async(tray->bus, NULL, SNW_NAME, "/StatusNotifierWatcher",
                           SNW_NAME, "RegisterStatusNotifierItem", registered,
                           tray, "s", tray->item_name);
}

/* a tray (re)started: register with it */
static int on_owner(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)err;
  const char *name = "";
  const char *old = "";
  const char *now = "";

  if (sd_bus_message_read(msg, "sss", &name, &old, &now) >= 0 &&
      !strcmp(name, SNW_NAME) && now[0]) {
    register_item(ctx);
  }

  return 0;
}

static int on_sleep(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = ctx;
  int going = 1;

  if (sd_bus_message_read(msg, "b", &going) >= 0 && !going && tray->resumed) {
    ctui_logf(E_INF, "[CTUI_WM:TRAY] - %s: resumed\n", tray->id);
    tray->resumed(tray);
  }

  return 0;
}

/* --- notifications --- */

/* `text` with & < > escaped (the body may be read as markup) */
static void escaped(CTUI_BUF *buf, const char *text) {
  for (; *text; text++) {
    const char *end = *text == '&'   ? "&amp;"
                      : *text == '<' ? "&lt;"
                      : *text == '>' ? "&gt;"
                                     : NULL;
    if (end) {
      ctui_buf_add(buf, end, strlen(end));
    }

    else {
      ctui_buf_add(buf, text, 1);
    }
  }
}

/* a sent notification's id, kept with its tag */
typedef struct {
  CTUI_WM_TRAY *t;
  char tag[512];
} PENDING;

static int noted(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)err;
  PENDING *pending = ctx;
  CTUI_WM_TRAY *tray = pending->t;
  uint32_t id;

  if (!sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_read(msg, "u", &id) > 0) {
    int slot = tray->nnotes++ % CTUI_WM_TRAY_NOTES;
    tray->notes[slot] = id;
    snprintf(tray->note_tags[slot], sizeof tray->note_tags[slot], "%s",
             pending->tag);
  }

  free(pending);
  return 0;
}

static int on_action(sd_bus_message *msg, void *ctx, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *tray = ctx;
  uint32_t id;
  const char *key;

  if (sd_bus_message_read(msg, "us", &id, &key) < 0 || strcmp(key, "default")) {
    return 0;
  }

  for (int i = 0; i < CTUI_WM_TRAY_NOTES && i < tray->nnotes; i++) {
    if (tray->notes[i] == id) {
      tray->notes[i] = 0;
      if (tray->opened) {
        tray->opened(tray, tray->note_tags[i]);
      }

      break;
    }
  }

  return 0;
}

void ctui_wm_tray_notify(CTUI_WM_TRAY *tray, const char *icon,
                         const char *summary, const char *body,
                         const char *category, const char *tag) {
  if (!tray->bus) {
    return;
  }

  PENDING *pending = calloc(1, sizeof *pending);
  if (!pending) {
    return;
  }

  pending->t = tray;
  snprintf(pending->tag, sizeof pending->tag, "%s", tag ? tag : "");
  CTUI_BUF buf = {0};
  escaped(&buf, body ? body : "");
  int result;

  if (category) {
    result = sd_bus_call_method_async(
        tray->bus, NULL, "org.freedesktop.Notifications",
        "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
        "Notify", noted, pending, "susssasa{sv}i", tray->id, 0u, icon, summary,
        buf.s ? buf.s : "", 2, "default", "Open", 2, "desktop-entry", "s",
        tray->desktop ? tray->desktop : tray->id, "category", "s", category,
        -1);
  }

  else {
    result = sd_bus_call_method_async(
        tray->bus, NULL, "org.freedesktop.Notifications",
        "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
        "Notify", noted, pending, "susssasa{sv}i", tray->id, 0u, icon, summary,
        buf.s ? buf.s : "", 2, "default", "Open", 1, "desktop-entry", "s",
        tray->desktop ? tray->desktop : tray->id, -1);
  }

  if (result < 0) {
    free(pending);
  }

  free(buf.s);
}

/* --- the item --- */

void ctui_wm_tray_update(CTUI_WM_TRAY *tray) {
  if (!tray->bus) {
    return;
  }

  if (strcmp(tray->status, tray->told_status) != 0) {
    snprintf(tray->told_status, sizeof tray->told_status, "%s", tray->status);
    sd_bus_emit_signal(tray->bus, ITEM_PATH, ITEM_IFACE, "NewStatus", "s",
                       tray->status);
  }

  sd_bus_emit_signal(tray->bus, ITEM_PATH, ITEM_IFACE, "NewIcon", "");
  sd_bus_emit_signal(tray->bus, ITEM_PATH, ITEM_IFACE, "NewToolTip", "");
  tray->revision++;
  sd_bus_emit_signal(tray->bus, MENU_PATH, MENU_IFACE, "LayoutUpdated", "ui",
                     tray->revision, 0);
}

int ctui_wm_tray_open(CTUI_WM_TRAY *tray) {
  if (!tray->status[0]) {
    snprintf(tray->status, sizeof tray->status, "Passive");
  }

  tray->bus = ctui_wm_bus_open();
  if (!tray->bus) {
    fprintf(stderr, "%s: no session bus\n", tray->id);
    return -1;
  }

  if (sd_bus_request_name(tray->bus, tray->name, 0) < 0) {
    fprintf(stderr, "%s: already running (%s is taken)\n", tray->id,
            tray->name);
    ctui_wm_tray_close(tray);
    return -1;
  }

  snprintf(tray->item_name, sizeof tray->item_name,
           "org.kde.StatusNotifierItem-%d-1", (int)getpid());
  if (sd_bus_add_object_vtable(tray->bus, NULL, ITEM_PATH, ITEM_IFACE,
                               ITEM_VTABLE, tray) < 0 ||
      sd_bus_add_object_vtable(tray->bus, NULL, MENU_PATH, MENU_IFACE,
                               MENU_VTABLE, tray) < 0 ||
      sd_bus_request_name(tray->bus, tray->item_name, 0) < 0) {
    fprintf(stderr, "%s: the tray item couldn't go on the bus\n", tray->id);
    ctui_wm_tray_close(tray);
    return -1;
  }

  sd_bus_add_match(tray->bus, NULL,
                   "type='signal',sender='org.freedesktop.DBus',"
                   "member='NameOwnerChanged',arg0='" SNW_NAME "'",
                   on_owner, tray);
  sd_bus_add_match(tray->bus, NULL,
                   "type='signal',interface='org.freedesktop.Notifications',"
                   "member='ActionInvoked'",
                   on_action, tray);
  register_item(tray);
  tray->sys = ctui_wm_bus_open_system();

  if (tray->sys) {
    sd_bus_add_match(tray->sys, NULL,
                     "type='signal',sender='org.freedesktop.login1',"
                     "interface='org.freedesktop.login1.Manager',"
                     "member='PrepareForSleep'",
                     on_sleep, tray);
  }

  snprintf(tray->told_status, sizeof tray->told_status, "%s", tray->status);
  return 0;
}

void ctui_wm_tray_close(CTUI_WM_TRAY *tray) {
  if (tray->bus) {
    ctui_wm_bus_close(tray->bus);
  }

  if (tray->sys) {
    ctui_wm_bus_close(tray->sys);
  }

  tray->bus = tray->sys = NULL;
}

int ctui_wm_tray_prepare(CTUI_WM_TRAY *tray, struct pollfd *poll_fd,
                         long *timeout_ms) {
  int count = 0;
  if (tray->bus) {
    ctui_wm_bus_prepare(tray->bus, &poll_fd[count++], timeout_ms);
  }

  if (tray->sys) {
    ctui_wm_bus_prepare(tray->sys, &poll_fd[count++], timeout_ms);
  }

  return count;
}

void ctui_wm_tray_dispatch(CTUI_WM_TRAY *tray) {
  if (tray->bus) {
    ctui_wm_bus_dispatch(tray->bus);
  }

  if (tray->sys) {
    ctui_wm_bus_dispatch(tray->sys);
  }
}

/* --- starting the app --- */

const char *ctui_wm_tray_self(char *buf, size_t cap, const char *fallback) {
  ssize_t got = readlink("/proc/self/exe", buf, cap - 1);
  if (got <= 0) {
    return fallback;
  }

  buf[got] = '\0';
  return buf;
}

int ctui_wm_tray_launch(const CTUI_WM_APPSHELL *shell, char *const argv[]) {
  const char *home = getenv("HOME");
  if (ctui_wm_appshell_tab(shell, home, argv) == 0) {
    return 0;
  }

  /* a desktop terminal: TERM -e argv..., or TERM argv... */
  static const char *const terms[][2] = {{"xdg-terminal-exec", NULL},
                                         {"kitty", NULL},
                                         {"foot", NULL},
                                         {"xterm", "-e"}};
  int count = 0;

  while (argv[count] && count < 30) {
    count++;
  }

  for (size_t i = 0; i < sizeof terms / sizeof *terms; i++) {
    const char *launch_argv[34];
    int slot = 0;

    launch_argv[slot++] = terms[i][0];
    if (terms[i][1]) {
      launch_argv[slot++] = terms[i][1];
    }

    for (int j = 0; j < count; j++) {
      launch_argv[slot++] = argv[j];
    }

    launch_argv[slot] = NULL;
    CTUI_WM_SPAWN spawn = {
        .argv = launch_argv, .cwd = "~", .flags = CTUI_WM_SPAWN_DETACH};
    CTUI_WM_PROC proc;

    if (ctui_wm_spawn(&spawn, &proc) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:TRAY] - %s in %s\n", argv[0], terms[i][0]);
      return 0;
    }
  }

  ctui_logf(E_WRN, "[CTUI_WM:TRAY] - no terminal to run %s in\n", argv[0]);
  return -1;
}
