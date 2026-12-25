/* ctui-files: a file manager in the terminal (phase 12, step 3). A
 * places sidebar, the directory as a table, a preview of the selection,
 * a status line; opening through the app shell (app/appshell.h); marks,
 * the clipboard, new folders, renames, and copy/move/trash/delete as a
 * job in a child (ops.h) with a progress box. See docs/files.md.
 *
 * The screen is split over ui/ (files_internal.h: the state they share,
 * defined here); main() sets it up. */
#define _GNU_SOURCE

#include "files_internal.h"

#include "xdg/mime.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* --- setup --- */

static void places_load(FILES_UI *ui) {
  const char *cfg = getenv("XDG_CONFIG_HOME");
  char config[PATH_MAX + 16];

  snprintf(config, sizeof config, "%s", cfg && *cfg ? cfg : "");
  if (!config[0]) {
    snprintf(config, sizeof config, "%s/.config", ui->home);
  }

  ctui_wm_files_places_load(&ui->places, ui->home, config, "/proc/self/mounts",
                            ui->trash_files[0] ? ui->trash_files : NULL);
  if (ctui_wm_files_saved_path(ui->saved_path, sizeof ui->saved_path) == 0) {
    ctui_wm_files_saved_load(&ui->saved, ui->saved_path);
  }

  ctui_wm_files_places_searches(&ui->places, &ui->saved);
  ctui_wm_files_ui_places_items(ui);
}

static void usage(FILE *file) {
  fprintf(file,
          "usage: ctui-files [--popup] [--config=PATH] [DIRECTORY|FILE]\n"
          "       ctui-files --chooser=open|open-multiple|dir|save|save-files"
          "\n                  [--title=T] [--accept=L] [--name=N] "
          "[--filter=SPEC]... [--chooser-out=FILE] [DIR]\n"
          "       ctui-files --search [OPTIONS] QUERY [DIR...]  (--search "
          "--help)\n"
          "       ctui-files --fields\n"
          "       ctui-files --meta FILE...\n"
          "       ctui-files --index-rebuild [DIR...]  (--help)\n"
          "       ctui-files --index-info\n"
          "A file manager: the directory (default: the current one) as a "
          "table,\na preview of the selection, places on the left; a "
          "FILE opens its folder\nwith it selected. See docs/files.md.\n");
}

/* a song's thumbnail: the picture inside it (plugins/meta) through pix.
 * 0 made, 1 failed, -1 not a song */
static int cover_child(const char *path, time_t mtime, const char *target) {
  char mime[256];
  const char *slash = strrchr(path, '/');

  if (ctui_wm_mime_type_of_name(slash ? slash + 1 : path, mime, sizeof mime) !=
          0 ||
      ctui_wm_files_thumb_kind(mime) != 'a') {
    return -1;
  }

  static CTUI_WM_FILES_FIELDS fields;
  ctui_wm_files_fields_init(&fields, ctui_wm_files_meta(), "");

  CTUI_WM_FILE file = {.name = (char *)path};
  const CTUI_WM_META_REC *rec =
      ctui_wm_files_fields_read(&fields, &file, CTUI_WM_META_COVER);
  char err[512] = "no picture inside";
  const CTUI_WM_PLUGIN *plugin =
      rec && rec->cover ? ctui_wm_plugin_load("pix", NULL, err, sizeof err)
                        : NULL;
  int rc = plugin && plugin->pix &&
                   ctui_wm_files_thumb_make_data(plugin->pix, rec->cover,
                                                 rec->cover_len, path, mtime,
                                                 target, err, sizeof err) == 0
               ? 0
               : 1;

  if (rc) {
    fprintf(stderr, "ctui-files: %s: %s\n", path, err);
  }

  ctui_wm_files_fields_fini(&fields);
  return rc;
}

/* `ctui-files --thumb PATH TARGET MTIME`: a picture's thumbnail, in the
 * child view.c starts (no screen): through plugins/pix (ctui-rs's Rust
 * codecs: faster, embedded previews, RAW and JPEG XL), else the command
 * (magick) as before -- pix not built, or a picture it can't read */
static int thumb_child(char **argv) {
  time_t mtime = (time_t)strtoll(argv[4], NULL, 10);
  char err[512] = "";
  int cover = cover_child(argv[2], mtime, argv[3]);

  if (cover >= 0) {
    return cover;
  }

  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load("pix", NULL, err, sizeof err);
  if (plugin && plugin->pix && plugin->pix->thumb && plugin->pix->png &&
      ctui_wm_files_thumb_make(plugin->pix, argv[2], mtime, argv[3], err,
                               sizeof err) == 0) {
    return 0;
  }

  fprintf(stderr, "ctui-files: thumbnail through pix: %s; the command then\n",
          plugin && !plugin->pix ? "no pix slot" : err);
  char **cmd = ctui_wm_files_thumb_argv(argv[2], 'i', mtime, argv[3]);

  if (cmd) {
    execvp(cmd[0], cmd);
  }

  return 1;
}

