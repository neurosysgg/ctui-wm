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
#include "opentabs.h"
#include "recent.h"
#include "results.h"

#include "siteprefs.h"

#include "app/appshell.h"
#include "base/plugin.h"
#include "base/sites.h"
#include "look/control.h"
#include "look/drawn.h"
#include "web/cache.h"
#include "web/cookies.h"
#include "web/fetch.h"
#include "web/filter.h"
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
#include "widgets/table.h"

#include <stddef.h>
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

/* the screen's whole state (below) */
typedef struct WEB_UI WEB_UI;

/* a tab: its page (webview/webview.h: drawn, its pictures, frames and
 * iframes), the page's scripts, the window name a link opened it for */
typedef struct {
  CTUI_WM_WEBVIEW wv;
  CTUI_WM_SCRIPTS_SLOT scripts;
  char name[64];
  /* reopened from the last run (opentabs.h) and not shown since: the
   * page it opens when it is, at its place (NULL: none waits) */
  char *lazy, lazy_title[160];
  int lazy_top, lazy_sel;
} CTUI_WM_WEB_TAB;
#define CTUI_WM_WEB_TABS 32

/* what has the keys: the address, a page's field typed in there, or one
 * typed in where it is on the page (WEB_UI's editing) */
enum { EDIT_NONE, EDIT_ADDR, EDIT_FIELD, EDIT_INFIELD };

/* --- the state --- */

#define WEB_TABS_LATER 8 /* tabs asked for inside a page's callbacks */

/* the screen's whole state: one, made in ctui_wm_web_browser(), handed
 * to every function here as `ui` (callbacks find it in their widget's
 * userdata, the pages' and the dev console's ctx) */
