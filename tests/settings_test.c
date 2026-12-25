/* ctui-settings (apps/settings/): the pages' rows against the config
 * they write -- every value a page can write is one the reader of that
 * key accepts (the river plugin's input loader, the config's own) -- the
 * binding's show / write round trip, and xkb's rules list. */
#define _GNU_SOURCE /* mkstemp */
#include "settings/keys.h"
#include "settings/live.h"
#include "settings/look.h"
#include "settings/settings.h"
#include "settings/system.h"
#include "settings/wmrules.h"
#include "settings/xkb.h"
#include "settings/zones.h"
#include "xdg/mime.h"

#include "base/config.h"
#include "input.h" /* plugins/river's */
#include "rules.h"
#include "xdg/ini.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX 64

static const char *BASE =
    "{\n"
    "  // a screen, so the config loads\n"
    "  \"screens\": { \"DP-1\": { \"zones\": {} } },\n"
    "  // the services whose settings are `inside` them\n"
    "  \"notifications\": {}, \"launcher\": {}, \"clipboard\": {},\n"
    "  \"osd\": {}, \"agents\": {},\n"
    "}\n";

typedef struct {
  CTUI_FORM_ROW rows[MAX];
  CTUI_ENTRY entries[MAX];
  char texts[MAX][CTUI_WM_SET_TEXT_CAP];
  unsigned char dirty[MAX];
} ROWS;

/* text with page's rows all written (dirty), else NULL */
static char *write_all(const CTUI_WM_SETTINGS_PAGE *page, ROWS *rows,
                       const char *text) {
  char err[256] = "";
  memset(rows->dirty, 1, sizeof rows->dirty);
  char *out = ctui_wm_settings_write(text, page->settings, rows->rows,
                                     rows->dirty, page->count, err, sizeof err);

  if (!out) {
    printf("  write: %s\n", err);
  }

  return out;
}

/* the config (and its "wm" section, as the river plugin reads it) loads */
static int loads(const char *text, char *err, size_t cap) {
  CTUI_WM_CONFIG *config = ctui_wm_config_parse(text, "test", err, cap);
  if (!config) {
    return 0;
  }

  /* the window manager's whole check (the input settings' included) */
  CTUI_WM_RWM_RULES rules;
  int ok = ctui_wm_rwm_rules_load(config, &rules, err, cap) == 0;

  ctui_wm_rwm_rules_free(&rules);
  ctui_wm_config_free(config);
  return ok;
}

/* every page, every choice of every row, and each slider's ends: written
 * into a config that then loads */
static void test_every_value(void) {
  CTUI_WM_SETTINGS_CHOICES ch = {0}; /* the choice rows' options */
  int all_ok = 1;
  int cases = 0;
  char err[256] = "";
  CTUI_JSON *base = ctui_json_parse(BASE, NULL, 0);

  ctui_wm_settings_screens(&ch, base); /* the SCREEN rows: DP-1 */
  ctui_json_free(base);

  for (int k = 0; k < ctui_wm_settings_page_count; k++) {
    const CTUI_WM_SETTINGS_PAGE *ctui_wm_settings_page =
        &ctui_wm_settings_pages[k];
    ROWS rows;

    ctui_wm_settings_rows(&ch, ctui_wm_settings_page->settings,
                          ctui_wm_settings_page->count, rows.rows, rows.entries,
                          rows.texts);
    for (int i = 0; i < ctui_wm_settings_page->count; i++) {
      const CTUI_WM_SETTING *setting = &ctui_wm_settings_page->settings[i];
      CTUI_FORM_ROW *row = &rows.rows[i];
      int variants = setting->kind == CTUI_WM_SET_NUMBER    ? 2
                     : row->kind == CTUI_FORM_CHOICE        ? row->option_count
                     : setting->kind == CTUI_WM_SET_SECTION ? 2
                                                            : 1;

      for (int number = 0; number < variants; number++) {
        /* the other rows: set, to a first non-default value */
        for (int j = 0; j < ctui_wm_settings_page->count; j++) {
          const CTUI_WM_SETTING *other = &ctui_wm_settings_page->settings[j];
          CTUI_FORM_ROW *orow = &rows.rows[j];

          if (other->kind == CTUI_WM_SET_TEXT) {
            ctui_entry_set(orow->entry,
                           other->check == CTUI_WM_CHECK_XKB_LAYOUT ? "us,de"
                           : other->check == CTUI_WM_CHECK_XKB_VARIANT
                               ? ",nodeadkeys"
                           : other->check == CTUI_WM_CHECK_RGB ? "#5e81ac"
                                                               : "caps:escape");
          }

          else if (other->kind == CTUI_WM_SET_NUMBER) {
            orow->value = other->unset == other->min ? other->max : other->min;
          }

          else if (orow->kind == CTUI_FORM_CHOICE) {
            orow->value = 1;
          }

          else if (other->kind == CTUI_WM_SET_SECTION) {
            orow->value = 1;
          }
        }

        if (setting->kind == CTUI_WM_SET_NUMBER) {
          row->value = number ? setting->max : setting->min;
        }

        else if (row->kind == CTUI_FORM_CHOICE ||
                 setting->kind == CTUI_WM_SET_SECTION) {
          row->value = number;
        }

        char *out = write_all(ctui_wm_settings_page, &rows, BASE);
        cases++;

        if (!out || !loads(out, err, sizeof err)) {
          printf("  %s / %s, value %d: %s\n%s\n", ctui_wm_settings_page->title,
                 setting->label, row->value, err, out ? out : "");
          all_ok = 0;
        }

        free(out);
      }
    }
  }

  printf("  (%d configs)\n", cases);
  CTUI_TEST_ASSERT(all_ok, "every value a page writes is one its reader "
                           "takes");
}

static void test_pages(void) {
  int fit = 1;
  int titled = 1;

  for (int k = 0; k < ctui_wm_settings_page_count; k++) {
    const CTUI_WM_SETTINGS_PAGE *ctui_wm_settings_page =
        &ctui_wm_settings_pages[k];
    fit &= ctui_wm_settings_page->count <= CTUI_WM_SET_MAX_ROWS &&
           ctui_wm_settings_page->count <= MAX;
    titled &= ctui_wm_settings_page->group && ctui_wm_settings_page->title &&
              ctui_wm_settings_page->about;

    for (int i = 0; i < ctui_wm_settings_page->count; i++) {
      const CTUI_WM_SETTING *setting = &ctui_wm_settings_page->settings[i];
      /* a row needing a section: the section is an earlier row; one
       * inside an object: one below the top */
      titled &= (!setting->inside || (setting->path[0] && setting->path[1])) &&
                setting->needs <= i &&
                (!setting->needs ||
                 ctui_wm_settings_page->settings[setting->needs - 1].kind ==
                     CTUI_WM_SET_SECTION);
    }
  }

  CTUI_TEST_ASSERT(fit, "every page fits the app's rows");
  CTUI_TEST_ASSERT(titled, "every page has its group, title and line, and "
                           "rows needing a section name an earlier one");
}

