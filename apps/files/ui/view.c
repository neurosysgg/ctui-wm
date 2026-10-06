/* ctui-files: the directory shown -- going to a folder, following it
 * (inotify), the preview of the selection and its thumbnail */
#define _GNU_SOURCE

#include "files_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define RELOAD_MS 150 /* a burst of changes, read once */

#define PV_PNG_DIRECT (4 << 20) /* a PNG this small shows as it is */
static int g_thumb_fd = -1;
static CTUI_IO_WATCH *g_thumb_watch;
static char g_thumb_failed[PATH_MAX];
static int g_wd = -1;
static CTUI_TIMER *g_reload;

/* --- the directory --- */

void ctui_wm_files_ui_status(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
}

CTUI_WM_FILE *ctui_wm_files_ui_selected(void) {
  return g_dir.shown_count > 0 && g_table.selected < g_dir.shown_count
             ? ctui_wm_files_at(&g_dir, g_table.selected)
             : NULL;
}

static void thumb_start(const char *path, int kind, time_t mtime);

/* a photo's camera line under its info (plugins/pix: the EXIF; loaded the
 * first time a picture is previewed, its metadata reader only -- no
 * threads; without it, nothing) */
static void photo_info(const char *path, const CTUI_WM_FILE *f) {
  static const CTUI_WM_PIX_OPS *pix;
  static int tried;
  if (f->is_dir || ctui_wm_files_thumb_kind(g_pv.type) != 'i') {
    return;
  }
  if (!tried) {
    tried = 1;
    char err[256];
    const CTUI_WM_PLUGIN *p = ctui_wm_plugin_load("pix", NULL, err, sizeof err);
    pix = p && p->pix && p->pix->meta_json ? p->pix : NULL;
    if (!pix) {
      ctui_logf(E_INF, "[CTUI_WM:FILES] - no photo details: %s\n",
                p ? "no pix slot" : err);
    }
  }
  char line[256];
  size_t n = strlen(g_pv.info);
  if (pix && ctui_wm_files_photo_info(pix, path, line, sizeof line) == 0 &&
      n + 1 < sizeof g_pv.info) {
    snprintf(g_pv.info + n, sizeof g_pv.info - n, "\n%s", line);
  }
}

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

/* what the preview takes out of an archive to show: a member this big at
 * most, from an archive this big at most */
#define PREVIEW_ARC_MEMBER (1 << 20)
#define PREVIEW_ARC_MAX (100LL << 20)

/* 1 markdown, 2 HTML (shown formatted), 0 anything else */
static int markup_kind(const char *name, const char *type) {
  const char *dot = strrchr(name, '.');
  if (!strcmp(type, "text/markdown") ||
      (dot && (!strcasecmp(dot, ".md") || !strcasecmp(dot, ".markdown")))) {
    return 1;
  }
  if (!strcmp(type, "text/html") || !strcmp(type, "application/xhtml+xml") ||
      (dot && (!strcasecmp(dot, ".html") || !strcasecmp(dot, ".htm")))) {
    return 2;
  }
  return 0;
}

void ctui_wm_files_ui_preview_update(void) {
  CTUI_WM_FILE *f = ctui_wm_files_ui_selected();
  if (f && !strcmp(g_pv_name, f->name) && g_pv.info[0]) {
    return;
  }
  ctui_wm_files_preview_free(&g_pv);
  ctui_textview_free(&g_text);
  ctui_wm_markup_view_set(&g_md, NULL);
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
    ctui_wm_files_ui_arc_member(f->name, member, sizeof member);
    char *one[] = {member};
    char **out = ctui_wm_files_ui_arc_extract(one, 1);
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
    ctui_wm_files_ui_arc_member(f->name, member, sizeof member);
    CTUI_WM_FILES_DIR in = {.hidden = 1};
    int n =
        ctui_wm_files_arc_dir(&in, g_arc.file, g_arc.e, g_arc.n, member) == 0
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
  if (ctui_wm_files_ui_in_trash() &&
      ctui_wm_files_trash_info(g_view_trash, f->name, from, sizeof from,
                               &deleted) == 0) {
    /* the second line: where it goes back to */
    char first[256];
    snprintf(first, sizeof first, "%.*s", (int)strcspn(g_pv.info, "\n"),
             g_pv.info);
    char *slash = strrchr(from, '/');
    slash[slash == from ? 1 : 0] = '\0';
    size_t hl = strlen(g_home);
    int home =
        hl > 1 && !strncmp(from, g_home, hl) && (from[hl] == '/' || !from[hl]);
    snprintf(g_pv.info, sizeof g_pv.info, "%.100s\nfrom %s%.380s", first,
             home ? "~" : "", home ? from + hl : from);
  }
  photo_info(path, f);
  if (g_kitty && g_thumbs[0]) {
    image_for(path, f);
  }
  if (g_pv.body && !g_img[0]) {
    int kind = markup_kind(f->name, g_pv.type);
    if (kind) {
      ctui_wm_markup_view_set(
          &g_md, kind == 1 ? ctui_wm_markup_md(g_pv.body, g_pv.len)
                           : ctui_wm_markup_html(g_pv.body, g_pv.len));
    }
    if (g_md.doc == NULL) {
      ctui_textview_set(&g_text, g_pv.body, g_pv.len);
    }
  }
}

