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
#define MOTION(P, D)                                                           \
  {.kind = CTUI_WM_SET_WORD,                                                   \
   .label = "Acceleration",                                                    \
   .path = P("accel_profile"),                                                 \
   .words = PROFILES,                                                          \
   .dflt = D},                                                                 \
      {.kind = CTUI_WM_SET_NUMBER,                                             \
       .label = "Speed",                                                       \
       .path = P("accel_speed"),                                               \
       .min = -100,                                                            \
       .max = 100,                                                             \
       .step = 5,                                                              \
       .div = 100,                                                             \
       .unset = 0,                                                             \
       .unit = "",                                                             \
       .dflt = D},                                                             \
      {.kind = CTUI_WM_SET_NUMBER,                                             \
       .label = "Scroll speed",                                                \
       .path = P("scroll_factor"),                                             \
       .min = 10,                                                              \
       .max = 300,                                                             \
       .step = 10,                                                             \
       .div = 100,                                                             \
       .unset = 100,                                                           \
       .unit = "%",                                                            \
       .dflt = D},                                                             \
  {                                                                            \
    .kind = CTUI_WM_SET_BOOL, .label = "Natural scrolling",                    \
    .path = P("natural_scroll"), .dflt = D                                     \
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

#define ON(key, l, what)                                                       \
  {.kind = CTUI_WM_SET_SECTION, .label = l, .path = {key}, .dflt = what}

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

#define WHERE(key, l)                                                          \
  {.kind = CTUI_WM_SET_SCREEN,                                                 \
   .label = l,                                                                 \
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

#define APPCOL(key, l, d)                                                      \
  {.kind = CTUI_WM_SET_WORD,                                                   \
   .label = l,                                                                 \
   .path = {"apps", key, NULL},                                                \
   .words = COLORS,                                                            \
   .dflt = d}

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

#define PAGE(g, t, a, s) {g, t, a, s, sizeof s / sizeof *s, CTUI_WM_SET_ROWS}
#define LIST(g, t, a, kind) {g, t, a, NULL, 0, kind}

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

static const char *const *word_options(CTUI_WM_SETTINGS_CHOICES *c,
                                       const char *const *words, int *count) {
  const char *const **keys = c->keys;
  const char *(*lists)[MAX_WORDS + 1] = c->lists;
  int *counts = c->counts;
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
    int n = 0;
    while (words[n] && n < MAX_WORDS) {
      lists[i][n + 1] = words[n];
      n++;
    }
    counts[i] = n + 1;
  }
  *count = counts[i];
  return lists[i];
}

/* the SCREEN rows' options: "default", then the config's screens */
#define MAX_SCREENS CTUI_WM_SET_SCREENS

void ctui_wm_settings_screens(CTUI_WM_SETTINGS_CHOICES *c,
                              const CTUI_JSON *doc) {
  const CTUI_JSON *sc = ctui_json_get(doc, "screens");
  c->screens[0] = "default";
  c->screen_count = 1;
  for (int i = 0; sc && sc->type == CTUI_JSON_OBJECT && i < sc->count &&
                  c->screen_count <= MAX_SCREENS;
       i++) {
    char *n = c->screen_names[c->screen_count - 1];
    snprintf(n, sizeof c->screen_names[0], "%s", sc->keys[i]);
    c->screens[c->screen_count++] = n;
  }
}

static int mul_of(const CTUI_WM_SETTING *s) { return s->mul ? s->mul : 1; }
static int div_of(const CTUI_WM_SETTING *s) { return s->div ? s->div : 1; }

void ctui_wm_settings_rows(CTUI_WM_SETTINGS_CHOICES *c,
                           const CTUI_WM_SETTING *s, int n, CTUI_FORM_ROW *rows,
                           CTUI_ENTRY *entries,
                           char (*texts)[CTUI_WM_SET_TEXT_CAP]) {
  for (int i = 0; i < n; i++) {
    CTUI_FORM_ROW *r = &rows[i];
    *r = (CTUI_FORM_ROW){.label = s[i].label};
    switch (s[i].kind) {
    case CTUI_WM_SET_HEADING:
      r->kind = CTUI_FORM_HEADING;
      break;
    case CTUI_WM_SET_TEXT:
      r->kind = CTUI_FORM_ENTRY;
      texts[i][0] = '\0';
      entries[i] = (CTUI_ENTRY){.buf = texts[i],
                                .cap = CTUI_WM_SET_TEXT_CAP,
                                .placeholder = "(default)"};
      r->entry = &entries[i];
      break;
    case CTUI_WM_SET_NUMBER:
      r->kind = CTUI_FORM_SLIDER;
      r->min = s[i].min;
      r->max = s[i].max;
      r->step = s[i].step;
      r->value = s[i].unset;
      break;
    case CTUI_WM_SET_BOOL:
      r->kind = CTUI_FORM_CHOICE;
      r->options = BOOLS;
      r->option_count = 3;
      break;
    case CTUI_WM_SET_WORD:
      r->kind = CTUI_FORM_CHOICE;
      r->options = word_options(c, s[i].words, &r->option_count);
      break;
    case CTUI_WM_SET_SECTION:
      r->kind = CTUI_FORM_TOGGLE;
      break;
    case CTUI_WM_SET_SCREEN:
      r->kind = CTUI_FORM_CHOICE;
      if (!c->screen_count) { /* no screens() yet: "default" alone */
        c->screens[0] = "default";
        c->screen_count = 1;
      }
      r->options = c->screens;
      r->option_count = c->screen_count;
      break;
    }
  }
}

static const CTUI_JSON *lookup(const CTUI_JSON *doc, const CTUI_WM_SETTING *s) {
  const CTUI_JSON *v = doc;
  for (int i = 0; v && s->path[i]; i++) {
    v = ctui_json_get(v, s->path[i]);
  }
  return s->path[0] ? v : NULL;
}

int ctui_wm_settings_there(const CTUI_JSON *doc, const CTUI_WM_SETTING *s) {
  if (!s->inside) {
    return 1;
  }
  const CTUI_JSON *v = doc;
  for (int i = 0; v && s->path[i] && s->path[i + 1]; i++) {
    v = ctui_json_get(v, s->path[i]);
  }
  return v && v->type == CTUI_JSON_OBJECT;
}

int ctui_wm_settings_members(const CTUI_JSON *doc, const CTUI_WM_SETTING *s) {
  const CTUI_JSON *v = lookup(doc, s);
  return v && v->type == CTUI_JSON_OBJECT ? v->count : 0;
}

int ctui_wm_settings_check(const CTUI_WM_SETTING *s, const char *text,
                           char *out, size_t cap) {
  out[0] = '\0';
  if (s->check != CTUI_WM_CHECK_RGB || !text[0]) {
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

void ctui_wm_settings_show(const CTUI_JSON *doc, const CTUI_WM_SETTING *s,
                           CTUI_FORM_ROW *row) {
  const CTUI_JSON *v = lookup(doc, s);
  switch (s->kind) {
  case CTUI_WM_SET_HEADING:
    break;
  case CTUI_WM_SET_TEXT:
    ctui_entry_set(row->entry, ctui_json_str(v, ""));
    break;
  case CTUI_WM_SET_NUMBER: {
    if (!v || v->type != CTUI_JSON_NUMBER) {
      row->value = s->unset;
      break;
    }
    double at = round(v->number * div_of(s) / mul_of(s));
    row->value = at < s->min ? s->min : at > s->max ? s->max : (int)at;
    break;
  }
  case CTUI_WM_SET_BOOL:
    row->value = !v || v->type != CTUI_JSON_BOOL ? 0 : v->boolean ? 1 : 2;
    break;
  case CTUI_WM_SET_WORD:
  case CTUI_WM_SET_SCREEN: {
    const char *word = ctui_json_str(v, "");
    if (s->bools && v && v->type == CTUI_JSON_BOOL) {
      word = v->boolean ? "on" : "off";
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
    row->value = v && v->type == CTUI_JSON_OBJECT;
    break;
  }
}

int ctui_wm_settings_value(const CTUI_WM_SETTING *s, const CTUI_FORM_ROW *row,
                           CTUI_JSON *out) {
  *out = (CTUI_JSON){0};
  switch (s->kind) {
  case CTUI_WM_SET_HEADING:
    return 0;
  case CTUI_WM_SET_TEXT:
    if (!row->entry->buf[0]) {
      return 0;
    }
    *out = (CTUI_JSON){.type = CTUI_JSON_STRING, .string = row->entry->buf};
    return 1;
  case CTUI_WM_SET_NUMBER:
    if (row->value == s->unset) {
      return 0;
    }
    *out = (CTUI_JSON){.type = CTUI_JSON_NUMBER,
                       .number = (double)row->value * mul_of(s) / div_of(s)};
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
    if (s->bools && (strcmp(row->options[row->value], "on") == 0 ||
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

char *ctui_wm_settings_write(const char *text, const CTUI_WM_SETTING *s,
                             const CTUI_FORM_ROW *rows,
                             const unsigned char *dirty, int n, char *err,
                             size_t err_cap) {
  char *cur = strdup(text);
  for (int i = 0; cur && i < n; i++) {
    if (!dirty[i] || !s[i].path[0] ||
        (s[i].needs > 0 && !rows[s[i].needs - 1].value)) {
      continue; /* a row of a section that's off: it went with it */
    }
    if (s[i].inside) {
      /* never the service switched on by its "screen" */
      CTUI_JSON *doc = ctui_json_parse(cur, NULL, 0);
      int there = ctui_wm_settings_there(doc, &s[i]);
      ctui_json_free(doc);
      if (!there) {
        continue;
      }
    }
    CTUI_JSON v;
    char *next;
    if (ctui_wm_settings_value(&s[i], &rows[i], &v)) {
      if (s[i].kind == CTUI_WM_SET_SECTION) {
        /* on: kept as it is when it's there already */
        CTUI_JSON *doc = ctui_json_parse(cur, NULL, 0);
        const CTUI_JSON *had = doc ? lookup(doc, &s[i]) : NULL;
        int there = had && had->type == CTUI_JSON_OBJECT;
        ctui_json_free(doc);
        if (there) {
          continue;
        }
      }
      next = ctui_wm_jsonedit_set(cur, s[i].path, &v, err, err_cap);
    } else {
      next = ctui_wm_jsonedit_remove(cur, s[i].path, err, err_cap);
    }
    free(cur);
    cur = next;
  }
  return cur;
}

void ctui_wm_settings_hint(const CTUI_WM_SETTING *s, const CTUI_FORM_ROW *row,
                           char *out, size_t cap) {
  out[0] = '\0';
  switch (s->kind) {
  case CTUI_WM_SET_NUMBER: {
    /* the slider shows the number: its unit, and whether it's unset */
    const char *base = row->value == 0 && s->zero ? s->zero
                       : s->unit ? s->unit + strspn(s->unit, " ")
                                 : "";
    if (row->value == s->unset) {
      snprintf(out, cap, "%s%s%s", base, *base ? " · " : "",
               s->dflt ? s->dflt : "default");
    } else {
      snprintf(out, cap, "%s", base);
    }
    break;
  }
  case CTUI_WM_SET_BOOL:
  case CTUI_WM_SET_WORD:
  case CTUI_WM_SET_SCREEN:
    if (row->value == 0 && s->dflt) {
      snprintf(out, cap, "%s", s->dflt);
    }
    break;
  case CTUI_WM_SET_SECTION:
  case CTUI_WM_SET_TEXT:
    if (s->dflt &&
        (s->kind == CTUI_WM_SET_SECTION ? !row->value : !row->entry->buf[0])) {
      snprintf(out, cap, "%s", s->dflt);
    }
    break;
  case CTUI_WM_SET_HEADING:
    break;
  }
}