static void test_round_trip(void) {
  CTUI_WM_SETTINGS_CHOICES ch = {0}; /* the choice rows' options */
  const char *text =
      "{\n"
      "  \"screens\": { \"DP-1\": { \"zones\": {} } },\n"
      "  \"wm\": {\n"
      "    // mine\n"
      "    \"keyboard\": { \"layout\": \"de\", \"repeat_rate\": 25 },\n"
      "    \"pointer\": { \"accel_profile\": \"flat\", \"accel_speed\": "
      "-0.5, \"natural_scroll\": false },\n"
      "  },\n"
      "  \"idle\": { \"lock\": 90, \"suspend\": 0 },\n"
      "}\n";
  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  int pages[3] = {-1, -1, -1};

  for (int k = 0; k < ctui_wm_settings_page_count; k++) {
    const char *str = ctui_wm_settings_pages[k].title;
    pages[0] = strcmp(str, "Keyboard") == 0 ? k : pages[0];
    pages[1] = strcmp(str, "Mouse & pointer") == 0 ? k : pages[1];
    pages[2] = strcmp(str, "Idle & lock") == 0 ? k : pages[2];
  }

  CTUI_TEST_ASSERT(pages[0] >= 0 && pages[1] >= 0 && pages[2] >= 0,
                   "the keyboard, pointer and idle pages are there");

  /* shown */
  const CTUI_WM_SETTINGS_PAGE *kb = &ctui_wm_settings_pages[pages[0]];
  ROWS rows;

  ctui_wm_settings_rows(&ch, kb->settings, kb->count, rows.rows, rows.entries,
                        rows.texts);
  for (int i = 0; i < kb->count; i++) {
    ctui_wm_settings_show(doc, &kb->settings[i], &rows.rows[i]);
  }

  int layout = -1;
  int rate = -1;
  int delay = -1;
  int variant = -1;

  for (int i = 0; i < kb->count; i++) {
    const char *line = kb->settings[i].label;
    layout = strcmp(line, "Layout") == 0 ? i : layout;
    variant = strcmp(line, "Variant") == 0 ? i : variant;
    rate = strcmp(line, "Rate") == 0 ? i : rate;
    delay = strcmp(line, "Delay") == 0 ? i : delay;
  }

  CTUI_TEST_ASSERT(strcmp(rows.texts[layout], "de") == 0 &&
                       rows.texts[variant][0] == '\0',
                   "text rows: the config's string, else empty");
  CTUI_TEST_ASSERT(rows.rows[rate].value == 25 && rows.rows[delay].value == 400,
                   "sliders: the config's number, else the unset position");
  char hint[160];

  ctui_wm_settings_hint(&kb->settings[delay], &rows.rows[delay], hint,
                        sizeof hint);
  CTUI_TEST_ASSERT(strcmp(hint, "ms · river's default") == 0,
                   "an unset slider's hint says so");
  ctui_wm_settings_hint(&kb->settings[rate], &rows.rows[rate], hint,
                        sizeof hint);
  CTUI_TEST_ASSERT(strcmp(hint, "/s") == 0, "a set one its unit");

  /* only what's dirty is written: the rate back to river's default goes */
  memset(rows.dirty, 0, sizeof rows.dirty);
  rows.rows[rate].value = 40;
  rows.dirty[rate] = 1;
  char err[256] = "";
  char *out = ctui_wm_settings_write(text, kb->settings, rows.rows, rows.dirty,
                                     kb->count, err, sizeof err);

  CTUI_TEST_ASSERT(out &&
                       strstr(out, "\"keyboard\": { \"layout\": \"de\" "
                                   "},\n") &&
                       strstr(out, "    // mine\n"),
                   "the default removes the key, the rest untouched");
  free(out);

  const CTUI_WM_SETTINGS_PAGE *other_page = &ctui_wm_settings_pages[pages[1]];
  ctui_wm_settings_rows(&ch, other_page->settings, other_page->count, rows.rows,
                        rows.entries, rows.texts);
  int speed = -1;
  int profile = -1;
  int natural = -1;

  for (int i = 0; i < other_page->count; i++) {
    ctui_wm_settings_show(doc, &other_page->settings[i], &rows.rows[i]);
    const char *label = other_page->settings[i].label;

    speed = strcmp(label, "Speed") == 0 ? i : speed;
    profile = strcmp(label, "Acceleration") == 0 ? i : profile;
    natural = strcmp(label, "Natural scrolling") == 0 ? i : natural;
  }

  CTUI_TEST_ASSERT(
      rows.rows[speed].value == -50 &&
          strcmp(rows.rows[profile].options[rows.rows[profile].value],
                 "flat") == 0 &&
          rows.rows[natural].value == 2,
      "scaled numbers, words and false read back");
  memset(rows.dirty, 0, sizeof rows.dirty);
  rows.rows[speed].value = 25;
  rows.rows[natural].value = 1;
  rows.dirty[speed] = rows.dirty[natural] = 1;
  out = ctui_wm_settings_write(text, other_page->settings, rows.rows,
                               rows.dirty, other_page->count, err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"accel_speed\": 0.25, "
                                      "\"natural_scroll\": true }"),
                   "and are written back in place");
  free(out);

  /* the idle section: minutes in the page, seconds in the config */
  const CTUI_WM_SETTINGS_PAGE *id = &ctui_wm_settings_pages[pages[2]];
  ctui_wm_settings_rows(&ch, id->settings, id->count, rows.rows, rows.entries,
                        rows.texts);

  for (int i = 0; i < id->count; i++) {
    ctui_wm_settings_show(doc, &id->settings[i], &rows.rows[i]);
  }

  CTUI_TEST_ASSERT(rows.rows[0].value == 1 && rows.rows[2].value == 2 &&
                       rows.rows[3].value == 10,
                   "idle: on, 90 s shows as 2 min, screen off unset = 10");
  memset(rows.dirty, 0, sizeof rows.dirty);
  rows.rows[3].value = 15;
  rows.dirty[3] = 1;
  out = ctui_wm_settings_write(text, id->settings, rows.rows, rows.dirty,
                               id->count, err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"lock\": 90, \"suspend\": 0, "
                                      "\"screen_off\": 900 }"),
                   "minutes written as seconds; 90 s untouched");
  free(out);
  rows.rows[0].value = 0;
  memset(rows.dirty, 0, sizeof rows.dirty);
  rows.dirty[0] = 1;
  out = ctui_wm_settings_write(text, id->settings, rows.rows, rows.dirty,
                               id->count, err, sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "idle"),
                   "the section off: the whole object goes");
  char *on = NULL;

  if (out) {
    rows.rows[0].value = 1;
    on = ctui_wm_settings_write(out, id->settings, rows.rows, rows.dirty,
                                id->count, err, sizeof err);
  }

  CTUI_TEST_ASSERT(on && strstr(on, "\"idle\": {}"), "on again: an empty one");
  free(on);
  free(out);
  ctui_json_free(doc);
}

/* the ctui-wm pages' kinds: screens to pick from, colours checked, a
 * service's settings never switching it on, what turning one off takes */
static void test_desktop(void) {
  CTUI_WM_SETTINGS_CHOICES ch = {0}; /* the choice rows' options */
  const char *text = "{\n"
                     "  \"screens\": { \"DP-1\": {}, \"HDMI-A-1\": {} },\n"
                     "  \"launcher\": { \"screen\": \"HDMI-A-1\", "
                     "\"pinned\": [\"a\"] },\n"
                     "}\n";
  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  ctui_wm_settings_screens(&ch, doc);
  int popups = -1;
  int services = -1;

  for (int k = 0; k < ctui_wm_settings_page_count; k++) {
    const char *str = ctui_wm_settings_pages[k].title;
    popups = strcmp(str, "Popups") == 0 ? k : popups;
    services = strcmp(str, "Services") == 0 ? k : services;
  }

  CTUI_TEST_ASSERT(popups >= 0 && services >= 0,
                   "the popups and services pages are there");
  const CTUI_WM_SETTINGS_PAGE *ctui_wm_settings_page =
      &ctui_wm_settings_pages[popups];
  ROWS rows;
  ctui_wm_settings_rows(&ch, ctui_wm_settings_page->settings,
                        ctui_wm_settings_page->count, rows.rows, rows.entries,
                        rows.texts);
  int launcher = -1;
  int notif = -1;
  int color = -1;

  for (int i = 0; i < ctui_wm_settings_page->count; i++) {
    ctui_wm_settings_show(doc, &ctui_wm_settings_page->settings[i],
                          &rows.rows[i]);
    const char *line = ctui_wm_settings_page->settings[i].label;

    launcher = strcmp(line, "Launcher") == 0 ? i : launcher;
    notif = strcmp(line, "Notifications") == 0 ? i : notif;
    color = strcmp(line, "Its colour") == 0 ? i : color;
  }

  CTUI_TEST_ASSERT(rows.rows[launcher].option_count == 3 &&
                       strcmp(rows.rows[launcher].options[2], "HDMI-A-1") ==
                           0 &&
                       rows.rows[launcher].value == 2,
                   "a screen row: default and the config's screens, the "
                   "one set shown");
  CTUI_TEST_ASSERT(
      ctui_wm_settings_there(doc, &ctui_wm_settings_page->settings[launcher]) &&
          !ctui_wm_settings_there(doc,
                                  &ctui_wm_settings_page->settings[notif]) &&
          ctui_wm_settings_there(doc, &ctui_wm_settings_page->settings[color]),
      "a service's row is there only with the service");
  memset(rows.dirty, 0, sizeof rows.dirty);
  rows.rows[launcher].value = 1;
  rows.rows[notif].value = 1;
  rows.dirty[launcher] = rows.dirty[notif] = 1;
  char err[256] = "";
  char *out = ctui_wm_settings_write(
      text, ctui_wm_settings_page->settings, rows.rows, rows.dirty,
      ctui_wm_settings_page->count, err, sizeof err);

  CTUI_TEST_ASSERT(out && strstr(out, "\"screen\": \"DP-1\"") &&
                       !strstr(out, "notifications"),
                   "written into its service, never switching one on");
  free(out);
  char why[128];
  CTUI_TEST_ASSERT(
      ctui_wm_settings_check(&ctui_wm_settings_page->settings[color], "#5E81ac",
                             why, sizeof why) == 0 &&
          ctui_wm_settings_check(&ctui_wm_settings_page->settings[color],
                                 "#5e81a", why, sizeof why) == -1 &&
          ctui_wm_settings_check(&ctui_wm_settings_page->settings[color],
                                 "blue", why, sizeof why) == -1,
      "colours are #rrggbb");
  const CTUI_WM_SETTINGS_PAGE *services_page =
      &ctui_wm_settings_pages[services];
  int members = -1;

  for (int i = 0; i < services_page->count; i++) {
    if (services_page->settings[i].path[0] &&
        strcmp(services_page->settings[i].path[0], "launcher") == 0) {
      members = ctui_wm_settings_members(doc, &services_page->settings[i]);
    }
  }

  CTUI_TEST_ASSERT(members == 2, "turning the launcher off would take its "
                                 "2 settings");
  ctui_json_free(doc);
}

