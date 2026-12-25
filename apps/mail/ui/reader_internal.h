#ifndef CTUI_WM_MAIL_READER_INTERNAL_H
#define CTUI_WM_MAIL_READER_INTERNAL_H

/* ctui-mail's reader (PLAN.md "ctui-mail", b1): its state and what its
 * files share -- reader.c (the accounts' sessions, their answers, folders,
 * the list, a message and its attachments), rd_draw.c (the drawing),
 * rd_keys.c (keys and mouse). Private to apps/mail/ui/. */

#include "accounts.h"
#include "compose.h"
#include "msg.h"
#include "remote.h"
#include "send.h"
#include "session.h"

#include "app/appshell.h"
#include "webview/webview.h"
#include "widgets/editor.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/table.h"

#include <pthread.h>
#include <stddef.h>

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

/* --- the sidebar: accounts and their folders --- */
typedef struct {
  int acc, folder; /* folder -1: the account's own row */
} SROW;
enum { FOCUS_SIDE, FOCUS_LIST };

/* --- the open folder's list, its lines a chunk at a time --- */
#define CHUNK 100
/* the list's lines, a chunk of CHUNK rows at a time */
typedef struct {
  CTUI_WM_MAIL_SUMMARY m[CHUNK];
  unsigned char have[CHUNK];
} LCHUNK;

/* --- search (rd_search.c): a query's hits --- */
typedef struct {
  int box; /* its mailbox: hit_boxes[box] */
  CTUI_WM_MAIL_SUMMARY m;
} HIT;

/* --- the state --- */

/* a message a question or the picker is about (rd_act.c) */
typedef struct {
  const char *box;
  unsigned uid;
  unsigned flags;
  int known; /* its line is here (flags known) */
  int row;
} MAIL_TGT;

/* a move or flag change asked of the server, until its answer (rd_act.c) */
typedef struct {
  int id;
  int acc, undo; /* undo: it undoes the entry below */
  int expunge;
  char box[512], dest[512];
  unsigned *uids;
  int n;
  HIT *hits; /* the hits it took out (box names in hit_box) */
  char (*hit_box)[512];
  int nhits;
  long long unseen; /* how many of them were unread (known) */
  /* an undo's: the move it undoes (its src -> dst) */
  unsigned *u_src, *u_dst;
  int u_n;
  long long u_validity;
} MAIL_ACT;
#define MAIL_ACTS_MAX 64

/* a move that can be undone (rd_act.c) */
typedef struct {
  int acc;
  char box[512], dest[512]; /* from, to */
  long long validity;       /* dest's */
  unsigned *src, *dst;      /* the UIDs before and in dest */
  int n;
  HIT *hits; /* the hits it took (their box names in hit_box) */
  char (*hit_box)[512];
  int nhits;
  long long unseen; /* how many were unread */
} MAIL_UNDO;
#define MAIL_UNDO_KEPT 16

/* a message by its mailbox and UID; the rows kept around a change of
 * them (reader.c) */
typedef struct {
  const char *box; /* box or a hit_boxes entry: they stay put */
  unsigned uid;
} MAIL_KEY;
typedef struct {
  MAIL_KEY sel;
  int sel_row;
  MAIL_KEY *marks;
  int nmarks;
} MAIL_KEEP;

/* a session's thread, noting when it's done (reader.c) */
typedef struct {
  ACCT *a;
  volatile int done;
} MAIL_RUN;

/* the compose screen (writer.c) */
typedef struct {
  int acc; /* the account sending: acc's index */
  int kind;
  int focus;
  char to[4096], cc[4096], bcc[4096], subject[1024];
  CTUI_ENTRY e[4]; /* To, Cc, Bcc, Subject */
  CTUI_WM_EDITOR body;
  CTUI_WIDGET body_w; /* where the body was drawn, for the mouse */
  /* the message answered or forwarded */
  char *in_reply_to, *references;
  int orig_acc;
  char orig_box[512];
  unsigned orig_uid;
  /* the draft */
  char dir[4096];
  char draft[4200]; /* its file, "" until first saved */
  int dirty;
  long changed_at;
  CTUI_TIMER *timer;
  /* sending */
  int sending;
  int thread_live;
  pthread_t thread;
  CTUI_WM_MAIL_SEND job;
  CTUI_WM_MAIL_BUILT built;
  int dlg;
  char recover[4200];
  char dlg_text[600];
} MAIL_WRITER;

