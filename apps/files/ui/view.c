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

/* --- the directory --- */

void ctui_wm_files_ui_status(FILES_UI *ui, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->status, sizeof ui->status, fmt, ap);
  va_end(ap);
}

CTUI_WM_FILE *ctui_wm_files_ui_selected(FILES_UI *ui) {
  return ui->dir.shown_count > 0 && ui->table.selected < ui->dir.shown_count
             ? ctui_wm_files_at(&ui->dir, ui->table.selected)
             : NULL;
}

static void thumb_start(FILES_UI *ui, const char *path, int kind, time_t mtime);

/* a photo's camera line under its info (plugins/pix: the EXIF; loaded the
 * first time a picture is previewed, its metadata reader only -- no
 * threads; without it, nothing) */
static void photo_info(FILES_UI *ui, const char *path,
                       const CTUI_WM_FILE *file) {
  if (file->is_dir || ctui_wm_files_thumb_kind(ui->pv.type) != 'i') {
    return;
  }

  if (!ui->pix_tried) {
    ui->pix_tried = 1;
    char err[256];
    const CTUI_WM_PLUGIN *plugin =
        ctui_wm_plugin_load("pix", NULL, err, sizeof err);

    ui->pix =
        plugin && plugin->pix && plugin->pix->meta_json ? plugin->pix : NULL;
    if (!ui->pix) {
      ctui_logf(E_INF, "[CTUI_WM:FILES] - no photo details: %s\n",
                plugin ? "no pix slot" : err);
    }
  }

  char line[256];
  size_t len = strlen(ui->pv.info);

  if (ui->pix &&
      ctui_wm_files_photo_info(ui->pix, path, line, sizeof line) == 0 &&
      len + 1 < sizeof ui->pv.info) {
    snprintf(ui->pv.info + len, sizeof ui->pv.info - len, "\n%s", line);
  }
}

/* a file's own fields under its info (a song's, picture's, video's,
 * note's, document's, font's, torrent's: plugins/meta, loaded the first
 * time one is previewed): 1 if it's a song with a picture inside */
static int meta_info(FILES_UI *ui, const CTUI_WM_FILE *file) {
  int kind = ctui_wm_files_thumb_kind(ui->pv.type);
  const char *dot = strrchr(file->name, '.');
  /* the kinds plugins/meta reads (a font: meta.c says why .otf) */
  int other =
      !strncmp(ui->pv.type, "font/", 5) || (dot && !strcasecmp(dot, ".otf")) ||
      !strcmp(ui->pv.type, "text/markdown") ||
      !strcmp(ui->pv.type, "application/x-bittorrent") ||
      !strcmp(ui->pv.type, "application/epub+zip") ||
      !strncmp(ui->pv.type, "application/vnd.oasis.opendocument.", 35) ||
      !strncmp(ui->pv.type, "application/vnd.openxmlformats", 30);

  if (file->is_dir || in_archive(ui) ||
      (kind != 'a' && kind != 'i' && kind != 'v' && kind != 'p' && !other)) {
    return 0;
  }

  if (!ui->ff.meta) {
    const CTUI_WM_META_OPS *meta = ctui_wm_files_meta();
    if (!meta) {
      return 0;
    }

    ctui_wm_files_fields_init(&ui->ff, meta, ui->dir.path);
    ui->dir.fields = &ui->ff;
  }

  snprintf(ui->ff.root, sizeof ui->ff.root, "%s", ui->dir.path);
  const CTUI_WM_META_REC *rec = ctui_wm_files_fields_read(&ui->ff, file, 0);
  char card[384];
  ctui_wm_files_meta_card(&ui->ff, rec, card, sizeof card);
  size_t len = strlen(ui->pv.info);

  if (card[0] && len + 1 < sizeof ui->pv.info) {
    snprintf(ui->pv.info + len, sizeof ui->pv.info - len, "\n%s", card);
  }

  const CTUI_QUERY_VALUE *cover =
      rec && kind == 'a' ? ctui_wm_files_meta_value(&ui->ff, rec, "cover")
                         : NULL;
  return cover && cover->n;
}