/* a preview's link followed: a URL as it is, a path from the previewed
 * file's folder (its "#part" dropped) */
void ctui_wm_files_ui_follow_link(const char *url) {
  char target[PATH_MAX];
  if (strchr(url, ':') && strcspn(url, ":") < strcspn(url, "/")) {
    snprintf(target, sizeof target, "%s", url);
  } else if (url[0] == '#') {
    return;
  } else if (url[0] == '/') {
    snprintf(target, sizeof target, "%.*s", (int)strcspn(url, "#?"), url);
  } else {
    const char *slash = strrchr(g_pv_path, '/');
    int dir = slash ? (int)(slash - g_pv_path) : 0;
    snprintf(target, sizeof target, "%.*s/%.*s", dir, g_pv_path,
             (int)strcspn(url, "#?"), url);
  }
  ctui_wm_files_dnd_enable(&g_dnd, 0); /* a program may get the terminal */
  ctui_wm_files_ui_status(
      "%s %s",
      ctui_wm_appshell_open(&g_sh, target) == 0 ? "opened" : "can't open",
      target);
  ctui_wm_files_dnd_enable(&g_dnd, g_dnd_ok);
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
  ctui_wm_files_ui_preview_update();
  return 1;
}

/* makes path's thumbnail in a child; the output (and its end) comes
 * through a pipe the io loop watches */
static void thumb_start(const char *path, int kind, time_t mtime) {
  if (g_thumb_pid > 0) {
    return; /* one at a time: the next ctui_wm_files_ui_preview_update() asks
               again */
  }
  char target[PATH_MAX];
  if (ctui_wm_files_thumb_target(g_thumbs, path, target, sizeof target) != 0) {
    return;
  }
  /* a picture: ctui-files itself in the child (plugins/pix, the command
   * when that can't); the rest: the command */
  char self[PATH_MAX];
  ssize_t sl = readlink("/proc/self/exe", self, sizeof self - 1);
  char **argv = NULL;
  if (kind == 'i' && sl > 0) {
    self[sl] = '\0';
    argv = ctui_wm_files_thumb_argv_self(self, path, mtime, target);
  } else {
    argv = ctui_wm_files_thumb_argv(path, kind, mtime, target);
  }
  if (!argv) {
    return;
  }
  /* its own group: a stuck ffmpeg gets the whole group's kill */
  CTUI_WM_SPAWN s = {.argv = (const char *const *)argv,
                     .out = CTUI_WM_SPAWN_PIPE,
                     .err = CTUI_WM_SPAWN_OUT,
                     .flags = CTUI_WM_SPAWN_GROUP};
  CTUI_WM_PROC p;
  int rc = ctui_wm_spawn(&s, &p);
  if (rc != 0) {
    /* not installed, say: no asking again for this one */
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - thumbnail of %s: can't run %s: %s\n",
              path, argv[0], strerror(errno));
    snprintf(g_thumb_failed, sizeof g_thumb_failed, "%s", path);
  }
  ctui_wm_files_thumb_argv_free(argv);
  if (rc != 0) {
    return;
  }
  g_thumb_pid = p.pid;
  g_thumb_fd = p.out;
  snprintf(g_thumb_for, sizeof g_thumb_for, "%s", path);
  g_thumb_watch = ctui_io_watch(g_thumb_fd, CTUI_IO_READ, &g_pv_w_, on_thumb);
}