/* the Keys page: the defaults with the config's over them, and edits */
static void test_keys(void) {
  const char *text = "{\n"
                     "  \"wm\": {\n"
                     "    \"keys\": {\n"
                     "      // mine\n"
                     "      \"Super+Return\": \"spawn foot\",\n"
                     "      \"super+h\": \"\",\n"
                     "      \"super+t\": \"zone main\",\n"
                     "    },\n"
                     "  },\n"
                     "}\n";
  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  CTUI_WM_KEYS keys;
  CTUI_TEST_ASSERT(ctui_wm_keys_load(doc, &keys) == 0 && keys.count > 20,
                   "the defaults and the config's load");

  int ret = ctui_wm_keys_find(&keys, "super+return");
  int h = ctui_wm_keys_find(&keys, "SUPER+h");
  int found = ctui_wm_keys_find(&keys, "super+t");
  int found_at = ctui_wm_keys_find(&keys, "super+q");

  CTUI_TEST_ASSERT(ret >= 0 && keys.items[ret].from == CTUI_WM_KEYS_CHANGED &&
                       strcmp(keys.items[ret].key, "Super+Return") == 0 &&
                       strcmp(keys.items[ret].action, "spawn foot") == 0 &&
                       strcmp(keys.items[ret].dflt, "spawn kitty") == 0,
                   "a default the config rebinds: its spelling, both "
                   "actions");
  CTUI_TEST_ASSERT(h >= 0 && keys.items[h].from == CTUI_WM_KEYS_UNBOUND &&
                       found == keys.count - 1 &&
                       keys.items[found].from == CTUI_WM_KEYS_ADDED &&
                       found_at >= 0 &&
                       keys.items[found_at].from == CTUI_WM_KEYS_DEFAULT,
                   "unbound, added (after the defaults), untouched");
  ctui_wm_keys_free(&keys);
  ctui_json_free(doc);

  char err[256] = "";
  char *out =
      ctui_wm_keys_write(text, "super+return", "spawn kitty", err, sizeof err);

  CTUI_TEST_ASSERT(out && !strstr(out, "Return") && strstr(out, "// mine"),
                   "bound back to its default: the config's line goes");
  free(out);
  out = ctui_wm_keys_write(text, "super+RETURN", "spawn alacritty", err,
                           sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"Super+Return\": \"spawn "
                                      "alacritty\""),
                   "rebound in place, the config's spelling kept");
  free(out);
  out = ctui_wm_keys_write(text, "super+h", NULL, err, sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "super+h"), "reset: the line goes");
  free(out);
  out = ctui_wm_keys_write(text, "super+q", "", err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"super+q\": \"\""),
                   "a default unbound: \"\"");
  free(out);
  out = ctui_wm_keys_write(text, "super+t", "", err, sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "super+t"),
                   "one of the config's own unbound: it goes");
  free(out);
  out = ctui_wm_keys_write("{}", "ctrl+alt+x", "media next", err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"ctrl+alt+x\": \"media next\""),
                   "a new one: wm and keys made");
  char *out2 =
      out ? ctui_wm_keys_write(out, "ctrl+alt+x", NULL, err, sizeof err) : NULL;

  free(out);
  free(out2);
  CTUI_TEST_ASSERT(
      !ctui_wm_keys_write(text, "hyper+x", "close", err, sizeof err) &&
          !ctui_wm_keys_write(text, "super+x", "fly", err, sizeof err) &&
          !ctui_wm_keys_write(text, "super+x", "spawn", err, sizeof err) &&
          !ctui_wm_keys_write(text, "super+x", "media dance", err, sizeof err),
      "a bad key, action, missing or wrong argument: refused");
  char acts[1024];

  ctui_wm_keys_actions(acts, sizeof acts);
  CTUI_TEST_ASSERT(strstr(acts, "launcher, ") && strstr(acts, "spawn CMD") &&
                       strstr(acts, "zone NAME"),
                   "the actions listed, with their arguments");
}

/* the Window rules page: the list read, edited, written whole */
static void test_rules(void) {
  const char *text =
      "{\n"
      "  \"screens\": { \"DP-1\": { \"zones\": {} } },\n"
      "  \"wm\": {\n"
      "    // mine\n"
      "    \"rules\": [ { \"app_id\": \"zen\", \"frame\": true },\n"
      "               { \"app_id\": \"mpv\", \"float\": true, \"output\": "
      "\"DP-1\" } ],\n"
      "    \"border\": 3,\n"
      "  },\n"
      "}\n";
  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  CTUI_WM_RULE_LIST list;
  CTUI_TEST_ASSERT(ctui_wm_rules_load(doc, &list) == 0 && list.count == 2 &&
                       strcmp(list.items[0].app_id, "zen") == 0 &&
                       list.items[0].frame == 1 &&
                       list.items[0].floating == -1 &&
                       list.items[1].floating == 1 &&
                       strcmp(list.items[1].output, "DP-1") == 0,
                   "rules read, what they don't say -1 / empty");
  ctui_json_free(doc);
  char desc[128];

  ctui_wm_rules_describe(&list.items[1], desc, sizeof desc);
  CTUI_TEST_ASSERT(strcmp(desc, "floats, on DP-1") == 0, "a rule in a line");

  int i = ctui_wm_rules_add(&list);
  snprintf(list.items[i].app_id, sizeof list.items[i].app_id, "steam*");
  snprintf(list.items[i].zone, sizeof list.items[i].zone, "main");
  list.items[i].frame = 0;
  CTUI_TEST_ASSERT(ctui_wm_rules_move(&list, i, -1) == 1 &&
                       strcmp(list.items[2].app_id, "mpv") == 0 &&
                       ctui_wm_rules_move(&list, 0, -1) == 0,
                   "moved up; the first can't");
  char err[256] = "";
  char *out = ctui_wm_rules_write(text, &list, err, sizeof err);
  char lerr[256] = "";

  CTUI_TEST_ASSERT(out && strstr(out, "// mine") &&
                       strstr(out, "\"border\": 3") &&
                       strstr(out, "{ \"app_id\": \"steam*\", \"frame\": "
                                   "false, \"zone\": \"main\" }") &&
                       strstr(out, "steam*") < strstr(out, "mpv") &&
                       loads(out, lerr, sizeof lerr),
                   "written whole, in order, the rest untouched, and loads");
  if (lerr[0]) {
    printf("  %s\n", lerr);
  }

  free(out);
  while (list.count) {
    ctui_wm_rules_remove(&list, 0);
  }

  out = ctui_wm_rules_write(text, &list, err, sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "rules") && strstr(out, "// mine"),
                   "none left: the key goes");
  free(out);
  ctui_wm_rules_free(&list);

  /* item by item: the comments between rules stay */
  const char *commented = "{\n"
                          "  \"wm\": {\n"
                          "    \"rules\": [\n"
                          "      // my browser\n"
                          "      { \"app_id\": \"zen\", \"frame\": true },\n"
                          "      // videos\n"
                          "      { \"app_id\": \"mpv\", \"float\": true },\n"
                          "    ],\n"
                          "  },\n"
                          "}\n";
  doc = ctui_json_parse(commented, NULL, 0);
  ctui_wm_rules_load(doc, &list);
  ctui_json_free(doc);
  list.items[1].floating = 0;
  out = ctui_wm_rules_edit(commented, &list, CTUI_WM_RULES_SET, 1, err,
                           sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "      // videos\n      { \"app_id\": "
                                      "\"mpv\", \"float\": false },"),
                   "a rule changed in place, its comment kept");
  free(out);
  ctui_wm_rules_move(&list, 1, -1);
  out = ctui_wm_rules_edit(commented, &list, CTUI_WM_RULES_SWAP, 0, err,
                           sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "// videos") < strstr(out, "mpv") &&
                       strstr(out, "mpv") < strstr(out, "// my browser") &&
                       strstr(out, "// my browser") < strstr(out, "zen"),
                   "moved with their comments");
  free(out);
  ctui_wm_rules_remove(&list, 1);
  out = ctui_wm_rules_edit(commented, &list, CTUI_WM_RULES_REMOVE, 0, err,
                           sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "zen") && !strstr(out, "browser") &&
                       strstr(out, "// videos"),
                   "removed with its comment, the others' kept");
  free(out);
  ctui_wm_rules_free(&list);
}

