/* ctui-files: a file manager in the terminal (phase 12, step 3). A
 * places sidebar, the directory as a table, a preview of the selection,
 * a status line; opening through the app shell (app/appshell.h); marks,
 * the clipboard, new folders, renames, and copy/move/trash/delete as a
 * job in a child (ops.h) with a progress box. See docs/files.md. */
#define _GNU_SOURCE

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
#include "compositor/wlsel.h"
#include "config.h"
#include "hubconn.h"
#include "launcher/launcher.h"
#include "launcher/zcomp.h"
#include "plugin.h"

#include "ctui.h"
#include "widgets/border.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/table.h"
#include "widgets/tabs.h"
#include "widgets/textview.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <ftw.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define RELOAD_MS 150 /* a burst of changes, read once */
#define JOB_BOX_MS 300 /* a job's progress box, once it's taken this long */
#define PASTE_MS 1000  /* the clipboard's owner has this long to answer */

enum { FOCUS_TABLE, FOCUS_PREVIEW, FOCUS_PLACES, FOCUS_FILTER, FOCUS_NAME };

static CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app;
static CTUI_WM_FILES_DIR g_dir;
static CTUI_WM_FILES_PLACES g_places;
static CTUI_TABS_ITEM g_place_items[CTUI_WM_FILES_PLACES_MAX];
static CTUI_TABS g_side = {.items = g_place_items, .vertical = 1};
static CTUI_TABLE_COLUMN g_columns[] = {
    {.title = "Name"},
    {.title = "Size", .width = 7, .align_right = 1},
    {.title = "Modified", .width = 12},
};
static CTUI_TABLE g_table = {.columns = g_columns,
                             .column_count = 3,
                             .header = 1,
                             .sort_col = 0};
static CTUI_TEXTVIEW g_text = {.wrap = 1};
static CTUI_WM_FILES_PREVIEW g_pv;
static char g_pv_name[256];

/* the preview's picture (in kitty): a PNG kitty loads itself -- the file,
 * or its thumbnail from the freedesktop cache, made in a child when
 * missing (thumb.h), one at a time */
#define PV_IMAGE_ID 0x7F11E5u
#define PV_PNG_DIRECT (4 << 20) /* a PNG this small shows as it is */
static int g_kitty;
static char g_thumbs[PATH_MAX]; /* the cache: ~/.cache/thumbnails */
static char g_pv_path[PATH_MAX];
static char g_img[PATH_MAX]; /* shown now, "" = none */
static char g_placed[PATH_MAX];
static int g_placed_w, g_placed_h;
static pid_t g_thumb_pid;
static int g_thumb_fd = -1;
static CTUI_IO_WATCH *g_thumb_watch;
static char g_thumb_for[PATH_MAX], g_thumb_failed[PATH_MAX];
static CTUI_ENTRY g_filter = {.buf = g_dir.filter,
                              .cap = sizeof g_dir.filter,
                              .placeholder = "filter"};
static int g_focus = FOCUS_TABLE;
/* an unfocused pane's style: its selection as a muted bar (the focused
 * pane's alone is bright, so Tab shows where it went) */
static CTUI_STYLE g_blur;
static char g_status[512];
static char g_home[PATH_MAX];
static int g_inotify = -1, g_wd = -1;
static CTUI_TIMER *g_reload;

/* the area inside a popup's frame (the whole terminal without one) */
static int g_ox, g_oy, g_iw, g_ih;
static CTUI_BORDER g_frame;
static CTUI_WIDGET g_frame_w;

/* geometry, from the inner area: the columns each pane starts at (from
 * g_ox) and its width (0 = hidden) */
static int g_side_w, g_table_x, g_table_w, g_pv_x, g_pv_w;

static CTUI_WIDGET g_header_w, g_side_w_, g_table_w_, g_pv_w_, g_text_w,
    g_rules_w, g_status_w, g_dlg_w;

/* the table's marks, one per view row, mirrored from the entries */
static unsigned char *g_marks;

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
static CTUI_DIALOG g_dlg = {.progress = -1};
static int g_dlg_mode;
static char g_dlg_text[768];
static char g_name[NAME_MAX + 1];
static CTUI_ENTRY g_name_entry = {.buf = g_name, .cap = sizeof g_name};
static char g_rename_from[NAME_MAX + 1];

/* the job running (copy, move, trash, delete), if any */
static CTUI_WM_FILES_JOB g_job = {.from_child = -1, .to_child = -1};
static CTUI_IO_WATCH *g_job_watch;
static CTUI_TIMER *g_job_timer;
static int g_job_cut;    /* it pastes a cut: the clipboard empties after */
static int g_job_cut_wl; /* ... and that cut came from the clipboard */
static int g_quit_armed; /* q during a job: once more stops it */
static char g_trash[PATH_MAX];            /* the home trash */
static char g_trash_files[PATH_MAX + 8]; /* g_trash/files */
static char g_view_trash[PATH_MAX]; /* the trash shown (home's or a drive's:
                                     * its files/ is g_dir), "" if none */
/* an archive shown as a folder (arcview.h): the file, the folder inside
 * it, its listing, and where its files are taken out to (made on first
 * use, removed at exit); file "" when none */
static struct {
  const CTUI_WM_ARCHIVE_OPS *ops;
  char file[PATH_MAX];
  char inner[PATH_MAX];
  CTUI_WM_ARCHIVE_ENTRY *e;
  int n;
  char tmp[PATH_MAX];
} g_arc;

static int in_archive(void) { return g_arc.file[0] != '\0'; }

/* tabs (Norton Commander style, in principle): each one a folder of its
 * own, the one shown in g_dir; saved on leaving it, loaded on coming back.
 * A row of them under the header once there are two. */
#define TABS_MAX 9
typedef struct {
  char path[PATH_MAX];  /* the folder (an archive's: arc and inner too) */
  char arc[PATH_MAX];
  char inner[PATH_MAX];
  char sel[NAME_MAX + 1]; /* the selected entry */
} FTAB;
static FTAB g_tabs[TABS_MAX];
static int g_tab_count = 1, g_tab_cur;
static int g_tab_from[TABS_MAX + 1], g_tab_to[TABS_MAX + 1]; /* [count]: + */

static int tab_rows(void) { return g_tab_count > 1 ? 1 : 0; }
/* kitty's drag and drop (dnd.h), on while running in a kitty */
static CTUI_WM_FILES_DND g_dnd;
static int g_dnd_ok;

/* chooser mode (--chooser=MODE, chooser.h): what's being chosen, for
 * which of the supervisor's requests, the portal's filters, a save's name
 * and the footer's buttons */
#define CHOOSER_FILTERS 16
static int g_choose;
static unsigned g_choose_id;
static const char *g_choose_title, *g_choose_accept;
static CTUI_WM_FILES_FILTER g_filters[CHOOSER_FILTERS];
static int g_nfilters, g_cur_filter = -1;
static char g_save_name[NAME_MAX + 1];
static CTUI_ENTRY g_save_entry = {.buf = g_save_name,
                                  .cap = sizeof g_save_name,
                                  .placeholder = "name"};
static char g_replace_path[PATH_MAX];
static CTUI_WM_HUBCONN g_choose_conn = {.fd = -1}; /* unstarted */
static char **g_picked; /* for stdout when there's no supervisor */
static int g_npicked;
static int g_accept_x = -1, g_cancel_x = -1, g_buttons_w; /* clicks */

/* the last copy/cut, for pasting when the clipboard couldn't take it (no
 * Wayland: a TTY, ssh) */
static CTUI_WM_FILES_CLIP g_clip;
static int g_clip_local;

/* --- the directory --- */

static void status(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void status(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
}

static CTUI_WM_FILE *selected(void) {
  return g_dir.shown_count > 0 && g_table.selected < g_dir.shown_count
             ? ctui_wm_files_at(&g_dir, g_table.selected)
             : NULL;
}

static void thumb_start(const char *path, int kind, time_t mtime);
static int in_trash(void);

/* the selection's picture: the PNG itself, a cached thumbnail, or one
 * being made */
static void image_for(const char *path, const CTUI_WM_FILE *f) {
  int kind = ctui_wm_files_thumb_kind(g_pv.type);
  if (!kind || f->is_dir) {
    return;
  }
  if (!strcmp(g_pv.type, "image/png") && f->size < PV_PNG_DIRECT) {
    snprintf(g_img, sizeof g_img, "%s", path);
  } else if (ctui_wm_files_thumb_find(g_thumbs, path, f->mtime, g_img,
                                      sizeof g_img) != 0 &&
             strcmp(path, g_thumb_failed) != 0) {
    thumb_start(path, kind, f->mtime);
  }
}

static void arc_member(const char *name, char *out, size_t cap);
static char **arc_extract(char **members, int n);

/* what the preview takes out of an archive to show: a member this big at
 * most, from an archive this big at most */
#define PREVIEW_ARC_MEMBER (1 << 20)
#define PREVIEW_ARC_MAX (100LL << 20)

static void preview_update(void) {
  CTUI_WM_FILE *f = selected();
  if (f && !strcmp(g_pv_name, f->name) && g_pv.info[0]) {
    return;
  }
  ctui_wm_files_preview_free(&g_pv);
  ctui_textview_free(&g_text);
  g_pv = (CTUI_WM_FILES_PREVIEW){0};
  g_pv_name[0] = '\0';
  g_pv_path[0] = '\0';
  g_img[0] = '\0';
  if (!f || !g_pv_w) {
    return;
  }
  char path[PATH_MAX];
  if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0) {
    return;
  }
  struct stat ast;
  if (in_archive() && !f->is_dir && f->size <= PREVIEW_ARC_MEMBER &&
      stat(g_arc.file, &ast) == 0 && ast.st_size <= PREVIEW_ARC_MAX) {
    /* small enough to take out for a look (a .tar.gz is read from its
     * start for every one) */
    char member[PATH_MAX];
    arc_member(f->name, member, sizeof member);
    char *one[] = {member};
    char **out = arc_extract(one, 1);
    if (out) {
      snprintf(path, sizeof path, "%s", out[0]);
      free(out[0]);
      free(out);
    }
  }
  snprintf(g_pv_name, sizeof g_pv_name, "%s", f->name);
  snprintf(g_pv_path, sizeof g_pv_path, "%s", path);
  if (in_archive() && f->is_dir) {
    /* nothing on disk to read: counted from the archive's listing */
    char member[PATH_MAX];
    arc_member(f->name, member, sizeof member);
    CTUI_WM_FILES_DIR in = {.hidden = 1};
    int n = ctui_wm_files_arc_dir(&in, g_arc.file, g_arc.e, g_arc.n, member) == 0
                ? in.all_count
                : 0;
    ctui_wm_files_free(&in);
    snprintf(g_pv.type, sizeof g_pv.type, "inode/directory");
    snprintf(g_pv.info, sizeof g_pv.info, "folder, %d item%s", n,
             n == 1 ? "" : "s");
    return;
  }
  ctui_wm_files_preview(&g_pv, path, f, time(NULL));
  char from[PATH_MAX];
  time_t deleted;
  if (in_trash() && ctui_wm_files_trash_info(g_view_trash, f->name, from,
                                             sizeof from, &deleted) == 0) {
    /* the second line: where it goes back to */
    char first[256];
    snprintf(first, sizeof first, "%.*s", (int)strcspn(g_pv.info, "\n"),
             g_pv.info);
    char *slash = strrchr(from, '/');
    slash[slash == from ? 1 : 0] = '\0';
    size_t hl = strlen(g_home);
    int home = hl > 1 && !strncmp(from, g_home, hl) &&
               (from[hl] == '/' || !from[hl]);
    snprintf(g_pv.info, sizeof g_pv.info, "%.100s\nfrom %s%.380s", first,
             home ? "~" : "", home ? from + hl : from);
  }
  if (g_kitty && g_thumbs[0]) {
    image_for(path, f);
  }
  if (g_pv.body && !g_img[0]) {
    ctui_textview_set(&g_text, g_pv.body, g_pv.len);
  }
}

/* --- thumbnails --- */

static int on_thumb(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  char buf[256];
  if (read(g_thumb_fd, buf, sizeof buf) > 0) {
    return 0; /* its output: not ours to show */
  }
  ctui_io_unwatch(g_thumb_watch);
  g_thumb_watch = NULL;
  close(g_thumb_fd);
  g_thumb_fd = -1;
  int st = -1;
  while (waitpid(g_thumb_pid, &st, 0) < 0 && errno == EINTR) {
  }
  g_thumb_pid = 0;
  int ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
  ctui_logf(ok ? E_INF : E_WRN, "[CTUI_WM:FILES] - thumbnail of %s: %s\n",
            g_thumb_for, ok ? "made" : "failed");
  if (!ok) {
    snprintf(g_thumb_failed, sizeof g_thumb_failed, "%s", g_thumb_for);
  }
  /* shown if it's still selected; else the selection's own, if needed */
  g_pv_name[0] = '\0';
  preview_update();
  return 1;
}

/* makes path's thumbnail in a child; the output (and its end) comes
 * through a pipe the io loop watches */
static void thumb_start(const char *path, int kind, time_t mtime) {
  if (g_thumb_pid > 0) {
    return; /* one at a time: the next preview_update() asks again */
  }
  char target[PATH_MAX];
  if (ctui_wm_files_thumb_target(g_thumbs, path, target, sizeof target) !=
      0) {
    return;
  }
  char **argv = ctui_wm_files_thumb_argv(path, kind, mtime, target);
  int p[2];
  if (!argv || pipe2(p, O_CLOEXEC) != 0) {
    ctui_wm_files_thumb_argv_free(argv);
    return;
  }
  pid_t pid = fork();
  if (pid == 0) {
    int null = open("/dev/null", O_RDWR);
    dup2(null, 0);
    dup2(p[1], 1);
    dup2(p[1], 2);
    setpgid(0, 0); /* a stuck ffmpeg gets the whole group's kill */
    execvp(argv[0], argv);
    _exit(127);
  }
  close(p[1]);
  ctui_wm_files_thumb_argv_free(argv);
  if (pid < 0) {
    close(p[0]);
    return;
  }
  g_thumb_pid = pid;
  g_thumb_fd = p[0];
  snprintf(g_thumb_for, sizeof g_thumb_for, "%s", path);
  g_thumb_watch = ctui_io_watch(g_thumb_fd, CTUI_IO_READ, &g_pv_w_, on_thumb);
}

