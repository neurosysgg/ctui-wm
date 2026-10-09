#ifndef CTUI_WM_FILES_INTERNAL_H
#define CTUI_WM_FILES_INTERNAL_H

/* ctui-files' screen, shared between its translation units (main.c and
 * the ui/ files beside it, one per concern). Private: nothing outside
 * apps/files/ui/ includes this; the logic it draws on (dir.h, ops.h, ...)
 * is apps/files/'s, tested on its own. */

#include "arcview.h"
#include "chooser.h"
#include "dir.h"
#include "dnd.h"
#include "goto.h"
#include "ops.h"
#include "places.h"
#include "preview.h"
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

#include "ctui.h"
#include "widgets/border.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/table.h"
#include "widgets/tabs.h"
#include "widgets/textview.h"

#include <limits.h>
#include <sys/types.h>

enum { FOCUS_TABLE, FOCUS_PREVIEW, FOCUS_PLACES, FOCUS_FILTER, FOCUS_NAME };

extern CTUI_WM_APPSHELL g_sh;
extern CTUI_APP g_files_app;
extern CTUI_WM_FILES_DIR g_dir;
extern CTUI_WM_FILES_PLACES g_places;
extern CTUI_TABS g_side;
extern CTUI_TABLE_COLUMN g_columns[3];
extern CTUI_TABLE g_table;
extern CTUI_TEXTVIEW g_text;
/* a markdown or HTML file's preview, drawn instead of g_text */
extern CTUI_WM_MARKUP_VIEW g_md;
extern CTUI_WM_FILES_PREVIEW g_pv;
extern char g_pv_name[256];

/* the preview's picture (in kitty): a PNG kitty loads itself -- the file,
 * or its thumbnail from the freedesktop cache, made in a child when
 * missing (thumb.h), one at a time */
extern int g_kitty;
extern char g_thumbs[PATH_MAX]; /* the cache: ~/.cache/thumbnails */
extern char g_pv_path[PATH_MAX];
extern char g_img[PATH_MAX]; /* shown now, "" = none */
extern pid_t g_thumb_pid;
extern char g_thumb_for[PATH_MAX];
extern CTUI_ENTRY g_filter;
extern int g_focus;
extern char g_status[512];
extern char g_home[PATH_MAX];
extern int g_inotify;

/* the area inside a popup's frame (the whole terminal without one) */
extern int g_ox, g_oy;
extern CTUI_WIDGET g_frame_w;

/* geometry, from the inner area: the columns each pane starts at (from
 * g_ox) and its width (0 = hidden) */
extern int g_side_w, g_pv_w;

extern CTUI_WIDGET g_header_w, g_side_w_, g_table_w_, g_pv_w_, g_text_w,
    g_rules_w, g_status_w, g_dlg_w;

/* the table's marks, one per view row, mirrored from the entries */
extern unsigned char *g_marks;

/* the dialog: one at a time, for a new folder, a rename, a confirm, a
 * job's progress or its conflict */
enum {
  DLG_NONE,
  DLG_MKDIR,
  DLG_RENAME,
  DLG_DELETE,
  DLG_PROGRESS,
  DLG_CONFLICT,
  DLG_REPLACE, /* a chooser's save onto an existing file */
  DLG_EMPTY,   /* empty the trash */
};
extern CTUI_DIALOG g_dlg;
extern char g_dlg_text[768];
extern char g_name[NAME_MAX + 1];
extern CTUI_ENTRY g_name_entry;

/* the job running (copy, move, trash, delete), if any */
extern CTUI_WM_FILES_JOB g_job;
extern int g_quit_armed;            /* q during a job: once more stops it */
extern char g_trash[PATH_MAX];      /* the home trash */
extern char g_view_trash[PATH_MAX]; /* the trash shown (home's or a drive's:
                                     * its files/ is g_dir), "" if none */
/* the copy job started by X in an archive: says "extracted" */
extern int g_job_extract;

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
extern CTUI_WM_FILES_UI_ARC g_arc;

static inline int in_archive(void) { return g_arc.file[0] != '\0'; }

/* tabs (nav.c): a row of them under the header once there are two */
extern int g_tab_count, g_tab_cur;

static inline int tab_rows(void) { return g_tab_count > 1 ? 1 : 0; }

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
extern CTUI_WM_FILES_UI_GO g_go;

/* kitty's drag and drop (dnd.h), on while running in a kitty */
extern CTUI_WM_FILES_DND g_dnd;
extern int g_dnd_ok;

/* chooser mode (--chooser=MODE, chooser.h): what's being chosen, for
 * which of the supervisor's requests, the portal's filters, a save's name
 * and the footer's buttons */
#define CHOOSER_FILTERS 16
extern int g_choose;
extern unsigned g_choose_id;
extern const char *g_choose_title, *g_choose_accept;
extern CTUI_WM_FILES_FILTER g_filters[CHOOSER_FILTERS];
extern int g_nfilters, g_cur_filter;
extern char g_save_name[NAME_MAX + 1];
extern CTUI_ENTRY g_save_entry;
extern char g_replace_path[PATH_MAX];
extern CTUI_WM_HUBCONN g_choose_conn;
extern char **g_picked; /* for stdout when there's no supervisor */
extern int g_npicked;
extern int g_accept_x, g_cancel_x; /* clicks */

