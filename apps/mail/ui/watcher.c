/* `ctui-mail watch` (watcher.h): the watch threads (apps/mail/watch.c) report
 * through a queue and a pipe to this thread, which owns the bus: the tray
 * item, its menu, the notifications. */
/* explicit_bzero(), pipe2() */
#define _GNU_SOURCE

#include "ui/watcher.h"

#include "ui/load.h"
#include "watch.h"

#include "app/appshell.h"
#include "base/bus.h"
#include "base/json.h"
#include "base/spawn.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

#define WATCH_NAME "org.ctuiwm.MailWatch"
#define ITEM_PATH "/StatusNotifierItem"
#define ITEM_IFACE "org.kde.StatusNotifierItem"
#define MENU_PATH "/MenuBar"
#define MENU_IFACE "com.canonical.dbusmenu"
#define SNW_NAME "org.kde.StatusNotifierWatcher"

/* the menu: accounts are 1..n */
enum { ID_ROOT = 0, ID_SEP = 1000, ID_CHECK, ID_QUIT, ID_OPEN };

extern CTUI_WM_APPSHELL g_sh; /* main.c's */

typedef struct {
  int known, ok, idle;
  long long unseen;
  char err[256];
} ACC;

static struct {
  CTUI_WM_MAIL_UI m;
  int n;
  CTUI_WM_MAIL_WATCH *w;
  pthread_t *th;
  int *started;
  char **secret;
  char (*scope)[1024];
  ACC *acc;
  int running; /* threads not yet STOPPED */

  sd_bus *bus, *sys;
  char item_name[128];
  unsigned revision;
  int attention; /* new mail since the last click */
  char status[16];
  int quit;

  uint32_t notes[8]; /* our last notifications' ids (their "Open") */
  int nnotes;

  pthread_mutex_t qlock;
  CTUI_WM_MAIL_WATCH_EVENT *q;
  int qn, qcap;
  int evfd[2];
} g = {.qlock = PTHREAD_MUTEX_INITIALIZER, .evfd = {-1, -1}};

/* --- from the watch threads --- */

static void on_event(const CTUI_WM_MAIL_WATCH_EVENT *e, void *ud) {
  (void)ud;
  pthread_mutex_lock(&g.qlock);
  if (g.qn == g.qcap) {
    int cap = g.qcap ? g.qcap * 2 : 16;
    CTUI_WM_MAIL_WATCH_EVENT *q = realloc(g.q, (size_t)cap * sizeof *q);
    if (!q) {
      pthread_mutex_unlock(&g.qlock);
      return;
    }
    g.q = q;
    g.qcap = cap;
  }
  g.q[g.qn++] = *e;
  pthread_mutex_unlock(&g.qlock);
  (void)!write(g.evfd[1], "e", 1);
}

static void poke_all(char what) {
  for (int i = 0; i < g.n; i++) {
    if (g.started[i]) {
      ctui_wm_mail_watch_poke(&g.w[i], what);
    }
  }
}

/* --- what the item shows --- */

static long long total_unseen(void) {
  long long t = 0;
  for (int i = 0; i < g.n; i++) {
    if (g.acc[i].known && g.acc[i].unseen > 0) {
      t += g.acc[i].unseen;
    }
  }
  return t;
}

static int any_failing(void) {
  for (int i = 0; i < g.n; i++) {
    if (g.started[i] && !g.acc[i].ok && g.acc[i].err[0]) {
      return 1;
    }
  }
  return 0;
}

static const char *status_now(void) {
  if (g.attention) {
    return "NeedsAttention";
  }
  return total_unseen() > 0 || any_failing() ? "Active" : "Passive";
}

static const char *icon_now(void) {
  return total_unseen() > 0 ? "mail-unread" : "mail-read";
}

/* an account's line: "name: 3 unread", or what's wrong */
static void acc_line(int i, char *out, size_t cap) {
  const ACC *a = &g.acc[i];
  const char *name = g.m.acc[i].name;
  if (!g.started[i]) {
    snprintf(out, cap, "%s: %s", name, a->err[0] ? a->err : "not watched");
  } else if (a->ok) {
    snprintf(out, cap, "%s: %lld unread%s", name, a->unseen,
             a->idle ? "" : " (polled)");
  } else if (a->err[0]) {
    snprintf(out, cap, "%s: %s", name, a->err);
  } else {
    snprintf(out, cap, "%s: connecting", name);
  }
}