static void table_sync(void) {
  g_columns[2].title = in_trash() ? "Deleted" : "Modified";
  free(g_marks);
  g_marks = calloc((size_t)g_dir.shown_count + 1, 1);
  for (int i = 0; g_marks && i < g_dir.shown_count; i++) {
    g_marks[i] = (unsigned char)ctui_wm_files_at(&g_dir, i)->marked;
  }
  g_table.marks = g_marks;
  g_table.count = g_dir.shown_count;
  g_table.sort_col = g_dir.sort == CTUI_WM_FILES_BY_SIZE   ? 1
                     : g_dir.sort == CTUI_WM_FILES_BY_TIME ? 2
                                                           : 0;
  g_table.sort_desc = g_dir.desc;
  ctui_table_select(&g_table, g_table.selected);
}

/* the view again (filter, hidden, sort changed), the selection kept on
 * the same name where it's still shown */
static void review(void) {
  CTUI_WM_FILE *f = selected();
  char keep[256] = "";
  if (f) {
    snprintf(keep, sizeof keep, "%s", f->name);
  }
  ctui_wm_files_view(&g_dir);
  int at = keep[0] ? ctui_wm_files_find(&g_dir, keep) : -1;
  g_table.selected = at >= 0 ? at : 0;
  table_sync();
  g_pv_name[0] = '\0';
  preview_update();
}

/* the sidebar marks the place we're in, if it's one */
static void side_sync(void) {
  for (int i = 0; i < g_places.count; i++) {
    if (g_places.items[i].path[0] &&
        !strcmp(g_places.items[i].path, g_dir.path)) {
      g_side.selected = i;
      return;
    }
  }
}

static void watch_dir(void) {
  if (g_inotify < 0) {
    return;
  }
  if (g_wd >= 0) {
    inotify_rm_watch(g_inotify, g_wd);
    g_wd = -1;
  }
  if (in_archive()) {
    return; /* nothing on disk to follow */
  }
  g_wd = inotify_add_watch(g_inotify, g_dir.path,
                           IN_CREATE | IN_DELETE | IN_MOVED_FROM |
                               IN_MOVED_TO | IN_ATTRIB | IN_CLOSE_WRITE |
                               IN_DELETE_SELF | IN_MOVE_SELF);
}

/* showing the trash (its files/): restore instead of paste, the deletion
 * date instead of the modified one */
static int in_trash_path(const char *path, char *trash, size_t cap) {
  return ctui_wm_files_view_trash(path, g_trash, (unsigned)getuid(), trash,
                                  cap);
}

static int in_trash(void) { return g_view_trash[0] != '\0'; }

/* reads path; the selection on select (a name) if given and there, else
 * the first row. 0, or -1 (the directory shown stays as it was) */
/* the window title: the folder, like the header shows it */
static void title_sync(void) {
  char title[PATH_MAX + 16];
  size_t hl = strlen(g_home);
  if (in_trash()) {
    snprintf(title, sizeof title, "Trash — Files");
  } else if (hl > 1 && !strncmp(g_dir.path, g_home, hl) &&
             (g_dir.path[hl] == '/' || !g_dir.path[hl])) {
    snprintf(title, sizeof title, "~%s — Files", g_dir.path + hl);
  } else {
    snprintf(title, sizeof title, "%s — Files", g_dir.path);
  }
  ctui_wm_appshell_title(title);
}

static void show(CTUI_WM_FILES_DIR *next, const char *select,
                 const char *trash);
static void arc_leave(void);

static int go(const char *path, const char *select) {
  CTUI_WM_FILES_DIR next = {.keep = g_dir.keep,
                            .keep_ctx = g_dir.keep_ctx,
                            .hidden = g_dir.hidden,
                            .sort = g_dir.sort,
                            .desc = g_dir.desc};
  if (ctui_wm_files_load(&next, path) != 0) {
    status("%s: %s", path, strerror(next.error));
    ctui_wm_files_free(&next);
    return -1;
  }
  char trash[PATH_MAX] = "";
  if (in_trash_path(next.path, trash, sizeof trash)) {
    ctui_wm_files_trash_tidy(trash);
    for (int i = 0; i < next.all_count; i++) {
      char from[PATH_MAX];
      time_t deleted;
      if (ctui_wm_files_trash_info(trash, next.all[i].name, from,
                                   sizeof from, &deleted) == 0 &&
          deleted) {
        next.all[i].mtime = deleted;
      }
    }
    ctui_wm_files_view(&next);
  }
  arc_leave();
  show(&next, select, trash);
  return 0;
}

/* next becomes the directory shown (a trash's files/: trash) */
static void show(CTUI_WM_FILES_DIR *nextp, const char *select,
                 const char *trash) {
  CTUI_WM_FILES_DIR next = *nextp;
  int same = strcmp(next.path, g_dir.path) == 0;
  if (same) { /* a reload keeps the filter and the marks */
    memcpy(next.filter, g_dir.filter, sizeof next.filter);
    ctui_wm_files_marks_carry(&next, &g_dir);
    ctui_wm_files_view(&next);
  }
  ctui_wm_files_free(&g_dir);
  g_dir = next;
  snprintf(g_view_trash, sizeof g_view_trash, "%s", trash);
  int at = select ? ctui_wm_files_find(&g_dir, select) : -1;
  if (!same) {
    g_table.scroll = 0;
    g_status[0] = '\0';
  }
  g_table.selected = at >= 0 ? at : same ? g_table.selected : 0;
  table_sync();
  g_pv_name[0] = '\0';
  preview_update();
  if (!same) {
    watch_dir();
    side_sync();
    title_sync();
  }
}

static void arc_up(void);

static void go_up(void) {
  if (in_archive()) {
    arc_up();
    return;
  }
  if (!strcmp(g_dir.path, "/")) {
    return;
  }
  char parent[PATH_MAX], child[256];
  const char *slash = strrchr(g_dir.path, '/');
  snprintf(child, sizeof child, "%s", slash + 1);
  snprintf(parent, sizeof parent, "%.*s",
           (int)(slash == g_dir.path ? 1 : slash - g_dir.path), g_dir.path);
  g_dir.filter[0] = '\0';
  go(parent, child);
}

static int reload_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_reload);
  g_reload = NULL;
  if (in_archive()) {
    return 1; /* a change on disk from before it opened */
  }
  CTUI_WM_FILE *f = selected();
  char keep[256] = "";
  if (f) {
    snprintf(keep, sizeof keep, "%s", f->name);
  }
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", g_dir.path);
  /* gone: the nearest directory above that's still there */
  while (go(path, keep[0] ? keep : NULL) != 0 && strcmp(path, "/")) {
    char *slash = strrchr(path, '/');
    slash[slash == path ? 1 : 0] = '\0';
    keep[0] = '\0';
  }
  return 1;
}

static int on_inotify(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
  while (read(g_inotify, buf, sizeof buf) > 0) {
  }
  if (!g_reload) {
    g_reload = ctui_timer_register(RELOAD_MS, self, reload_tick);
  }
  return 0;
}

/* --- archives, shown as folders (arcview.h) --- */

/* the copy job started by X in an archive: says "extracted" */
static int g_job_extract;

static void job_begin(int kind, char **paths, int n, const char *dest);

static void arc_leave(void) {
  if (g_arc.ops && g_arc.e) {
    g_arc.ops->list_free(g_arc.e, g_arc.n);
  }
  g_arc.e = NULL;
  g_arc.n = 0;
  g_arc.file[0] = g_arc.inner[0] = '\0';
}

/* the folder inner of the archive shown; 0, or -1 (nothing changes) */
static int arc_go(const char *inner, const char *select) {
  CTUI_WM_FILES_DIR next = {.hidden = g_dir.hidden,
                            .sort = g_dir.sort,
                            .desc = g_dir.desc};
  if (ctui_wm_files_arc_dir(&next, g_arc.file, g_arc.e, g_arc.n, inner) != 0) {
    ctui_wm_files_free(&next);
    return -1;
  }
  snprintf(g_arc.inner, sizeof g_arc.inner, "%s", inner);
  show(&next, select, "");
  return 0;
}

/* path (an archive by its name) opened as a folder: 0, or -1 when it
 * can't be read as one (then it opens like any file) */
static int arc_open(const char *path) {
  char err[256] = "";
  if (!g_arc.ops) {
    const CTUI_WM_PLUGIN *p = ctui_wm_plugin_load("archive", NULL, err,
                                                  sizeof err);
    g_arc.ops = p ? p->archive : NULL;
    if (!g_arc.ops) {
      ctui_logf(E_WRN, "[CTUI_WM:FILES] - no archive plugin: %s\n", err);
      return -1;
    }
  }
  CTUI_WM_ARCHIVE_ENTRY *e;
  int n;
  if (g_arc.ops->list(path, &e, &n, err, sizeof err) != 0) {
    ctui_logf(E_INF, "[CTUI_WM:FILES] - %s isn't readable as an archive: %s\n",
              path, err);
    return -1;
  }
  arc_leave();
  g_arc.e = e;
  g_arc.n = n;
  snprintf(g_arc.file, sizeof g_arc.file, "%s", path);
  g_dir.filter[0] = '\0';
  if (arc_go("", NULL) != 0) {
    arc_leave();
    return -1;
  }
  status("%d entr%s, read-only: X extracts, y copies out", n,
         n == 1 ? "y" : "ies");
  return 0;
}

/* up one folder inside the archive, or out of it (it selected) */
static void arc_up(void) {
  char inner[PATH_MAX], child[256];
  snprintf(inner, sizeof inner, "%s", g_arc.inner);
  char *slash = strrchr(inner, '/');
  if (!inner[0]) {
    char file[PATH_MAX];
    snprintf(file, sizeof file, "%s", g_arc.file);
    char *s = strrchr(file, '/');
    snprintf(child, sizeof child, "%.255s", s + 1);
    s[s == file ? 1 : 0] = '\0';
    go(file, child);
    return;
  }
  snprintf(child, sizeof child, "%.255s", slash ? slash + 1 : inner);
  if (slash) {
    *slash = '\0';
  } else {
    inner[0] = '\0';
  }
  g_dir.filter[0] = '\0';
  arc_go(inner, child);
}

/* name (in the folder shown) as a path inside the archive */
static void arc_member(const char *name, char *out, size_t cap) {
  snprintf(out, cap, "%s%s%s", g_arc.inner, g_arc.inner[0] ? "/" : "", name);
}

static int rm_one(const char *path, const struct stat *st, int flag,
                  struct FTW *ftw);

/* scratch folders left by a ctui-files that's gone (killed before its
 * exit could remove them) */
static void arc_sweep(const char *base) {
  DIR *d = opendir(base);
  struct dirent *e;
  while (d && (e = readdir(d))) {
    int pid;
    char path[PATH_MAX + 300];
    if (sscanf(e->d_name, "extract-%d-", &pid) == 1 && pid > 0 &&
        kill(pid, 0) != 0 && errno == ESRCH) {
      snprintf(path, sizeof path, "%s/%s", base, e->d_name);
      nftw(path, rm_one, 16, FTW_DEPTH | FTW_PHYS);
    }
  }
  if (d) {
    closedir(d);
  }
}

/* members (paths inside) taken out below the scratch folder: their paths
 * there (malloc'd), n kept; NULL with a status when it fails */
static char **arc_extract(char **members, int n) {
  char err[256] = "";
  if (!g_arc.tmp[0]) {
    const char *cache = getenv("XDG_CACHE_HOME");
    char base[PATH_MAX + 32];
    if (cache && cache[0] == '/') {
      snprintf(base, sizeof base, "%s/ctui-files", cache);
    } else {
      snprintf(base, sizeof base, "%s/.cache/ctui-files", g_home);
    }
    for (char *p = base + 1; *p; p++) { /* mkdir -p */
      if (*p == '/') {
        *p = '\0';
        mkdir(base, 0700);
        *p = '/';
      }
    }
    mkdir(base, 0700);
    arc_sweep(base);
    snprintf(g_arc.tmp, sizeof g_arc.tmp, "%.*s/extract-%d-XXXXXX",
             (int)(sizeof g_arc.tmp - 32), base, (int)getpid());
    if (!mkdtemp(g_arc.tmp)) {
      status("can't make a folder to extract to: %s", strerror(errno));
      g_arc.tmp[0] = '\0';
      return NULL;
    }
  }
  if (g_arc.ops->extract(g_arc.file, (const char *const *)members, n,
                         g_arc.tmp, err, sizeof err) != 0) {
    status("can't extract: %s", err);
    return NULL;
  }
  char **out = calloc((size_t)n + 1, sizeof *out);
  for (int i = 0; out && i < n; i++) {
    char p[PATH_MAX * 2];
    snprintf(p, sizeof p, "%s/%s", g_arc.tmp, members[i]);
    out[i] = strdup(p);
  }
  return out;
}

/* the marked entries (or the selection) taken out: their paths there */
static char **arc_targets(int *n) {
  *n = 0;
  int marked = ctui_wm_files_marked(&g_dir);
  CTUI_WM_FILE *sel = selected();
  if (!marked && !sel) {
    return NULL;
  }
  char **members = calloc((size_t)(marked ? marked : 1), sizeof *members);
  int m = 0;
  for (int i = 0; members && i < g_dir.shown_count; i++) {
    CTUI_WM_FILE *f = ctui_wm_files_at(&g_dir, i);
    if (marked ? !f->marked : f != sel) {
      continue;
    }
    char p[PATH_MAX];
    arc_member(f->name, p, sizeof p);
    members[m++] = strdup(p);
  }
  char **out = m ? arc_extract(members, m) : NULL;
  for (int i = 0; i < m; i++) {
    free(members[i]);
  }
  free(members);
  *n = out ? m : 0;
  return out;
}

/* "X": the marked entries (or the selection) into the archive's folder,
 * by the copy job (its progress, its questions about names taken) */
static void arc_extract_here(void) {
  int n;
  char **paths = arc_targets(&n);
  if (!n) {
    free(paths);
    return;
  }
  char dir[PATH_MAX];
  snprintf(dir, sizeof dir, "%s", g_arc.file);
  char *slash = strrchr(dir, '/');
  slash[slash == dir ? 1 : 0] = '\0';
  job_begin(CTUI_WM_FILES_JOB_COPY, paths, n, dir);
  g_job_extract = g_job.from_child >= 0;
}

