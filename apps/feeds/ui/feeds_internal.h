#ifndef CTUI_WM_FEEDS_INTERNAL_H
#define CTUI_WM_FEEDS_INTERNAL_H

/* ctui-feeds' reader (PLAN.md "Integrations", i2): its state and what its
 * files share -- reader.c (the state, the fetches, the list, an item),
 * rd_draw.c (the drawing), rd_keys.c (keys, the mouse, the dialogs),
 * rd_side.c (the sidebar), rd_svc.c (the services' lists: their pages,
 * syncing, adding one), rd_media.c (episodes: downloaded, played).
 * Private to apps/feeds/ui/. The layout is ctui-mail's: the sources on
 * the left (All, Starred, folders, feeds), their items on the right, an
 * item opened over the list. */

#include "store.h"
#include "svc.h"

#include "app/appshell.h"
#include "base/plugin.h"
#include "markup/view.h"
#include "web/page.h"
#include "webview/webview.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/table.h"

extern CTUI_WM_APPSHELL g_sh;
/* the net client linked in (main.c) */
const CTUI_WM_NET_OPS *ctui_wm_feeds_net(void);

extern CTUI_WM_FEEDS g_st;

/* --- the sidebar --- */
enum { SRC_ALL, SRC_STAR, SRC_FOLDER, SRC_FEED, SRC_SERVICES, SRC_LIST };
typedef struct {
  int kind;
  int feed;           /* SRC_FEED: its index in g_st; SRC_LIST: the list's */
  const char *folder; /* SRC_FOLDER, and a feed's in one: g_st's string */
} SROW;
extern SROW *g_side;
extern int g_nside, g_side_sel, g_side_top, g_side_page;
enum { FOCUS_SIDE, FOCUS_LIST };
extern int g_focus;

/* --- the list: the shown source's items, newest first --- */
typedef struct {
  int feed, item;
} REF;
extern int g_src_kind;       /* SRC_*: what the list shows */
extern char g_src_key[4096]; /* its folder name, feed URL or list key */
extern REF *g_refs;
extern int g_nrefs;
extern CTUI_TABLE g_list;
extern char g_filter[256]; /* words the titles must have, "" = all */

/* --- the open item --- */
extern int g_view;      /* shown over the list */
extern int g_view_row;  /* its row in the list */
extern int g_view_page; /* the page view is shown instead of the text */
/* the item's linked page and the pages its links lead to, drawn as
 * ctui-web draws them (webview/webview.h) */
extern CTUI_WM_WEBVIEW g_wv;
/* the item's own text: a page of the web view's, at the item's link */
extern CTUI_WM_PAGE g_item;
/* the item's text drawn into body */
void ctui_wm_feeds_rd_item_draw(CTUI_WIDGET *body, CTUI_COMPOSITOR *comp);
/* what's drawn under the linked page (page), the item's text (item)
 * taken away: something else is drawn there */
void ctui_wm_feeds_rd_hide(int page, int item);
extern CTUI_WIDGET g_mv_area;

/* --- the dialog: add, filter, rename, folder, remove; the lists' --- */
enum {
  DLG_ADD,
  DLG_FILTER,
  DLG_RENAME,
  DLG_FOLDER,
  DLG_REMOVE,
  DLG_ACCOUNT,     /* a list's account, to preview it */
  DLG_LIST_FOLDER, /* the previewed list's folder, to subscribe */
  DLG_UNLIST,      /* stop keeping a list */
  DLG_ONE_FOLDER,  /* a single feed's folder (a repository's commits) */
};
extern CTUI_DIALOG g_dlg;
extern int g_dlg_kind;

extern char g_status[512];
extern int g_status_error;
extern int g_busy; /* fetches running */
extern CTUI_WIDGET g_header_w, g_side_w, g_main_w, g_status_w, g_dlg_w;

