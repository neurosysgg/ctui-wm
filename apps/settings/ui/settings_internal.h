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

extern CTUI_WM_APPSHELL g_sh;
extern CTUI_WM_XKB g_xkb;
extern PAGE g_pages[MAX_PAGES];
extern int g_page_count;
extern CTUI_TABS g_side;
extern int g_in_page;
extern char g_status[512];
extern int g_status_err;
extern CTUI_TIMER *g_save_timer;
extern CTUI_WIDGET g_side_w, g_rule_w, g_page_w, g_form_w, g_status_w, g_pick_w,
    g_pick_table_w, g_dlg_w, g_list_w;

PAGE *ctui_wm_settings_cur_page(void);
void ctui_wm_settings_status(int err, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* --- rows.c: the rows' hints and checks, saving --- */

int ctui_wm_settings_layout_row(const PAGE *p);
int ctui_wm_settings_xkb_check(CTUI_WM_CHECK c);
void ctui_wm_settings_refresh(PAGE *p);
void ctui_wm_settings_show_all(const char *text, int keep_dirty);
int ctui_wm_settings_commit(const char *text, const char *cur,
                            const char *held);
void ctui_wm_settings_save_now(void);
void ctui_wm_settings_changed(PAGE *p, int i);

/* --- dialog.c: the dialog, a box over the page, a form in one --- */

/* the buttons' end: a pointer, whatever the libc's NULL is (glibc,
 * musl); `sentinel` has the compiler check every call ends with it */
#define DLG_END ((const char *)NULL)

typedef struct {
  int open;
  const char *title;
  CTUI_FORM form;
  int save_row;        /* its Save button; Cancel is the row after it */
  void (*save)(void);  /* Save pressed, or Enter in an entry */
  void (*hints)(void); /* the rows' hints, before each draw */
  int x, y, w, h;
} BOX;

extern CTUI_DIALOG g_dlg;
extern char g_dlg_text[1024];
extern void (*g_dlg_done)(int pick);
extern char g_dlg_buf[256];
extern CTUI_ENTRY g_dlg_entry;
extern BOX g_box;
extern CTUI_WIDGET g_box_w, g_box_form_w;

void ctui_wm_settings_dialog_open(const char *title, void (*done)(int),
                                  int focus, ...) __attribute__((sentinel));
void ctui_wm_settings_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_dlg_result(int what);
int ctui_wm_settings_section_off_ask(PAGE *p, int i);
void ctui_wm_settings_draw_box(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int x,
                               int y, int w, int h, const char *title,
                               const char *hint);
void ctui_wm_settings_box_open(const char *title, CTUI_FORM_ROW *rows,
                               int count, int save_row, void (*save)(void),
                               void (*hints)(void));
int ctui_wm_settings_box_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_settings_box_mouse(const CTUI_MOUSE_EVENT_DATA *m);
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
  void (*chosen)(const char *name);
} PICKER;

extern PICKER g_pick;

void ctui_wm_settings_pick_open(PAGE *p, int row);
void ctui_wm_settings_pick_show(const char *now);
void ctui_wm_settings_pick_close(void);
void ctui_wm_settings_pick_table_layout(CTUI_WIDGET *self,
                                        CTUI_COMPOSITOR *comp);
void ctui_wm_settings_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
int ctui_wm_settings_pick_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_settings_pick_mouse(const CTUI_MOUSE_EVENT_DATA *m);

/* --- page_lists.c: keys, window rules --- */

/* the rule editor's choices: the config's zones (by name, any screen's)
 * and screens, "default" first */
#define MAX_NAMES 32

extern CTUI_WM_KEYS g_keys;
extern CTUI_WM_RULE_LIST g_rules;
extern CTUI_TABLE g_keys_table, g_rules_table;
extern char g_zone_names[MAX_NAMES][64], g_output_names[MAX_NAMES][64];
extern const char *g_zone_opts[MAX_NAMES + 2], *g_output_opts[MAX_NAMES + 2];
extern int g_zone_count, g_output_count;

void ctui_wm_settings_add_name(char (*names)[64], const char **opts, int *count,
                               const char *name);
void ctui_wm_settings_list_commit(char *(*write)(const char *text, char *err,
                                                 size_t cap));
void ctui_wm_settings_key_action_ask(const char *key, const char *action,
                                     const char *problem);
int ctui_wm_settings_keys_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
void ctui_wm_settings_rule_edit(int index);
int ctui_wm_settings_rules_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
void ctui_wm_settings_lists_init(void);
void ctui_wm_settings_lists_free(void);

/* --- page_displays.c --- */

extern CTUI_WM_OUTMAN *g_om;
extern char g_om_err[256];
extern CTUI_TABLE g_disp_table;

void ctui_wm_settings_saved_load(const CTUI_JSON *doc);
void ctui_wm_settings_disp_open(void);
void ctui_wm_settings_disp_edit(int i);
int ctui_wm_settings_disp_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
void ctui_wm_settings_displays_init(void);
void ctui_wm_settings_displays_free(void);

/* --- page_system.c: the supervisor's services over the hub, default
 * apps, autostart, date & time --- */

enum { LIVE_N = 5 };

typedef struct {
  CTUI_WM_LIVE live;
  CTUI_TABLE table;
  CTUI_WM_HUBCONN conn;
  CTUI_WIDGET owner; /* the hub connection's (its handlers run as it) */
  int started;
} LIVE_PAGE;

extern LIVE_PAGE g_lv[LIVE_N];
extern int g_time_ok;

int ctui_wm_settings_live_of(const PAGE *p);
void ctui_wm_settings_live_fix(int k, int dir);
void ctui_wm_settings_live_controls(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_settings_live_start(int k);
void ctui_wm_settings_live_send(int k, const char *verb);
int ctui_wm_settings_live_key(int k, const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_settings_in_path(const char *name);
int ctui_wm_settings_spawn_detached(const char *prog);
int ctui_wm_settings_system_key(CTUI_WM_SET_PAGE_KIND kind,
                                const CTUI_KEYPRESS_EVENT_DATA *kp);
CTUI_TABLE *ctui_wm_settings_system_table(CTUI_WM_SET_PAGE_KIND kind);
void ctui_wm_settings_system_read(CTUI_WM_SET_PAGE_KIND kind);
void ctui_wm_settings_system_init(void);
void ctui_wm_settings_system_free(void);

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

extern LOOK_PAGE g_look;

void ctui_wm_settings_look_read(void);
void ctui_wm_settings_look_changed(int row);
int ctui_wm_settings_look_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
void ctui_wm_settings_look_free(void);

/* --- page_zones.c --- */

extern CTUI_TABLE g_zones_table, g_widgets_table;
extern int g_zlevel;
extern int g_zone_sel;

void ctui_wm_settings_zones_load(const CTUI_JSON *doc);
void ctui_wm_settings_zone_crumb(char *out, size_t cap);
void ctui_wm_settings_zone_open(int i);
void ctui_wm_settings_zone_into(int i);
void ctui_wm_settings_zone_settings(int i);
int ctui_wm_settings_zones_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
void ctui_wm_settings_zones_init(void);
void ctui_wm_settings_zones_free(void);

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

int ctui_wm_settings_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_settings_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);

#endif