/* the reader's whole state: one, made in ctui_wm_mail_ui_reader(), handed
 * to every function here as `ui` (callbacks find it in their widget's,
 * the tables', the sessions' and the threads' userdata) */
typedef struct {
  CTUI_WM_APPSHELL *sh;
  CTUI_APP app;
  CTUI_WM_APPSHELL_SPLIT split; /* the sidebar | the list, dragged */
  /* the accounts */
  ACCT *acc;
  int nacc;
  MAIL_RUN *runs;
  int auto_acc; /* whose INBOX opens first, -1 */
  int agen;
  int waiting_note; /* the status line says "connecting…"/"checking…":
                     * gone once an answer comes */
  /* the sessions' answers: queued on their threads, taken on the loop's */
  pthread_mutex_t evlock;
  CTUI_WM_MAIL_EV **evq;
  int nevq, capevq;
  int evpipe[2];
  /* the sidebar */
  SROW *side;
  int nside, side_sel, side_top, side_page;
  int side_bar_col; /* the folders' scrollbar's column (-1: none) */
  CTUI_SCROLLBAR side_bar;
  int focus; /* FOCUS_* */
  /* the open folder and its list: row r is the message whose UID is
   * uids[count - 1 - r] (newest first) */
  int cur;       /* its account, -1 none */
  char box[512]; /* its name (the server's) */
  char box_label[256];
  long long count;  /* messages: row r is sequence number count - r */
  unsigned *uids;   /* the folder's UIDs ascending, count of them */
  long long unseen; /* -1 not known */
  int opening;      /* asked, not answered yet, nothing cached */
  int syncing;      /* asked, not answered yet (the cache shows) */
  int gen;          /* bumped per open: stale answers dropped */
  CTUI_TABLE list;
  CTUI_TABLE_COLUMN list_cols[5], list_cols4[4];
  LCHUNK **chunks;      /* the list's lines, a chunk of CHUNK rows at a time */
  unsigned char *asked; /* per chunk: asked for */
  int nchunks;
  char list_err[512];
  /* what's known of it besides its lines (hcache.h's) */
  long long validity, modseq, uidnext;
  int dirty; /* its lines or flags changed since the cache had them */
  MAIL_KEEP keeping;
  int keep_row; /* a re-open keeps the cursor here */
  /* search (rd_search.c): while search, the list shows the hits of a
   * query (the open folder's, or its account's folders') */
  int search; /* the list shows hits */
  int qedit;  /* the query line takes the keys */
  HIT *hits;  /* newest first */
  int nhits, cap;
  char (*hit_boxes)[512];
  int nhit_boxes;
  char qbuf[512];
  CTUI_ENTRY q;
  char qtext[512]; /* the query searched */
  int sid;         /* the search's id: answers to an older one dropped */
  int busy;        /* asked, not all answered */
  int wide;        /* the account's folders, not only the open one */
  long long found;
  int capped;     /* a folder had more hits than shown */
  int failed;     /* folders that couldn't be searched */
  char fail[256]; /* the last one's why */
  int prev_row;
  /* the open message */
  int view;               /* the message is shown over the list */
  int view_row;           /* its row in the list */
  unsigned view_uid;      /* its UID */
  char view_box[512];     /* its mailbox */
  CTUI_WM_MAIL_HEAD head; /* uid 0 while it comes */
  int head_have;
  int html; /* HTML preferred (v switches) */
  int body_loading;
  char view_err[512];
  int vgen; /* the open message's requests */
  /* the parts its sections were asked for, in order: those shown, then
   * the inline pictures (cid:) */
  int secpart[CTUI_WM_MAIL_SECS], nsecpart;
  char **text; /* per part of head: its text (decoded), NULL none */
  int *atts;   /* the head's listed parts, by index */
  int natts, att_sel;
  char tmp[4200]; /* opened attachments' dir, "" none yet */
  /* an attachment being fetched to save or open */
  struct {
    int active, open, id;
    char enc[32];
    char path[4200];
  } att_op;
  /* the body: a page drawn as ctui-web draws one (rd_web.c) */
  CTUI_WM_WEBVIEWS views; /* the program's part of wv */
  CTUI_WM_WEBVIEW wv;
  struct {
    CTUI_WM_FETCH *fx;
    CTUI_WM_MAIL_REMOTE senders; /* those said yes to, always */
    int allowed;                 /* the shown message's said yes to */
    int said;                    /* its blocked content mentioned */
    char *body;
    size_t len;
    int body_html;
    CTUI_BUF *res;
    int nres;
    int asking;
    char ask_text[512];
  } web;
  /* where the drawing put things, for the mouse */
  CTUI_WIDGET mv_area, list_area;
  int att_row0, att_rows; /* attachment lines in the main widget */
  char status[512];
  int status_error;
  char hint[200]; /* the status line's (rd_draw.c's) */
  CTUI_WIDGET header_w, side_w, main_w, status_w, pick_w, write_w, dlg_w;
  /* marks, flags, moves, undo (rd_act.c) */
  MAIL_ACT acts[MAIL_ACTS_MAX];
  int nacts, act_id;
  MAIL_UNDO undo[MAIL_UNDO_KEPT];
  int nundo;
  struct {
    int asking;  /* dlg is ours */
    MAIL_TGT *t; /* what it's about (box names copied into boxes) */
    char (*boxes)[512];
    int n;
    char text[600];
  } ask;
  /* the folder picker */
  struct {
    int open;
    MAIL_TGT *t; /* what goes (box names in boxes) */
    char (*boxes)[512];
    int n;
    char buf[256];
    CTUI_ENTRY e;
    int *rows; /* the folders shown (indices into the account's) */
    int nrows, sel, top, page;
    char (*paths)[512]; /* per folder of the account: its path as shown */
    int npaths;
    int x, y, w, h; /* the last drawing's box */
  } pk;
  /* the compose screen, over the sidebar and the list while open; its
   * dialogs in the reader's dialog widget */
  int writing;
  CTUI_DIALOG dlg;
  MAIL_WRITER wr;   /* reset by each compose */
  int sent_pipe[2]; /* the sending thread's word that it's done */
} MAIL_UI;

