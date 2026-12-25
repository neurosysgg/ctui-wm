#ifndef CTUI_WM_FILES_INTERNAL_H
#define CTUI_WM_FILES_INTERNAL_H

/* ctui-files' screen, shared between its translation units (main.c and
 * the ui/ files beside it, one per concern). Private: nothing outside
 * apps/files/ui/ includes this; the logic it draws on (dir.h, ops.h, ...)
 * is apps/files/'s, tested on its own. */

#include "arcview.h"
#include "chooser.h"
#include "complete.h"
#include "dir.h"
#include "dnd.h"
#include "fields.h"
#include "fileindex.h"
#include "formquery.h"
#include "goto.h"
#include "ops.h"
#include "places.h"
#include "preview.h"
#include "saved.h"
#include "search.h"
#include "thumb.h"

#include "app/appshell.h"
#include "base/config.h"
#include "base/hubconn.h"
#include "base/plugin.h"
#include "base/spawn.h"
#include "compositor/wlsel.h"
#include "launcher/launcher.h"
#include "launcher/zcomp.h"
#include "markup/view.h"
#include "xdg/icons.h"

#include "ctui.h"
#include "widgets/border.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/form.h"
#include "widgets/table.h"
#include "widgets/tabs.h"
#include "widgets/textview.h"

#include <limits.h>
#include <stddef.h>
#include <sys/types.h>

enum {
  FOCUS_TABLE,
  FOCUS_PREVIEW,
  FOCUS_PLACES,
  FOCUS_FILTER,
  FOCUS_NAME,
  FOCUS_SEARCH /* the search's query (results.c) */
};

/* the dialog: one at a time, for a new folder, a rename, a confirm, a
 * job's progress or its conflict */
enum {
  DLG_NONE,
  DLG_MKDIR,
  DLG_RENAME,
  DLG_DELETE,
  DLG_PROGRESS,
  DLG_CONFLICT,
  DLG_REPLACE,     /* a chooser's save onto an existing file */
  DLG_EMPTY,       /* empty the trash */
  DLG_SAVE_SEARCH, /* a search's name, to keep it in the side panel */
  DLG_FORGET,      /* a saved search removed */
};

/* an archive shown as a folder (arcview.h): the file, the folder inside
 * it, its listing, and where its files are taken out to (made on first
 * use, removed at exit); file "" when none */
typedef struct {
  const CTUI_WM_ARCHIVE_OPS *ops;
  char file[PATH_MAX];
  char inner[PATH_MAX];
  CTUI_WM_ARCHIVE_ENTRY *e;
  int n;
  char tmp[PATH_MAX];
} CTUI_WM_FILES_UI_ARC;

/* "Go to" (:), zsh completing the folder (nav.c) */
typedef struct {
  int open;
  char buf[PATH_MAX];
  CTUI_ENTRY entry;
  CTUI_WM_LAUNCHER l; /* the candidates (zsh's rows through it) */
  int l_ready;
  CTUI_WM_ZCOMP z;
  int zsh_tried;
  CTUI_IO_WATCH *watch;
  char line[PATH_MAX * 2];       /* buf as zsh's line */
  int idx[CTUI_WM_LAUNCHER_MAX]; /* the candidates that are folders */
  int n, sel, scroll;            /* sel: -1 = the typed text */
} CTUI_WM_FILES_UI_GO;

/* tabs (nav.c): each one a folder of its own, the one shown in dir; saved
 * on leaving it, loaded on coming back */
#define TABS_MAX 9
typedef struct {
  char path[PATH_MAX]; /* the folder (an archive's: arc and inner too) */
  char arc[PATH_MAX];
  char inner[PATH_MAX];
  char sel[NAME_MAX + 1]; /* the selected entry */
} FILES_TAB;

/* a kind of file's icon (icons.c): what the name ends in from its first
 * dot, or the whole name without one */
#define FILES_ICON_CANDS 4
typedef struct {
  char *key;
  char cand[FILES_ICON_CANDS][64]; /* icon names, the best first */
  int ncand, at;                   /* the one asked for now */
  char *path;                      /* NULL: not yet; "": none */
} FILES_KIND;

#define CHOOSER_FILTERS 16

#define FILES_RESULT_COLS 4

/* the search (results.c): its query, the results shown in dir and the
 * folder they replaced, the child walking */
