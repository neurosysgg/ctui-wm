/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/menu.h"

#include "json/json.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CTUI_WM_DBUSMENU_IFACE "com.canonical.dbusmenu"

/* --- the tree --- */

char *ctui_wm_menu_label(const char *mnemonic) {
  size_t len = strlen(mnemonic);
  char *out = malloc(len + 1);
  char *out_at = out;

  for (const char *text = mnemonic; *text; text++) {
    if (*text == '_') {
      if (text[1] != '_') {
        continue; /* a mnemonic marker */
      }

      text++; /* "__" is a literal underscore */
    }

    *out_at++ = *text;
  }

  *out_at = '\0';
  return out;
}

CTUI_WM_MENU_NODE *ctui_wm_menu_node_add(CTUI_WM_MENU_NODE *parent, int id) {
  if (parent->count == parent->cap) {
    parent->cap = parent->cap ? parent->cap * 2 : 8;
    parent->children = realloc(parent->children,
                               (size_t)parent->cap * sizeof *parent->children);
  }

  CTUI_WM_MENU_NODE *node = &parent->children[parent->count++];
  *node =
      (CTUI_WM_MENU_NODE){.id = id, .enabled = 1, .visible = 1, .state = -1};
  return node;
}

void ctui_wm_menu_node_clear(CTUI_WM_MENU_NODE *node) {
  for (int i = 0; i < node->count; i++) {
    ctui_wm_menu_node_clear(&node->children[i]);
  }

  free(node->children);
  free(node->label);
  free(node->icon_name);
  free(node->icon_path);
  free(node->icon_data);
  *node = (CTUI_WM_MENU_NODE){
      .id = node->id, .enabled = 1, .visible = 1, .state = -1};
}

CTUI_WM_MENU_NODE *ctui_wm_menu_node_find(CTUI_WM_MENU_NODE *node, int id) {
  if (node->id == id) {
    return node;
  }

  for (int i = 0; i < node->count; i++) {
    CTUI_WM_MENU_NODE *found = ctui_wm_menu_node_find(&node->children[i], id);
    if (found) {
      return found;
    }
  }

  return NULL;
}

/* the widest visible label anywhere under node */
static int widest(const CTUI_WM_MENU_NODE *node) {
  int w = 0;
  for (int i = 0; i < node->count; i++) {
    const CTUI_WM_MENU_NODE *menu_node = &node->children[i];
    if (!menu_node->visible) {
      continue;
    }

    int width = menu_node->label ? ctui_utf8_width(menu_node->label) : 0;
    if (menu_node->submenu) {
      int sub = widest(menu_node);
      width = width > sub ? width : sub;
    }

    w = width > w ? width : w;
  }

  return w;
}

int ctui_wm_menu_has_icons(const CTUI_WM_MENU_NODE *node) {
  for (int i = 0; i < node->count; i++) {
    const CTUI_WM_MENU_NODE *menu_node = &node->children[i];
    if (menu_node->visible &&
        ((menu_node->icon_path
              ? *menu_node->icon_path
              : menu_node->icon_name || menu_node->icon_data) ||
         ctui_wm_menu_has_icons(menu_node))) {
      return 1;
    }
  }

  return 0;
}

void ctui_wm_menu_size(const CTUI_WM_MENU *menu, int *cols, int *lines) {
  int total = 0;
  for (int i = 0; i < menu->root.count; i++) {
    total += menu->root.children[i].visible;
  }

  /* " [x] Label  > " */
  *cols =
      widest(&menu->root) + 8 + (ctui_wm_menu_has_icons(&menu->root) ? 3 : 0);
  *lines = total > 0 ? total : 1;
}

