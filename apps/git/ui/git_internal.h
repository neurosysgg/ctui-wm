#ifndef CTUI_WM_GIT_INTERNAL_H
#define CTUI_WM_GIT_INTERNAL_H

/* ctui-git's screen: its state and the functions its files share (main.c
 * and one file per page or concern: repos.c, log.c, status.c, branches.c,
 * github.c, ghbrowse.c, memclone.c, watch.c, render.c, input.c). Private:
 * nothing outside apps/git/ui/ includes this; the tested logic is apps/git/'s
 * own headers. */

#include "gh.h"
#include "ghtree.h"
#include "gitrun.h"
#include "graph.h"
#include "parse.h"

#include "app/appshell.h"
#include "base/config.h"
#include "web/page.h"
#include "webview/webview.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/table.h"
#include "widgets/textview.h"

#include <stddef.h>

#define SHOW_MAX (16u << 20) /* a commit's output shown, at most */

enum { PAGE_REPOS, PAGE_LOG, PAGE_STATUS, PAGE_BRANCHES, PAGE_GITHUB, PAGES };

/* --- the repos (repos.c) --- */
typedef struct {
  char *path;
  char name[256]; /* a submodule's: its parent's name/its path */
  int leaf; /* where in name what the table shows starts (a submodule's path) */
  int parent, level; /* a submodule's parent (-1: none) and its depth */
  int kids, open;    /* its submodules; they're shown */
  CTUI_WM_GIT_SUMMARY sum;
  long long last; /* the last commit's time, 0 = none */
  int state;      /* 0 waiting, 1 reading, 2 read, -1 failed */
  char err[160];
} REPO;

/* --- the open repo's log (log.c) --- */
typedef struct {
  CTUI_WM_GIT_COMMIT c;
  CTUI_WM_GIT_GCELL *cells;
  int ncells, col;
} ROW;

/* --- one commit's view (log.c) --- */
enum { VIEW_LOG, VIEW_COMMIT };

/* --- the status: what's staged, changed, untracked (status.c) --- */
enum { SEC_CONFLICT, SEC_STAGED, SEC_UNSTAGED, SEC_UNTRACKED, SECS };
typedef struct {
  int sec, entry; /* entry -1: the section's title */
} SROW;

/* --- the dialog: the log's filter, a commit's message, a question, a
 * name (main.c) --- */
enum {
  DLG_FILTER,
  DLG_COMMIT,
  DLG_CONFIRM,
  DLG_SEARCH,
  DLG_FIND,
  DLG_CLONE,
  DLG_KEEP,
  DLG_BRANCH, /* from here on: name dialogs (branches.c) */
  DLG_RENAME,
  DLG_TAG,
  DLG_STASH
};

/* --- the state --- */

#define GIT_LOADERS 4  /* repos read at once (repos.c) */
#define GIT_WDS 6      /* the inotify watches on .git (watch.c) */
#define GIT_CACHE_N 64 /* a GitHub repo's files kept (ghbrowse.c) */
#define GIT_HIST_N 32  /* the files shown before */

/* a GitHub file kept, by its blob's sha (ghbrowse.c) */
typedef struct {
  char sha[41];
  char *data;
  size_t len;
  unsigned long use;
} GIT_CACHED;

/* a GitHub repo cloned into memory (memclone.c) */
typedef struct {
  char name[256]; /* "owner/name" */
  char dir[4096];
  char url[512];
  int done; /* cloned: 0 while cloning */
} GIT_CLONE;

/* the screen's whole state: one, made in main(), handed to every function
 * here as `ui` (callbacks find it in their widget's userdata or the
 * tables' ctx) */