typedef struct {
  int active;  /* dir holds results */
  int running; /* the child is walking */
  int scope;   /* 0 the folder shown, 1 home */
  /* where the next start walks from, when asked for (a saved search, the
   * form's Where): "" = by scope */
  char at[PATH_MAX];
  char query[1024];
  CTUI_ENTRY entry;
  char root[PATH_MAX];
  CTUI_WM_FILES_DIR folder; /* the listing the results replaced */
  int folder_sel, folder_scroll;
  pid_t pid;
  int fd;
  CTUI_IO_WATCH *watch;
  char buf[PATH_MAX * 2 + 1024]; /* a line being read */
  size_t len;
  CTUI_WM_FILES_WALK_STATS st;
  long long started, took; /* ms */
  int capped;              /* more than the pane shows */
  CTUI_TIMER *timer;       /* the view redone after a batch */
  /* the kinds' fields shown after Modified (search.h's columns): indexes
   * into ui->ff, their titles, the child's --fields */
  int cols[FILES_RESULT_COLS], ncols;
  char titles[FILES_RESULT_COLS][16];
  char fields_arg[256];
} FILES_UI_SEARCH;

/* field names completed in a query as it's typed (complete.c): for the
 * search's entry, the filter's or the form's Also, whichever has the
 * focus; a Tab that wrote one hides it until the text changes */
enum { COMPL_NONE, COMPL_SEARCH, COMPL_FILTER, COMPL_ALSO };
typedef struct {
  CTUI_WM_FILES_COMPLETION c;
  int owner; /* COMPL_*: the entry it was worked out for */
  int sel;
  int dismissed;
  char text[1024]; /* the entry's text then */
  int ax, ay;      /* the status line's entry, where it was drawn */
} FILES_UI_COMPL;

/* the search's form (form.c, `F`): the rows' values, the rows made for
 * the type picked, the query they make */
#define FORM_ROWS (10 + CTUI_WM_FILES_FORM_KIND_MAX)
typedef struct {
  int open;
  CTUI_WM_FILES_FORM v;
  int where;        /* 0 here (the folder, or the results' start), 1 home */
  char built[1024]; /* the query it made last: F over it keeps the rows */
  CTUI_ENTRY name, kind[CTUI_WM_FILES_FORM_KIND_MAX], also;
  const char *kinds[CTUI_WM_FILES_FORM_KIND_MAX];
  char labels[CTUI_WM_FILES_FORM_KIND_MAX][16];
  int kind_row[CTUI_WM_FILES_FORM_KIND_MAX]; /* field i's row */
  int nkinds;
  int row_more; /* the "More fields" switch, -1 when the type has none */
  CTUI_FORM_ROW rows[FORM_ROWS];
  int row_type, row_size, row_modified, row_where, row_also, row_search;
  CTUI_FORM form;
  CTUI_WIDGET form_w; /* drawn inside the box, not one of the app's */
  char query[1024];
  int x, y, w, h; /* the box, as last drawn */
} FILES_UI_FORM;

/* the tag box (tags.c, `t`): what the targets share of their tags,
 * rating and comment, edited and written onto each */
typedef struct {
  int open;
  char **paths; /* the targets (ctui_wm_files_ui_targets) */
  int npaths;
  CTUI_WM_FILES_XATTRS before;
  int mixed; /* CTUI_WM_FILES_MIXED_* */
  char tags[CTUI_WM_FILES_TAGS_MAX], comment[CTUI_WM_FILES_COMMENT_MAX];
  CTUI_ENTRY tags_e, comment_e;
  CTUI_FORM_ROW rows[5];
  CTUI_FORM form;
  CTUI_WIDGET form_w; /* drawn inside the box */
  char known[4096];   /* tags in use (the index's, the folder's): "a,b" */
  int x, y, w, h;
  char title[96];
} FILES_UI_TAGS;

/* the screen's whole state: one, made in main(), handed to every function
 * here as `ui` (callbacks find it in their widget's userdata, the table's
 * or the hub connection's) */