static void node_json(const CTUI_WM_MENU_NODE *node, CTUI_BUF *out) {
  ctui_buf_add(out, "[", 1);
  int first = 1;

  for (int i = 0; i < node->count; i++) {
    const CTUI_WM_MENU_NODE *menu_node = &node->children[i];
    if (!menu_node->visible) {
      continue;
    }

    ctui_buf_printf(out, "%s{\"id\":%d,\"label\":", first ? "" : ",",
                    menu_node->id);
    first = 0;
    ctui_json_quote(out, menu_node->label ? menu_node->label : "");
    static const char *const toggles[] = {"", "check", "radio"};

    ctui_buf_printf(
        out, ",\"enabled\":%s,\"separator\":%s,\"toggle\":\"%s\",\"state\":%d",
        menu_node->enabled ? "true" : "false",
        menu_node->separator ? "true" : "false", toggles[menu_node->toggle],
        menu_node->state);
    if (menu_node->icon_path && *menu_node->icon_path) {
      ctui_buf_add(out, ",\"icon\":", 8);
      ctui_json_quote(out, menu_node->icon_path);
    }

    if (menu_node->submenu) {
      ctui_buf_add(out, ",\"items\":", 9);
      node_json(menu_node, out);
    }

    ctui_buf_add(out, "}", 1);
  }

  ctui_buf_add(out, "]", 1);
}

void ctui_wm_menu_json(const CTUI_WM_MENU *menu, CTUI_BUF *out) {
  ctui_buf_printf(out, "{\"menu\":{\"open\":%s,\"gen\":%u,\"key\":",
                  menu->open ? "true" : "false", menu->gen);
  ctui_json_quote(out, menu->key ? menu->key : "");
  ctui_buf_add(out, ",\"title\":", 9);
  ctui_json_quote(out, menu->title ? menu->title : "");
  ctui_buf_printf(out, ",\"up\":%s,\"anchor_y\":%d,\"cell_h\":%d,\"items\":",
                  menu->up ? "true" : "false", menu->anchor_y, menu->cell_h);
  node_json(&menu->root, out);
  ctui_buf_add(out, "}}", 2);
}

/* --- reading GetLayout --- */

/* one property of a node's a{sv}; the variant is next in msg */
static int read_prop(sd_bus_message *msg, CTUI_WM_MENU_NODE *node,
                     const char *key) {
  const char *contents;
  char type;
  int rc = sd_bus_message_peek_type(msg, &type, &contents);

  if (rc < 0) {
    return rc;
  }

  if (strcmp(contents, "s") == 0) {
    const char *value;
    if ((rc = sd_bus_message_read(msg, "v", "s", &value)) < 0) {
      return rc;
    }

    if (strcmp(key, "label") == 0) {
      free(node->label);
      node->label = ctui_wm_menu_label(value);
    }

    else if (strcmp(key, "type") == 0) {
      node->separator = strcmp(value, "separator") == 0;
    }

    else if (strcmp(key, "toggle-type") == 0) {
      node->toggle = strcmp(value, "checkmark") == 0 ? CTUI_WM_MENU_TOGGLE_CHECK
                     : strcmp(value, "radio") == 0   ? CTUI_WM_MENU_TOGGLE_RADIO
                                                     : CTUI_WM_MENU_TOGGLE_NONE;
    }

    else if (strcmp(key, "children-display") == 0) {
      node->submenu |= strcmp(value, "submenu") == 0;
    }

    else if (strcmp(key, "icon-name") == 0) {
      free(node->icon_name);
      node->icon_name = *value ? strdup(value) : NULL;
    }

    return 0;
  }

  if (strcmp(contents, "ay") == 0 && strcmp(key, "icon-data") == 0) {
    const void *data;
    size_t len;

    if ((rc = sd_bus_message_enter_container(msg, 'v', "ay")) < 0 ||
        (rc = sd_bus_message_read_array(msg, 'y', &data, &len)) < 0 ||
        (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }

    free(node->icon_data);
    node->icon_data = len ? malloc(len) : NULL;
    node->icon_len = node->icon_data ? len : 0;

    if (node->icon_data) {
      memcpy(node->icon_data, data, len);
    }

    return 0;
  }

  if (strcmp(contents, "b") == 0 &&
      (strcmp(key, "enabled") == 0 || strcmp(key, "visible") == 0)) {
    int number;
    if ((rc = sd_bus_message_read(msg, "v", "b", &number)) < 0) {
      return rc;
    }

    *(key[0] == 'e' ? &node->enabled : &node->visible) = number;
    return 0;
  }

  if (strcmp(contents, "i") == 0 && strcmp(key, "toggle-state") == 0) {
    int int_value;
    if ((rc = sd_bus_message_read(msg, "v", "i", &int_value)) < 0) {
      return rc;
    }

    node->state = int_value == 0 || int_value == 1 ? int_value : -1;
    return 0;
  }

  return sd_bus_message_skip(msg, "v");
}

int ctui_wm_menu_read_layout(sd_bus_message *msg, CTUI_WM_MENU_NODE *node) {
  ctui_wm_menu_node_clear(node);
  int rc = sd_bus_message_enter_container(msg, 'r', "ia{sv}av");

  if (rc < 0 || (rc = sd_bus_message_read(msg, "i", &node->id)) < 0 ||
      (rc = sd_bus_message_enter_container(msg, 'a', "{sv}")) < 0) {
    return rc;
  }

  while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key;
    if ((rc = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (rc = read_prop(msg, node, key)) < 0 ||
        (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }
  }

  if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0 ||
      (rc = sd_bus_message_enter_container(msg, 'a', "v")) < 0) {
    return rc;
  }

  while ((rc = sd_bus_message_enter_container(msg, 'v', "(ia{sv}av)")) > 0) {
    CTUI_WM_MENU_NODE *child = ctui_wm_menu_node_add(node, 0);
    if ((rc = ctui_wm_menu_read_layout(msg, child)) < 0 ||
        (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }
  }

  if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
    return rc;
  }

  if (node->count) {
    node->submenu = 1;
  }

  return sd_bus_message_exit_container(msg);
}

/* --- on a bus --- */

static void changed(CTUI_WM_MENU *menu) {
  if (menu->changed) {
    menu->changed(menu, menu->userdata);
  }
}

static void fetch(CTUI_WM_MENU *menu);

static int layout_reply(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CTUI_WM_MENU *menu = userdata;
  menu->fetching = sd_bus_slot_unref(menu->fetching);
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  unsigned revision;

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:MENU] - can't read %s's menu: %s\n", menu->key,
              bus_err->message);
  }

  else if (sd_bus_message_read(msg, "u", &revision) < 0 ||
           ctui_wm_menu_read_layout(msg, &menu->root) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MENU] - %s sent a malformed menu\n", menu->key);
  }

  else {
    ctui_logf(E_INF, "[CTUI_WM:MENU] - %s: %d item(s), revision %u @ tick %d\n",
              menu->key, menu->root.count, revision, ctui_tick_advance());
    menu->loaded = 1;
    changed(menu);
  }

  if (menu->refetch) {
    fetch(menu);
  }

  return 0;
}