typedef struct {
  CTUI_WM_APPSHELL sh;
  CTUI_APP app;
  CTUI_WM_APPSHELL_SPLIT split; /* a list | its diff or file, dragged */
  CTUI_WM_CONFIG *cfg;
  int page; /* PAGE_* */
  int page_from[PAGES], page_to[PAGES];
  int page_hover; /* 1 + the page tab under the pointer (0: none) */
  /* the repos (repos.c), in tree order: each one followed by its
   * submodules */
  REPO *repos;
  int repo_count, top_count;
  int *vis; /* the table's rows: repos shown */
  int vis_count;
  CTUI_TABLE repo_table;
  struct {
    CTUI_WM_GIT_JOB job;
    int repo, stage;
  } loaders[GIT_LOADERS];
  /* the open repo's log (log.c) */
  char repo[4096]; /* its top, "" = none open */
  char repo_name[256];
  ROW *rows;
  int row_count, row_cap;
  CTUI_WM_GIT_GRAPH graph;
  CTUI_WM_GIT_JOB log_job;
  int log_running;
  int log_want, log_paused;
  int log_all; /* every branch, tag and remote, not HEAD's */
  /* "" = none; words in the message, "@name" an author, ":path" a file's
   * or a dir's history */
  char filter[256];
  char filter_text[256]; /* the filter's entry (input.c) */
  CTUI_ENTRY filter_entry;
  char reselect[65]; /* re-select this commit when it arrives */
  char log_err[512];
  CTUI_TABLE log_table;
  int log_stale;          /* HEAD or a branch moved: read again when shown */
  char log_ref[512];      /* whose history: "" = HEAD's */
  char log_ref_name[512]; /* its short name, for the header */
  /* one commit's view (log.c) */
  int view;    /* VIEW_*: the commit view */
  int cv_from; /* the page the commit view is on */
  CTUI_WM_GIT_VIEW cv;
  CTUI_WM_GIT_JOB cv_job;
  int cv_loading;
  char cv_err[512];
  int cv_top, cv_hscroll, cv_page, cv_stat0;
  /* the status: what's staged, changed, untracked (status.c) */
  CTUI_WM_GIT_ENTRY *ents;
  int ent_count;
  CTUI_WM_GIT_SUMMARY st_sum;
  SROW *srows;
  int srow_count, st_sel, st_scroll, st_page;
  int st_bar_on; /* its scrollbar shown (the last render), in the last column */
  CTUI_SCROLLBAR st_bar;
  CTUI_WM_GIT_JOB st_job;
  int st_loaded, st_loading, st_again;
  char st_err[512];
  int st_focus; /* 0 the list, 1 the diff */
  /* the selected path's diff (as staged or as not), a line cursor in it */
  CTUI_WM_GIT_VIEW dv;
  CTUI_WM_GIT_JOB dv_job;
  int dv_loading, dv_sec;
  char dv_err[512];
  char dv_path[4096]; /* whose it is, "" = none */
  int dv_cur, dv_top, dv_hscroll, dv_page;
  /* a change to the index, the worktree or the refs: one at a time */
  CTUI_WM_GIT_JOB op_job;
  int op_running;
  int op_moves; /* HEAD or a branch */
  char op_what[64];
  char op_patch[4200];
  char op_force[4096]; /* a branch -d: its name, for asking about -D */
  char msg_text[1024]; /* the commit message's entry */
  CTUI_ENTRY msg_entry;
  /* following the repo's .git: its index, HEAD's reflog, the refs
   * (watch.c) */
  int inotify;
  int wds[GIT_WDS];
  int refs_moved;
  CTUI_TIMER *refresh;
  /* the branches, remote branches, tags, stashes (branches.c) */
  CTUI_WM_GIT_REF *refs;
  int ref_count;
  SROW *brows; /* sec: the kind; entry: into refs */
  int brow_count, br_sel, br_scroll, br_page;
  int br_bar_on; /* as st_bar_on */
  CTUI_SCROLLBAR br_bar;
  int br_loaded;
  CTUI_WM_GIT_JOB br_job, bs_job;
  int br_pending, br_again;
  char br_err[512];
  char name_text[512]; /* the name dialogs' entry */
  CTUI_ENTRY name_entry;
  /* GitHub: a search's results through gh, a repo's card (github.c) */
  CTUI_WM_GH_SEARCH gh;
  char gh_query[256]; /* "" = none yet */
  int gh_sort;        /* CTUI_WM_GH_SORT_* */
  int gh_running;
  int gh_card; /* the selected result's card is shown */
  CTUI_WM_GIT_JOB gh_job;
  int gh_pages;     /* read so far */
  char gh_err[512]; /* the search's failure, "" = none */
  int have_gh;      /* gh on $PATH: -1 not looked yet */
  int card_of;      /* whose card web.card holds */
  char query_text[256];
  CTUI_ENTRY query_entry;
  CTUI_TABLE gh_table;
  /* the README and the card as web pages (ghweb.c) */
  struct {
    CTUI_WM_FETCH *fx;
    CTUI_WM_WEBVIEWS views; /* the program's part of wv */
    CTUI_WM_WEBVIEW wv;     /* its page: the README */
    CTUI_WM_PAGE card;
    CTUI_DRAWN_UNDER card_under;
  } web;
  /* a GitHub repo browsed: the tree and a file (ghbrowse.c) */
  int gh_browse;
  struct {
    char repo[256], branch[256];
    CTUI_WM_GH_TREE tree;
    CTUI_WM_GIT_JOB tree_job, file_job, dir_job;
    int tree_loading;
    char tree_err[512];
    char dir_path[4096];
    int dir_running;
    char pending[4096]; /* a link's path waiting for that, "" = none */
    int *trows;
    int ntrows, sel, scroll, tree_page;
    int tree_bar_col; /* the tree's scrollbar's column (-1: none) */
    CTUI_SCROLLBAR tree_bar;
    char find[256]; /* "" = the tree, else the files matching */
    int focus;      /* 0 the tree, 1 the file */
    int shown, fetching;
    char file_msg[512];
    int file_msg_error;
    int kind; /* CTUI_WM_GH_SHOW_* of what's shown */
    CTUI_TEXTVIEW tv;
    char *hist[GIT_HIST_N]; /* the files shown before (paths): Backspace */
    int nhist;
    GIT_CACHED cache[GIT_CACHE_N];
    size_t cache_bytes;
    unsigned long tick;
    char find_text[256];
    CTUI_ENTRY find_entry;
  } ghb;
  /* GitHub repos cloned into memory (memclone.c) */
  struct {
    GIT_CLONE *clones;
    int nclones;
    char root[4096], base[4096]; /* ROOT, ROOT/PID ("" = none yet) */
    CTUI_WM_GIT_JOB clone_job, keep_job;
    int cloning; /* into clones, -1 */
    int keeping;
    char keep_dest[4096];
    char ask_name[256], ask_url[512];
    char ask_text[1024];
    char keep_text[4096];
    CTUI_ENTRY keep_entry;
    char line[512]; /* the status line's (mem_line()'s) */
  } mem;
  /* the dialog: the log's filter, a commit's message, a question, a name */
  int dlg_kind; /* DLG_* */
  CTUI_DIALOG dlg;
  char name_at[512]; /* where a new branch or tag goes, the old name */
  /* what the question would run if answered yes, and the question */
  char confirm_text[4300], confirm_what[64];
  const char *confirm_args[12];
  char confirm_arg[4096];
  CTUI_BUF confirm_patch;
  int confirm_moves;
  char status[512];
  int status_error;
  CTUI_WIDGET header_w, body_w, status_w, dlg_w;
} GIT_UI;

