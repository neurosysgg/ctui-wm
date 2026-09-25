/* clock_gettime() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/plasma.h"

#include "ctui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define PLASMA_NAME "org.kde.plasmashell"
#define PLASMA_UNIT "plasma-plasmashell.service"
#define SHELL_PATH "/PlasmaShell"
#define SHELL_IFACE "org.kde.PlasmaShell"
#define ACCEL_NAME "org.kde.kglobalaccel"
#define ACCEL_PATH "/kglobalaccel"
#define ACCEL_IFACE "org.kde.KGlobalAccel"
/* plasmashell's component, as kglobalaccel knows it */
#define COMPONENT "plasmashell"
#define COMPONENT_PATH "/component/plasmashell"
/* kglobalaccel's setShortcut flags: mark it present (grab its keys), keys
 * loaded from the user's config ("autoloading": not NoAutoloading) */
#define ACCEL_SET_PRESENT 2u

/* the shortcuts we can take over, by action: kglobalaccel's names */
static const char *const ACTIONS[3][2] = {
    [CTUI_WM_PLASMA_LAUNCHER] = {CTUI_WM_PLASMA_LAUNCHER_ACTION,
                                 "Activate Application Launcher"},
    [CTUI_WM_PLASMA_CLIPBOARD] = {CTUI_WM_PLASMA_CLIPBOARD_ACTION,
                                  "Show Clipboard Items at Mouse Position"},
};

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void ctui_wm_plasma_init(CTUI_WM_PLASMA *p) { *p = (CTUI_WM_PLASMA){0}; }

static int wanted(const CTUI_WM_PLASMA *p, CTUI_WM_PLASMA_ACTION a) {
  return a == CTUI_WM_PLASMA_LAUNCHER    ? p->launcher
         : a == CTUI_WM_PLASMA_CLIPBOARD ? p->clipboard
                                         : 0;
}

CTUI_WM_PLASMA_ACTION ctui_wm_plasma_pressed(CTUI_WM_PLASMA *p,
                                             const char *component,
                                             const char *action, long now_ms) {
  if (strcmp(component, COMPONENT) != 0) {
    return CTUI_WM_PLASMA_NONE;
  }
  for (int a = CTUI_WM_PLASMA_LAUNCHER; a <= CTUI_WM_PLASMA_CLIPBOARD; a++) {
    if (strcmp(action, ACTIONS[a][0]) != 0 || !wanted(p, a)) {
      continue;
    }
    if (p->last_ms[a] && now_ms - p->last_ms[a] < CTUI_WM_PLASMA_REPEAT_MS) {
      ctui_logf(E_DBG, "[CTUI_WM:PLASMA] - \"%s\" again after %ld ms, "
                       "dropped\n",
                action, now_ms - p->last_ms[a]);
      return CTUI_WM_PLASMA_NONE;
    }
    p->last_ms[a] = now_ms;
    return a;
  }
  return CTUI_WM_PLASMA_NONE;
}

static void press(CTUI_WM_PLASMA *p, const char *component,
                  const char *action) {
  CTUI_WM_PLASMA_ACTION a =
      ctui_wm_plasma_pressed(p, component, action, mono_ms());
  ctui_logf(E_INF, "[CTUI_WM:PLASMA] - %s/%s pressed%s @ tick %d\n",
            component, action, a ? "" : " (not ours)", ctui_tick_advance());
  if (a && p->action) {
    p->action(a, p->userdata);
  }
}

/* --- kglobalaccel: plasmashell's shortcuts --- */

static int keys_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  const char *action = userdata;
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:PLASMA] - kglobalaccel won't give us \"%s\": "
                     "%s\n",
              action, e->message);
    return 0;
  }
  int keys = 0;
  if (sd_bus_message_enter_container(m, 'a', "i") >= 0) {
    int32_t key;
    while (sd_bus_message_read(m, "i", &key) > 0) {
      keys += key != 0;
    }
  }
  ctui_logf(E_INF, "[CTUI_WM:PLASMA] - took over \"%s\" (%d key%s)\n", action,
            keys, keys == 1 ? "" : "s");
  return 0;
}

