/* clock_gettime() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/osd.h"

#include "json/json.h"

#include "ctui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define CTUI_WM_OSD_PATH "/org/kde/osdService"
#define CTUI_WM_OSD_IFACE "org.kde.osdService"

void ctui_wm_osd_init(CTUI_WM_OSD *osd) {
  *osd = (CTUI_WM_OSD){.value = -1, .timeout_ms = 1500};
}

static void changed(CTUI_WM_OSD *osd) {
  if (osd->changed) {
    osd->changed(osd->userdata);
  }
}

/* --- the state --- */

static void show(CTUI_WM_OSD *osd, const char *icon, const char *label,
                 const char *text, int value, int max, long now_ms) {
  snprintf(osd->icon, sizeof osd->icon, "%s", icon ? icon : "");
  snprintf(osd->label, sizeof osd->label, "%s", label ? label : "");
  snprintf(osd->text, sizeof osd->text, "%s", text ? text : "");
  osd->value = value;
  osd->max = max > 0 ? max : 100;
  osd->visible = 1;
  osd->until_ms = now_ms + osd->timeout_ms;
  osd->seq++;
  ctui_logf(E_DBG, "[CTUI_WM:OSD] - %s %s %d/%d \"%s\" @ tick %d\n", osd->icon,
            osd->label, value, osd->max, osd->text, ctui_tick_advance());
  changed(osd);
}

