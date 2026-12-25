#ifndef CTUI_WM_SETTINGS_H
#define CTUI_WM_SETTINGS_H

#include "json/json.h"

#include "widgets/form.h" /* ctui's */

#include <stddef.h>

/* ctui-settings' pages as data: each row of a page is a setting bound to
 * one path of the config, shown as a form row (ctui's CTUI_FORM) and
 * written back in place (jsonedit.h) only once it was changed, so what
 * the user never touched stays as they wrote it. "Unset" means the key
 * isn't in the config: the default of whatever reads it. */
typedef enum {
  CTUI_WM_SET_HEADING, /* a title; label "" = a blank row */
  CTUI_WM_SET_TEXT,    /* an entry; empty = unset */
  CTUI_WM_SET_NUMBER,  /* a slider; at `unset` = unset */
  CTUI_WM_SET_BOOL,    /* a choice: default (unset) / on / off */
  CTUI_WM_SET_WORD,    /* a choice: default (unset) / one of words */
  CTUI_WM_SET_SECTION, /* a toggle: the object at path there ({}) or not */
  CTUI_WM_SET_SCREEN,  /* a choice: default (unset) / one of the config's
                          screens (ctui_wm_settings_screens) */
} CTUI_WM_SET_KIND;

/* what a text row holds, for its hint and its check before a save */
typedef enum {
  CTUI_WM_CHECK_NONE,
  CTUI_WM_CHECK_XKB_LAYOUT,
  CTUI_WM_CHECK_XKB_VARIANT, /* against the page's layout row */
  CTUI_WM_CHECK_XKB_OPTIONS,
  CTUI_WM_CHECK_RGB, /* "#rrggbb" */
} CTUI_WM_CHECK;

#define CTUI_WM_SET_DEPTH 6

typedef struct {
  CTUI_WM_SET_KIND kind;
  const char *label;
  const char *path[CTUI_WM_SET_DEPTH + 1]; /* NULL-terminated */
  const char *const *words; /* WORD: the config's words, NULL-terminated */
  int bools; /* WORD: its "on" / "off" are the config's true / false */
  /* NUMBER: the slider's range; config value = slider * mul / div (0 = 1) */
  int min, max, step, mul, div;
  int unset;           /* NUMBER: the slider value written as "unset" */
  const char *unit;    /* NUMBER: after the value in the hint ("ms") */
  const char *zero;    /* NUMBER: the hint at 0 instead ("never") */
  const char *dflt;    /* the hint while unset ("river's: 40/s") */
  CTUI_WM_CHECK check; /* TEXT */
  /* disabled while this page row (a SECTION) is off; 0 = never */
  int needs;
  /* only while the object holding it is in the config: a setting of a
   * service (its "screen") mustn't switch the service on */
  int inside;
} CTUI_WM_SETTING;

/* a page that's a list the app draws itself instead of rows */
typedef enum {
  CTUI_WM_SET_ROWS,     /* settings[0..count) */
  CTUI_WM_SET_KEYS,     /* the window manager's key bindings (keys.h) */
  CTUI_WM_SET_RULES,    /* its window rules (wmrules.h) */
  CTUI_WM_SET_ZONES,    /* the screens' zones and their widgets (zones.h) */
  CTUI_WM_SET_DISPLAYS, /* the monitors, live (compositor/outman.h) */
  CTUI_WM_SET_SOUND,    /* the supervisor's services, live (live.h) */
  CTUI_WM_SET_NETWORK,
  CTUI_WM_SET_BLUETOOTH,
  CTUI_WM_SET_POWER,
  CTUI_WM_SET_MOUSE,     /* the "mouse" service's mice (plugins/hidpp) */
  CTUI_WM_SET_DEFAULTS,  /* default apps (system.h) */
  CTUI_WM_SET_AUTOSTART, /* what starts with the session */
  CTUI_WM_SET_TIME,      /* date and time (timedatectl) */
  CTUI_WM_SET_LOOK,      /* appearance (look.h): a form of its own */
} CTUI_WM_SET_PAGE_KIND;

