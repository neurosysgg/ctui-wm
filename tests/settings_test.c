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
static char *write_all(const CTUI_WM_SETTINGS_PAGE *pg, ROWS *r,
                       const char *text) {
  char err[256] = "";
  memset(r->dirty, 1, sizeof r->dirty);
  char *out = ctui_wm_settings_write(text, pg->settings, r->rows, r->dirty,
                                     pg->count, err, sizeof err);
  if (!out) {
    printf("  write: %s\n", err);
  }
  return out;
}

/* the config (and its "wm" section, as the river plugin reads it) loads */
static int loads(const char *text, char *err, size_t cap) {
  CTUI_WM_CONFIG *cfg = ctui_wm_config_parse(text, "test", err, cap);
  if (!cfg) {
    return 0;
  }
  /* the window manager's whole check (the input settings' included) */
  CTUI_WM_RWM_RULES r;
  int ok = ctui_wm_rwm_rules_load(cfg, &r, err, cap) == 0;
  ctui_wm_rwm_rules_free(&r);
  ctui_wm_config_free(cfg);
  return ok;
}

/* every page, every choice of every row, and each slider's ends: written
 * into a config that then loads */
static void test_every_value(void) {
  CTUI_WM_SETTINGS_CHOICES ch = {0}; /* the choice rows' options */
  int all_ok = 1, cases = 0;
  char err[256] = "";
  CTUI_JSON *base = ctui_json_parse(BASE, NULL, 0);
  ctui_wm_settings_screens(&ch, base); /* the SCREEN rows: DP-1 */
  ctui_json_free(base);
  for (int k = 0; k < ctui_wm_settings_page_count; k++) {
    const CTUI_WM_SETTINGS_PAGE *pg = &ctui_wm_settings_pages[k];
    ROWS r;
    ctui_wm_settings_rows(&ch, pg->settings, pg->count, r.rows, r.entries,
                          r.texts);
    for (int i = 0; i < pg->count; i++) {
      const CTUI_WM_SETTING *s = &pg->settings[i];
      CTUI_FORM_ROW *row = &r.rows[i];
      int variants = s->kind == CTUI_WM_SET_NUMBER    ? 2
                     : row->kind == CTUI_FORM_CHOICE  ? row->option_count
                     : s->kind == CTUI_WM_SET_SECTION ? 2
                                                      : 1;
      for (int v = 0; v < variants; v++) {
        /* the other rows: set, to a first non-default value */
        for (int j = 0; j < pg->count; j++) {
          const CTUI_WM_SETTING *o = &pg->settings[j];
          CTUI_FORM_ROW *orow = &r.rows[j];
          if (o->kind == CTUI_WM_SET_TEXT) {
            ctui_entry_set(orow->entry,
                           o->check == CTUI_WM_CHECK_XKB_LAYOUT ? "us,de"
                           : o->check == CTUI_WM_CHECK_XKB_VARIANT
                               ? ",nodeadkeys"
                           : o->check == CTUI_WM_CHECK_RGB ? "#5e81ac"
                                                           : "caps:escape");
          } else if (o->kind == CTUI_WM_SET_NUMBER) {
            orow->value = o->unset == o->min ? o->max : o->min;
          } else if (orow->kind == CTUI_FORM_CHOICE) {
            orow->value = 1;
          } else if (o->kind == CTUI_WM_SET_SECTION) {
            orow->value = 1;
          }
        }
        if (s->kind == CTUI_WM_SET_NUMBER) {
          row->value = v ? s->max : s->min;
        } else if (row->kind == CTUI_FORM_CHOICE ||
                   s->kind == CTUI_WM_SET_SECTION) {
          row->value = v;
        }
        char *out = write_all(pg, &r, BASE);
        cases++;
        if (!out || !loads(out, err, sizeof err)) {
          printf("  %s / %s, value %d: %s\n%s\n", pg->title, s->label,
                 row->value, err, out ? out : "");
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
  int fit = 1, titled = 1;
  for (int k = 0; k < ctui_wm_settings_page_count; k++) {
    const CTUI_WM_SETTINGS_PAGE *pg = &ctui_wm_settings_pages[k];
    fit &= pg->count <= CTUI_WM_SET_MAX_ROWS && pg->count <= MAX;
    titled &= pg->group && pg->title && pg->about;
    for (int i = 0; i < pg->count; i++) {
      const CTUI_WM_SETTING *s = &pg->settings[i];
      /* a row needing a section: the section is an earlier row; one
       * inside an object: one below the top */
      titled &=
          (!s->inside || (s->path[0] && s->path[1])) && s->needs <= i &&
          (!s->needs || pg->settings[s->needs - 1].kind == CTUI_WM_SET_SECTION);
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
    const char *t = ctui_wm_settings_pages[k].title;
    pages[0] = strcmp(t, "Keyboard") == 0 ? k : pages[0];
    pages[1] = strcmp(t, "Mouse & pointer") == 0 ? k : pages[1];
    pages[2] = strcmp(t, "Idle & lock") == 0 ? k : pages[2];
  }
  CTUI_TEST_ASSERT(pages[0] >= 0 && pages[1] >= 0 && pages[2] >= 0,
                   "the keyboard, pointer and idle pages are there");

  /* shown */
  const CTUI_WM_SETTINGS_PAGE *kb = &ctui_wm_settings_pages[pages[0]];
  ROWS r;
  ctui_wm_settings_rows(&ch, kb->settings, kb->count, r.rows, r.entries,
                        r.texts);
  for (int i = 0; i < kb->count; i++) {
    ctui_wm_settings_show(doc, &kb->settings[i], &r.rows[i]);
  }
  int layout = -1, rate = -1, delay = -1, variant = -1;
  for (int i = 0; i < kb->count; i++) {
    const char *l = kb->settings[i].label;
    layout = strcmp(l, "Layout") == 0 ? i : layout;
    variant = strcmp(l, "Variant") == 0 ? i : variant;
    rate = strcmp(l, "Rate") == 0 ? i : rate;
    delay = strcmp(l, "Delay") == 0 ? i : delay;
  }
  CTUI_TEST_ASSERT(strcmp(r.texts[layout], "de") == 0 &&
                       r.texts[variant][0] == '\0',
                   "text rows: the config's string, else empty");
  CTUI_TEST_ASSERT(r.rows[rate].value == 25 && r.rows[delay].value == 400,
                   "sliders: the config's number, else the unset position");
  char hint[160];
  ctui_wm_settings_hint(&kb->settings[delay], &r.rows[delay], hint,
                        sizeof hint);
  CTUI_TEST_ASSERT(strcmp(hint, "ms · river's default") == 0,
                   "an unset slider's hint says so");
  ctui_wm_settings_hint(&kb->settings[rate], &r.rows[rate], hint, sizeof hint);
  CTUI_TEST_ASSERT(strcmp(hint, "/s") == 0, "a set one its unit");

  /* only what's dirty is written: the rate back to river's default goes */
  memset(r.dirty, 0, sizeof r.dirty);
  r.rows[rate].value = 40;
  r.dirty[rate] = 1;
  char err[256] = "";
  char *out = ctui_wm_settings_write(text, kb->settings, r.rows, r.dirty,
                                     kb->count, err, sizeof err);
  CTUI_TEST_ASSERT(out &&
                       strstr(out, "\"keyboard\": { \"layout\": \"de\" "
                                   "},\n") &&
                       strstr(out, "    // mine\n"),
                   "the default removes the key, the rest untouched");
  free(out);

  const CTUI_WM_SETTINGS_PAGE *pt = &ctui_wm_settings_pages[pages[1]];
  ctui_wm_settings_rows(&ch, pt->settings, pt->count, r.rows, r.entries,
                        r.texts);
  int speed = -1, profile = -1, natural = -1;
  for (int i = 0; i < pt->count; i++) {
    ctui_wm_settings_show(doc, &pt->settings[i], &r.rows[i]);
    const char *l = pt->settings[i].label;
    speed = strcmp(l, "Speed") == 0 ? i : speed;
    profile = strcmp(l, "Acceleration") == 0 ? i : profile;
    natural = strcmp(l, "Natural scrolling") == 0 ? i : natural;
  }
  CTUI_TEST_ASSERT(
      r.rows[speed].value == -50 &&
          strcmp(r.rows[profile].options[r.rows[profile].value], "flat") == 0 &&
          r.rows[natural].value == 2,
      "scaled numbers, words and false read back");
  memset(r.dirty, 0, sizeof r.dirty);
  r.rows[speed].value = 25;
  r.rows[natural].value = 1;
  r.dirty[speed] = r.dirty[natural] = 1;
  out = ctui_wm_settings_write(text, pt->settings, r.rows, r.dirty, pt->count,
                               err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"accel_speed\": 0.25, "
                                      "\"natural_scroll\": true }"),
                   "and are written back in place");
  free(out);

  /* the idle section: minutes in the page, seconds in the config */
  const CTUI_WM_SETTINGS_PAGE *id = &ctui_wm_settings_pages[pages[2]];
  ctui_wm_settings_rows(&ch, id->settings, id->count, r.rows, r.entries,
                        r.texts);
  for (int i = 0; i < id->count; i++) {
    ctui_wm_settings_show(doc, &id->settings[i], &r.rows[i]);
  }
  CTUI_TEST_ASSERT(r.rows[0].value == 1 && r.rows[2].value == 2 &&
                       r.rows[3].value == 10,
                   "idle: on, 90 s shows as 2 min, screen off unset = 10");
  memset(r.dirty, 0, sizeof r.dirty);
  r.rows[3].value = 15;
  r.dirty[3] = 1;
  out = ctui_wm_settings_write(text, id->settings, r.rows, r.dirty, id->count,
                               err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"lock\": 90, \"suspend\": 0, "
                                      "\"screen_off\": 900 }"),
                   "minutes written as seconds; 90 s untouched");
  free(out);
  r.rows[0].value = 0;
  memset(r.dirty, 0, sizeof r.dirty);
  r.dirty[0] = 1;
  out = ctui_wm_settings_write(text, id->settings, r.rows, r.dirty, id->count,
                               err, sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "idle"),
                   "the section off: the whole object goes");
  char *on = NULL;
  if (out) {
    r.rows[0].value = 1;
    on = ctui_wm_settings_write(out, id->settings, r.rows, r.dirty, id->count,
                                err, sizeof err);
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
  int popups = -1, services = -1;
  for (int k = 0; k < ctui_wm_settings_page_count; k++) {
    const char *t = ctui_wm_settings_pages[k].title;
    popups = strcmp(t, "Popups") == 0 ? k : popups;
    services = strcmp(t, "Services") == 0 ? k : services;
  }
  CTUI_TEST_ASSERT(popups >= 0 && services >= 0,
                   "the popups and services pages are there");
  const CTUI_WM_SETTINGS_PAGE *pg = &ctui_wm_settings_pages[popups];
  ROWS r;
  ctui_wm_settings_rows(&ch, pg->settings, pg->count, r.rows, r.entries,
                        r.texts);
  int launcher = -1, notif = -1, color = -1;
  for (int i = 0; i < pg->count; i++) {
    ctui_wm_settings_show(doc, &pg->settings[i], &r.rows[i]);
    const char *l = pg->settings[i].label;
    launcher = strcmp(l, "Launcher") == 0 ? i : launcher;
    notif = strcmp(l, "Notifications") == 0 ? i : notif;
    color = strcmp(l, "Its colour") == 0 ? i : color;
  }
  CTUI_TEST_ASSERT(r.rows[launcher].option_count == 3 &&
                       strcmp(r.rows[launcher].options[2], "HDMI-A-1") == 0 &&
                       r.rows[launcher].value == 2,
                   "a screen row: default and the config's screens, the "
                   "one set shown");
  CTUI_TEST_ASSERT(ctui_wm_settings_there(doc, &pg->settings[launcher]) &&
                       !ctui_wm_settings_there(doc, &pg->settings[notif]) &&
                       ctui_wm_settings_there(doc, &pg->settings[color]),
                   "a service's row is there only with the service");
  memset(r.dirty, 0, sizeof r.dirty);
  r.rows[launcher].value = 1;
  r.rows[notif].value = 1;
  r.dirty[launcher] = r.dirty[notif] = 1;
  char err[256] = "";
  char *out = ctui_wm_settings_write(text, pg->settings, r.rows, r.dirty,
                                     pg->count, err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"screen\": \"DP-1\"") &&
                       !strstr(out, "notifications"),
                   "written into its service, never switching one on");
  free(out);
  char why[128];
  CTUI_TEST_ASSERT(ctui_wm_settings_check(&pg->settings[color], "#5E81ac", why,
                                          sizeof why) == 0 &&
                       ctui_wm_settings_check(&pg->settings[color], "#5e81a",
                                              why, sizeof why) == -1 &&
                       ctui_wm_settings_check(&pg->settings[color], "blue", why,
                                              sizeof why) == -1,
                   "colours are #rrggbb");
  const CTUI_WM_SETTINGS_PAGE *sv = &ctui_wm_settings_pages[services];
  int members = -1;
  for (int i = 0; i < sv->count; i++) {
    if (sv->settings[i].path[0] &&
        strcmp(sv->settings[i].path[0], "launcher") == 0) {
      members = ctui_wm_settings_members(doc, &sv->settings[i]);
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
  CTUI_WM_KEYS k;
  CTUI_TEST_ASSERT(ctui_wm_keys_load(doc, &k) == 0 && k.count > 20,
                   "the defaults and the config's load");
  int ret = ctui_wm_keys_find(&k, "super+return");
  int h = ctui_wm_keys_find(&k, "SUPER+h");
  int t = ctui_wm_keys_find(&k, "super+t");
  int q = ctui_wm_keys_find(&k, "super+q");
  CTUI_TEST_ASSERT(ret >= 0 && k.items[ret].from == CTUI_WM_KEYS_CHANGED &&
                       strcmp(k.items[ret].key, "Super+Return") == 0 &&
                       strcmp(k.items[ret].action, "spawn foot") == 0 &&
                       strcmp(k.items[ret].dflt, "spawn kitty") == 0,
                   "a default the config rebinds: its spelling, both "
                   "actions");
  CTUI_TEST_ASSERT(h >= 0 && k.items[h].from == CTUI_WM_KEYS_UNBOUND &&
                       t == k.count - 1 &&
                       k.items[t].from == CTUI_WM_KEYS_ADDED && q >= 0 &&
                       k.items[q].from == CTUI_WM_KEYS_DEFAULT,
                   "unbound, added (after the defaults), untouched");
  ctui_wm_keys_free(&k);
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
  CTUI_WM_RULE_LIST l;
  CTUI_TEST_ASSERT(ctui_wm_rules_load(doc, &l) == 0 && l.count == 2 &&
                       strcmp(l.items[0].app_id, "zen") == 0 &&
                       l.items[0].frame == 1 && l.items[0].floating == -1 &&
                       l.items[1].floating == 1 &&
                       strcmp(l.items[1].output, "DP-1") == 0,
                   "rules read, what they don't say -1 / empty");
  ctui_json_free(doc);
  char d[128];
  ctui_wm_rules_describe(&l.items[1], d, sizeof d);
  CTUI_TEST_ASSERT(strcmp(d, "floats, on DP-1") == 0, "a rule in a line");

  int i = ctui_wm_rules_add(&l);
  snprintf(l.items[i].app_id, sizeof l.items[i].app_id, "steam*");
  snprintf(l.items[i].zone, sizeof l.items[i].zone, "main");
  l.items[i].frame = 0;
  CTUI_TEST_ASSERT(ctui_wm_rules_move(&l, i, -1) == 1 &&
                       strcmp(l.items[2].app_id, "mpv") == 0 &&
                       ctui_wm_rules_move(&l, 0, -1) == 0,
                   "moved up; the first can't");
  char err[256] = "";
  char *out = ctui_wm_rules_write(text, &l, err, sizeof err);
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
  while (l.count) {
    ctui_wm_rules_remove(&l, 0);
  }
  out = ctui_wm_rules_write(text, &l, err, sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "rules") && strstr(out, "// mine"),
                   "none left: the key goes");
  free(out);
  ctui_wm_rules_free(&l);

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
  ctui_wm_rules_load(doc, &l);
  ctui_json_free(doc);
  l.items[1].floating = 0;
  out =
      ctui_wm_rules_edit(commented, &l, CTUI_WM_RULES_SET, 1, err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "      // videos\n      { \"app_id\": "
                                      "\"mpv\", \"float\": false },"),
                   "a rule changed in place, its comment kept");
  free(out);
  ctui_wm_rules_move(&l, 1, -1);
  out =
      ctui_wm_rules_edit(commented, &l, CTUI_WM_RULES_SWAP, 0, err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "// videos") < strstr(out, "mpv") &&
                       strstr(out, "mpv") < strstr(out, "// my browser") &&
                       strstr(out, "// my browser") < strstr(out, "zen"),
                   "moved with their comments");
  free(out);
  ctui_wm_rules_remove(&l, 1);
  out = ctui_wm_rules_edit(commented, &l, CTUI_WM_RULES_REMOVE, 0, err,
                           sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "zen") && !strstr(out, "browser") &&
                       strstr(out, "// videos"),
                   "removed with its comment, the others' kept");
  free(out);
  ctui_wm_rules_free(&l);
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
  CTUI_WM_ZONE_LIST zl;
  CTUI_TEST_ASSERT(
      ctui_wm_zones_load(doc, &zl) == 0 && zl.count == 2 &&
          strcmp(zl.items[0].where, "10px, 40px, 415px × 50%") == 0 &&
          strcmp(zl.items[0].holds, "column: clock, weather, row") == 0 &&
          zl.items[0].container && !zl.items[0].edge &&
          strcmp(zl.items[1].where, "top edge, 28px") == 0 &&
          strcmp(zl.items[1].holds, "tasks") == 0 && zl.items[1].edge &&
          !zl.items[1].container,
      "zones: where, what they hold");
  ctui_wm_zones_free(&zl);

  CTUI_WM_ZPATH at;
  ctui_wm_zpath_content(&at, "DP-1", "side");
  CTUI_WM_WIDGET_LIST wl;
  CTUI_TEST_ASSERT(ctui_wm_widgets_load(doc, &at, &wl) == 0 && wl.container &&
                       wl.count == 3 && strcmp(wl.items[0].size, "3") == 0 &&
                       strcmp(wl.items[1].options, "location: Here") == 0 &&
                       wl.items[2].container &&
                       strcmp(wl.items[2].options, "children: 2 widgets "
                                                   "(enter)") == 0,
                   "a column's children: sizes, options, a nested row");
  ctui_wm_widgets_free(&wl);
  CTUI_WM_ZPATH in = at;
  ctui_wm_zpath_push(&in, "children", 0);
  ctui_wm_zpath_push(&in, NULL, 2);
  CTUI_TEST_ASSERT(ctui_wm_widgets_load(doc, &in, &wl) == 0 && wl.count == 2 &&
                       strcmp(wl.items[0].options, "text: hi") == 0,
                   "into the nested row (a path copied and pushed)");
  ctui_wm_widgets_free(&wl);
  CTUI_WM_ZPATH bar;
  ctui_wm_zpath_content(&bar, "DP-1", "bar");
  CTUI_TEST_ASSERT(ctui_wm_widgets_load(doc, &bar, &wl) == 0 && !wl.container &&
                       wl.count == 1 &&
                       strcmp(wl.items[0].widget, "tasks") == 0,
                   "a zone of one widget: that one");
  ctui_wm_widgets_free(&wl);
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
    const CTUI_WM_WIDGET_KIND *k = &ctui_wm_widget_kinds[i];
    named &= k->name && k->about && (!k->needs || k->prompt);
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
  CTUI_JSON tc = {
      .type = CTUI_JSON_OBJECT, .count = 1, .items = &term, .keys = &tkey};
  out = ctui_wm_zone_new(text, doc, "DP-1", "main", &tc, err, sizeof err);
  CTUI_JSON *nd = out ? ctui_json_parse(out, NULL, 0) : NULL;
  const CTUI_JSON *mz = ctui_json_get(
      ctui_json_get(ctui_json_get(ctui_json_get(nd, "screens"), "DP-1"),
                    "zones"),
      "main");
  CTUI_TEST_ASSERT(
      mz &&
          !strcmp(
              ctui_json_str(ctui_json_get(ctui_json_get(mz, "rect"), "w"), ""),
              "20%") &&
          !strcmp(
              ctui_json_str(
                  ctui_json_get(ctui_json_get(mz, "content"), "widget"), ""),
              "terminal"),
      "a new zone: a box in the middle, its content");
  ctui_json_free(nd);
  free(out);
  CTUI_TEST_ASSERT(
      !ctui_wm_zone_new(text, doc, "DP-1", "bar", &tc, err, sizeof err) &&
          !ctui_wm_zone_new(text, doc, "DP-1", "a/b", &tc, err, sizeof err),
      "a taken name, a slash: refused");
  out = ctui_wm_zone_delete(text, "DP-1", "bar", err, sizeof err);
  CTUI_TEST_ASSERT(out && !strstr(out, "\"bar\"") && strstr(out, "\"side\""),
                   "a zone deleted, the other kept");
  free(out);
  out = ctui_wm_screen_new(text, doc, "HDMI-A-1", err, sizeof err);
  nd = out ? ctui_json_parse(out, NULL, 0) : NULL;
  const CTUI_JSON *top = ctui_json_get(
      ctui_json_get(ctui_json_get(ctui_json_get(nd, "screens"), "HDMI-A-1"),
                    "zones"),
      "top");
  CTUI_TEST_ASSERT(
      top && !strcmp(ctui_json_str(
                         ctui_json_get(ctui_json_get(top, "rect"), "edge"), ""),
                     "top"),
      "a new screen with a top bar to start from");
  ctui_json_free(nd);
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
static int take(CTUI_WM_LIVE *l, const char *text) {
  CTUI_JSON *msg = ctui_json_parse(text, NULL, 0);
  int rc = ctui_wm_live_take(l, msg);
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
  char c[256], what[128];
  ctui_wm_live_cell(&snd, 1, 0, c, sizeof c);
  char c2[256];
  ctui_wm_live_cell(&snd, 1, 1, c2, sizeof c2);
  char c3[64];
  ctui_wm_live_cell(&snd, 2, 1, c3, sizeof c3);
  CTUI_TEST_ASSERT(strcmp(c, "● HDMI") == 0 &&
                       strcmp(c2, "████░░░░░░  40%") == 0 &&
                       strcmp(c3, "muted (100%)") == 0,
                   "the default marked, a bar, muted");
  snd.drawn = 1;
  ctui_wm_live_cell(&snd, 1, 0, c, sizeof c);
  ctui_wm_live_cell(&snd, 5, 0, c2, sizeof c2);
  CTUI_TEST_ASSERT(strcmp(c, "●  HDMI") == 0 && strcmp(c2, "   Firefox") == 0,
                   "controls drawn: a cell between the mark's button and "
                   "the name, the others alike");
  snd.drawn = 0;
  int cells, value, max;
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
      ctui_wm_live_command(&snd, 2, "enter", c, sizeof c, what, sizeof what) ==
              0 &&
          strcmp(c, "{\"cmd\":\"volume\",\"action\":\"default\",\"key\":"
                    "\"usb\",\"kind\":\"sink\"}") == 0 &&
          strcmp(what, "Headset: the default output now") == 0,
      "enter on an output: the default");
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&snd, 5, "down", c, sizeof c, NULL, 0) == 0 &&
          strcmp(c,
                 "{\"cmd\":\"volume\",\"action\":\"step\",\"key\":"
                 "\"42\",\"kind\":\"stream\",\"value\":-5,\"max\":100}") == 0 &&
          ctui_wm_live_command(&snd, 5, "enter", c, sizeof c, NULL, 0) == -1 &&
          ctui_wm_live_command(&snd, 0, "mute", c, sizeof c, NULL, 0) == -1,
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
  ctui_wm_live_cell(&net, 4, 2, c, sizeof c);
  CTUI_TEST_ASSERT(strcmp(c, "connected") == 0, "the one in use");
  int nv[2] = {0, 0}, nm = 0;
  CTUI_TEST_ASSERT(
      ctui_wm_live_control(&net, 3, 1, &cells, &value, &nm) ==
              CTUI_WM_LIVE_CTL_SWITCH &&
          cells == 4 && value == 1 &&
          ctui_wm_live_control(&net, 4, 0, &cells, &value, &nm) ==
              CTUI_WM_LIVE_CTL_LOCK &&
          cells == 2 &&
          ctui_wm_live_control(&net, 5, 0, &cells, &value, &nm) ==
              CTUI_WM_LIVE_CTL_NONE &&
          ctui_wm_live_control(&net, 4, 1, &cells, &nv[0], &nm) ==
              CTUI_WM_LIVE_CTL_SIGNAL &&
          ctui_wm_live_control(&net, 5, 1, &cells, &nv[1], &nm) ==
              CTUI_WM_LIVE_CTL_SIGNAL &&
          cells == 4 && nm == 4 && nv[0] == 4 && nv[1] == 2,
      "their controls: the Wi-Fi switch, a secured network's lock, the "
      "bars as the text has them (%d, %d of 4)",
      nv[0], nv[1]);
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&net, 4, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"action\":\"disconnect\",\"ssid\":\"home\"") &&
          ctui_wm_live_command(&net, 5, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"action\":\"connect\",\"ssid\":\"cafe\"") &&
          ctui_wm_live_command(&net, 4, "forget", c, sizeof c, NULL, 0) == 0 &&
          ctui_wm_live_command(&net, 5, "forget", c, sizeof c, NULL, 0) == -1 &&
          ctui_wm_live_command(&net, 1, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"disconnect\",\"device\":\"enp5s0\"") &&
          ctui_wm_live_command(&net, 1, "wifi", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"action\":\"wifi\",\"value\":0"),
      "connect, disconnect, forget only a saved one, wired, the switch");
  ctui_wm_live_clear(&net);

  CTUI_WM_LIVE bt = {.page = CTUI_WM_LIVE_BLUETOOTH};
  take(&bt, "{\"bluetooth\":{\"loaded\":true,\"adapter\":{\"name\":\"hci0\","
            "\"powered\":true,\"blocked\":false,\"discovering\":false},"
            "\"devices\":[{\"address\":\"AA\",\"name\":\"Buds\",\"kind\":"
            "\"headset\",\"state\":\"connected\",\"battery\":80},"
            "{\"address\":\"BB\",\"name\":\"Mouse\",\"kind\":\"mouse\","
            "\"state\":\"new\",\"battery\":-1}]}}");
  ctui_wm_live_cell(&bt, 3, 2, c, sizeof c);
  CTUI_TEST_ASSERT(bt.count == 5 && strcmp(c, "headset, battery 80%") == 0,
                   "bluetooth: the adapter, its devices");
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&bt, 3, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"disconnect\",\"address\":\"AA\"") &&
          ctui_wm_live_command(&bt, 4, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"pair\",\"address\":\"BB\"") &&
          ctui_wm_live_command(&bt, 4, "remove", c, sizeof c, NULL, 0) == -1 &&
          ctui_wm_live_command(&bt, 3, "remove", c, sizeof c, NULL, 0) == 0 &&
          ctui_wm_live_command(&bt, 0, "power", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"power\",\"value\":0") &&
          ctui_wm_live_command(&bt, 3, "scan", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"scan\",\"value\":1"),
      "disconnect, pair a new one, remove only a paired one, power, scan");
  ctui_wm_live_clear(&bt);

  CTUI_WM_LIVE pw = {.page = CTUI_WM_LIVE_POWER};
  take(&pw, "{\"battery\":{\"loaded\":true,\"on_battery\":false,\"devices\":"
            "[{\"kind\":\"mouse\",\"name\":\"MX\",\"percent\":55,\"level\":"
            "\"\",\"state\":\"discharging\",\"time\":0,\"supply\":false,"
            "\"warning\":\"none\"}],\"profile\":\"balanced\",\"profiles\":"
            "[\"power-saver\",\"balanced\",\"performance\"],\"degraded\":\"\","
            "\"block\":{\"available\":true,\"on\":false,\"others\":[{\"app\":"
            "\"Zen\",\"reason\":\"playing audio\"}]},\"displays\":[{\"name\":"
            "\"ddc:1\",\"label\":\"G27qc\",\"percent\":60,\"internal\":"
            "false}]}}");
  ctui_wm_live_cell(&pw, 2, 0, c, sizeof c);
  CTUI_TEST_ASSERT(pw.count == 12 && strcmp(c, "● balanced") == 0 &&
                       pw.rows[5].kind == CTUI_WM_LIVE_BLOCK &&
                       pw.rows[11].kind == CTUI_WM_LIVE_AWAKE,
                   "power: profiles (the one on marked), sleep, brightness, "
                   "batteries, what keeps it awake");
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&pw, 3, "enter", c, sizeof c, NULL, 0) == 0 &&
          strcmp(c, "{\"cmd\":\"battery\",\"action\":\"profile\","
                    "\"value\":\"performance\"}") == 0 &&
          ctui_wm_live_command(&pw, 5, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"block\",\"value\":1") &&
          ctui_wm_live_command(&pw, 7, "up", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"display\":\"ddc:1\",\"delta\":5") &&
          ctui_wm_live_command(&pw, 9, "enter", c, sizeof c, NULL, 0) == -1,
      "a profile, the block, brightness; a battery is only shown");
  ctui_wm_live_clear(&pw);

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
  ctui_wm_live_cell(&ms, 0, 0, c, sizeof c);
  ctui_wm_live_cell(&ms, 2, 2, c2, sizeof c2);
  ctui_wm_live_cell(&ms, 3, 1, c3, sizeof c3); /* 64 */
  CTUI_TEST_ASSERT(ms.count == 9 && strcmp(c, "PRO X 2") == 0 &&
                       strcmp(c2, "125 250 500 [1k] 2k") == 0 &&
                       strcmp(c3, "its profile 1") == 0 &&
                       ms.rows[3].kind == CTUI_WM_LIVE_MOUSE_MODE &&
                       ms.rows[7].kind == CTUI_WM_LIVE_MOUSE_LOD &&
                       ctui_wm_live_next(&ms, 4, 1) == 5,
                   "mouse: hidpp extras only; a heading, DPI, rate, (lift-off "
                   "when it has one), where its settings come from");
  ctui_wm_live_cell(&ms, 4, 1, c, sizeof c);
  ctui_wm_live_cell(&ms, 1, 1, c2, sizeof c2);
  ctui_wm_live_cell(&ms, 8, 1, c3, sizeof c3);
  CTUI_TEST_ASSERT(strcmp(c, "asleep") == 0 && strcmp(c2, "‹ 2800 ›") == 0 &&
                       strcmp(c3, "ctui-wm") == 0,
                   "mouse: asleep shown on its heading; the DPI; host mode");
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&ms, 1, "up", c, sizeof c, NULL, 0) == 0 &&
          strcmp(c, "{\"cmd\":\"mouse\",\"action\":\"set\",\"serial\":"
                    "\"AB12\",\"dpi_step\":1}") == 0 &&
          ctui_wm_live_command(&ms, 1, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"dpi\":3200") &&
          ctui_wm_live_command(&ms, 2, "down", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"rate\":500") &&
          ctui_wm_live_command(&ms, 6, "up", c, sizeof c, NULL, 0) == -1 &&
          ctui_wm_live_command(&ms, 6, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"rate\":1000") &&
          ctui_wm_live_command(&ms, 7, "up", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"lod\":2") &&
          ctui_wm_live_command(&ms, 7, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"lod\":2") &&
          ctui_wm_live_command(&ms, 3, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"action\":\"host\",\"serial\":\"AB12\"") &&
          ctui_wm_live_command(&ms, 8, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"action\":\"onboard\",\"serial\":\"CD\"") &&
          ctui_wm_live_command(&ms, 3, "up", c, sizeof c, NULL, 0) == -1 &&
          ctui_wm_live_command(&ms, 0, "enter", c, sizeof c, NULL, 0) == -1,
      "mouse: the hidpp popup's commands: DPI step / next preset, rate "
      "(none past the last), lift-off, host <-> onboard");
  ctui_wm_live_clear(&ms);
  CTUI_WM_LIVE gs = {.page = CTUI_WM_LIVE_MOUSE};
  take(&gs, "{\"battery\":{\"loaded\":true,\"extras\":[{\"serial\":\"G5\","
            "\"widget\":\"hidpp\",\"mouse\":{\"name\":\"G502 X PLUS\","
            "\"online\":true,\"mode\":\"onboard\",\"profile\":1,\"dpi\":800,"
            "\"lod\":-1,\"rates\":[125,1000],\"rate\":1000,\"lights\":true,"
            "\"light\":-2}}]}}");
  ctui_wm_live_cell(&gs, 3, 1, c, sizeof c);
  CTUI_TEST_ASSERT(gs.count == 5 &&
                       gs.rows[3].kind == CTUI_WM_LIVE_MOUSE_LIGHT &&
                       strcmp(c, "its profile's") == 0,
                   "mouse: a lights row when it has them (no lift-off here)");
  CTUI_TEST_ASSERT(
      ctui_wm_live_command(&gs, 3, "enter", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"light\":-1") &&
          ctui_wm_live_command(&gs, 3, "down", c, sizeof c, NULL, 0) == -1 &&
          ctui_wm_live_command(&gs, 3, "up", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"light\":-1"),
      "mouse: lights: enter cycles, nothing before its profile's");
  ctui_wm_live_clear(&gs);

  /* its onboard profile: the DPI levels and the buttons */
  CTUI_WM_LIVE mp = {.page = CTUI_WM_LIVE_MOUSE};
  take(&mp, "{\"battery\":{\"loaded\":true,\"extras\":[{\"serial\":\"G5\","
            "\"widget\":\"hidpp\",\"mouse\":{\"name\":\"G502 X PLUS\","
            "\"online\":true,\"mode\":\"onboard\",\"profile\":1,\"dpi\":1600,"
            "\"lod\":-1,\"rates\":[125,1000],\"rate\":1000,"
            "\"mapping\":{\"slot\":true,\"level\":2,\"levels\":[800,1200,"
            "1600,2400,3200],\"buttons\":[{\"now\":\"left\",\"factory\":"
            "\"left\",\"want\":\"default\"},{\"now\":\"key:ctrl+c\","
            "\"factory\":\"back\",\"want\":\"key:ctrl+c\"}]}}}]}}");
  /* head, DPI, rate, mode, "DPI levels", 5, "Buttons", 2 */
  char c4[64];
  ctui_wm_live_cell(&mp, 4, 0, c, sizeof c);
  ctui_wm_live_cell(&mp, 7, 0, c2, sizeof c2);
  ctui_wm_live_cell(&mp, 7, 1, c3, sizeof c3);
  ctui_wm_live_cell(&mp, 12, 0, c4, sizeof c4);
  CTUI_TEST_ASSERT(
      mp.count == 13 && strcmp(c, "DPI levels") == 0 &&
          mp.rows[7].kind == CTUI_WM_LIVE_MOUSE_LEVEL &&
          mp.rows[7].index == 2 && strcmp(c2, "● Level 3") == 0 &&
          strcmp(c3, "1600 dpi") == 0 &&
          mp.rows[12].kind == CTUI_WM_LIVE_MOUSE_BUTTON &&
          strcmp(c4, "  2 · back") == 0 && ctui_wm_live_next(&mp, 10, 1) == 11,
      "mouse: the profile's levels and buttons (%s|%s|%s)", c2, c3, c4);
  ctui_wm_live_cell(&mp, 12, 1, c, sizeof c);
  ctui_wm_live_cell(&mp, 11, 1, c2, sizeof c2);
  CTUI_TEST_ASSERT(strcmp(c, "key:ctrl+c") == 0 && strcmp(c2, "left") == 0,
                   "mouse: a button's mapping shown");
  CTUI_TEST_ASSERT(
      ctui_wm_live_mouse_button(&mp, 11, "key:super+d", c, sizeof c, c2,
                                sizeof c2) == 0 &&
          strcmp(c, "{\"cmd\":\"mouse\",\"action\":\"set\",\"serial\":"
                    "\"G5\",\"button\":[0,\"key:super+d\"]}") == 0 &&
          strstr(c2, "Button 1 (left): key:super+d") &&
          ctui_wm_live_mouse_level(&mp, 8, 2000, c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"levels\":[800,1200,1600,2000,3200]") &&
          ctui_wm_live_mouse_button(&mp, 8, "left", c, sizeof c, NULL, 0) ==
              -1 &&
          ctui_wm_live_mouse_level(&mp, 11, 900, c, sizeof c, NULL, 0) == -1 &&
          ctui_wm_live_command(&mp, 11, "enter", c, sizeof c, NULL, 0) == -1 &&
          ctui_wm_live_command(&mp, 7, "up", c, sizeof c, NULL, 0) == 0 &&
          strstr(c, "\"dpi_step\":1"),
      "mouse: a button's and a level's commands; enter: the page's editor");
  ctui_wm_live_clear(&mp);
  CTUI_WM_LIVE none = {.page = CTUI_WM_LIVE_MOUSE};
  CTUI_TEST_ASSERT(
      take(&none, "{\"battery\":{\"loaded\":true}}") && none.loaded &&
          none.count == 0 &&
          strcmp(ctui_wm_live_service(CTUI_WM_LIVE_MOUSE), "mouse") == 0,
      "mouse: no mice, no rows; its service is \"mouse\"");
  ctui_wm_live_clear(&none);
}