/* the state a widget of its own belongs to: for dlg_w, whose data is the
 * dialog (the others' data is ui itself) */
#define MAIL_UI_OF(self, member)                                               \
  ((MAIL_UI *)((char *)(self) - offsetof(MAIL_UI, member)))

/* reader.c */
void ctui_wm_mail_rd_status(MAIL_UI *ui, int error, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
/* the list's rows: the open folder's, or the search's hits */
int ctui_wm_mail_rd_rows(MAIL_UI *ui);
/* row's line (NULL: not come yet) and its mailbox */
const CTUI_WM_MAIL_SUMMARY *ctui_wm_mail_rd_row(MAIL_UI *ui, int row);
const char *ctui_wm_mail_rd_row_box(MAIL_UI *ui, int row);
/* row's UID (0: none), even while its line is still coming */
unsigned ctui_wm_mail_rd_row_uid(MAIL_UI *ui, int row);
/* g_list's count and marks follow the rows (marks kept by row) */
void ctui_wm_mail_rd_list_fit(MAIL_UI *ui);
/* a message's flags changed: its lines (the folder's, the hits'), the
 * counts follow */
void ctui_wm_mail_rd_set_flags(MAIL_UI *ui, const char *box, unsigned uid,
                               unsigned flags);
/* messages gone from box (moved, deleted): out of the lists and the
 * counts at once, the cursor and the marks kept on what stays */
void ctui_wm_mail_rd_drop(MAIL_UI *ui, const char *box, const unsigned *uids,
                          int total);
/* around a change of the rows: the cursor, the marks and the open
 * message stay on their messages */
void ctui_wm_mail_rd_keep_begin(MAIL_UI *ui);
void ctui_wm_mail_rd_keep_end(MAIL_UI *ui);
/* the open folder asked again: what changed */
void ctui_wm_mail_rd_resync(MAIL_UI *ui);
/* `req` asked of acc's session (its uids, set and data are then the
 * session's, or freed here) */
void ctui_wm_mail_rd_ask(MAIL_UI *ui, int acc, CTUI_WM_MAIL_REQ *req);
void ctui_wm_mail_rd_side_build(MAIL_UI *ui);
void ctui_wm_mail_rd_side_select(MAIL_UI *ui, int row);
void ctui_wm_mail_rd_side_activate(MAIL_UI *ui);
void ctui_wm_mail_rd_open_box(MAIL_UI *ui, int acc, const char *name_in);
void ctui_wm_mail_rd_want_rows(MAIL_UI *ui);
void ctui_wm_mail_rd_reload(MAIL_UI *ui);
void ctui_wm_mail_rd_save(MAIL_UI *ui);
const CTUI_WM_MAIL_FOLDER *ctui_wm_mail_rd_folder(MAIL_UI *ui, int acc,
                                                  const char *name);
void ctui_wm_mail_rd_title(MAIL_UI *ui);

/* rd_message.c: the open message */
void ctui_wm_mail_rd_message_open(MAIL_UI *ui, int row);
void ctui_wm_mail_rd_message_close(MAIL_UI *ui);
/* plain text <-> HTML, when the mail has both */
void ctui_wm_mail_rd_switch_body(MAIL_UI *ui);
/* a web link opened outside */
void ctui_wm_mail_rd_link(MAIL_UI *ui, const char *url);
/* the selected attachment saved (open 0) or opened */
void ctui_wm_mail_rd_attachment(MAIL_UI *ui, int open);
/* the sessions' answers for it: its head (the parts to show asked for,
 * the attachments listed), the parts' bytes, an attachment's */
void ctui_wm_mail_rd_head_came(MAIL_UI *ui, CTUI_WM_MAIL_EV *event);
void ctui_wm_mail_rd_sections_came(MAIL_UI *ui, CTUI_WM_MAIL_EV *event);
void ctui_wm_mail_rd_attachment_came(MAIL_UI *ui, CTUI_WM_MAIL_EV *event);
/* the temporary dir opened attachments went to, emptied and gone */
void ctui_wm_mail_rd_tmp_remove(MAIL_UI *ui);

/* rd_draw.c */
void ctui_wm_mail_rd_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_main_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_side_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_main_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_rd_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
int ctui_wm_mail_rd_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                              CTUI_COMPOSITOR *comp, int line, int x, int w,
                              const CTUI_CELL *pen);