/* the Zones page: zones summed up, a zone's widgets, their edits */
static void test_zones(void) {
  const char *text =
      "{\n"
      "  \"screens\": {\n"
      "    \"DP-1\": {\n"
      "      \"zones\": {\n"
      "        \"side\": {\n"
      "          \"rect\": { \"x\": \"10px\", \"y\": \"40px\", \"w\": "
      "\"415px\", \"h\": \"50%\" },\n"
      "          \"content\": {\n"
      "            \"widget\": \"column\",\n"
      "            \"children\": [\n"
      "              // the time\n"
      "              { \"widget\": \"clock\", \"size\": 3 },\n"
      "              { \"widget\": \"weather\", \"location\": \"Here\" },\n"
      "              { \"widget\": \"row\", \"children\": [\n"
      "                { \"widget\": \"label\", \"text\": \"hi\" },\n"
      "                { \"widget\": \"tray\" },\n"
      "              ] },\n"
      "            ],\n"
      "          },\n"
      "        },\n"
      "        \"bar\": { \"rect\": { \"edge\": \"top\", \"height\": "
      "\"28px\" },\n"
      "                 \"content\": { \"widget\": \"tasks\" } },\n"
      "      },\n"
      "    },\n"
      "  },\n"
      "}\n";
  CTUI_JSON *doc = ctui_json_parse(text, NULL, 0);
  CTUI_WM_ZONE_LIST list;
  CTUI_TEST_ASSERT(
      ctui_wm_zones_load(doc, &list) == 0 && list.count == 2 &&
          strcmp(list.items[0].where, "10px, 40px, 415px × 50%") == 0 &&
          strcmp(list.items[0].holds, "column: clock, weather, row") == 0 &&
          list.items[0].container && !list.items[0].edge &&
          strcmp(list.items[1].where, "top edge, 28px") == 0 &&
          strcmp(list.items[1].holds, "tasks") == 0 && list.items[1].edge &&
          !list.items[1].container,
      "zones: where, what they hold");
  ctui_wm_zones_free(&list);

  CTUI_WM_ZPATH at;
  ctui_wm_zpath_content(&at, "DP-1", "side");

  CTUI_WM_WIDGET_LIST widget_list;
  CTUI_TEST_ASSERT(
      ctui_wm_widgets_load(doc, &at, &widget_list) == 0 &&
          widget_list.container && widget_list.count == 3 &&
          strcmp(widget_list.items[0].size, "3") == 0 &&
          strcmp(widget_list.items[1].options, "location: Here") == 0 &&
          widget_list.items[2].container &&
          strcmp(widget_list.items[2].options, "children: 2 widgets "
                                               "(enter)") == 0,
      "a column's children: sizes, options, a nested row");
  ctui_wm_widgets_free(&widget_list);
  CTUI_WM_ZPATH in = at;

  ctui_wm_zpath_push(&in, "children", 0);
  ctui_wm_zpath_push(&in, NULL, 2);
  CTUI_TEST_ASSERT(ctui_wm_widgets_load(doc, &in, &widget_list) == 0 &&
                       widget_list.count == 2 &&
                       strcmp(widget_list.items[0].options, "text: hi") == 0,
                   "into the nested row (a path copied and pushed)");
  ctui_wm_widgets_free(&widget_list);
  CTUI_WM_ZPATH bar;
  ctui_wm_zpath_content(&bar, "DP-1", "bar");
  CTUI_TEST_ASSERT(ctui_wm_widgets_load(doc, &bar, &widget_list) == 0 &&
                       !widget_list.container && widget_list.count == 1 &&
                       strcmp(widget_list.items[0].widget, "tasks") == 0,
                   "a zone of one widget: that one");
  ctui_wm_widgets_free(&widget_list);
  ctui_json_free(doc);

  char err[256] = "";
  char *out = ctui_wm_widgets_swap(text, &at, 0, err, sizeof err);

  CTUI_TEST_ASSERT(out && strstr(out, "Here\" },\n              // the time\n"
                                      "              { \"widget\": \"clock\""),
                   "a widget moved down with its comment");
  free(out);
  out = ctui_wm_widgets_remove(text, &at, 0, err, sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "clock") && !strstr(out, "the time"),
                   "removed with its comment");
  free(out);
  CTUI_TEST_ASSERT(!ctui_wm_widgets_remove(text, &bar, 0, err, sizeof err),
                   "not out of a zone of one widget");
  CTUI_JSON name = {.type = CTUI_JSON_STRING, .string = "media"};
  char *wkey = "widget";
  CTUI_JSON w = {
      .type = CTUI_JSON_OBJECT, .count = 1, .items = &name, .keys = &wkey};

  out = ctui_wm_widgets_insert(text, &in, 2, &w, err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "{ \"widget\": \"tray\" },\n"
                                      "                { \"widget\": "
                                      "\"media\" },\n"),
                   "added at the end of the nested row, in its style");
  free(out);
  out = ctui_wm_widgets_size(text, &at, 1, "45%", err, sizeof err);
  char *out2 = ctui_wm_widgets_size(text, &at, 0, "", err, sizeof err);
  char *out3 = ctui_wm_widgets_size(text, &at, 1, "8", err, sizeof err);

  CTUI_TEST_ASSERT(out &&
                       strstr(out, "\"location\": \"Here\", \"size\": "
                                   "\"45%\" }") &&
                       out2 && strstr(out2, "{ \"widget\": \"clock\" }") &&
                       out3 && strstr(out3, "\"size\": 8 }"),
                   "sizes: a share, none, cells as a number");
  free(out);
  free(out2);
  free(out3);
  CTUI_TEST_ASSERT(
      ctui_wm_widgets_check_size("3px", err, sizeof err) == 0 &&
          ctui_wm_widgets_check_size("12.5%", err, sizeof err) == 0 &&
          ctui_wm_widgets_check_size("big", err, sizeof err) == -1 &&
          ctui_wm_widgets_check_size("-3", err, sizeof err) == -1,
      "sizes checked");
  int named = 1;

  for (int i = 0; i < ctui_wm_widget_kind_count; i++) {
    const CTUI_WM_WIDGET_KIND *ctui_wm_widget_kind = &ctui_wm_widget_kinds[i];
    named &= ctui_wm_widget_kind->name && ctui_wm_widget_kind->about &&
             (!ctui_wm_widget_kind->needs || ctui_wm_widget_kind->prompt);
  }

  CTUI_TEST_ASSERT(named, "each widget to add says what it is and asks for "
                          "what it needs");

  /* a widget's own settings */
  doc = ctui_json_parse(text, NULL, 0);
  CTUI_WM_WIDGET_OPT opts[CTUI_WM_WIDGET_OPTS];

  CTUI_TEST_ASSERT(
      ctui_wm_widget_opts(doc, &at, 1, 1, opts, CTUI_WM_WIDGET_OPTS) == 1 &&
          !strcmp(opts[0].key, "location") && !strcmp(opts[0].value, "Here") &&
          opts[0].is_string,
      "the weather's own settings: its location (not widget, "
      "size)");
  CTUI_TEST_ASSERT(
      ctui_wm_widget_opts(doc, &at, 1, 0, opts, CTUI_WM_WIDGET_OPTS) == 0 &&
          ctui_wm_widget_opts(doc, &bar, 0, 0, opts, CTUI_WM_WIDGET_OPTS) ==
              0 &&
          ctui_wm_widget_opts(doc, &at, 1, 9, opts, CTUI_WM_WIDGET_OPTS) == -1,
      "none for the clock (its size isn't one) or the tasks; no "
      "child 9");
  ctui_json_free(doc);
  out = ctui_wm_widget_opt_set(text, &at, 1, 1, "location", "Göttingen", 1, err,
                               sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"location\": \"Göttingen\""),
                   "a string setting stays a string");
  free(out);
  out = ctui_wm_widget_opt_set(text, &at, 1, 1, "units", "\"imperial\"", -1,
                               err, sizeof err);
  out2 =
      ctui_wm_widget_opt_set(text, &at, 1, 1, "days", "5", -1, err, sizeof err);
  out3 = ctui_wm_widget_opt_set(text, &at, 1, 1, "graph", "pixels", -1, err,
                                sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"units\": \"imperial\"") && out2 &&
                       strstr(out2, "\"days\": 5") && out3 &&
                       strstr(out3, "\"graph\": \"pixels\""),
                   "a new one: JSON when it parses, else a string");
  free(out);
  free(out2);
  free(out3);
  out = ctui_wm_widget_opt_set(text, &bar, 0, 0, "pinned", "[\"a\", \"b\"]", 0,
                               err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"widget\": \"tasks\", \"pinned\": "
                                      "[ \"a\", \"b\" ]"),
                   "a zone of one widget: on that widget (%s)",
                   out ? out : err);
  free(out);
  CTUI_TEST_ASSERT(!ctui_wm_widget_opt_set(text, &bar, 0, 0, "pinned", "[a", 0,
                                           err, sizeof err) &&
                       strstr(err, "not JSON") &&
                       !ctui_wm_widget_opt_set(text, &bar, 0, 0, "widget", "x",
                                               1, err, sizeof err),
                   "a JSON value that isn't: refused; \"widget\" isn't one "
                   "to set");
  out = ctui_wm_widget_opt_set(text, &at, 1, 1, "location", "", 1, err,
                               sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "location"), "empty: removed");
  free(out);

  /* zones and screens */
  doc = ctui_json_parse(text, NULL, 0);
  CTUI_JSON term = {.type = CTUI_JSON_STRING, .string = "terminal"};
  char *tkey = "widget";
  CTUI_JSON topbar_json = {
      .type = CTUI_JSON_OBJECT, .count = 1, .items = &term, .keys = &tkey};
  out = ctui_wm_zone_new(text, doc, "DP-1", "main", &topbar_json, err,
                         sizeof err);
  CTUI_JSON *new_doc = out ? ctui_json_parse(out, NULL, 0) : NULL;
  const CTUI_JSON *main_zones = ctui_json_get(
      ctui_json_get(ctui_json_get(ctui_json_get(new_doc, "screens"), "DP-1"),
                    "zones"),
      "main");

  CTUI_TEST_ASSERT(
      main_zones &&
          !strcmp(
              ctui_json_str(
                  ctui_json_get(ctui_json_get(main_zones, "rect"), "w"), ""),
              "20%") &&
          !strcmp(
              ctui_json_str(
                  ctui_json_get(ctui_json_get(main_zones, "content"), "widget"),
                  ""),
              "terminal"),
      "a new zone: a box in the middle, its content");
  ctui_json_free(new_doc);
  free(out);
  CTUI_TEST_ASSERT(!ctui_wm_zone_new(text, doc, "DP-1", "bar", &topbar_json,
                                     err, sizeof err) &&
                       !ctui_wm_zone_new(text, doc, "DP-1", "a/b", &topbar_json,
                                         err, sizeof err),
                   "a taken name, a slash: refused");
  out = ctui_wm_zone_delete(text, "DP-1", "bar", err, sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "\"bar\"") && strstr(out, "\"side\""),
                   "a zone deleted, the other kept");
  free(out);
  out = ctui_wm_screen_new(text, doc, "HDMI-A-1", err, sizeof err);
  new_doc = out ? ctui_json_parse(out, NULL, 0) : NULL;
  const CTUI_JSON *top = ctui_json_get(
      ctui_json_get(
          ctui_json_get(ctui_json_get(new_doc, "screens"), "HDMI-A-1"),
          "zones"),
      "top");

  CTUI_TEST_ASSERT(
      top && !strcmp(ctui_json_str(
                         ctui_json_get(ctui_json_get(top, "rect"), "edge"), ""),
                     "top"),
      "a new screen with a top bar to start from");
  ctui_json_free(new_doc);
  free(out);
  CTUI_TEST_ASSERT(!ctui_wm_screen_new(text, doc, "DP-1", err, sizeof err),
                   "a screen that's there: refused");
  out = ctui_wm_screen_delete(text, "DP-1", err, sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "DP-1"), "a screen deleted");
  free(out);
  ctui_json_free(doc);
}

/* the Sound, Network, Bluetooth pages: the services' hub state as rows,
 * and the commands sent back */
static int take(CTUI_WM_LIVE *live, const char *text) {
  CTUI_JSON *msg = ctui_json_parse(text, NULL, 0);
  int rc = ctui_wm_live_take(live, msg);

  ctui_json_free(msg);
  return rc;
}