/* a 32-bit ARGB envelope, size x size, network byte order (the SNI
 * pixmap), a red dot on it with unread mail */
static void envelope(unsigned char *px, int size, int unread) {
  memset(px, 0, (size_t)size * (size_t)size * 4);
  int x0 = size / 11, x1 = size - 1 - size / 11;
  int y0 = size * 5 / 22, y1 = size - 1 - size * 5 / 22;
  int cx = (x0 + x1) / 2, h = (y1 - y0) * 3 / 5;
  for (int y = y0; y <= y1; y++) {
    for (int x = x0; x <= x1; x++) {
      unsigned char *p = px + ((size_t)y * (size_t)size + (size_t)x) * 4;
      int edge = x == x0 || x == x1 || y == y0 || y == y1;
      /* the flap: a V from the top corners */
      int dx = x < cx ? x - x0 : x1 - x;
      int flap = (y - y0) * (cx - x0) / (h ? h : 1);
      int line = y - y0 <= h && (dx == flap || dx == flap + 1) && dx <= cx - x0;
      unsigned char v = edge || line ? 0x40 : 0xEE;
      p[0] = 0xFF;
      p[1] = p[2] = p[3] = v;
    }
  }
  if (!unread) {
    return;
  }
  int r = size / 5 + 1, ox = size - r - 1, oy = r + 1;
  for (int y = oy - r; y <= oy + r; y++) {
    for (int x = ox - r; x <= ox + r; x++) {
      if (x < 0 || y < 0 || x >= size || y >= size ||
          (x - ox) * (x - ox) + (y - oy) * (y - oy) > r * r) {
        continue;
      }
      unsigned char *p = px + ((size_t)y * (size_t)size + (size_t)x) * 4;
      p[0] = 0xFF;
      p[1] = 0xE0;
      p[2] = 0x30;
      p[3] = 0x30;
    }
  }
}