/* the last copy/cut, for pasting when the clipboard couldn't take it (no
 * Wayland: a TTY, ssh) */
extern CTUI_WM_FILES_CLIP g_clip;

/* view.c: the directory, the preview, its thumbnails */
void ctui_wm_files_ui_status(const char *fmt, ...)
    __attribute__((format(printf, 1, 2)));
CTUI_WM_FILE *ctui_wm_files_ui_selected(void);
void ctui_wm_files_ui_preview_update(void);
/* a link in the preview followed (opened with its default app) */
void ctui_wm_files_ui_follow_link(const char *url);
void ctui_wm_files_ui_table_sync(void);
void ctui_wm_files_ui_review(void);
void ctui_wm_files_ui_side_sync(void);
int ctui_wm_files_ui_in_trash(void);
int ctui_wm_files_ui_go(const char *path, const char *select);
void ctui_wm_files_ui_show(CTUI_WM_FILES_DIR *nextp, const char *select,
                           const char *trash);
void ctui_wm_files_ui_go_up(void);
int ctui_wm_files_ui_on_inotify(CTUI_WIDGET *self, CTUI_EVENT *ev);

/* archive.c: archives, shown as folders */
void ctui_wm_files_ui_arc_leave(void);
int ctui_wm_files_ui_arc_go(const char *inner, const char *select);
int ctui_wm_files_ui_arc_open(const char *path);
void ctui_wm_files_ui_arc_up(void);
void ctui_wm_files_ui_arc_member(const char *name, char *out, size_t cap);
char **ctui_wm_files_ui_arc_extract(char **members, int n);
char **ctui_wm_files_ui_arc_targets(int *n);
void ctui_wm_files_ui_arc_extract_here(void);
void ctui_wm_files_ui_arc_cleanup(void);

/* nav.c: tabs, "Go to", opening */
void ctui_wm_files_ui_tab_switch(int i);
void ctui_wm_files_ui_tab_new(void);
void ctui_wm_files_ui_tab_close(int i);
void ctui_wm_files_ui_tabs_draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
int ctui_wm_files_ui_tab_at(int col);
void ctui_wm_files_ui_go_open(void);
int ctui_wm_files_ui_go_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
void ctui_wm_files_ui_go_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_files_ui_open_selected(void);
void ctui_wm_files_ui_edit_selected(void);
void ctui_wm_files_ui_git_here(void);
void ctui_wm_files_ui_go_place(int i);

/* jobs.c: operations, the dialog, the job */
char **ctui_wm_files_ui_targets(int *n);
void ctui_wm_files_ui_paths_free(char **paths, int n);
void ctui_wm_files_ui_marks_clear(void);
void ctui_wm_files_ui_marks_from_table(void);
void ctui_wm_files_ui_mark_all(void);
void ctui_wm_files_ui_clip_set(int op);
void ctui_wm_files_ui_paste(void);
/* the buttons' end: a pointer, whatever the libc's NULL is (glibc,
 * musl); `sentinel` has the compiler check every call ends with it */
#define DLG_END ((const char *)NULL)
void ctui_wm_files_ui_dialog_open(int mode, const char *title,
                                  CTUI_ENTRY *entry, int focus, ...)
    __attribute__((sentinel));
void ctui_wm_files_ui_mkdir_ask(void);
void ctui_wm_files_ui_rename_ask(void);
void ctui_wm_files_ui_delete_ask(void);
void ctui_wm_files_ui_trash(void);
void ctui_wm_files_ui_restore(void);
void ctui_wm_files_ui_empty_ask(void);
const char *ctui_wm_files_ui_job_verb(int kind, int done);
void ctui_wm_files_ui_job_begin(int kind, char **paths, int n,
                                const char *dest);
void ctui_wm_files_ui_dialog_done(int pick);

/* choose.c: chooser mode */
int ctui_wm_files_ui_choosing_dir(void);
int ctui_wm_files_ui_keep_file(const CTUI_WM_FILE *f, void *ctx);
const char *ctui_wm_files_ui_accept_label(void);
void ctui_wm_files_ui_choose_finish(char **paths, int n);
void ctui_wm_files_ui_quit_app(void);
void ctui_wm_files_ui_choose_filter_next(void);
void ctui_wm_files_ui_choose_accept(void);
int ctui_wm_files_ui_on_choose_message(CTUI_WM_HUBCONN *conn,
                                       const CTUI_JSON *msg);

/* draw.c: layout and drawing; makes the widgets */
void ctui_wm_files_ui_widgets_make(void);

/* input.c: keys, the mouse, drag and drop */
void ctui_wm_files_ui_input_setup(void);

/* icons.c: the files' icons in the table (in a look, in kitty) */
void ctui_wm_files_ui_icons_setup(void);
void ctui_wm_files_ui_icons_free(void);

#endif