typedef struct {
  const char *group; /* the sidebar heading it's under */
  const char *title;
  const char *about; /* one line under the title */
  const CTUI_WM_SETTING *settings;
  int count;
  CTUI_WM_SET_PAGE_KIND kind;
} CTUI_WM_SETTINGS_PAGE;

/* the most rows a page has (the app's arrays; the tests hold the pages
 * to it) */
#define CTUI_WM_SET_MAX_ROWS 32

extern const CTUI_WM_SETTINGS_PAGE ctui_wm_settings_pages[];
extern const int ctui_wm_settings_page_count;

/* what the choice rows choose from: "default" then the config's screens
 * (the SCREEN rows), "default" then a WORD row's words; made by rows(),
 * kept as long as the rows made with it */
#define CTUI_WM_SET_SCREENS 16
#define CTUI_WM_SET_WORD_LISTS 16
#define CTUI_WM_SET_WORDS 12
typedef struct {
  char screen_names[CTUI_WM_SET_SCREENS][64];
  const char *screens[CTUI_WM_SET_SCREENS + 1];
  int screen_count; /* 0: screens() not called yet */
  const char *const *keys[CTUI_WM_SET_WORD_LISTS]; /* words list -> lists */
  const char *lists[CTUI_WM_SET_WORD_LISTS][CTUI_WM_SET_WORDS + 1];
  int counts[CTUI_WM_SET_WORD_LISTS];
} CTUI_WM_SETTINGS_CHOICES;

/* c's SCREEN choices from now on: doc's "screens" (the rows made before
 * keep theirs) */
void ctui_wm_settings_screens(CTUI_WM_SETTINGS_CHOICES *choices,
                              const CTUI_JSON *doc);

/* an entry's buffer per text row */
#define CTUI_WM_SET_TEXT_CAP 256

/* rows[0..count) made for settings (the choices' option lists, from
 * `choices`; a slider's range); texts[i] is row i's entry buffer when it's a
 * text row. The rows point into `choices`, `setting`, texts and entries: keep
 * them alive together. */
void ctui_wm_settings_rows(CTUI_WM_SETTINGS_CHOICES *choices,
                           const CTUI_WM_SETTING *setting, int count,
                           CTUI_FORM_ROW *rows, CTUI_ENTRY *entries,
                           char (*texts)[CTUI_WM_SET_TEXT_CAP]);

/* row shows s's value in doc (the parsed config) */
void ctui_wm_settings_show(const CTUI_JSON *doc, const CTUI_WM_SETTING *setting,
                           CTUI_FORM_ROW *row);

/* 0 if `setting` is `inside` and the object holding it isn't in doc; else 1 */
int ctui_wm_settings_there(const CTUI_JSON *doc,
                           const CTUI_WM_SETTING *setting);

/* how many members the object at s's path has in doc (a SECTION's: what
 * turning it off takes with it); 0 if it isn't there */
int ctui_wm_settings_members(const CTUI_JSON *doc,
                             const CTUI_WM_SETTING *setting);

/* a text row's own check (CTUI_WM_CHECK_RGB; the xkb ones are the app's):
 * 0, or -1 with the problem in out */
int ctui_wm_settings_check(const CTUI_WM_SETTING *setting, const char *text,
                           char *out, size_t cap);

/* row's value for the config: 1 with it in out (a string points into the
 * row's entry), or 0 = unset (the key goes) */
int ctui_wm_settings_value(const CTUI_WM_SETTING *setting,
                           const CTUI_FORM_ROW *row, CTUI_JSON *out);

/* text with rows i where dirty[i] written into it, in order: a new
 * string, or NULL with err */
char *ctui_wm_settings_write(const char *text, const CTUI_WM_SETTING *setting,
                             const CTUI_FORM_ROW *rows,
                             const unsigned char *dirty, int row_count,
                             char *err, size_t err_cap);

/* the dim text after row's control for the generic kinds ("5 min",
 * "never", "river's: 40/s"); "" for the rest */
void ctui_wm_settings_hint(const CTUI_WM_SETTING *setting,
                           const CTUI_FORM_ROW *row, char *out, size_t cap);

#endif
