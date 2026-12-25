/* ctui-settings' pages and their binding to the config: see settings.h */
#define _GNU_SOURCE /* strdup */
#include "settings.h"

#include "base/jsonedit.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- the pages --- */

/* libinput's words, as the river plugin reads them (plugins/river/input.c;
 * the tests check each is accepted there) */
static const char *const PROFILES[] = {"flat", "adaptive", NULL};
static const char *const SCROLL_METHODS[] = {"two_finger", "edge",
                                             "on_button_down", "none", NULL};
static const char *const BUTTON_MAPS[] = {"lrm", "lmr", NULL};
static const char *const DRAG_LOCKS[] = {"timeout", "sticky", NULL};
static const char *const CLICK_METHODS[] = {"clickfinger", "button_areas",
                                            "none", NULL};
static const char *const EVENTS[] = {"enabled", "disabled",
                                     "disabled_on_external_mouse", NULL};

#define KB(key) {"wm", "keyboard", key, NULL}
#define PT(key) {"wm", "pointer", key, NULL}
#define TP(key) {"wm", "touchpad", key, NULL}
#define IDLE(key) {"idle", key, NULL}

static const CTUI_WM_SETTING KEYBOARD[] = {
    {.kind = CTUI_WM_SET_HEADING, .label = "Keymap"},
    {.kind = CTUI_WM_SET_TEXT,
     .label = "Layout",
     .path = KB("layout"),
     .check = CTUI_WM_CHECK_XKB_LAYOUT,
     .dflt = "XKB_DEFAULT_LAYOUT, else us"},
    {.kind = CTUI_WM_SET_TEXT,
     .label = "Variant",
     .path = KB("variant"),
     .check = CTUI_WM_CHECK_XKB_VARIANT,
     .dflt = "each layout's own"},
    {.kind = CTUI_WM_SET_TEXT,
     .label = "Options",
     .path = KB("options"),
     .check = CTUI_WM_CHECK_XKB_OPTIONS,
     .dflt = "none"},
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_HEADING, .label = "Repeat"},
    {.kind = CTUI_WM_SET_NUMBER,
     .label = "Rate",
     .path = KB("repeat_rate"),
     .min = 5,
     .max = 100,
     .step = 5,
     .unset = 40,
     .unit = "/s",
     .dflt = "river's default"},
    {.kind = CTUI_WM_SET_NUMBER,
     .label = "Delay",
     .path = KB("repeat_delay"),
     .min = 100,
     .max = 1000,
     .step = 25,
     .unset = 400,
     .unit = " ms",
     .dflt = "river's default"},
};

/* shared by "pointer" and "touchpad": the libinput settings of both */
#define MOTION(PATH, DEFAULT)                                                  \
  {.kind = CTUI_WM_SET_WORD,                                                   \
   .label = "Acceleration",                                                    \
   .path = PATH("accel_profile"),                                              \
   .words = PROFILES,                                                          \
   .dflt = DEFAULT},                                                           \
      {.kind = CTUI_WM_SET_NUMBER,                                             \
       .label = "Speed",                                                       \
       .path = PATH("accel_speed"),                                            \
       .min = -100,                                                            \
       .max = 100,                                                             \
       .step = 5,                                                              \
       .div = 100,                                                             \
       .unset = 0,                                                             \
       .unit = "",                                                             \
       .dflt = DEFAULT},                                                       \
      {.kind = CTUI_WM_SET_NUMBER,                                             \
       .label = "Scroll speed",                                                \
       .path = PATH("scroll_factor"),                                          \
       .min = 10,                                                              \
       .max = 300,                                                             \
       .step = 10,                                                             \
       .div = 100,                                                             \
       .unset = 100,                                                           \
       .unit = "%",                                                            \
       .dflt = DEFAULT},                                                       \
  {                                                                            \
    .kind = CTUI_WM_SET_BOOL, .label = "Natural scrolling",                    \
    .path = PATH("natural_scroll"), .dflt = DEFAULT                            \
  }

static const CTUI_WM_SETTING POINTER[] = {
    {.kind = CTUI_WM_SET_HEADING, .label = "Motion"},
    MOTION(PT, "the device's"),
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_HEADING, .label = "Buttons"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Left-handed",
     .path = PT("left_handed"),
     .dflt = "the device's"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Middle click emulation",
     .path = PT("middle_emulation"),
     .dflt = "the device's"},
    {.kind = CTUI_WM_SET_WORD,
     .label = "Scroll method",
     .path = PT("scroll_method"),
     .words = SCROLL_METHODS,
     .dflt = "the device's"},
};