static void put(const char *path, const char *text) {
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}

/* the System pages' models, in scratch XDG directories */
static void test_system(void) {
  char root[] = "/tmp/settings-sys-XXXXXX";
  if (!mkdtemp(root)) {
    CTUI_TEST_ASSERT(0, "a scratch directory");
    return;
  }
  char p[512], cfg[300], sys[300], apps_dir[300];
  snprintf(cfg, sizeof cfg, "%s/config", root);
  snprintf(sys, sizeof sys, "%s/xdg", root);
  snprintf(apps_dir, sizeof apps_dir, "%s/applications", root);
  mkdir(cfg, 0700);
  mkdir(sys, 0700);
  mkdir(apps_dir, 0700);
  snprintf(p, sizeof p, "%s/autostart", cfg);
  mkdir(p, 0700);
  snprintf(p, sizeof p, "%s/autostart", sys);
  mkdir(p, 0700);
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
    snprintf(p, sizeof p, "%s/%s.desktop", apps_dir, browsers[i][0]);
    put(p, text);
  }
  CTUI_WM_APPS apps = {0};
  const char *dirs[] = {apps_dir, NULL};
  ctui_wm_apps_scan(&apps, dirs);
  char list[300];
  ctui_wm_defaults_path(list, sizeof list);
  put(list,
      "[Default Applications]\nx-scheme-handler/https=firefox.desktop;\n");
  const CTUI_WM_APP *c[8] = {0};
  int n = ctui_wm_defaults_candidates(&apps, &ctui_wm_default_kinds[0], c, 8);
  CTUI_TEST_ASSERT(n == 2 && strcmp(c[0]->id, "firefox.desktop") == 0 &&
                       strcmp(c[1]->id, "zen.desktop") == 0,
                   "a browser's candidates: the default first");
  char *text = ctui_wm_ini_load(list);
  char *out =
      ctui_wm_defaults_write(text, &ctui_wm_default_kinds[0], "zen.desktop");
  ctui_wm_ini_save(list, out);
  char v[64];
  CTUI_TEST_ASSERT(out &&
                       ctui_wm_ini_get(out, "Default Applications", "text/html",
                                       v, sizeof v) &&
                       strcmp(v, "zen.desktop;") == 0 &&
                       ctui_wm_mime_default(&apps, "x-scheme-handler/http") ==
                           ctui_wm_apps_find(&apps, "zen.desktop"),
                   "written for every type of the kind, and in effect");
  free(text);
  free(out);
  ctui_wm_apps_free(&apps);

  /* autostart */
  snprintf(p, sizeof p, "%s/autostart/applet.desktop", sys);
  put(p, "[Desktop Entry]\nName=Applet\nExec=applet\n");
  snprintf(p, sizeof p, "%s/autostart/kde.desktop", sys);
  put(p, "[Desktop Entry]\nName=KDE thing\nExec=k\nOnlyShowIn=KDE;\n");
  snprintf(p, sizeof p, "%s/autostart/mine.desktop", cfg);
  put(p, "[Desktop Entry]\nName=Mine\nExec=m\nHidden=true\n");
  int count;
  CTUI_WM_AUTOSTART *a = ctui_wm_autostart_list(&count);
  CTUI_TEST_ASSERT(count == 3 && strcmp(a[0].name, "Applet") == 0 &&
                       a[0].enabled && a[0].system && !a[0].user &&
                       !a[1].here && !a[2].enabled && a[2].user,
                   "autostart: by name, on/off, where they start");
  CTUI_TEST_ASSERT(a && ctui_wm_autostart_set(&a[0], 0) == 0,
                   "a system one turned off");
  free(a);
  a = ctui_wm_autostart_list(&count);
  CTUI_TEST_ASSERT(count == 3 && !a[0].enabled && a[0].user && a[0].system,
                   "... through a user copy saying Hidden");
  CTUI_TEST_ASSERT(a && ctui_wm_autostart_set(&a[2], 1) == 0, "mine on");
  free(a);
  a = ctui_wm_autostart_list(&count);
  CTUI_TEST_ASSERT(count == 3 && a[2].enabled, "... its Hidden gone");
  free(a);

  CTUI_WM_TIMEINFO t;
  CTUI_TEST_ASSERT(ctui_wm_time_parse("Timezone=Europe/Berlin\nLocalRTC=no\n"
                                      "CanNTP=yes\nNTP=yes\n"
                                      "NTPSynchronized=no\n",
                                      &t) == 0 &&
                       strcmp(t.zone, "Europe/Berlin") == 0 && t.ntp &&
                       t.can_ntp && !t.synced && !t.local_rtc &&
                       ctui_wm_time_parse("", &t) == -1,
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
    const CTUI_WM_SETTINGS_PAGE *pg = &ctui_wm_settings_pages[k];
    for (int i = 0; i < pg->count; i++) {
      if (pg->settings[i].label &&
          strcmp(pg->settings[i].label, "Title bars") == 0) {
        set = &pg->settings[i];
      }
    }
  }
  CTUI_TEST_ASSERT(set && set->kind == CTUI_WM_SET_WORD && set->bools,
                   "Title bars is a choice");
  if (!set) {
    return;
  }
  ROWS r;
  ctui_wm_settings_rows(&ch, set, 1, r.rows, r.entries, r.texts);
  const char *cfg[] = {"{\"wm\": {\"frames\": true}}",
                       "{\"wm\": {\"frames\": false}}",
                       "{\"wm\": {\"frames\": \"look\"}}", "{\"wm\": {}}"};
  const char *want[] = {"on", "off", "look", "default"};
  int shown = 1;
  for (int i = 0; i < 4; i++) {
    CTUI_JSON *doc = ctui_json_parse(cfg[i], NULL, 0);
    ctui_wm_settings_show(doc, set, &r.rows[0]);
    shown &= strcmp(r.rows[0].options[r.rows[0].value], want[i]) == 0;
    ctui_json_free(doc);
  }
  CTUI_TEST_ASSERT(shown, "true / false / \"look\" / unset shown as on / "
                          "off / look / default");
  CTUI_JSON v;
  int wrote = 1;
  for (int i = 1; i < r.rows[0].option_count; i++) {
    r.rows[0].value = i;
    wrote &= ctui_wm_settings_value(set, &r.rows[0], &v) == 1;
    const char *o = r.rows[0].options[i];
    wrote &=
        strcmp(o, "look") == 0
            ? v.type == CTUI_JSON_STRING && strcmp(v.string, "look") == 0
            : v.type == CTUI_JSON_BOOL && v.boolean == (strcmp(o, "on") == 0);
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
  char p[600];
  const char *dirs[] = {
      "share/themes/Nice/gtk-3.0", "share/themes/Old/gtk-2.0",
      "share/icons/Pix/x",         "share/icons/Arrows/cursors",
      "share/icons/Both/cursors",  "home/.icons/Mine/cursors"};
  for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
    snprintf(p, sizeof p, "mkdir -p '%s/%s'", root, dirs[i]);
    if (system(p) != 0) {
      printf("  mkdir failed\n");
    }
  }
  snprintf(p, sizeof p, "%s/share/icons/Pix/index.theme", root);
  put(p, "[Icon Theme]\nName=Pix\nDirectories=x\n");
  snprintf(p, sizeof p, "%s/share/icons/Both/index.theme", root);
  put(p, "[Icon Theme]\nName=Both\nDirectories=\n");
  char home[300], data[300];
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
  snprintf(p, sizeof p, "rm -rf '%s'", root);
  if (system(p) != 0) {
    printf("  couldn't remove %s\n", root);
  }
  char q[64], u[64];
  ctui_wm_look_quote("it's", q, sizeof q);
  ctui_wm_look_unquote("'SF Pro Text  10'\n", u, sizeof u);
  char n[16];
  ctui_wm_look_unquote("24\n", n, sizeof n);
  CTUI_TEST_ASSERT(strcmp(q, "'it\\'s'") == 0 &&
                       strcmp(u, "SF Pro Text  10") == 0 &&
                       strcmp(n, "24") == 0 &&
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
  FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
  if (f) {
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
          f);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
  CTUI_WM_XKB x;
  CTUI_TEST_ASSERT(ctui_wm_xkb_load(&x, path) == 0 && x.n_layouts == 2 &&
                       x.n_variants == 2 && x.n_options == 1,
                   "the list's sections read (an option group isn't one)");
  unlink(path);
  const CTUI_WM_XKB_ITEM *v =
      ctui_wm_xkb_find(x.variants, x.n_variants, "nodeadkeys", "de");
  CTUI_TEST_ASSERT(
      v && strcmp(v->desc, "German (no dead keys)") == 0 &&
          !ctui_wm_xkb_find(x.variants, x.n_variants, "nodeadkeys", "us"),
      "a variant belongs to its layout");
  CTUI_TEST_ASSERT(strcmp(x.options[0].of, "Caps Lock behavior") == 0,
                   "an option knows its group");
  char d[160];
  CTUI_TEST_ASSERT(ctui_wm_xkb_describe_layout(&x, "us, de", d, sizeof d) ==
                           0 &&
                       strcmp(d, "English (US), German") == 0,
                   "layouts described");
  CTUI_TEST_ASSERT(ctui_wm_xkb_describe_layout(&x, "us,xx", d, sizeof d) ==
                           -1 &&
                       strcmp(d, "no layout \"xx\"") == 0,
                   "an unknown one named");
  CTUI_TEST_ASSERT(ctui_wm_xkb_describe_variant(&x, "us,de", ",nodeadkeys", d,
                                                sizeof d) == 0 &&
                       strcmp(d, "German (no dead keys)") == 0,
                   "variants go with the layouts, empty = the default");
  CTUI_TEST_ASSERT(
      ctui_wm_xkb_describe_variant(&x, "us", "nodeadkeys", d, sizeof d) == -1 &&
          ctui_wm_xkb_describe_variant(&x, "us", ",intl", d, sizeof d) == -1,
      "a variant of another layout, or past the layouts: no");
  CTUI_TEST_ASSERT(
      ctui_wm_xkb_describe_options(&x, "caps:escape", d, sizeof d) == 0 &&
          ctui_wm_xkb_describe_options(&x, "caps", d, sizeof d) == -1,
      "options: a group's name isn't one");
  CTUI_TEST_ASSERT(ctui_wm_xkb_describe_layout(&x, "", d, sizeof d) == 0 &&
                       d[0] == '\0',
                   "empty is the default");
  ctui_wm_xkb_free(&x);

  if (ctui_wm_xkb_load(&x, NULL) == 0) {
    CTUI_TEST_ASSERT(ctui_wm_xkb_describe_layout(&x, "de", d, sizeof d) == 0 &&
                         strcmp(d, "German") == 0,
                     "the system's evdev.lst: de is German");
    ctui_wm_xkb_free(&x);
  } else {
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
