#ifndef CTUI_WM_WEB_BROWSER_INTERNAL_H
#define CTUI_WM_WEB_BROWSER_INTERNAL_H

/* ctui-web's page view: its state and the functions its files share
 * (browser.c: the state, going places, the app; br_draw.c: the chrome
 * drawn and laid out; br_menus.c: the menu bar and its drop-downs;
 * br_input.c: keys and the pointer; br_privacy.c: the boxes asking about
 * cookies and forms sent in the clear; br_logins.c: saved logins filled
 * in; br_tabs.c: the tabs, their row). Private: nothing outside
 * apps/web/ui/ includes this. */

#include "bookmarks.h"
#include "home.h"
#include "inspector.h"
#include "menus.h"
#include "recent.h"
#include "results.h"

#include "app/appshell.h"
#include "base/plugin.h"
#include "base/sites.h"
#include "look/control.h"
#include "look/drawn.h"
#include "web/cache.h"
#include "web/cookies.h"
#include "web/fetch.h"
#include "web/page.h"
#include "web/url.h"
#include "web/userstyles.h"
#include "webview/iframes.h"
#include "webview/pagectl.h"
#include "webview/pagelook.h"
#include "webview/panes.h"
#include "webview/scripts.h"
#include "webview/webview.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"

#include <stdint.h>

enum { BTN_BACK, BTN_FWD, BTN_LOAD, BTNS };
#define BTN_COLS 2
#define ADDR_COL (BTNS * BTN_COLS + 1)

/* the drawn chrome's: labelled buttons two rows high (the pictogram, the
 * label), "Location:" on the row below them, the throbber at the right of
 * all three; the status bar's panels */
enum { TB_BACK, TB_FWD, TB_RELOAD, TB_HOME, TB_STOP, TBS };
#define TB_COLS 9
#define TB_ROWS 2
#define CHROME_ROWS 3 /* below the menu bar: the throbber's */
#define MENU_ROWS 1
#define LOC_LABEL "Location:"
#define LOC_COL 11 /* the field's */
#define PROG_COLS 16
/* narrower than this, the one-row toolbar */
#define CHROME_MIN_COLS (TBS * TB_COLS + 30)
/* the throbber's frames (picto.h's busy logo), a tick each */
#define THROB_FRAMES 16
#define TICK_MS 125

extern CTUI_WM_APPSHELL *g_sh;
extern CTUI_APP g_app;
extern CTUI_SCREEN *g_screen; /* the app's (a nested run loop wants it) */
extern CTUI_WIDGET g_bar_w, g_page_w, g_tree_w, g_status_w;
/* a tab: its page (webview/webview.h: drawn, its pictures, frames and
 * iframes), the page's scripts, the window name a link opened it for */
typedef struct {
  CTUI_WM_WEBVIEW wv;
  CTUI_WM_SCRIPTS_SLOT scripts;
  char name[64];
} CTUI_WM_WEB_TAB;
#define CTUI_WM_WEB_TABS 32
extern CTUI_WM_WEB_TAB *g_tabs[CTUI_WM_WEB_TABS];
extern int g_ntabs;
/* the tab shown, its page */
extern CTUI_WM_WEB_TAB *g_tab;
extern CTUI_WM_WEBVIEW *g_wv;
/* the tabs' row, under the toolbar while there are two or more */
extern CTUI_WIDGET g_tabs_w;
extern CTUI_WM_VISITED g_visited; /* the pages followed (n3) */
/* the menu bar (n6): its state, the drop-down's widget and placements,
 * the user's bookmarks */
extern CTUI_WM_WEB_MENUBAR g_menus;
extern CTUI_WIDGET g_menu_w;
/* Bookmarks' folders cascaded beside it, a widget a level */
extern CTUI_WIDGET g_sub_w[CTUI_WM_WEB_SUBMENUS];
extern CTUI_DRAWN_UNDER g_menu_under[1 + CTUI_WM_WEB_SUBMENUS];
extern CTUI_WM_BOOKMARKS g_bookmarks;
extern CTUI_WM_WEB_RECENT g_recent; /* the pages visited lately (n7) */
/* the cookies (web/cookies.h; the fetcher's, which frees it) and the box
 * that asks about them and about a form sent in the clear */
extern CTUI_WM_COOKIES *g_jar;
extern CTUI_DIALOG g_dlg;
extern int g_look; /* colours from the look */
extern uint32_t g_face, g_field, g_text, g_dim, g_accent, g_accent_text;
/* the page's form controls under their text (pagectl.h); the chrome's
 * buttons, field and panels */
extern CTUI_DRAWN_UNDER g_bar_under, g_status_under;
extern int g_pressed;    /* the toolbar button held down */
extern unsigned g_frame; /* the throbber's, counting while loading */
extern int g_loading;    /* the page's fetches running, last tick */

