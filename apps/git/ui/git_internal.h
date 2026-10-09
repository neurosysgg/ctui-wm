#ifndef CTUI_WM_GIT_INTERNAL_H
#define CTUI_WM_GIT_INTERNAL_H

/* ctui-git's screen: its state and the functions its files share (main.c
 * and one file per page or concern: repos.c, log.c, status.c, branches.c,
 * github.c, ghbrowse.c, memclone.c, watch.c, render.c, input.c). Private:
 * nothing outside apps/git/ui/ includes this; the tested logic is apps/git/'s
 * own headers. */

#include "gh.h"
#include "gitrun.h"
#include "graph.h"
#include "parse.h"

#include "app/appshell.h"
#include "base/config.h"
#include "markup/view.h"
#include "web/page.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/table.h"

#include <stddef.h>

#define SHOW_MAX (16u << 20) /* a commit's output shown, at most */

extern CTUI_WM_APPSHELL g_sh;
extern CTUI_WM_CONFIG *g_cfg;

enum { PAGE_REPOS, PAGE_LOG, PAGE_STATUS, PAGE_BRANCHES, PAGE_GITHUB, PAGES };
extern int g_page;
extern int g_page_from[PAGES], g_page_to[PAGES];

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
/* the repos in tree order: each one followed by its submodules */
extern REPO *g_repos;
extern int g_repo_count, g_top_count;
extern int *g_vis; /* the table's rows: repos shown */
extern CTUI_TABLE g_repo_table;

/* --- the open repo's log (log.c) --- */
typedef struct {
  CTUI_WM_GIT_COMMIT c;
  CTUI_WM_GIT_GCELL *cells;
  int ncells, col;
} ROW;
extern char g_repo[4096]; /* its top, "" = none open */
extern char g_repo_name[256];
extern ROW *g_rows;
extern int g_row_count;
extern CTUI_WM_GIT_JOB g_log_job;
extern int g_log_running;
extern int g_log_all; /* every branch, tag and remote, not HEAD's */
/* "" = none; words in the message, "@name" an author, ":path" a file's or
 * a dir's history */
extern char g_filter[256];
extern char g_log_err[512];
extern CTUI_TABLE g_log_table;
extern int g_log_stale;     /* HEAD or a branch moved: read again when shown */
extern char g_log_ref[512]; /* whose history: "" = HEAD's */
extern char g_log_ref_name[512]; /* its short name, for the header */

/* --- one commit's view (log.c) --- */
enum { VIEW_LOG, VIEW_COMMIT };
extern int g_view; /* the commit view */
extern CTUI_WM_GIT_VIEW g_cv;
extern CTUI_WM_GIT_JOB g_cv_job;
extern int g_cv_loading;
extern char g_cv_err[512];
extern int g_cv_top, g_cv_hscroll, g_cv_page, g_cv_stat0;

/* --- the status: what's staged, changed, untracked (status.c) --- */
enum { SEC_CONFLICT, SEC_STAGED, SEC_UNSTAGED, SEC_UNTRACKED, SECS };
typedef struct {
  int sec, entry; /* entry -1: the section's title */
} SROW;
extern CTUI_WM_GIT_ENTRY *g_ents;
extern CTUI_WM_GIT_SUMMARY g_st_sum;
extern SROW *g_srows;
extern int g_srow_count, g_st_sel, g_st_scroll, g_st_page;
extern int g_st_loaded, g_st_loading;
extern char g_st_err[512];
extern int g_st_focus; /* 0 the list, 1 the diff */
/* the selected path's diff (as staged or as not), a line cursor in it */
extern CTUI_WM_GIT_VIEW g_dv;
extern int g_dv_loading, g_dv_sec;
extern char g_dv_err[512];
extern char g_dv_path[4096]; /* whose it is, "" = none */
extern int g_dv_cur, g_dv_top, g_dv_hscroll, g_dv_page;
/* a change to the index, the worktree or the refs: one at a time */
extern CTUI_WM_GIT_JOB g_op_job;
extern int g_op_running;
extern char g_op_patch[4200];
extern char g_op_force[4096]; /* a branch -d: its name, for asking about -D */

/* following the repo's .git: its index, HEAD's reflog, the refs
 * (watch.c) */
extern int g_inotify;

/* --- the branches, remote branches, tags, stashes (branches.c) --- */
extern CTUI_WM_GIT_REF *g_refs;
extern int g_ref_count;
extern SROW *g_brows; /* sec: the kind; entry: into g_refs */
extern int g_brow_count, g_br_sel, g_br_scroll, g_br_page;
extern int g_br_loaded;
extern char g_br_err[512];

/* --- GitHub: a search's results through gh, a repo's card (github.c)
 * --- */
extern CTUI_WM_GH_SEARCH g_gh;
extern char g_gh_query[256]; /* "" = none yet */
extern int g_gh_sort;        /* CTUI_WM_GH_SORT_* */
extern int g_gh_running;
extern int g_gh_card; /* the selected result's card is shown */
/* its repo browsed: the tree and a file (ghbrowse.c) */
extern int g_gh_browse;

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
extern int g_dlg_kind;
extern CTUI_DIALOG g_dlg;
extern char g_name_at[512]; /* where a new branch or tag goes, the old name */
/* what the question would run if answered yes, and the question */
extern char g_confirm_text[4300], g_confirm_what[64];
extern const char *g_confirm_args[12];
extern char g_confirm_arg[4096];
extern CTUI_BUF g_confirm_patch;
extern int g_confirm_moves;

