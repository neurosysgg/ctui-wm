/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "brightness.h"

#include "ctui.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CTUI_WM_SB_NAME "org.kde.ScreenBrightness"
#define CTUI_WM_SB_PATH "/org/kde/ScreenBrightness"
#define CTUI_WM_SB_DISPLAY CTUI_WM_SB_NAME ".Display"
/* SetBrightness flags: no OSD (the slider shows the level itself) */
#define CTUI_WM_SB_SUPPRESS_OSD 1u

void ctui_wm_brightness_init(CTUI_WM_BRIGHTNESS *br) {
  *br = (CTUI_WM_BRIGHTNESS){0};
}

static void changed(CTUI_WM_BRIGHTNESS *br) {
  if (br->changed) {
    br->changed(br, br->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static CTUI_WM_DISPLAY *find(CTUI_WM_BRIGHTNESS *br, const char *name) {
  for (int i = 0; name && i < br->count; i++) {
    if (strcmp(br->displays[i].name, name) == 0) {
      return &br->displays[i];
    }
  }
  return NULL;
}

CTUI_WM_DISPLAY *ctui_wm_brightness_display(CTUI_WM_BRIGHTNESS *br,
                                            const char *name) {
  CTUI_WM_DISPLAY *d = find(br, name);
  if (d) {
    return d;
  }
  br->displays =
      realloc(br->displays, (size_t)(br->count + 1) * sizeof *br->displays);
  d = &br->displays[br->count++];
  *d = (CTUI_WM_DISPLAY){.name = strdup(name)};
  return d;
}

static void remove_display(CTUI_WM_BRIGHTNESS *br, CTUI_WM_DISPLAY *d) {
  free(d->name);
  free(d->label);
  int i = (int)(d - br->displays);
  memmove(d, d + 1, (size_t)(br->count - i - 1) * sizeof *d);
  br->count--;
}

static void clear(CTUI_WM_BRIGHTNESS *br) {
  while (br->count) {
    remove_display(br, &br->displays[0]);
  }
  free(br->displays);
  br->displays = NULL;
}

int ctui_wm_brightness_percent(const CTUI_WM_DISPLAY *d) {
  return d->max > 0 ? (int)((double)d->value * 100 / d->max + 0.5) : 0;
}

void ctui_wm_brightness_json(const CTUI_WM_BRIGHTNESS *br, CTUI_WM_BUF *out) {
  ctui_wm_buf_printf(out, ",\"displays\":[");
  int n = 0;
  for (int i = 0; i < br->count; i++) {
    const CTUI_WM_DISPLAY *d = &br->displays[i];
    if (!d->loaded) {
      continue;
    }
    ctui_wm_buf_printf(out, "%s{\"name\":", n++ ? "," : "");
    ctui_wm_json_quote(out, d->name);
    ctui_wm_buf_printf(out, ",\"label\":");
    ctui_wm_json_quote(out, d->label ? d->label : d->name);
    ctui_wm_buf_printf(out, ",\"percent\":%d,\"internal\":%s}",
                       ctui_wm_brightness_percent(d),
                       d->internal ? "true" : "false");
  }
  ctui_wm_buf_printf(out, "]");
}

/* --- the bus side --- */

static unsigned g_generation;

typedef struct {
  CTUI_WM_BRIGHTNESS *br;
  unsigned generation;
  char name[];
} CALL;

static CALL *call_new(CTUI_WM_BRIGHTNESS *br, const char *name) {
  size_t len = strlen(name);
  CALL *c = malloc(sizeof(*c) + len + 1);
  c->br = br;
  c->generation = g_generation;
  memcpy(c->name, name, len + 1);
  return c;
}

static int call_live(const CALL *c) {
  return c->br->bus && c->generation == g_generation;
}

static int from_owner(const CTUI_WM_BRIGHTNESS *br, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return br->owner && sender && strcmp(sender, br->owner) == 0;
}

/* a display's a{sv} */
static int read_display(sd_bus_message *msg, CTUI_WM_DISPLAY *d) {
  int r = sd_bus_message_enter_container(msg, 'a', "{sv}");
  while (r >= 0 && (r = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key, *type, *s;
    char t;
    if ((r = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (r = sd_bus_message_peek_type(msg, &t, &type)) < 0) {
      break;
    }
    if (strcmp(key, "Label") == 0 && strcmp(type, "s") == 0) {
      if ((r = sd_bus_message_read(msg, "v", "s", &s)) >= 0) {
        set_str(&d->label, s);
      }
    } else if (strcmp(key, "Brightness") == 0 && strcmp(type, "i") == 0) {
      r = sd_bus_message_read(msg, "v", "i", &d->value);
    } else if (strcmp(key, "MaxBrightness") == 0 && strcmp(type, "i") == 0) {
      r = sd_bus_message_read(msg, "v", "i", &d->max);
    } else if (strcmp(key, "IsInternal") == 0 && strcmp(type, "b") == 0) {
      r = sd_bus_message_read(msg, "v", "b", &d->internal);
    } else {
      r = sd_bus_message_skip(msg, "v");
    }
    if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
      break;
    }
  }
  return r < 0 ? r : sd_bus_message_exit_container(msg);
}

static int display_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_DISPLAY *d = call_live(c) ? find(c->br, c->name) : NULL;
  if (d && !sd_bus_message_is_method_error(msg, NULL) &&
      read_display(msg, d) >= 0) {
    if (!d->loaded) {
      ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s \"%s\" at %d%% @ tick %d\n",
                d->name, d->label ? d->label : "",
                ctui_wm_brightness_percent(d), ctui_tick_advance());
    }
    d->loaded = 1;
    changed(c->br);
  }
  free(c);
  return 0;
}

static void fetch_display(CTUI_WM_BRIGHTNESS *br, const char *name) {
  ctui_wm_brightness_display(br, name);
  char path[256];
  snprintf(path, sizeof path, CTUI_WM_SB_PATH "/%s", name);
  CALL *c = call_new(br, name);
  if (sd_bus_call_method_async(br->bus, NULL, br->owner, path,
                               "org.freedesktop.DBus.Properties", "GetAll",
                               display_reply, c, "s", CTUI_WM_SB_DISPLAY) < 0) {
    free(c);
  }
}

/* DisplaysDBusNames (as, inside a variant or not): add what's new, drop
 * what's gone */
static int read_names(CTUI_WM_BRIGHTNESS *br, sd_bus_message *msg,
                      int in_variant) {
  int r = in_variant ? sd_bus_message_enter_container(msg, 'v', "as") : 0;
  char **names = NULL;
  if (r >= 0 && (r = sd_bus_message_read_strv(msg, &names)) >= 0) {
    for (int i = br->count - 1; i >= 0; i--) {
      int keep = 0;
      for (char **n = names; n && *n; n++) {
        keep |= strcmp(*n, br->displays[i].name) == 0;
      }
      if (!keep) {
        remove_display(br, &br->displays[i]);
      }
    }
    for (char **n = names; n && *n; n++) {
      if (!find(br, *n)) {
        fetch_display(br, *n);
      }
    }
    for (char **n = names; n && *n; n++) {
      free(*n);
    }
    free(names);
  }
  if (r >= 0 && in_variant) {
    r = sd_bus_message_exit_container(msg);
  }
  return r;
}

static int names_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  if (call_live(c) && !sd_bus_message_is_method_error(msg, NULL) &&
      read_names(c->br, msg, 1) >= 0) {
    changed(c->br);
  }
  free(c);
  return 0;
}

static void appeared(CTUI_WM_BRIGHTNESS *br, const char *owner) {
  g_generation++;
  clear(br);
  set_str(&br->owner, owner);
  CALL *c = call_new(br, "");
  if (sd_bus_call_method_async(br->bus, NULL, owner, CTUI_WM_SB_PATH,
                               "org.freedesktop.DBus.Properties", "Get",
                               names_reply, c, "ss", CTUI_WM_SB_NAME,
                               "DisplaysDBusNames") < 0) {
    free(c);
  }
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const char *owner;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (!call_live(c)) {
  } else if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:BRIGHTNESS] - no powerdevil: %s\n", e->message);
  } else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    appeared(c->br, owner);
  }
  free(c);
  return 0;
}

