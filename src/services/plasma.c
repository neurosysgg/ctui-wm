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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

void ctui_wm_plasma_init(CTUI_WM_PLASMA *plasma) {
  *plasma = (CTUI_WM_PLASMA){0};
}

static int wanted(const CTUI_WM_PLASMA *plasma, CTUI_WM_PLASMA_ACTION action) {
  return action == CTUI_WM_PLASMA_LAUNCHER    ? plasma->launcher
         : action == CTUI_WM_PLASMA_CLIPBOARD ? plasma->clipboard
                                              : 0;
}

CTUI_WM_PLASMA_ACTION ctui_wm_plasma_pressed(CTUI_WM_PLASMA *plasma,
                                             const char *component,
                                             const char *action, long now_ms) {
  if (strcmp(component, COMPONENT) != 0) {
    return CTUI_WM_PLASMA_NONE;
  }

  for (int action_at = CTUI_WM_PLASMA_LAUNCHER;
       action_at <= CTUI_WM_PLASMA_CLIPBOARD; action_at++) {
    if (strcmp(action, ACTIONS[action_at][0]) != 0 ||
        !wanted(plasma, action_at)) {
      continue;
    }

    if (plasma->last_ms[action_at] &&
        now_ms - plasma->last_ms[action_at] < CTUI_WM_PLASMA_REPEAT_MS) {
      ctui_logf(E_DBG,
                "[CTUI_WM:PLASMA] - \"%s\" again after %ld ms, "
                "dropped\n",
                action, now_ms - plasma->last_ms[action_at]);
      return CTUI_WM_PLASMA_NONE;
    }

    plasma->last_ms[action_at] = now_ms;
    return action_at;
  }

  return CTUI_WM_PLASMA_NONE;
}

static void press(CTUI_WM_PLASMA *plasma, const char *component,
                  const char *action) {
  CTUI_WM_PLASMA_ACTION plasma_action =
      ctui_wm_plasma_pressed(plasma, component, action, mono_ms());
  ctui_logf(E_INF, "[CTUI_WM:PLASMA] - %s/%s pressed%s @ tick %d\n", component,
            action, plasma_action ? "" : " (not ours)", ctui_tick_advance());

  if (plasma_action && plasma->action) {
    plasma->action(plasma_action, plasma->userdata);
  }
}

/* --- kglobalaccel: plasmashell's shortcuts --- */

static int keys_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  const char *action = userdata;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err) {
    ctui_logf(E_WRN,
              "[CTUI_WM:PLASMA] - kglobalaccel won't give us \"%s\": "
              "%s\n",
              action, bus_err->message);
    return 0;
  }

  int keys = 0;
  if (sd_bus_message_enter_container(msg, 'a', "i") >= 0) {
    int32_t key;
    while (sd_bus_message_read(msg, "i", &key) > 0) {
      keys += key != 0;
    }
  }

  ctui_logf(E_INF, "[CTUI_WM:PLASMA] - took over \"%s\" (%d key%s)\n", action,
            keys, keys == 1 ? "" : "s");
  return 0;
}

/* (un)registers action a with kglobalaccel under plasmashell's component */
static void hold(CTUI_WM_PLASMA *plasma, CTUI_WM_PLASMA_ACTION action, int on) {
  if (plasma->held[action] == on) {
    return;
  }

  plasma->held[action] = on;
  const char *id[4] = {COMPONENT, ACTIONS[action][0], COMPONENT,
                       ACTIONS[action][1]};

  if (!on) {
    ctui_logf(E_INF, "[CTUI_WM:PLASMA] - giving back \"%s\"\n", id[1]);
    sd_bus_call_method_async(plasma->bus, NULL, ACCEL_NAME, ACCEL_PATH,
                             ACCEL_IFACE, "setInactive", NULL, NULL, "as", 4,
                             id[0], id[1], id[2], id[3]);
    return;
  }

  sd_bus_call_method_async(plasma->bus, NULL, ACCEL_NAME, ACCEL_PATH,
                           ACCEL_IFACE, "doRegister", NULL, NULL, "as", 4,
                           id[0], id[1], id[2], id[3]);
  /* no keys of our own: kglobalaccel keeps the ones in the user's config
   * and answers with them */
  sd_bus_call_method_async(plasma->bus, NULL, ACCEL_NAME, ACCEL_PATH,
                           ACCEL_IFACE, "setShortcut", keys_reply,
                           (void *)ACTIONS[action][0], "asaiu", 4, id[0], id[1],
                           id[2], id[3], 0, ACCEL_SET_PRESENT);
}

/* holds exactly the shortcuts wanted while we have the name */
static void sync_shortcuts(CTUI_WM_PLASMA *plasma) {
  if (!plasma->bus) {
    return;
  }

  for (int action_at = CTUI_WM_PLASMA_LAUNCHER;
       action_at <= CTUI_WM_PLASMA_CLIPBOARD; action_at++) {
    hold(plasma, action_at, plasma->have_name && wanted(plasma, action_at));
  }
}

