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

#include "notice.h"
#include "store.h"
#include "svc.h"

#include "app/appshell.h"
#include "base/plugin.h"
#include "web/page.h"
#include "webview/webview.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/table.h"

#include <stddef.h>

/* the net client linked in (main.c) */
const CTUI_WM_NET_OPS *ctui_wm_feeds_net(void);

/* --- the sidebar --- */
enum { SRC_ALL, SRC_STAR, SRC_FOLDER, SRC_FEED, SRC_SERVICES, SRC_LIST };
typedef struct {
  int kind;
  int feed;           /* SRC_FEED: its index in st; SRC_LIST: the list's */
  const char *folder; /* SRC_FOLDER, and a feed's in one: st's string */
} SROW;
enum { FOCUS_SIDE, FOCUS_LIST };

/* --- the list: the shown source's items, newest first --- */
typedef struct {
  int feed, item;
  long long date; /* the item's: the sort's key */
} REF;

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
/* the rows kept over a change to the list: the selected item, the open
 * one */
typedef struct {
  char sel_url[4096], sel_id[2048], view_url[4096], view_id[2048];
} KEEP;

struct RD_JOB;  /* a fetch on its way (reader.c) */
struct RD_DL;   /* a download under way (rd_media.c) */
struct RD_LIVE; /* a services' job on its way (rd_svc.c) */

/* the reader's whole state: one, made in ctui_wm_feeds_ui_reader(),
 * handed to every function here as `ui` (callbacks find it in their
 * widget's or table's userdata) */
typedef struct {
  CTUI_WM_APPSHELL *sh;
  CTUI_APP app;
  CTUI_WM_APPSHELL_SPLIT split; /* the sidebar | the list, dragged */
  CTUI_WM_FEEDS st;
  CTUI_WM_FEEDS_NOTICE notice; /* another process's writes */
  /* the sidebar */
  struct {
    SROW *rows;
    int n, sel, top, page;
    int bar_col; /* its scrollbar's column (-1: none; the look's only) */
    CTUI_SCROLLBAR bar;
    char **closed; /* folded folders' names */
    int nclosed;
  } side;
  int focus; /* FOCUS_* */
  /* the list: the shown source's items, newest first */
  int src_kind;       /* SRC_*: what the list shows */
  char src_key[4096]; /* its folder name, feed URL or list key */
  REF *refs;
  int nrefs;
  CTUI_TABLE list;
  CTUI_TABLE_COLUMN list_columns[4];
  char filter[256]; /* words the titles must have, "" = all */
  KEEP subs_keep;   /* over a change to the subscriptions */
  /* the open item */
  int view;      /* shown over the list */
  int view_row;  /* its row in the list */
  int view_page; /* the page view is shown instead of the text */
  /* the item's linked page and the pages its links lead to, drawn as
   * ctui-web draws them (webview/webview.h) */
  CTUI_WM_WEBVIEWS views; /* the program's part of wv */
  CTUI_WM_WEBVIEW wv;
  /* the item's own text: a page of the web view's, at the item's link */
  CTUI_WM_PAGE item;
  CTUI_DRAWN_UNDER item_under; /* what's drawn under its text */
  CTUI_WIDGET mv_area;
  /* the dialog */
  struct {
    CTUI_DIALOG box;
    int kind;        /* DLG_* */
    int feed;        /* the feed a rename/folder/remove is about */
    char text[1200]; /* its text, copied */
    char entry_text[1024];
    CTUI_ENTRY entry;
  } dlg;
  char label[512]; /* the shown list's name (rd_label()'s) */
  char status[512];
  int status_error;
  int busy; /* fetches running */
  CTUI_WIDGET header_w, side_w, main_w, status_w, dlg_w;
  /* the fetches */
  CTUI_WM_FETCH *fx;
  unsigned char *dirty; /* per feed: flags to save */
  int ndirty;
  struct RD_JOB *jobs;
  int njobs, capjobs;
  struct {
    int fresh, failed, feeds; /* a refresh round's tally, told at its end */
  } round;
  /* episodes' downloads (rd_media.c) */
  struct {
    struct RD_DL *dls;
    int n, cap;
  } media;
  /* the services' lists (rd_svc.c) */
  struct {
    int preview; /* a list being previewed, over the rest */
    struct RD_LIVE **live;
    int nlive;
    CTUI_TABLE tab; /* the page's table: lists, members or preview */
    CTUI_TABLE_COLUMN pv_columns[3];
    CTUI_WIDGET tab_area;
    int page; /* what tab shows: SRC_SERVICES, SRC_LIST, or SRC_ALL for
               * the preview */
    /* the preview */
    struct RD_LIVE *pv;
    unsigned char *pick;
    int pv_loading;
    char pv_label[512];
    int dlg_list; /* the list an unlist is about */
    int offer;    /* the kind of list an account is asked for */
    /* a single resolved, waiting for its folder */
    char one_feed[4096], one_title[256];
  } svc;
} FEEDS_UI;