static int rm_one(const char *path, const struct stat *st, int flag,
                  struct FTW *ftw) {
  (void)st;
  (void)flag;
  (void)ftw;
  remove(path);
  return 0;
}

/* at exit: the scratch folder goes */
static void arc_cleanup(void) {
  arc_leave();
  if (g_arc.tmp[0]) {
    nftw(g_arc.tmp, rm_one, 16, FTW_DEPTH | FTW_PHYS);
  }
}

/* --- tabs --- */

/* a tab's name: its folder's (or archive's), "~" for home */
static void tab_label(const FTAB *t, char *out, size_t cap) {
  const char *p = t->arc[0] ? t->arc : t->path;
  if (!strcmp(p, g_home)) {
    snprintf(out, cap, "~");
    return;
  }
  const char *base = strrchr(p, '/');
  snprintf(out, cap, "%s", base && base[1] ? base + 1 : "/");
}

/* the shown folder into t */
static void tab_save(FTAB *t) {
  snprintf(t->path, sizeof t->path, "%s", g_dir.path);
  snprintf(t->arc, sizeof t->arc, "%s", g_arc.file);
  snprintf(t->inner, sizeof t->inner, "%s", g_arc.inner);
  CTUI_WM_FILE *f = selected();
  snprintf(t->sel, sizeof t->sel, "%s", f ? f->name : "");
}

/* t shown (the nearest folder still there, if it went) */
static void tab_show(const FTAB *t) {
  g_dir.filter[0] = '\0';
  if (t->arc[0] && arc_open(t->arc) == 0) {
    if (t->inner[0] && arc_go(t->inner, t->sel[0] ? t->sel : NULL) != 0) {
      arc_go("", NULL);
    }
    return;
  }
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", t->path);
  const char *sel = t->sel[0] ? t->sel : NULL;
  while (go(path, sel) != 0 && strcmp(path, "/")) {
    char *slash = strrchr(path, '/');
    slash[slash == path ? 1 : 0] = '\0';
    sel = NULL;
  }
}

static void tab_switch(int i) {
  if (i < 0 || i >= g_tab_count || i == g_tab_cur) {
    return;
  }
  tab_save(&g_tabs[g_tab_cur]);
  g_tab_cur = i;
  tab_show(&g_tabs[i]);
}

/* the panes laid out again: the tab row came or went (ctui lays out on a
 * resize only); in the widgets' order, the frame's and header's first */
static void relayout(void) {
  for (int i = 0; i < g_app.count; i++) {
    ctui_widget_init(g_app.widgets[i], g_app.comp);
  }
}

/* a new tab after this one, on the same folder */
static void tab_new(void) {
  if (g_tab_count >= TABS_MAX) {
    status("%d tabs at most", TABS_MAX);
    return;
  }
  tab_save(&g_tabs[g_tab_cur]);
  memmove(&g_tabs[g_tab_cur + 2], &g_tabs[g_tab_cur + 1],
          (size_t)(g_tab_count - g_tab_cur - 1) * sizeof *g_tabs);
  g_tabs[g_tab_cur + 1] = g_tabs[g_tab_cur];
  g_tab_count++;
  g_tab_cur++;
  relayout();
  status("tab %d: ctrl+w closes it, [ ] switch", g_tab_cur + 1);
}

static void tab_close(int i) {
  if (g_tab_count <= 1) {
    status("the last tab: q quits");
    return;
  }
  if (i < 0 || i >= g_tab_count) {
    return;
  }
  int was = g_tab_cur;
  if (i != was) {
    tab_save(&g_tabs[was]);
  }
  memmove(&g_tabs[i], &g_tabs[i + 1],
          (size_t)(g_tab_count - i - 1) * sizeof *g_tabs);
  g_tab_count--;
  relayout();
  if (i == was) { /* the one on its left (or right) comes up */
    g_tab_cur = i > 0 ? i - 1 : 0;
    tab_show(&g_tabs[g_tab_cur]);
  } else if (i < was) {
    g_tab_cur--;
  }
}

/* the tab row: " 1 docs │ 2 ~ │ + ", this one as a bar */
static void tabs_draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  tab_save(&g_tabs[g_tab_cur]); /* its folder may have changed */
  int x = 1;
  for (int i = 0; i < g_tab_count; i++) {
    char label[NAME_MAX + 8], name[NAME_MAX + 1];
    tab_label(&g_tabs[i], name, sizeof name);
    snprintf(label, sizeof label, " %d %.24s ", i + 1, name);
    int w = ctui_utf8_width(label);
    if (x + w + 4 >= self->w) {
      break;
    }
    int cur = i == g_tab_cur;
    ctui_widget_puts(self, comp, 1, x, label, cur ? st->sel_fg : st->fg,
                     cur ? st->sel_bg : st->bg);
    g_tab_from[i] = x;
    g_tab_to[i] = x + w;
    x += w;
    ctui_widget_putc(self, comp, 1, x++, 0x2502, st->dim_fg, st->bg);
  }
  g_tab_from[g_tab_count] = x;
  g_tab_to[g_tab_count] = x + 3;
  ctui_widget_puts(self, comp, 1, x, " + ", st->dim_fg, st->bg);
}

/* a click on the tab row: which tab (count = the +), -1 none */
static int tab_at(int col) {
  for (int i = 0; i <= g_tab_count; i++) {
    if (col >= g_tab_from[i] && col < g_tab_to[i]) {
      return i;
    }
  }
  return -1;
}

/* --- "Go to" (:), zsh completing the folder --- */

#define GO_ROWS 10 /* candidates shown at once */

static struct {
  int open;
  char buf[PATH_MAX];
  CTUI_ENTRY entry;
  CTUI_WM_LAUNCHER l; /* the candidates (zsh's rows through it) */
  int l_ready;
  CTUI_WM_ZCOMP z;
  int zsh_tried;
  CTUI_IO_WATCH *watch;
  char line[PATH_MAX * 2]; /* buf as zsh's line */
  int idx[CTUI_WM_LAUNCHER_MAX]; /* the candidates that are folders */
  int n, sel, scroll;          /* sel: -1 = the typed text */
} g_go = {.z = {.fd = -1}};    /* no zsh yet (fd 0 is our stdin) */

/* the candidates for buf: zsh's once it answered this line, else the
 * launcher's own paths meanwhile; folders only */
static void go_refresh(void) {
  ctui_wm_files_goto_line(g_go.buf, g_dir.path, g_go.line, sizeof g_go.line);
  int zsh = g_go.watch && g_go.z.ready;
  int have = zsh && g_go.z.answered && !strcmp(g_go.z.line, g_go.line);
  if (zsh && !have && (!g_go.z.busy || strcmp(g_go.z.line, g_go.line))) {
    ctui_wm_zcomp_ask(&g_go.z, g_go.line);
  }
  g_go.l.zsh = have;
  g_go.l.now = (long)time(NULL);
  ctui_wm_launcher_complete(&g_go.l, g_go.line);
  if (have) {
    ctui_wm_launcher_add_zsh(&g_go.l, g_go.line, g_go.z.rows);
  }
  g_go.n = 0;
  for (int i = 0; i < g_go.l.cand_count && g_go.n < CTUI_WM_LAUNCHER_MAX;
       i++) {
    /* a folder, or what zsh completes with a '/' after it (~user) */
    const CTUI_WM_CAND *c = &g_go.l.cands[i];
    size_t il = c->insert ? strlen(c->insert) : 0;
    if (c->is_dir || (il && c->insert[il - 1] == '/')) {
      g_go.idx[g_go.n++] = i;
    }
  }
  if (g_go.sel >= g_go.n) {
    g_go.sel = g_go.n - 1;
  }
}

static int on_go_zsh(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  int r = ctui_wm_zcomp_read(&g_go.z);
  if (r < 0) { /* zsh is gone: the launcher's paths go on alone */
    ctui_io_unwatch(g_go.watch);
    g_go.watch = NULL;
    ctui_wm_zcomp_stop(&g_go.z);
  }
  if (g_go.open) {
    go_refresh(); /* takes the answer, or (once it's ready) asks */
    return 1;
  }
  return 0;
}

static void go_open(void) {
  if (!g_go.l_ready) {
    ctui_wm_launcher_init(&g_go.l);
    g_go.l.home = g_home;
    g_go.l_ready = 1;
  }
  if (!g_go.zsh_tried) { /* one zsh for the app's life, in / */
    g_go.zsh_tried = 1;
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%.*s/files-zsh", PATH_MAX - 40,
             ctui_wm_runtime_dir()); /* its rc: the same for every one */
    if (ctui_wm_zcomp_start(&g_go.z, dir, "/") == 0) {
      g_go.watch = ctui_io_watch(g_go.z.fd, CTUI_IO_READ, &g_dlg_w, on_go_zsh);
    }
  }
  g_go.entry = (CTUI_ENTRY){.buf = g_go.buf, .cap = sizeof g_go.buf,
                            .placeholder = "a folder", .style = &g_sh.style};
  char text[PATH_MAX];
  size_t hl = strlen(g_home);
  const char *here = in_archive() ? "" : g_dir.path;
  if (hl > 1 && !strncmp(here, g_home, hl) && (here[hl] == '/' || !here[hl])) {
    snprintf(text, sizeof text, "~%s/", here + hl);
  } else {
    snprintf(text, sizeof text, "%s%s", here, strcmp(here, "/") ? "/" : "");
  }
  ctui_entry_set(&g_go.entry, text);
  g_go.sel = -1;
  g_go.scroll = 0;
  g_go.open = 1;
  go_refresh();
}

/* the box's text: the selected candidate's, else what's typed */
static void go_text(char *out, size_t cap) {
  if (g_go.sel >= 0 && g_go.sel < g_go.n) {
    ctui_wm_files_goto_text(g_go.l.cands[g_go.idx[g_go.sel]].insert, out, cap);
  } else {
    snprintf(out, cap, "%s", g_go.buf);
  }
}

static void go_accept(void) {
  char text[PATH_MAX], path[PATH_MAX];
  go_text(text, sizeof text);
  g_go.open = 0;
  if (ctui_wm_files_goto_resolve(text, in_archive() ? g_home : g_dir.path,
                                 g_home, path, sizeof path) != 0) {
    return;
  }
  struct stat st;
  if (stat(path, &st) != 0) {
    status("%s: %s", text, strerror(errno));
    return;
  }
  g_dir.filter[0] = '\0';
  if (S_ISDIR(st.st_mode)) {
    go(path, NULL);
    return;
  }
  /* a file: its folder, with it selected */
  char *slash = strrchr(path, '/');
  char name[NAME_MAX + 1];
  snprintf(name, sizeof name, "%s", slash + 1);
  slash[slash == path ? 1 : 0] = '\0';
  go(path, name);
}

/* Tab: the selected candidate, else what the candidates have in common
 * (zsh given a moment to answer first, as the launcher does) */
static void go_complete(void) {
  for (int tries = 0; g_go.watch && g_go.z.ready && tries < 25 &&
                      !(g_go.z.answered && !strcmp(g_go.z.line, g_go.line));
       tries++) {
    if (ctui_wm_zcomp_wait(&g_go.z, 20) < 0) {
      break;
    }
  }
  go_refresh();
  char out[PATH_MAX * 2], text[PATH_MAX];
  int sel = g_go.sel >= 0 && g_go.sel < g_go.n ? g_go.idx[g_go.sel] : -1;
  if (ctui_wm_launcher_tab(&g_go.l, g_go.line, sel, out, sizeof out)) {
    ctui_wm_files_goto_text(out, text, sizeof text);
    ctui_entry_set(&g_go.entry, text);
    g_go.sel = -1;
    go_refresh();
  }
}

static int go_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  switch (kp->type) {
  case CTUI_KEY_ESC:
    g_go.open = 0;
    return 1;
  case CTUI_KEY_ENTER:
    go_accept();
    return 1;
  case CTUI_KEY_TAB:
    go_complete();
    return 1;
  case CTUI_KEY_UP:
    g_go.sel = g_go.sel < 0 ? g_go.n - 1 : g_go.sel - 1;
    return 1;
  case CTUI_KEY_DOWN:
    g_go.sel = g_go.sel + 1 < g_go.n ? g_go.sel + 1 : -1;
    return 1;
  default:
    if (ctui_entry_key(&g_go.entry, kp)) {
      g_go.sel = -1;
      go_refresh();
    }
    return 1;
  }
}

/* the box: over the list, the path on top, folders below */
static void go_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  int w = self->w - 4 < 72 ? self->w - 4 : 72;
  int rows = g_go.n < GO_ROWS ? g_go.n : GO_ROWS;
  int h = 3 + (rows ? rows + 1 : 0);
  if (w < 20 || h + 2 > self->h) {
    return;
  }
  int x = (self->w - w) / 2, y = 2;
  if (g_go.sel >= 0 && g_go.sel < g_go.scroll) {
    g_go.scroll = g_go.sel;
  } else if (g_go.sel >= g_go.scroll + rows) {
    g_go.scroll = g_go.sel - rows + 1;
  }
  if (g_go.scroll > g_go.n - rows) {
    g_go.scroll = g_go.n - rows > 0 ? g_go.n - rows : 0;
  }
  for (int r = 0; r < h; r++) {
    for (int c = 0; c < w; c++) {
      uint32_t ch = ' ';
      if (r == 0 || r == h - 1 || (rows && r == 2)) {
        ch = c == 0       ? (r == 0 ? 0x256d : r == h - 1 ? 0x2570 : 0x251c)
             : c == w - 1 ? (r == 0 ? 0x256e : r == h - 1 ? 0x256f : 0x2524)
                          : 0x2500;
      } else if (c == 0 || c == w - 1) {
        ch = 0x2502;
      }
      ctui_widget_putc(self, comp, y + r, x + c, ch, st->dim_fg, st->bg);
    }
  }
  ctui_widget_puts(self, comp, y, x + 2, " Go to ", st->title_fg, st->bg);
  ctui_entry_draw(self, comp, y + 1, x + 2, w - 4, &g_go.entry,
                  g_go.sel < 0);
  for (int i = 0; i < rows; i++) {
    int k = g_go.scroll + i;
    const CTUI_WM_CAND *c = &g_go.l.cands[g_go.idx[k]];
    int sel = k == g_go.sel;
    for (int cc = 1; sel && cc < w - 1; cc++) {
      ctui_widget_putc(self, comp, y + 3 + i, x + cc, ' ', st->sel_fg,
                       st->sel_bg);
    }
    ctui_widget_puts_cut(self, comp, y + 3 + i, x + 2, c->label, w - 4,
                         sel ? st->sel_fg : st->fg, sel ? st->sel_bg : st->bg);
  }
  const char *hint = " tab complete \xc2\xb7 \xe2\x86\x91\xe2\x86\x93 pick \xc2\xb7 "
                     "enter go \xc2\xb7 esc cancel ";
  int hw = ctui_utf8_width(hint);
  if (hw + 4 < w) {
    ctui_widget_puts(self, comp, y + h - 1, x + w - hw - 2, hint, st->dim_fg,
                     st->bg);
  }
}