void ctui_wm_plasma_set(CTUI_WM_PLASMA *plasma, int launcher, int clipboard) {
  plasma->launcher = launcher;
  plasma->clipboard = clipboard;
  sync_shortcuts(plasma);
}

static int on_shortcut(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  const char *component;
  const char *action;

  if (sd_bus_message_read(msg, "ss", &component, &action) >= 0) {
    press(userdata, component, action);
  }

  return 0;
}

/* ksplash waits for plasmashell to say the desktop is up, and would stay
 * on screen until its timeout at login without it */
static void splash_done(CTUI_WM_PLASMA *plasma) {
  sd_bus_message *msg = NULL;
  if (sd_bus_message_new_method_call(plasma->bus, &msg, "org.kde.KSplash",
                                     "/KSplash", "org.kde.KSplash",
                                     "setStage") < 0) {
    return;
  }

  /* only if one's showing: don't start one */
  sd_bus_message_set_auto_start(msg, 0);
  if (sd_bus_message_append(msg, "s", "desktop") >= 0) {
    sd_bus_call_async(plasma->bus, NULL, msg, NULL, NULL, 0);
  }

  sd_bus_message_unref(msg);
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

static int on_shell(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  if (!sd_bus_message_is_method_call(msg, NULL, NULL)) {
    return 0;
  }

  const char *iface = sd_bus_message_get_interface(msg);
  const char *member = sd_bus_message_get_member(msg);

  if (iface && strcmp(iface, "org.freedesktop.DBus.Introspectable") == 0 &&
      strcmp(member, "Introspect") == 0) {
    return sd_bus_reply_method_return(msg, "s", INTROSPECT_XML);
  }

  if ((!iface || strcmp(iface, SHELL_IFACE) == 0) &&
      strcmp(member, "activateLauncherMenu") == 0) {
    press(userdata, COMPONENT, CTUI_WM_PLASMA_LAUNCHER_ACTION);
    return sd_bus_reply_method_return(msg, "");
  }

  /* the rest of plasmashell's (wallpapers, edit mode, ...) means nothing
   * here */
  return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_UNKNOWN_METHOD,
                                    "ctui-wm doesn't do %s", member);
}

/* --- when to claim org.kde.plasmashell --- */

static void want_name(CTUI_WM_PLASMA *plasma, int want) {
  if (want == plasma->want_name) {
    return;
  }

  plasma->want_name = want;
  if (want) {
    ctui_logf(E_INF, "[CTUI_WM:PLASMA] - asking for %s @ tick %d\n",
              PLASMA_NAME, ctui_tick_advance());
    sd_bus_request_name_async(plasma->bus, NULL, PLASMA_NAME,
                              SD_BUS_NAME_QUEUE | SD_BUS_NAME_ALLOW_REPLACEMENT,
                              NULL, NULL);
  }

  else {
    ctui_logf(E_INF,
              "[CTUI_WM:PLASMA] - plasmashell is starting, letting go of %s "
              "@ tick %d\n",
              PLASMA_NAME, ctui_tick_advance());
    /* the shortcuts first, while they're still ours to give back */
    plasma->have_name = 0;
    sync_shortcuts(plasma);
    sd_bus_release_name_async(plasma->bus, NULL, PLASMA_NAME, NULL, NULL);
  }
}

/* the unit's ActiveState -> whether plasmashell will want its name.
 * "deactivating" already counts as gone: queueing then gets us the name
 * the moment it exits */
static void unit_state(CTUI_WM_PLASMA *plasma, const char *state) {
  if (strcmp(state, plasma->unit_state) == 0) {
    return;
  }

  snprintf(plasma->unit_state, sizeof plasma->unit_state, "%s", state);
  ctui_logf(E_INF, "[CTUI_WM:PLASMA] - %s is %s @ tick %d\n", PLASMA_UNIT,
            state, ctui_tick_advance());
  want_name(plasma, strcmp(state, "inactive") == 0 ||
                        strcmp(state, "failed") == 0 ||
                        strcmp(state, "deactivating") == 0);
}

static int state_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_PLASMA *plasma = userdata;
  const char *state;

  if (plasma->bus && !sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_read(msg, "v", "s", &state) >= 0) {
    unit_state(plasma, state);
  }

  return 0;
}

static int on_unit_changed(sd_bus_message *msg, void *userdata,
                           sd_bus_error *err) {
  (void)err;
  CTUI_WM_PLASMA *plasma = userdata;
  const char *iface;

  if (sd_bus_message_read(msg, "s", &iface) < 0 ||
      strcmp(iface, "org.freedesktop.systemd1.Unit") != 0 ||
      sd_bus_message_enter_container(msg, 'a', "{sv}") < 0) {
    return 0;
  }

  while (sd_bus_message_enter_container(msg, 'e', "sv") > 0) {
    const char *key;
    const char *state;

    if (sd_bus_message_read(msg, "s", &key) < 0) {
      return 0;
    }

    if (strcmp(key, "ActiveState") == 0 &&
        sd_bus_message_read(msg, "v", "s", &state) >= 0) {
      unit_state(plasma, state);
    }

    else if (sd_bus_message_skip(msg, "v") < 0) {
      return 0;
    }

    sd_bus_message_exit_container(msg);
  }

  return 0;
}