static void test_live(void) {
  CTUI_WM_LIVE snd = {.page = CTUI_WM_LIVE_SOUND};
  CTUI_TEST_ASSERT(!take(&snd, "{\"network\":{\"loaded\":true}}") &&
                       take(&snd,
                            "{\"volume\":{\"loaded\":true,\"sinks\":["
                            "{\"default\":true,\"name\":\"alsa.hdmi\","
                            "\"label\":\"HDMI\",\"percent\":40,"
                            "\"mute\":false},"
                            "{\"default\":false,\"name\":\"usb\","
                            "\"label\":\"Headset\",\"percent\":100,"
                            "\"mute\":true}],\"sources\":[],\"streams\":["
                            "{\"index\":42,\"sink\":1,\"detail\":\"a song\","
                            "\"label\":\"Firefox\",\"percent\":70,"
                            "\"mute\":false}]}}") &&
                       snd.loaded && snd.count == 6,
                   "sound: another service's state ignored; outputs, "
                   "inputs (even none), apps");
  char cur[256];
  char what[128];
  ctui_wm_live_cell(&snd, 1, 0, cur, sizeof cur);
  char cell2[256];
  ctui_wm_live_cell(&snd, 1, 1, cell2, sizeof cell2);
  char cell3[64];

  ctui_wm_live_cell(&snd, 2, 1, cell3, sizeof cell3);
  CTUI_TEST_ASSERT(strcmp(cur, "● HDMI") == 0 &&
                       strcmp(cell2, "████░░░░░░  40%") == 0 &&
                       strcmp(cell3, "muted (100%)") == 0,
                   "the default marked, a bar, muted");
  snd.drawn = 1;
  ctui_wm_live_cell(&snd, 1, 0, cur, sizeof cur);
  ctui_wm_live_cell(&snd, 5, 0, cell2, sizeof cell2);
  CTUI_TEST_ASSERT(strcmp(cur, "●  HDMI") == 0 &&
                       strcmp(cell2, "   Firefox") == 0,
                   "controls drawn: a cell between the mark's button and "
                   "the name, the others alike");
  snd.drawn = 0;
  int cells;
  int value;
  int max;
  CTUI_TEST_ASSERT(
      ctui_wm_live_control(&snd, 1, 0, &cells, &value, &max) ==
              CTUI_WM_LIVE_CTL_MARK &&
          cells == 2 && value == 1 &&
          ctui_wm_live_control(&snd, 1, 1, &cells, &value, &max) ==
              CTUI_WM_LIVE_CTL_BAR &&
          cells == 10 && value == 40 && max == 100 &&
          ctui_wm_live_control(&snd, 2, 1, &cells, &value, &max) ==
              CTUI_WM_LIVE_CTL_NONE &&
          ctui_wm_live_control(&snd, 0, 0, &cells, &value, &max) ==
              CTUI_WM_LIVE_CTL_NONE &&
          ctui_wm_live_control(&snd, 5, 0, &cells, &value, &max) ==
              CTUI_WM_LIVE_CTL_NONE &&
          ctui_wm_live_control(&snd, 5, 1, &cells, &value, &max) ==
              CTUI_WM_LIVE_CTL_BAR &&
          value == 70 &&
          ctui_wm_live_control(&snd, 99, 1, &cells, &value, &max) ==
              CTUI_WM_LIVE_CTL_NONE,
      "their controls: the mark (2 cells) and the bar (10) of an output, "
      "none for a muted one, a heading or an app's name");
  CTUI_TEST_ASSERT(ctui_wm_live_next(&snd, 0, 1) == 1 &&
                       ctui_wm_live_next(&snd, 3, 1) == 5 &&
                       ctui_wm_live_next(&snd, 4, -1) == 2,
                   "headings skipped both ways");
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&snd, 2, "enter", cur, sizeof cur, what,
                           sizeof what) == 0 &&
          strcmp(cur, "{\"cmd\":\"volume\",\"action\":\"default\",\"key\":"
                      "\"usb\",\"kind\":\"sink\"}") == 0 &&
          strcmp(what, "Headset: the default output now") == 0,
      "enter on an output: the default");
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&snd, 5, "down", cur, sizeof cur, NULL, 0) == 0 &&
          strcmp(cur,
                 "{\"cmd\":\"volume\",\"action\":\"step\",\"key\":"
                 "\"42\",\"kind\":\"stream\",\"value\":-5,\"max\":100}") == 0 &&
          ctui_wm_live_command(&snd, 5, "enter", cur, sizeof cur, NULL, 0) ==
              -1 &&
          ctui_wm_live_command(&snd, 0, "mute", cur, sizeof cur, NULL, 0) == -1,
      "an app by its index; no default for an app, nothing on a heading");
  ctui_wm_live_clear(&snd);

  CTUI_WM_LIVE net = {.page = CTUI_WM_LIVE_NETWORK};
  take(&net, "{\"network\":{\"loaded\":true,\"state\":\"connected\","
             "\"wifi\":{\"enabled\":true,\"hardware\":true,\"device\":"
             "true},\"primary\":null,\"wired\":[{\"device\":\"enp5s0\","
             "\"state\":\"connected\",\"connection\":\"Wired 1\"}],"
             "\"networks\":[{\"ssid\":\"home\",\"strength\":80,\"secure\":"
             "true,\"known\":true,\"state\":\"active\"},{\"ssid\":\"cafe\","
             "\"strength\":30,\"secure\":false,\"known\":false,\"state\":"
             "\"\"}]}}");
  CTUI_TEST_ASSERT(net.count == 6 && net.rows[3].kind == CTUI_WM_LIVE_WIFI,
                   "network: wired, the Wi-Fi switch, its networks");
  ctui_wm_live_cell(&net, 4, 2, cur, sizeof cur);
  CTUI_TEST_ASSERT(strcmp(cur, "connected") == 0, "the one in use");
  int values[2] = {0, 0};
  int name_at = 0;

  CTUI_TEST_ASSERT(
      ctui_wm_live_control(&net, 3, 1, &cells, &value, &name_at) ==
              CTUI_WM_LIVE_CTL_SWITCH &&
          cells == 4 && value == 1 &&
          ctui_wm_live_control(&net, 4, 0, &cells, &value, &name_at) ==
              CTUI_WM_LIVE_CTL_LOCK &&
          cells == 2 &&
          ctui_wm_live_control(&net, 5, 0, &cells, &value, &name_at) ==
              CTUI_WM_LIVE_CTL_NONE &&
          ctui_wm_live_control(&net, 4, 1, &cells, &values[0], &name_at) ==
              CTUI_WM_LIVE_CTL_SIGNAL &&
          ctui_wm_live_control(&net, 5, 1, &cells, &values[1], &name_at) ==
              CTUI_WM_LIVE_CTL_SIGNAL &&
          cells == 4 && name_at == 4 && values[0] == 4 && values[1] == 2,
      "their controls: the Wi-Fi switch, a secured network's lock, the "
      "bars as the text has them (%d, %d of 4)",
      values[0], values[1]);
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&net, 4, "enter", cur, sizeof cur, NULL, 0) == 0 &&
          strstr(cur, "\"action\":\"disconnect\",\"ssid\":\"home\"") &&
          ctui_wm_live_command(&net, 5, "enter", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"action\":\"connect\",\"ssid\":\"cafe\"") &&
          ctui_wm_live_command(&net, 4, "forget", cur, sizeof cur, NULL, 0) ==
              0 &&
          ctui_wm_live_command(&net, 5, "forget", cur, sizeof cur, NULL, 0) ==
              -1 &&
          ctui_wm_live_command(&net, 1, "enter", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"disconnect\",\"device\":\"enp5s0\"") &&
          ctui_wm_live_command(&net, 1, "wifi", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"action\":\"wifi\",\"value\":0"),
      "connect, disconnect, forget only a saved one, wired, the switch");
  ctui_wm_live_clear(&net);

  CTUI_WM_LIVE bluetooth = {.page = CTUI_WM_LIVE_BLUETOOTH};
  take(&bluetooth,
       "{\"bluetooth\":{\"loaded\":true,\"adapter\":{\"name\":\"hci0\","
       "\"powered\":true,\"blocked\":false,\"discovering\":false},"
       "\"devices\":[{\"address\":\"AA\",\"name\":\"Buds\",\"kind\":"
       "\"headset\",\"state\":\"connected\",\"battery\":80},"
       "{\"address\":\"BB\",\"name\":\"Mouse\",\"kind\":\"mouse\","
       "\"state\":\"new\",\"battery\":-1}]}}");
  ctui_wm_live_cell(&bluetooth, 3, 2, cur, sizeof cur);
  CTUI_TEST_ASSERT(bluetooth.count == 5 &&
                       strcmp(cur, "headset, battery 80%") == 0,
                   "bluetooth: the adapter, its devices");
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&bluetooth, 3, "enter", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"disconnect\",\"address\":\"AA\"") &&
          ctui_wm_live_command(&bluetooth, 4, "enter", cur, sizeof cur, NULL,
                               0) == 0 &&
          strstr(cur, "\"pair\",\"address\":\"BB\"") &&
          ctui_wm_live_command(&bluetooth, 4, "remove", cur, sizeof cur, NULL,
                               0) == -1 &&
          ctui_wm_live_command(&bluetooth, 3, "remove", cur, sizeof cur, NULL,
                               0) == 0 &&
          ctui_wm_live_command(&bluetooth, 0, "power", cur, sizeof cur, NULL,
                               0) == 0 &&
          strstr(cur, "\"power\",\"value\":0") &&
          ctui_wm_live_command(&bluetooth, 3, "scan", cur, sizeof cur, NULL,
                               0) == 0 &&
          strstr(cur, "\"scan\",\"value\":1"),
      "disconnect, pair a new one, remove only a paired one, power, scan");
  ctui_wm_live_clear(&bluetooth);

  CTUI_WM_LIVE power = {.page = CTUI_WM_LIVE_POWER};
  take(&power,
       "{\"battery\":{\"loaded\":true,\"on_battery\":false,\"devices\":"
       "[{\"kind\":\"mouse\",\"name\":\"MX\",\"percent\":55,\"level\":"
       "\"\",\"state\":\"discharging\",\"time\":0,\"supply\":false,"
       "\"warning\":\"none\"}],\"profile\":\"balanced\",\"profiles\":"
       "[\"power-saver\",\"balanced\",\"performance\"],\"degraded\":\"\","
       "\"block\":{\"available\":true,\"on\":false,\"others\":[{\"app\":"
       "\"Zen\",\"reason\":\"playing audio\"}]},\"displays\":[{\"name\":"
       "\"ddc:1\",\"label\":\"G27qc\",\"percent\":60,\"internal\":"
       "false}]}}");
  ctui_wm_live_cell(&power, 2, 0, cur, sizeof cur);
  CTUI_TEST_ASSERT(power.count == 12 && strcmp(cur, "● balanced") == 0 &&
                       power.rows[5].kind == CTUI_WM_LIVE_BLOCK &&
                       power.rows[11].kind == CTUI_WM_LIVE_AWAKE,
                   "power: profiles (the one on marked), sleep, brightness, "
                   "batteries, what keeps it awake");
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&power, 3, "enter", cur, sizeof cur, NULL, 0) == 0 &&
          strcmp(cur, "{\"cmd\":\"battery\",\"action\":\"profile\","
                      "\"value\":\"performance\"}") == 0 &&
          ctui_wm_live_command(&power, 5, "enter", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"block\",\"value\":1") &&
          ctui_wm_live_command(&power, 7, "up", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"display\":\"ddc:1\",\"delta\":5") &&
          ctui_wm_live_command(&power, 9, "enter", cur, sizeof cur, NULL, 0) ==
              -1,
      "a profile, the block, brightness; a battery is only shown");
  ctui_wm_live_clear(&power);

  /* the "mouse" service's mice: the battery snapshot's hidpp extras */
  CTUI_WM_LIVE ms = {.page = CTUI_WM_LIVE_MOUSE};
  take(&ms, "{\"battery\":{\"loaded\":true,\"devices\":[],\"extras\":["
            "{\"serial\":\"X\",\"note\":\"n\",\"widget\":\"other\"},"
            "{\"serial\":\"AB12\",\"note\":\"2800 dpi\",\"widget\":\"hidpp\","
            "\"arg\":\"AB12\",\"mouse\":{\"name\":\"PRO X 2\",\"online\":true,"
            "\"mode\":\"onboard\",\"profile\":1,\"dpi\":2800,\"dpi_min\":100,"
            "\"dpi_max\":44000,\"rate\":1000,\"lod\":-1,\"rates\":[125,250,"
            "500,1000,2000],\"presets\":[400,800,1600,3200,6400]}},"
            "{\"serial\":\"CD\",\"note\":\"asleep\",\"widget\":\"hidpp\","
            "\"arg\":\"CD\",\"mouse\":{\"name\":\"G305\",\"online\":false,"
            "\"mode\":\"host\",\"profile\":0,\"dpi\":1600,\"dpi_min\":200,"
            "\"dpi_max\":12000,\"rate\":8000,\"lod\":1,\"rates\":[1000,8000],"
            "\"presets\":[400,800,1600]}}]}}");
  ctui_wm_live_cell(&ms, 0, 0, cur, sizeof cur);
  ctui_wm_live_cell(&ms, 2, 2, cell2, sizeof cell2);
  ctui_wm_live_cell(&ms, 3, 1, cell3, sizeof cell3); /* 64 */
  CTUI_TEST_ASSERT(ms.count == 9 && strcmp(cur, "PRO X 2") == 0 &&
                       strcmp(cell2, "125 250 500 [1k] 2k") == 0 &&
                       strcmp(cell3, "its profile 1") == 0 &&
                       ms.rows[3].kind == CTUI_WM_LIVE_MOUSE_MODE &&
                       ms.rows[7].kind == CTUI_WM_LIVE_MOUSE_LOD &&
                       ctui_wm_live_next(&ms, 4, 1) == 5,
                   "mouse: hidpp extras only; a heading, DPI, rate, (lift-off "
                   "when it has one), where its settings come from");
  ctui_wm_live_cell(&ms, 4, 1, cur, sizeof cur);
  ctui_wm_live_cell(&ms, 1, 1, cell2, sizeof cell2);
  ctui_wm_live_cell(&ms, 8, 1, cell3, sizeof cell3);
  CTUI_TEST_ASSERT(strcmp(cur, "asleep") == 0 &&
                       strcmp(cell2, "‹ 2800 ›") == 0 &&
                       strcmp(cell3, "ctui-wm") == 0,
                   "mouse: asleep shown on its heading; the DPI; host mode");
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&ms, 1, "up", cur, sizeof cur, NULL, 0) == 0 &&
          strcmp(cur, "{\"cmd\":\"mouse\",\"action\":\"set\",\"serial\":"
                      "\"AB12\",\"dpi_step\":1}") == 0 &&
          ctui_wm_live_command(&ms, 1, "enter", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"dpi\":3200") &&
          ctui_wm_live_command(&ms, 2, "down", cur, sizeof cur, NULL, 0) == 0 &&
          strstr(cur, "\"rate\":500") &&
          ctui_wm_live_command(&ms, 6, "up", cur, sizeof cur, NULL, 0) == -1 &&
          ctui_wm_live_command(&ms, 6, "enter", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"rate\":1000") &&
          ctui_wm_live_command(&ms, 7, "up", cur, sizeof cur, NULL, 0) == 0 &&
          strstr(cur, "\"lod\":2") &&
          ctui_wm_live_command(&ms, 7, "enter", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"lod\":2") &&
          ctui_wm_live_command(&ms, 3, "enter", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"action\":\"host\",\"serial\":\"AB12\"") &&
          ctui_wm_live_command(&ms, 8, "enter", cur, sizeof cur, NULL, 0) ==
              0 &&
          strstr(cur, "\"action\":\"onboard\",\"serial\":\"CD\"") &&
          ctui_wm_live_command(&ms, 3, "up", cur, sizeof cur, NULL, 0) == -1 &&
          ctui_wm_live_command(&ms, 0, "enter", cur, sizeof cur, NULL, 0) == -1,
      "mouse: the hidpp popup's commands: DPI step / next preset, rate "
      "(none past the last), lift-off, host <-> onboard");
  ctui_wm_live_clear(&ms);
  CTUI_WM_LIVE gaming_mouse = {.page = CTUI_WM_LIVE_MOUSE};

  take(&gaming_mouse,
       "{\"battery\":{\"loaded\":true,\"extras\":[{\"serial\":\"G5\","
       "\"widget\":\"hidpp\",\"mouse\":{\"name\":\"G502 X PLUS\","
       "\"online\":true,\"mode\":\"onboard\",\"profile\":1,\"dpi\":800,"
       "\"lod\":-1,\"rates\":[125,1000],\"rate\":1000,\"lights\":true,"
       "\"light\":-2}}]}}");
  ctui_wm_live_cell(&gaming_mouse, 3, 1, cur, sizeof cur);
  CTUI_TEST_ASSERT(gaming_mouse.count == 5 &&
                       gaming_mouse.rows[3].kind == CTUI_WM_LIVE_MOUSE_LIGHT &&
                       strcmp(cur, "its profile's") == 0,
                   "mouse: a lights row when it has them (no lift-off here)");
  CTUI_TEST_ASSERT(ctui_wm_live_command(&gaming_mouse, 3, "enter", cur,
                                        sizeof cur, NULL, 0) == 0 &&
                       strstr(cur, "\"light\":-1") &&
                       ctui_wm_live_command(&gaming_mouse, 3, "down", cur,
                                            sizeof cur, NULL, 0) == -1 &&
                       ctui_wm_live_command(&gaming_mouse, 3, "up", cur,
                                            sizeof cur, NULL, 0) == 0 &&
                       strstr(cur, "\"light\":-1"),
                   "mouse: lights: enter cycles, nothing before its profile's");
  ctui_wm_live_clear(&gaming_mouse);

  /* its onboard profile: the DPI levels and the buttons */
  CTUI_WM_LIVE mouse_page = {.page = CTUI_WM_LIVE_MOUSE};
  take(&mouse_page,
       "{\"battery\":{\"loaded\":true,\"extras\":[{\"serial\":\"G5\","
       "\"widget\":\"hidpp\",\"mouse\":{\"name\":\"G502 X PLUS\","
       "\"online\":true,\"mode\":\"onboard\",\"profile\":1,\"dpi\":1600,"
       "\"lod\":-1,\"rates\":[125,1000],\"rate\":1000,"
       "\"mapping\":{\"slot\":true,\"level\":2,\"levels\":[800,1200,"
       "1600,2400,3200],\"buttons\":[{\"now\":\"left\",\"factory\":"
       "\"left\",\"want\":\"default\"},{\"now\":\"key:ctrl+c\","
       "\"factory\":\"back\",\"want\":\"key:ctrl+c\"}]}}}]}}");
  /* head, DPI, rate, mode, "DPI levels", 5, "Buttons", 2 */
  char cell4[64];

  ctui_wm_live_cell(&mouse_page, 4, 0, cur, sizeof cur);
  ctui_wm_live_cell(&mouse_page, 7, 0, cell2, sizeof cell2);
  ctui_wm_live_cell(&mouse_page, 7, 1, cell3, sizeof cell3);
  ctui_wm_live_cell(&mouse_page, 12, 0, cell4, sizeof cell4);
  CTUI_TEST_ASSERT(mouse_page.count == 13 && strcmp(cur, "DPI levels") == 0 &&
                       mouse_page.rows[7].kind == CTUI_WM_LIVE_MOUSE_LEVEL &&
                       mouse_page.rows[7].index == 2 &&
                       strcmp(cell2, "● Level 3") == 0 &&
                       strcmp(cell3, "1600 dpi") == 0 &&
                       mouse_page.rows[12].kind == CTUI_WM_LIVE_MOUSE_BUTTON &&
                       strcmp(cell4, "  2 · back") == 0 &&
                       ctui_wm_live_next(&mouse_page, 10, 1) == 11,
                   "mouse: the profile's levels and buttons (%s|%s|%s)", cell2,
                   cell3, cell4);
  ctui_wm_live_cell(&mouse_page, 12, 1, cur, sizeof cur);
  ctui_wm_live_cell(&mouse_page, 11, 1, cell2, sizeof cell2);
  CTUI_TEST_ASSERT(strcmp(cur, "key:ctrl+c") == 0 && strcmp(cell2, "left") == 0,
                   "mouse: a button's mapping shown");
  CTUI_TEST_ASSERT(
      ctui_wm_live_mouse_button(&mouse_page, 11, "key:super+d", cur, sizeof cur,
                                cell2, sizeof cell2) == 0 &&
          strcmp(cur, "{\"cmd\":\"mouse\",\"action\":\"set\",\"serial\":"
                      "\"G5\",\"button\":[0,\"key:super+d\"]}") == 0 &&
          strstr(cell2, "Button 1 (left): key:super+d") &&
          ctui_wm_live_mouse_level(&mouse_page, 8, 2000, cur, sizeof cur, NULL,
                                   0) == 0 &&
          strstr(cur, "\"levels\":[800,1200,1600,2000,3200]") &&
          ctui_wm_live_mouse_button(&mouse_page, 8, "left", cur, sizeof cur,
                                    NULL, 0) == -1 &&
          ctui_wm_live_mouse_level(&mouse_page, 11, 900, cur, sizeof cur, NULL,
                                   0) == -1 &&
          ctui_wm_live_command(&mouse_page, 11, "enter", cur, sizeof cur, NULL,
                               0) == -1 &&
          ctui_wm_live_command(&mouse_page, 7, "up", cur, sizeof cur, NULL,
                               0) == 0 &&
          strstr(cur, "\"dpi_step\":1"),
      "mouse: a button's and a level's commands; enter: the page's editor");
  ctui_wm_live_clear(&mouse_page);
  CTUI_WM_LIVE none = {.page = CTUI_WM_LIVE_MOUSE};

  CTUI_TEST_ASSERT(
      take(&none, "{\"battery\":{\"loaded\":true}}") && none.loaded &&
          none.count == 0 &&
          strcmp(ctui_wm_live_service(CTUI_WM_LIVE_MOUSE), "mouse") == 0,
      "mouse: no mice, no rows; its service is \"mouse\"");
  ctui_wm_live_clear(&none);
}