struct WEB_UI {
  CTUI_WM_APPSHELL *sh;
  CTUI_APP app;
  CTUI_SCREEN *screen; /* the app's (a nested run loop wants it) */
  CTUI_WIDGET bar_w, page_w, tree_w, status_w;
  /* the tabs, the one shown and its page */
  CTUI_WM_WEB_TAB *tabs[CTUI_WM_WEB_TABS];
  int ntabs;
  CTUI_WM_WEB_TAB *tab;
  CTUI_WM_WEBVIEW *wv;
  CTUI_WM_WEBVIEWS views;    /* what the tabs' views share */
  CTUI_WM_USERSTYLES styles; /* the user's own sheets (the pages') */
  CTUI_WIDGET tabs_w;        /* the tabs' row, under the toolbar while two+ */
  CTUI_WM_VISITED visited;   /* the pages followed (n3) */
  int visited_ok;            /* opened: the tabs' pages mark links followed */
  /* the menu bar (n6): its state, the drop-down's widget and placements,
   * the user's bookmarks */
  CTUI_WM_WEB_MENUBAR menus;
  CTUI_WIDGET menu_w;
  /* Bookmarks' folders cascaded beside it, a widget a level */
  CTUI_WIDGET sub_w[CTUI_WM_WEB_SUBMENUS];
  int levels[1 + CTUI_WM_WEB_SUBMENUS];
  CTUI_DRAWN_UNDER menu_under[1 + CTUI_WM_WEB_SUBMENUS];
  /* what the menus are made from (menu_state()'s) */
  const char *menu_pages[1 + 2 * 64];
  const char *menu_tabs[CTUI_WM_WEB_TABS];
  /* a page's own menu open: the link it drops from, the cell under it */
  int pm_link, pm_row, pm_col;
  int pm_logins; /* the page's menu is the saved logins' */
  CTUI_WM_BOOKMARKS bookmarks;
  CTUI_WM_WEB_RECENT recent; /* the pages visited lately (n7) */
  char *remembered;          /* the page last put among them */
  CTUI_WM_FETCH *fx;
  /* the cookies (web/cookies.h; the fetcher's, which frees it) and the
   * box that asks about them and about a form sent in the clear */
  CTUI_WM_COOKIES *jar;
  CTUI_WM_SITES sites;
  CTUI_WM_PAGE_SOURCE source; /* the search results' (results.h) */
  CTUI_DIALOG dlg;
  CTUI_WIDGET dlg_w;
  CTUI_WM_INSPECTOR_UI ins; /* the dev console */
  int look;                 /* colours from the look */
  uint32_t face, field, text, dim, accent, accent_text;
  /* the page's form controls under their text (pagectl.h); the chrome's
   * buttons, field and panels */
  CTUI_DRAWN_UNDER bar_under, status_under;
  int pressed;           /* the toolbar button held down */
  int tb_hover;          /* 1 + the toolbar button under the pointer */
  unsigned frame;        /* the throbber's, counting while loading */
  int loading;           /* the page's fetches running, last tick */
  unsigned shown_job;    /* the fetch the toolbar last drew */
  long long fetch_drawn; /* when a fetch's result was last drawn */
  int fetch_owed;        /* one came since: the next tick draws */
  char addr_text[4096];
  CTUI_ENTRY addr;
  /* the address has the keys (EDIT_ADDR), or a page's text field is
   * typed in there (EDIT_FIELD: a frame's; its label shown before it),
   * or where it is on the page (EDIT_INFIELD: infield drawn over it) */
  int editing;
  char field_label[64];
  int field_secret; /* the field typed into is a password's: dots */
  char infield_text[4096];
  CTUI_ENTRY infield;
  /* where the last draw put it (screen cells), cols 0: not shown */
  int infield_row, infield_col, infield_cols;
  char status[512];
  int status_err;
  /* the tabs' row (br_tabs.c) */
  struct {
    CTUI_DRAWN_UNDER under; /* the drawn tabs under their titles */
    /* where the last draw put each tab: its first column and width in
     * the row (w 0: not shown, the row scrolled past it) */
    int at[CTUI_WM_WEB_TABS], w[CTUI_WM_WEB_TABS];
    CTUI_WM_WEB_TAB *drag; /* the tab held by the pointer, moved with it */
    /* tabs asked for from inside a page's callbacks (a frame's link, a
     * script's window.open), opened once the event is done */
    struct WEB_LATER {
      char *url;
      int show;
      char name[64];
    } later[WEB_TABS_LATER];
    int nlater;
    /* the open tabs as last written for the next start (opentabs.h), the
     * ticks till they're looked at again */
    CTUI_BUF kept;
    int keep_in;
  } tb;
  /* saved logins (br_logins.c) */
  struct {
    /* the store: not tried yet (0), open (1), none (-1: not set, or it
     * failed -- why says) */
    const CTUI_WM_PASS_OPS *pass;
    int state;
    char why[600];
    /* the form the menu fills, on its page (still the one with the keys
     * and the same tree when an item is picked), and the logins it
     * offers */
    CTUI_WM_PAGE_LOGIN form;
    CTUI_WM_PAGE *form_page;
    CTUI_WM_PASS_LOGIN *found;
    int nfound;
    char labels[CTUI_WM_WEB_ITEMS][160]; /* the menu's */
    /* the document last looked at for the hint, and its count */
    const CTUI_WM_PAGE *seen;
    unsigned seen_trees;
    int seen_links, count;
    /* the primary password's box */
    char pw_text[256];
    CTUI_ENTRY pw;
    int asking, answered, button;
    char text[300];
  } lg;
  /* the boxes about cookies and forms sent in the clear (br_privacy.c) */
  struct {
    int dlg_kind;
    CTUI_WM_PAGE *dlg_page; /* DLG_POST's: whose form waits */
    char dlg_site[256], dlg_text[768];
    char said[256]; /* the site whose cookies were mentioned */
  } pv;
  /* the pages' scripts (br_scripts.c) */
  struct {
    const CTUI_WM_SCRIPT_OPS *ops; /* the engine (plugins/qjs) */
    int tried;
    /* a box of ours open: the question (ASK), or a script waiting on its
     * dialog (ALERT, CONFIRM, PROMPT) */
    int sdlg;
    volatile int answered;
    int button; /* the one picked, -1 cancelled */
    char sdlg_text[1024];
    char ask_site[128]; /* the site the question's about ("": the blocks) */
    char entry_text[1024];
    CTUI_ENTRY entry;
    CTUI_WM_SCRIPT_UI ui;           /* the boxes and acts scripts ask for */
    CTUI_WM_SCRIPT_SITES sites;     /* the sites' decisions */
    CTUI_WM_SCRIPT_STORAGE storage; /* localStorage, the session's */
    CTUI_WM_FILTER_APP filters;     /* the ad and tracker lists */
    char *go; /* a page a script opened, shown once it returned */
    /* the page a script's form waits in to be sent (PAGE_POST), asked
     * about once it returned */
    CTUI_WM_PAGE *post;
    /* their own clock: one ctui timer, set for the soonest */
    CTUI_TIMER *clock;
    long long clock_due;
    char real_last[4096]; /* real_page()'s URL, once per URL */
    int vp_cols, vp_rows; /* the viewport the scripts saw last */
    /* the subscribed filter lists being fetched (those due at the
     * start) */
    CTUI_WM_FILTER_UPDATE *lists;
  } sc;
  /* the Sites window (br_siteprefs.c) and its two tables */
  CTUI_WIDGET sp_w, sp_sites_w, sp_cookies_w;
  struct {
    int open;
    int focus;   /* 0 the sites, 1 the cookies */
    int finding; /* typing into the sites' filter */
    /* a decision about the shown page's site changed: fetched again at
     * close */
    int touched;
    char shown_site[256];
    CTUI_WM_WEB_SITEPREFS sp;
    CTUI_WM_COOKIE *ck;
    int nck;
    CTUI_TABLE sites_t, cookies_t;
  } sp;
};