static const CTUI_WM_SETTING TOUCHPAD[] = {
    {.kind = CTUI_WM_SET_HEADING, .label = "Tapping"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Tap to click",
     .path = TP("tap"),
     .dflt = "as pointers"},
    {.kind = CTUI_WM_SET_WORD,
     .label = "Two / three fingers",
     .path = TP("tap_button_map"),
     .words = BUTTON_MAPS,
     .dflt = "as pointers (lrm: right, middle)"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Tap and drag",
     .path = TP("drag"),
     .dflt = "as pointers"},
    {.kind = CTUI_WM_SET_WORD,
     .label = "Drag lock",
     .path = TP("drag_lock"),
     .words = DRAG_LOCKS,
     .dflt = "as pointers"},
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_HEADING, .label = "Clicking and scrolling"},
    {.kind = CTUI_WM_SET_WORD,
     .label = "Click method",
     .path = TP("click_method"),
     .words = CLICK_METHODS,
     .dflt = "as pointers"},
    {.kind = CTUI_WM_SET_WORD,
     .label = "Scroll method",
     .path = TP("scroll_method"),
     .words = SCROLL_METHODS,
     .dflt = "as pointers"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Disable while typing",
     .path = TP("dwt"),
     .dflt = "as pointers"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "... while on the trackpoint",
     .path = TP("dwtp"),
     .dflt = "as pointers"},
    {.kind = CTUI_WM_SET_WORD,
     .label = "Touchpad on",
     .path = TP("events"),
     .words = EVENTS,
     .dflt = "as pointers"},
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_HEADING, .label = "Motion"},
    MOTION(TP, "as pointers"),
};

static const CTUI_WM_SETTING IDLE_PAGE[] = {
    {.kind = CTUI_WM_SET_SECTION,
     .label = "When idle",
     .path = {"idle"},
     .dflt = "off: nothing happens"},
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_NUMBER,
     .label = "Lock the screen after",
     .path = IDLE("lock"),
     .min = 0,
     .max = 120,
     .step = 1,
     .mul = 60,
     .unset = 5,
     .unit = " min",
     .zero = "never",
     .needs = 1},
    {.kind = CTUI_WM_SET_NUMBER,
     .label = "Screens off after",
     .path = IDLE("screen_off"),
     .min = 0,
     .max = 120,
     .step = 1,
     .mul = 60,
     .unset = 10,
     .unit = " min",
     .zero = "never",
     .needs = 1},
    {.kind = CTUI_WM_SET_NUMBER,
     .label = "Suspend after",
     .path = IDLE("suspend"),
     .min = 0,
     .max = 240,
     .step = 5,
     .mul = 60,
     .unset = 0,
     .unit = " min",
     .zero = "never",
     .needs = 1},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Lock before sleeping",
     .path = IDLE("lock_before_sleep"),
     .dflt = "on",
     .needs = 1},
};

/* the colour names ctui-wm's config takes (docs/config.md "Colors");
 * "default" is the choice's own first option */
static const char *const COLORS[] = {"black",  "red",   "green",
                                     "yellow", "blue",  "magenta",
                                     "cyan",   "white", NULL};

/* "wm" "frames": the lights (on), none (off), or 95's frame in the look */
static const char *const FRAMES[] = {"on", "off", "look", NULL};

#define WM(key) {"wm", key, NULL}