static void put(const char *path, const char *text) {
  FILE *file = fopen(path, "w");
  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

/* the System pages' models, in scratch XDG directories */
static void test_system(void) {
  char root[] = "/tmp/settings-sys-XXXXXX";
  if (!mkdtemp(root)) {
    CTUI_TEST_ASSERT(0, "a scratch directory");
    return;
  }

  char path[512];
  char cfg[300];
  char sys[300];
  char apps_dir[300];

  snprintf(cfg, sizeof cfg, "%s/config", root);
  snprintf(sys, sizeof sys, "%s/xdg", root);
  snprintf(apps_dir, sizeof apps_dir, "%s/applications", root);
  mkdir(cfg, 0700);
  mkdir(sys, 0700);
  mkdir(apps_dir, 0700);
  snprintf(path, sizeof path, "%s/autostart", cfg);
  mkdir(path, 0700);
  snprintf(path, sizeof path, "%s/autostart", sys);
  mkdir(path, 0700);
  setenv("XDG_CONFIG_HOME", cfg, 1);
  setenv("XDG_CONFIG_DIRS", sys, 1);
  setenv("XDG_CURRENT_DESKTOP", "river", 1);

  /* default apps */
  const char *entry = "[Desktop Entry]\nType=Application\nName=%s\n"
                      "Exec=%s %%u\nMimeType=%s\n";
  const char *browsers[][2] = {{"zen", "text/html;x-scheme-handler/https;"},
                               {"firefox", "x-scheme-handler/https;"},
                               {"feh", "image/png;"}};

  for (int i = 0; i < 3; i++) {
    char text[300];
    snprintf(text, sizeof text, entry, browsers[i][0], browsers[i][0],
             browsers[i][1]);
    snprintf(path, sizeof path, "%s/%s.desktop", apps_dir, browsers[i][0]);
    put(path, text);
  }

  CTUI_WM_APPS apps = {0};
  const char *dirs[] = {apps_dir, NULL};
  ctui_wm_apps_scan(&apps, dirs);
  char list[300];

  ctui_wm_defaults_path(list, sizeof list);
  put(list,
      "[Default Applications]\nx-scheme-handler/https=firefox.desktop;\n");
  const CTUI_WM_APP *choices[8] = {0};
  int total =
      ctui_wm_defaults_candidates(&apps, &ctui_wm_default_kinds[0], choices, 8);
  CTUI_TEST_ASSERT(total == 2 &&
                       strcmp(choices[0]->id, "firefox.desktop") == 0 &&
                       strcmp(choices[1]->id, "zen.desktop") == 0,
                   "a browser's candidates: the default first");
  char *text = ctui_wm_ini_load(list);
  char *out =
      ctui_wm_defaults_write(text, &ctui_wm_default_kinds[0], "zen.desktop");
  ctui_wm_ini_save(list, out);
  char value[64];

  CTUI_TEST_ASSERT(out &&
                       ctui_wm_ini_get(out, "Default Applications", "text/html",
                                       value, sizeof value) &&
                       strcmp(value, "zen.desktop;") == 0 &&
                       ctui_wm_mime_default(&apps, "x-scheme-handler/http") ==
                           ctui_wm_apps_find(&apps, "zen.desktop"),
                   "written for every type of the kind, and in effect");
  free(text);
  free(out);
  ctui_wm_apps_free(&apps);

  /* autostart */
  snprintf(path, sizeof path, "%s/autostart/applet.desktop", sys);
  put(path, "[Desktop Entry]\nName=Applet\nExec=applet\n");
  snprintf(path, sizeof path, "%s/autostart/kde.desktop", sys);
  put(path, "[Desktop Entry]\nName=KDE thing\nExec=k\nOnlyShowIn=KDE;\n");
  snprintf(path, sizeof path, "%s/autostart/mine.desktop", cfg);
  put(path, "[Desktop Entry]\nName=Mine\nExec=m\nHidden=true\n");
  int count;
  CTUI_WM_AUTOSTART *autostart = ctui_wm_autostart_list(&count);

  CTUI_TEST_ASSERT(count == 3 && strcmp(autostart[0].name, "Applet") == 0 &&
                       autostart[0].enabled && autostart[0].system &&
                       !autostart[0].user && !autostart[1].here &&
                       !autostart[2].enabled && autostart[2].user,
                   "autostart: by name, on/off, where they start");
  CTUI_TEST_ASSERT(autostart && ctui_wm_autostart_set(&autostart[0], 0) == 0,
                   "a system one turned off");
  free(autostart);
  autostart = ctui_wm_autostart_list(&count);
  CTUI_TEST_ASSERT(count == 3 && !autostart[0].enabled && autostart[0].user &&
                       autostart[0].system,
                   "... through a user copy saying Hidden");
  CTUI_TEST_ASSERT(autostart && ctui_wm_autostart_set(&autostart[2], 1) == 0,
                   "mine on");
  free(autostart);
  autostart = ctui_wm_autostart_list(&count);
  CTUI_TEST_ASSERT(count == 3 && autostart[2].enabled, "... its Hidden gone");
  free(autostart);

  CTUI_WM_TIMEINFO timeinfo;
  CTUI_TEST_ASSERT(ctui_wm_time_parse("Timezone=Europe/Berlin\nLocalRTC=no\n"
                                      "CanNTP=yes\nNTP=yes\n"
                                      "NTPSynchronized=no\n",
                                      &timeinfo) == 0 &&
                       strcmp(timeinfo.zone, "Europe/Berlin") == 0 &&
                       timeinfo.ntp && timeinfo.can_ntp && !timeinfo.synced &&
                       !timeinfo.local_rtc &&
                       ctui_wm_time_parse("", &timeinfo) == -1,
                   "timedatectl show read");

  char cmd[600];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);

  if (system(cmd) != 0) {
    printf("  couldn't remove %s\n", root);
  }

  unsetenv("XDG_CONFIG_HOME");
  unsetenv("XDG_CONFIG_DIRS");
}