/* the state a widget of its own belongs to: for those whose data is their
 * dialog or table (the others' data is ui itself) */
#define WEB_UI_OF(self, member)                                                \
  ((WEB_UI *)((char *)(self) - offsetof(WEB_UI, member)))

/* --- browser.c --- */
void ctui_wm_web_br_status(WEB_UI *ui, int err, const char *fmt, ...);
void ctui_wm_web_br_title(WEB_UI *ui);
void ctui_wm_web_br_addr_follow(WEB_UI *ui);
void ctui_wm_web_br_go(WEB_UI *ui, const char *in);
void ctui_wm_web_br_open_outside(WEB_UI *ui, const char *url);
void ctui_wm_web_br_copy(WEB_UI *ui, const char *text);
CTUI_WM_PAGE *ctui_wm_web_br_pg(WEB_UI *ui);
void ctui_wm_web_br_open_file(WEB_UI *ui);
CTUI_WIDGET *ctui_wm_web_br_pg_w(WEB_UI *ui);
int ctui_wm_web_br_can_back(WEB_UI *ui);
int ctui_wm_web_br_can_forward(WEB_UI *ui);
int ctui_wm_web_br_page_back(WEB_UI *ui);
int ctui_wm_web_br_page_forward(WEB_UI *ui);
void ctui_wm_web_br_stop_all(WEB_UI *ui);
void ctui_wm_web_br_did(WEB_UI *ui, int what);
void ctui_wm_web_br_edit(WEB_UI *ui, int on);
void ctui_wm_web_br_hover(WEB_UI *ui, int link);
void ctui_wm_web_br_go_home(WEB_UI *ui);
/* a new tab's page set up like the first's (its hooks, @media) */
void ctui_wm_web_br_tab_setup(WEB_UI *ui, CTUI_WM_WEB_TAB *tab);

/* --- br_tabs.c --- */
/* the first tab: 0, or -1 (no memory) */
int ctui_wm_web_br_tabs_init(WEB_UI *ui);
/* every tab gone, the one shown last */
void ctui_wm_web_br_tabs_free(WEB_UI *ui);
/* a new tab after the shown one, url opened in it ("" the home page),
 * shown (show) or behind (url NULL: nothing opened, the caller's to);
 * name: the window name it's for (target=), "" none. Never from inside a page's
 * own callbacks (a frame's link, a script): ctui_wm_web_br_tab_later() then.
 * Its index, -1 if it can't */
int ctui_wm_web_br_tab_open(WEB_UI *ui, const char *url, int show,
                            const char *name);
/* the tabs open at the last run's end (opentabs.h) opened again after
 * the first (which takes the first of them), each loading once it's
 * shown; the one shown then shown again -- and loading if woken. 1 if
 * there were any */
int ctui_wm_web_br_tabs_restore(WEB_UI *ui, int woken);
/* the open tabs written for the next start when they changed since the
 * last time (now: whenever; else once in a while, from the tick) */
void ctui_wm_web_br_tabs_keep(WEB_UI *ui, int now);
/* the same once the event being handled is done (the next run of
 * ctui_wm_web_br_tabs_pending()) */
void ctui_wm_web_br_tab_later(WEB_UI *ui, const char *url, int show,
                              const char *name);
