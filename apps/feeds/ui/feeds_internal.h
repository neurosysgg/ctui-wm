#ifndef CTUI_WM_FEEDS_INTERNAL_H
#define CTUI_WM_FEEDS_INTERNAL_H

/* ctui-feeds' reader (PLAN.md "Integrations", i2): its state and what its
 * files share -- reader.c (the state, the fetches, the list, an item),
 * rd_draw.c (the drawing), rd_keys.c (keys, the mouse, the dialogs).
 * Private to apps/feeds/ui/. The layout is ctui-mail's: the sources on
 * the left (All, Starred, folders, feeds), their items on the right, an
 * item opened over the list. */

#include "store.h"

#include "app/appshell.h"
#include "base/plugin.h"
#include "markup/view.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/table.h"

extern CTUI_WM_APPSHELL g_sh;
/* the net client linked in (main.c) */
const CTUI_WM_NET_OPS *ctui_wm_feeds_net(void);

extern CTUI_WM_FEEDS g_st;

/* --- the sidebar --- */
enum { SRC_ALL, SRC_STAR, SRC_FOLDER, SRC_FEED };
typedef struct {
  int kind;
  int feed;           /* SRC_FEED: its index in g_st */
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
extern char g_src_key[4096]; /* its folder name or feed URL */
extern REF *g_refs;
extern int g_nrefs;
extern CTUI_TABLE g_list;
extern char g_filter[256]; /* words the titles must have, "" = all */

/* --- the open item --- */
extern int g_view;      /* shown over the list */
extern int g_view_row;  /* its row in the list */
extern int g_view_page; /* the linked page is shown instead of the text */
extern int g_page_loading;
extern char g_view_err[512];
extern CTUI_WM_MARKUP_VIEW g_mv;
extern CTUI_WIDGET g_mv_area;

/* --- the dialog: add, filter, rename, folder, remove --- */
enum { DLG_ADD, DLG_FILTER, DLG_RENAME, DLG_FOLDER, DLG_REMOVE };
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
void ctui_wm_feeds_rd_side_build(void);
void ctui_wm_feeds_rd_side_select(int row);
void ctui_wm_feeds_rd_side_activate(void);
int ctui_wm_feeds_rd_side_unread(const SROW *r);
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
/* the sidebar's selected feed, -1 if it's another row */
int ctui_wm_feeds_rd_side_feed(void);
void ctui_wm_feeds_rd_rename(int feed, const char *name);
void ctui_wm_feeds_rd_move(int feed, const char *folder);
void ctui_wm_feeds_rd_remove(int feed);
void ctui_wm_feeds_rd_title(void);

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
int ctui_wm_feeds_rd_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_feeds_rd_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);

/* the reader's main (reader.c): 0, or 1 */
/* the reader, showing folder's feeds (NULL: feed's, a URL; NULL: all) */
int ctui_wm_feeds_ui_reader(const char *folder, const char *feed);
/* watcher.c: `ctui-feeds watch`, the poller with its tray item */
int ctui_wm_feeds_ui_watch(void);

#endif