/* its tags, rating and comment (xtags.h) under the rest: "★★★★ · a, b",
 * then the comment */
static void xattr_info(FILES_UI *ui, const char *path) {
  CTUI_WM_FILES_XATTRS x;
  if (in_archive(ui) || !ctui_wm_files_xattrs_read(path, &x)) {
    return;
  }

  char line[CTUI_WM_FILES_TAGS_MAX + 64] = "";
  int stars = ctui_wm_files_stars(x.rating);

  for (int i = 0; i < stars; i++) {
    strcat(line, "\xe2\x98\x85");
  }

  if (x.tags[0]) {
    size_t len = strlen(line);
    snprintf(line + len, sizeof line - len, "%s", len ? " \xc2\xb7 " : "");
    len = strlen(line);

    /* "a,b" as "a, b" */
    for (const char *text = x.tags; *text && len + 3 < sizeof line; text++) {
      line[len++] = *text;
      if (*text == ',') {
        line[len++] = ' ';
      }
    }

    line[len] = '\0';
  }

  size_t text_len = strlen(ui->pv.info);
  if (line[0] && text_len + 1 < sizeof ui->pv.info) {
    snprintf(ui->pv.info + text_len, sizeof ui->pv.info - text_len, "\n%s",
             line);
  }

  text_len = strlen(ui->pv.info);
  if (x.comment[0] && text_len + 1 < sizeof ui->pv.info) {
    snprintf(ui->pv.info + text_len, sizeof ui->pv.info - text_len, "\n%s",
             x.comment);
  }
}

/* the selection's picture: the PNG itself, a cached thumbnail, or one
 * being made */