/* (un)registers action a with kglobalaccel under plasmashell's component */
static void hold(CTUI_WM_PLASMA *p, CTUI_WM_PLASMA_ACTION a, int on) {
  if (p->held[a] == on) {
    return;
  }
  p->held[a] = on;
  const char *id[4] = {COMPONENT, ACTIONS[a][0], COMPONENT, ACTIONS[a][1]};
  if (!on) {
    ctui_logf(E_INF, "[CTUI_WM:PLASMA] - giving back \"%s\"\n", id[1]);
    sd_bus_call_method_async(p->bus, NULL, ACCEL_NAME, ACCEL_PATH, ACCEL_IFACE,
                             "setInactive", NULL, NULL, "as", 4, id[0], id[1],
                             id[2], id[3]);
    return;
  }
  sd_bus_call_method_async(p->bus, NULL, ACCEL_NAME, ACCEL_PATH, ACCEL_IFACE,
                           "doRegister", NULL, NULL, "as", 4, id[0], id[1],
                           id[2], id[3]);
  /* no keys of our own: kglobalaccel keeps the ones in the user's config
   * and answers with them */
  sd_bus_call_method_async(p->bus, NULL, ACCEL_NAME, ACCEL_PATH, ACCEL_IFACE,
                           "setShortcut", keys_reply, (void *)ACTIONS[a][0],
                           "asaiu", 4, id[0], id[1], id[2], id[3], 0,
                           ACCEL_SET_PRESENT);
}

/* holds exactly the shortcuts wanted while we have the name */
static void sync_shortcuts(CTUI_WM_PLASMA *p) {
  if (!p->bus) {
    return;
  }
  for (int a = CTUI_WM_PLASMA_LAUNCHER; a <= CTUI_WM_PLASMA_CLIPBOARD; a++) {
    hold(p, a, p->have_name && wanted(p, a));
  }
}

void ctui_wm_plasma_set(CTUI_WM_PLASMA *p, int launcher, int clipboard) {
  p->launcher = launcher;
  p->clipboard = clipboard;
  sync_shortcuts(p);
}

static int on_shortcut(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  const char *component, *action;
  if (sd_bus_message_read(m, "ss", &component, &action) >= 0) {
    press(userdata, component, action);
  }
  return 0;
}

/* ksplash waits for plasmashell to say the desktop is up, and would stay
 * on screen until its timeout at login without it */
static void splash_done(CTUI_WM_PLASMA *p) {
  sd_bus_message *m = NULL;
  if (sd_bus_message_new_method_call(p->bus, &m, "org.kde.KSplash",
                                     "/KSplash", "org.kde.KSplash",
                                     "setStage") < 0) {
    return;
  }
  /* only if one's showing: don't start one */
  sd_bus_message_set_auto_start(m, 0);
  if (sd_bus_message_append(m, "s", "desktop") >= 0) {
    sd_bus_call_async(p->bus, NULL, m, NULL, NULL, 0);
  }
  sd_bus_message_unref(m);
}

/* --- /PlasmaShell --- */

static const char INTROSPECT_XML[] =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection "
    "1.0//EN\" \"http://www.freedesktop.org/standards/dbus/1.0/"
    "introspect.dtd\">\n"
    "<node>\n"
    " <interface name=\"" SHELL_IFACE "\">\n"
    "  <method name=\"activateLauncherMenu\"/>\n"
    " </interface>\n"
    "</node>\n";