extern char g_addr_text[4096];
extern CTUI_ENTRY g_addr;
/* the address has the keys (EDIT_ADDR), or a page's text field is
 * typed in there (EDIT_FIELD: a frame's; its label shown before it), or
 * where it is on the page (EDIT_INFIELD: g_infield drawn over it) */
enum { EDIT_NONE, EDIT_ADDR, EDIT_FIELD, EDIT_INFIELD };
extern int g_editing;
extern char g_field_label[64];
extern int g_field_secret; /* the field typed into is a password's: dots */
extern CTUI_ENTRY g_infield;
/* where the last draw put it (screen cells), cols 0: not shown */
extern int g_infield_row, g_infield_col, g_infield_cols;
extern char g_status[512];
extern int g_status_err;

/* --- browser.c --- */
void ctui_wm_web_br_status(int err, const char *fmt, ...);
void ctui_wm_web_br_title(void);
void ctui_wm_web_br_addr_follow(void);
void ctui_wm_web_br_go(const char *in);
void ctui_wm_web_br_open_outside(const char *url);
void ctui_wm_web_br_copy(const char *s);
CTUI_WM_PAGE *ctui_wm_web_br_pg(void);
void ctui_wm_web_br_open_file(void);
CTUI_WIDGET *ctui_wm_web_br_pg_w(void);
int ctui_wm_web_br_can_back(void);
int ctui_wm_web_br_can_forward(void);
int ctui_wm_web_br_page_back(void);
int ctui_wm_web_br_page_forward(void);
void ctui_wm_web_br_stop_all(void);
void ctui_wm_web_br_did(int what);
void ctui_wm_web_br_edit(int on);
void ctui_wm_web_br_hover(int link);
void ctui_wm_web_br_go_home(void);
/* a new tab's page set up like the first's (its hooks, @media) */
void ctui_wm_web_br_tab_setup(CTUI_WM_WEB_TAB *t);

/* --- br_tabs.c --- */
/* the first tab: 0, or -1 (no memory) */
int ctui_wm_web_br_tabs_init(void);
/* every tab gone, the one shown last */
void ctui_wm_web_br_tabs_free(void);
/* a new tab after the shown one, url opened in it ("" the home page),
 * shown (show) or behind; name: the window name it's for (target=), ""
 * none. Never from inside a page's own callbacks (a frame's link, a
 * script): ctui_wm_web_br_tab_later() then. Its index, -1 if it can't */
int ctui_wm_web_br_tab_open(const char *url, int show, const char *name);
/* the same once the event being handled is done (the next run of
 * ctui_wm_web_br_tabs_pending()) */
void ctui_wm_web_br_tab_later(const char *url, int show, const char *name);
/* the tabs waiting to open, opened: 1 if any did (draw) */
int ctui_wm_web_br_tabs_pending(void);
/* tab i shown (the keys to it, the address its) */
void ctui_wm_web_br_tab_show(int i);
/* tab i closed (the last one stays: q quits) */
void ctui_wm_web_br_tab_close(int i);
/* the tab shown's index */
int ctui_wm_web_br_tab_index(void);
/* what tab i is called: its page's title, else what it's loading */
const char *ctui_wm_web_br_tab_label(int i);
/* the tab whose window name is name, -1 none */
int ctui_wm_web_br_tab_named(const char *name);
/* a fetch result for a tab not shown: 1 if one took it (r freed) */
int ctui_wm_web_br_tabs_take(CTUI_WM_FETCHED *r);
void ctui_wm_web_br_tabs_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_tabs_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* a click on the row: 1 if taken */
int ctui_wm_web_br_tabs_mouse(const CTUI_MOUSE_EVENT_DATA *m);
/* the rows the row takes (0 with one tab) */
int ctui_wm_web_br_tabs_rows(void);

/* --- br_draw.c --- */
void ctui_wm_web_br_fill(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         int col, int n, const CTUI_CELL *c);
void ctui_wm_web_br_bare(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         int col, int n, uint32_t fg, int sel_fg, int sel_bg);
int ctui_wm_web_br_chrome(int cols);
/* the menu bar's and the toolbar's rows (the tabs' row under them) */
int ctui_wm_web_br_top_rows(int cols);
int ctui_wm_web_br_throb_cols(void);
int ctui_wm_web_br_tb_enabled(int b);
void ctui_wm_web_br_bar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_bar_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_page_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_tree_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_console_moved(int shape);
void ctui_wm_web_br_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* --- br_menus.c --- */
void ctui_wm_web_br_menu_bar_draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_menu_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_menu_bar_text(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_menu_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
int ctui_wm_web_br_page_menu(int link);
/* labels (n) as a menu under link (the logins'; -1: the page's top): 1,
 * or 0 if it can't show */
int ctui_wm_web_br_logins_menu(int link, const char *const *labels, int n);
void ctui_wm_web_br_menu_act(int act, int arg);
int ctui_wm_web_br_menu_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_web_br_menu_mouse(const CTUI_MOUSE_EVENT_DATA *m);

/* --- br_input.c --- */
void ctui_wm_web_br_field_edit(const CTUI_KEYPRESS_EVENT_DATA *first);
/* the field typed into in place gone or another since the page's scripts
 * changed the page (Wikipedia's search box made again by Vue and focused):
 * the typing moves to the text field selected now, else stops; 1 if it
 * did */
int ctui_wm_web_br_field_follow(void);
int ctui_wm_web_br_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_web_br_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);

