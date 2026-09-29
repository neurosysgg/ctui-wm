/* a background app's tray item, menu and notifications (tray.h) */
#define _GNU_SOURCE

#include "app/tray.h"

#include "base/json.h"
#include "base/spawn.h"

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

static const CTUI_WM_TRAY_ENTRY *entry(const CTUI_WM_TRAY *t, int id) {
  for (int i = 0; i < t->nentries; i++) {
    if (t->entries[i].id == id) {
      return &t->entries[i];
    }
  }
  return NULL;
}

/* --- org.kde.StatusNotifierItem --- */

static int append_pixmaps(CTUI_WM_TRAY *t, sd_bus_message *reply) {
  int r = sd_bus_message_open_container(reply, 'a', "(iiay)");
  static const int sizes[] = {22, 44};
  for (size_t k = 0; t->pixmap && r >= 0 && k < sizeof sizes / sizeof *sizes;
       k++) {
    int s = sizes[k];
    unsigned char px[44 * 44 * 4];
    memset(px, 0, sizeof px);
    t->pixmap(t, px, s);
    r = sd_bus_message_open_container(reply, 'r', "iiay");
    if (r >= 0) {
      r = sd_bus_message_append(reply, "ii", s, s);
    }
    if (r >= 0) {
      r = sd_bus_message_append_array(reply, 'y', px, (size_t)s * s * 4);
    }
    if (r >= 0) {
      r = sd_bus_message_close_container(reply);
    }
  }
  return r < 0 ? r : sd_bus_message_close_container(reply);
}

static int get_prop(sd_bus *bus, const char *path, const char *iface,
                    const char *prop, sd_bus_message *reply, void *ud,
                    sd_bus_error *err) {
  (void)bus;
  (void)path;
  (void)iface;
  (void)err;
  CTUI_WM_TRAY *t = ud;
  if (!strcmp(prop, "Category")) {
    return sd_bus_message_append(reply, "s",
                                 t->category ? t->category
                                             : "ApplicationStatus");
  }
  if (!strcmp(prop, "Id")) {
    return sd_bus_message_append(reply, "s", t->id);
  }
  if (!strcmp(prop, "Title")) {
    return sd_bus_message_append(reply, "s", t->title);
  }
  if (!strcmp(prop, "Status")) {
    return sd_bus_message_append(reply, "s", t->status);
  }
  if (!strcmp(prop, "IconName")) {
    return sd_bus_message_append(reply, "s", t->icon);
  }
  if (!strcmp(prop, "AttentionIconName")) {
    return sd_bus_message_append(reply, "s",
                                 t->attention[0] ? t->attention : t->icon);
  }
  if (!strcmp(prop, "IconThemePath")) {
    return sd_bus_message_append(reply, "s", "");
  }
  if (!strcmp(prop, "IconPixmap") || !strcmp(prop, "AttentionIconPixmap")) {
    return append_pixmaps(t, reply);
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
    int r = sd_bus_message_open_container(reply, 'r', "sa(iiay)ss");
    if (r >= 0) {
      r = sd_bus_message_append(reply, "sa(iiay)ss", t->icon, 0, t->tip_title,
                                t->tip);
    }
    return r < 0 ? r : sd_bus_message_close_container(reply);
  }
  return -ENOENT;
}

static int m_activate(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = ud;
  if (t->activate) {
    t->activate(t);
  }
  return sd_bus_reply_method_return(m, "");
}

static int m_secondary(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = ud;
  if (t->secondary) {
    t->secondary(t);
  }
  return sd_bus_reply_method_return(m, "");
}