/* the Appearance page's model: themes found by kind, gsettings quoting;
 * the window manager's cursor keys */
/* "Title bars": a word whose "on" / "off" are the config's true / false */
static void test_frames(void) {
  CTUI_WM_SETTINGS_CHOICES ch = {0}; /* the choice rows' options */
  const CTUI_WM_SETTING *set = NULL;

  for (int k = 0; k < ctui_wm_settings_page_count && !set; k++) {
    const CTUI_WM_SETTINGS_PAGE *ctui_wm_settings_page =
        &ctui_wm_settings_pages[k];
    for (int i = 0; i < ctui_wm_settings_page->count; i++) {
      if (ctui_wm_settings_page->settings[i].label &&
          strcmp(ctui_wm_settings_page->settings[i].label, "Title bars") == 0) {
        set = &ctui_wm_settings_page->settings[i];
      }
    }
  }

  CTUI_TEST_ASSERT(set && set->kind == CTUI_WM_SET_WORD && set->bools,
                   "Title bars is a choice");
  if (!set) {
    return;
  }

  ROWS rows;
  ctui_wm_settings_rows(&ch, set, 1, rows.rows, rows.entries, rows.texts);
  const char *cfg[] = {"{\"wm\": {\"frames\": true}}",
                       "{\"wm\": {\"frames\": false}}",
                       "{\"wm\": {\"frames\": \"look\"}}", "{\"wm\": {}}"};
  const char *want[] = {"on", "off", "look", "default"};
  int shown = 1;

  for (int i = 0; i < 4; i++) {
    CTUI_JSON *doc = ctui_json_parse(cfg[i], NULL, 0);
    ctui_wm_settings_show(doc, set, &rows.rows[0]);
    shown &= strcmp(rows.rows[0].options[rows.rows[0].value], want[i]) == 0;
    ctui_json_free(doc);
  }

  CTUI_TEST_ASSERT(shown, "true / false / \"look\" / unset shown as on / "
                          "off / look / default");
  CTUI_JSON value;
  int wrote = 1;

  for (int i = 1; i < rows.rows[0].option_count; i++) {
    rows.rows[0].value = i;
    wrote &= ctui_wm_settings_value(set, &rows.rows[0], &value) == 1;
    const char *out = rows.rows[0].options[i];

    wrote &= strcmp(out, "look") == 0
                 ? value.type == CTUI_JSON_STRING &&
                       strcmp(value.string, "look") == 0
                 : value.type == CTUI_JSON_BOOL &&
                       value.boolean == (strcmp(out, "on") == 0);
  }

  CTUI_TEST_ASSERT(wrote, "on / off written as true / false, look as "
                          "\"look\"");
}