static void image_for(FILES_UI *ui, const char *path,
                      const CTUI_WM_FILE *file) {
  int kind = ctui_wm_files_thumb_kind(ui->pv.type);
  if (!kind || file->is_dir) {
    return;
  }

  if (!strcmp(ui->pv.type, "image/png") && file->size < PV_PNG_DIRECT) {
    snprintf(ui->img, sizeof ui->img, "%s", path);
  }

  else if (ctui_wm_files_thumb_find(ui->thumbs, path, file->mtime, ui->img,
                                    sizeof ui->img) != 0 &&
           strcmp(path, ui->thumb_failed) != 0) {
    thumb_start(ui, path, kind, file->mtime);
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

void ctui_wm_files_ui_preview_update(FILES_UI *ui) {
  CTUI_WM_FILE *file = ctui_wm_files_ui_selected(ui);
  if (file && !strcmp(ui->pv_name, file->name) && ui->pv.info[0]) {
    return;
  }

  ctui_wm_files_preview_free(&ui->pv);
  ctui_textview_free(&ui->text);
  ctui_wm_markup_view_set(&ui->md, NULL);
  ui->pv = (CTUI_WM_FILES_PREVIEW){0};
  ui->pv_name[0] = '\0';
  ui->pv_path[0] = '\0';
  ui->img[0] = '\0';

  if (!file || !ui->pv_cols) {
    return;
  }

  char path[PATH_MAX];
  if (ctui_wm_files_join(&ui->dir, file->name, path, sizeof path) != 0) {
    return;
  }

  struct stat ast;
  if (in_archive(ui) && !file->is_dir && file->size <= PREVIEW_ARC_MEMBER &&
      stat(ui->arc.file, &ast) == 0 && ast.st_size <= PREVIEW_ARC_MAX) {
    /* small enough to take out for a look (a .tar.gz is read from its
     * start for every one) */
    char member[PATH_MAX];
    ctui_wm_files_ui_arc_member(ui, file->name, member, sizeof member);
    char *one[] = {member};
    char **out = ctui_wm_files_ui_arc_extract(ui, one, 1);

    if (out) {
      snprintf(path, sizeof path, "%s", out[0]);
      free(out[0]);
      free(out);
    }
  }

  snprintf(ui->pv_name, sizeof ui->pv_name, "%s", file->name);
  snprintf(ui->pv_path, sizeof ui->pv_path, "%s", path);

  if (in_archive(ui) && file->is_dir) {
    /* nothing on disk to read: counted from the archive's listing */
    char member[PATH_MAX];
    ctui_wm_files_ui_arc_member(ui, file->name, member, sizeof member);
    CTUI_WM_FILES_DIR in = {.hidden = 1};
    int count = ctui_wm_files_arc_dir(&in, ui->arc.file, ui->arc.e, ui->arc.n,
                                      member) == 0
                    ? in.all_count
                    : 0;

    ctui_wm_files_free(&in);
    snprintf(ui->pv.type, sizeof ui->pv.type, "inode/directory");
    snprintf(ui->pv.info, sizeof ui->pv.info, "folder, %d item%s", count,
             count == 1 ? "" : "s");

    return;
  }

  ctui_wm_files_preview(&ui->pv, path, file, time(NULL));
  char from[PATH_MAX];
  time_t deleted;

  if (ctui_wm_files_ui_in_trash(ui) &&
      ctui_wm_files_trash_info(ui->view_trash, file->name, from, sizeof from,
                               &deleted) == 0) {
    /* the second line: where it goes back to */
    char first[256];
    snprintf(first, sizeof first, "%.*s", (int)strcspn(ui->pv.info, "\n"),
             ui->pv.info);
    char *slash = strrchr(from, '/');
    slash[slash == from ? 1 : 0] = '\0';
    size_t text_len = strlen(ui->home);
    int home = text_len > 1 && !strncmp(from, ui->home, text_len) &&
               (from[text_len] == '/' || !from[text_len]);

    snprintf(ui->pv.info, sizeof ui->pv.info, "%.100s\nfrom %s%.380s", first,
             home ? "~" : "", home ? from + text_len : from);
  }

  photo_info(ui, path, file);
  int cover = meta_info(ui, file);

  xattr_info(ui, path);
  if (ui->kitty && ui->thumbs[0] &&
      (ctui_wm_files_thumb_kind(ui->pv.type) != 'a' || cover)) {
    image_for(ui, path, file);
  }

  if (ui->pv.body && !ui->img[0]) {
    int kind = markup_kind(file->name, ui->pv.type);
    if (kind) {
      ctui_wm_markup_view_set(
          &ui->md, kind == 1 ? cmarkup_md(ui->pv.body, ui->pv.len)
                             : cmarkup_html(ui->pv.body, ui->pv.len));
    }

    if (ui->md.doc == NULL) {
      ctui_textview_set(&ui->text, ui->pv.body, ui->pv.len);
    }
  }
}

/* a preview's link followed: a URL as it is, a path from the previewed
 * file's folder (its "#part" dropped) */
void ctui_wm_files_ui_follow_link(FILES_UI *ui, const char *url) {
  char target[PATH_MAX];
  if (strchr(url, ':') && strcspn(url, ":") < strcspn(url, "/")) {
    snprintf(target, sizeof target, "%s", url);
  }

  else if (url[0] == '#') {
    return;
  }

  else if (url[0] == '/') {
    snprintf(target, sizeof target, "%.*s", (int)strcspn(url, "#?"), url);
  }

  else {
    const char *slash = strrchr(ui->pv_path, '/');
    int dir = slash ? (int)(slash - ui->pv_path) : 0;

    snprintf(target, sizeof target, "%.*s/%.*s", dir, ui->pv_path,
             (int)strcspn(url, "#?"), url);
  }

  ctui_wm_files_dnd_enable(&ui->dnd, 0); /* a program may get the terminal */
  ctui_wm_files_ui_status(
      ui, "%s %s",
      ctui_wm_appshell_open(&ui->sh, target) == 0 ? "opened" : "can't open",
      target);
  ctui_wm_files_dnd_enable(&ui->dnd, ui->dnd_ok);
}

/* --- thumbnails --- */

static int on_thumb(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FILES_UI *ui = self->widget_data;
  (void)event;
  char buf[256];

  if (read(ui->thumb_fd, buf, sizeof buf) > 0) {
    return 0; /* its output: not ours to show */
  }

  ctui_io_unwatch(ui->thumb_watch);
  ui->thumb_watch = NULL;
  close(ui->thumb_fd);
  ui->thumb_fd = -1;
  int st = -1;

  while (waitpid(ui->thumb_pid, &st, 0) < 0 && errno == EINTR) {
  }

  ui->thumb_pid = 0;
  int ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;

  ctui_logf(ok ? E_INF : E_WRN, "[CTUI_WM:FILES] - thumbnail of %s: %s\n",
            ui->thumb_for, ok ? "made" : "failed");
  if (!ok) {
    snprintf(ui->thumb_failed, sizeof ui->thumb_failed, "%s", ui->thumb_for);
  }

  /* shown if it's still selected; else the selection's own, if needed */
  ui->pv_name[0] = '\0';
  ctui_wm_files_ui_preview_update(ui);
  return 1;
}

/* makes path's thumbnail in a child; the output (and its end) comes
 * through a pipe the io loop watches */
static void thumb_start(FILES_UI *ui, const char *path, int kind,
                        time_t mtime) {
  if (ui->thumb_pid > 0) {
    return; /* one at a time: the next ctui_wm_files_ui_preview_update() asks
               again */
  }

  char target[PATH_MAX];
  if (ctui_wm_files_thumb_target(ui->thumbs, path, target, sizeof target) !=
      0) {
    return;
  }

  /* a picture: ctui-files itself in the child (plugins/pix, the command
   * when that can't); the rest: the command */
  char self[PATH_MAX];
  ssize_t got = readlink("/proc/self/exe", self, sizeof self - 1);
  char **argv = NULL;

  if ((kind == 'i' || kind == 'a') && got > 0) {
    self[got] = '\0';
    argv = ctui_wm_files_thumb_argv_self(self, path, mtime, target);
  }

  else {
    argv = ctui_wm_files_thumb_argv(path, kind, mtime, target);
  }

  if (!argv) {
    return;
  }

  /* its own group: a stuck ffmpeg gets the whole group's kill */
  CTUI_WM_SPAWN spawn = {.argv = (const char *const *)argv,
                         .out = CTUI_WM_SPAWN_PIPE,
                         .err = CTUI_WM_SPAWN_OUT,
                         .flags = CTUI_WM_SPAWN_GROUP};
  CTUI_WM_PROC proc;
  int rc = ctui_wm_spawn(&spawn, &proc);

  if (rc != 0) {
    /* not installed, say: no asking again for this one */
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - thumbnail of %s: can't run %s: %s\n",
              path, argv[0], strerror(errno));
    snprintf(ui->thumb_failed, sizeof ui->thumb_failed, "%s", path);
  }

  ctui_wm_files_thumb_argv_free(argv);
  if (rc != 0) {
    return;
  }

  ui->thumb_pid = proc.pid;
  ui->thumb_fd = proc.out;
  snprintf(ui->thumb_for, sizeof ui->thumb_for, "%s", path);
  ui->thumb_watch =
      ctui_io_watch(ui->thumb_fd, CTUI_IO_READ, &ui->pv_w, on_thumb);
}

void ctui_wm_files_ui_table_sync(FILES_UI *ui) {
  ui->columns[2].title = ctui_wm_files_ui_in_trash(ui) ? "Deleted" : "Modified";
  int has_results = ui->dir.results;

  ui->table.columns = has_results ? ui->rcolumns : ui->columns;
  ui->table.column_count = has_results ? 4 + ui->srch.ncols : 3;
  free(ui->marks);
  ui->marks = calloc((size_t)ui->dir.shown_count + 1, 1);

  for (int i = 0; ui->marks && i < ui->dir.shown_count; i++) {
    ui->marks[i] = (unsigned char)ctui_wm_files_at(&ui->dir, i)->marked;
  }

  ui->table.marks = ui->marks;
  ui->table.count = ui->dir.shown_count;
  ui->table.sort_col = ui->dir.sort == CTUI_WM_FILES_BY_FOLDER ? 1
                       : ui->dir.sort == CTUI_WM_FILES_BY_SIZE ? 1 + has_results
                       : ui->dir.sort == CTUI_WM_FILES_BY_TIME ? 2 + has_results
                                                               : 0;
  ui->table.sort_desc = ui->dir.desc;
  ctui_table_select(&ui->table, ui->table.selected);
}

/* the view again (filter, hidden, sort changed), the selection kept on
 * the same name where it's still shown */
void ctui_wm_files_ui_review(FILES_UI *ui) {
  CTUI_WM_FILE *file = ctui_wm_files_ui_selected(ui);
  char keep[PATH_MAX] = "";

  if (file) {
    snprintf(keep, sizeof keep, "%s", file->name);
  }

  ctui_wm_files_view(&ui->dir);
  int at = keep[0] ? ctui_wm_files_find(&ui->dir, keep) : -1;

  ui->table.selected = at >= 0 ? at : 0;
  ctui_wm_files_ui_table_sync(ui);
  ui->pv_name[0] = '\0';
  ctui_wm_files_ui_preview_update(ui);
}

void ctui_wm_files_ui_places_items(FILES_UI *ui) {
  for (int i = 0; i < ui->places.count; i++) {
    ui->place_items[i] =
        (CTUI_TABS_ITEM){.label = ui->places.items[i].label,
                         .heading = !ui->places.items[i].path[0]};
  }

  ui->side.count = ui->places.count;
  if (ui->side.selected >= ui->side.count) {
    ui->side.selected = ui->side.count - 1;
  }
}

/* the sidebar marks the place we're in, if it's one: a folder, or the
 * saved search the results are */
void ctui_wm_files_ui_side_sync(FILES_UI *ui) {
  int shown = ctui_wm_files_ui_saved_shown(ui);
  for (int i = 0; i < ui->places.count; i++) {
    const CTUI_WM_FILES_PLACE *item = &ui->places.items[i];
    if (shown >= 0 ? item->search == shown + 1
                   : item->path[0] && !item->search &&
                         !strcmp(item->path, ui->dir.path)) {
      ui->side.selected = i;
      return;
    }
  }
}

static void watch_dir(FILES_UI *ui) {
  if (ui->inotify < 0) {
    return;
  }

  if (ui->wd >= 0) {
    inotify_rm_watch(ui->inotify, ui->wd);
    ui->wd = -1;
  }

  if (in_archive(ui)) {
    return; /* nothing on disk to follow */
  }

  ui->wd = inotify_add_watch(ui->inotify, ui->dir.path,
                             IN_CREATE | IN_DELETE | IN_MOVED_FROM |
                                 IN_MOVED_TO | IN_ATTRIB | IN_CLOSE_WRITE |
                                 IN_DELETE_SELF | IN_MOVE_SELF);
}

/* showing the trash (its files/): restore instead of paste, the deletion
 * date instead of the modified one */
static int in_trash_path(FILES_UI *ui, const char *path, char *trash,
                         size_t cap) {
  return ctui_wm_files_view_trash(path, ui->trash, (unsigned)getuid(), trash,
                                  cap);
}

int ctui_wm_files_ui_in_trash(FILES_UI *ui) {
  return ui->view_trash[0] != '\0';
}

/* reads path; the selection on select (a name) if given and there, else
 * the first row. 0, or -1 (the directory shown stays as it was) */
/* the window title: the folder, like the header shows it */
static void title_sync(FILES_UI *ui) {
  char title[PATH_MAX + 16];
  size_t len = strlen(ui->home);

  if (ctui_wm_files_ui_in_trash(ui)) {
    snprintf(title, sizeof title, "Trash — Files");
  }

  else if (len > 1 && !strncmp(ui->dir.path, ui->home, len) &&
           (ui->dir.path[len] == '/' || !ui->dir.path[len])) {
    snprintf(title, sizeof title, "~%s — Files", ui->dir.path + len);
  }

  else {
    snprintf(title, sizeof title, "%s — Files", ui->dir.path);
  }

  ctui_wm_appshell_title(title);
}

int ctui_wm_files_ui_go(FILES_UI *ui, const char *path, const char *select) {
  CTUI_WM_FILES_DIR next = {.keep = ui->dir.keep,
                            .keep_ctx = ui->dir.keep_ctx,
                            .fields = ui->ff.meta ? &ui->ff : NULL,
                            .hidden = ui->dir.hidden,
                            .sort = ui->dir.sort,
                            .desc = ui->dir.desc};
  if (ctui_wm_files_load(&next, path) != 0) {
    ctui_wm_files_ui_status(ui, "%s: %s", path, strerror(next.error));
    ctui_wm_files_free(&next);
    return -1;
  }

  char trash[PATH_MAX] = "";
  if (in_trash_path(ui, next.path, trash, sizeof trash)) {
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

  ctui_wm_files_ui_arc_leave(ui);
  ctui_wm_files_ui_show(ui, &next, select, trash);
  return 0;
}

/* next becomes the directory shown (a trash's files/: trash) */
void ctui_wm_files_ui_show(FILES_UI *ui, CTUI_WM_FILES_DIR *nextp,
                           const char *select, const char *trash) {
  ctui_wm_files_ui_search_drop(ui);
  CTUI_WM_FILES_DIR next = *nextp;
  int same = strcmp(next.path, ui->dir.path) == 0;

  if (same) {
    /* a reload keeps the filter and the marks */
    memcpy(next.filter, ui->dir.filter, sizeof next.filter);
    ctui_wm_files_marks_carry(&next, &ui->dir);
    ctui_wm_files_view(&next);
  }

  ctui_wm_files_free(&ui->dir);
  ui->dir = next;
  snprintf(ui->view_trash, sizeof ui->view_trash, "%s", trash);
  int at = select ? ctui_wm_files_find(&ui->dir, select) : -1;

  if (!same) {
    ui->table.scroll = 0;
    ui->status[0] = '\0';
  }

  ui->table.selected = at >= 0 ? at : same ? ui->table.selected : 0;
  ctui_wm_files_ui_table_sync(ui);
  ui->pv_name[0] = '\0';
  ctui_wm_files_ui_preview_update(ui);

  if (!same) {
    watch_dir(ui);
    ctui_wm_files_ui_side_sync(ui);
    title_sync(ui);
  }
}

void ctui_wm_files_ui_go_up(FILES_UI *ui) {
  if (ui->srch.active) {
    ctui_wm_files_ui_search_back(ui);
    return;
  }

  if (in_archive(ui)) {
    ctui_wm_files_ui_arc_up(ui);
    return;
  }

  if (!strcmp(ui->dir.path, "/")) {
    return;
  }

  char parent[PATH_MAX];
  char child[256];
  const char *slash = strrchr(ui->dir.path, '/');

  snprintf(child, sizeof child, "%s", slash + 1);
  snprintf(parent, sizeof parent, "%.*s",
           (int)(slash == ui->dir.path ? 1 : slash - ui->dir.path),
           ui->dir.path);
  ui->dir.filter[0] = '\0';
  ctui_wm_files_ui_go(ui, parent, child);
}

static int reload_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FILES_UI *ui = self->widget_data;
  (void)event;
  ctui_timer_cancel(ui->reload);
  ui->reload = NULL;

  if (in_archive(ui) || ui->srch.active) {
    return 1; /* from before it opened; results don't follow (ctrl+r) */
  }

  CTUI_WM_FILE *file = ctui_wm_files_ui_selected(ui);
  char keep[256] = "";

  if (file) {
    snprintf(keep, sizeof keep, "%s", file->name);
  }

  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", ui->dir.path);

  /* gone: the nearest directory above that's still there */
  while (ctui_wm_files_ui_go(ui, path, keep[0] ? keep : NULL) != 0 &&
         strcmp(path, "/")) {
    char *slash = strrchr(path, '/');
    slash[slash == path ? 1 : 0] = '\0';
    keep[0] = '\0';
  }

  return 1;
}

int ctui_wm_files_ui_on_inotify(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FILES_UI *ui = self->widget_data;
  (void)event;
  char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));

  while (read(ui->inotify, buf, sizeof buf) > 0) {
  }

  if (!ui->reload) {
    ui->reload = ctui_timer_register(RELOAD_MS, self, reload_tick);
  }

  return 0;
}