static const CTUI_WM_SETTING WM_PAGE[] = {
    {.kind = CTUI_WM_SET_HEADING, .label = "Windows"},
    {.kind = CTUI_WM_SET_WORD,
     .label = "Title bars",
     .path = WM("frames"),
     .words = FRAMES,
     .bools = 1,
     .dflt = "on, for windows that draw none (look: in the look's style)"},
    {.kind = CTUI_WM_SET_NUMBER,
     .label = "Border",
     .path = WM("border"),
     .min = 0,
     .max = 12,
     .step = 1,
     .unset = 2,
     .unit = " px",
     .zero = "none"},
    {.kind = CTUI_WM_SET_NUMBER,
     .label = "Gap around windows",
     .path = WM("padding"),
     .min = 0,
     .max = 48,
     .step = 1,
     .unset = 0,
     .unit = " px",
     .zero = "none"},
    {.kind = CTUI_WM_SET_TEXT,
     .label = "Focused window",
     .path = WM("active"),
     .check = CTUI_WM_CHECK_RGB,
     .dflt = "#88c0d0"},
    {.kind = CTUI_WM_SET_TEXT,
     .label = "Other windows",
     .path = WM("inactive"),
     .check = CTUI_WM_CHECK_RGB,
     .dflt = "#3b4252"},
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_HEADING, .label = "Mouse and switcher"},
    {.kind = CTUI_WM_SET_TEXT,
     .label = "Super+middle drag opens",
     .path = WM("sweep"),
     .dflt = "kitty, in the box you drag"},
    {.kind = CTUI_WM_SET_NUMBER,
     .label = "Alt+Tab list after",
     .path = {"wm", "switcher", "delay", NULL},
     .min = 0,
     .max = 1000,
     .step = 20,
     .unset = 120,
     .unit = " ms",
     .zero = "at once"},
};

#define ON(key, title, what)                                                   \
  {.kind = CTUI_WM_SET_SECTION, .label = title, .path = {key}, .dflt = what}

static const CTUI_WM_SETTING SERVICES[] = {
    {.kind = CTUI_WM_SET_HEADING, .label = "For the widgets and popups"},
    ON("notifications", "Notifications", "off: another server's popups"),
    ON("tray", "System tray", "off: no tray icons"),
    ON("media", "Media players", "off"),
    ON("volume", "Volume", "off"),
    ON("network", "Network", "off"),
    ON("battery", "Battery and power", "off"),
    ON("bluetooth", "Bluetooth", "off"),
    ON("devices", "Drives", "off"),
    ON("vpn", "VPN (Mullvad, WireGuard)", "off"),
    ON("mouse", "Logitech mice (DPI, rate)", "off"),
    ON("clipboard", "Clipboard history", "off: no Super+V"),
    ON("launcher", "Launcher", "off: no launcher popup"),
    ON("osd", "On-screen display", "off: no volume popup"),
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_HEADING, .label = "Files"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "File manager",
     .path = {"files", "manager", NULL},
     .dflt = "off: \"show in folder\" opens another"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "File chooser",
     .path = {"files", "chooser", NULL},
     .dflt = "off (portals.conf too)"},
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_HEADING, .label = "Agents: questions services ask"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Network passwords",
     .path = {"agents", "network", NULL},
     .dflt = "off: KDE's plasma-nm"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Bluetooth pairing",
     .path = {"agents", "bluetooth", NULL},
     .dflt = "off: KDE's bluedevil"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Admin passwords (polkit)",
     .path = {"agents", "polkit", NULL},
     .dflt = "off: KDE's agent"},
};

#define WHERE(key, title)                                                      \
  {.kind = CTUI_WM_SET_SCREEN,                                                 \
   .label = title,                                                             \
   .path = {key, "screen", NULL},                                              \
   .dflt = "a screen with a zone running",                                     \
   .inside = 1}

static const CTUI_WM_SETTING POPUPS[] = {
    {.kind = CTUI_WM_SET_HEADING, .label = "The frame around every popup"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Frame",
     .path = {"popups", "border", NULL},
     .dflt = "on"},
    {.kind = CTUI_WM_SET_TEXT,
     .label = "Its colour",
     .path = {"popups", "color", NULL},
     .check = CTUI_WM_CHECK_RGB,
     .dflt = "the kitty's color8"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "Rounded corners",
     .path = {"popups", "rounded", NULL},
     .dflt = "off"},
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_HEADING, .label = "Where they show"},
    WHERE("notifications", "Notifications"),
    WHERE("launcher", "Launcher"),
    WHERE("clipboard", "Clipboard"),
    WHERE("osd", "On-screen display"),
    WHERE("agents", "Password prompts"),
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_HEADING, .label = "How long"},
    {.kind = CTUI_WM_SET_NUMBER,
     .label = "Notifications stay",
     .path = {"notifications", "timeout", NULL},
     .min = 0,
     .max = 60,
     .step = 1,
     .mul = 1000,
     .unset = 5,
     .unit = " s",
     .zero = "until dismissed",
     .dflt = "unless the app says",
     .inside = 1},
    {.kind = CTUI_WM_SET_NUMBER,
     .label = "On-screen display stays",
     .path = {"osd", "timeout", NULL},
     .min = 100,
     .max = 5000,
     .step = 100,
     .unset = 1500,
     .unit = " ms",
     .inside = 1},
};