/* --- opening --- */

static void open_selected(void) {
  CTUI_WM_FILE *f = selected();
  if (!f) {
    return;
  }
  char path[PATH_MAX];
  if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0) {
    return;
  }
  if (in_archive()) {
    char member[PATH_MAX];
    arc_member(f->name, member, sizeof member);
    if (f->is_dir) {
      g_dir.filter[0] = '\0';
      arc_go(member, NULL);
      return;
    }
    char *one[] = {member};
    char **out = arc_extract(one, 1);
    if (!out) {
      return;
    }
    snprintf(path, sizeof path, "%s", out[0]);
    free(out[0]);
    free(out);
  } else if (f->is_dir) {
    g_dir.filter[0] = '\0';
    go(path, NULL);
    return;
  } else if (!g_choose && ctui_wm_files_arc_name(f->name) &&
             arc_open(path) == 0) {
    return;
  }
  ctui_wm_files_dnd_enable(&g_dnd, 0); /* a program may get the terminal */
  status("%s %s", ctui_wm_appshell_open(&g_sh, path) == 0 ? "opened"
                                                         : "can't open",
         f->name);
  ctui_wm_files_dnd_enable(&g_dnd, g_dnd_ok);
}

static void edit_selected(void) {
  CTUI_WM_FILE *f = selected();
  if (!f || f->is_dir) {
    return;
  }
  char path[PATH_MAX];
  if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0) {
    return;
  }
  const char *ed = getenv("VISUAL");
  if (!ed || !*ed) {
    ed = getenv("EDITOR");
  }
  char *const argv[] = {(char *)(ed && *ed ? ed : "vi"), path, NULL};
  ctui_wm_files_dnd_enable(&g_dnd, 0);
  int rc = ctui_wm_appshell_terminal(&g_sh, g_dir.path, argv);
  ctui_wm_files_dnd_enable(&g_dnd, g_dnd_ok);
  status("%s%s %s", rc == 0 ? "" : "can't run ", argv[0], f->name);
}

/* dir or a directory above it has a .git (a repo's or a worktree's) */
static int in_git_repo(const char *dir) {
  char p[PATH_MAX];
  snprintf(p, sizeof p, "%s", dir);
  for (;;) {
    char g[PATH_MAX + 8];
    struct stat st;
    int root = !strcmp(p, "/");
    snprintf(g, sizeof g, "%s/.git", root ? "" : p);
    if (lstat(g, &st) == 0) {
      return 1;
    }
    char *slash = strrchr(p, '/');
    if (root || !slash) {
      return 0;
    }
    slash[slash == p ? 1 : 0] = '\0';
  }
}

/* g: ctui-git on the selected folder, else the one shown (its repo) */
static void git_here(void) {
  if (in_archive() || in_trash()) {
    status("not a folder on disk");
    return;
  }
  CTUI_WM_FILE *f = selected();
  char path[PATH_MAX];
  if (!f || !f->is_dir ||
      ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0 ||
      !in_git_repo(path)) {
    snprintf(path, sizeof path, "%s", g_dir.path);
  }
  if (!in_git_repo(path)) {
    status("not in a git repo");
    return;
  }
  char *const argv[] = {"ctui-git", path, NULL};
  ctui_wm_files_dnd_enable(&g_dnd, 0);
  int rc = ctui_wm_appshell_terminal(&g_sh, path, argv);
  ctui_wm_files_dnd_enable(&g_dnd, g_dnd_ok);
  if (rc != 0) {
    status("can't run ctui-git");
  }
}

static void go_place(int i) {
  if (i >= 0 && i < g_places.count && g_places.items[i].path[0]) {
    g_dir.filter[0] = '\0';
    if (go(g_places.items[i].path, NULL) == 0) {
      g_focus = FOCUS_TABLE;
    }
  }
}

/* --- operations --- */

/* what an operation works on: the marked entries shown, else the
 * selection. Absolute paths, malloc'd; *n = 0 for none */
static char **targets(int *n) {
  if (in_archive()) {
    return arc_targets(n);
  }
  *n = 0;
  int marked = ctui_wm_files_marked(&g_dir);
  CTUI_WM_FILE *sel = selected();
  if (!marked && !sel) {
    return NULL;
  }
  char **out = calloc((size_t)(marked ? marked : 1), sizeof *out);
  for (int i = 0; out && i < g_dir.shown_count; i++) {
    CTUI_WM_FILE *f = ctui_wm_files_at(&g_dir, i);
    if (marked ? !f->marked : f != sel) {
      continue;
    }
    char path[PATH_MAX];
    if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) == 0) {
      out[(*n)++] = strdup(path);
    }
  }
  return out;
}

static void paths_free(char **paths, int n) {
  for (int i = 0; i < n; i++) {
    free(paths[i]);
  }
  free(paths);
}

/* "“a.txt”" or "3 items" */
static void what_of(char **paths, int n, char *out, size_t cap) {
  if (n == 1) {
    const char *s = strrchr(paths[0], '/');
    snprintf(out, cap, "\xe2\x80\x9c%s\xe2\x80\x9d", s ? s + 1 : paths[0]);
  } else {
    snprintf(out, cap, "%d items", n);
  }
}

static void marks_clear(void) {
  for (int i = 0; i < g_dir.all_count; i++) {
    g_dir.all[i].marked = 0;
  }
  table_sync();
}

/* the table's marks back into the entries */
static void marks_from_table(void) {
  for (int i = 0; g_marks && i < g_dir.shown_count; i++) {
    ctui_wm_files_at(&g_dir, i)->marked = g_marks[i];
  }
}

static void mark_all(void) {
  int all = ctui_wm_files_marked(&g_dir) == g_dir.shown_count;
  for (int i = 0; i < g_dir.shown_count; i++) {
    ctui_wm_files_at(&g_dir, i)->marked = !all;
  }
  table_sync();
}

/* copy (or cut) the targets: to the clipboard, served by a child of ours
 * until something else is copied (wlsel.h) */
static void clip_set(int op) {
  int n;
  char **paths = targets(&n);
  if (!n) {
    free(paths);
    return;
  }
  ctui_wm_files_clip_free(&g_clip);
  g_clip = (CTUI_WM_FILES_CLIP){.op = op, .paths = paths, .count = n};
  char *gnome = ctui_wm_files_clip_gnome(&g_clip);
  char *uris = ctui_wm_files_clip_uris(&g_clip);
  char *text = ctui_wm_files_clip_text(&g_clip);
  const char *cut = op == CTUI_WM_FILES_CUT ? "1" : "0";
  CTUI_WM_WLSEL_ITEM items[] = {
      {"x-special/gnome-copied-files", gnome, strlen(gnome)},
      {"text/uri-list", uris, strlen(uris)},
      {"application/x-kde-cutselection", cut, 1},
      {"text/plain;charset=utf-8", text, strlen(text)},
      {"text/plain", text, strlen(text)},
      {"UTF8_STRING", text, strlen(text)},
  };
  g_clip_local = ctui_wm_wlsel_serve(items, 6) != 0;
  free(gnome);
  free(uris);
  free(text);
  char what[NAME_MAX + 16];
  what_of(paths, n, what, sizeof what);
  status("%s %s%s", op == CTUI_WM_FILES_CUT ? "cut" : "copied", what,
         g_clip_local ? " (here only: no clipboard)" : "");
}

static void job_begin(int kind, char **paths, int n, const char *dest);
static void choose_finish(char **paths, int n);

/* paste into this directory: the clipboard's files (nautilus', dolphin's,
 * ours), else our own last copy when the clipboard couldn't take it */
static void paste(void) {
  CTUI_WM_FILES_CLIP c = {.op = CTUI_WM_FILES_COPY};
  static const char *const want[] = {"x-special/gnome-copied-files",
                                     "text/uri-list"};
  static const char *const kde[] = {"application/x-kde-cutselection"};
  char *data = NULL;
  size_t len;
  int which, from_wl = 0;
  if (ctui_wm_wlsel_get(want, 2, PASTE_MS, &data, &len, &which) == 0) {
    char *cut = NULL;
    if (which == 1 &&
        ctui_wm_wlsel_get(kde, 1, PASTE_MS, &cut, &len, &which) == 0) {
      c.op = cut[0] == '1' ? CTUI_WM_FILES_CUT : CTUI_WM_FILES_COPY;
      which = 1;
    }
    free(cut);
    from_wl = ctui_wm_files_clip_parse(&c, data, which == 0) == 0;
    free(data);
  }
  if (!from_wl) {
    if (!g_clip_local || !g_clip.count) {
      status("nothing to paste");
      return;
    }
    c.op = g_clip.op;
    c.paths = calloc((size_t)g_clip.count, sizeof *c.paths);
    for (int i = 0; i < g_clip.count; i++) {
      c.paths[c.count++] = strdup(g_clip.paths[i]);
    }
  }
  g_job_cut = c.op == CTUI_WM_FILES_CUT;
  g_job_cut_wl = from_wl;
  job_begin(g_job_cut ? CTUI_WM_FILES_JOB_MOVE : CTUI_WM_FILES_JOB_COPY,
            c.paths, c.count, g_dir.path);
}

/* the buttons' end: a pointer, whatever the libc's NULL is (glibc,
 * musl); `sentinel` has the compiler check every call ends with it */
#define DLG_END ((const char *)NULL)
static void dialog_open(int mode, const char *title, CTUI_ENTRY *entry,
                        int focus, ...) __attribute__((sentinel));

/* opens the dialog; buttons NULL-terminated, focus the one Enter picks */
static void dialog_open(int mode, const char *title, CTUI_ENTRY *entry,
                        int focus, ...) {
  g_dlg.title = title;
  g_dlg.text = g_dlg_text;
  g_dlg.entry = entry;
  g_dlg.progress = -1;
  g_dlg.button_count = 0;
  va_list ap;
  va_start(ap, focus);
  const char *b;
  while ((b = va_arg(ap, const char *)) &&
         g_dlg.button_count < CTUI_DIALOG_MAX_BUTTONS) {
    g_dlg.buttons[g_dlg.button_count++] = b;
  }
  va_end(ap);
  g_dlg.focus = focus;
  g_dlg.open = 1;
  g_dlg_mode = mode;
}

static void mkdir_ask(void) {
  ctui_entry_clear(&g_name_entry);
  g_dlg_text[0] = '\0';
  g_name_entry.placeholder = "name";
  dialog_open(DLG_MKDIR, "New folder", &g_name_entry, 0, "Create", "Cancel",
              DLG_END);
}

static void rename_ask(void) {
  CTUI_WM_FILE *f = selected();
  if (!f) {
    return;
  }
  snprintf(g_rename_from, sizeof g_rename_from, "%s", f->name);
  ctui_entry_set(&g_name_entry, f->name);
  /* the cursor before the extension: the part one renames */
  const char *dot = f->is_dir ? NULL : strrchr(f->name, '.');
  if (dot && dot != f->name) {
    g_name_entry.cursor = (size_t)(dot - f->name);
  }
  g_dlg_text[0] = '\0';
  dialog_open(DLG_RENAME, "Rename", &g_name_entry, 0, "Rename", "Cancel",
              DLG_END);
}

static void delete_ask(void) {
  int n;
  char **paths = targets(&n);
  if (n) {
    char what[NAME_MAX + 16];
    what_of(paths, n, what, sizeof what);
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "%s will be gone for good, not in the trash.", what);
    dialog_open(DLG_DELETE, "Delete for good?", NULL, 1, "Delete", "Cancel",
                DLG_END);
  }
  paths_free(paths, n);
}

static void trash(void) {
  int n;
  char **paths = targets(&n);
  if (n) {
    job_begin(CTUI_WM_FILES_JOB_TRASH, paths, n, NULL);
  } else {
    free(paths);
  }
}

/* the trash: the marked entries (or the selection) back where they came
 * from */
static void restore(void) {
  int n;
  char **paths = targets(&n);
  int ok = 0, bad = 0, err = 0;
  char last[PATH_MAX] = "";
  for (int i = 0; i < n; i++) {
    const char *name = strrchr(paths[i], '/') + 1;
    int rc = ctui_wm_files_restore(g_view_trash, name, last, sizeof last);
    if (rc == 0) {
      ok++;
    } else {
      bad++;
      err = -rc;
    }
  }
  paths_free(paths, n);
  marks_clear();
  go(g_dir.path, NULL);
  if (bad) {
    status("restored %d, %d failed: %s", ok, bad, strerror(err));
  } else if (ok == 1) {
    size_t hl = strlen(g_home);
    int home = hl > 1 && !strncmp(last, g_home, hl) && last[hl] == '/';
    status("restored to %s%s", home ? "~" : "", home ? last + hl : last);
  } else if (ok) {
    status("restored %d items", ok);
  }
}

static void empty_ask(void) {
  if (!g_dir.all_count) {
    status("the trash is empty");
    return;
  }
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "%d item%s will be gone for good.", g_dir.all_count,
           g_dir.all_count == 1 ? "" : "s");
  dialog_open(DLG_EMPTY, "Empty the trash?", NULL, 1, "Empty", "Cancel",
              DLG_END);
}

/* --- the job --- */

static const char *job_verb(int kind, int done) {
  if (g_job_extract && kind == CTUI_WM_FILES_JOB_COPY) {
    return done ? "extracted" : "Extracting";
  }
  static const char *const verbs[][2] = {{"Copying", "copied"},
                                         {"Moving", "moved"},
                                         {"Moving to the trash", "trashed"},
                                         {"Deleting", "deleted"}};
  return verbs[kind][done];
}