typedef struct {
  CTUI_WM_APPSHELL sh;
  CTUI_APP app;
  CTUI_WM_FILES_DIR dir;
  CTUI_WM_FILES_PLACES places;
  CTUI_TABS_ITEM place_items[CTUI_WM_FILES_PLACES_MAX];
  CTUI_TABS side;
  CTUI_TABLE_COLUMN columns[3];
  /* the results': Name Folder Size Modified, then the search's fields */
  CTUI_TABLE_COLUMN rcolumns[4 + FILES_RESULT_COLS];
  CTUI_TABLE table;
  CTUI_TEXTVIEW text;
  /* a markdown or HTML file's preview, drawn instead of text */
  CTUI_WM_MARKUP_VIEW md;
  CTUI_WM_FILES_PREVIEW pv;
  char pv_name[PATH_MAX];
  /* the preview's picture (in kitty): a PNG kitty loads itself -- the
   * file, or its thumbnail from the freedesktop cache, made in a child
   * when missing (thumb.h), one at a time */
  int kitty;
  char thumbs[PATH_MAX]; /* the cache: ~/.cache/thumbnails */
  char pv_path[PATH_MAX];
  char img[PATH_MAX]; /* shown now, "" = none */
  pid_t thumb_pid;
  char thumb_for[PATH_MAX];
  int thumb_fd;
  CTUI_IO_WATCH *thumb_watch;
  char thumb_failed[PATH_MAX];
  /* a photo's camera line: plugins/pix's metadata reader, loaded the
   * first time a picture is previewed */
  const CTUI_WM_PIX_OPS *pix;
  int pix_tried;
  CTUI_ENTRY filter;
  FILES_UI_SEARCH srch;
  FILES_UI_FORM sf;
  FILES_UI_TAGS tg;
  FILES_UI_COMPL compl;
  /* saved searches (saved.h), under "Searches" in the side panel; the one
   * being saved (DLG_SAVE_SEARCH) or removed (DLG_FORGET) */
  CTUI_WM_FILES_SAVED saved;
  char saved_path[PATH_MAX];
  char save_query[1024];
  char save_in[PATH_MAX];
  int forget;
  /* the filter's and the search's fields: meta's too once a query named
   * one (ff.meta set: loaded; meta_tried: not again) */
  CTUI_WM_FILES_FIELDS ff;
  int meta_tried;
  int focus; /* FOCUS_* */
  char status[512];
  char home[PATH_MAX];
  int inotify;
  int wd; /* the folder's inotify watch */
  CTUI_TIMER *reload;
  /* the area inside a popup's frame (the whole terminal without one) */
  int ox, oy;
  CTUI_WIDGET frame_w;
  /* geometry, from the inner area: the columns each pane starts at (from
   * ox) and its width (0 = hidden) */
  int side_cols, pv_cols, table_x, table_cols, pv_x;
  int iw, ih; /* the inner area */
  CTUI_BORDER frame;
  CTUI_STYLE blur;       /* an unfocused pane's style: its selection muted */
  char placed[PATH_MAX]; /* the picture placed, its size */
  int placed_w, placed_h;
  CTUI_WIDGET header_w, side_w, table_w, pv_w, text_w, rules_w, status_w, dlg_w;
  /* the table's marks, one per view row, mirrored from the entries */
  unsigned char *marks;
  int open_row; /* a click's row: again opens it */
  /* the dialog: one at a time, for a new folder, a rename, a confirm, a
   * job's progress or its conflict */
  CTUI_DIALOG dlg;
  int dlg_mode; /* DLG_* */
  char dlg_text[768];
  char name[NAME_MAX + 1];
  CTUI_ENTRY name_entry;
  char rename_from[NAME_MAX + 1];
  /* the job running (copy, move, trash, delete), if any */
  CTUI_WM_FILES_JOB job;
  CTUI_IO_WATCH *job_watch;
  CTUI_TIMER *job_timer;
  int job_cut;          /* it pastes a cut: the clipboard empties after */
  int job_cut_wl;       /* ... and that cut came from the clipboard */
  int job_extract;      /* the copy job started by X in an archive */
  int quit_armed;       /* q during a job: once more stops it */
  char trash[PATH_MAX]; /* the home trash */
  char trash_files[PATH_MAX + 8]; /* trash/files */
  char view_trash[PATH_MAX];      /* the trash shown (home's or a drive's: its
                                   * files/ is dir), "" if none */
  /* the last copy/cut, for pasting when the clipboard couldn't take it
   * (no Wayland: a TTY, ssh) */
  CTUI_WM_FILES_CLIP clip;
  int clip_local;
  /* an archive shown as a folder */
  CTUI_WM_FILES_UI_ARC arc;
  /* tabs: a row of them under the header once there are two */
  FILES_TAB tabs[TABS_MAX];
  int tab_count, tab_cur;
  int tab_from[TABS_MAX + 1], tab_to[TABS_MAX + 1]; /* [count]: + */
  int tab_hover; /* 1 + the tab under the pointer (0: none) */
  /* the splitters dragged: places | files, files | preview */
  CTUI_WM_APPSHELL_SPLIT split_side, split_pv;
  CTUI_WM_FILES_UI_GO go;
  /* kitty's drag and drop (dnd.h), on while running in a kitty */
  CTUI_WM_FILES_DND dnd;
  int dnd_ok;
  /* chooser mode (--chooser=MODE, chooser.h): what's being chosen, for
   * which of the supervisor's requests, the portal's filters, a save's
   * name and the footer's buttons */
  int choose;
  unsigned choose_id;
  const char *choose_title, *choose_accept;
  CTUI_WM_FILES_FILTER filters[CHOOSER_FILTERS];
  int nfilters, cur_filter;
  char save_name[NAME_MAX + 1];
  CTUI_ENTRY save_entry;
  char replace_path[PATH_MAX];
  CTUI_WM_HUBCONN choose_conn;
  char choose_role[32];
  char **picked; /* for stdout when there's no supervisor */
  int npicked;
  int accept_x, cancel_x; /* clicks */
  /* the icons (icons.c) */
  struct {
    CTUI_WM_ICONS icons;
    int on;
    FILES_KIND *kinds;
    int nkinds, cap;
    CTUI_IO_WATCH *watch;
    int watch_fd;
  } ic;
} FILES_UI;