extern char g_status[512];
extern int g_status_error;
extern CTUI_WIDGET g_header_w, g_body_w;

/* main.c */
void ctui_wm_git_status(int error, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
void ctui_wm_git_first_line(const char *s, char *out, size_t cap);
void ctui_wm_git_title_set(void);

/* repos.c */
void ctui_wm_git_tilde(const char *in, char *out, size_t cap);
void ctui_wm_git_home_short(const char *path, char *out, size_t cap);
void ctui_wm_git_repos_free(void);
REPO *ctui_wm_git_repo_selected(void);
void ctui_wm_git_repo_fold(int i, int open);
void ctui_wm_git_repos_scan(void);

/* log.c */
void ctui_wm_git_rows_free(void);
void ctui_wm_git_log_start(void);
void ctui_wm_git_log_more(void);
void ctui_wm_git_repo_open(const char *path);
const ROW *ctui_wm_git_log_selected(void);
void ctui_wm_git_log_reload(void);
int ctui_wm_git_cv_shown(void);
void ctui_wm_git_commit_open(const char *hash);
void ctui_wm_git_commit_close(void);
void ctui_wm_git_cv_scroll(int to);
void ctui_wm_git_cv_file(int dir);
void ctui_wm_git_clip(const char *s);

/* status.c */
const CTUI_WM_GIT_ENTRY *ctui_wm_git_st_entry(int row);
char ctui_wm_git_st_letter(const CTUI_WM_GIT_ENTRY *e, int sec);
void ctui_wm_git_st_select(int row, int dir);
void ctui_wm_git_status_refresh(void);
void ctui_wm_git_status_clear(void);
void ctui_wm_git_op_start(const char *what, const char *const *args,
                          const CTUI_BUF *patch, int moves);
void ctui_wm_git_st_toggle_file(void);
void ctui_wm_git_st_toggle_hunk(void);
void ctui_wm_git_confirm_ask(const char *title, const char *yes,
                             const char *what, int moves, const char *text);
void ctui_wm_git_st_discard(int hunk);
void ctui_wm_git_commit_ask(void);
void ctui_wm_git_commit_run(int amend);
void ctui_wm_git_commit_here(int amend);

/* branches.c */
const CTUI_WM_GIT_REF *ctui_wm_git_br_ref(int row);
int ctui_wm_git_br_near(int row, int dir);
void ctui_wm_git_branches_refresh(void);
void ctui_wm_git_branches_clear(void);
void ctui_wm_git_br_switch(void);
void ctui_wm_git_name_ask(int kind, const char *title, const char *text,
                          const char *fill, const char *placeholder);
void ctui_wm_git_name_done(int pick);
void ctui_wm_git_br_at(void);
void ctui_wm_git_force_ask(const char *branch);
void ctui_wm_git_br_delete(void);

/* github.c */
void ctui_wm_git_gh_search(const char *query);
void ctui_wm_git_gh_ask(void);
void ctui_wm_git_gh_asked(int pick);
void ctui_wm_git_gh_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_git_gh_right(char *out, size_t cap);
const char *ctui_wm_git_gh_shown(void);
const char *ctui_wm_git_gh_hint(void);
int ctui_wm_git_gh_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_git_gh_mouse(const CTUI_MOUSE_EVENT_DATA *m);
void ctui_wm_git_gh_free(void);
void ctui_wm_git_gh_web(const char *url);

/* ghbrowse.c */
void ctui_wm_git_ghb_open(const CTUI_WM_GH_REPO *r);
void ctui_wm_git_ghb_close(void);
void ctui_wm_git_ghb_found(int pick);
void ctui_wm_git_ghb_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
const char *ctui_wm_git_ghb_path(void);
void ctui_wm_git_ghb_right(char *out, size_t cap);
const char *ctui_wm_git_ghb_hint(void);
int ctui_wm_git_ghb_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_git_ghb_mouse(const CTUI_MOUSE_EVENT_DATA *m);

/* memclone.c */
void ctui_wm_git_mem_sweep(void);
void ctui_wm_git_mem_clone(const CTUI_WM_GH_REPO *r);
void ctui_wm_git_mem_asked(int pick);
const char *ctui_wm_git_mem_name(const char *path);
int ctui_wm_git_mem_shown(void);
void ctui_wm_git_mem_keep_ask(void);
void ctui_wm_git_mem_keep_done(int pick);
const char *ctui_wm_git_mem_line(void);
void ctui_wm_git_mem_free(void);

/* watch.c */
void ctui_wm_git_watch_repo(void);
int ctui_wm_git_on_inotify(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_git_on_focus(CTUI_WIDGET *self, CTUI_EVENT *ev);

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
void ctui_wm_git_body_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_git_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_git_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* input.c */
int ctui_wm_git_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_git_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);

/* ghweb.c: a GitHub repo's README and a result's card as web pages, drawn
 * as ctui-web draws them (webview/webview.h). init before the terminal (0,
 * or -1: no fetcher), start after ctui_wm_appshell_setup() (w: the
 * widget its fetches wake). */
int ctui_wm_git_web_init(void);
void ctui_wm_git_web_start(int cols, int rows, CTUI_WIDGET *w);
void ctui_wm_git_web_free(void);
CTUI_WM_PAGE *ctui_wm_git_web_readme(void);
CTUI_WM_PAGE *ctui_wm_git_web_card(void);
/* p (one of the two) drawn into self, the other's drawing taken away */
void ctui_wm_git_web_draw(CTUI_WM_PAGE *p, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp);
/* neither shown: what's drawn under them taken away */
void ctui_wm_git_web_hide(void);

#endif