static int m_ignore(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  return sd_bus_reply_method_return(m, "");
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

static int prop_s(sd_bus_message *m, const char *k, const char *v) {
  return sd_bus_message_append(m, "{sv}", k, "s", v);
}

static int item_props(const CTUI_WM_TRAY *t, sd_bus_message *m, int id) {
  int r = sd_bus_message_open_container(m, 'a', "{sv}");
  if (r < 0) {
    return r;
  }
  const CTUI_WM_TRAY_ENTRY *e = entry(t, id);
  if (id == ID_ROOT) {
    r = prop_s(m, "children-display", "submenu");
  } else if (e && e->id == CTUI_WM_TRAY_SEP) {
    r = prop_s(m, "type", "separator");
  } else if (e) {
    r = prop_s(m, "label", e->label);
    if (r >= 0 && e->icon[0]) {
      r = prop_s(m, "icon-name", e->icon);
    }
    if (r >= 0 && e->disabled) {
      r = sd_bus_message_append(m, "{sv}", "enabled", "b", 0);
    }
  }
  return r < 0 ? r : sd_bus_message_close_container(m);
}

/* separators share an id: each one's position in the menu is its id
 * instead, above the entries' ids */
#define SEP_ID 0x40000000
static int menu_id(const CTUI_WM_TRAY *t, int k) {
  return t->entries[k].id == CTUI_WM_TRAY_SEP ? SEP_ID + k : t->entries[k].id;
}

static int known_id(const CTUI_WM_TRAY *t, int id) {
  if (id == ID_ROOT) {
    return 1;
  }
  for (int k = 0; k < t->nentries; k++) {
    if (menu_id(t, k) == id) {
      return 1;
    }
  }
  return 0;
}

/* an id's props (a separator's by its position) */
static int props_of(const CTUI_WM_TRAY *t, sd_bus_message *m, int id) {
  if (id >= SEP_ID && id - SEP_ID < t->nentries) {
    return item_props(t, m, CTUI_WM_TRAY_SEP);
  }
  return item_props(t, m, id);
}

/* (ia{sv}av): id's item, with its children if it's the root */
static int layout(const CTUI_WM_TRAY *t, sd_bus_message *m, int id) {
  int r = sd_bus_message_open_container(m, 'r', "ia{sv}av");
  if (r >= 0) {
    r = sd_bus_message_append(m, "i", id);
  }
  if (r >= 0) {
    r = props_of(t, m, id);
  }
  if (r >= 0) {
    r = sd_bus_message_open_container(m, 'a', "v");
  }
  for (int k = 0; r >= 0 && id == ID_ROOT && k < t->nentries; k++) {
    r = sd_bus_message_open_container(m, 'v', "(ia{sv}av)");
    if (r >= 0) {
      r = layout(t, m, menu_id(t, k));
    }
    if (r >= 0) {
      r = sd_bus_message_close_container(m);
    }
  }
  if (r >= 0) {
    r = sd_bus_message_close_container(m);
  }
  return r < 0 ? r : sd_bus_message_close_container(m);
}

static int m_get_layout(sd_bus_message *m, void *ud, sd_bus_error *err) {
  CTUI_WM_TRAY *t = ud;
  int parent = 0, depth = 0;
  int r = sd_bus_message_read(m, "ii", &parent, &depth);
  if (r < 0) {
    return r;
  }
  if (!known_id(t, parent)) {
    return sd_bus_error_setf(err, "org.freedesktop.DBus.Error.InvalidArgs",
                             "no item %d", parent);
  }
  sd_bus_message *reply = NULL;
  r = sd_bus_message_new_method_return(m, &reply);
  if (r >= 0) {
    r = sd_bus_message_append(reply, "u", t->revision);
  }
  if (r >= 0) {
    r = layout(t, reply, parent);
  }
  if (r >= 0) {
    r = sd_bus_send(NULL, reply, NULL);
  }
  sd_bus_message_unref(reply);
  return r;
}

static int m_group_props(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = ud;
  int *ids = NULL;
  size_t len = 0;
  int r = sd_bus_message_read_array(m, 'i', (const void **)&ids, &len);
  if (r < 0) {
    return r;
  }
  size_t n = len / sizeof(int);
  sd_bus_message *reply = NULL;
  r = sd_bus_message_new_method_return(m, &reply);
  if (r >= 0) {
    r = sd_bus_message_open_container(reply, 'a', "(ia{sv})");
  }
  for (size_t i = 0; r >= 0 && i < n; i++) {
    int id;
    memcpy(&id, (const char *)ids + i * sizeof id, sizeof id);
    if (!known_id(t, id)) {
      continue;
    }
    r = sd_bus_message_open_container(reply, 'r', "ia{sv}");
    if (r >= 0) {
      r = sd_bus_message_append(reply, "i", id);
    }
    if (r >= 0) {
      r = props_of(t, reply, id);
    }
    if (r >= 0) {
      r = sd_bus_message_close_container(reply);
    }
  }
  if (r >= 0) {
    r = sd_bus_message_close_container(reply);
  }
  if (r >= 0) {
    r = sd_bus_send(NULL, reply, NULL);
  }
  sd_bus_message_unref(reply);
  return r;
}

static void menu_event(CTUI_WM_TRAY *t, int id, const char *what) {
  const CTUI_WM_TRAY_ENTRY *e = id > 0 && id < SEP_ID ? entry(t, id) : NULL;
  if (!strcmp(what, "clicked") && e && !e->disabled && t->menu) {
    t->menu(t, id);
  }
}

static int m_event(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)err;
  int id = 0;
  const char *what = "";
  int r = sd_bus_message_read(m, "is", &id, &what);
  if (r < 0) {
    return r;
  }
  /* replied first: the handler may be a long one (a terminal started) */
  r = sd_bus_reply_method_return(m, "");
  menu_event(ud, id, what);
  return r;
}