#define APPCOL(key, title, default_word)                                       \
  {.kind = CTUI_WM_SET_WORD,                                                   \
   .label = title,                                                             \
   .path = {"apps", key, NULL},                                                \
   .words = COLORS,                                                            \
   .dflt = default_word}

static const CTUI_WM_SETTING APP_COLORS[] = {
    {.kind = CTUI_WM_SET_HEADING,
     .label = "Files, Settings, Virtual Machines (the kitty theme's colours)"},
    APPCOL("fg", "Text", "the terminal's"),
    APPCOL("bg", "Background", "the terminal's"),
    APPCOL("dim_fg", "Hints, frames", "blue"),
    APPCOL("title_fg", "Titles, headings", "cyan"),
    APPCOL("sel_fg", "Selection text", "black"),
    APPCOL("sel_bg", "Selection", "cyan"),
    APPCOL("mark_fg", "Marked", "yellow"),
    APPCOL("error_fg", "Errors", "red"),
    {.kind = CTUI_WM_SET_HEADING, .label = ""},
    {.kind = CTUI_WM_SET_HEADING,
     .label = "Driven from outside (tests, scripts)"},
    {.kind = CTUI_WM_SET_BOOL,
     .label = "ui/ nodes",
     .path = {"apps", "ui_nodes", NULL},
     .dflt = "off"},
};

#define PAGE(group, name, about, rows)                                         \
  {group, name, about, rows, sizeof rows / sizeof *rows, CTUI_WM_SET_ROWS}
#define LIST(group, name, about, kind) {group, name, about, NULL, 0, kind}

const CTUI_WM_SETTINGS_PAGE ctui_wm_settings_pages[] = {
    PAGE("Devices", "Keyboard",
         "Every keyboard's keymap and key repeat (river).", KEYBOARD),
    PAGE("Devices", "Mouse & pointer",
         "Every pointer, touchpads too unless set there.", POINTER),
    PAGE("Devices", "Touchpad", "Touchpads, over the pointer settings.",
         TOUCHPAD),
    LIST("Devices", "Mouse hardware",
         "Logitech mice: DPI, report rate, lift-off (ctui-wm's \"mouse\", "
         "HID++).",
         CTUI_WM_SET_MOUSE),
    LIST("Devices", "Displays",
         "The monitors: mode, scale, position, rotation. Tried first, kept "
         "only once you say so.",
         CTUI_WM_SET_DISPLAYS),
    LIST("Devices", "Sound",
         "Outputs, inputs and the apps playing (ctui-wm's \"volume\").",
         CTUI_WM_SET_SOUND),
    LIST("Connections", "Network",
         "Wired and Wi-Fi (ctui-wm's \"network\"; more: o, nmtui).",
         CTUI_WM_SET_NETWORK),
    LIST("Connections", "Bluetooth",
         "The adapter and its devices (ctui-wm's \"bluetooth\").",
         CTUI_WM_SET_BLUETOOTH),
    LIST("Desktop", "Appearance",
         "Dark or light, themes, cursor, fonts: for the apps (GTK, "
         "portal) and river's pointer.",
         CTUI_WM_SET_LOOK),
    PAGE("Desktop", "Window manager",
         "Windows under river: frames, borders, gaps.", WM_PAGE),
    PAGE("Desktop", "Services",
         "What ctui-wm does for the desktop. Off takes a section's settings "
         "along.",
         SERVICES),
    LIST("Desktop", "Zones",
         "Every screen's zones and the widgets in them. Where they are: l, "
         "the layout editor.",
         CTUI_WM_SET_ZONES),
    LIST("Desktop", "Keys",
         "The window manager's key bindings: its own, and yours over them.",
         CTUI_WM_SET_KEYS),
    LIST("Desktop", "Window rules",
         "Per app: a frame, floating, a zone, a monitor. The first rule "
         "saying a thing wins.",
         CTUI_WM_SET_RULES),
    PAGE("Desktop", "Popups", "Their frame, where they show, how long.",
         POPUPS),
    PAGE("Desktop", "App colours",
         "ctui-wm's own apps; each reads them when it starts.", APP_COLORS),
    LIST("System", "Power",
         "Power profile, sleep, brightness, batteries (ctui-wm's "
         "\"battery\").",
         CTUI_WM_SET_POWER),
    PAGE("System", "Idle & lock",
         "What an idle session does (off KDE: powerdevil's job there).",
         IDLE_PAGE),
    LIST("System", "Default apps",
         "What opens links, folders, text, pictures, ... (mimeapps.list).",
         CTUI_WM_SET_DEFAULTS),
    LIST("System", "Autostart",
         "What starts with the session (XDG autostart entries).",
         CTUI_WM_SET_AUTOSTART),
    LIST("System", "Date & time",
         "The time zone and network time (systemd's timedated).",
         CTUI_WM_SET_TIME),
};
const int ctui_wm_settings_page_count =
    sizeof ctui_wm_settings_pages / sizeof *ctui_wm_settings_pages;