static void test_look(void) {
  char root[] = "/tmp/settings-look-XXXXXX";
  if (!mkdtemp(root)) {
    CTUI_TEST_ASSERT(0, "a scratch directory");
    return;
  }

  char path[600];
  const char *dirs[] = {
      "share/themes/Nice/gtk-3.0", "share/themes/Old/gtk-2.0",
      "share/icons/Pix/x",         "share/icons/Arrows/cursors",
      "share/icons/Both/cursors",  "home/.icons/Mine/cursors"};

  for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
    snprintf(path, sizeof path, "mkdir -p '%s/%s'", root, dirs[i]);
    if (system(path) != 0) {
      printf("  mkdir failed\n");
    }
  }

  snprintf(path, sizeof path, "%s/share/icons/Pix/index.theme", root);
  put(path, "[Icon Theme]\nName=Pix\nDirectories=x\n");
  snprintf(path, sizeof path, "%s/share/icons/Both/index.theme", root);
  put(path, "[Icon Theme]\nName=Both\nDirectories=\n");
  char home[300];
  char data[300];

  snprintf(home, sizeof home, "%s/home", root);
  snprintf(data, sizeof data, "%s/share", root);
  char *old_home = getenv("HOME") ? strdup(getenv("HOME")) : NULL;

  setenv("HOME", home, 1);
  setenv("XDG_DATA_HOME", home, 1);
  setenv("XDG_DATA_DIRS", data, 1);
  char **gtk = ctui_wm_look_themes(CTUI_WM_LOOK_GTK);
  char **icons = ctui_wm_look_themes(CTUI_WM_LOOK_ICONS);
  char **cursors = ctui_wm_look_themes(CTUI_WM_LOOK_CURSORS);

  CTUI_TEST_ASSERT(gtk[0] && strcmp(gtk[0], "Nice") == 0 && !gtk[1] &&
                       icons[0] && strcmp(icons[0], "Pix") == 0 && !icons[1] &&
                       cursors[0] && strcmp(cursors[0], "Arrows") == 0 &&
                       cursors[1] && strcmp(cursors[1], "Both") == 0 &&
                       cursors[2] && strcmp(cursors[2], "Mine") == 0 &&
                       !cursors[3],
                   "themes by kind: GTK 3/4 ones, icon themes listing icons, "
                   "cursor themes (~/.icons too), sorted");
  ctui_wm_look_free(gtk);
  ctui_wm_look_free(icons);
  ctui_wm_look_free(cursors);

  if (old_home) {
    setenv("HOME", old_home, 1);
    free(old_home);
  }

  unsetenv("XDG_DATA_HOME");
  unsetenv("XDG_DATA_DIRS");
  snprintf(path, sizeof path, "rm -rf '%s'", root);

  if (system(path) != 0) {
    printf("  couldn't remove %s\n", root);
  }

  char query[64];
  char url[64];

  ctui_wm_look_quote("it's", query, sizeof query);
  ctui_wm_look_unquote("'SF Pro Text  10'\n", url, sizeof url);
  char name[16];

  ctui_wm_look_unquote("24\n", name, sizeof name);
  CTUI_TEST_ASSERT(strcmp(query, "'it\\'s'") == 0 &&
                       strcmp(url, "SF Pro Text  10") == 0 &&
                       strcmp(name, "24") == 0 &&
                       strcmp(ctui_wm_look_ini_key("icon-theme"),
                              "gtk-icon-theme-name") == 0,
                   "gsettings values both ways, settings.ini's keys");
  char err[256] = "";

  CTUI_TEST_ASSERT(
      loads(
          "{ \"screens\": { \"A\": { \"zones\": {} } }, \"wm\": { \"cursor\": "
          "\"Adwaita\", \"cursor_size\": 32 } }",
          err, sizeof err) &&
          !loads(
              "{ \"screens\": { \"A\": { \"zones\": {} } }, \"wm\": { \"cursor_size\": "
              "4 } }",
              err, sizeof err) &&
          !loads(
              "{ \"screens\": { \"A\": { \"zones\": {} } }, \"wm\": { \"cursor\": "
              "\"\" } }",
              err, sizeof err),
      "the window manager takes \"cursor\" and \"cursor_size\", checked");
}

static void test_xkb(void) {
  char path[] = "/tmp/settings-xkb-XXXXXX";
  int fd = mkstemp(path);
  FILE *file = fd >= 0 ? fdopen(fd, "w") : NULL;

  if (file) {
    fputs("! model\n"
          "  pc105           Generic 105-key PC\n"
          "\n"
          "! layout\n"
          "  us              English (US)\n"
          "  de              German\n"
          "\n"
          "! variant\n"
          "  nodeadkeys      de: German (no dead keys)\n"
          "  intl            us: English (US, intl., with dead keys)\n"
          "\n"
          "! option\n"
          "  caps                 Caps Lock behavior\n"
          "  caps:escape          Make Caps Lock an additional Esc\n",
          file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }

  CTUI_WM_XKB x;
  CTUI_TEST_ASSERT(ctui_wm_xkb_load(&x, path) == 0 && x.n_layouts == 2 &&
                       x.n_variants == 2 && x.n_options == 1,
                   "the list's sections read (an option group isn't one)");
  unlink(path);
  const CTUI_WM_XKB_ITEM *item =
      ctui_wm_xkb_find(x.variants, x.n_variants, "nodeadkeys", "de");

  CTUI_TEST_ASSERT(
      item && strcmp(item->desc, "German (no dead keys)") == 0 &&
          !ctui_wm_xkb_find(x.variants, x.n_variants, "nodeadkeys", "us"),
      "a variant belongs to its layout");
  CTUI_TEST_ASSERT(strcmp(x.options[0].of, "Caps Lock behavior") == 0,
                   "an option knows its group");
  char desc[160];

  CTUI_TEST_ASSERT(
      ctui_wm_xkb_describe_layout(&x, "us, de", desc, sizeof desc) == 0 &&
          strcmp(desc, "English (US), German") == 0,
      "layouts described");
  CTUI_TEST_ASSERT(
      ctui_wm_xkb_describe_layout(&x, "us,xx", desc, sizeof desc) == -1 &&
          strcmp(desc, "no layout \"xx\"") == 0,
      "an unknown one named");
  CTUI_TEST_ASSERT(ctui_wm_xkb_describe_variant(&x, "us,de", ",nodeadkeys",
                                                desc, sizeof desc) == 0 &&
                       strcmp(desc, "German (no dead keys)") == 0,
                   "variants go with the layouts, empty = the default");
  CTUI_TEST_ASSERT(ctui_wm_xkb_describe_variant(&x, "us", "nodeadkeys", desc,
                                                sizeof desc) == -1 &&
                       ctui_wm_xkb_describe_variant(&x, "us", ",intl", desc,
                                                    sizeof desc) == -1,
                   "a variant of another layout, or past the layouts: no");
  CTUI_TEST_ASSERT(
      ctui_wm_xkb_describe_options(&x, "caps:escape", desc, sizeof desc) == 0 &&
          ctui_wm_xkb_describe_options(&x, "caps", desc, sizeof desc) == -1,
      "options: a group's name isn't one");
  CTUI_TEST_ASSERT(ctui_wm_xkb_describe_layout(&x, "", desc, sizeof desc) ==
                           0 &&
                       desc[0] == '\0',
                   "empty is the default");
  ctui_wm_xkb_free(&x);

  if (ctui_wm_xkb_load(&x, NULL) == 0) {
    CTUI_TEST_ASSERT(ctui_wm_xkb_describe_layout(&x, "de", desc, sizeof desc) ==
                             0 &&
                         strcmp(desc, "German") == 0,
                     "the system's evdev.lst: de is German");
    ctui_wm_xkb_free(&x);
  }

  else {
    printf("  --  no system evdev.lst: skipping that check\n");
  }
}

int main(void) {
  ctui_log_init(E_ALL);
  test_pages();
  test_every_value();
  test_round_trip();
  test_desktop();
  test_keys();
  test_rules();
  test_zones();
  test_live();
  test_system();
  test_frames();
  test_look();
  test_xkb();
  ctui_log_shutdown();

  return ctui_test_summary();
}