void ctui_wm_files_ui_table_sync(void) {
  g_columns[2].title = ctui_wm_files_ui_in_trash() ? "Deleted" : "Modified";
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
void ctui_wm_files_ui_review(void) {
  CTUI_WM_FILE *f = ctui_wm_files_ui_selected();
  char keep[256] = "";
  if (f) {
    snprintf(keep, sizeof keep, "%s", f->name);
  }
  ctui_wm_files_view(&g_dir);
  int at = keep[0] ? ctui_wm_files_find(&g_dir, keep) : -1;
  g_table.selected = at >= 0 ? at : 0;
  ctui_wm_files_ui_table_sync();
  g_pv_name[0] = '\0';
  ctui_wm_files_ui_preview_update();
}

/* the sidebar marks the place we're in, if it's one */
void ctui_wm_files_ui_side_sync(void) {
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
                           IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO |
                               IN_ATTRIB | IN_CLOSE_WRITE | IN_DELETE_SELF |
                               IN_MOVE_SELF);
}

/* showing the trash (its files/): restore instead of paste, the deletion
 * date instead of the modified one */
static int in_trash_path(const char *path, char *trash, size_t cap) {
  return ctui_wm_files_view_trash(path, g_trash, (unsigned)getuid(), trash,
                                  cap);
}

int ctui_wm_files_ui_in_trash(void) { return g_view_trash[0] != '\0'; }

/* reads path; the selection on select (a name) if given and there, else
 * the first row. 0, or -1 (the directory shown stays as it was) */
/* the window title: the folder, like the header shows it */
static void title_sync(void) {
  char title[PATH_MAX + 16];
  size_t hl = strlen(g_home);
  if (ctui_wm_files_ui_in_trash()) {
    snprintf(title, sizeof title, "Trash — Files");
  } else if (hl > 1 && !strncmp(g_dir.path, g_home, hl) &&
             (g_dir.path[hl] == '/' || !g_dir.path[hl])) {
    snprintf(title, sizeof title, "~%s — Files", g_dir.path + hl);
  } else {
    snprintf(title, sizeof title, "%s — Files", g_dir.path);
  }
  ctui_wm_appshell_title(title);
}

int ctui_wm_files_ui_go(const char *path, const char *select) {
  CTUI_WM_FILES_DIR next = {.keep = g_dir.keep,
                            .keep_ctx = g_dir.keep_ctx,
                            .hidden = g_dir.hidden,
                            .sort = g_dir.sort,
                            .desc = g_dir.desc};
  if (ctui_wm_files_load(&next, path) != 0) {
    ctui_wm_files_ui_status("%s: %s", path, strerror(next.error));
    ctui_wm_files_free(&next);
    return -1;
  }
  char trash[PATH_MAX] = "";
  if (in_trash_path(next.path, trash, sizeof trash)) {
    ctui_wm_files_trash_tidy(trash);
    for (int i = 0; i < next.all_count; i++) {
      char from[PATH_MAX];
      time_t deleted;
      if (ctui_wm_files_trash_info(trash, next.all[i].name, from, sizeof from,
                                   &deleted) == 0 &&
          deleted) {
        next.all[i].mtime = deleted;
      }
    }
    ctui_wm_files_view(&next);
  }
  ctui_wm_files_ui_arc_leave();
  ctui_wm_files_ui_show(&next, select, trash);
  return 0;
}

/* next becomes the directory shown (a trash's files/: trash) */
void ctui_wm_files_ui_show(CTUI_WM_FILES_DIR *nextp, const char *select,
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
  ctui_wm_files_ui_table_sync();
  g_pv_name[0] = '\0';
  ctui_wm_files_ui_preview_update();
  if (!same) {
    watch_dir();
    ctui_wm_files_ui_side_sync();
    title_sync();
  }
}

void ctui_wm_files_ui_go_up(void) {
  if (in_archive()) {
    ctui_wm_files_ui_arc_up();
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
  ctui_wm_files_ui_go(parent, child);
}

static int reload_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_reload);
  g_reload = NULL;
  if (in_archive()) {
    return 1; /* a change on disk from before it opened */
  }
  CTUI_WM_FILE *f = ctui_wm_files_ui_selected();
  char keep[256] = "";
  if (f) {
    snprintf(keep, sizeof keep, "%s", f->name);
  }
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", g_dir.path);
  /* gone: the nearest directory above that's still there */
  while (ctui_wm_files_ui_go(path, keep[0] ? keep : NULL) != 0 &&
         strcmp(path, "/")) {
    char *slash = strrchr(path, '/');
    slash[slash == path ? 1 : 0] = '\0';
    keep[0] = '\0';
  }
  return 1;
}

int ctui_wm_files_ui_on_inotify(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
  while (read(g_inotify, buf, sizeof buf) > 0) {
  }
  if (!g_reload) {
    g_reload = ctui_timer_register(RELOAD_MS, self, reload_tick);
  }
  return 0;
}
