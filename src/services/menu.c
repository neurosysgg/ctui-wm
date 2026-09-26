/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/menu.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CTUI_WM_DBUSMENU_IFACE "com.canonical.dbusmenu"

/* --- the tree --- */

char *ctui_wm_menu_label(const char *mnemonic) {
  size_t n = strlen(mnemonic);
  char *out = malloc(n + 1), *o = out;
  for (const char *s = mnemonic; *s; s++) {
    if (*s == '_') {
      if (s[1] != '_') {
        continue; /* a mnemonic marker */
      }
      s++; /* "__" is a literal underscore */
    }
    *o++ = *s;
  }
  *o = '\0';
  return out;
}

CTUI_WM_MENU_NODE *ctui_wm_menu_node_add(CTUI_WM_MENU_NODE *parent, int id) {
  if (parent->count == parent->cap) {
    parent->cap = parent->cap ? parent->cap * 2 : 8;
    parent->children = realloc(parent->children,
                               (size_t)parent->cap * sizeof *parent->children);
  }
  CTUI_WM_MENU_NODE *node = &parent->children[parent->count++];
  *node = (CTUI_WM_MENU_NODE){
      .id = id, .enabled = 1, .visible = 1, .state = -1};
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
    const CTUI_WM_MENU_NODE *c = &node->children[i];
    if (!c->visible) {
      continue;
    }
    int cw = c->label ? ctui_utf8_width(c->label) : 0;
    if (c->submenu) {
      int sub = widest(c);
      cw = cw > sub ? cw : sub;
    }
    w = cw > w ? cw : w;
  }
  return w;
}