/* the state's starting values: what isn't zero, and what points into it */
static void ui_init(FILES_UI *ui) {
  ui->side = (CTUI_TABS){.items = ui->place_items, .vertical = 1};
  ui->columns[0] = (CTUI_TABLE_COLUMN){.title = "Name"};
  ui->columns[1] =
      (CTUI_TABLE_COLUMN){.title = "Size", .width = 7, .align_right = 1};
  ui->columns[2] = (CTUI_TABLE_COLUMN){.title = "Modified", .width = 12};
  ui->rcolumns[0] = (CTUI_TABLE_COLUMN){.title = "Name"};
  ui->rcolumns[1] = (CTUI_TABLE_COLUMN){.title = "Folder"};
  ui->rcolumns[2] = ui->columns[1];
  ui->rcolumns[3] = ui->columns[2];
  ui->srch.entry = (CTUI_ENTRY){.buf = ui->srch.query,
                                .cap = sizeof ui->srch.query,
                                .placeholder = "search: words, ext:flac, "
                                               "size>10M, age<7d, ..."};
  ui->srch.fd = -1;
  ui->table = (CTUI_TABLE){.columns = ui->columns,
                           .column_count = 3,
                           .header = 1,
                           .sort_col = 0,
                           .ctx = ui};
  ui->text = (CTUI_TEXTVIEW){.wrap = 1};
  ui->md = (CTUI_WM_MARKUP_VIEW){.sel = -1};
  ui->filter = (CTUI_ENTRY){.buf = ui->dir.filter,
                            .cap = sizeof ui->dir.filter,
                            .placeholder = "filter"};
  ui->focus = FOCUS_TABLE;
  ui->inotify = -1;
  ui->wd = -1;
  ui->thumb_fd = -1;
  ui->open_row = -1;
  ui->dlg = (CTUI_DIALOG){.progress = -1};
  ui->name_entry = (CTUI_ENTRY){.buf = ui->name, .cap = sizeof ui->name};
  ui->job = (CTUI_WM_FILES_JOB){.from_child = -1, .to_child = -1};
  ui->cur_filter = -1;
  ui->save_entry = (CTUI_ENTRY){
      .buf = ui->save_name, .cap = sizeof ui->save_name, .placeholder = "name"};
  ui->choose_conn = (CTUI_WM_HUBCONN){.fd = -1}; /* unstarted */
  ui->accept_x = ui->cancel_x = -1;
  ui->tab_count = 1;
  ui->go = (CTUI_WM_FILES_UI_GO){.z = {.fd = -1}};
  ui->ic.watch_fd = -1;
  ui->forget = -1;
}

/* work the loop doesn't see: a search's child walking, a job copying, a
 * thumbnail being made (ui/busy) */
static int files_busy(void *user) {
  const FILES_UI *ui = user;
  return ui->srch.running || ui->job_watch != NULL || ui->thumb_pid > 0;
}

/* the table's cursor written from outside (ui/w/files/selected): what a
 * move by key does after it */
static int files_picked(void *obj, void *user) {
  (void)obj;
  ctui_wm_files_ui_preview_update(user);
  return 0;
}