/* --- the binding --- */

static const char *const BOOLS[] = {"default", "on", "off"};

/* a WORD row's options: "default", then the words; one list per words
 * list (a page's rows share them) */
#define MAX_WORD_LISTS CTUI_WM_SET_WORD_LISTS
#define MAX_WORDS CTUI_WM_SET_WORDS

static const char *const *word_options(CTUI_WM_SETTINGS_CHOICES *choices,
                                       const char *const *words, int *count) {
  const char *const **keys = choices->keys;
  const char *(*lists)[MAX_WORDS + 1] = choices->lists;
  int *counts = choices->counts;
  int i = 0;

  while (i < MAX_WORD_LISTS && keys[i] && keys[i] != words) {
    i++;
  }

  if (i == MAX_WORD_LISTS) {
    *count = 1;
    return BOOLS;
  }

  if (!keys[i]) {
    keys[i] = words;
    lists[i][0] = "default";
    int total = 0;

    while (words[total] && total < MAX_WORDS) {
      lists[i][total + 1] = words[total];
      total++;
    }

    counts[i] = total + 1;
  }

  *count = counts[i];
  return lists[i];
}

/* the SCREEN rows' options: "default", then the config's screens */
#define MAX_SCREENS CTUI_WM_SET_SCREENS

void ctui_wm_settings_screens(CTUI_WM_SETTINGS_CHOICES *choices,
                              const CTUI_JSON *doc) {
  const CTUI_JSON *screen = ctui_json_get(doc, "screens");
  choices->screens[0] = "default";
  choices->screen_count = 1;

  for (int i = 0; screen && screen->type == CTUI_JSON_OBJECT &&
                  i < screen->count && choices->screen_count <= MAX_SCREENS;
       i++) {
    char *screen_name = choices->screen_names[choices->screen_count - 1];
    snprintf(screen_name, sizeof choices->screen_names[0], "%s",
             screen->keys[i]);
    choices->screens[choices->screen_count++] = screen_name;
  }
}

static int mul_of(const CTUI_WM_SETTING *setting) {
  return setting->mul ? setting->mul : 1;
}
static int div_of(const CTUI_WM_SETTING *setting) {
  return setting->div ? setting->div : 1;
}

void ctui_wm_settings_rows(CTUI_WM_SETTINGS_CHOICES *choices,
                           const CTUI_WM_SETTING *setting, int count,
                           CTUI_FORM_ROW *rows, CTUI_ENTRY *entries,
                           char (*texts)[CTUI_WM_SET_TEXT_CAP]) {
  for (int i = 0; i < count; i++) {
    CTUI_FORM_ROW *row = &rows[i];
    *row = (CTUI_FORM_ROW){.label = setting[i].label};

    switch (setting[i].kind) {
    case CTUI_WM_SET_HEADING:
      row->kind = CTUI_FORM_HEADING;
      break;
    case CTUI_WM_SET_TEXT:
      row->kind = CTUI_FORM_ENTRY;
      texts[i][0] = '\0';
      entries[i] = (CTUI_ENTRY){.buf = texts[i],
                                .cap = CTUI_WM_SET_TEXT_CAP,
                                .placeholder = "(default)"};
      row->entry = &entries[i];
      break;
    case CTUI_WM_SET_NUMBER:
      row->kind = CTUI_FORM_SLIDER;
      row->min = setting[i].min;
      row->max = setting[i].max;
      row->step = setting[i].step;
      row->value = setting[i].unset;
      break;
    case CTUI_WM_SET_BOOL:
      row->kind = CTUI_FORM_CHOICE;
      row->options = BOOLS;
      row->option_count = 3;
      break;
    case CTUI_WM_SET_WORD:
      row->kind = CTUI_FORM_CHOICE;
      row->options =
          word_options(choices, setting[i].words, &row->option_count);
      break;
    case CTUI_WM_SET_SECTION:
      row->kind = CTUI_FORM_TOGGLE;
      break;
    case CTUI_WM_SET_SCREEN:
      row->kind = CTUI_FORM_CHOICE;
      if (!choices->screen_count) {
        /* no screens() yet: "default" alone */
        choices->screens[0] = "default";
        choices->screen_count = 1;
      }

      row->options = choices->screens;
      row->option_count = choices->screen_count;
      break;
    }
  }
}