static int on_owner(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BRIGHTNESS *br = userdata;
  const char *name, *old, *owner;
  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strcmp(name, CTUI_WM_SB_NAME) != 0) {
    return 0;
  }
  if (owner[0]) {
    appeared(br, owner);
  } else {
    g_generation++;
    clear(br);
    free(br->owner);
    br->owner = NULL;
    changed(br);
  }
  return 0;
}

static int on_props(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BRIGHTNESS *br = userdata;
  const char *path = sd_bus_message_get_path(msg), *iface;
  if (!path || !from_owner(br, msg) ||
      sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }
  if (strcmp(iface, CTUI_WM_SB_DISPLAY) == 0) {
    const char *slash = strrchr(path, '/');
    CTUI_WM_DISPLAY *d = slash ? find(br, slash + 1) : NULL;
    if (d && read_display(msg, d) >= 0) {
      changed(br);
    }
    return 0;
  }
  if (strcmp(iface, CTUI_WM_SB_NAME) != 0 ||
      sd_bus_message_enter_container(msg, 'a', "{sv}") < 0) {
    return 0;
  }
  while (sd_bus_message_enter_container(msg, 'e', "sv") > 0) {
    const char *key;
    if (sd_bus_message_read(msg, "s", &key) < 0) {
      break;
    }
    if (strcmp(key, "DisplaysDBusNames") == 0) {
      read_names(br, msg, 1);
      changed(br);
    } else {
      sd_bus_message_skip(msg, "v");
    }
    sd_bus_message_exit_container(msg);
  }
  return 0;
}