int ctui_wm_menu_has_icons(const CTUI_WM_MENU_NODE *node) {
  for (int i = 0; i < node->count; i++) {
    const CTUI_WM_MENU_NODE *c = &node->children[i];
    if (c->visible &&
        ((c->icon_path ? *c->icon_path : c->icon_name || c->icon_data) ||
         ctui_wm_menu_has_icons(c))) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_menu_size(const CTUI_WM_MENU *m, int *cols, int *lines) {
  int n = 0;
  for (int i = 0; i < m->root.count; i++) {
    n += m->root.children[i].visible;
  }
  /* " [x] Label  > " */
  *cols = widest(&m->root) + 8 + (ctui_wm_menu_has_icons(&m->root) ? 3 : 0);
  *lines = n > 0 ? n : 1;
}

static void node_json(const CTUI_WM_MENU_NODE *node, CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "[", 1);
  int first = 1;
  for (int i = 0; i < node->count; i++) {
    const CTUI_WM_MENU_NODE *c = &node->children[i];
    if (!c->visible) {
      continue;
    }
    ctui_wm_buf_printf(out, "%s{\"id\":%d,\"label\":", first ? "" : ",",
                       c->id);
    first = 0;
    ctui_wm_json_quote(out, c->label ? c->label : "");
    static const char *const toggles[] = {"", "check", "radio"};
    ctui_wm_buf_printf(
        out, ",\"enabled\":%s,\"separator\":%s,\"toggle\":\"%s\",\"state\":%d",
        c->enabled ? "true" : "false", c->separator ? "true" : "false",
        toggles[c->toggle], c->state);
    if (c->icon_path && *c->icon_path) {
      ctui_wm_buf_add(out, ",\"icon\":", 8);
      ctui_wm_json_quote(out, c->icon_path);
    }
    if (c->submenu) {
      ctui_wm_buf_add(out, ",\"items\":", 9);
      node_json(c, out);
    }
    ctui_wm_buf_add(out, "}", 1);
  }
  ctui_wm_buf_add(out, "]", 1);
}

void ctui_wm_menu_json(const CTUI_WM_MENU *m, CTUI_WM_BUF *out) {
  ctui_wm_buf_printf(out, "{\"menu\":{\"open\":%s,\"gen\":%u,\"key\":",
                     m->open ? "true" : "false", m->gen);
  ctui_wm_json_quote(out, m->key ? m->key : "");
  ctui_wm_buf_add(out, ",\"title\":", 9);
  ctui_wm_json_quote(out, m->title ? m->title : "");
  ctui_wm_buf_printf(out,
                     ",\"up\":%s,\"anchor_y\":%d,\"cell_h\":%d,\"items\":",
                     m->up ? "true" : "false", m->anchor_y, m->cell_h);
  node_json(&m->root, out);
  ctui_wm_buf_add(out, "}}", 2);
}

/* --- reading GetLayout --- */

/* one property of a node's a{sv}; the variant is next in msg */
static int read_prop(sd_bus_message *msg, CTUI_WM_MENU_NODE *node,
                     const char *key) {
  const char *contents;
  char type;
  int r = sd_bus_message_peek_type(msg, &type, &contents);
  if (r < 0) {
    return r;
  }
  if (strcmp(contents, "s") == 0) {
    const char *v;
    if ((r = sd_bus_message_read(msg, "v", "s", &v)) < 0) {
      return r;
    }
    if (strcmp(key, "label") == 0) {
      free(node->label);
      node->label = ctui_wm_menu_label(v);
    } else if (strcmp(key, "type") == 0) {
      node->separator = strcmp(v, "separator") == 0;
    } else if (strcmp(key, "toggle-type") == 0) {
      node->toggle = strcmp(v, "checkmark") == 0 ? CTUI_WM_MENU_TOGGLE_CHECK
                     : strcmp(v, "radio") == 0   ? CTUI_WM_MENU_TOGGLE_RADIO
                                                 : CTUI_WM_MENU_TOGGLE_NONE;
    } else if (strcmp(key, "children-display") == 0) {
      node->submenu |= strcmp(v, "submenu") == 0;
    } else if (strcmp(key, "icon-name") == 0) {
      free(node->icon_name);
      node->icon_name = *v ? strdup(v) : NULL;
    }
    return 0;
  }
  if (strcmp(contents, "ay") == 0 && strcmp(key, "icon-data") == 0) {
    const void *data;
    size_t len;
    if ((r = sd_bus_message_enter_container(msg, 'v', "ay")) < 0 ||
        (r = sd_bus_message_read_array(msg, 'y', &data, &len)) < 0 ||
        (r = sd_bus_message_exit_container(msg)) < 0) {
      return r;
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
    int v;
    if ((r = sd_bus_message_read(msg, "v", "b", &v)) < 0) {
      return r;
    }
    *(key[0] == 'e' ? &node->enabled : &node->visible) = v;
    return 0;
  }
  if (strcmp(contents, "i") == 0 && strcmp(key, "toggle-state") == 0) {
    int v;
    if ((r = sd_bus_message_read(msg, "v", "i", &v)) < 0) {
      return r;
    }
    node->state = v == 0 || v == 1 ? v : -1;
    return 0;
  }
  return sd_bus_message_skip(msg, "v");
}

int ctui_wm_menu_read_layout(sd_bus_message *msg, CTUI_WM_MENU_NODE *node) {
  ctui_wm_menu_node_clear(node);
  int r = sd_bus_message_enter_container(msg, 'r', "ia{sv}av");
  if (r < 0 || (r = sd_bus_message_read(msg, "i", &node->id)) < 0 ||
      (r = sd_bus_message_enter_container(msg, 'a', "{sv}")) < 0) {
    return r;
  }
  while ((r = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key;
    if ((r = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (r = read_prop(msg, node, key)) < 0 ||
        (r = sd_bus_message_exit_container(msg)) < 0) {
      return r;
    }
  }
  if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0 ||
      (r = sd_bus_message_enter_container(msg, 'a', "v")) < 0) {
    return r;
  }
  while ((r = sd_bus_message_enter_container(msg, 'v', "(ia{sv}av)")) > 0) {
    CTUI_WM_MENU_NODE *child = ctui_wm_menu_node_add(node, 0);
    if ((r = ctui_wm_menu_read_layout(msg, child)) < 0 ||
        (r = sd_bus_message_exit_container(msg)) < 0) {
      return r;
    }
  }
  if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
    return r;
  }
  if (node->count) {
    node->submenu = 1;
  }
  return sd_bus_message_exit_container(msg);
}

/* --- on a bus --- */

static void changed(CTUI_WM_MENU *m) {
  if (m->changed) {
    m->changed(m, m->userdata);
  }
}

static void fetch(CTUI_WM_MENU *m);

static int layout_reply(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CTUI_WM_MENU *m = userdata;
  m->fetching = sd_bus_slot_unref(m->fetching);
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  unsigned revision;
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:MENU] - can't read %s's menu: %s\n", m->key,
              e->message);
  } else if (sd_bus_message_read(msg, "u", &revision) < 0 ||
             ctui_wm_menu_read_layout(msg, &m->root) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MENU] - %s sent a malformed menu\n", m->key);
  } else {
    ctui_logf(E_INF,
              "[CTUI_WM:MENU] - %s: %d item(s), revision %u @ tick %d\n",
              m->key, m->root.count, revision, ctui_tick_advance());
    m->loaded = 1;
    changed(m);
  }
  if (m->refetch) {
    fetch(m);
  }
  return 0;
}

/* (re)reads the whole tree; while a read is in flight, one more is queued
 * instead, so a burst of updates costs two reads */
static void fetch(CTUI_WM_MENU *m) {
  if (!m->bus) {
    return;
  }
  if (m->fetching) {
    m->refetch = 1;
    return;
  }
  m->refetch = 0;
  const char *props[] = {NULL};
  sd_bus_message *call = NULL;
  int r = sd_bus_message_new_method_call(m->bus, &call, m->service, m->path,
                                         CTUI_WM_DBUSMENU_IFACE, "GetLayout");
  if (r >= 0) {
    r = sd_bus_message_append(call, "ii", 0, -1);
  }
  if (r >= 0) {
    r = sd_bus_message_append_strv(call, (char **)props);
  }
  if (r >= 0) {
    r = sd_bus_call_async(m->bus, &m->fetching, call, layout_reply, m, 0);
  }
  sd_bus_message_unref(call);
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MENU] - can't ask %s for its menu: %s\n",
              m->key, strerror(-r));
  }
}