static const CTUI_JSON *lookup(const CTUI_JSON *doc,
                               const CTUI_WM_SETTING *setting) {
  const CTUI_JSON *value = doc;
  for (int i = 0; value && setting->path[i]; i++) {
    value = ctui_json_get(value, setting->path[i]);
  }

  return setting->path[0] ? value : NULL;
}

int ctui_wm_settings_there(const CTUI_JSON *doc,
                           const CTUI_WM_SETTING *setting) {
  if (!setting->inside) {
    return 1;
  }

  const CTUI_JSON *value = doc;
  for (int i = 0; value && setting->path[i] && setting->path[i + 1]; i++) {
    value = ctui_json_get(value, setting->path[i]);
  }

  return value && value->type == CTUI_JSON_OBJECT;
}

int ctui_wm_settings_members(const CTUI_JSON *doc,
                             const CTUI_WM_SETTING *setting) {
  const CTUI_JSON *value = lookup(doc, setting);
  return value && value->type == CTUI_JSON_OBJECT ? value->count : 0;
}

int ctui_wm_settings_check(const CTUI_WM_SETTING *setting, const char *text,
                           char *out, size_t cap) {
  out[0] = '\0';
  if (setting->check != CTUI_WM_CHECK_RGB || !text[0]) {
    return 0;
  }

  int ok = text[0] == '#' && strlen(text) == 7;
  for (int i = 1; ok && i < 7; i++) {
    ok = strchr("0123456789abcdefABCDEF", text[i]) != NULL;
  }

  if (!ok) {
    snprintf(out, cap, "a colour is #rrggbb (#5e81ac)");
    return -1;
  }

  return 0;
}

void ctui_wm_settings_show(const CTUI_JSON *doc, const CTUI_WM_SETTING *setting,
                           CTUI_FORM_ROW *row) {
  const CTUI_JSON *value = lookup(doc, setting);
  switch (setting->kind) {
  case CTUI_WM_SET_HEADING:
    break;
  case CTUI_WM_SET_TEXT:
    ctui_entry_set(row->entry, ctui_json_str(value, ""));
    break;
  case CTUI_WM_SET_NUMBER: {
    if (!value || value->type != CTUI_JSON_NUMBER) {
      row->value = setting->unset;
      break;
    }

    double at = round(value->number * div_of(setting) / mul_of(setting));
    row->value = at < setting->min   ? setting->min
                 : at > setting->max ? setting->max
                                     : (int)at;
    break;
  }

  case CTUI_WM_SET_BOOL:
    row->value = !value || value->type != CTUI_JSON_BOOL ? 0
                 : value->boolean                        ? 1
                                                         : 2;
    break;
  case CTUI_WM_SET_WORD:
  case CTUI_WM_SET_SCREEN: {
    const char *word = ctui_json_str(value, "");
    if (setting->bools && value && value->type == CTUI_JSON_BOOL) {
      word = value->boolean ? "on" : "off";
    }

    row->value = 0;
    for (int i = 1; i < row->option_count; i++) {
      if (strcmp(word, row->options[i]) == 0) {
        row->value = i;
      }
    }

    break;
  }

  case CTUI_WM_SET_SECTION:
    row->value = value && value->type == CTUI_JSON_OBJECT;
    break;
  }
}