/* DisplayAdded/DisplayRemoved: the names list says the same, but not
 * every version signals its change */
static int on_display(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BRIGHTNESS *br = userdata;
  const char *name;
  if (!from_owner(br, msg) || sd_bus_message_read(msg, "s", &name) < 0) {
    return 0;
  }
  if (sd_bus_message_is_signal(msg, NULL, "DisplayAdded") && !find(br, name)) {
    fetch_display(br, name);
  } else if (sd_bus_message_is_signal(msg, NULL, "DisplayRemoved") &&
             find(br, name)) {
    remove_display(br, find(br, name));
    changed(br);
  }
  return 0;
}

int ctui_wm_brightness_bus(CTUI_WM_BRIGHTNESS *br, sd_bus *bus) {
  br->bus = bus;
  g_generation++;
  int r = sd_bus_add_match(bus, &br->slots[0],
                           "type='signal',sender='org.freedesktop.DBus',"
                           "interface='org.freedesktop.DBus',"
                           "member='NameOwnerChanged',"
                           "arg0='" CTUI_WM_SB_NAME "'",
                           on_owner, br);
  if (r >= 0) {
    r = sd_bus_add_match(bus, &br->slots[1],
                         "type='signal',"
                         "interface='org.freedesktop.DBus.Properties',"
                         "member='PropertiesChanged',"
                         "path_namespace='" CTUI_WM_SB_PATH "'",
                         on_props, br);
  }
  if (r >= 0) {
    r = sd_bus_add_match(bus, &br->slots[2],
                         "type='signal',interface='" CTUI_WM_SB_NAME "',"
                         "path='" CTUI_WM_SB_PATH "'",
                         on_display, br);
  }
  CALL *c = call_new(br, "");
  if (r >= 0) {
    r = sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                                 "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "GetNameOwner",
                                 owner_reply, c, "s", CTUI_WM_SB_NAME);
  }
  if (r < 0) {
    free(c);
    ctui_logf(E_ERR, "[CTUI_WM:BRIGHTNESS] - can't join the bus: %s\n",
              strerror(-r));
    ctui_wm_brightness_free(br);
    return -1;
  }
  return 0;
}

void ctui_wm_brightness_free(CTUI_WM_BRIGHTNESS *br) {
  for (int i = 0; i < 3; i++) {
    br->slots[i] = sd_bus_slot_unref(br->slots[i]);
  }
  clear(br);
  free(br->owner);
  *br = (CTUI_WM_BRIGHTNESS){0};
  g_generation++;
}

static int set_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:BRIGHTNESS] - %s refused: %s\n", c->name,
              e->message);
  }
  free(c);
  return 0;
}

int ctui_wm_brightness_set(CTUI_WM_BRIGHTNESS *br, const char *name,
                           int percent) {
  CTUI_WM_DISPLAY *d = find(br, name);
  if (!d || !d->loaded || d->max <= 0) {
    return -1;
  }
  percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
  d->value = (int)((double)percent * d->max / 100 + 0.5);
  changed(br);
  if (!br->bus || !br->owner) {
    return -1;
  }
  char path[256];
  snprintf(path, sizeof path, CTUI_WM_SB_PATH "/%s", name);
  CALL *c = call_new(br, name);
  if (sd_bus_call_method_async(
          br->bus, NULL, br->owner, path, CTUI_WM_SB_DISPLAY, "SetBrightness",
          set_reply, c, "iu", d->value, CTUI_WM_SB_SUPPRESS_OSD) < 0) {
    free(c);
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s to %d%% @ tick %d\n", name,
            percent, ctui_tick_advance());
  return 0;
}

int ctui_wm_brightness_step(CTUI_WM_BRIGHTNESS *br, const char *name,
                            int delta) {
  CTUI_WM_DISPLAY *d = find(br, name);
  return d ? ctui_wm_brightness_set(br, name,
                                    ctui_wm_brightness_percent(d) + delta)
           : -1;
}