static int unit_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_PLASMA *plasma = userdata;

  if (!plasma->bus) {
    return 0;
  }

  const char *path;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err || sd_bus_message_read(msg, "o", &path) < 0) {
    ctui_logf(E_INF,
              "[CTUI_WM:PLASMA] - no systemd on this bus (%s): queueing for "
              "%s unconditionally\n",
              bus_err ? bus_err->message : "bad reply", PLASMA_NAME);
    want_name(plasma, 1);
    return 0;
  }

  snprintf(plasma->unit_path, sizeof plasma->unit_path, "%s", path);
  /* unit PropertiesChanged only go to subscribers */
  sd_bus_call_method_async(plasma->bus, NULL, "org.freedesktop.systemd1",
                           "/org/freedesktop/systemd1",
                           "org.freedesktop.systemd1.Manager", "Subscribe",
                           NULL, NULL, "");
  sd_bus_match_signal(plasma->bus, &plasma->slots[2],
                      "org.freedesktop.systemd1", plasma->unit_path,
                      "org.freedesktop.DBus.Properties", "PropertiesChanged",
                      on_unit_changed, plasma);
  sd_bus_call_method_async(plasma->bus, NULL, "org.freedesktop.systemd1",
                           plasma->unit_path, "org.freedesktop.DBus.Properties",
                           "Get", state_reply, plasma, "ss",
                           "org.freedesktop.systemd1.Unit", "ActiveState");

  return 0;
}

static int on_name(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_PLASMA *plasma = userdata;
  const char *name;

  if (sd_bus_message_read(msg, "s", &name) < 0 ||
      strcmp(name, PLASMA_NAME) != 0) {
    return 0;
  }

  int acquired = strcmp(sd_bus_message_get_member(msg), "NameAcquired") == 0;
  ctui_logf(E_INF, "[CTUI_WM:PLASMA] - %s %s @ tick %d\n", name,
            acquired ? "acquired" : "lost", ctui_tick_advance());

  if (acquired) {
    plasma->have_name = 1;
    sync_shortcuts(plasma);
    splash_done(plasma);
  }

  else {
    /* plasmashell has them now (it registers its own on start): only
     * forget ours */
    plasma->have_name = 0;
    plasma->held[CTUI_WM_PLASMA_LAUNCHER] =
        plasma->held[CTUI_WM_PLASMA_CLIPBOARD] = 0;
  }

  return 0;
}

int ctui_wm_plasma_bus(CTUI_WM_PLASMA *plasma, sd_bus *bus) {
  plasma->bus = bus;
  int rc =
      sd_bus_add_object(bus, &plasma->slots[0], SHELL_PATH, on_shell, plasma);

  if (rc >= 0) {
    rc = sd_bus_match_signal(bus, &plasma->slots[1], "org.freedesktop.DBus",
                             "/org/freedesktop/DBus", "org.freedesktop.DBus",
                             "NameAcquired", on_name, plasma);
  }

  if (rc >= 0) {
    rc = sd_bus_match_signal(bus, &plasma->slots[3], "org.freedesktop.DBus",
                             "/org/freedesktop/DBus", "org.freedesktop.DBus",
                             "NameLost", on_name, plasma);
  }

  if (rc >= 0) {
    rc = sd_bus_match_signal(bus, &plasma->slots[4], ACCEL_NAME, COMPONENT_PATH,
                             "org.kde.kglobalaccel.Component",
                             "globalShortcutPressed", on_shortcut, plasma);
  }

  if (rc >= 0) {
    /* LoadUnit rather than GetUnit: it answers for a unit that isn't
     * loaded right now, too */
    rc = sd_bus_call_method_async(
        bus, &plasma->slots[5], "org.freedesktop.systemd1",
        "/org/freedesktop/systemd1", "org.freedesktop.systemd1.Manager",
        "LoadUnit", unit_reply, plasma, "s", PLASMA_UNIT);
  }

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:PLASMA] - can't join the bus: %s\n",
              strerror(-rc));
    ctui_wm_plasma_free(plasma);
    return -1;
  }

  return 0;
}

void ctui_wm_plasma_free(CTUI_WM_PLASMA *plasma) {
  if (plasma->bus) {
    plasma->have_name = 0;
    sync_shortcuts(plasma);

    if (plasma->want_name) {
      sd_bus_release_name(plasma->bus, PLASMA_NAME);
    }
  }

  for (size_t i = 0; i < sizeof plasma->slots / sizeof *plasma->slots; i++) {
    plasma->slots[i] = sd_bus_slot_unref(plasma->slots[i]);
  }

  plasma->bus = NULL;
  plasma->want_name = plasma->have_name = 0;
  plasma->unit_path[0] = plasma->unit_state[0] = '\0';
}