static int m_event_group(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)err;
  int r = sd_bus_message_enter_container(m, 'a', "(isvu)");
  while (r > 0 && (r = sd_bus_message_enter_container(m, 'r', "isvu")) > 0) {
    int id = 0;
    const char *what = "";
    r = sd_bus_message_read(m, "is", &id, &what);
    if (r >= 0) {
      menu_event(ud, id, what);
      r = sd_bus_message_skip(m, "vu");
    }
    if (r >= 0) {
      r = sd_bus_message_exit_container(m);
    }
    if (r >= 0) {
      r = 1;
    }
  }
  if (r < 0) {
    return r;
  }
  return sd_bus_reply_method_return(m, "ai", 0);
}

static int m_about_to_show(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  return sd_bus_reply_method_return(m, "b", 0);
}

static int m_about_to_show_group(sd_bus_message *m, void *ud,
                                 sd_bus_error *err) {
  (void)ud;
  (void)err;
  return sd_bus_reply_method_return(m, "aiai", 0, 0);
}

static int m_get_property(sd_bus_message *m, void *ud, sd_bus_error *err) {
  CTUI_WM_TRAY *t = ud;
  int id = 0;
  const char *name = "";
  int r = sd_bus_message_read(m, "is", &id, &name);
  if (r < 0) {
    return r;
  }
  const CTUI_WM_TRAY_ENTRY *e = id > 0 && id < SEP_ID ? entry(t, id) : NULL;
  if (e && !strcmp(name, "label")) {
    return sd_bus_reply_method_return(m, "v", "s", e->label);
  }
  return sd_bus_error_setf(err, "org.freedesktop.DBus.Error.InvalidArgs",
                           "no property %s on %d", name, id);
}

static int get_menu_prop(sd_bus *bus, const char *path, const char *iface,
                         const char *prop, sd_bus_message *reply, void *ud,
                         sd_bus_error *err) {
  (void)bus;
  (void)path;
  (void)iface;
  (void)ud;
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

static int registered(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = ud;
  if (sd_bus_message_is_method_error(m, NULL)) {
    const sd_bus_error *e = sd_bus_message_get_error(m);
    ctui_logf(E_WRN, "[CTUI_WM:TRAY] - %s: no tray to show in yet: %s\n", t->id,
              e && e->message ? e->message : "?");
  } else {
    ctui_logf(E_INF, "[CTUI_WM:TRAY] - %s in the tray as %s\n", t->id,
              t->item_name);
  }
  return 0;
}

static void register_item(CTUI_WM_TRAY *t) {
  sd_bus_call_method_async(t->bus, NULL, SNW_NAME, "/StatusNotifierWatcher",
                           SNW_NAME, "RegisterStatusNotifierItem", registered,
                           t, "s", t->item_name);
}

/* a tray (re)started: register with it */
static int on_owner(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)err;
  const char *name = "", *old = "", *now = "";
  if (sd_bus_message_read(m, "sss", &name, &old, &now) >= 0 &&
      !strcmp(name, SNW_NAME) && now[0]) {
    register_item(ud);
  }
  return 0;
}

static int on_sleep(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = ud;
  int going = 1;
  if (sd_bus_message_read(m, "b", &going) >= 0 && !going && t->resumed) {
    ctui_logf(E_INF, "[CTUI_WM:TRAY] - %s: resumed\n", t->id);
    t->resumed(t);
  }
  return 0;
}

/* --- notifications --- */