/* the state a widget of its own belongs to: for those whose data is
 * their table, text or dialog (the others' data is ui itself) */
#define FILES_UI_OF(self, member)                                              \
  ((FILES_UI *)((char *)(self) - offsetof(FILES_UI, member)))

static inline int in_archive(FILES_UI *ui) { return ui->arc.file[0] != '\0'; }

/* the tabs' row under the header: once there are two */
static inline int tab_rows(FILES_UI *ui) { return ui->tab_count > 1 ? 1 : 0; }

/* view.c: the directory, the preview, its thumbnails */
void ctui_wm_files_ui_status(FILES_UI *ui, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
CTUI_WM_FILE *ctui_wm_files_ui_selected(FILES_UI *ui);
void ctui_wm_files_ui_preview_update(FILES_UI *ui);
/* a link in the preview followed (opened with its default app) */
void ctui_wm_files_ui_follow_link(FILES_UI *ui, const char *url);
void ctui_wm_files_ui_table_sync(FILES_UI *ui);
void ctui_wm_files_ui_review(FILES_UI *ui);
void ctui_wm_files_ui_side_sync(FILES_UI *ui);
/* the side panel's rows from ui->places */
void ctui_wm_files_ui_places_items(FILES_UI *ui);
int ctui_wm_files_ui_in_trash(FILES_UI *ui);
int ctui_wm_files_ui_go(FILES_UI *ui, const char *path, const char *select);
void ctui_wm_files_ui_show(FILES_UI *ui, CTUI_WM_FILES_DIR *nextp,
                           const char *select, const char *trash);
void ctui_wm_files_ui_go_up(FILES_UI *ui);
int ctui_wm_files_ui_on_inotify(CTUI_WIDGET *self, CTUI_EVENT *event);

/* archive.c: archives, shown as folders */
void ctui_wm_files_ui_arc_leave(FILES_UI *ui);
int ctui_wm_files_ui_arc_go(FILES_UI *ui, const char *inner,
                            const char *select);
int ctui_wm_files_ui_arc_open(FILES_UI *ui, const char *path);
void ctui_wm_files_ui_arc_up(FILES_UI *ui);
void ctui_wm_files_ui_arc_member(FILES_UI *ui, const char *name, char *out,
                                 size_t cap);
char **ctui_wm_files_ui_arc_extract(FILES_UI *ui, char **members, int count);
char **ctui_wm_files_ui_arc_targets(FILES_UI *ui, int *count);
void ctui_wm_files_ui_arc_extract_here(FILES_UI *ui);
void ctui_wm_files_ui_arc_cleanup(FILES_UI *ui);

/* nav.c: tabs, "Go to", opening */
void ctui_wm_files_ui_tab_switch(FILES_UI *ui, int i);
void ctui_wm_files_ui_tab_new(FILES_UI *ui);
void ctui_wm_files_ui_tab_close(FILES_UI *ui, int i);
void ctui_wm_files_ui_tabs_draw(FILES_UI *ui, CTUI_WIDGET *self,
                                CTUI_COMPOSITOR *comp);
int ctui_wm_files_ui_tab_at(FILES_UI *ui, int col);
void ctui_wm_files_ui_go_open(FILES_UI *ui);
int ctui_wm_files_ui_go_key(FILES_UI *ui,
                            const CTUI_KEYPRESS_EVENT_DATA *keypress);
void ctui_wm_files_ui_go_render(FILES_UI *ui, CTUI_WIDGET *self,
                                CTUI_COMPOSITOR *comp);
void ctui_wm_files_ui_open_selected(FILES_UI *ui);
void ctui_wm_files_ui_edit_selected(FILES_UI *ui);
void ctui_wm_files_ui_git_here(FILES_UI *ui);
void ctui_wm_files_ui_go_place(FILES_UI *ui, int i);

/* jobs.c: operations, the dialog, the job */
char **ctui_wm_files_ui_targets(FILES_UI *ui, int *count);
void ctui_wm_files_ui_paths_free(char **paths, int count);
void ctui_wm_files_ui_marks_clear(FILES_UI *ui);
void ctui_wm_files_ui_marks_from_table(FILES_UI *ui);
void ctui_wm_files_ui_mark_all(FILES_UI *ui);
void ctui_wm_files_ui_clip_set(FILES_UI *ui, int op);
void ctui_wm_files_ui_paste(FILES_UI *ui);
/* the buttons' end: a pointer, whatever the libc's NULL is (glibc,
 * musl); `sentinel` has the compiler check every call ends with it */
#define DLG_END ((const char *)NULL)
void ctui_wm_files_ui_dialog_open(FILES_UI *ui, int mode, const char *title,
                                  CTUI_ENTRY *entry, int focus, ...)
    __attribute__((sentinel));
void ctui_wm_files_ui_mkdir_ask(FILES_UI *ui);
void ctui_wm_files_ui_rename_ask(FILES_UI *ui);
void ctui_wm_files_ui_delete_ask(FILES_UI *ui);
void ctui_wm_files_ui_trash(FILES_UI *ui);
void ctui_wm_files_ui_restore(FILES_UI *ui);
void ctui_wm_files_ui_empty_ask(FILES_UI *ui);
const char *ctui_wm_files_ui_job_verb(FILES_UI *ui, int kind, int done);
void ctui_wm_files_ui_job_begin(FILES_UI *ui, int kind, char **paths, int total,
                                const char *dest);
void ctui_wm_files_ui_dialog_done(FILES_UI *ui, int pick);

/* choose.c: chooser mode */
int ctui_wm_files_ui_choosing_dir(FILES_UI *ui);
int ctui_wm_files_ui_keep_file(const CTUI_WM_FILE *file, void *ctx);
const char *ctui_wm_files_ui_accept_label(FILES_UI *ui);
void ctui_wm_files_ui_choose_finish(FILES_UI *ui, char **paths, int count);
void ctui_wm_files_ui_quit_app(FILES_UI *ui);
void ctui_wm_files_ui_choose_filter_next(FILES_UI *ui);
void ctui_wm_files_ui_choose_accept(FILES_UI *ui);
int ctui_wm_files_ui_on_choose_message(CTUI_WM_HUBCONN *conn,
                                       const CTUI_JSON *msg);

/* results.c: the search's results in the main pane */
void ctui_wm_files_ui_search_open(FILES_UI *ui);
int ctui_wm_files_ui_search_key(FILES_UI *ui,
                                const CTUI_KEYPRESS_EVENT_DATA *keypress);
void ctui_wm_files_ui_search_start(FILES_UI *ui);
/* a query that doesn't parse over fields.h's fields (it may name one only
 * plugins/meta has): meta loaded (once) and the folder's filter and the
 * search over its fields from then on */
void ctui_wm_files_ui_fields(FILES_UI *ui, const char *query);
/* the index rebuilt in the background (`ctui-files --index-rebuild`):
 * asked (I) always, else only when it's grown stale */
void ctui_wm_files_ui_index_rebuild(FILES_UI *ui, int asked);
void ctui_wm_files_ui_search_stop(FILES_UI *ui);
/* back to the folder the results replaced */
void ctui_wm_files_ui_search_back(FILES_UI *ui);
/* going elsewhere: the results and their folder forgotten */
void ctui_wm_files_ui_search_drop(FILES_UI *ui);
/* what's shown read again: the folder, or the search run again */
void ctui_wm_files_ui_refresh(FILES_UI *ui, const char *select);
/* the selected result's folder, with it selected */
void ctui_wm_files_ui_search_reveal(FILES_UI *ui);
void ctui_wm_files_ui_search_title(FILES_UI *ui, char *out, size_t cap);
void ctui_wm_files_ui_search_counts(FILES_UI *ui, char *out, size_t cap);
void ctui_wm_files_ui_search_free(FILES_UI *ui);

/* form.c: the search's form, saved searches */
void ctui_wm_files_ui_form_open(FILES_UI *ui);
/* meta's fields into ui->ff, the first time something wants them */
void ctui_wm_files_ui_meta_load(FILES_UI *ui);
/* tags.c: the tag box (`t`) */
void ctui_wm_files_ui_tags_open(FILES_UI *ui);
void ctui_wm_files_ui_tags_close(FILES_UI *ui);
int ctui_wm_files_ui_tags_key(FILES_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_files_ui_tags_mouse(FILES_UI *ui,
                                const CTUI_MOUSE_EVENT_DATA *mouse);
void ctui_wm_files_ui_tags_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_files_ui_tags_render(FILES_UI *ui, CTUI_WIDGET *self,
                                  CTUI_COMPOSITOR *comp);
int ctui_wm_files_ui_form_key(FILES_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_files_ui_form_mouse(FILES_UI *ui,
                                const CTUI_MOUSE_EVENT_DATA *mouse);
void ctui_wm_files_ui_form_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_files_ui_form_render(FILES_UI *ui, CTUI_WIDGET *self,
                                  CTUI_COMPOSITOR *comp);
/* asks a name for query (walking below in) to save it under */
void ctui_wm_files_ui_save_ask(FILES_UI *ui, const char *query, const char *in);
void ctui_wm_files_ui_save_done(FILES_UI *ui);
/* place (a saved search's row in the side panel): asked, then removed */
void ctui_wm_files_ui_forget_ask(FILES_UI *ui, int place);
void ctui_wm_files_ui_forget_done(FILES_UI *ui);
/* saved search i run */
void ctui_wm_files_ui_saved_run(FILES_UI *ui, int i);
/* the saved search the results are (its index), or -1 */
int ctui_wm_files_ui_saved_shown(FILES_UI *ui);

/* complete.c: completing a field's name in a query entry (owner: COMPL_*)
 * -- worked out again after each key that edits e; a key it takes while
 * its list shows (↑↓ pick, Tab writes it; Esc is the entry's, the list
 * going with it): 1 */
void ctui_wm_files_ui_compl_update(FILES_UI *ui, CTUI_ENTRY *entry, int owner);
int ctui_wm_files_ui_compl_key(FILES_UI *ui, CTUI_ENTRY *entry, int owner,
                               const CTUI_KEYPRESS_EVENT_DATA *keypress);
void ctui_wm_files_ui_compl_close(FILES_UI *ui);
/* the list under (or above) the entry at (ax, ay), screen cells, when
 * owner's entry has the focus and there's something to show */
void ctui_wm_files_ui_compl_render(FILES_UI *ui, CTUI_WIDGET *self,
                                   CTUI_COMPOSITOR *comp, int ax, int ay,
                                   int owner);

/* draw.c: layout and drawing; makes the widgets */
void ctui_wm_files_ui_widgets_make(FILES_UI *ui);

/* input.c: keys, the mouse, drag and drop */
void ctui_wm_files_ui_input_setup(FILES_UI *ui);

/* icons.c: the files' icons in the table (in a look, in kitty) */
void ctui_wm_files_ui_icons_setup(FILES_UI *ui);
void ctui_wm_files_ui_icons_free(FILES_UI *ui);

#endif
