/* clock_gettime() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/osd.h"

#include "ctui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define CTUI_WM_OSD_PATH "/org/kde/osdService"
#define CTUI_WM_OSD_IFACE "org.kde.osdService"

void ctui_wm_osd_init(CTUI_WM_OSD *o) {
  *o = (CTUI_WM_OSD){.value = -1, .timeout_ms = 1500};
}

static void changed(CTUI_WM_OSD *o) {
  if (o->changed) {
    o->changed(o->userdata);
  }
}

/* --- the state --- */

static void show(CTUI_WM_OSD *o, const char *icon, const char *label,
                 const char *text, int value, int max, long now_ms) {
  snprintf(o->icon, sizeof o->icon, "%s", icon ? icon : "");
  snprintf(o->label, sizeof o->label, "%s", label ? label : "");
  snprintf(o->text, sizeof o->text, "%s", text ? text : "");
  o->value = value;
  o->max = max > 0 ? max : 100;
  o->visible = 1;
  o->until_ms = now_ms + o->timeout_ms;
  o->seq++;
  ctui_logf(E_DBG, "[CTUI_WM:OSD] - %s %s %d/%d \"%s\" @ tick %d\n", o->icon,
            o->label, value, o->max, o->text, ctui_tick_advance());
  changed(o);
}

static const char *volume_icon(const char *base, int percent) {
  static char icon[64];
  snprintf(icon, sizeof icon, "%s-%s", base,
           percent <= 0    ? "muted"
           : percent < 34  ? "low"
           : percent < 67  ? "medium"
                           : "high");
  return icon;
}

/* on/off switches: (method, icon, what) */
static const char *const TOGGLES[][3] = {
    {"bluetoothEnabledChanged", "preferences-system-bluetooth", "Bluetooth"},
    {"wifiEnabledChanged", "network-wireless", "Wi-Fi"},
    {"wwanEnabledChanged", "network-mobile", "Mobile broadband"},
    {"touchpadEnabledChanged", "input-touchpad", "Touchpad"},
    {"virtualKeyboardEnabledChanged", "input-keyboard-virtual",
     "Virtual keyboard"},
};

int ctui_wm_osd_call(CTUI_WM_OSD *o, const char *member,
                     const CTUI_WM_OSD_ARGS *a, long now_ms) {
  int i0 = a->int_count > 0 ? a->ints[0] : 0;
  const char *s0 = a->str_count > 0 ? a->strs[0] : "";
  const char *s1 = a->str_count > 1 ? a->strs[1] : "";
  int b0 = a->bool_count > 0 ? a->bools[0] : 0;

  if (strcmp(member, "volumeChanged") == 0) {
    /* (percent) or (percent, maximum percent) -- max goes past 100 when
     * plasma-pa allows raising the volume above 100% */
    show(o, volume_icon("audio-volume", i0), "Volume", "", i0,
         a->int_count > 1 ? a->ints[1] : 100, now_ms);
  } else if (strcmp(member, "microphoneVolumeChanged") == 0) {
    show(o, volume_icon("microphone-sensitivity", i0), "Microphone", "", i0,
         100, now_ms);
  } else if (strcmp(member, "mediaPlayerVolumeChanged") == 0) {
    /* (percent, player name, player icon) */
    show(o, a->str_count > 1 && *s1 ? s1 : volume_icon("audio-volume", i0),
         *s0 ? s0 : "Player", "", i0, 100, now_ms);
  } else if (strcmp(member, "brightnessChanged") == 0) {
    show(o, "video-display-brightness", "Brightness", "", i0, 100, now_ms);
  } else if (strcmp(member, "screenBrightnessChanged") == 0) {
    /* (percent, display id, display label, priority, geometry) */
    show(o, "video-display-brightness", "Brightness", s1, i0, 100, now_ms);
  } else if (strcmp(member, "keyboardBrightnessChanged") == 0) {
    show(o, "input-keyboard-brightness", "Keyboard brightness", "", i0, 100,
         now_ms);
  } else if (strcmp(member, "kbdLayoutChanged") == 0) {
    show(o, "input-keyboard", "", s0, -1, 0, now_ms);
  } else if (strcmp(member, "virtualDesktopChanged") == 0) {
    show(o, "virtual-desktops", "", s0, -1, 0, now_ms);
  } else if (strcmp(member, "powerProfileChanged") == 0) {
    char text[128];
    snprintf(text, sizeof text, "Power profile: %s", s0);
    show(o, "speedometer", "", text, -1, 0, now_ms);
  } else if (strcmp(member, "powerManagementInhibitedChanged") == 0) {
    show(o, "system-suspend-inhibited", "",
         b0 ? "Sleep and screen locking blocked"
            : "Sleep and screen locking unblocked",
         -1, 0, now_ms);
  } else if (strcmp(member, "showText") == 0) {
    /* (icon, text) */
    show(o, s0, "", s1, -1, 0, now_ms);
  } else if (strcmp(member, "hide") == 0) {
    if (o->visible) {
      o->visible = 0;
      changed(o);
    }
  } else {
    for (size_t i = 0; i < sizeof TOGGLES / sizeof *TOGGLES; i++) {
      if (strcmp(member, TOGGLES[i][0]) == 0) {
        char text[128];
        snprintf(text, sizeof text, "%s %s", TOGGLES[i][2],
                 b0 ? "on" : "off");
        show(o, TOGGLES[i][1], "", text, -1, 0, now_ms);
        return 0;
      }
    }
    return -1;
  }
  return 0;
}