int main(int argc, char **argv) {
  static FILES_UI state;
  FILES_UI *ui = &state;

  ui_init(ui);
  if (argc == 5 && !strcmp(argv[1], "--thumb")) {
    return thumb_child(argv);
  }

  /* the search as a command: no terminal, nothing of the screen */
  if (argc > 1 && !strcmp(argv[1], "--search")) {
    return ctui_wm_files_search_main(argc - 1, argv + 1, stdout, stderr);
  }

  if (argc > 1 && !strcmp(argv[1], "--meta")) {
    return ctui_wm_files_meta_main(argc - 1, argv + 1, stdout, stderr);
  }

  if (argc == 2 && !strcmp(argv[1], "--fields")) {
    return ctui_wm_files_fields_main(stdout, stderr);
  }

  if (argc > 1 && !strcmp(argv[1], "--index-rebuild")) {
    return ctui_wm_files_index_rebuild_main(argc - 1, argv + 1, stdout, stderr);
  }

  if (argc == 2 && !strcmp(argv[1], "--index-info")) {
    return ctui_wm_files_index_info_main(stdout, stderr);
  }

  if (ctui_wm_appshell_init(&ui->sh, "files", &argc, argv) != 0) {
    return 2;
  }

  if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
    usage(stdout);
    return 0;
  }

  /* chooser flags (the supervisor's), then at most one place to start */
  const char *where = NULL;
  const char *name = NULL;
  const char *out = NULL;
  int flags = 1;
  int filter_index = -1;

  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (flags && !strcmp(arg, "--")) {
      flags = 0;
    }

    else if (flags && !strncmp(arg, "--chooser=", 10)) {
      ui->choose = ctui_wm_files_choose_mode(arg + 10);
      if (!ui->choose) {
        usage(stderr);
        return 2;
      }
    }

    else if (flags && !strncmp(arg, "--chooser-id=", 13)) {
      ui->choose_id = (unsigned)strtoul(arg + 13, NULL, 10);
    }

    else if (flags && !strncmp(arg, "--chooser-out=", 14)) {
      out = arg + 14;
    }

    else if (flags && !strncmp(arg, "--title=", 8)) {
      ui->choose_title = arg + 8;
    }

    else if (flags && !strncmp(arg, "--accept=", 9)) {
      ui->choose_accept = arg + 9;
    }

    else if (flags && !strncmp(arg, "--name=", 7)) {
      name = arg + 7;
    }

    else if (flags && !strncmp(arg, "--filter=", 9)) {
      if (ui->nfilters < CHOOSER_FILTERS &&
          ctui_wm_files_filter_parse(&ui->filters[ui->nfilters], arg + 9,
                                     NULL) == 0) {
        ui->nfilters++;
      }
    }

    else if (flags && !strncmp(arg, "--filter-index=", 15)) {
      filter_index = atoi(arg + 15);
    }

    else if ((flags && arg[0] == '-' && strcmp(arg, "-")) || where) {
      usage(stderr);
      return 2;
    }

    else {
      where = arg;
    }
  }

  if (ui->choose) {
    ui->cur_filter = filter_index >= 0 && filter_index < ui->nfilters
                         ? filter_index
                     : ui->nfilters ? 0
                                    : -1;
    ui->dir.keep = ctui_wm_files_ui_keep_file;
    ui->dir.keep_ctx = ui;

    if (name) {
      ctui_entry_set(&ui->save_entry, name);
      /* the cursor before the extension, like a rename */
      const char *dot = strrchr(name, '.');

      if (dot && dot != name) {
        ui->save_entry.cursor = (size_t)(dot - name);
      }
    }

    if (ui->choose == CTUI_WM_FILES_CHOOSE_SAVE) {
      ui->focus = FOCUS_NAME;
    }
  }

  const char *home = getenv("HOME");
  snprintf(ui->home, sizeof ui->home, "%s", home && *home ? home : "/");
  const char *start = where ? where : ".";

  /* a framed popup's stroke is a kitty image: ask for kitty's tier */
  CTUI_GFX_MODE mode = ui->sh.frame ? CTUI_GFX_KITTY : CTUI_GFX_ANSI16;
  /* CTUI_FILES_DEBUG=1: info too (drag and drop's codes, ...) */
  const char *debug = getenv("CTUI_FILES_DEBUG");
  int rows;
  int cols;

  /* a ctui-term pane's link when there's one, else the terminal */
  if (ctui_wm_appshell_start(&ui->sh,
                             debug && *debug && strcmp(debug, "0")
                                 ? E_INF | E_WRN | E_ERR
                                 : E_WRN | E_ERR,
                             &mode, &rows, &cols) != 0) {
    fprintf(stderr, "ctui-files: can't set up the terminal\n");
    return 1;
  }

  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);

  ui->table.style = &ui->sh.style;
  ui->side.style = &ui->sh.style;
  ui->text.style = &ui->sh.style;
  ui->md.style = &ui->sh.style;
  ui->filter.style = &ui->sh.style;
  ui->dlg.style = &ui->sh.style;
  ui->name_entry.style = &ui->sh.style;
  ui->kitty = (ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0;
  const char *cache = getenv("XDG_CACHE_HOME");
  int written =
      cache && cache[0] == '/'
          ? snprintf(ui->thumbs, sizeof ui->thumbs, "%s/thumbnails", cache)
          : snprintf(ui->thumbs, sizeof ui->thumbs, "%s/.cache/thumbnails",
                     ui->home);

  if (written < 0 || (size_t)written >= sizeof ui->thumbs) {
    ui->thumbs[0] = '\0';
  }

  const char *data = getenv("XDG_DATA_HOME");
  int count = data && data[0] == '/'
                  ? snprintf(ui->trash, sizeof ui->trash, "%s/Trash", data)
                  : snprintf(ui->trash, sizeof ui->trash,
                             "%s/.local/share/Trash", ui->home);

  if (count < 0 || (size_t)count >= sizeof ui->trash) {
    ui->trash[0] = '\0'; /* no trash, rather than someone else's */
  }

  if (ui->trash[0]) {
    snprintf(ui->trash_files, sizeof ui->trash_files, "%s/files", ui->trash);
  }

  places_load(ui);

  ctui_wm_files_ui_widgets_make(ui);
  /* the frame first: it sets the inner area the others lay out in */
  CTUI_WIDGET *widgets[] = {&ui->frame_w, &ui->header_w, &ui->rules_w,
                            &ui->side_w,  &ui->table_w,  &ui->pv_w,
                            &ui->text_w,  &ui->status_w, &ui->dlg_w};

  if (ctui_app_init(&ui->app, widgets, 9, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-files: can't set up the app\n");
    return 1;
  }

  ctui_wm_appshell_setup(&ui->sh, &ui->app, &ui->header_w);
  /* the selectors a test reads (node/ui.h; nothing without ui/) */
  ctui_ui_name(ui->sh.ui, &ui->table, "files", CTUI_UI_RDWR, files_picked, ui);
  ctui_ui_name(ui->sh.ui, &ui->side, "places", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->filter, "filter", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_busy(ui->sh.ui, files_busy, ui);
  ctui_wm_files_ui_input_setup(ui);
  ctui_wm_files_ui_icons_setup(ui);

  /* an index grown stale is rebuilt now, beside us (never from a search:
   * notes/files-search.md "The risks, settled") */
  ctui_wm_files_ui_index_rebuild(ui, 0);
  ui->inotify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);

  if (ui->inotify >= 0) {
    ctui_io_watch(ui->inotify, CTUI_IO_READ, &ui->header_w,
                  ctui_wm_files_ui_on_inotify);
  }

  if (ui->choose && ui->choose_id) {
    snprintf(ui->choose_role, sizeof ui->choose_role, "chooser:%u",
             ui->choose_id);
    ui->choose_conn =
        (CTUI_WM_HUBCONN){.role = ui->choose_role,
                          .widget = &ui->status_w,
                          .userdata = ui,
                          .on_message = ctui_wm_files_ui_on_choose_message};
    ctui_wm_hubconn_start(&ui->choose_conn);
  }

  /* a file: its folder, with it selected ("show in folder") */
  char dir[PATH_MAX];
  char pick[NAME_MAX + 1] = "";
  struct stat file_info;

  snprintf(dir, sizeof dir, "%s", start);
  if (stat(start, &file_info) == 0 && !S_ISDIR(file_info.st_mode) &&
      ctui_wm_files_tidy(start, dir, sizeof dir) == 0) {
    char *slash = strrchr(dir, '/');
    snprintf(pick, sizeof pick, "%s", slash + 1);
    slash[slash == dir ? 1 : 0] = '\0';
  }

  if (ctui_wm_files_ui_go(ui, dir, pick[0] ? pick : NULL) != 0 &&
      ctui_wm_files_ui_go(ui, ui->home, NULL) != 0) {
    ctui_wm_files_ui_go(ui, "/", NULL);
  }

  ctui_wm_appshell_attach(&ui->sh, screen);
  ctui_app_run(&ui->app, screen, 0);

  ctui_wm_appshell_done(&ui->sh);

  ctui_wm_files_dnd_enable(&ui->dnd, 0);
  ctui_wm_files_ui_search_free(ui);
  ctui_wm_files_ui_arc_cleanup(ui);
  ctui_wm_zcomp_stop(&ui->go.z);

  if (ui->go.l_ready) {
    ctui_wm_launcher_free(&ui->go.l);
  }

  ctui_wm_files_job_free(&ui->job);
  ctui_wm_files_clip_free(&ui->clip);

  if (ui->thumb_pid > 0) {
    kill(-ui->thumb_pid, SIGTERM);
    waitpid(ui->thumb_pid, NULL, 0);
  }

  free(ui->marks);
  ctui_wm_files_preview_free(&ui->pv);
  ctui_textview_free(&ui->text);
  ctui_wm_markup_view_free(&ui->md);
  ctui_wm_files_ui_icons_free(ui);
  ctui_wm_files_free(&ui->dir);
  ctui_app_free(&ui->app);
  ctui_wm_appshell_stop(&ui->sh); /* the link gives the screen its sink back */
  ctui_screen_free(screen);
  ctui_shutdown();

  if (ui->inotify >= 0) {
    close(ui->inotify);
  }

  for (int i = 0; i < ui->nfilters; i++) {
    ctui_wm_files_filter_free(&ui->filters[i]);
  }

  /* a chooser without a supervisor: the picks on stdout, a line each, or
   * into --chooser-out's file (an app running us in its terminal, whose
   * stdout is that terminal: ctui_wm_appshell_choose()) */
  FILE *picks = out ? fopen(out, "we") : stdout;
  for (int i = 0; picks && i < ui->npicked; i++) {
    fprintf(picks, "%s\n", ui->picked[i]);
  }

  if (picks && picks != stdout) {
    fclose(picks);
  }

  int picked = ui->npicked > 0;
  ctui_wm_files_ui_paths_free(ui->picked, ui->npicked);
  return ui->choose && !picked ? 1 : 0;
}