/* the tabs waiting to open, opened: 1 if any did (draw) */
int ctui_wm_web_br_tabs_pending(WEB_UI *ui);
/* tab i shown (the keys to it, the address its) */
void ctui_wm_web_br_tab_show(WEB_UI *ui, int i);
/* tab i closed (the last one stays: q quits) */
void ctui_wm_web_br_tab_close(WEB_UI *ui, int i);
/* the tab shown's index */
int ctui_wm_web_br_tab_index(WEB_UI *ui);
/* what tab i is called: its page's title, else what it's loading */
const char *ctui_wm_web_br_tab_label(WEB_UI *ui, int i);
/* the tab whose window name is name, -1 none */
int ctui_wm_web_br_tab_named(WEB_UI *ui, const char *name);
/* a fetch result for a tab not shown: 1 if one took it (`fetched` freed) */
int ctui_wm_web_br_tabs_take(WEB_UI *ui, CTUI_WM_FETCHED *fetched);
void ctui_wm_web_br_tabs_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_tabs_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* tab from moved to to (the others between moved over by one) */
void ctui_wm_web_br_tab_move(WEB_UI *ui, int from, int to);
/* a click on the row (a tab held and dragged along it moves): 1 if
 * taken */
int ctui_wm_web_br_tabs_mouse(WEB_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);
/* the rows the row takes (0 with one tab) */
int ctui_wm_web_br_tabs_rows(WEB_UI *ui);

/* --- br_draw.c --- */
void ctui_wm_web_br_fill(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         int col, int count, const CTUI_CELL *cell);
void ctui_wm_web_br_bare(WEB_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         int row, int col, int count, uint32_t fg, int sel_fg,
                         int sel_bg);