/* (re)reads the whole tree; while a read is in flight, one more is queued
 * instead, so a burst of updates costs two reads */
static void fetch(CTUI_WM_MENU *menu) {
  if (!menu->bus) {
    return;
  }

  if (menu->fetching) {
    menu->refetch = 1;
    return;
  }

  menu->refetch = 0;
  const char *props[] = {NULL};
  sd_bus_message *call = NULL;
  int rc = sd_bus_message_new_method_call(menu->bus, &call, menu->service,
                                          menu->path, CTUI_WM_DBUSMENU_IFACE,
                                          "GetLayout");

  if (rc >= 0) {
    rc = sd_bus_message_append(call, "ii", 0, -1);
  }

  if (rc >= 0) {
    rc = sd_bus_message_append_strv(call, (char **)props);
  }

  if (rc >= 0) {
    rc = sd_bus_call_async(menu->bus, &menu->fetching, call, layout_reply, menu,
                           0);
  }

  sd_bus_message_unref(call);
  if (rc < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MENU] - can't ask %s for its menu: %s\n",
              menu->key, strerror(-rc));
  }
}

static int on_update(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)msg;
  (void)err;
  fetch(userdata);

  return 0;
}

static unsigned timestamp(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (unsigned)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

/* Event(id, what, v, timestamp); fire and forget */
static void send_event(CTUI_WM_MENU *menu, int id, const char *what) {
  if (!menu->bus) {
    return;
  }

  sd_bus_call_method_async(menu->bus, NULL, menu->service, menu->path,
                           CTUI_WM_DBUSMENU_IFACE, "Event", NULL, NULL, "isvu",
                           id, what, "i", 0, timestamp());
}

/* AboutToShow(id) -> needUpdate: the app may fill the submenu lazily */
static int about_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_MENU *menu = userdata;
  int need = 0;

  if (!sd_bus_message_get_error(msg) &&
      sd_bus_message_read(msg, "b", &need) >= 0 && need) {
    fetch(menu);
  }

  return 0;
}