static int on_shell(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  if (!sd_bus_message_is_method_call(m, NULL, NULL)) {
    return 0;
  }
  const char *iface = sd_bus_message_get_interface(m);
  const char *member = sd_bus_message_get_member(m);
  if (iface && strcmp(iface, "org.freedesktop.DBus.Introspectable") == 0 &&
      strcmp(member, "Introspect") == 0) {
    return sd_bus_reply_method_return(m, "s", INTROSPECT_XML);
  }
  if ((!iface || strcmp(iface, SHELL_IFACE) == 0) &&
      strcmp(member, "activateLauncherMenu") == 0) {
    press(userdata, COMPONENT, CTUI_WM_PLASMA_LAUNCHER_ACTION);
    return sd_bus_reply_method_return(m, "");
  }
  /* the rest of plasmashell's (wallpapers, edit mode, ...) means nothing
   * here */
  return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_UNKNOWN_METHOD,
                                    "ctui-wm doesn't do %s", member);
}

/* --- when to claim org.kde.plasmashell --- */

static void want_name(CTUI_WM_PLASMA *p, int want) {
  if (want == p->want_name) {
    return;
  }
  p->want_name = want;
  if (want) {
    ctui_logf(E_INF, "[CTUI_WM:PLASMA] - asking for %s @ tick %d\n",
              PLASMA_NAME, ctui_tick_advance());
    sd_bus_request_name_async(p->bus, NULL, PLASMA_NAME,
                              SD_BUS_NAME_QUEUE |
                                  SD_BUS_NAME_ALLOW_REPLACEMENT,
                              NULL, NULL);
  } else {
    ctui_logf(E_INF,
              "[CTUI_WM:PLASMA] - plasmashell is starting, letting go of %s "
              "@ tick %d\n",
              PLASMA_NAME, ctui_tick_advance());
    /* the shortcuts first, while they're still ours to give back */
    p->have_name = 0;
    sync_shortcuts(p);
    sd_bus_release_name_async(p->bus, NULL, PLASMA_NAME, NULL, NULL);
  }
}

/* the unit's ActiveState -> whether plasmashell will want its name.
 * "deactivating" already counts as gone: queueing then gets us the name
 * the moment it exits */
static void unit_state(CTUI_WM_PLASMA *p, const char *state) {
  if (strcmp(state, p->unit_state) == 0) {
    return;
  }
  snprintf(p->unit_state, sizeof p->unit_state, "%s", state);
  ctui_logf(E_INF, "[CTUI_WM:PLASMA] - %s is %s @ tick %d\n", PLASMA_UNIT,
            state, ctui_tick_advance());
  want_name(p, strcmp(state, "inactive") == 0 ||
                   strcmp(state, "failed") == 0 ||
                   strcmp(state, "deactivating") == 0);
}

static int state_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_PLASMA *p = userdata;
  const char *state;
  if (p->bus && !sd_bus_message_is_method_error(m, NULL) &&
      sd_bus_message_read(m, "v", "s", &state) >= 0) {
    unit_state(p, state);
  }
  return 0;
}

static int on_unit_changed(sd_bus_message *m, void *userdata,
                           sd_bus_error *err) {
  (void)err;
  CTUI_WM_PLASMA *p = userdata;
  const char *iface;
  if (sd_bus_message_read(m, "s", &iface) < 0 ||
      strcmp(iface, "org.freedesktop.systemd1.Unit") != 0 ||
      sd_bus_message_enter_container(m, 'a', "{sv}") < 0) {
    return 0;
  }
  while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
    const char *key, *state;
    if (sd_bus_message_read(m, "s", &key) < 0) {
      return 0;
    }
    if (strcmp(key, "ActiveState") == 0 &&
        sd_bus_message_read(m, "v", "s", &state) >= 0) {
      unit_state(p, state);
    } else if (sd_bus_message_skip(m, "v") < 0) {
      return 0;
    }
    sd_bus_message_exit_container(m);
  }
  return 0;
}