static int append_pixmaps(sd_bus_message *reply) {
  int r = sd_bus_message_open_container(reply, 'a', "(iiay)");
  static const int sizes[] = {22, 44};
  for (size_t k = 0; r >= 0 && k < sizeof sizes / sizeof *sizes; k++) {
    int s = sizes[k];
    unsigned char px[44 * 44 * 4];
    envelope(px, s, total_unseen() > 0);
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

/* --- org.kde.StatusNotifierItem --- */

static int get_prop(sd_bus *bus, const char *path, const char *iface,
                    const char *prop, sd_bus_message *reply, void *ud,
                    sd_bus_error *err) {
  (void)bus;
  (void)path;
  (void)iface;
  (void)ud;
  (void)err;
  if (!strcmp(prop, "Category")) {
    return sd_bus_message_append(reply, "s", "Communications");
  }
  if (!strcmp(prop, "Id")) {
    return sd_bus_message_append(reply, "s", "ctui-mail");
  }
  if (!strcmp(prop, "Title")) {
    return sd_bus_message_append(reply, "s", "Mail");
  }
  if (!strcmp(prop, "Status")) {
    return sd_bus_message_append(reply, "s", status_now());
  }
  if (!strcmp(prop, "IconName")) {
    return sd_bus_message_append(reply, "s", icon_now());
  }
  if (!strcmp(prop, "AttentionIconName")) {
    return sd_bus_message_append(reply, "s", "mail-unread");
  }
  if (!strcmp(prop, "IconThemePath")) {
    return sd_bus_message_append(reply, "s", "");
  }
  if (!strcmp(prop, "IconPixmap") || !strcmp(prop, "AttentionIconPixmap")) {
    return append_pixmaps(reply);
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
    CTUI_WM_BUF body = {0};
    for (int i = 0; i < g.n; i++) {
      char line[512];
      acc_line(i, line, sizeof line);
      if (i) {
        ctui_wm_buf_add(&body, "\n", 1);
      }
      ctui_wm_buf_add(&body, line, strlen(line));
    }
    int r = sd_bus_message_open_container(reply, 'r', "sa(iiay)ss");
    if (r >= 0) {
      r = sd_bus_message_append(reply, "sa(iiay)ss", icon_now(), 0, "Mail",
                                body.s ? body.s : "");
    }
    free(body.s);
    return r < 0 ? r : sd_bus_message_close_container(reply);
  }
  return -ENOENT;
}

static void refresh_item(void);

static void clicked(void) {
  g.attention = 0;
  poke_all('c');
  refresh_item();
}

/* the reader, in a tab of the terminal zone (the hub), else in a terminal
 * of the desktop's */
static void open_reader(void) {
  char self[4096];
  ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
  const char *bin = "ctui-mail";
  if (n > 0) {
    self[n] = '\0';
    bin = self;
  }
  char *argv[] = {(char *)bin, NULL};
  const char *home = getenv("HOME");
  if (ctui_wm_appshell_tab(&g_sh, home, argv) == 0) {
    return;
  }
  static const char *const terms[][3] = {{"xdg-terminal-exec", NULL},
                                         {"kitty", NULL},
                                         {"foot", NULL},
                                         {"xterm", "-e"}};
  for (size_t i = 0; i < sizeof terms / sizeof *terms; i++) {
    const char *av[] = {terms[i][0], terms[i][1] ? terms[i][1] : bin,
                        terms[i][1] ? bin : NULL, NULL};
    CTUI_WM_SPAWN sp = {.argv = av, .cwd = "~", .flags = CTUI_WM_SPAWN_DETACH};
    CTUI_WM_PROC p;
    if (ctui_wm_spawn(&sp, &p) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:MAIL] the reader in %s", terms[i][0]);
      return;
    }
  }
  ctui_logf(E_WRN, "[CTUI_WM:MAIL] no terminal to open the reader in");
}

static int m_activate(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  g.attention = 0;
  refresh_item();
  open_reader();
  return sd_bus_reply_method_return(m, "");
}

static int m_secondary(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  clicked();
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

static int item_props(sd_bus_message *m, int id) {
  int r = sd_bus_message_open_container(m, 'a', "{sv}");
  char line[512];
  if (r < 0) {
    return r;
  }
  if (id == ID_ROOT) {
    r = prop_s(m, "children-display", "submenu");
  } else if (id >= 1 && id <= g.n) {
    acc_line(id - 1, line, sizeof line);
    r = prop_s(m, "label", line);
    if (r >= 0) {
      r = sd_bus_message_append(m, "{sv}", "enabled", "b", 0);
    }
  } else if (id == ID_SEP) {
    r = prop_s(m, "type", "separator");
  } else if (id == ID_CHECK) {
    r = prop_s(m, "label", "Check now");
    if (r >= 0) {
      r = prop_s(m, "icon-name", "view-refresh");
    }
  } else if (id == ID_QUIT) {
    r = prop_s(m, "label", "Quit");
    if (r >= 0) {
      r = prop_s(m, "icon-name", "application-exit");
    }
  } else if (id == ID_OPEN) {
    r = prop_s(m, "label", "Open ctui-mail");
    if (r >= 0) {
      r = prop_s(m, "icon-name", "mail-client");
    }
  }
  return r < 0 ? r : sd_bus_message_close_container(m);
}

static int known_id(int id) {
  return id == ID_ROOT || (id >= 1 && id <= g.n) || id == ID_SEP ||
         id == ID_CHECK || id == ID_QUIT || id == ID_OPEN;
}

/* (ia{sv}av): id's item, with its children if it's the root */
static int layout(sd_bus_message *m, int id) {
  int r = sd_bus_message_open_container(m, 'r', "ia{sv}av");
  if (r >= 0) {
    r = sd_bus_message_append(m, "i", id);
  }
  if (r >= 0) {
    r = item_props(m, id);
  }
  if (r >= 0) {
    r = sd_bus_message_open_container(m, 'a', "v");
  }
  if (r >= 0 && id == ID_ROOT) {
    int kids[1024 + 4], nk = 0;
    for (int i = 1; i <= g.n && nk < 1024; i++) {
      kids[nk++] = i;
    }
    kids[nk++] = ID_SEP;
    kids[nk++] = ID_OPEN;
    kids[nk++] = ID_CHECK;
    kids[nk++] = ID_QUIT;
    for (int k = 0; r >= 0 && k < nk; k++) {
      r = sd_bus_message_open_container(m, 'v', "(ia{sv}av)");
      if (r >= 0) {
        r = layout(m, kids[k]);
      }
      if (r >= 0) {
        r = sd_bus_message_close_container(m);
      }
    }
  }
  if (r >= 0) {
    r = sd_bus_message_close_container(m);
  }
  return r < 0 ? r : sd_bus_message_close_container(m);
}

static int m_get_layout(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  int parent = 0, depth = 0;
  int r = sd_bus_message_read(m, "ii", &parent, &depth);
  if (r < 0) {
    return r;
  }
  if (!known_id(parent)) {
    return sd_bus_error_setf(err, "org.freedesktop.DBus.Error.InvalidArgs",
                             "no item %d", parent);
  }
  sd_bus_message *reply = NULL;
  r = sd_bus_message_new_method_return(m, &reply);
  if (r >= 0) {
    r = sd_bus_message_append(reply, "u", g.revision);
  }
  if (r >= 0) {
    r = layout(reply, parent);
  }
  if (r >= 0) {
    r = sd_bus_send(NULL, reply, NULL);
  }
  sd_bus_message_unref(reply);
  return r;
}

static int m_group_props(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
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
    if (!known_id(id)) {
      continue;
    }
    r = sd_bus_message_open_container(reply, 'r', "ia{sv}");
    if (r >= 0) {
      r = sd_bus_message_append(reply, "i", id);
    }
    if (r >= 0) {
      r = item_props(reply, id);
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

static void menu_event(int id, const char *what) {
  if (strcmp(what, "clicked") != 0) {
    return;
  }
  if (id == ID_CHECK) {
    clicked();
  } else if (id == ID_OPEN) {
    open_reader();
  } else if (id == ID_QUIT) {
    g.quit = 1;
  }
}

static int m_event(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  int id = 0;
  const char *what = "";
  int r = sd_bus_message_read(m, "is", &id, &what);
  if (r < 0) {
    return r;
  }
  menu_event(id, what);
  return sd_bus_reply_method_return(m, "");
}

static int m_event_group(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  int r = sd_bus_message_enter_container(m, 'a', "(isvu)");
  while (r > 0 && (r = sd_bus_message_enter_container(m, 'r', "isvu")) > 0) {
    int id = 0;
    const char *what = "";
    r = sd_bus_message_read(m, "is", &id, &what);
    if (r >= 0) {
      menu_event(id, what);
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
  (void)ud;
  int id = 0;
  const char *name = "";
  int r = sd_bus_message_read(m, "is", &id, &name);
  if (r < 0) {
    return r;
  }
  if (id >= 1 && id <= g.n && !strcmp(name, "label")) {
    char line[512];
    acc_line(id - 1, line, sizeof line);
    return sd_bus_reply_method_return(m, "v", "s", line);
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

/* --- the item's registration --- */

static int registered(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  if (sd_bus_message_is_method_error(m, NULL)) {
    const sd_bus_error *e = sd_bus_message_get_error(m);
    ctui_logf(E_WRN, "[CTUI_WM:MAIL] no tray to show in yet: %s",
              e && e->message ? e->message : "?");
  } else {
    ctui_logf(E_INF, "[CTUI_WM:MAIL] in the tray as %s", g.item_name);
  }
  return 0;
}

static void register_item(void) {
  sd_bus_call_method_async(g.bus, NULL, SNW_NAME, "/StatusNotifierWatcher",
                           SNW_NAME, "RegisterStatusNotifierItem", registered,
                           NULL, "s", g.item_name);
}

/* a tray (re)started: register with it */
static int on_owner(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  const char *name = "", *old = "", *now = "";
  if (sd_bus_message_read(m, "sss", &name, &old, &now) >= 0 &&
      !strcmp(name, SNW_NAME) && now[0]) {
    register_item();
  }
  return 0;
}

/* logind: after a resume every connection is suspect */
static int on_sleep(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  int going = 1;
  if (sd_bus_message_read(m, "b", &going) >= 0 && !going) {
    ctui_logf(E_INF, "[CTUI_WM:MAIL] resumed: reconnecting");
    poke_all('r');
  }
  return 0;
}

/* what changed since last time, told to the tray and the menu */
static void refresh_item(void) {
  if (!g.bus) {
    return;
  }
  const char *st = status_now();
  if (strcmp(st, g.status) != 0) {
    snprintf(g.status, sizeof g.status, "%s", st);
    sd_bus_emit_signal(g.bus, ITEM_PATH, ITEM_IFACE, "NewStatus", "s", st);
  }
  sd_bus_emit_signal(g.bus, ITEM_PATH, ITEM_IFACE, "NewIcon", "");
  sd_bus_emit_signal(g.bus, ITEM_PATH, ITEM_IFACE, "NewToolTip", "");
  g.revision++;
  sd_bus_emit_signal(g.bus, MENU_PATH, MENU_IFACE, "LayoutUpdated", "ui",
                     g.revision, 0);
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

/* a notification's id, kept for its "Open" */
static int noted(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  uint32_t id;
  if (!sd_bus_message_is_method_error(m, NULL) &&
      sd_bus_message_read(m, "u", &id) > 0) {
    g.notes[g.nnotes++ % 8] = id;
  }
  return 0;
}

static int on_action(sd_bus_message *m, void *ud, sd_bus_error *err) {
  (void)ud;
  (void)err;
  uint32_t id;
  const char *key;
  if (sd_bus_message_read(m, "us", &id, &key) < 0) {
    return 0;
  }
  for (int i = 0; i < 8 && i < g.nnotes; i++) {
    if (g.notes[i] == id && !strcmp(key, "default")) {
      g.attention = 0;
      refresh_item();
      open_reader();
      break;
    }
  }
  return 0;
}

static void notify_new(const CTUI_WM_MAIL_WATCH_EVENT *e) {
  const char *acc = g.m.acc[e->account].name;
  char summary[600];
  CTUI_WM_BUF body = {0};
  if (e->fresh == 1 && e->n_mail == 1) {
    snprintf(summary, sizeof summary, "%s",
             e->mail[0].from[0] ? e->mail[0].from : "New mail");
    escaped(&body, e->mail[0].subject[0] ? e->mail[0].subject : "(no subject)");
  } else {
    snprintf(summary, sizeof summary, "%d new mails", e->fresh);
    for (int i = 0; i < e->n_mail; i++) {
      if (i) {
        ctui_wm_buf_add(&body, "\n", 1);
      }
      escaped(&body, e->mail[i].from[0] ? e->mail[i].from : "?");
      ctui_wm_buf_add(&body, ": ", 2);
      escaped(&body, e->mail[i].subject);
    }
    if (e->fresh > e->n_mail) {
      char more[64];
      snprintf(more, sizeof more, "\n... and %d more", e->fresh - e->n_mail);
      ctui_wm_buf_add(&body, more, strlen(more));
    }
  }
  ctui_wm_buf_add(&body, "\n", 1);
  escaped(&body, acc);
  sd_bus_call_method_async(
      g.bus, NULL, "org.freedesktop.Notifications",
      "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
      "Notify", noted, NULL, "susssasa{sv}i", "ctui-mail", 0u, "mail-unread",
      summary, body.s, 2, "default", "Open", 2, "desktop-entry", "s",
      "ctui-mail", "category", "s", "email.arrived", -1);
  free(body.s);
}

/* --- the loop --- */

static void take_events(void) {
  char buf[256];
  while (read(g.evfd[0], buf, sizeof buf) > 0) {
  }
  pthread_mutex_lock(&g.qlock);
  CTUI_WM_MAIL_WATCH_EVENT *q = g.q;
  int n = g.qn;
  g.q = NULL;
  g.qn = g.qcap = 0;
  pthread_mutex_unlock(&g.qlock);
  int changed = 0;
  for (int i = 0; i < n; i++) {
    const CTUI_WM_MAIL_WATCH_EVENT *e = &q[i];
    ACC *a = &g.acc[e->account];
    switch (e->kind) {
    case CTUI_WM_MAIL_WATCH_COUNTS:
      changed |= !a->known || !a->ok || a->unseen != e->unseen;
      a->known = a->ok = 1;
      a->unseen = e->unseen;
      a->idle = e->idle;
      a->err[0] = '\0';
      break;
    case CTUI_WM_MAIL_WATCH_NEW:
      g.attention = 1;
      changed = 1;
      if (g.bus) {
        notify_new(e);
      }
      break;
    case CTUI_WM_MAIL_WATCH_ERROR:
      a->ok = 0;
      snprintf(a->err, sizeof a->err, "%.200s (again in %d s)", e->err,
               e->retry_ms / 1000);
      changed = 1;
      break;
    case CTUI_WM_MAIL_WATCH_STOPPED:
      g.running--;
      break;
    }
  }
  free(q);
  if (changed) {
    refresh_item();
  }
}

static int bus_up(void) {
  g.bus = ctui_wm_bus_open();
  if (!g.bus) {
    return -1;
  }
  int r = sd_bus_request_name(g.bus, WATCH_NAME, 0);
  if (r < 0) {
    fprintf(stderr, "ctui-mail: already watching (%s is taken)\n", WATCH_NAME);
    return -1;
  }
  snprintf(g.item_name, sizeof g.item_name, "org.kde.StatusNotifierItem-%d-1",
           (int)getpid());
  if (sd_bus_add_object_vtable(g.bus, NULL, ITEM_PATH, ITEM_IFACE, ITEM_VTABLE,
                               NULL) < 0 ||
      sd_bus_add_object_vtable(g.bus, NULL, MENU_PATH, MENU_IFACE, MENU_VTABLE,
                               NULL) < 0 ||
      sd_bus_request_name(g.bus, g.item_name, 0) < 0) {
    fprintf(stderr, "ctui-mail: the tray item couldn't go on the bus\n");
    return -1;
  }
  sd_bus_add_match(g.bus, NULL,
                   "type='signal',sender='org.freedesktop.DBus',"
                   "member='NameOwnerChanged',arg0='" SNW_NAME "'",
                   on_owner, NULL);
  sd_bus_add_match(g.bus, NULL,
                   "type='signal',interface='org.freedesktop.Notifications',"
                   "member='ActionInvoked'",
                   on_action, NULL);
  register_item();
  g.sys = ctui_wm_bus_open_system();
  if (g.sys) {
    sd_bus_add_match(g.sys, NULL,
                     "type='signal',sender='org.freedesktop.login1',"
                     "interface='org.freedesktop.login1.Manager',"
                     "member='PrepareForSleep'",
                     on_sleep, NULL);
  }
  snprintf(g.status, sizeof g.status, "%s", status_now());
  return 0;
}

static void start_watches(void) {
  for (int i = 0; i < g.n; i++) {
    const CTUI_WM_MAIL_ACCOUNT *a = &g.m.acc[i];
    ACC *st = &g.acc[i];
    if (strcmp(a->in.type, "imap") != 0) {
      snprintf(st->err, sizeof st->err, "%s isn't watched (IMAP only)",
               a->in.type);
      continue;
    }
    g.secret[i] = ctui_wm_mail_ui_secret(&g.m, a, g.scope[i], sizeof g.scope[i],
                                         st->err, sizeof st->err);
    if (!g.secret[i]) {
      continue;
    }
    CTUI_WM_MAIL_WATCH *w = &g.w[i];
    *w = (CTUI_WM_MAIL_WATCH){.a = a,
                              .index = i,
                              .secret = g.secret[i],
                              .scope = g.scope[i],
                              .report = on_event};
    if (ctui_wm_mail_watch_init(w) != 0) {
      snprintf(st->err, sizeof st->err, "no pipe");
      continue;
    }
    g.started[i] =
        pthread_create(&g.th[i], NULL, ctui_wm_mail_watch_run, w) == 0;
    if (g.started[i]) {
      g.running++;
    } else {
      snprintf(st->err, sizeof st->err, "no thread");
      ctui_wm_mail_watch_free(w);
    }
  }
}

int ctui_wm_mail_ui_watch(const char *profile_arg) {
#ifdef __linux__
  /* it holds every account's secret for as long as it runs: no core file */
  prctl(PR_SET_DUMPABLE, 0);
#endif
  sigset_t sigs;
  sigemptyset(&sigs);
  sigaddset(&sigs, SIGTERM);
  sigaddset(&sigs, SIGINT);
  sigaddset(&sigs, SIGHUP);
  /* before any thread, so they inherit it */
  pthread_sigmask(SIG_BLOCK, &sigs, NULL);
  int sfd = signalfd(-1, &sigs, SFD_CLOEXEC | SFD_NONBLOCK);
  if (sfd < 0 || pipe2(g.evfd, O_CLOEXEC | O_NONBLOCK) != 0) {
    fprintf(stderr, "ctui-mail: %s\n", strerror(errno));
    return 1;
  }
  if (bus_up() != 0) {
    return 1;
  }
  if (ctui_wm_mail_ui_load(&g.m, profile_arg) != 0) {
    return 1;
  }
  if (!g.m.have_vault) {
    ctui_wm_mail_ui_unload(&g.m);
    return 1;
  }
  g.n = g.m.n;
  size_t n = g.n ? (size_t)g.n : 1;
  g.w = calloc(n, sizeof *g.w);
  g.th = calloc(n, sizeof *g.th);
  g.started = calloc(n, sizeof *g.started);
  g.secret = calloc(n, sizeof *g.secret);
  g.scope = calloc(n, sizeof *g.scope);
  g.acc = calloc(n, sizeof *g.acc);
  if (!g.w || !g.th || !g.started || !g.secret || !g.scope || !g.acc) {
    fprintf(stderr, "ctui-mail: out of memory\n");
    return 1;
  }
  /* NSS on this thread only: every secret first, then the threads; then
   * NSS goes (its heap and libraries), the secrets stay in memory */
  start_watches();
  ctui_wm_mail_ui_close_vault(&g.m);
  ctui_logf(E_INF, "[CTUI_WM:MAIL] watching %d of %d accounts", g.running, g.n);
  refresh_item();

  long stop_by = 0;
  while (g.running > 0 || !g.quit) {
    if (g.quit && !stop_by) {
      poke_all('q');
      /* a thread stuck connecting gets this long, then the exit ends it */
      stop_by = ctui_wm_net_now() + 3000;
    }
    long timeout = -1;
    if (stop_by) {
      timeout = stop_by - ctui_wm_net_now();
      if (timeout <= 0) {
        break;
      }
    }
    struct pollfd p[4] = {{sfd, POLLIN, 0}, {g.evfd[0], POLLIN, 0}};
    int np = 2, bus_at = -1, sys_at = -1;
    if (g.bus) {
      bus_at = np;
      ctui_wm_bus_prepare(g.bus, &p[np++], &timeout);
    }
    if (g.sys) {
      sys_at = np;
      ctui_wm_bus_prepare(g.sys, &p[np++], &timeout);
    }
    int r = poll(p, (nfds_t)np, timeout > INT32_MAX ? -1 : (int)timeout);
    if (r < 0 && errno != EINTR) {
      break;
    }
    if (p[0].revents) {
      struct signalfd_siginfo si;
      while (read(sfd, &si, sizeof si) == sizeof si) {
        g.quit = 1;
      }
    }
    if (p[1].revents) {
      take_events();
    }
    if (bus_at >= 0) {
      ctui_wm_bus_dispatch(g.bus);
    }
    if (sys_at >= 0) {
      ctui_wm_bus_dispatch(g.sys);
    }
  }
  int all_stopped = g.running == 0;
  for (int i = 0; i < g.n && all_stopped; i++) {
    if (g.started[i]) {
      pthread_join(g.th[i], NULL);
      ctui_wm_mail_watch_free(&g.w[i]);
    }
  }
  if (g.bus) {
    ctui_wm_bus_close(g.bus);
  }
  if (g.sys) {
    ctui_wm_bus_close(g.sys);
  }
  /* threads still connecting read their secret: left to the exit */
  if (all_stopped) {
    for (int i = 0; i < g.n; i++) {
      if (g.secret[i]) {
        explicit_bzero(g.secret[i], strlen(g.secret[i]));
        free(g.secret[i]);
      }
    }
    ctui_wm_mail_ui_unload(&g.m);
    free(g.w);
    free(g.th);
    free(g.started);
    free(g.secret);
    free(g.scope);
    free(g.acc);
    free(g.q);
  }
  close(sfd);
  ctui_logf(E_INF, "[CTUI_WM:MAIL] watch ended");
  return 0;
}