/* the state a widget of its own belongs to: for those whose data is their
 * dialog (the others' data is ui itself) */
#define GIT_UI_OF(self, member)                                                \
  ((GIT_UI *)((char *)(self) - offsetof(GIT_UI, member)))

/* main.c */
void ctui_wm_git_status(GIT_UI *ui, int error, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
void ctui_wm_git_first_line(const char *text, char *out, size_t cap);
void ctui_wm_git_title_set(GIT_UI *ui);

/* the state's starting values: repos.c's, github.c's, ghbrowse.c's,
 * memclone.c's */
void ctui_wm_git_repos_init(GIT_UI *ui);
void ctui_wm_git_gh_init(GIT_UI *ui);
void ctui_wm_git_ghb_init(GIT_UI *ui);
void ctui_wm_git_mem_init(GIT_UI *ui);

/* repos.c */
void ctui_wm_git_tilde(const char *in, char *out, size_t cap);
void ctui_wm_git_home_short(const char *path, char *out, size_t cap);
void ctui_wm_git_repos_free(GIT_UI *ui);
REPO *ctui_wm_git_repo_selected(GIT_UI *ui);
void ctui_wm_git_repo_fold(GIT_UI *ui, int i, int open);
void ctui_wm_git_repos_scan(GIT_UI *ui);

/* log.c */
void ctui_wm_git_rows_free(GIT_UI *ui);
void ctui_wm_git_log_start(GIT_UI *ui);
void ctui_wm_git_log_more(GIT_UI *ui);
void ctui_wm_git_repo_open(GIT_UI *ui, const char *path);
const ROW *ctui_wm_git_log_selected(GIT_UI *ui);
void ctui_wm_git_log_reload(GIT_UI *ui);
int ctui_wm_git_cv_shown(GIT_UI *ui);
void ctui_wm_git_commit_open(GIT_UI *ui, const char *hash);
void ctui_wm_git_commit_close(GIT_UI *ui);
void ctui_wm_git_cv_scroll(GIT_UI *ui, int to);
void ctui_wm_git_cv_file(GIT_UI *ui, int dir);
void ctui_wm_git_clip(const char *text);

/* status.c */
const CTUI_WM_GIT_ENTRY *ctui_wm_git_st_entry(GIT_UI *ui, int row);
char ctui_wm_git_st_letter(const CTUI_WM_GIT_ENTRY *entry, int sec);
void ctui_wm_git_st_select(GIT_UI *ui, int row, int dir);
void ctui_wm_git_status_refresh(GIT_UI *ui);
void ctui_wm_git_status_clear(GIT_UI *ui);
void ctui_wm_git_op_start(GIT_UI *ui, const char *what, const char *const *args,
                          const CTUI_BUF *patch, int moves);
void ctui_wm_git_st_toggle_file(GIT_UI *ui);
void ctui_wm_git_st_toggle_hunk(GIT_UI *ui);
void ctui_wm_git_confirm_ask(GIT_UI *ui, const char *title, const char *yes,
                             const char *what, int moves, const char *text);
void ctui_wm_git_st_discard(GIT_UI *ui, int hunk);
void ctui_wm_git_commit_ask(GIT_UI *ui);
void ctui_wm_git_commit_run(GIT_UI *ui, int amend);
void ctui_wm_git_commit_here(GIT_UI *ui, int amend);

/* branches.c */
const CTUI_WM_GIT_REF *ctui_wm_git_br_ref(GIT_UI *ui, int row);
int ctui_wm_git_br_near(GIT_UI *ui, int row, int dir);
void ctui_wm_git_branches_refresh(GIT_UI *ui);
void ctui_wm_git_branches_clear(GIT_UI *ui);
void ctui_wm_git_br_switch(GIT_UI *ui);
void ctui_wm_git_name_ask(GIT_UI *ui, int kind, const char *title,
                          const char *text, const char *fill,
                          const char *placeholder);
void ctui_wm_git_name_done(GIT_UI *ui, int pick);
void ctui_wm_git_br_at(GIT_UI *ui);
void ctui_wm_git_force_ask(GIT_UI *ui, const char *branch);
void ctui_wm_git_br_delete(GIT_UI *ui);

/* github.c */
void ctui_wm_git_gh_search(GIT_UI *ui, const char *query);
void ctui_wm_git_gh_ask(GIT_UI *ui);
void ctui_wm_git_gh_asked(GIT_UI *ui, int pick);
void ctui_wm_git_gh_render(GIT_UI *ui, CTUI_WIDGET *self,
                           CTUI_COMPOSITOR *comp);
void ctui_wm_git_gh_right(GIT_UI *ui, char *out, size_t cap);
const char *ctui_wm_git_gh_shown(GIT_UI *ui);
const char *ctui_wm_git_gh_hint(GIT_UI *ui);
int ctui_wm_git_gh_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_git_gh_mouse(GIT_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);
/* the pointer over the GitHub page, no button held: lit, its shape said;
 * 1 if something lit changed */
int ctui_wm_git_gh_hover(GIT_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);
void ctui_wm_git_gh_free(GIT_UI *ui);
void ctui_wm_git_gh_web(GIT_UI *ui, const char *url);

/* ghbrowse.c */
void ctui_wm_git_ghb_open(GIT_UI *ui, const CTUI_WM_GH_REPO *gh_repo);
void ctui_wm_git_ghb_close(GIT_UI *ui);
void ctui_wm_git_ghb_found(GIT_UI *ui, int pick);
void ctui_wm_git_ghb_render(GIT_UI *ui, CTUI_WIDGET *self,
                            CTUI_COMPOSITOR *comp);
const char *ctui_wm_git_ghb_path(GIT_UI *ui);
void ctui_wm_git_ghb_right(GIT_UI *ui, char *out, size_t cap);
const char *ctui_wm_git_ghb_hint(GIT_UI *ui);
int ctui_wm_git_ghb_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_git_ghb_mouse(GIT_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);
/* the same over a repository's files: a row, a link a hand */
void ctui_wm_git_ghb_hover(GIT_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);

/* memclone.c */
void ctui_wm_git_mem_sweep(GIT_UI *ui);
void ctui_wm_git_mem_clone(GIT_UI *ui, const CTUI_WM_GH_REPO *repo);
void ctui_wm_git_mem_asked(GIT_UI *ui, int pick);
const char *ctui_wm_git_mem_name(GIT_UI *ui, const char *path);
int ctui_wm_git_mem_shown(GIT_UI *ui);
void ctui_wm_git_mem_keep_ask(GIT_UI *ui);
void ctui_wm_git_mem_keep_done(GIT_UI *ui, int pick);
const char *ctui_wm_git_mem_line(GIT_UI *ui);
void ctui_wm_git_mem_free(GIT_UI *ui);

/* watch.c */
void ctui_wm_git_watch_repo(GIT_UI *ui);
int ctui_wm_git_on_inotify(CTUI_WIDGET *self, CTUI_EVENT *event);
int ctui_wm_git_on_focus(CTUI_WIDGET *self, CTUI_EVENT *event);

/* render.c */
void ctui_wm_git_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_git_body_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_git_full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_git_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_git_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
int ctui_wm_git_repo_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int line, int x, int w,
                               const CTUI_CELL *pen);