/* s with & < > escaped (the body may be read as markup) */
static void escaped(CTUI_WM_BUF *b, const char *s) {
  for (; *s; s++) {
    const char *e = *s == '&'   ? "&amp;"
                    : *s == '<' ? "&lt;"
                    : *s == '>' ? "&gt;"
                                : NULL;
    if (e) {
      ctui_wm_buf_add(b, e, strlen(e));
    } else {
      ctui_wm_buf_add(b, s, 1);
    }
  }
}

/* a sent notification's id, kept with its tag */
typedef struct {
  CTUI_WM_TRAY *t;
  char tag[512];
} PENDING;

static int noted(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)err;
  PENDING *p = ud;
  CTUI_WM_TRAY *t = p->t;
  uint32_t id;
  if (!sd_bus_message_is_method_error(m, NULL) &&
      sd_bus_message_read(m, "u", &id) > 0) {
    int k = t->nnotes++ % CTUI_WM_TRAY_NOTES;
    t->notes[k] = id;
    snprintf(t->note_tags[k], sizeof t->note_tags[k], "%s", p->tag);
  }
  free(p);
  return 0;
}

static int on_action(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)err;
  CTUI_WM_TRAY *t = ud;
  uint32_t id;
  const char *key;
  if (sd_bus_message_read(m, "us", &id, &key) < 0 || strcmp(key, "default")) {
    return 0;
  }
  for (int i = 0; i < CTUI_WM_TRAY_NOTES && i < t->nnotes; i++) {
    if (t->notes[i] == id) {
      t->notes[i] = 0;
      if (t->opened) {
        t->opened(t, t->note_tags[i]);
      }
      break;
    }
  }
  return 0;
}

void ctui_wm_tray_notify(CTUI_WM_TRAY *t, const char *icon,
                         const char *summary, const char *body,
                         const char *category, const char *tag) {
  if (!t->bus) {
    return;
  }
  PENDING *p = calloc(1, sizeof *p);
  if (!p) {
    return;
  }
  p->t = t;
  snprintf(p->tag, sizeof p->tag, "%s", tag ? tag : "");
  CTUI_WM_BUF b = {0};
  escaped(&b, body ? body : "");
  int r;
  if (category) {
    r = sd_bus_call_method_async(
        t->bus, NULL, "org.freedesktop.Notifications",
        "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
        "Notify", noted, p, "susssasa{sv}i", t->id, 0u, icon, summary,
        b.s ? b.s : "", 2, "default", "Open", 2, "desktop-entry", "s",
        t->desktop ? t->desktop : t->id, "category", "s", category, -1);
  } else {
    r = sd_bus_call_method_async(
        t->bus, NULL, "org.freedesktop.Notifications",
        "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
        "Notify", noted, p, "susssasa{sv}i", t->id, 0u, icon, summary,
        b.s ? b.s : "", 2, "default", "Open", 1, "desktop-entry", "s",
        t->desktop ? t->desktop : t->id, -1);
  }
  if (r < 0) {
    free(p);
  }
  free(b.s);
}

/* --- the item --- */

void ctui_wm_tray_update(CTUI_WM_TRAY *t) {
  if (!t->bus) {
    return;
  }
  if (strcmp(t->status, t->told_status) != 0) {
    snprintf(t->told_status, sizeof t->told_status, "%s", t->status);
    sd_bus_emit_signal(t->bus, ITEM_PATH, ITEM_IFACE, "NewStatus", "s",
                       t->status);
  }
  sd_bus_emit_signal(t->bus, ITEM_PATH, ITEM_IFACE, "NewIcon", "");
  sd_bus_emit_signal(t->bus, ITEM_PATH, ITEM_IFACE, "NewToolTip", "");
  t->revision++;
  sd_bus_emit_signal(t->bus, MENU_PATH, MENU_IFACE, "LayoutUpdated", "ui",
                     t->revision, 0);
}