const char *ctui_wm_mail_rd_cell(void *ctx, int row, int col, char *scratch,
                                 size_t cap);
unsigned char ctui_wm_mail_rd_fg(void *ctx, int row);

/* rd_search.c */
void ctui_wm_mail_rd_search_begin(MAIL_UI *ui); /* the query line opened (/) */
int ctui_wm_mail_rd_search_key(MAIL_UI *ui,
                               const CTUI_KEYPRESS_EVENT_DATA *keypress);
/* the query searched: the open folder, or (wide) its account */
void ctui_wm_mail_rd_search_run(MAIL_UI *ui, int wide);
void ctui_wm_mail_rd_search_end(MAIL_UI *ui); /* back to the folder */
void ctui_wm_mail_rd_search_event(MAIL_UI *ui, CTUI_WM_MAIL_EV *event);
/* the line over the hits (or the query being typed) in row 0 of self */
void ctui_wm_mail_rd_search_line(MAIL_UI *ui, CTUI_WIDGET *self,
                                 CTUI_COMPOSITOR *comp);
/* what the header's right says while searching */
void ctui_wm_mail_rd_search_summary(MAIL_UI *ui, char *out, size_t cap);
/* the hit of box's uid, -1 none */
int ctui_wm_mail_rd_search_find(MAIL_UI *ui, const char *box, unsigned uid);
/* hits put back (a failed move), by date */
void ctui_wm_mail_rd_search_put(MAIL_UI *ui, const HIT *h, int count);
/* hits' box index of a mailbox name (added when new), -1 without memory */
int ctui_wm_mail_rd_search_box(MAIL_UI *ui, const char *box);

