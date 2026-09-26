/* ctui-settings (apps/settings/): the pages' rows against the config
 * they write -- every value a page can write is one the reader of that
 * key accepts (the river plugin's input loader, the config's own) -- the
 * binding's show / write round trip, and xkb's rules list. */
#define _GNU_SOURCE /* mkstemp */
#include "settings/settings.h"
#include "settings/xkb.h"

#include "config.h"
#include "input.h" /* plugins/river's */
#include "rules.h"
#include "jsonedit.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
  char err[256];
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
  int all_ok = 1, cases = 0;
  char err[256] = "";
  CTUI_WM_JSON *base = ctui_wm_json_parse(BASE, NULL, 0);
  ctui_wm_settings_screens(base); /* the SCREEN rows: DP-1 */
  ctui_wm_json_free(base);
  for (int k = 0; k < ctui_wm_settings_page_count; k++) {
    const CTUI_WM_SETTINGS_PAGE *pg = &ctui_wm_settings_pages[k];
    ROWS r;
    ctui_wm_settings_rows(pg->settings, pg->count, r.rows, r.entries,
                          r.texts);
    for (int i = 0; i < pg->count; i++) {
      const CTUI_WM_SETTING *s = &pg->settings[i];
      CTUI_FORM_ROW *row = &r.rows[i];
      int variants = s->kind == CTUI_WM_SET_NUMBER ? 2
                     : row->kind == CTUI_FORM_CHOICE ? row->option_count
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
      titled &= (!s->inside || (s->path[0] && s->path[1])) &&
                s->needs <= i &&
                (!s->needs ||
                 pg->settings[s->needs - 1].kind == CTUI_WM_SET_SECTION);
    }
  }
  CTUI_TEST_ASSERT(fit, "every page fits the app's rows");
  CTUI_TEST_ASSERT(titled, "every page has its group, title and line, and "
                           "rows needing a section name an earlier one");
}

static void test_round_trip(void) {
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
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, NULL, 0);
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
  ctui_wm_settings_rows(kb->settings, kb->count, r.rows, r.entries, r.texts);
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
  ctui_wm_settings_hint(&kb->settings[rate], &r.rows[rate], hint,
                        sizeof hint);
  CTUI_TEST_ASSERT(strcmp(hint, "/s") == 0, "a set one its unit");

  /* only what's dirty is written: the rate back to river's default goes */
  memset(r.dirty, 0, sizeof r.dirty);
  r.rows[rate].value = 40;
  r.dirty[rate] = 1;
  char err[256];
  char *out = ctui_wm_settings_write(text, kb->settings, r.rows, r.dirty,
                                     kb->count, err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"keyboard\": { \"layout\": \"de\" "
                                      "},\n") &&
                       strstr(out, "    // mine\n"),
                   "the default removes the key, the rest untouched");
  free(out);

  const CTUI_WM_SETTINGS_PAGE *pt = &ctui_wm_settings_pages[pages[1]];
  ctui_wm_settings_rows(pt->settings, pt->count, r.rows, r.entries, r.texts);
  int speed = -1, profile = -1, natural = -1;
  for (int i = 0; i < pt->count; i++) {
    ctui_wm_settings_show(doc, &pt->settings[i], &r.rows[i]);
    const char *l = pt->settings[i].label;
    speed = strcmp(l, "Speed") == 0 ? i : speed;
    profile = strcmp(l, "Acceleration") == 0 ? i : profile;
    natural = strcmp(l, "Natural scrolling") == 0 ? i : natural;
  }
  CTUI_TEST_ASSERT(r.rows[speed].value == -50 &&
                       strcmp(r.rows[profile].options[r.rows[profile].value],
                              "flat") == 0 &&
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
  ctui_wm_settings_rows(id->settings, id->count, r.rows, r.entries, r.texts);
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
    on = ctui_wm_settings_write(out, id->settings, r.rows, r.dirty,
                                id->count, err, sizeof err);
  }
  CTUI_TEST_ASSERT(on && strstr(on, "\"idle\": {}"), "on again: an empty one");
  free(on);
  free(out);
  ctui_wm_json_free(doc);
}

/* the ctui-wm pages' kinds: screens to pick from, colours checked, a
 * service's settings never switching it on, what turning one off takes */
static void test_desktop(void) {
  const char *text = "{\n"
                     "  \"screens\": { \"DP-1\": {}, \"HDMI-A-1\": {} },\n"
                     "  \"launcher\": { \"screen\": \"HDMI-A-1\", "
                     "\"pinned\": [\"a\"] },\n"
                     "}\n";
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, NULL, 0);
  ctui_wm_settings_screens(doc);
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
  ctui_wm_settings_rows(pg->settings, pg->count, r.rows, r.entries, r.texts);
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
  char err[256];
  char *out = ctui_wm_settings_write(text, pg->settings, r.rows, r.dirty,
                                     pg->count, err, sizeof err);
  CTUI_TEST_ASSERT(out && strstr(out, "\"screen\": \"DP-1\"") &&
                       !strstr(out, "notifications"),
                   "written into its service, never switching one on");
  free(out);
  char why[128];
  CTUI_TEST_ASSERT(ctui_wm_settings_check(&pg->settings[color], "#5E81ac",
                                          why, sizeof why) == 0 &&
                       ctui_wm_settings_check(&pg->settings[color], "#5e81a",
                                              why, sizeof why) == -1 &&
                       ctui_wm_settings_check(&pg->settings[color], "blue",
                                              why, sizeof why) == -1,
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
  ctui_wm_json_free(doc);
}

static void test_xkb(void) {
  char path[] = "/tmp/settings-xkb-XXXXXX";
  int fd = mkstemp(path);
  FILE *f = fdopen(fd, "w");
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
  CTUI_WM_XKB x;
  CTUI_TEST_ASSERT(ctui_wm_xkb_load(&x, path) == 0 && x.n_layouts == 2 &&
                       x.n_variants == 2 && x.n_options == 1,
                   "the list's sections read (an option group isn't one)");
  unlink(path);
  const CTUI_WM_XKB_ITEM *v =
      ctui_wm_xkb_find(x.variants, x.n_variants, "nodeadkeys", "de");
  CTUI_TEST_ASSERT(v && strcmp(v->desc, "German (no dead keys)") == 0 &&
                       !ctui_wm_xkb_find(x.variants, x.n_variants,
                                         "nodeadkeys", "us"),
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
  CTUI_TEST_ASSERT(ctui_wm_xkb_describe_variant(&x, "us,de", ",nodeadkeys",
                                                d, sizeof d) == 0 &&
                       strcmp(d, "German (no dead keys)") == 0,
                   "variants go with the layouts, empty = the default");
  CTUI_TEST_ASSERT(ctui_wm_xkb_describe_variant(&x, "us", "nodeadkeys", d,
                                                sizeof d) == -1 &&
                       ctui_wm_xkb_describe_variant(&x, "us", ",intl", d,
                                                    sizeof d) == -1,
                   "a variant of another layout, or past the layouts: no");
  CTUI_TEST_ASSERT(ctui_wm_xkb_describe_options(&x, "caps:escape", d,
                                                sizeof d) == 0 &&
                       ctui_wm_xkb_describe_options(&x, "caps", d,
                                                    sizeof d) == -1,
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
  test_xkb();
  ctui_log_shutdown();
  return ctui_test_summary();
}