int ctui_wm_tray_open(CTUI_WM_TRAY *t) {
  if (!t->status[0]) {
    snprintf(t->status, sizeof t->status, "Passive");
  }
  t->bus = ctui_wm_bus_open();
  if (!t->bus) {
    fprintf(stderr, "%s: no session bus\n", t->id);
    return -1;
  }
  if (sd_bus_request_name(t->bus, t->name, 0) < 0) {
    fprintf(stderr, "%s: already running (%s is taken)\n", t->id, t->name);
    ctui_wm_tray_close(t);
    return -1;
  }
  snprintf(t->item_name, sizeof t->item_name, "org.kde.StatusNotifierItem-%d-1",
           (int)getpid());
  if (sd_bus_add_object_vtable(t->bus, NULL, ITEM_PATH, ITEM_IFACE, ITEM_VTABLE,
                               t) < 0 ||
      sd_bus_add_object_vtable(t->bus, NULL, MENU_PATH, MENU_IFACE, MENU_VTABLE,
                               t) < 0 ||
      sd_bus_request_name(t->bus, t->item_name, 0) < 0) {
    fprintf(stderr, "%s: the tray item couldn't go on the bus\n", t->id);
    ctui_wm_tray_close(t);
    return -1;
  }
  sd_bus_add_match(t->bus, NULL,
                   "type='signal',sender='org.freedesktop.DBus',"
                   "member='NameOwnerChanged',arg0='" SNW_NAME "'",
                   on_owner, t);
  sd_bus_add_match(t->bus, NULL,
                   "type='signal',interface='org.freedesktop.Notifications',"
                   "member='ActionInvoked'",
                   on_action, t);
  register_item(t);
  t->sys = ctui_wm_bus_open_system();
  if (t->sys) {
    sd_bus_add_match(t->sys, NULL,
                     "type='signal',sender='org.freedesktop.login1',"
                     "interface='org.freedesktop.login1.Manager',"
                     "member='PrepareForSleep'",
                     on_sleep, t);
  }
  snprintf(t->told_status, sizeof t->told_status, "%s", t->status);
  return 0;
}

void ctui_wm_tray_close(CTUI_WM_TRAY *t) {
  if (t->bus) {
    ctui_wm_bus_close(t->bus);
  }
  if (t->sys) {
    ctui_wm_bus_close(t->sys);
  }
  t->bus = t->sys = NULL;
}

int ctui_wm_tray_prepare(CTUI_WM_TRAY *t, struct pollfd *p, long *timeout_ms) {
  int n = 0;
  if (t->bus) {
    ctui_wm_bus_prepare(t->bus, &p[n++], timeout_ms);
  }
  if (t->sys) {
    ctui_wm_bus_prepare(t->sys, &p[n++], timeout_ms);
  }
  return n;
}

void ctui_wm_tray_dispatch(CTUI_WM_TRAY *t) {
  if (t->bus) {
    ctui_wm_bus_dispatch(t->bus);
  }
  if (t->sys) {
    ctui_wm_bus_dispatch(t->sys);
  }
}

/* --- starting the app --- */

const char *ctui_wm_tray_self(char *buf, size_t cap, const char *fallback) {
  ssize_t n = readlink("/proc/self/exe", buf, cap - 1);
  if (n <= 0) {
    return fallback;
  }
  buf[n] = '\0';
  return buf;
}

int ctui_wm_tray_launch(const CTUI_WM_APPSHELL *sh, char *const argv[]) {
  const char *home = getenv("HOME");
  if (ctui_wm_appshell_tab(sh, home, argv) == 0) {
    return 0;
  }
  /* a desktop terminal: TERM -e argv..., or TERM argv... */
  static const char *const terms[][2] = {{"xdg-terminal-exec", NULL},
                                         {"kitty", NULL},
                                         {"foot", NULL},
                                         {"xterm", "-e"}};
  int n = 0;
  while (argv[n] && n < 30) {
    n++;
  }
  for (size_t i = 0; i < sizeof terms / sizeof *terms; i++) {
    const char *av[34];
    int k = 0;
    av[k++] = terms[i][0];
    if (terms[i][1]) {
      av[k++] = terms[i][1];
    }
    for (int j = 0; j < n; j++) {
      av[k++] = argv[j];
    }
    av[k] = NULL;
    CTUI_WM_SPAWN sp = {.argv = av, .cwd = "~", .flags = CTUI_WM_SPAWN_DETACH};
    CTUI_WM_PROC p;
    if (ctui_wm_spawn(&sp, &p) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:TRAY] - %s in %s\n", argv[0], terms[i][0]);
      return 0;
    }
  }
  ctui_logf(E_WRN, "[CTUI_WM:TRAY] - no terminal to run %s in\n", argv[0]);
  return -1;
}