static int on_update(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)msg;
  (void)err;
  fetch(userdata);
  return 0;
}

static unsigned timestamp(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (unsigned)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

/* Event(id, what, v, timestamp); fire and forget */
static void send_event(CTUI_WM_MENU *m, int id, const char *what) {
  if (!m->bus) {
    return;
  }
  sd_bus_call_method_async(m->bus, NULL, m->service, m->path,
                           CTUI_WM_DBUSMENU_IFACE, "Event", NULL, NULL,
                           "isvu", id, what, "i", 0, timestamp());
}

/* AboutToShow(id) -> needUpdate: the app may fill the submenu lazily */
static int about_reply(sd_bus_message *msg, void *userdata,
                       sd_bus_error *err) {
  (void)err;
  CTUI_WM_MENU *m = userdata;
  int need = 0;
  if (!sd_bus_message_get_error(msg) &&
      sd_bus_message_read(msg, "b", &need) >= 0 && need) {
    fetch(m);
  }
  return 0;
}

static void about_to_show(CTUI_WM_MENU *m, int id) {
  if (!m->bus) {
    return;
  }
  /* one in flight: the last one's slot is let go (and its reply with it),
   * not overwritten while still live */
  m->slots[1] = sd_bus_slot_unref(m->slots[1]);
  sd_bus_call_method_async(m->bus, &m->slots[1], m->service, m->path,
                           CTUI_WM_DBUSMENU_IFACE, "AboutToShow", about_reply,
                           m, "i", id);
}

static void drop(CTUI_WM_MENU *m) {
  for (int i = 0; i < 2; i++) {
    m->slots[i] = sd_bus_slot_unref(m->slots[i]);
  }
  m->fetching = sd_bus_slot_unref(m->fetching);
  m->refetch = 0;
  ctui_wm_menu_node_clear(&m->root);
  free(m->key);
  free(m->title);
  free(m->service);
  free(m->path);
  m->key = m->title = m->service = m->path = NULL;
  m->open = m->loaded = 0;
}

int ctui_wm_menu_open(CTUI_WM_MENU *m, sd_bus *bus, const char *key,
                      const char *title, const char *service,
                      const char *path) {
  ctui_wm_menu_close(m);
  m->bus = bus;
  m->gen++;
  m->open = 1;
  m->key = strdup(key);
  m->title = strdup(title ? title : "");
  m->service = strdup(service);
  m->path = strdup(path);
  /* one match for both signals: the app's object only. Built by sd-bus,
   * which refuses a service or path that isn't one (both come from the
   * app: a quote in them would rewrite a hand-built rule) */
  int r = sd_bus_match_signal(bus, &m->slots[0], service, path,
                              CTUI_WM_DBUSMENU_IFACE, NULL, on_update, m);
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MENU] - can't follow %s's menu: %s\n", key,
              strerror(-r));
  }
  ctui_logf(E_INF, "[CTUI_WM:MENU] - opening %s (%s%s) @ tick %d\n", key,
            service, path, ctui_tick_advance());
  send_event(m, 0, "opened");
  about_to_show(m, 0);
  fetch(m);
  changed(m);
  return 0;
}

CTUI_WM_MENU_NODE *ctui_wm_menu_open_local(CTUI_WM_MENU *m, const char *key,
                                           const char *title) {
  ctui_wm_menu_close(m);
  m->bus = NULL;
  m->gen++;
  m->open = 1;
  m->key = strdup(key);
  m->title = strdup(title ? title : "");
  ctui_logf(E_INF, "[CTUI_WM:MENU] - opening %s (local) @ tick %d\n", key,
            ctui_tick_advance());
  return &m->root;
}

void ctui_wm_menu_loaded(CTUI_WM_MENU *m) {
  m->loaded = 1;
  changed(m);
}

void ctui_wm_menu_close(CTUI_WM_MENU *m) {
  if (!m->open) {
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:MENU] - closing %s @ tick %d\n", m->key,
            ctui_tick_advance());
  send_event(m, 0, "closed");
  drop(m);
  changed(m);
}

int ctui_wm_menu_click(CTUI_WM_MENU *m, int id) {
  CTUI_WM_MENU_NODE *node =
      m->open && id != 0 ? ctui_wm_menu_node_find(&m->root, id) : NULL;
  if (!node || !node->enabled || node->separator) {
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:MENU] - %s: clicked %d \"%s\" @ tick %d\n",
            m->key, id, node->label ? node->label : "", ctui_tick_advance());
  send_event(m, id, "clicked");
  if (!m->bus && m->clicked) {
    m->clicked(m, id, m->userdata);
  }
  ctui_wm_menu_close(m);
  return 0;
}

int ctui_wm_menu_show(CTUI_WM_MENU *m, int id) {
  if (!m->open || !ctui_wm_menu_node_find(&m->root, id)) {
    return -1;
  }
  send_event(m, id, "opened");
  about_to_show(m, id);
  return 0;
}

void ctui_wm_menu_free(CTUI_WM_MENU *m) {
  drop(m);
  m->bus = NULL;
}