/* base's icon for percent, into icon (64 bytes) */
static const char *volume_icon(const char *base, int percent, char *icon) {
  snprintf(icon, 64, "%s-%s", base,
           percent <= 0   ? "muted"
           : percent < 34 ? "low"
           : percent < 67 ? "medium"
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

int ctui_wm_osd_call(CTUI_WM_OSD *osd, const char *member,
                     const CTUI_WM_OSD_ARGS *args, long now_ms) {
  int first_int = args->int_count > 0 ? args->ints[0] : 0;
  const char *first_str = args->str_count > 0 ? args->strs[0] : "";
  const char *second_str = args->str_count > 1 ? args->strs[1] : "";
  int b0 = args->bool_count > 0 ? args->bools[0] : 0;
  char icon[64];

  if (strcmp(member, "volumeChanged") == 0) {
    /* (percent) or (percent, maximum percent) -- max goes past 100 when
     * plasma-pa allows raising the volume above 100% */
    show(osd, volume_icon("audio-volume", first_int, icon), "Volume", "",
         first_int, args->int_count > 1 ? args->ints[1] : 100, now_ms);
  }

  else if (strcmp(member, "microphoneVolumeChanged") == 0) {
    show(osd, volume_icon("microphone-sensitivity", first_int, icon),
         "Microphone", "", first_int, 100, now_ms);
  }

  else if (strcmp(member, "mediaPlayerVolumeChanged") == 0) {
    /* (percent, player name, player icon) */
    show(osd,
         args->str_count > 1 && *second_str
             ? second_str
             : volume_icon("audio-volume", first_int, icon),
         *first_str ? first_str : "Player", "", first_int, 100, now_ms);
  }

  else if (strcmp(member, "brightnessChanged") == 0) {
    show(osd, "video-display-brightness", "Brightness", "", first_int, 100,
         now_ms);
  }

  else if (strcmp(member, "screenBrightnessChanged") == 0) {
    /* (percent, display id, display label, priority, geometry) */
    show(osd, "video-display-brightness", "Brightness", second_str, first_int,
         100, now_ms);
  }

  else if (strcmp(member, "keyboardBrightnessChanged") == 0) {
    show(osd, "input-keyboard-brightness", "Keyboard brightness", "", first_int,
         100, now_ms);
  }

  else if (strcmp(member, "kbdLayoutChanged") == 0) {
    show(osd, "input-keyboard", "", first_str, -1, 0, now_ms);
  }

  else if (strcmp(member, "virtualDesktopChanged") == 0) {
    show(osd, "virtual-desktops", "", first_str, -1, 0, now_ms);
  }

  else if (strcmp(member, "powerProfileChanged") == 0) {
    char text[128];
    snprintf(text, sizeof text, "Power profile: %s", first_str);
    show(osd, "speedometer", "", text, -1, 0, now_ms);
  }

  else if (strcmp(member, "powerManagementInhibitedChanged") == 0) {
    show(osd, "system-suspend-inhibited", "",
         b0 ? "Sleep and screen locking blocked"
            : "Sleep and screen locking unblocked",
         -1, 0, now_ms);
  }

  else if (strcmp(member, "showText") == 0) {
    /* (icon, text) */
    show(osd, first_str, "", second_str, -1, 0, now_ms);
  }

  else if (strcmp(member, "hide") == 0) {
    if (osd->visible) {
      osd->visible = 0;
      changed(osd);
    }
  }

  else {
    for (size_t i = 0; i < sizeof TOGGLES / sizeof *TOGGLES; i++) {
      if (strcmp(member, TOGGLES[i][0]) == 0) {
        char text[128];
        snprintf(text, sizeof text, "%s %s", TOGGLES[i][2], b0 ? "on" : "off");
        show(osd, TOGGLES[i][1], "", text, -1, 0, now_ms);

        return 0;
      }
    }

    return -1;
  }

  return 0;
}

int ctui_wm_osd_tick(CTUI_WM_OSD *osd, long now_ms) {
  if (osd->visible && now_ms >= osd->until_ms) {
    osd->visible = 0;
    changed(osd);
    return 1;
  }

  return 0;
}

long ctui_wm_osd_next_ms(const CTUI_WM_OSD *osd, long now_ms) {
  if (!osd->visible) {
    return -1;
  }

  return osd->until_ms > now_ms ? osd->until_ms - now_ms : 0;
}

void ctui_wm_osd_json(const CTUI_WM_OSD *osd, CTUI_BUF *out) {
  ctui_buf_printf(out, "{\"osd\":{\"visible\":%s,\"icon\":",
                  osd->visible ? "true" : "false");
  ctui_json_quote(out, osd->icon);
  ctui_buf_add(out, ",\"label\":", 9);
  ctui_json_quote(out, osd->label);
  ctui_buf_add(out, ",\"text\":", 8);
  ctui_json_quote(out, osd->text);
  ctui_buf_printf(out, ",\"value\":%d,\"max\":%d,\"seq\":%u}}", osd->value,
                  osd->max, osd->seq);
}

/* --- DBus: the service --- */

static long mono_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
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
static int read_args(sd_bus_message *msg, CTUI_WM_OSD_ARGS *args) {
  char type;
  const char *contents;
  int result;

  while ((result = sd_bus_message_peek_type(msg, &type, &contents)) > 0) {
    if (type == 'i' && args->int_count < CTUI_WM_OSD_MAX_ARGS) {
      result =
          sd_bus_message_read_basic(msg, 'i', &args->ints[args->int_count++]);
    }

    else if (type == 's' && args->str_count < CTUI_WM_OSD_MAX_ARGS) {
      result =
          sd_bus_message_read_basic(msg, 's', &args->strs[args->str_count++]);
    }

    else if (type == 'b' && args->bool_count < CTUI_WM_OSD_MAX_ARGS) {
      result =
          sd_bus_message_read_basic(msg, 'b', &args->bools[args->bool_count++]);
    }

    else {
      /* the whole complete type: "(iiii)", "as", "v", ... */
      char sig[128];
      if (type == SD_BUS_TYPE_STRUCT) {
        snprintf(sig, sizeof sig, "(%s)", contents);
      }

      else if (type == SD_BUS_TYPE_ARRAY) {
        snprintf(sig, sizeof sig, "a%s", contents);
      }

      else {
        snprintf(sig, sizeof sig, "%c", type);
      }

      result = sd_bus_message_skip(msg, sig);
    }

    if (result < 0) {
      return result;
    }
  }

  return result;
}

/* sd-bus vtables can't overload a method name (volumeChanged is both (i)
 * and (ii)), so the path takes raw calls */
static int on_call(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_OSD *osd = userdata;

  if (!sd_bus_message_is_method_call(msg, NULL, NULL)) {
    return 0;
  }

  const char *iface = sd_bus_message_get_interface(msg);
  const char *member = sd_bus_message_get_member(msg);

  if (iface && strcmp(iface, "org.freedesktop.DBus.Introspectable") == 0 &&
      strcmp(member, "Introspect") == 0) {
    return sd_bus_reply_method_return(msg, "s", INTROSPECT_XML);
  }

  if (iface && strcmp(iface, CTUI_WM_OSD_IFACE) != 0) {
    return 0; /* sd-bus answers UnknownInterface */
  }

  CTUI_WM_OSD_ARGS args = {0};
  int rc = read_args(msg, &args);

  if (rc < 0) {
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_INVALID_ARGS,
                                      "can't read arguments: %s",
                                      strerror(-rc));
  }

  if (ctui_wm_osd_call(osd, member, &args, mono_ms()) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:OSD] - unknown call %s\n", member);
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_UNKNOWN_METHOD,
                                      "unknown method %s", member);
  }

  return sd_bus_reply_method_return(msg, "");
}

int ctui_wm_osd_bus(CTUI_WM_OSD *osd, sd_bus *bus) {
  osd->bus = bus;
  int rc = sd_bus_add_object(bus, &osd->slot, CTUI_WM_OSD_PATH, on_call, osd);

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:OSD] - can't join the bus: %s\n", strerror(-rc));
    ctui_wm_osd_free(osd);
    return -1;
  }

  return 0;
}

void ctui_wm_osd_free(CTUI_WM_OSD *osd) {
  osd->slot = sd_bus_slot_unref(osd->slot);
  osd->bus = NULL;
  osd->visible = 0;
}