int ctui_wm_settings_value(const CTUI_WM_SETTING *setting,
                           const CTUI_FORM_ROW *row, CTUI_JSON *out) {
  *out = (CTUI_JSON){0};
  switch (setting->kind) {
  case CTUI_WM_SET_HEADING:
    return 0;
  case CTUI_WM_SET_TEXT:
    if (!row->entry->buf[0]) {
      return 0;
    }

    *out = (CTUI_JSON){.type = CTUI_JSON_STRING, .string = row->entry->buf};
    return 1;
  case CTUI_WM_SET_NUMBER:
    if (row->value == setting->unset) {
      return 0;
    }

    *out = (CTUI_JSON){.type = CTUI_JSON_NUMBER,
                       .number = (double)row->value * mul_of(setting) /
                                 div_of(setting)};
    return 1;
  case CTUI_WM_SET_BOOL:
    if (row->value == 0) {
      return 0;
    }

    *out = (CTUI_JSON){.type = CTUI_JSON_BOOL, .boolean = row->value == 1};
    return 1;
  case CTUI_WM_SET_WORD:
  case CTUI_WM_SET_SCREEN:
    if (row->value <= 0 || row->value >= row->option_count) {
      return 0;
    }

    if (setting->bools && (strcmp(row->options[row->value], "on") == 0 ||
                           strcmp(row->options[row->value], "off") == 0)) {
      *out = (CTUI_JSON){.type = CTUI_JSON_BOOL,
                         .boolean = row->options[row->value][1] == 'n'};
      return 1;
    }

    *out = (CTUI_JSON){.type = CTUI_JSON_STRING,
                       .string = (char *)row->options[row->value]};
    return 1;
  case CTUI_WM_SET_SECTION:
    if (!row->value) {
      return 0;
    }

    *out = (CTUI_JSON){.type = CTUI_JSON_OBJECT};
    return 1;
  }

  return 0;
}

char *ctui_wm_settings_write(const char *text, const CTUI_WM_SETTING *setting,
                             const CTUI_FORM_ROW *rows,
                             const unsigned char *dirty, int row_count,
                             char *err, size_t err_cap) {
  char *cur = strdup(text);
  for (int i = 0; cur && i < row_count; i++) {
    if (!dirty[i] || !setting[i].path[0] ||
        (setting[i].needs > 0 && !rows[setting[i].needs - 1].value)) {
      continue; /* a row of a section that's off: it went with it */
    }

    if (setting[i].inside) {
      /* never the service switched on by its "screen" */
      CTUI_JSON *doc = ctui_json_parse(cur, NULL, 0);
      int there = ctui_wm_settings_there(doc, &setting[i]);

      ctui_json_free(doc);
      if (!there) {
        continue;
      }
    }

    CTUI_JSON value;
    char *next;

    if (ctui_wm_settings_value(&setting[i], &rows[i], &value)) {
      if (setting[i].kind == CTUI_WM_SET_SECTION) {
        /* on: kept as it is when it's there already */
        CTUI_JSON *doc = ctui_json_parse(cur, NULL, 0);
        const CTUI_JSON *had = doc ? lookup(doc, &setting[i]) : NULL;
        int there = had && had->type == CTUI_JSON_OBJECT;

        ctui_json_free(doc);
        if (there) {
          continue;
        }
      }

      next = ctui_wm_jsonedit_set(cur, setting[i].path, &value, err, err_cap);
    }

    else {
      next = ctui_wm_jsonedit_remove(cur, setting[i].path, err, err_cap);
    }

    free(cur);
    cur = next;
  }

  return cur;
}

void ctui_wm_settings_hint(const CTUI_WM_SETTING *setting,
                           const CTUI_FORM_ROW *row, char *out, size_t cap) {
  out[0] = '\0';
  switch (setting->kind) {
  case CTUI_WM_SET_NUMBER: {
    /* the slider shows the number: its unit, and whether it's unset */
    const char *base = row->value == 0 && setting->zero ? setting->zero
                       : setting->unit
                           ? setting->unit + strspn(setting->unit, " ")
                           : "";
    if (row->value == setting->unset) {
      snprintf(out, cap, "%s%s%s", base, *base ? " · " : "",
               setting->dflt ? setting->dflt : "default");
    }

    else {
      snprintf(out, cap, "%s", base);
    }

    break;
  }

  case CTUI_WM_SET_BOOL:
  case CTUI_WM_SET_WORD:
  case CTUI_WM_SET_SCREEN:
    if (row->value == 0 && setting->dflt) {
      snprintf(out, cap, "%s", setting->dflt);
    }

    break;
  case CTUI_WM_SET_SECTION:
  case CTUI_WM_SET_TEXT:
    if (setting->dflt &&
        (setting->kind == CTUI_WM_SET_SECTION ? !row->value
                                              : !row->entry->buf[0])) {
      snprintf(out, cap, "%s", setting->dflt);
    }

    break;
  case CTUI_WM_SET_HEADING:
    break;
  }
}