/* the progress box's text, from the job */
static void progress_text(void) {
  char a[16], b[16];
  if (g_job.bytes_total > 0) {
    ctui_wm_files_size(g_job.bytes_done, a, sizeof a);
    ctui_wm_files_size(g_job.bytes_total, b, sizeof b);
  } else {
    snprintf(a, sizeof a, "%d", g_job.items_done);
    snprintf(b, sizeof b, "%d", g_job.items_total);
  }
  snprintf(g_dlg_text, sizeof g_dlg_text, "%s of %s%s%s", a, b,
           g_job.current[0] ? " \xc2\xb7 " : "", g_job.current);
  g_dlg.progress = ctui_wm_files_job_permille(&g_job) / 10;
}

static void progress_show(void) {
  dialog_open(DLG_PROGRESS, job_verb(g_job.kind, 0), NULL, 0, "Cancel", DLG_END);
  progress_text();
}

static void conflict_show(void) {
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "\xe2\x80\x9c%s\xe2\x80\x9d is already there%s.",
           g_job.conflict_name,
           g_job.conflict_mixed ? " (a folder against a file)" : "");
  if (g_job.conflict_mixed) {
    dialog_open(DLG_CONFLICT, "Already there", NULL, 2, "Skip", "Skip all",
                "Keep both", "Cancel", DLG_END);
  } else {
    dialog_open(DLG_CONFLICT, "Already there", NULL, 0, "Replace",
                "Replace all", "Skip", "Skip all", "Keep both", "Cancel",
                DLG_END);
  }
}

static void job_end(void) {
  if (g_job_watch) {
    ctui_io_unwatch(g_job_watch);
    g_job_watch = NULL;
  }
  if (g_job_timer) {
    ctui_timer_cancel(g_job_timer);
    g_job_timer = NULL;
  }
  if (g_dlg_mode == DLG_PROGRESS || g_dlg_mode == DLG_CONFLICT) {
    g_dlg.open = 0;
    g_dlg_mode = DLG_NONE;
  }
  char what[NAME_MAX + 16];
  what_of(g_job.srcs, g_job.count, what, sizeof what);
  if (g_job.errors) {
    status("%s %s, %d failed: %s", job_verb(g_job.kind, 1), what,
           g_job.errors, g_job.error);
  } else if (g_job.cancelled) {
    status("%s: cancelled", job_verb(g_job.kind, 0));
  } else {
    status("%s %s", job_verb(g_job.kind, 1), what);
  }
  /* a cut pasted whole: nothing left to paste */
  if (g_job_cut && !g_job.errors && !g_job.cancelled) {
    if (g_job_cut_wl) {
      ctui_wm_wlsel_clear();
    }
    ctui_wm_files_clip_free(&g_clip);
  }
  int here = g_job.dest[0] && !strcmp(g_job.dest, g_dir.path);
  char first[256];
  snprintf(first, sizeof first, "%s", g_job.first);
  if (g_job.kind == CTUI_WM_FILES_JOB_TRASH ||
      g_job.kind == CTUI_WM_FILES_JOB_DELETE) {
    marks_clear();
  }
  if (g_trash[0]) {
    ctui_wm_files_trash_tidy(g_trash); /* deleted for good, moved out */
  }
  if (g_view_trash[0] && strcmp(g_view_trash, g_trash) != 0) {
    ctui_wm_files_trash_tidy(g_view_trash);
  }
  ctui_wm_files_job_free(&g_job);
  char keep[sizeof g_status];
  snprintf(keep, sizeof keep, "%s", g_status);
  go(g_dir.path, here && first[0] ? first : NULL);
  snprintf(g_status, sizeof g_status, "%s", keep);
  if (g_quit_armed) {
    ctui_app_quit();
  }
}

static int on_job(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  int what = ctui_wm_files_job_read(&g_job);
  if (what == CTUI_WM_FILES_JOB_DONE) {
    job_end();
  } else if (what == CTUI_WM_FILES_JOB_CONFLICT) {
    conflict_show();
  } else if (what == CTUI_WM_FILES_JOB_PROGRESS &&
             g_dlg_mode == DLG_PROGRESS) {
    progress_text();
  }
  return what != CTUI_WM_FILES_JOB_NOTHING;
}

static int on_job_timer(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_job_timer);
  g_job_timer = NULL;
  if (g_job.from_child >= 0 && !g_dlg.open) {
    progress_show();
    return 1;
  }
  return 0;
}

/* starts a job over paths (taken over); dest for a copy or move */
static void job_begin(int kind, char **paths, int n, const char *dest) {
  if (g_job.from_child >= 0) {
    status("one thing at a time: %s is still running",
           job_verb(g_job.kind, 0));
    paths_free(paths, n);
    return;
  }
  ctui_wm_files_job_free(&g_job);
  g_job_extract = 0;
  g_job.kind = kind;
  g_job.srcs = paths;
  g_job.count = n;
  snprintf(g_job.dest, sizeof g_job.dest, "%s", dest ? dest : "");
  snprintf(g_job.home_trash, sizeof g_job.home_trash, "%s", g_trash);
  if (ctui_wm_files_job_start(&g_job) != 0) {
    status("can't start: %s", strerror(errno));
    ctui_wm_files_job_free(&g_job);
    return;
  }
  g_job_watch = ctui_io_watch(g_job.from_child, CTUI_IO_READ, &g_dlg_w,
                              on_job);
  g_job_timer = ctui_timer_register(JOB_BOX_MS, &g_dlg_w, on_job_timer);
  status("%s...", job_verb(kind, 0));
}

/* the dialog closed: picked button pick, or -1 (Esc) */
static void dialog_done(int pick) {
  int mode = g_dlg_mode;
  g_dlg_mode = DLG_NONE;
  const char *label = pick >= 0 ? g_dlg.buttons[pick] : "Cancel";
  switch (mode) {
  case DLG_MKDIR:
    if (pick == 0) {
      int rc = ctui_wm_files_mkdir(g_dir.path, g_name);
      if (rc == 0) {
        go(g_dir.path, g_name);
        status("made \xe2\x80\x9c%s\xe2\x80\x9d", g_name);
      } else {
        status("can't make \xe2\x80\x9c%s\xe2\x80\x9d: %s", g_name,
               strerror(-rc));
      }
    }
    break;
  case DLG_RENAME:
    if (pick == 0 && strcmp(g_name, g_rename_from) != 0) {
      int rc = ctui_wm_files_rename(g_dir.path, g_rename_from, g_name);
      if (rc == 0) {
        go(g_dir.path, g_name);
        status("renamed to \xe2\x80\x9c%s\xe2\x80\x9d", g_name);
      } else {
        status("can't rename: %s", rc == -EEXIST
                                       ? "that name is taken"
                                       : strerror(-rc));
      }
    }
    break;
  case DLG_EMPTY:
    if (pick == 0) {
      char **all = calloc((size_t)g_dir.all_count + 1, sizeof *all);
      int n = 0;
      for (int i = 0; all && i < g_dir.all_count; i++) {
        char p[PATH_MAX];
        if (ctui_wm_files_join(&g_dir, g_dir.all[i].name, p, sizeof p) ==
            0) {
          all[n++] = strdup(p);
        }
      }
      job_begin(CTUI_WM_FILES_JOB_DELETE, all, n, NULL);
    }
    break;
  case DLG_DELETE:
    if (pick == 0) {
      int n;
      char **paths = targets(&n);
      job_begin(CTUI_WM_FILES_JOB_DELETE, paths, n, NULL);
    }
    break;
  case DLG_REPLACE:
    if (pick == 0) {
      char *one[] = {g_replace_path};
      choose_finish(one, 1);
    }
    break;
  case DLG_PROGRESS:
    ctui_wm_files_job_cancel(&g_job);
    status("%s: cancelling...", job_verb(g_job.kind, 0));
    break;
  case DLG_CONFLICT: {
    static const struct {
      const char *label;
      int answer;
    } answers[] = {{"Replace", CTUI_WM_FILES_REPLACE},
                   {"Replace all", CTUI_WM_FILES_REPLACE_ALL},
                   {"Skip", CTUI_WM_FILES_SKIP},
                   {"Skip all", CTUI_WM_FILES_SKIP_ALL},
                   {"Keep both", CTUI_WM_FILES_KEEP}};
    int answer = CTUI_WM_FILES_CANCEL;
    for (size_t i = 0; i < sizeof answers / sizeof *answers; i++) {
      if (!strcmp(label, answers[i].label)) {
        answer = answers[i].answer;
      }
    }
    ctui_wm_files_job_answer(&g_job, answer);
    if (answer != CTUI_WM_FILES_CANCEL) {
      progress_show();
    }
    break;
  }
  default:
    break;
  }
}

static void go_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

static void dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_dlg.open) {
    ctui_dialog_render(self, comp);
  } else if (g_go.open) {
    go_render(self, comp);
  }
}

/* --- chooser mode --- */

static int choosing_dir(void) {
  return g_choose == CTUI_WM_FILES_CHOOSE_DIR ||
         g_choose == CTUI_WM_FILES_CHOOSE_SAVE_FILES;
}

/* the view's file filter: a folder chooser shows folders only */
static int keep_file(const CTUI_WM_FILE *f, void *ctx) {
  (void)ctx;
  if (choosing_dir()) {
    return 0;
  }
  return g_cur_filter < 0 ||
         ctui_wm_files_filter_match(&g_filters[g_cur_filter], f->name);
}

static const char *accept_label(void) {
  if (g_choose_accept && g_choose_accept[0]) {
    return g_choose_accept;
  }
  return g_choose == CTUI_WM_FILES_CHOOSE_SAVE        ? "Save"
         : g_choose == CTUI_WM_FILES_CHOOSE_SAVE_FILES ? "Save here"
         : g_choose == CTUI_WM_FILES_CHOOSE_DIR        ? "Select"
                                                       : "Open";
}

/* the answer: to the supervisor, or kept for stdout; then quit */
static void choose_finish(char **paths, int n) {
  char *msg = ctui_wm_files_choose_msg(g_choose_id, paths, n);
  if (!g_choose_id || !ctui_wm_hubconn_connected(&g_choose_conn) ||
      ctui_wm_hubconn_send(&g_choose_conn, msg) != 0) {
    for (int i = 0; i < n; i++) {
      g_picked = realloc(g_picked, sizeof *g_picked * (size_t)(g_npicked + 1));
      g_picked[g_npicked++] = strdup(paths[i]);
    }
  }
  free(msg);
  ctui_app_quit();
}

/* quitting: a chooser that quits has chosen nothing */
static void quit_app(void) {
  if (g_choose) {
    choose_finish(NULL, 0);
    return;
  }
  ctui_app_quit();
}

static void choose_filter_next(void) {
  if (!g_nfilters) {
    return;
  }
  g_cur_filter = g_cur_filter + 1 >= g_nfilters ? -1 : g_cur_filter + 1;
  review();
  status("showing %s", g_cur_filter < 0 ? "all files"
                                        : g_filters[g_cur_filter].name);
}

/* the accept button, ctrl+s, F10, or Enter on a file */
static void choose_accept(void) {
  char path[PATH_MAX];
  CTUI_WM_FILE *sel = selected();
  switch (g_choose) {
  case CTUI_WM_FILES_CHOOSE_DIR:
  case CTUI_WM_FILES_CHOOSE_SAVE_FILES: {
    char *one[] = {g_dir.path};
    choose_finish(one, 1);
    return;
  }
  case CTUI_WM_FILES_CHOOSE_SAVE: {
    if (!g_save_name[0]) {
      g_focus = FOCUS_NAME;
      status("type a name");
      return;
    }
    if (ctui_wm_files_name_check(g_save_name) != 0 ||
        ctui_wm_files_join(&g_dir, g_save_name, path, sizeof path) != 0) {
      status("\xe2\x80\x9c%s\xe2\x80\x9d can't be a file's name", g_save_name);
      return;
    }
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
      go(path, NULL);
      ctui_entry_clear(&g_save_entry);
      return;
    }
    if (lstat(path, &st) == 0) {
      snprintf(g_replace_path, sizeof g_replace_path, "%s", path);
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "\xe2\x80\x9c%s\xe2\x80\x9d is already there. Replace it?",
               g_save_name);
      dialog_open(DLG_REPLACE, "Replace?", NULL, 1, "Replace", "Cancel",
                  DLG_END);
      return;
    }
    char *one[] = {path};
    choose_finish(one, 1);
    return;
  }
  default:
    break;
  }
  /* open: the marked files (several allowed), else the selection */
  int n;
  char **paths = targets(&n);
  int files = 0;
  for (int i = 0; i < n; i++) {
    struct stat st;
    if (stat(paths[i], &st) == 0 && !S_ISDIR(st.st_mode)) {
      paths[files++] = paths[i];
    } else {
      free(paths[i]);
    }
  }
  if (!files && sel && sel->is_dir) {
    open_selected(); /* a folder: into it */
  } else if (!files) {
    status("pick a file");
  } else if (files > 1 && g_choose != CTUI_WM_FILES_CHOOSE_OPEN_MULTI) {
    status("one file only");
  } else {
    choose_finish(paths, files);
  }
  paths_free(paths, files);
}

static int on_choose_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
  (void)conn;
  if (msg && ctui_wm_json_get(msg, "close")) {
    ctui_app_quit(); /* the app gave up: no answer wanted */
  }
  return 0;
}

/* --- drawing --- */

static void layout_panes(int cols) {
  g_side_w = cols >= 50 ? (cols >= 100 ? 20 : 16) : 0;
  int rest = cols - (g_side_w ? g_side_w + 1 : 0);
  g_pv_w = cols >= 70 ? rest * (cols >= 100 ? 40 : 35) / 100 : 0;
  g_table_x = g_side_w ? g_side_w + 1 : 0;
  g_table_w = rest - (g_pv_w ? g_pv_w + 1 : 0);
  g_pv_x = g_table_x + g_table_w + 1;
}

/* the frame: the whole terminal, its ring drawn by the border widget
 * (kitty's pixel stroke, like the supervisor's popups: widgets/frame.h);
 * everything else inside it -- a row above and below, a ring plus a
 * column of padding at the sides */
