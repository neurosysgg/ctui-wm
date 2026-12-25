#ifndef CTUI_WM_SETTINGS_INTERNAL_H
#define CTUI_WM_SETTINGS_INTERNAL_H

/* ctui-settings' screen, shared between its translation units (main.c
 * and the rest of apps/settings/ui/). Private: only ui/ includes this; the
 * models beside it (apps/settings/NAME.h) are what the tests see. */

#include "app/appshell.h"
#include "base/config.h"
#include "base/hub.h"
#include "base/hubconn.h"
#include "base/jsonedit.h"
#include "base/spawn.h"
#include "compositor/outman.h"
#include "keys.h"
#include "live.h"
#include "look.h"
#include "rules.h" /* the river plugin's: "wm" checked as it will be */
#include "settings.h"
#include "system.h"
#include "wmrules.h"
#include "xdg/ini.h"
#include "xdg/mime.h"
#include "xkb.h"
#include "zones.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/form.h"
#include "widgets/table.h"
#include "widgets/tabs.h"

#include <stddef.h>

#define SIDEBAR 20
#define SAVE_MS 700
#define MAX_PAGES 32
#define MAX_ROWS CTUI_WM_SET_MAX_ROWS
#define HEADER 3 /* the page's title, its line, a blank */

/* the screen's whole state (below) */
typedef struct SETTINGS_UI SETTINGS_UI;

typedef struct {
  const CTUI_WM_SETTINGS_PAGE *def;
  CTUI_FORM_ROW rows[MAX_ROWS];
  CTUI_ENTRY entries[MAX_ROWS];
  char texts[MAX_ROWS][CTUI_WM_SET_TEXT_CAP];
  char hints[MAX_ROWS][200];
  unsigned char dirty[MAX_ROWS];
  unsigned char absent[MAX_ROWS]; /* an `inside` row, its object not there */
  CTUI_FORM form;
} PAGE;

/* --- main.c: the sidebar, the status line, the widgets --- */