int ctui_wm_osd_tick(CTUI_WM_OSD *o, long now_ms) {
  if (o->visible && now_ms >= o->until_ms) {
    o->visible = 0;
    changed(o);
    return 1;
  }
  return 0;
}

long ctui_wm_osd_next_ms(const CTUI_WM_OSD *o, long now_ms) {
  if (!o->visible) {
    return -1;
  }
  return o->until_ms > now_ms ? o->until_ms - now_ms : 0;
}

void ctui_wm_osd_json(const CTUI_WM_OSD *o, CTUI_WM_BUF *out) {
  ctui_wm_buf_printf(out, "{\"osd\":{\"visible\":%s,\"icon\":",
                     o->visible ? "true" : "false");
  ctui_wm_json_quote(out, o->icon);
  ctui_wm_buf_add(out, ",\"label\":", 9);
  ctui_wm_json_quote(out, o->label);
  ctui_wm_buf_add(out, ",\"text\":", 8);
  ctui_wm_json_quote(out, o->text);
  ctui_wm_buf_printf(out, ",\"value\":%d,\"max\":%d,\"seq\":%u}}", o->value,
                     o->max, o->seq);
}

/* --- DBus: the service --- */

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static const char INTROSPECT_XML[] =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection "
    "1.0//EN\"\n \"http://www.freedesktop.org/standards/dbus/1.0/"
    "introspect.dtd\">\n"
    "<node>\n"
    " <interface name=\"org.kde.osdService\">\n"
    "  <method name=\"volumeChanged\"><arg type=\"i\" direction=\"in\"/>"
    "<arg type=\"i\" direction=\"in\"/></method>\n"
    "  <method name=\"microphoneVolumeChanged\"><arg type=\"i\" "
    "direction=\"in\"/></method>\n"
    "  <method name=\"mediaPlayerVolumeChanged\"><arg type=\"i\" "
    "direction=\"in\"/><arg type=\"s\" direction=\"in\"/><arg type=\"s\" "
    "direction=\"in\"/></method>\n"
    "  <method name=\"brightnessChanged\"><arg type=\"i\" "
    "direction=\"in\"/></method>\n"
    "  <method name=\"screenBrightnessChanged\"><arg type=\"i\" "
    "direction=\"in\"/><arg type=\"s\" direction=\"in\"/><arg type=\"s\" "
    "direction=\"in\"/><arg type=\"i\" direction=\"in\"/><arg "
    "type=\"(iiii)\" direction=\"in\"/></method>\n"
    "  <method name=\"keyboardBrightnessChanged\"><arg type=\"i\" "
    "direction=\"in\"/></method>\n"
    "  <method name=\"kbdLayoutChanged\"><arg type=\"s\" "
    "direction=\"in\"/></method>\n"
    "  <method name=\"virtualDesktopChanged\"><arg type=\"s\" "
    "direction=\"in\"/></method>\n"
    "  <method name=\"powerProfileChanged\"><arg type=\"s\" "
    "direction=\"in\"/></method>\n"
    "  <method name=\"showText\"><arg type=\"s\" direction=\"in\"/><arg "
    "type=\"s\" direction=\"in\"/></method>\n"
    "  <method name=\"hide\"/>\n"
    " </interface>\n"
    "</node>\n";