static void frame_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int framed = g_sh.frame && comp->cols >= 24 && comp->rows >= 8;
  g_ox = framed ? 2 : 0;
  g_oy = framed ? 1 : 0;
  g_iw = comp->cols - 2 * g_ox;
  g_ih = comp->rows - 2 * g_oy;
  self->x = 0;
  self->y = 0;
  self->w = framed ? comp->cols : 0;
  self->h = framed ? comp->rows : 0;
}

static void frame_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (self->w > 0) {
    ctui_border_render(self, comp);
  }
}

static void frame_gfx(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (self->w > 0) {
    ctui_border_kitty_gfx_render(self, comp);
  }
}

/* the first of the rest: the panes' columns for the layouts after it */
static void header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  layout_panes(g_iw);
  self->x = g_ox;
  self->y = g_oy;
  self->w = g_iw;
  self->h = 1;
}

static void side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox;
  self->y = g_oy + 1 + tab_rows();
  self->w = g_side_w;
  self->h = g_ih - 2 - tab_rows();
}

static void table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox + g_table_x;
  self->y = g_oy + 1 + tab_rows();
  self->w = g_pv_w && g_table_w > 1 ? g_table_w - 1 : g_table_w;
  self->h = g_ih - 2 - tab_rows();
}

#define PV_INFO 4 /* rows above the body: name, two info lines, a blank */

static void pv_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox + g_pv_x;
  self->y = g_oy + 1 + tab_rows();
  self->w = g_pv_w;
  self->h = g_ih - 2 - tab_rows();
}

/* a column's margin from the rule */
static void text_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox + g_pv_x + 1;
  self->y = g_oy + 1 + tab_rows() + PV_INFO;
  self->w = g_pv_w > 1 ? g_pv_w - 1 : 0;
  self->h = g_ih - 2 - tab_rows() - PV_INFO;
  if (self->h < 0) {
    self->h = 0;
  }
}

/* the inner area whole: the rules between the panes, the dialog */
static void full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox;
  self->y = g_oy;
  self->w = g_iw;
  self->h = g_ih;
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox;
  self->y = g_oy + g_ih - 1;
  self->w = g_iw;
  self->h = 1;
}

static void header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  char path[PATH_MAX + 2];
  size_t hl = strlen(g_home);
  if (hl > 1 && !strncmp(g_dir.path, g_home, hl) &&
      (g_dir.path[hl] == '/' || !g_dir.path[hl])) {
    snprintf(path, sizeof path, "~%s", g_dir.path + hl);
  } else {
    snprintf(path, sizeof path, "%s", g_dir.path);
  }
  if (in_trash()) {
    snprintf(path, sizeof path, "Trash");
  }
  if (g_choose && g_choose_title && g_choose_title[0]) {
    char both[PATH_MAX + 256];
    snprintf(both, sizeof both, "%s \xc2\xb7 %s", g_choose_title, path);
    snprintf(path, sizeof path, "%.*s", (int)sizeof path - 1, both);
  }
  int hidden = 0;
  for (int i = 0; i < g_dir.all_count; i++) {
    hidden += g_dir.all[i].name[0] == '.';
  }
  char right[160];
  int marked = ctui_wm_files_marked(&g_dir);
  if (g_nfilters) {
    snprintf(right, sizeof right, "%s (f) \xc2\xb7 ",
             g_cur_filter < 0 ? "All files" : g_filters[g_cur_filter].name);
  } else {
    right[0] = '\0';
  }
  if (marked) {
    size_t l = strlen(right);
    snprintf(right + l, sizeof right - l, "%d marked \xc2\xb7 ", marked);
  }
  size_t rl = strlen(right);
  if (g_dir.filter[0]) {
    snprintf(right + rl, sizeof right - rl, "%d match%s of %d",
             g_dir.shown_count,
             g_dir.shown_count == 1 ? "" : "es", g_dir.all_count);
  } else if (!g_dir.hidden && hidden) {
    snprintf(right + rl, sizeof right - rl, "%d item%s \xc2\xb7 %d hidden",
             g_dir.shown_count, g_dir.shown_count == 1 ? "" : "s", hidden);
  } else {
    snprintf(right + rl, sizeof right - rl, "%d item%s", g_dir.shown_count,
             g_dir.shown_count == 1 ? "" : "s");
  }
  int rw = ctui_utf8_width(right);
  int room = self->w - rw - 2;
  ctui_widget_puts_cut(self, comp, 0, 1, path, room > 1 ? room - 1 : 0,
                       st->title_fg, st->bg);
  if (room > 8) {
    ctui_widget_puts(self, comp, 0, self->w - rw - 1, right, st->dim_fg,
                     st->bg);
  }
}

/* the colour that marks where the focus is */
static unsigned char focus_fg(void) {
  const CTUI_STYLE *st = &g_sh.style;
  return st->sel_bg != CTUI_COLOR_DEFAULT ? st->sel_bg : st->title_fg;
}

static int table_focused(void) {
  return g_focus == FOCUS_TABLE || g_focus == FOCUS_FILTER ||
         g_focus == FOCUS_NAME;
}

/* the panes' styles for where the focus is */
static void focus_styles(void) {
  /* a dark bar (the palette's black), its text in the focus colour: the
   * row stands out even where black is the background, and never looks
   * like the focused pane's bright bar (a theme's blue and cyan can be
   * one colour) */
  g_blur = g_sh.style;
  g_blur.sel_bg = CTUI_COLOR_BLACK;
  g_blur.sel_fg = focus_fg();
  g_table.style = table_focused() ? &g_sh.style : &g_blur;
  g_side.style = g_focus == FOCUS_PLACES ? &g_sh.style : &g_blur;
}

static void tabs_draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the rules between the panes, the focused pane's in the focus colour;
 * the tab row above them when there are tabs */
static void rules_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  /* a rule is lit when a pane beside it has the focus */
  int left = g_focus == FOCUS_PLACES || table_focused();
  int right = g_focus == FOCUS_PREVIEW || table_focused();
  for (int r = 1 + tab_rows(); r < self->h - 1; r++) {
    if (g_side_w) {
      ctui_widget_putc(self, comp, r, g_side_w, 0x2502,
                       left ? focus_fg() : st->dim_fg, st->bg);
    }
    if (g_pv_w) {
      ctui_widget_putc(self, comp, r, g_pv_x - 1, 0x2502,
                       right ? focus_fg() : st->dim_fg, st->bg);
    }
  }
  if (tab_rows()) {
    tabs_draw(self, comp);
  }
}

static void side_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  focus_styles();
  if (self->w > 0) {
    ctui_tabs_render(self, comp);
  }
}

static void table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (g_dir.error) {
    ctui_widget_puts_cut(self, comp, 1, 1, strerror(g_dir.error), self->w - 1,
                         st->error_fg, st->bg);
    return;
  }
  focus_styles();
  ctui_table_render(self, comp);
  if (!g_dir.shown_count && self->h > 1) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         g_dir.filter[0] ? "nothing matches" : "empty",
                         self->w - 1, st->dim_fg, st->bg);
  }
}

static void pv_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (self->w <= 0 || !g_pv_name[0]) {
    return;
  }
  if (g_focus == FOCUS_PREVIEW) { /* focused: its title as a bar */
    for (int c = 1; c < self->w; c++) {
      ctui_widget_putc(self, comp, 0, c, ' ', st->sel_fg, st->sel_bg);
    }
    ctui_widget_puts_cut(self, comp, 0, 1, g_pv_name, self->w - 1,
                         st->sel_fg, st->sel_bg);
  } else {
    ctui_widget_puts_cut(self, comp, 0, 1, g_pv_name, self->w - 1,
                         st->title_fg, st->bg);
  }
  const char *s = g_pv.info;
  for (int r = 1; r < PV_INFO - 1 && *s; r++) {
    size_t n = strcspn(s, "\n");
    char line[512];
    snprintf(line, sizeof line, "%.*s", (int)n, s);
    ctui_widget_puts_cut(self, comp, r, 1, line, self->w - 1, st->dim_fg,
                         st->bg);
    s += n + (s[n] == '\n');
  }
}

static void text_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (g_img[0]) {
    int h = self->h < CTUI_GFX_KITTY_MAX_ROWS ? self->h
                                              : CTUI_GFX_KITTY_MAX_ROWS;
    /* kitty fits the picture into the cells, keeping its shape */
    if (strcmp(g_placed, g_img) || g_placed_w != self->w || g_placed_h != h) {
      ctui_gfx_kitty_place_file(PV_IMAGE_ID, g_img, self->w, h);
      snprintf(g_placed, sizeof g_placed, "%s", g_img);
      g_placed_w = self->w;
      g_placed_h = h;
    }
    ctui_widget_put_kitty_placeholder(self, comp, 0, 0, PV_IMAGE_ID, self->w,
                                      h, st->bg);
    return;
  }
  if (g_thumb_pid > 0 && !strcmp(g_thumb_for, g_pv_path)) {
    ctui_widget_puts_cut(self, comp, 0, 0, "making a preview\xe2\x80\xa6",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  if (g_text.lines) {
    ctui_textview_render(self, comp);
  }
}

/* a chooser's footer: [a save's name], the hints or the status, and the
 * accept/cancel buttons on the right */
static void chooser_footer(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  char accept[64];
  snprintf(accept, sizeof accept, "[ %s ]", accept_label());
  const char *cancel = "[ Cancel ]";
  int aw = ctui_utf8_width(accept), cw = ctui_utf8_width(cancel);
  g_buttons_w = aw + cw + 3;
  g_cancel_x = self->w - cw - 1;
  g_accept_x = g_cancel_x - aw - 2;
  ctui_widget_puts(self, comp, 0, g_accept_x, accept, st->title_fg, st->bg);
  ctui_widget_puts(self, comp, 0, g_cancel_x, cancel, st->dim_fg, st->bg);
  int x = 1, room = g_accept_x - 2;
  if (g_choose == CTUI_WM_FILES_CHOOSE_SAVE) {
    ctui_widget_puts(self, comp, 0, x, "name:", st->title_fg, st->bg);
    int ew = room / 2 > 12 ? room / 2 : 12;
    ctui_entry_draw(self, comp, 0, x + 6, ew, &g_save_entry,
                    g_focus == FOCUS_NAME);
    x += ew + 8;
  }
  const char *hint =
      g_status[0] ? g_status
      : g_choose == CTUI_WM_FILES_CHOOSE_SAVE
          ? "enter save \xc2\xb7 tab list \xc2\xb7 n folder \xc2\xb7 "
            "esc cancel"
      : choosing_dir()
          ? "enter into \xc2\xb7 ctrl+s this folder \xc2\xb7 n folder "
            "\xc2\xb7 esc cancel"
      : g_choose == CTUI_WM_FILES_CHOOSE_OPEN_MULTI
          ? "enter pick \xc2\xb7 space mark \xc2\xb7 ctrl+s the marked "
            "\xc2\xb7 f filter \xc2\xb7 esc cancel"
          : "enter pick \xc2\xb7 / search \xc2\xb7 f filter \xc2\xb7 . "
            "hidden \xc2\xb7 esc cancel";
  if (room - x > 4) {
    ctui_widget_puts_cut(self, comp, 0, x, hint, room - x,
                         g_status[0] ? st->fg : st->dim_fg, st->bg);
  }
}

static void status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (g_choose && g_focus != FOCUS_FILTER && !g_dir.filter[0]) {
    chooser_footer(self, comp);
    return;
  }
  if (g_focus == FOCUS_FILTER || g_dir.filter[0]) {
    ctui_widget_puts(self, comp, 0, 1, "/", st->title_fg, st->bg);
    ctui_entry_draw(self, comp, 0, 3, self->w / 2, &g_filter,
                    g_focus == FOCUS_FILTER);
    if (g_focus == FOCUS_FILTER) {
      const char *hint = "enter keep \xc2\xb7 esc clear";
      int hw = ctui_utf8_width(hint);
      if (self->w / 2 + 4 + hw < self->w) {
        ctui_widget_puts(self, comp, 0, self->w - hw - 1, hint, st->dim_fg,
                         st->bg);
      }
      return;
    }
  }
  const char *text =
      g_status[0] ? g_status
      : g_focus == FOCUS_PLACES
          ? "places: \xe2\x86\x91\xe2\x86\x93 pick \xc2\xb7 enter go there "
            "\xc2\xb7 tab next pane \xc2\xb7 esc back to the files"
      : g_focus == FOCUS_PREVIEW
          ? "preview: \xe2\x86\x91\xe2\x86\x93 PgUp PgDn scroll \xc2\xb7 tab "
            "next pane \xc2\xb7 esc back to the files"
      : in_trash()
          ? "u restore \xc2\xb7 space mark \xc2\xb7 D delete for good "
            "\xc2\xb7 E empty the trash \xc2\xb7 y copy \xc2\xb7 / filter "
            "\xc2\xb7 q quit"
      : in_archive()
          ? "enter open \xc2\xb7 \xe2\x8c\xab up \xc2\xb7 space mark "
            "\xc2\xb7 X extract here \xc2\xb7 y copy out \xc2\xb7 / filter "
            "\xc2\xb7 q quit"
                  : "enter open \xc2\xb7 \xe2\x8c\xab up \xc2\xb7 space mark "
                    "\xc2\xb7 y x p copy cut paste \xc2\xb7 r rename "
                    "\xc2\xb7 n folder \xc2\xb7 d trash \xc2\xb7 / filter "
                    "\xc2\xb7 : go to \xc2\xb7 ctrl+t tab \xc2\xb7 q quit";
  int x = g_dir.filter[0] ? self->w / 2 + 5 : 1;
  ctui_widget_puts_cut(self, comp, 0, x, text, self->w - x - 1,
                       g_status[0] ? st->fg : st->dim_fg, st->bg);
}

/* --- the table's cells --- */

static const char *cell(void *ctx, int row, int col, char *scratch,
                        size_t cap) {
  (void)ctx;
  const CTUI_WM_FILE *f = ctui_wm_files_at(&g_dir, row);
  if (col == 0) {
    snprintf(scratch, cap, " %s%s", f->name, f->is_dir ? "/" : "");
  } else if (col == 1) {
    if (f->is_dir) {
      return "";
    }
    ctui_wm_files_size(f->size, scratch, cap);
  } else {
    ctui_wm_files_time(f->mtime, time(NULL), scratch, cap);
  }
  return scratch;
}