PAGE *ctui_wm_settings_cur_page(SETTINGS_UI *ui);
void ctui_wm_settings_status(SETTINGS_UI *ui, int err, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

/* --- rows.c: the rows' hints and checks, saving --- */

int ctui_wm_settings_layout_row(const PAGE *page);
int ctui_wm_settings_xkb_check(CTUI_WM_CHECK check);
void ctui_wm_settings_refresh(SETTINGS_UI *ui, PAGE *page);
void ctui_wm_settings_show_all(SETTINGS_UI *ui, const char *text,
                               int keep_dirty);
int ctui_wm_settings_commit(SETTINGS_UI *ui, const char *text, const char *cur,
                            const char *held);
void ctui_wm_settings_save_now(SETTINGS_UI *ui);
void ctui_wm_settings_changed(SETTINGS_UI *ui, PAGE *page, int i);

/* --- dialog.c: the dialog, a box over the page, a form in one --- */

/* the buttons' end: a pointer, whatever the libc's NULL is (glibc,
 * musl); `sentinel` has the compiler check every call ends with it */
#define DLG_END ((const char *)NULL)

typedef struct {
  int open;
  const char *title;
  CTUI_FORM form;
  int save_row;         /* its Save button; Cancel is the row after it */
  char title_text[160]; /* title, copied */
  void (*save)(SETTINGS_UI *ui);  /* Save pressed, or Enter in an entry */
  void (*hints)(SETTINGS_UI *ui); /* the rows' hints, before each draw */
  int x, y, w, h;
} BOX;

void ctui_wm_settings_dialog_open(SETTINGS_UI *ui, const char *title,
                                  void (*done)(SETTINGS_UI *ui, int), int focus,
                                  ...) __attribute__((sentinel));
void ctui_wm_settings_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_dlg_result(SETTINGS_UI *ui, int what);
int ctui_wm_settings_section_off_ask(SETTINGS_UI *ui, PAGE *page, int i);
void ctui_wm_settings_draw_box(SETTINGS_UI *ui, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int x, int y, int w,
                               int h, const char *title, const char *hint);
void ctui_wm_settings_box_open(SETTINGS_UI *ui, const char *title,
                               CTUI_FORM_ROW *rows, int count, int save_row,
                               void (*save)(SETTINGS_UI *ui),
                               void (*hints)(SETTINGS_UI *ui));
int ctui_wm_settings_box_key(SETTINGS_UI *ui,
                             const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_settings_box_mouse(SETTINGS_UI *ui,
                               const CTUI_MOUSE_EVENT_DATA *mouse);
void ctui_wm_settings_box_form_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_box_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* --- picker.c: xkb's list for a keyboard row, or any list to pick from --- */

typedef struct {
  int open;
  PAGE *page;
  int row;
  CTUI_WM_CHECK check;
  const CTUI_WM_XKB_ITEM *items;
  int n;
  int *shown; /* the items matching the filter */
  int count;
  char layout[64]; /* a variant's */
  char filter_buf[64];
  CTUI_ENTRY filter;
  CTUI_TABLE table;
  int x, y, w, h; /* the box, from the last render */
  char title[96];
  /* set: a pick goes here instead of into a keyboard row */
  void (*chosen)(SETTINGS_UI *ui, const char *name);
} PICKER;

void ctui_wm_settings_pick_open(SETTINGS_UI *ui, PAGE *page, int row);
void ctui_wm_settings_pick_show(SETTINGS_UI *ui, const char *now);
void ctui_wm_settings_pick_close(SETTINGS_UI *ui);
void ctui_wm_settings_pick_table_layout(CTUI_WIDGET *self,
                                        CTUI_COMPOSITOR *comp);
void ctui_wm_settings_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
int ctui_wm_settings_pick_key(SETTINGS_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_settings_pick_mouse(SETTINGS_UI *ui,
                                const CTUI_MOUSE_EVENT_DATA *mouse);

/* --- page_lists.c: keys, window rules --- */

/* the rule editor's choices: the config's zones (by name, any screen's)
 * and screens, "default" first */
#define MAX_NAMES 32

void ctui_wm_settings_add_name(char (*names)[64], const char **opts, int *count,
                               const char *name);
void ctui_wm_settings_list_commit(SETTINGS_UI *ui,
                                  char *(*write)(SETTINGS_UI *ui,
                                                 const char *text, char *err,
                                                 size_t cap));
void ctui_wm_settings_key_action_ask(SETTINGS_UI *ui, const char *key,
                                     const char *action, const char *problem);
int ctui_wm_settings_keys_key(SETTINGS_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress);
void ctui_wm_settings_rule_edit(SETTINGS_UI *ui, int index);
int ctui_wm_settings_rules_key(SETTINGS_UI *ui,
                               const CTUI_KEYPRESS_EVENT_DATA *keypress);
void ctui_wm_settings_lists_init(SETTINGS_UI *ui);
void ctui_wm_settings_lists_free(SETTINGS_UI *ui);

/* --- page_displays.c --- */

void ctui_wm_settings_saved_load(SETTINGS_UI *ui, const CTUI_JSON *doc);
void ctui_wm_settings_disp_open(SETTINGS_UI *ui);
void ctui_wm_settings_disp_edit(SETTINGS_UI *ui, int i);
int ctui_wm_settings_disp_key(SETTINGS_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress);
void ctui_wm_settings_displays_init(SETTINGS_UI *ui);
void ctui_wm_settings_displays_free(SETTINGS_UI *ui);

/* --- page_system.c: the supervisor's services over the hub, default
 * apps, autostart, date & time --- */

enum { LIVE_N = 5 };

typedef struct {
  SETTINGS_UI *ui; /* whose (the table's ctx is live: its cells) */
  CTUI_WM_LIVE live;
  CTUI_TABLE table;
  CTUI_WM_HUBCONN conn;
  CTUI_WIDGET owner; /* the hub connection's (its handlers run as it) */
  int started;
} LIVE_PAGE;

int ctui_wm_settings_live_of(const PAGE *page);
void ctui_wm_settings_live_fix(SETTINGS_UI *ui, int slot, int dir);
void ctui_wm_settings_live_controls(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_live_start(SETTINGS_UI *ui, int slot);
void ctui_wm_settings_live_send(SETTINGS_UI *ui, int slot, const char *verb);
int ctui_wm_settings_live_key(SETTINGS_UI *ui, int slot,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_settings_in_path(const char *name);
int ctui_wm_settings_spawn_detached(const char *prog);
int ctui_wm_settings_system_key(SETTINGS_UI *ui, CTUI_WM_SET_PAGE_KIND kind,
                                const CTUI_KEYPRESS_EVENT_DATA *keypress);
CTUI_TABLE *ctui_wm_settings_system_table(SETTINGS_UI *ui,
                                          CTUI_WM_SET_PAGE_KIND kind);
void ctui_wm_settings_system_read(SETTINGS_UI *ui, CTUI_WM_SET_PAGE_KIND kind);
void ctui_wm_settings_system_init(SETTINGS_UI *ui);
void ctui_wm_settings_system_free(SETTINGS_UI *ui);

/* --- page_look.c: appearance --- */

enum {
  LK_H1,
  LK_STYLE,
  LK_G1,
  LK_H2,
  LK_GTK,
  LK_ICONS,
  LK_CURSOR,
  LK_SIZE,
  LK_G2,
  LK_H3,
  LK_FONT,
  LK_MONO,
  LK_ROWS
};

typedef struct {
  int read, have_gsettings;
  char **names[3]; /* gtk, icons, cursors: the installed */
  const char **opts[3];
  int opt_count[3];
  char cur[3][128]; /* what's set, installed or not */
  char font[128], mono[128];
  CTUI_ENTRY fe, me;
  CTUI_FORM_ROW rows[LK_ROWS];
  CTUI_FORM form;
} LOOK_PAGE;

void ctui_wm_settings_look_read(SETTINGS_UI *ui);
void ctui_wm_settings_look_changed(SETTINGS_UI *ui, int row);
int ctui_wm_settings_look_key(SETTINGS_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress);
void ctui_wm_settings_look_free(SETTINGS_UI *ui);

/* --- page_zones.c --- */

void ctui_wm_settings_zones_load(SETTINGS_UI *ui, const CTUI_JSON *doc);
void ctui_wm_settings_zone_crumb(SETTINGS_UI *ui, char *out, size_t cap);
void ctui_wm_settings_zone_open(SETTINGS_UI *ui, int i);
void ctui_wm_settings_zone_into(SETTINGS_UI *ui, int i);
void ctui_wm_settings_zone_settings(SETTINGS_UI *ui, int i);
int ctui_wm_settings_zones_key(SETTINGS_UI *ui,
                               const CTUI_KEYPRESS_EVENT_DATA *keypress);
void ctui_wm_settings_zones_init(SETTINGS_UI *ui);
void ctui_wm_settings_zones_free(SETTINGS_UI *ui);

/* --- the pages' own state --- */

/* page_displays.c: the saved setups, the edit box */
#define MAX_SAVED 16
#define MAX_MODES 128
/* the edit box */
enum {
  DE_ON,
  DE_MODE,
  DE_SCALE,
  DE_X,
  DE_Y,
  DE_ROT,
  DE_VRR,
  DE_GAP,
  DE_APPLY,
  DE_CANCEL,
  DE_ROWS
};

typedef struct {
  /* what disp_write() writes: a head's setup, by name */
  const CTUI_WM_OUTPUT_CFG *write_cfg;
  const char *write_name;
  struct {
    char name[64];
    CTUI_WM_OUTPUT_CFG c;
  } saved[MAX_SAVED];
  int saved_count;
  struct {
    char name[64];
    CTUI_WM_OUTHEAD head; /* as it was (its modes copied below) */
    CTUI_WM_OUTMODE modes[MAX_MODES];
    char mode_text[MAX_MODES][48];
    const char *mode_opts[MAX_MODES];
    char scale_text[8][16];
    const char *scale_opts[8];
    double scale_val[8];
    int scale_count;
    char xbuf[16], ybuf[16];
    CTUI_ENTRY xe, ye;
    CTUI_FORM_ROW rows[DE_ROWS];
    char title[96];
    char problem[160];
    /* the try: every head as it was, to go back to */
    CTUI_WM_OUTPUT_CFG before[16];
    char before_names[16][64];
    int before_count;
    CTUI_WM_OUTPUT_CFG tried;
    int countdown;
    CTUI_TIMER *timer;
  } de;
} DISP_PAGE;

/* page_lists.c: the key dialog, the rule editor */
/* the rule editor */
enum {
  RE_APP,
  RE_FRAME,
  RE_FLOAT,
  RE_ZONE,
  RE_OUTPUT,
  RE_GAP,
  RE_SAVE,
  RE_CANCEL,
  RE_ROWS
};

typedef struct {
  const char *write_key, *write_action; /* what key_write() writes */
  char edit_key[256];                   /* the key the action dialog is about */
  CTUI_WM_RULES_OP rule_op;
  int rule_at;
  int del_rule;
  struct {
    int index; /* the rule edited; -1 = a new one */
    char app[128];
    CTUI_ENTRY app_entry;
    CTUI_FORM_ROW rows[RE_ROWS];
    char problem[128];
  } re;
} LISTS_PAGE;

/* page_system.c: default apps, autostart, date & time */
/* the mouse page's editor box: a button's mapping, a DPI level's value */
enum { MB_DOES, MB_KEY, MB_GAP, MB_SAVE, MB_CANCEL, MB_ROWS };

typedef struct {
  int lv_forget; /* the row a confirm is about */
  struct {
    int row; /* the live row edited (a button or a level) */
    int level;
    CTUI_FORM_ROW rows[MB_ROWS];
    const char *opts[7];
    char factory[80];
    char text[64];
    char problem[96];
    CTUI_ENTRY entry;
  } mb;
  CTUI_WM_APPS apps;
  int apps_read;
  CTUI_TABLE def_table, auto_table, time_table;
  int shown[3]; /* defaults, autostart, time: read once shown */
  CTUI_WM_AUTOSTART *autos;
  int auto_count;
  CTUI_WM_TIMEINFO time;
  CTUI_WM_XKB_ITEM pick_items[128]; /* a picker over apps / zones */
  char *zone_names_all;             /* timedatectl list-timezones' output */
  CTUI_WM_XKB_ITEM *tz_items;       /* its lines, to pick from */
  int tz_cap;
  int def_kind;
} SYSTEM_PAGE;

/* page_zones.c: the zones and widgets, their edits, the boxes */
/* an edit of the listed widgets */
enum { Z_SWAP, Z_REMOVE, Z_INSERT, Z_SIZE };
/* the zone settings box's rows */
enum { ZS_LAYER, ZS_RESERVE, ZS_WINDOWS, ZS_SHARED, ZS_FACE, ZS_GAP, ZS_N };
typedef struct {
  CTUI_WM_ZONE_LIST zones;
  CTUI_WM_WIDGET_LIST widgets;
  CTUI_WM_ZPATH at;            /* the widget whose children are listed */
  int back[CTUI_WM_ZPATH_MAX]; /* the selection one level up */
  int op, i;                   /* the edit (Z_*), its widget */
  char size[256];
  CTUI_JSON widget; /* Z_INSERT's */
  /* adding: the kind picked, then (if it needs one) its value asked */
  CTUI_WM_XKB_ITEM kind_items[32];
  const CTUI_WM_WIDGET_KIND *add_kind;
  CTUI_JSON add_vals[2];
  char *add_keys[2];
  /* a new zone being made: its screen and name, then the widget picked
   * for it */
  int zone_new;
  char zone_new_screen[64], zone_new_name[64];
  char del_screen[64], del_zone[64];
  char screen_new[64];
  /* a widget's options box */
  struct {
    CTUI_WM_ZPATH at;
    int container, i;
    CTUI_WM_WIDGET_OPT opts[CTUI_WM_WIDGET_OPTS];
    int n;
    CTUI_FORM_ROW rows[CTUI_WM_WIDGET_OPTS + 5];
    CTUI_ENTRY entries[CTUI_WM_WIDGET_OPTS];
    char texts[CTUI_WM_WIDGET_OPTS][512];
    int add_row, save_row;
    char title[160];
    char new_key[64], new_value[512];
  } wo;
  /* the zone settings box: its rows are settings (settings.h) bound to
   * the zone's paths, written on Save */
  struct {
    char screen[64], zone[64];
    CTUI_WM_SETTING s[ZS_N];
    int use[ZS_N]; /* the row applies to this zone */
    int map[ZS_N]; /* the form row of setting i, -1 */
    CTUI_FORM_ROW rows[ZS_N + 3];
    CTUI_FORM_ROW srows[ZS_N]; /* the settings' own rows */
    CTUI_ENTRY entries[ZS_N];
    char texts[ZS_N][CTUI_WM_SET_TEXT_CAP];
    int shown[ZS_N]; /* the values when it opened */
    char hints[ZS_N][160];
    int n, save;
    char title[160];
  } zs;
} ZONES_PAGE;

/* the screen's whole state: one, made in main(), handed to every function
 * here as `ui` (callbacks find it in their widget's userdata, the hub
 * connections' owner widgets, the tables' ctx) */
struct SETTINGS_UI {
  CTUI_WM_APPSHELL sh;
  CTUI_APP app;
  CTUI_WM_XKB xkb;
  CTUI_WM_SETTINGS_CHOICES choices; /* the choice rows' options */
  PAGE pages[MAX_PAGES];
  int page_count;
  CTUI_TABS_ITEM side_items[2 * MAX_PAGES];
  int side_page[2 * MAX_PAGES]; /* a sidebar item's page, -1 */
  CTUI_TABS side;
  int in_page;
  char status[512];
  int status_err;
  CTUI_TIMER *save_timer;
  CTUI_WIDGET side_w, rule_w, page_w, form_w, status_w, pick_w, pick_table_w,
      dlg_w, list_w;
  /* dialog.c: the question, the box */
  CTUI_DIALOG dlg;
  char dlg_title[160];
  char dlg_text[1024];
  void (*dlg_done)(SETTINGS_UI *ui, int pick);
  char dlg_buf[256]; /* the dialog's entry, for a question that takes a text */
  CTUI_ENTRY dlg_entry;
  struct {
    PAGE *page;
    int row;
  } off; /* the section a "turn it off?" is about */
  BOX box;
  CTUI_WIDGET box_w, box_form_w;
  PICKER pick;
  /* the list pages */
  CTUI_WM_KEYS keys;
  CTUI_WM_RULE_LIST rules;
  CTUI_TABLE keys_table, rules_table;
  char zone_names[MAX_NAMES][64], output_names[MAX_NAMES][64];
  const char *zone_opts[MAX_NAMES + 2], *output_opts[MAX_NAMES + 2];
  int zone_count, output_count;
  LISTS_PAGE lists;
  /* the displays */
  CTUI_WM_OUTMAN *om;
  char om_err[256];
  CTUI_TABLE disp_table;
  DISP_PAGE disp;
  /* the services' pages, the system's */
  LIVE_PAGE lv[LIVE_N];
  int time_ok;
  SYSTEM_PAGE sys;
  /* appearance */
  LOOK_PAGE look;
  char wm_cursor[128]; /* the config's "wm" "cursor" and "cursor_size" */
  int wm_cursor_size;
  /* the zones */
  CTUI_TABLE zones_table, widgets_table;
  int zlevel;
  int zone_sel; /* the zone whose widgets are shown */
  ZONES_PAGE zn;
};

/* the state a widget of its own belongs to: for those whose data is their
 * dialog, table or form (the others' data is ui itself) */
#define SETTINGS_UI_OF(self, member)                                           \
  ((SETTINGS_UI *)((char *)(self) - offsetof(SETTINGS_UI, member)))

/* --- draw.c: layout and drawing --- */

void ctui_wm_settings_side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_rule_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_page_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_form_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_rule_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* --- input.c --- */

int ctui_wm_settings_on_key(CTUI_WIDGET *self, CTUI_EVENT *event);
int ctui_wm_settings_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event);

#endif