const char *ctui_wm_git_repo_cell(void *ctx, int row, int col, char *scratch,
                                  size_t cap);
unsigned char ctui_wm_git_repo_fg(void *ctx, int row);
int ctui_wm_git_st_list_w(int w);
/* the same, as its splitter was dragged (ui->split) */
int ctui_wm_git_list_w(const GIT_UI *ui, int w);
void ctui_wm_git_body_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_git_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_git_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* input.c */
int ctui_wm_git_on_key(CTUI_WIDGET *self, CTUI_EVENT *event);
int ctui_wm_git_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event);

/* ghweb.c: a GitHub repo's README and a result's card as web pages, drawn
 * as ctui-web draws them (webview/webview.h). init before the terminal (0,
 * or -1: no fetcher), start after ctui_wm_appshell_setup() (w: the
 * widget its fetches wake). */
int ctui_wm_git_web_init(GIT_UI *ui);
void ctui_wm_git_web_start(GIT_UI *ui, int cols, int rows, CTUI_WIDGET *widget);
void ctui_wm_git_web_free(GIT_UI *ui);
CTUI_WM_PAGE *ctui_wm_git_web_readme(GIT_UI *ui);
CTUI_WM_PAGE *ctui_wm_git_web_card(GIT_UI *ui);
/* `page` (one of the two) drawn into self, the other's drawing taken away */
void ctui_wm_git_web_draw(GIT_UI *ui, CTUI_WM_PAGE *page, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp);
/* neither shown: what's drawn under them taken away */
void ctui_wm_git_web_hide(GIT_UI *ui);

#endif