static unsigned char row_fg(void *ctx, int row) {
  (void)ctx;
  const CTUI_WM_FILE *f = ctui_wm_files_at(&g_dir, row);
  return f->broken   ? CTUI_COLOR_RED
         : f->is_dir ? CTUI_COLOR_BLUE
         : f->is_link ? CTUI_COLOR_CYAN
         : f->exec   ? CTUI_COLOR_GREEN
                     : 0;
}

/* --- input --- */

static int filter_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    ctui_entry_clear(&g_filter);
    g_focus = FOCUS_TABLE;
    review();
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER || kp->type == CTUI_KEY_DOWN ||
      kp->type == CTUI_KEY_UP) {
    g_focus = FOCUS_TABLE;
    if (kp->type != CTUI_KEY_ENTER) {
      ctui_table_key(&g_table, kp);
      preview_update();
    }
    return 1;
  }
  size_t len = strlen(g_dir.filter);
  if (!ctui_entry_key(&g_filter, kp)) {
    return 0;
  }
  if (strlen(g_dir.filter) != len) {
    ctui_wm_files_view(&g_dir);
    g_table.selected = 0;
    g_table.scroll = 0;
    table_sync();
    g_pv_name[0] = '\0';
    preview_update();
  }
  return 1;
}

static int table_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (in_trash() && !g_choose) {
    if (ch == 'u') {
      restore();
      return 1;
    }
    if (ch == 'E') {
      empty_ask();
      return 1;
    }
    if (ch == 'd' || kp->type == CTUI_KEY_DELETE) {
      delete_ask(); /* from the trash: for good */
      return 1;
    }
    /* nothing goes into the trash but by trashing */
    if ((ch && strchr("pnrx\x16\x18", (int)ch)) ||
        kp->type == CTUI_KEY_F2 || kp->type == CTUI_KEY_F7) {
      status("not in the trash: u restores, y copies out");
      return 1;
    }
  }
  if (in_archive()) {
    if (ch == 'X') {
      arc_extract_here();
      return 1;
    }
    if (ch == 0x12) { /* ctrl+r: the archive read again */
      char file[PATH_MAX], inner[PATH_MAX];
      snprintf(file, sizeof file, "%s", g_arc.file);
      snprintf(inner, sizeof inner, "%s", g_arc.inner);
      if (arc_open(file) == 0 && inner[0]) {
        arc_go(inner, NULL);
      }
      return 1;
    }
    /* read-only: nothing is written into an archive */
    if ((ch && strchr("xpnrdDe\x16\x18", (int)ch)) ||
        kp->type == CTUI_KEY_F2 || kp->type == CTUI_KEY_F7 ||
        kp->type == CTUI_KEY_DELETE) {
      status("an archive is read-only: X extracts, y copies out");
      return 1;
    }
  }
  if (g_choose) {
    /* a chooser picks; it doesn't copy, move or delete */
    if (ch == 0x13 || kp->type == CTUI_KEY_F10) { /* ctrl+s */
      choose_accept();
      return 1;
    }
    if (ch == 'f') {
      choose_filter_next();
      return 1;
    }
    if ((ch && strchr("yxpdDre\x03\x18\x16", (int)ch)) ||
        kp->type == CTUI_KEY_DELETE || kp->type == CTUI_KEY_F2) {
      return 1;
    }
    CTUI_WM_FILE *f = selected();
    if (f && !f->is_dir &&
        (kp->type == CTUI_KEY_ENTER || kp->type == CTUI_KEY_RIGHT ||
         ch == 'l')) {
      if (g_choose == CTUI_WM_FILES_CHOOSE_SAVE) {
        ctui_entry_set(&g_save_entry, f->name);
      }
      if (!choosing_dir()) {
        choose_accept();
      }
      return 1;
    }
  }
  if (kp->type == CTUI_KEY_RIGHT || ch == 'l') {
    open_selected();
    return 1;
  }
  if (kp->type == CTUI_KEY_LEFT || ch == 'h' || ch == 0x7f || ch == 0x08) {
    go_up();
    return 1;
  }
  if (kp->type == CTUI_KEY_F2) {
    rename_ask();
    return 1;
  }
  if (kp->type == CTUI_KEY_F7) {
    mkdir_ask();
    return 1;
  }
  if (kp->type == CTUI_KEY_DELETE) {
    if (kp->mods & CTUI_MOD_SHIFT) {
      delete_ask();
    } else {
      trash();
    }
    return 1;
  }
  switch (ch) {
  case 'y':
  case 0x03: /* ctrl+c */
    clip_set(CTUI_WM_FILES_COPY);
    return 1;
  case 'x':
  case 0x18: /* ctrl+x */
    clip_set(CTUI_WM_FILES_CUT);
    return 1;
  case 'p':
  case 0x16: /* ctrl+v */
    paste();
    return 1;
  case 'r':
    rename_ask();
    return 1;
  case 'n':
    mkdir_ask();
    return 1;
  case 'd':
    trash();
    return 1;
  case 'D':
    delete_ask();
    return 1;
  case 0x01: /* ctrl+a */
    mark_all();
    return 1;
  case '/':
    g_focus = FOCUS_FILTER;
    g_filter.cursor = strlen(g_dir.filter);
    return 1;
  case '.':
    g_dir.hidden = !g_dir.hidden;
    review();
    status(g_dir.hidden ? "showing hidden files" : "hiding hidden files");
    return 1;
  case 's': {
    static const char *const by[] = {"name", "size", "time"};
    g_dir.sort = (g_dir.sort + 1) % 3;
    g_dir.desc = 0;
    review();
    status("sorted by %s", by[g_dir.sort]);
    return 1;
  }
  case 'S':
    g_dir.desc = !g_dir.desc;
    review();
    return 1;
  case '~':
    g_dir.filter[0] = '\0';
    go(g_home, NULL);
    return 1;
  case 'e':
    edit_selected();
    return 1;
  case 'g':
    git_here();
    return 1;
  case 0x12: /* ctrl+r */
    go(g_dir.path, NULL);
    status("reloaded");
    return 1;
  case 'j':
  case 'k': {
    CTUI_KEYPRESS_EVENT_DATA arrow = {.type = ch == 'j' ? CTUI_KEY_DOWN
                                                        : CTUI_KEY_UP};
    kp = &arrow;
    int what = ctui_table_key(&g_table, kp);
    preview_update();
    return what != CTUI_TABLE_NONE;
  }
  default:
    break;
  }
  int what = ctui_table_key(&g_table, kp);
  if (what == CTUI_TABLE_ACTIVATE) {
    open_selected();
  } else if (what == CTUI_TABLE_MARK) {
    marks_from_table();
    preview_update();
  } else if (what == CTUI_TABLE_MOVED) {
    g_status[0] = '\0';
    preview_update();
  }
  return what != CTUI_TABLE_NONE;
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_key(&g_dlg, kp);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (g_go.open) {
    return go_key(kp);
  }
  int quit = kp->type == CTUI_KEY_CHAR &&
             (kp->ch == 0x03 ? g_focus != FOCUS_TABLE || !selected()
                             : kp->ch == 'q' && g_focus != FOCUS_FILTER);
  if (quit && g_job.from_child >= 0 && !g_quit_armed) {
    g_quit_armed = 1;
    status("%s is still running: q again stops it",
           job_verb(g_job.kind, 0));
    return 1;
  }
  if (quit) {
    if (g_job.from_child >= 0) {
      ctui_wm_files_job_cancel(&g_job);
      return 1; /* quits once the job's child is done (job_end) */
    }
    quit_app();
    return 0;
  }
  g_quit_armed = 0;
  if (g_focus == FOCUS_FILTER) {
    return filter_key(kp);
  }
  if (g_focus == FOCUS_NAME) {
    if (kp->type == CTUI_KEY_ENTER) {
      choose_accept();
      return 1;
    }
    if (kp->type == CTUI_KEY_ESC) {
      quit_app();
      return 0;
    }
    if (kp->type == CTUI_KEY_UP || kp->type == CTUI_KEY_DOWN ||
        kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
      g_focus = FOCUS_TABLE;
      return 1;
    }
    if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x13) {
      choose_accept();
      return 1;
    }
    return ctui_entry_key(&g_save_entry, kp);
  }
  /* anywhere but in a text field: go to, tabs */
  uint32_t gch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (gch == ':') {
    go_open();
    return 1;
  }
  if (!g_choose && gch == 0x14) { /* ctrl+t */
    tab_new();
    return 1;
  }
  if (!g_choose && gch == 0x17) { /* ctrl+w */
    tab_close(g_tab_cur);
    return 1;
  }
  if (!g_choose && (gch == '[' || gch == ']') && g_tab_count > 1) {
    tab_switch((g_tab_cur + (gch == ']' ? 1 : g_tab_count - 1)) %
               g_tab_count);
    return 1;
  }
  if (!g_choose && gch >= '1' && gch <= '9' && (kp->mods & CTUI_MOD_ALT)) {
    tab_switch((int)(gch - '1'));
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    int order[] = {FOCUS_TABLE, FOCUS_PREVIEW, FOCUS_PLACES, FOCUS_NAME};
    int n = 0, at = 0;
    int shown[4];
    for (int i = 0; i < 4; i++) {
      if ((order[i] == FOCUS_PREVIEW && !g_pv_w) ||
          (order[i] == FOCUS_PLACES && !g_side_w) ||
          (order[i] == FOCUS_NAME && g_choose != CTUI_WM_FILES_CHOOSE_SAVE)) {
        continue;
      }
      if (order[i] == g_focus) {
        at = n;
      }
      shown[n++] = order[i];
    }
    g_focus = shown[(at + (kp->type == CTUI_KEY_TAB ? 1 : n - 1)) % n];
    g_status[0] = '\0'; /* the new pane's keys show at once */
    if (g_focus == FOCUS_PLACES) {
      side_sync();
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC) {
    if (g_dir.filter[0]) {
      ctui_entry_clear(&g_filter);
      review();
      return 1;
    }
    if (ctui_wm_files_marked(&g_dir)) {
      marks_clear();
      return 1;
    }
    if (g_focus != FOCUS_TABLE) {
      g_focus = FOCUS_TABLE;
      return 1;
    }
    if (g_choose || ctui_wm_appshell_esc_quits(&g_sh)) {
      quit_app();
    }
    return 0;
  }
  if (g_focus == FOCUS_PLACES) {
    int what = ctui_tabs_key(&g_side, kp);
    if (what == CTUI_TABS_ACTIVATE ||
        (kp->type == CTUI_KEY_RIGHT && g_side.selected >= 0)) {
      go_place(g_side.selected);
      return 1;
    }
    return what != CTUI_TABS_NONE;
  }
  if (g_focus == FOCUS_PREVIEW) {
    return ctui_textview_key(&g_text, kp);
  }
  return table_key(kp);
}

static int in(const CTUI_WIDGET *w, const CTUI_MOUSE_EVENT_DATA *m) {
  return w->w > 0 && ctui_widget_contains(w, m->row, m->col);
}

/* a press on the selected row: it opens on the release, on that row, so
 * the press can start a drag instead (the terminal's drag and drop, which
 * then keeps the release); -1 = none */
static int g_open_row = -1;

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_mouse(&g_dlg, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  int press = m->action == CTUI_MOUSE_PRESS;
  if (g_go.open) {
    if (press) {
      g_go.open = 0; /* a click elsewhere drops it */
    }
    return 1;
  }
  if (press && tab_rows() && m->row == g_oy + 1) {
    int i = tab_at(m->col - g_ox);
    if (i == g_tab_count && m->button == 0) {
      tab_new();
    } else if (i >= 0 && i < g_tab_count && m->button == 1) {
      tab_close(i);
    } else if (i >= 0 && i < g_tab_count && m->button == 0) {
      tab_switch(i);
    }
    return 1;
  }
  if (g_choose && press && m->button == 0 && in(&g_status_w, m) &&
      !g_dir.filter[0]) {
    int col = m->col - g_status_w.x;
    if (g_accept_x >= 0 && col >= g_accept_x && col < g_cancel_x - 1) {
      choose_accept();
    } else if (g_cancel_x >= 0 && col >= g_cancel_x) {
      quit_app();
    } else if (g_choose == CTUI_WM_FILES_CHOOSE_SAVE && col < g_accept_x) {
      g_focus = FOCUS_NAME;
    }
    return 1;
  }
  if (in(&g_side_w_, m)) {
    int row = g_side.scroll + m->row - g_side_w_.y;
    ctui_tabs_mouse(&g_side, &g_side_w_, m);
    if (press && m->button == 0 && row == g_side.selected) {
      go_place(row);
    }
    return 1;
  }
  if (m->action == CTUI_MOUSE_RELEASE && m->button == 0) {
    int row = g_table.scroll + m->row - g_table_w_.y - g_table.header;
    int open = g_open_row >= 0 && in(&g_table_w_, m) && row == g_open_row;
    g_open_row = -1;
    if (open) {
      open_selected();
    }
    return open;
  }
  if (press) {
    g_open_row = -1;
  }
  if (in(&g_table_w_, m)) {
    if (press && g_focus != FOCUS_FILTER) {
      g_focus = FOCUS_TABLE;
    }
    int what = ctui_table_mouse(&g_table, &g_table_w_, m);
    if (what == CTUI_TABLE_SORT) {
      g_dir.sort = g_table.sort_col == 1   ? CTUI_WM_FILES_BY_SIZE
                   : g_table.sort_col == 2 ? CTUI_WM_FILES_BY_TIME
                                           : CTUI_WM_FILES_BY_NAME;
      g_dir.desc = g_table.sort_desc;
      review();
    } else if (what == CTUI_TABLE_ACTIVATE) {
      g_open_row = g_table.selected; /* on the release */
    } else if (what == CTUI_TABLE_MOVED || what == CTUI_TABLE_MENU) {
      preview_update();
    } else if (what == CTUI_TABLE_MARK) {
      marks_from_table();
    }
    return 1;
  }
  if (in(&g_pv_w_, m)) {
    if (press) {
      g_focus = FOCUS_PREVIEW;
    }
    ctui_textview_mouse(&g_text, &g_pv_w_, m); /* the wheel anywhere on it */
    return 1;
  }
  return 0;
}