static int unit_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_PLASMA *p = userdata;
  if (!p->bus) {
    return 0;
  }
  const char *path;
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (e || sd_bus_message_read(m, "o", &path) < 0) {
    ctui_logf(E_INF,
              "[CTUI_WM:PLASMA] - no systemd on this bus (%s): queueing for "
              "%s unconditionally\n",
              e ? e->message : "bad reply", PLASMA_NAME);
    want_name(p, 1);
    return 0;
  }
  snprintf(p->unit_path, sizeof p->unit_path, "%s", path);
  /* unit PropertiesChanged only go to subscribers */
  sd_bus_call_method_async(p->bus, NULL, "org.freedesktop.systemd1",
                           "/org/freedesktop/systemd1",
                           "org.freedesktop.systemd1.Manager", "Subscribe",
                           NULL, NULL, "");
  sd_bus_match_signal(p->bus, &p->slots[2], "org.freedesktop.systemd1",
                      p->unit_path, "org.freedesktop.DBus.Properties",
                      "PropertiesChanged", on_unit_changed, p);
  sd_bus_call_method_async(p->bus, NULL, "org.freedesktop.systemd1",
                           p->unit_path, "org.freedesktop.DBus.Properties",
                           "Get", state_reply, p, "ss",
                           "org.freedesktop.systemd1.Unit", "ActiveState");
  return 0;
}

static int on_name(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_PLASMA *p = userdata;
  const char *name;
  if (sd_bus_message_read(m, "s", &name) < 0 ||
      strcmp(name, PLASMA_NAME) != 0) {
    return 0;
  }
  int acquired = strcmp(sd_bus_message_get_member(m), "NameAcquired") == 0;
  ctui_logf(E_INF, "[CTUI_WM:PLASMA] - %s %s @ tick %d\n", name,
            acquired ? "acquired" : "lost", ctui_tick_advance());
  if (acquired) {
    p->have_name = 1;
    sync_shortcuts(p);
    splash_done(p);
  } else {
    /* plasmashell has them now (it registers its own on start): only
     * forget ours */
    p->have_name = 0;
    p->held[CTUI_WM_PLASMA_LAUNCHER] = p->held[CTUI_WM_PLASMA_CLIPBOARD] = 0;
  }
  return 0;
}

int ctui_wm_plasma_bus(CTUI_WM_PLASMA *p, sd_bus *bus) {
  p->bus = bus;
  int r = sd_bus_add_object(bus, &p->slots[0], SHELL_PATH, on_shell, p);
  if (r >= 0) {
    r = sd_bus_match_signal(bus, &p->slots[1], "org.freedesktop.DBus",
                            "/org/freedesktop/DBus", "org.freedesktop.DBus",
                            "NameAcquired", on_name, p);
  }
  if (r >= 0) {
    r = sd_bus_match_signal(bus, &p->slots[3], "org.freedesktop.DBus",
                            "/org/freedesktop/DBus", "org.freedesktop.DBus",
                            "NameLost", on_name, p);
  }
  if (r >= 0) {
    r = sd_bus_match_signal(bus, &p->slots[4], ACCEL_NAME, COMPONENT_PATH,
                            "org.kde.kglobalaccel.Component",
                            "globalShortcutPressed", on_shortcut, p);
  }
  if (r >= 0) {
    /* LoadUnit rather than GetUnit: it answers for a unit that isn't
     * loaded right now, too */
    r = sd_bus_call_method_async(bus, &p->slots[5], "org.freedesktop.systemd1",
                                 "/org/freedesktop/systemd1",
                                 "org.freedesktop.systemd1.Manager",
                                 "LoadUnit", unit_reply, p, "s", PLASMA_UNIT);
  }
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:PLASMA] - can't join the bus: %s\n",
              strerror(-r));
    ctui_wm_plasma_free(p);
    return -1;
  }
  return 0;
}

void ctui_wm_plasma_free(CTUI_WM_PLASMA *p) {
  if (p->bus) {
    p->have_name = 0;
    sync_shortcuts(p);
    if (p->want_name) {
      sd_bus_release_name(p->bus, PLASMA_NAME);
    }
  }
  for (size_t i = 0; i < sizeof p->slots / sizeof *p->slots; i++) {
    p->slots[i] = sd_bus_slot_unref(p->slots[i]);
  }
  p->bus = NULL;
  p->want_name = p->have_name = 0;
  p->unit_path[0] = p->unit_state[0] = '\0';
}