static void about_to_show(CTUI_WM_MENU *menu, int id) {
  if (!menu->bus) {
    return;
  }

  /* one in flight: the last one's slot is let go (and its reply with it),
   * not overwritten while still live */
  menu->slots[1] = sd_bus_slot_unref(menu->slots[1]);
  sd_bus_call_method_async(menu->bus, &menu->slots[1], menu->service,
                           menu->path, CTUI_WM_DBUSMENU_IFACE, "AboutToShow",
                           about_reply, menu, "i", id);
}

static void drop(CTUI_WM_MENU *menu) {
  for (int i = 0; i < 2; i++) {
    menu->slots[i] = sd_bus_slot_unref(menu->slots[i]);
  }

  menu->fetching = sd_bus_slot_unref(menu->fetching);
  menu->refetch = 0;
  ctui_wm_menu_node_clear(&menu->root);
  free(menu->key);
  free(menu->title);
  free(menu->service);
  free(menu->path);
  menu->key = menu->title = menu->service = menu->path = NULL;
  menu->open = menu->loaded = 0;
}

int ctui_wm_menu_open(CTUI_WM_MENU *menu, sd_bus *bus, const char *key,
                      const char *title, const char *service,
                      const char *path) {
  ctui_wm_menu_close(menu);
  menu->bus = bus;
  menu->gen++;
  menu->open = 1;
  menu->key = strdup(key);
  menu->title = strdup(title ? title : "");
  menu->service = strdup(service);
  menu->path = strdup(path);
  /* one match for both signals: the app's object only. Built by sd-bus,
   * which refuses a service or path that isn't one (both come from the
   * app: a quote in them would rewrite a hand-built rule) */
  int rc = sd_bus_match_signal(bus, &menu->slots[0], service, path,
                               CTUI_WM_DBUSMENU_IFACE, NULL, on_update, menu);

  if (rc < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MENU] - can't follow %s's menu: %s\n", key,
              strerror(-rc));
  }

  ctui_logf(E_INF, "[CTUI_WM:MENU] - opening %s (%s%s) @ tick %d\n", key,
            service, path, ctui_tick_advance());
  send_event(menu, 0, "opened");
  about_to_show(menu, 0);
  fetch(menu);
  changed(menu);

  return 0;
}

CTUI_WM_MENU_NODE *ctui_wm_menu_open_local(CTUI_WM_MENU *menu, const char *key,
                                           const char *title) {
  ctui_wm_menu_close(menu);
  menu->bus = NULL;
  menu->gen++;
  menu->open = 1;
  menu->key = strdup(key);
  menu->title = strdup(title ? title : "");
  ctui_logf(E_INF, "[CTUI_WM:MENU] - opening %s (local) @ tick %d\n", key,
            ctui_tick_advance());

  return &menu->root;
}

void ctui_wm_menu_loaded(CTUI_WM_MENU *menu) {
  menu->loaded = 1;
  changed(menu);
}

void ctui_wm_menu_close(CTUI_WM_MENU *menu) {
  if (!menu->open) {
    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:MENU] - closing %s @ tick %d\n", menu->key,
            ctui_tick_advance());
  send_event(menu, 0, "closed");
  drop(menu);
  changed(menu);
}

int ctui_wm_menu_click(CTUI_WM_MENU *menu, int id) {
  CTUI_WM_MENU_NODE *node =
      menu->open && id != 0 ? ctui_wm_menu_node_find(&menu->root, id) : NULL;
  if (!node || !node->enabled || node->separator) {
    return -1;
  }

  ctui_logf(E_INF, "[CTUI_WM:MENU] - %s: clicked %d \"%s\" @ tick %d\n",
            menu->key, id, node->label ? node->label : "", ctui_tick_advance());
  send_event(menu, id, "clicked");

  if (!menu->bus && menu->clicked) {
    menu->clicked(menu, id, menu->userdata);
  }

  ctui_wm_menu_close(menu);
  return 0;
}

int ctui_wm_menu_show(CTUI_WM_MENU *menu, int id) {
  if (!menu->open || !ctui_wm_menu_node_find(&menu->root, id)) {
    return -1;
  }

  send_event(menu, id, "opened");
  about_to_show(menu, id);
  return 0;
}

void ctui_wm_menu_free(CTUI_WM_MENU *menu) {
  drop(menu);
  menu->bus = NULL;
}