/* reader.c */
/* s seconds as "40 s", "12 min", "3 h", "2 days" (a static buffer) */
const char *ctui_wm_feeds_rd_span(long long s);
void ctui_wm_feeds_rd_status(int error, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
CTUI_WM_FEEDS_ITEM *ctui_wm_feeds_rd_item(int row, CTUI_WM_FEEDS_FEED **f);
void ctui_wm_feeds_rd_list_build(void);
void ctui_wm_feeds_rd_open(int row);
void ctui_wm_feeds_rd_close(void);
void ctui_wm_feeds_rd_page(void);
void ctui_wm_feeds_rd_toggle(int row, unsigned flag);
void ctui_wm_feeds_rd_all_read(void);
void ctui_wm_feeds_rd_refresh(int all);
void ctui_wm_feeds_rd_add(const char *typed);
void ctui_wm_feeds_rd_browser(int row);
void ctui_wm_feeds_rd_copy(int row);
void ctui_wm_feeds_rd_link(const char *url);
/* url (a link in the item's text) in the page view, relative ones against
 * the item's link; another scheme: rd_link()'s */
void ctui_wm_feeds_rd_follow(const char *url);
/* url with the default app (the browser), said on the status line */
void ctui_wm_feeds_rd_outside(const char *url);
void ctui_wm_feeds_rd_rename(int feed, const char *name);
void ctui_wm_feeds_rd_move(int feed, const char *folder);
void ctui_wm_feeds_rd_remove(int feed);
void ctui_wm_feeds_rd_title(void);
/* what typed resolved to (a service's feed, named) added like a URL, into
 * folder (NULL: the one selected on the left) */
void ctui_wm_feeds_rd_add_url(const char *url, const char *name,
                              const char *folder);
/* the reader's fetcher (rd_media.c's downloads go on it too) */
CTUI_WM_FETCH *ctui_wm_feeds_rd_fetcher(void);
/* the feeds due fetched (a list subscribed some) */
void ctui_wm_feeds_rd_refresh_due(void);
/* around a change to the subscriptions: flags saved, rows kept */
void ctui_wm_feeds_rd_subs_changing(void);
void ctui_wm_feeds_rd_subs_changed(void);
/* svc job j's next fetch asked for on the reader's fetcher, its result
 * handed to ctui_wm_feeds_rd_svc_took() with purpose: 0, or -1 */
int ctui_wm_feeds_rd_svc_ask(CTUI_WM_FEEDS_SVC_JOB *j, int purpose);

/* rd_svc.c: the services' lists */
enum { SVC_RESOLVE, SVC_SYNC, SVC_PREVIEW, SVC_ONE };
/* a list's key: "service kind account" */
void ctui_wm_feeds_rd_list_key(const CTUI_WM_FEEDS_LIST *l, char *out,
                               size_t cap);
int ctui_wm_feeds_rd_list_by_key(const char *key);
/* typed resolved by its service (added when it's done): 1, 0 = no
 * service's (a plain URL) */
int ctui_wm_feeds_rd_svc_add(const char *typed);
void ctui_wm_feeds_rd_svc_took(CTUI_WM_FEEDS_SVC_JOB *j, int purpose,
                               const CTUI_WM_FETCHED *r);
/* list i synced now */
void ctui_wm_feeds_rd_sync(int list);
void ctui_wm_feeds_rd_unlist(int list);
/* the services' page / a list's / the preview: drawn, keys, the mouse */
extern int g_preview; /* a list being previewed, over the rest */
void ctui_wm_feeds_rd_svc_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
int ctui_wm_feeds_rd_svc_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_feeds_rd_svc_mouse(const CTUI_MOUSE_EVENT_DATA *m);
/* the dialogs' answers (rd_keys.c hands them over) */
void ctui_wm_feeds_rd_svc_dialog(int kind, const char *text);
/* the status line's hint for these pages, NULL for others */
const char *ctui_wm_feeds_rd_svc_hint(void);
void ctui_wm_feeds_rd_svc_free(void);

/* rd_media.c: the item on row's episode downloaded (then_play: played
 * once it's there; now if it is), or its download stopped + deleted */
void ctui_wm_feeds_rd_media_get(int row, int then_play);
void ctui_wm_feeds_rd_media_delete(int row);
/* a fetch result that was a download's handled: 1, else 0 */
int ctui_wm_feeds_rd_media_took(const CTUI_WM_FETCHED *r);
/* an item's episode: CTUI_WM_FEEDS_MEDIA_* (media.h) or MEDIA_LOADING
 * (*pct its percentage, -1 unknown); -1 without one */
enum { MEDIA_LOADING = 3 };
int ctui_wm_feeds_rd_media_state(const CTUI_WM_FEEDS_ITEM *it, int *pct);
/* its state and keys for the open item's Media line ("" without one) */
void ctui_wm_feeds_rd_media_text(const CTUI_WM_FEEDS_ITEM *it, char *out,
                                 size_t cap);
/* downloads under way (the screen redraws each second meanwhile) */
int ctui_wm_feeds_rd_media_busy(void);
void ctui_wm_feeds_rd_media_free(void);

/* rd_side.c */
void ctui_wm_feeds_rd_side_build(void);
void ctui_wm_feeds_rd_side_select(int row);
void ctui_wm_feeds_rd_side_activate(void);
int ctui_wm_feeds_rd_side_unread(const SROW *r);
/* the selected folder (un)folded */
void ctui_wm_feeds_rd_fold(void);
void ctui_wm_feeds_rd_side_free(void);
/* the sidebar's selected feed, -1 if it's another row */
int ctui_wm_feeds_rd_side_feed(void);
/* the sidebar row showing kind (SRC_*) with key (a feed URL, a list's
 * key), selected and shown: 1, or 0 if there's none */
int ctui_wm_feeds_rd_show(int kind, const char *key);

/* rd_draw.c */
void ctui_wm_feeds_rd_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_feeds_rd_side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_feeds_rd_main_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_feeds_rd_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_feeds_rd_dlg_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_feeds_rd_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_feeds_rd_side_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_feeds_rd_main_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_feeds_rd_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_feeds_rd_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
const char *ctui_wm_feeds_rd_label(void); /* the shown source's name */

/* rd_keys.c */
/* a dialog (kind DLG_*) opened: fill non-NULL gives it an entry */
void ctui_wm_feeds_rd_dlg_open(int kind, const char *title, const char *text,
                               const char *fill, const char *ok,
                               const char *placeholder);
/* removing feed asked about */
void ctui_wm_feeds_rd_ask_remove(int feed);
int ctui_wm_feeds_rd_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_feeds_rd_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);

/* the reader's main (reader.c): 0, or 1 */
/* the reader, showing folder's feeds (NULL: feed's, a URL; NULL: all) */
int ctui_wm_feeds_ui_reader(const char *folder, const char *feed);
/* watcher.c: `ctui-feeds watch`, the poller with its tray item */
int ctui_wm_feeds_ui_watch(void);

#endif