/* --- br_privacy.c --- */
void ctui_wm_web_br_post_ask(CTUI_WM_PAGE *p);
void ctui_wm_web_br_site_ask(void);
void ctui_wm_web_br_dlg_done(int button);
void ctui_wm_web_br_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_dlg_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* --- br_styles.c --- */
/* the shown site's style file in $VISUAL / $EDITOR, restyled after */
void ctui_wm_web_br_style_edit(void);
/* your own styles off / on (for the session), restyled */
void ctui_wm_web_br_styles_toggle(void);

/* --- br_siteprefs.c --- */
/* the Sites window and its two tables */
extern CTUI_WIDGET g_sp_w, g_sp_sites_w, g_sp_cookies_w;
/* opened, the shown page's site picked */
void ctui_wm_web_br_siteprefs_show(void);
/* 1 while it's open */
int ctui_wm_web_br_siteprefs_open(void);
/* a key / the mouse while it's open: 1 taken (all of them are) */
int ctui_wm_web_br_siteprefs_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_web_br_siteprefs_mouse(const CTUI_MOUSE_EVENT_DATA *m);
void ctui_wm_web_br_siteprefs_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_siteprefs_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_cookie_hint(void);

/* --- br_logins.c --- */
/* the page with the keys looked at for a login form its site has saved
 * logins for (said once): 1 if the status line changed (draw) */
int ctui_wm_web_br_logins_tick(void);
/* how many saved logins the page's login form may take (Edit's item) */
int ctui_wm_web_br_logins_count(void);
/* p: a saved login filled into the page's login form, or a menu of them */
void ctui_wm_web_br_logins(void);
/* the logins' menu's item picked */
void ctui_wm_web_br_logins_pick(int item);
/* the box's answer when it's the primary password's: 1 if it was */
int ctui_wm_web_br_logins_dlg_done(int button);
void ctui_wm_web_br_logins_free(void);

/* --- br_scripts.c --- */
/* the sites' script decisions read (script-sites in ctui-web's state) */
void ctui_wm_web_br_scripts_init(CTUI_WM_FETCH *fx);
/* a fetch result for the subscribed filter lists' update (started by
 * scripts_init with those due): 1 taken; once all came, the filters are
 * read again */
int ctui_wm_web_br_filters_take(CTUI_WM_FETCHED *r);
/* the shown page's site trusted by the filter lists (@@||site^$document:
 * they do nothing on it) */
int ctui_wm_web_br_filters_off(void);
/* F: the shown page's site trusted or not (the user's filters file), the
 * page fetched again */
void ctui_wm_web_br_filters_toggle(void);
/* the pages' trust hook (the blocked page's "Trust this site") */
int ctui_wm_web_br_trust_url(void *ctx, const char *url);
/* reader mode toggled on p (its scripts stopped / let run again when
 * it's the top page's and they're the reason it's shown whole) */
void ctui_wm_web_br_reader(CTUI_WM_PAGE *p);
/* the question asked, scripts' timers fired, a page they opened shown:
 * 1 if something changed (draw) */
int ctui_wm_web_br_scripts_tick(void);
/* Back through the top page's pushed history entries first (popstate) */
int ctui_wm_web_br_scripts_can_back(void);
int ctui_wm_web_br_scripts_back(void);
/* the box's answer when it's one of ours (the question, a script's
 * alert / confirm / prompt): 1 if it was */
int ctui_wm_web_br_scripts_dlg_done(int button);
/* a fetch's result taken: scripts waiting for a linked one go on soon */
void ctui_wm_web_br_scripts_fetched(void);
/* the tab shown changes: what its scripts left waiting (a page to open,
 * a form to send) dropped, their clock stopped (set again for the next
 * tab's at the next tick) */
void ctui_wm_web_br_scripts_away(void);
/* before the tabs are freed (their slots are theirs) */
void ctui_wm_web_br_scripts_free(void);

#endif