/* the state a widget of its own belongs to: for dlg_w, whose data is the
 * dialog (the others' data is ui itself) */
#define FEEDS_UI_OF(self, member)                                              \
  ((FEEDS_UI *)((char *)(self) - offsetof(FEEDS_UI, member)))

/* reader.c */
/* the item's text drawn into body */
void ctui_wm_feeds_rd_item_draw(FEEDS_UI *ui, CTUI_WIDGET *body,
                                CTUI_COMPOSITOR *comp);
/* what's drawn under the linked page (page), the item's text (item)
 * taken away: something else is drawn there */
void ctui_wm_feeds_rd_hide(FEEDS_UI *ui, int page, int item);
/* `seconds` seconds as "40 s", "12 min", "3 h", "2 days" into out; out */
const char *ctui_wm_feeds_rd_span(long long seconds, char *out, size_t cap);
void ctui_wm_feeds_rd_status(FEEDS_UI *ui, int error, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
CTUI_WM_FEEDS_ITEM *ctui_wm_feeds_rd_item(FEEDS_UI *ui, int row,
                                          CTUI_WM_FEEDS_FEED **feeds_feed);
void ctui_wm_feeds_rd_list_build(FEEDS_UI *ui);
void ctui_wm_feeds_rd_open(FEEDS_UI *ui, int row);
void ctui_wm_feeds_rd_close(FEEDS_UI *ui);
void ctui_wm_feeds_rd_page(FEEDS_UI *ui);
void ctui_wm_feeds_rd_toggle(FEEDS_UI *ui, int row, unsigned flags);
void ctui_wm_feeds_rd_all_read(FEEDS_UI *ui);
void ctui_wm_feeds_rd_refresh(FEEDS_UI *ui, int all);
void ctui_wm_feeds_rd_add(FEEDS_UI *ui, const char *typed);
void ctui_wm_feeds_rd_browser(FEEDS_UI *ui, int row);
void ctui_wm_feeds_rd_copy(FEEDS_UI *ui, int row);
void ctui_wm_feeds_rd_link(FEEDS_UI *ui, const char *url);
/* url (a link in the item's text) in the page view, relative ones against
 * the item's link; another scheme: rd_link()'s */
void ctui_wm_feeds_rd_follow(FEEDS_UI *ui, const char *url);
/* url with the default app (the browser), said on the status line */
void ctui_wm_feeds_rd_outside(FEEDS_UI *ui, const char *url);
void ctui_wm_feeds_rd_rename(FEEDS_UI *ui, int feed, const char *name);
void ctui_wm_feeds_rd_move(FEEDS_UI *ui, int feed, const char *folder);
void ctui_wm_feeds_rd_remove(FEEDS_UI *ui, int feed);
void ctui_wm_feeds_rd_title(FEEDS_UI *ui);
/* what typed resolved to (a service's feed, named) added like a URL, into
 * folder (NULL: the one selected on the left) */
void ctui_wm_feeds_rd_add_url(FEEDS_UI *ui, const char *url, const char *name,
                              const char *folder);
/* the reader's fetcher (rd_media.c's downloads go on it too) */
CTUI_WM_FETCH *ctui_wm_feeds_rd_fetcher(FEEDS_UI *ui);
/* the feeds due fetched (a list subscribed some) */
void ctui_wm_feeds_rd_refresh_due(FEEDS_UI *ui);
/* around a change to the subscriptions: flags saved, rows kept */
void ctui_wm_feeds_rd_subs_changing(FEEDS_UI *ui);
void ctui_wm_feeds_rd_subs_changed(FEEDS_UI *ui);
/* svc job j's next fetch asked for on the reader's fetcher, its result
 * handed to ctui_wm_feeds_rd_svc_took() with purpose: 0, or -1 */
int ctui_wm_feeds_rd_svc_ask(FEEDS_UI *ui, CTUI_WM_FEEDS_SVC_JOB *svc_job,
                             int purpose);

/* rd_svc.c: the services' lists */
enum { SVC_RESOLVE, SVC_SYNC, SVC_PREVIEW, SVC_ONE };
/* a list's key: "service kind account" */
void ctui_wm_feeds_rd_list_key(const CTUI_WM_FEEDS_LIST *list, char *out,
                               size_t cap);
int ctui_wm_feeds_rd_list_by_key(FEEDS_UI *ui, const char *key);
/* typed resolved by its service (added when it's done): 1, 0 = no
 * service's (a plain URL) */
int ctui_wm_feeds_rd_svc_add(FEEDS_UI *ui, const char *typed);
void ctui_wm_feeds_rd_svc_took(FEEDS_UI *ui, CTUI_WM_FEEDS_SVC_JOB *job,
                               int purpose, const CTUI_WM_FETCHED *fetched);
/* list i synced now */
void ctui_wm_feeds_rd_sync(FEEDS_UI *ui, int list);
void ctui_wm_feeds_rd_unlist(FEEDS_UI *ui, int list);
/* the services' page / a list's / the preview: drawn, keys, the mouse */
void ctui_wm_feeds_rd_svc_render(FEEDS_UI *ui, CTUI_WIDGET *self,
                                 CTUI_COMPOSITOR *comp);
int ctui_wm_feeds_rd_svc_key(FEEDS_UI *ui,
                             const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_feeds_rd_svc_mouse(FEEDS_UI *ui,
                               const CTUI_MOUSE_EVENT_DATA *mouse);
/* the dialogs' answers (rd_keys.c hands them over) */
void ctui_wm_feeds_rd_svc_dialog(FEEDS_UI *ui, int kind, const char *text);
/* the status line's hint for these pages, NULL for others */
const char *ctui_wm_feeds_rd_svc_hint(FEEDS_UI *ui);
void ctui_wm_feeds_rd_svc_free(FEEDS_UI *ui);

/* rd_media.c: the item on row's episode downloaded (then_play: played
 * once it's there; now if it is), or its download stopped + deleted */
void ctui_wm_feeds_rd_media_get(FEEDS_UI *ui, int row, int then_play);
void ctui_wm_feeds_rd_media_delete(FEEDS_UI *ui, int row);
/* a fetch result that was a download's handled: 1, else 0 */
int ctui_wm_feeds_rd_media_took(FEEDS_UI *ui, const CTUI_WM_FETCHED *fetched);
/* an item's episode: CTUI_WM_FEEDS_MEDIA_* (media.h) or MEDIA_LOADING
 * (*pct its percentage, -1 unknown); -1 without one */
enum { MEDIA_LOADING = 3 };
int ctui_wm_feeds_rd_media_state(FEEDS_UI *ui, const CTUI_WM_FEEDS_ITEM *item,
                                 int *pct);
/* its state and keys for the open item's Media line ("" without one) */
void ctui_wm_feeds_rd_media_text(FEEDS_UI *ui, const CTUI_WM_FEEDS_ITEM *item,
                                 char *out, size_t cap);
/* downloads under way (the screen redraws each second meanwhile) */
int ctui_wm_feeds_rd_media_busy(FEEDS_UI *ui);
void ctui_wm_feeds_rd_media_free(FEEDS_UI *ui);

/* rd_side.c */
void ctui_wm_feeds_rd_side_build(FEEDS_UI *ui);
void ctui_wm_feeds_rd_side_select(FEEDS_UI *ui, int row);
void ctui_wm_feeds_rd_side_activate(FEEDS_UI *ui);
int ctui_wm_feeds_rd_side_unread(FEEDS_UI *ui, const SROW *side_row);
/* the selected folder (un)folded */
void ctui_wm_feeds_rd_fold(FEEDS_UI *ui);
void ctui_wm_feeds_rd_side_free(FEEDS_UI *ui);
/* the sidebar's selected feed, -1 if it's another row */
int ctui_wm_feeds_rd_side_feed(FEEDS_UI *ui);
/* the sidebar row showing kind (SRC_*) with key (a feed URL, a list's
 * key), selected and shown: 1, or 0 if there's none */
int ctui_wm_feeds_rd_show(FEEDS_UI *ui, int kind, const char *key);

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
const char *ctui_wm_feeds_rd_label(FEEDS_UI *ui); /* the shown source's name */

/* rd_keys.c */
/* a dialog (kind DLG_*) opened: fill non-NULL gives it an entry */
void ctui_wm_feeds_rd_dlg_open(FEEDS_UI *ui, int kind, const char *title,
                               const char *text, const char *fill,
                               const char *ok, const char *placeholder);
/* removing `feed_at` asked about */
void ctui_wm_feeds_rd_ask_remove(FEEDS_UI *ui, int feed_at);
int ctui_wm_feeds_rd_on_key(CTUI_WIDGET *self, CTUI_EVENT *event);
int ctui_wm_feeds_rd_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event);

/* the reader's main (reader.c): 0, or 1 */
/* the reader, showing folder's feeds (NULL: feed's, a URL; NULL: all) */
int ctui_wm_feeds_ui_reader(CTUI_WM_APPSHELL *shell, const char *folder,
                            const char *feed);
/* watcher.c: `ctui-feeds watch`, the poller with its tray item */
int ctui_wm_feeds_ui_watch(CTUI_WM_APPSHELL *shell);

#endif
