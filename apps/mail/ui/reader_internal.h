#ifndef CTUI_WM_MAIL_READER_INTERNAL_H
#define CTUI_WM_MAIL_READER_INTERNAL_H

/* ctui-mail's reader (PLAN.md "ctui-mail", b1): its state and what its
 * files share -- reader.c (the accounts' sessions, their answers, folders,
 * the list, a message and its attachments), rd_draw.c (the drawing),
 * rd_keys.c (keys and mouse). Private to apps/mail/ui/. */

#include "accounts.h"
#include "msg.h"
#include "session.h"

#include "app/appshell.h"
#include "markup/view.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/table.h"

#include <pthread.h>

extern CTUI_WM_APPSHELL g_sh;

/* --- the accounts (reader.c) --- */
typedef struct {
  const CTUI_WM_MAIL_ACCOUNT *a;
  char *secret; /* NULL: none (err says why) */
  char scope[1024];
  CTUI_WM_MAIL_SESSION s;
  pthread_t thread;
  int started;
  int online;    /* the session said so */
  char err[256]; /* why not, or its last failure */
  CTUI_WM_MAIL_FOLDER *folders;
  int nfolders;
  int listed;       /* its folders came (from the server; the cache's show
                     * before) */
  char cache[1024]; /* its header cache (hcache.h), "" none */
  int closed;       /* folded in the sidebar */
  /* its outgoing server's secret, read with the rest at start (NULL:
   * none, smtp_err says why) */
  char *smtp_secret;
  char smtp_scope[1024];
  char smtp_err[256];
} ACCT;
extern ACCT *g_acc;
extern int g_nacc;

/* --- the sidebar: accounts and their folders --- */
typedef struct {
  int acc, folder; /* folder -1: the account's own row */
} SROW;
extern SROW *g_side;
extern int g_nside, g_side_sel, g_side_top, g_side_page;
enum { FOCUS_SIDE, FOCUS_LIST };
extern int g_focus;

/* --- the open folder and its list: row r is the message whose UID is
 * g_uids[g_count - 1 - r] (newest first) --- */
#define CHUNK 100
extern int g_cur;       /* its account, -1 none */
extern char g_box[512]; /* its name (the server's) */
extern char g_box_label[256];
extern long long g_count;  /* messages: row r is sequence number count - r */
extern unsigned *g_uids;   /* the folder's UIDs ascending, g_count of them */
extern long long g_unseen; /* -1 not known */
extern int g_opening;      /* asked, not answered yet, nothing cached */
extern int g_syncing;      /* asked, not answered yet (the cache shows) */
extern int g_gen;          /* bumped per open: stale answers dropped */
extern CTUI_TABLE g_list;
/* the list's lines, a chunk of CHUNK rows at a time */
typedef struct {
  CTUI_WM_MAIL_SUMMARY m[CHUNK];
  unsigned char have[CHUNK];
} LCHUNK;
extern LCHUNK **g_chunks;
extern unsigned char *g_asked; /* per chunk: asked for */
extern int g_nchunks;
extern char g_list_err[512];

/* --- the open message --- */
extern int g_view;               /* the message is shown over the list */
extern int g_view_row;           /* its row in the list */
extern unsigned g_view_uid;      /* its UID */
extern CTUI_WM_MAIL_HEAD g_head; /* uid 0 while it comes */
extern int g_head_have;
extern int g_html; /* HTML preferred (v switches) */
extern int g_body_loading;
extern char g_view_err[512];
extern CTUI_WM_MARKUP_VIEW g_mv;
extern char **g_text; /* per part of g_head: its text (decoded), NULL none */
extern int *g_atts;   /* the head's listed parts, by index */
extern int g_natts, g_att_sel;
/* where the drawing put things, for the mouse */
extern CTUI_WIDGET g_mv_area;
extern int g_att_row0, g_att_rows; /* attachment lines in the main widget */

extern char g_status[512];
extern int g_status_error;
extern CTUI_WIDGET g_header_w, g_side_w, g_main_w, g_status_w;

/* reader.c */
void ctui_wm_mail_rd_status(int error, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
const CTUI_WM_MAIL_SUMMARY *ctui_wm_mail_rd_row(int row);
void ctui_wm_mail_rd_side_build(void);
void ctui_wm_mail_rd_side_select(int row);
void ctui_wm_mail_rd_side_activate(void);
void ctui_wm_mail_rd_open_box(int acc, const char *name);
void ctui_wm_mail_rd_want_rows(void);
void ctui_wm_mail_rd_reload(void);
void ctui_wm_mail_rd_save(void);
void ctui_wm_mail_rd_message_open(int row);
void ctui_wm_mail_rd_message_close(void);
void ctui_wm_mail_rd_toggle_seen(int row);
void ctui_wm_mail_rd_switch_body(void);
void ctui_wm_mail_rd_link(const char *url);
void ctui_wm_mail_rd_attachment(int open);
const CTUI_WM_MAIL_FOLDER *ctui_wm_mail_rd_folder(int acc, const char *name);
void ctui_wm_mail_rd_title(void);

/* rd_draw.c */
void ctui_wm_mail_rd_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_main_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_side_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_main_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
const char *ctui_wm_mail_rd_cell(void *ctx, int row, int col, char *scratch,
                                 size_t cap);
unsigned char ctui_wm_mail_rd_fg(void *ctx, int row);

/* rd_keys.c */
int ctui_wm_mail_rd_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_mail_rd_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);

/* --- the compose screen (writer.c), over the sidebar and the list while
 * open; its dialogs in the reader's dialog widget --- */
extern int g_writing;
extern CTUI_DIALOG g_dlg;
extern CTUI_WIDGET g_write_w, g_dlg_w;
enum { WR_NEW, WR_REPLY, WR_REPLY_ALL, WR_FORWARD };
void ctui_wm_mail_wr_start(int kind);
int ctui_wm_mail_wr_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_mail_wr_mouse(const CTUI_MOUSE_EVENT_DATA *m);
void ctui_wm_mail_wr_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_wr_dialog_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_wr_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
const char *ctui_wm_mail_wr_hint(void);
const char *ctui_wm_mail_wr_title(void);
/* its pipe watched (sending's answers): 0, or -1 */
int ctui_wm_mail_wr_init(void);
/* at quit: a mail being sent finishes, one being written is kept */
void ctui_wm_mail_wr_quit(void);

/* the reader's main (reader.c): 0, or 1 */
int ctui_wm_mail_ui_reader(const char *profile_arg);

#endif