int ctui_wm_web_br_chrome(int cols);
/* the menu bar's and the toolbar's rows (the tabs' row under them) */
int ctui_wm_web_br_top_rows(int cols);
int ctui_wm_web_br_throb_cols(void);
int ctui_wm_web_br_tb_enabled(WEB_UI *ui, int button);
void ctui_wm_web_br_bar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_bar_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_page_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_tree_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_console_moved(WEB_UI *ui, int shape);
void ctui_wm_web_br_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* --- br_menus.c --- */
void ctui_wm_web_br_menu_bar_draw(WEB_UI *ui, CTUI_WIDGET *self,
                                  CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_menu_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_menu_bar_text(WEB_UI *ui, CTUI_WIDGET *self,
                                  CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_menu_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
int ctui_wm_web_br_page_menu(WEB_UI *ui, int link);
/* labels (`count`) as a menu under link (the logins'; -1: the page's top): 1,
 * or 0 if it can't show */
int ctui_wm_web_br_logins_menu(WEB_UI *ui, int link, const char *const *labels,
                               int count);
/* the menu a right click opens at the screen cell (row, col) of the page
 * with the keys: link's (selected; one that opens), else the page's */
void ctui_wm_web_br_context_menu(WEB_UI *ui, int link, int row, int col);
void ctui_wm_web_br_menu_act(WEB_UI *ui, int act, int arg);
int ctui_wm_web_br_menu_key(WEB_UI *ui,
                            const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_web_br_menu_mouse(WEB_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);

/* --- br_input.c --- */
/* link of `page` (on its page) in a new tab, shown or behind: 1, or 0 if it
 * isn't one that opens (a form control, "#name", javascript:) */
int ctui_wm_web_br_link_tab(WEB_UI *ui, CTUI_WM_PAGE *page, int link, int show);
void ctui_wm_web_br_field_edit(WEB_UI *ui,
                               const CTUI_KEYPRESS_EVENT_DATA *first);
/* the field typed into in place gone or another since the page's scripts
 * changed the page (Wikipedia's search box made again by Vue and focused):
 * the typing moves to the text field selected now, else stops; 1 if it
 * did */
int ctui_wm_web_br_field_follow(WEB_UI *ui);
int ctui_wm_web_br_on_key(CTUI_WIDGET *self, CTUI_EVENT *event);
int ctui_wm_web_br_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event);

/* --- br_privacy.c --- */
void ctui_wm_web_br_post_ask(WEB_UI *ui, CTUI_WM_PAGE *page);
void ctui_wm_web_br_site_ask(WEB_UI *ui);
void ctui_wm_web_br_dlg_done(WEB_UI *ui, int button);
void ctui_wm_web_br_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_dlg_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* --- br_styles.c --- */
/* the shown site's style file in $VISUAL / $EDITOR, restyled after */
void ctui_wm_web_br_style_edit(WEB_UI *ui);
/* your own styles off / on (for the session), restyled */
void ctui_wm_web_br_styles_toggle(WEB_UI *ui);

/* --- br_siteprefs.c --- */
/* the Sites window and its two tables */
/* opened, the shown page's site picked */
void ctui_wm_web_br_siteprefs_show(WEB_UI *ui);
/* 1 while it's open */
int ctui_wm_web_br_siteprefs_open(WEB_UI *ui);
/* a key / the mouse while it's open: 1 taken (all of them are) */
int ctui_wm_web_br_siteprefs_key(WEB_UI *ui,
                                 const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_web_br_siteprefs_mouse(WEB_UI *ui,
                                   const CTUI_MOUSE_EVENT_DATA *mouse);
void ctui_wm_web_br_siteprefs_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_siteprefs_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_web_br_cookie_hint(WEB_UI *ui);

/* --- br_logins.c --- */
/* the page with the keys looked at for a login form its site has saved
 * logins for (said once): 1 if the status line changed (draw) */
int ctui_wm_web_br_logins_tick(WEB_UI *ui);
/* how many saved logins the page's login form may take (Edit's item) */
int ctui_wm_web_br_logins_count(WEB_UI *ui);
/* p: a saved login filled into the page's login form, or a menu of them */
void ctui_wm_web_br_logins(WEB_UI *ui);
/* the logins' menu's item picked */
void ctui_wm_web_br_logins_pick(WEB_UI *ui, int item);
/* the box's answer when it's the primary password's: 1 if it was */
int ctui_wm_web_br_logins_dlg_done(WEB_UI *ui, int button);
void ctui_wm_web_br_logins_free(WEB_UI *ui);

/* --- br_scripts.c --- */
/* the scripts' boxes and acts set up (the state's start) */
void ctui_wm_web_br_scripts_ui(WEB_UI *ui);
/* the sites' script decisions read (script-sites in ctui-web's state) */
void ctui_wm_web_br_scripts_init(WEB_UI *ui, CTUI_WM_FETCH *fetch);
/* a fetch result for the subscribed filter lists' update (started by
 * scripts_init with those due): 1 taken; once all came, the filters are
 * read again */
int ctui_wm_web_br_filters_take(WEB_UI *ui, CTUI_WM_FETCHED *fetched);
/* the shown page's site trusted by the filter lists (@@||site^$document:
 * they do nothing on it) */
int ctui_wm_web_br_filters_off(WEB_UI *ui);
/* F: the shown page's site trusted or not (the user's filters file), the
 * page fetched again */
void ctui_wm_web_br_filters_toggle(WEB_UI *ui);
/* the pages' trust hook (the blocked page's "Trust this site") */
int ctui_wm_web_br_trust_url(void *ctx, const char *url);
/* reader mode toggled on `page` (its scripts stopped / let run again when
 * it's the top page's and they're the reason it's shown whole) */
void ctui_wm_web_br_reader(WEB_UI *ui, CTUI_WM_PAGE *page);
/* the question asked, scripts' timers fired, a page they opened shown:
 * 1 if something changed (draw) */
int ctui_wm_web_br_scripts_tick(WEB_UI *ui);
/* Back through the top page's pushed history entries first (popstate) */
int ctui_wm_web_br_scripts_can_back(WEB_UI *ui);
int ctui_wm_web_br_scripts_back(WEB_UI *ui);
/* the box's answer when it's one of ours (the question, a script's
 * alert / confirm / prompt): 1 if it was */
int ctui_wm_web_br_scripts_dlg_done(WEB_UI *ui, int button);
/* a fetch's result taken: scripts waiting for a linked one go on soon */
void ctui_wm_web_br_scripts_fetched(WEB_UI *ui);
/* the tab shown changes: what its scripts left waiting (a page to open,
 * a form to send) dropped, their clock stopped (set again for the next
 * tab's at the next tick) */
void ctui_wm_web_br_scripts_away(WEB_UI *ui);
/* before the tabs are freed (their slots are theirs) */
void ctui_wm_web_br_scripts_free(WEB_UI *ui);

#endif