/* --- drag and drop (dnd.h) --- */

/* the entry at screen cell (x, y) in the table, NULL if none */
static CTUI_WM_FILE *entry_at(int x, int y) {
  if (g_table_w_.w <= 0 || !ctui_widget_contains(&g_table_w_, y, x)) {
    return NULL;
  }
  int i = g_table.scroll + y - g_table_w_.y - g_table.header;
  return i >= 0 && i < g_dir.shown_count ? ctui_wm_files_at(&g_dir, i) : NULL;
}

/* a drop goes into the folder under it (a folder row, a place), else the
 * folder shown; not into a trash, a chooser or what we can't write */
static int dnd_target(int x, int y, char *out, size_t cap, void *ud) {
  (void)ud;
  char trash[PATH_MAX];
  if (g_choose || in_trash() || in_archive() || g_dlg.open) {
    return -1;
  }
  if (g_side_w_.w > 0 && ctui_widget_contains(&g_side_w_, y, x)) {
    int i = g_side.scroll + y - g_side_w_.y;
    if (i < 0 || i >= g_places.count || !g_places.items[i].path[0] ||
        ctui_wm_files_view_trash(g_places.items[i].path, g_trash,
                                 (unsigned)getuid(), trash, sizeof trash)) {
      return -1;
    }
    snprintf(out, cap, "%s", g_places.items[i].path);
  } else if (g_table_w_.w > 0 && ctui_widget_contains(&g_table_w_, y, x)) {
    CTUI_WM_FILE *f = entry_at(x, y);
    char path[PATH_MAX];
    if (f && f->is_dir &&
        ctui_wm_files_join(&g_dir, f->name, path, sizeof path) == 0) {
      snprintf(out, cap, "%s", path);
    } else {
      snprintf(out, cap, "%s", g_dir.path);
    }
  } else {
    return -1;
  }
  return access(out, W_OK) == 0 ? 0 : -1;
}

/* a drag from a row carries that entry, or every marked one when it's
 * marked */
static int dnd_source(int x, int y, char ***paths, void *ud) {
  (void)ud;
  CTUI_WM_FILE *f = g_choose || g_dlg.open ? NULL : entry_at(x, y);
  g_open_row = -1; /* a drag, not a click */
  if (!f) {
    return 0;
  }
  if (f->marked) {
    int n;
    *paths = targets(&n);
    return n;
  }
  char path[PATH_MAX];
  if (in_archive()) { /* a copy taken out */
    char *one[1];
    char member[PATH_MAX];
    arc_member(f->name, member, sizeof member);
    one[0] = member;
    char **out = arc_extract(one, 1);
    if (!out) {
      return 0;
    }
    *paths = out;
    return 1;
  }
  if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0) {
    return 0;
  }
  *paths = calloc(1, sizeof **paths);
  (*paths)[0] = strdup(path);
  return 1;
}

/* dropped files are copied in (the job, as a paste would); what's
 * dropped back into the folder it's in stays */
static void dnd_dropped(char **paths, int n, const char *dir, void *ud) {
  (void)ud;
  char **mine = calloc((size_t)n + 1, sizeof *mine);
  int m = 0;
  for (int i = 0; mine && i < n; i++) {
    char parent[PATH_MAX];
    snprintf(parent, sizeof parent, "%s", paths[i]);
    char *slash = strrchr(parent, '/');
    if (slash) {
      slash[slash == parent ? 1 : 0] = '\0';
    }
    if (strcmp(parent, dir) != 0) {
      mine[m++] = strdup(paths[i]);
    }
  }
  if (!m) {
    status("already here");
    free(mine);
    return;
  }
  job_begin(CTUI_WM_FILES_JOB_COPY, mine, m, dir);
}

static int on_osc(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_OSC_EVENT_DATA *o = ev->event_data;
  return o->code == 72 && ctui_wm_files_dnd_osc(&g_dnd, o->text);
}

/* --- setup --- */

static void places_load(void) {
  const char *cfg = getenv("XDG_CONFIG_HOME");
  char config[PATH_MAX + 16];
  snprintf(config, sizeof config, "%s", cfg && *cfg ? cfg : "");
  if (!config[0]) {
    snprintf(config, sizeof config, "%s/.config", g_home);
  }
  ctui_wm_files_places_load(&g_places, g_home, config, "/proc/self/mounts",
                            g_trash_files[0] ? g_trash_files : NULL);
  for (int i = 0; i < g_places.count; i++) {
    g_place_items[i] = (CTUI_TABS_ITEM){.label = g_places.items[i].label,
                                        .heading = !g_places.items[i].path[0]};
  }
  g_side.count = g_places.count;
}

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-files [--popup] [--config=PATH] [DIRECTORY|FILE]\n"
             "       ctui-files --chooser=open|open-multiple|dir|save|save-files"
             "\n                  [--title=T] [--accept=L] [--name=N] "
             "[--filter=SPEC]... [DIR]\n"
             "A file manager: the directory (default: the current one) as a "
             "table,\na preview of the selection, places on the left; a "
             "FILE opens its folder\nwith it selected. See docs/files.md.\n");
}

int main(int argc, char **argv) {
  if (ctui_wm_appshell_init(&g_sh, "files", &argc, argv) != 0) {
    return 2;
  }
  if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
    usage(stdout);
    return 0;
  }
  /* chooser flags (the supervisor's), then at most one place to start */
  const char *where = NULL, *name = NULL;
  int flags = 1, filter_index = -1;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (flags && !strcmp(a, "--")) {
      flags = 0;
    } else if (flags && !strncmp(a, "--chooser=", 10)) {
      g_choose = ctui_wm_files_choose_mode(a + 10);
      if (!g_choose) {
        usage(stderr);
        return 2;
      }
    } else if (flags && !strncmp(a, "--chooser-id=", 13)) {
      g_choose_id = (unsigned)strtoul(a + 13, NULL, 10);
    } else if (flags && !strncmp(a, "--title=", 8)) {
      g_choose_title = a + 8;
    } else if (flags && !strncmp(a, "--accept=", 9)) {
      g_choose_accept = a + 9;
    } else if (flags && !strncmp(a, "--name=", 7)) {
      name = a + 7;
    } else if (flags && !strncmp(a, "--filter=", 9)) {
      if (g_nfilters < CHOOSER_FILTERS &&
          ctui_wm_files_filter_parse(&g_filters[g_nfilters], a + 9, NULL) ==
              0) {
        g_nfilters++;
      }
    } else if (flags && !strncmp(a, "--filter-index=", 15)) {
      filter_index = atoi(a + 15);
    } else if ((flags && a[0] == '-' && strcmp(a, "-")) || where) {
      usage(stderr);
      return 2;
    } else {
      where = a;
    }
  }
  if (g_choose) {
    g_cur_filter = filter_index >= 0 && filter_index < g_nfilters
                       ? filter_index
                   : g_nfilters ? 0
                                : -1;
    g_dir.keep = keep_file;
    if (name) {
      ctui_entry_set(&g_save_entry, name);
      /* the cursor before the extension, like a rename */
      const char *dot = strrchr(name, '.');
      if (dot && dot != name) {
        g_save_entry.cursor = (size_t)(dot - name);
      }
    }
    if (g_choose == CTUI_WM_FILES_CHOOSE_SAVE) {
      g_focus = FOCUS_NAME;
    }
  }
  const char *home = getenv("HOME");
  snprintf(g_home, sizeof g_home, "%s", home && *home ? home : "/");
  const char *start = where ? where : ".";

  /* a framed popup's stroke is a kitty image: ask for kitty's tier */
  CTUI_GFX_MODE gfx = g_sh.frame ? CTUI_GFX_KITTY : CTUI_GFX_ANSI16;
  /* CTUI_FILES_DEBUG=1: info too (drag and drop's codes, ...) */
  const char *debug = getenv("CTUI_FILES_DEBUG");
  if (ctui_init(debug && *debug && strcmp(debug, "0") ? E_INF | E_WRN | E_ERR
                                                      : E_WRN | E_ERR,
                &gfx) != 0) {
    fprintf(stderr, "ctui-files: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);

  g_table.cell = cell;
  g_table.row_fg = row_fg;
  g_table.style = &g_sh.style;
  g_side.style = &g_sh.style;
  g_text.style = &g_sh.style;
  g_filter.style = &g_sh.style;
  g_dlg.style = &g_sh.style;
  g_name_entry.style = &g_sh.style;
  g_kitty = (ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0;
  const char *cache = getenv("XDG_CACHE_HOME");
  int tn = cache && cache[0] == '/'
               ? snprintf(g_thumbs, sizeof g_thumbs, "%s/thumbnails", cache)
               : snprintf(g_thumbs, sizeof g_thumbs, "%s/.cache/thumbnails",
                          g_home);
  if (tn < 0 || (size_t)tn >= sizeof g_thumbs) {
    g_thumbs[0] = '\0';
  }
  const char *data = getenv("XDG_DATA_HOME");
  int n = data && data[0] == '/'
              ? snprintf(g_trash, sizeof g_trash, "%s/Trash", data)
              : snprintf(g_trash, sizeof g_trash, "%s/.local/share/Trash",
                         g_home);
  if (n < 0 || (size_t)n >= sizeof g_trash) {
    g_trash[0] = '\0'; /* no trash, rather than someone else's */
  }
  if (g_trash[0]) {
    snprintf(g_trash_files, sizeof g_trash_files, "%s/files", g_trash);
  }
  places_load();

  g_header_w = ctui_widget_make(0, 0, 0, 0, NULL, header_render,
                                header_layout);
  g_side_w_ = ctui_widget_make(0, 0, 0, 0, &g_side, side_render, side_layout);
  g_table_w_ = ctui_widget_make(0, 0, 0, 0, &g_table, table_render,
                                table_layout);
  g_pv_w_ = ctui_widget_make(0, 0, 0, 0, NULL, pv_render, pv_layout);
  g_text_w = ctui_widget_make(0, 0, 0, 0, &g_text, text_render, text_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, status_render,
                                status_layout);
  g_rules_w = ctui_widget_make(0, 0, 0, 0, NULL, rules_render, full_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, dlg_render, full_layout);
  g_frame = ctui_border_make(g_sh.style.bg);
  g_frame.stroke_r = g_frame.accent_r = g_sh.frame_rgb[0];
  g_frame.stroke_g = g_frame.accent_g = g_sh.frame_rgb[1];
  g_frame.stroke_b = g_frame.accent_b = g_sh.frame_rgb[2];
  g_frame.rounded = g_sh.frame_rounded;
  g_frame_w = ctui_widget_make(0, 0, 0, 0, &g_frame, frame_render,
                               frame_layout);
  if (g_sh.frame) {
    /* only then: ctui refuses a top-level widget whose gfx mode wasn't
     * negotiated, and a window's ANSI16 isn't kitty's */
    ctui_widget_set_gfx_renderer(&g_frame_w, CTUI_GFX_KITTY, frame_gfx);
  }
  /* the frame first: it sets the inner area the others lay out in */
  CTUI_WIDGET *widgets[] = {&g_frame_w,  &g_header_w, &g_rules_w,
                            &g_side_w_,  &g_table_w_, &g_pv_w_,
                            &g_text_w,   &g_status_w, &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 9, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-files: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_header_w);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w, on_mouse);
  ctui_event_register("input", CTUI_OSC_EVENT, &g_header_w, on_osc);
  /* kitty 0.47+ speaks the drag and drop protocol; others never answer */
  const char *term = getenv("TERM");
  g_dnd = (CTUI_WM_FILES_DND){.target = dnd_target,
                              .source = dnd_source,
                              .dropped = dnd_dropped};
  g_dnd_ok = getenv("KITTY_WINDOW_ID") || (term && !strcmp(term, "xterm-kitty"));
  ctui_wm_files_dnd_enable(&g_dnd, g_dnd_ok);

  g_inotify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (g_inotify >= 0) {
    ctui_io_watch(g_inotify, CTUI_IO_READ, &g_header_w, on_inotify);
  }
  if (g_choose && g_choose_id) {
    static char role[32];
    snprintf(role, sizeof role, "chooser:%u", g_choose_id);
    g_choose_conn = (CTUI_WM_HUBCONN){.role = role,
                                      .widget = &g_status_w,
                                      .on_message = on_choose_message};
    ctui_wm_hubconn_start(&g_choose_conn);
  }
  /* a file: its folder, with it selected ("show in folder") */
  char dir[PATH_MAX], pick[NAME_MAX + 1] = "";
  struct stat st;
  snprintf(dir, sizeof dir, "%s", start);
  if (stat(start, &st) == 0 && !S_ISDIR(st.st_mode) &&
      ctui_wm_files_tidy(start, dir, sizeof dir) == 0) {
    char *slash = strrchr(dir, '/');
    snprintf(pick, sizeof pick, "%s", slash + 1);
    slash[slash == dir ? 1 : 0] = '\0';
  }
  if (go(dir, pick[0] ? pick : NULL) != 0 && go(g_home, NULL) != 0) {
    go("/", NULL);
  }

  ctui_app_run(&g_app, screen, 0);

  ctui_wm_files_dnd_enable(&g_dnd, 0);
  arc_cleanup();
  ctui_wm_zcomp_stop(&g_go.z);
  if (g_go.l_ready) {
    ctui_wm_launcher_free(&g_go.l);
  }
  ctui_wm_files_job_free(&g_job);
  ctui_wm_files_clip_free(&g_clip);
  if (g_thumb_pid > 0) {
    kill(-g_thumb_pid, SIGTERM);
    waitpid(g_thumb_pid, NULL, 0);
  }
  free(g_marks);
  ctui_wm_files_preview_free(&g_pv);
  ctui_textview_free(&g_text);
  ctui_wm_files_free(&g_dir);
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  if (g_inotify >= 0) {
    close(g_inotify);
  }
  for (int i = 0; i < g_nfilters; i++) {
    ctui_wm_files_filter_free(&g_filters[i]);
  }
  /* a chooser without a supervisor: the picks on stdout, a line each */
  for (int i = 0; i < g_npicked; i++) {
    printf("%s\n", g_picked[i]);
  }
  int picked = g_npicked > 0;
  paths_free(g_picked, g_npicked);
  return g_choose && !picked ? 1 : 0;
}