/* every argument by its type; anything else (the brightness geometry
 * struct) is skipped */
static int read_args(sd_bus_message *m, CTUI_WM_OSD_ARGS *a) {
  char type;
  const char *contents;
  int r;
  while ((r = sd_bus_message_peek_type(m, &type, &contents)) > 0) {
    if (type == 'i' && a->int_count < CTUI_WM_OSD_MAX_ARGS) {
      r = sd_bus_message_read_basic(m, 'i', &a->ints[a->int_count++]);
    } else if (type == 's' && a->str_count < CTUI_WM_OSD_MAX_ARGS) {
      r = sd_bus_message_read_basic(m, 's', &a->strs[a->str_count++]);
    } else if (type == 'b' && a->bool_count < CTUI_WM_OSD_MAX_ARGS) {
      r = sd_bus_message_read_basic(m, 'b', &a->bools[a->bool_count++]);
    } else {
      /* the whole complete type: "(iiii)", "as", "v", ... */
      char sig[128];
      if (type == SD_BUS_TYPE_STRUCT) {
        snprintf(sig, sizeof sig, "(%s)", contents);
      } else if (type == SD_BUS_TYPE_ARRAY) {
        snprintf(sig, sizeof sig, "a%s", contents);
      } else {
        snprintf(sig, sizeof sig, "%c", type);
      }
      r = sd_bus_message_skip(m, sig);
    }
    if (r < 0) {
      return r;
    }
  }
  return r;
}

/* sd-bus vtables can't overload a method name (volumeChanged is both (i)
 * and (ii)), so the path takes raw calls */
static int on_call(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_OSD *o = userdata;
  if (!sd_bus_message_is_method_call(m, NULL, NULL)) {
    return 0;
  }
  const char *iface = sd_bus_message_get_interface(m);
  const char *member = sd_bus_message_get_member(m);
  if (iface && strcmp(iface, "org.freedesktop.DBus.Introspectable") == 0 &&
      strcmp(member, "Introspect") == 0) {
    return sd_bus_reply_method_return(m, "s", INTROSPECT_XML);
  }
  if (iface && strcmp(iface, CTUI_WM_OSD_IFACE) != 0) {
    return 0; /* sd-bus answers UnknownInterface */
  }
  CTUI_WM_OSD_ARGS args = {0};
  int r = read_args(m, &args);
  if (r < 0) {
    return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS,
                                      "can't read arguments: %s",
                                      strerror(-r));
  }
  if (ctui_wm_osd_call(o, member, &args, mono_ms()) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:OSD] - unknown call %s\n", member);
    return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_UNKNOWN_METHOD,
                                      "unknown method %s", member);
  }
  return sd_bus_reply_method_return(m, "");
}

int ctui_wm_osd_bus(CTUI_WM_OSD *o, sd_bus *bus) {
  o->bus = bus;
  int r = sd_bus_add_object(bus, &o->slot, CTUI_WM_OSD_PATH, on_call, o);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:OSD] - can't join the bus: %s\n",
              strerror(-r));
    ctui_wm_osd_free(o);
    return -1;
  }
  return 0;
}

void ctui_wm_osd_free(CTUI_WM_OSD *o) {
  o->slot = sd_bus_slot_unref(o->slot);
  o->bus = NULL;
  o->visible = 0;
}