/* rd_act.c: marks, flags, moves (to Trash, Archive, Junk, a folder
 * picked), undo */
enum { ACT_TRASH, ACT_ARCHIVE, ACT_JUNK, ACT_PICK };
void ctui_wm_mail_act_flag(MAIL_UI *ui,
                           unsigned bit); /* SEEN or FLAGGED, toggled */
void ctui_wm_mail_act_move(MAIL_UI *ui, int kind);
void ctui_wm_mail_act_undo(MAIL_UI *ui);
void ctui_wm_mail_act_event(MAIL_UI *ui, CTUI_WM_MAIL_EV *event);
int ctui_wm_mail_act_marked(MAIL_UI *ui);
void ctui_wm_mail_act_mark_all(MAIL_UI *ui);
void ctui_wm_mail_act_mark_clear(MAIL_UI *ui);
void ctui_wm_mail_act_mark_extend(MAIL_UI *ui, int dir); /* shift+up/down */
/* the folder picker or a question of ours is open: it takes the keys */
int ctui_wm_mail_act_busy(MAIL_UI *ui);
int ctui_wm_mail_act_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_mail_act_mouse(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);
void ctui_wm_mail_act_pick_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_act_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* rd_keys.c */
int ctui_wm_mail_rd_on_key(CTUI_WIDGET *self, CTUI_EVENT *event);
int ctui_wm_mail_rd_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event);

/* --- the compose screen (writer.c), over the sidebar and the list while
 * open; its dialogs in the reader's dialog widget --- */
enum { WR_NEW, WR_REPLY, WR_REPLY_ALL, WR_FORWARD };
void ctui_wm_mail_wr_start(MAIL_UI *ui, int kind);
int ctui_wm_mail_wr_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_mail_wr_mouse(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);
/* the pointer over the writer, no button held: its shape (the I-beam over
 * the text), a dialog's button lit; 1 if something lit changed */
int ctui_wm_mail_wr_hover(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);
void ctui_wm_mail_wr_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_wr_dialog_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_mail_wr_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
const char *ctui_wm_mail_wr_hint(MAIL_UI *ui);
const char *ctui_wm_mail_wr_title(MAIL_UI *ui);
/* its pipe watched (sending's answers): 0, or -1 */
int ctui_wm_mail_wr_init(MAIL_UI *ui);
/* at quit: a mail being sent finishes, one being written is kept */
void ctui_wm_mail_wr_quit(MAIL_UI *ui);

/* the reader's main (reader.c): 0, or 1 */
int ctui_wm_mail_ui_reader(CTUI_WM_APPSHELL *shell, const char *profile_arg);

/* rd_web.c: the body as a web page -- its inline (cid:) pictures from
 * the message's parts, its remote content once the reader says so
 * (remote.h). init before the terminal (0, or -1: no fetcher), start
 * after ctui_wm_appshell_setup(). */
int ctui_wm_mail_web_init(MAIL_UI *ui);
void ctui_wm_mail_web_start(MAIL_UI *ui, int cols, int rows);
void ctui_wm_mail_web_free(MAIL_UI *ui);
/* the open message's body shown (HTML, else plain text) */
void ctui_wm_mail_web_show(MAIL_UI *ui, const char *body, size_t len, int html);
/* part's bytes (decoded; taken) for its cid: URLs */
void ctui_wm_mail_web_resource(MAIL_UI *ui, int part, char *bytes, size_t len);
/* the message gone: its body, pictures and say-so */
void ctui_wm_mail_web_clear(MAIL_UI *ui);
void ctui_wm_mail_web_draw(MAIL_UI *ui, CTUI_WIDGET *body,
                           CTUI_COMPOSITOR *comp);
/* something else drawn where the body was */
void ctui_wm_mail_web_hide(MAIL_UI *ui);
/* L: the box asking whether its remote content may come */
void ctui_wm_mail_web_ask(MAIL_UI *ui);
int ctui_wm_mail_web_busy(MAIL_UI *ui);
int ctui_wm_mail_web_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_mail_web_mouse(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);

#endif
