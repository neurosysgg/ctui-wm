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

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
CTUI_WM_APPSHELL g_sh;
CTUI_APP g_files_app;
CTUI_WM_FILES_DIR g_dir;
CTUI_WM_FILES_PLACES g_places;
static CTUI_TABS_ITEM g_place_items[CTUI_WM_FILES_PLACES_MAX];
CTUI_TABS g_side = {.items = g_place_items, .vertical = 1};
CTUI_TABLE_COLUMN g_columns[] = {
    {.title = "Name"},
    {.title = "Size", .width = 7, .align_right = 1},
    {.title = "Modified", .width = 12},
};
CTUI_TABLE g_table = {
    .columns = g_columns, .column_count = 3, .header = 1, .sort_col = 0};
CTUI_TEXTVIEW g_text = {.wrap = 1};
CTUI_WM_MARKUP_VIEW g_md = {.sel = -1};
CTUI_WM_FILES_PREVIEW g_pv;
char g_pv_name[256];

int g_kitty;
char g_thumbs[PATH_MAX];
char g_pv_path[PATH_MAX];
char g_img[PATH_MAX];
pid_t g_thumb_pid;
char g_thumb_for[PATH_MAX];
CTUI_ENTRY g_filter = {
    .buf = g_dir.filter, .cap = sizeof g_dir.filter, .placeholder = "filter"};
int g_focus = FOCUS_TABLE;
char g_status[512];
char g_home[PATH_MAX];
int g_inotify = -1;

int g_ox, g_oy;
CTUI_WIDGET g_frame_w;
int g_side_w, g_pv_w;
CTUI_WIDGET g_header_w, g_side_w_, g_table_w_, g_pv_w_, g_text_w, g_rules_w,
    g_status_w, g_dlg_w;
unsigned char *g_marks;

CTUI_DIALOG g_dlg = {.progress = -1};
char g_dlg_text[768];
char g_name[NAME_MAX + 1];
CTUI_ENTRY g_name_entry = {.buf = g_name, .cap = sizeof g_name};

CTUI_WM_FILES_JOB g_job = {.from_child = -1, .to_child = -1};
int g_quit_armed;
char g_trash[PATH_MAX];
static char g_trash_files[PATH_MAX + 8]; /* g_trash/files */
char g_view_trash[PATH_MAX];

CTUI_WM_FILES_DND g_dnd;
int g_dnd_ok;

int g_choose;
unsigned g_choose_id;
const char *g_choose_title, *g_choose_accept;
CTUI_WM_FILES_FILTER g_filters[CHOOSER_FILTERS];
int g_nfilters, g_cur_filter = -1;
char g_save_name[NAME_MAX + 1];
CTUI_ENTRY g_save_entry = {
    .buf = g_save_name, .cap = sizeof g_save_name, .placeholder = "name"};
char g_replace_path[PATH_MAX];
CTUI_WM_HUBCONN g_choose_conn = {.fd = -1}; /* unstarted */
char **g_picked;
int g_npicked;
int g_accept_x = -1, g_cancel_x = -1;

CTUI_WM_FILES_CLIP g_clip;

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
  fprintf(f,
          "usage: ctui-files [--popup] [--config=PATH] [DIRECTORY|FILE]\n"
          "       ctui-files --chooser=open|open-multiple|dir|save|save-files"
          "\n                  [--title=T] [--accept=L] [--name=N] "
          "[--filter=SPEC]... [--chooser-out=FILE] [DIR]\n"
          "A file manager: the directory (default: the current one) as a "
          "table,\na preview of the selection, places on the left; a "
          "FILE opens its folder\nwith it selected. See docs/files.md.\n");
}

/* `ctui-files --thumb PATH TARGET MTIME`: a picture's thumbnail, in the
 * child view.c starts (no screen): through plugins/pix (ctui-rs's Rust
 * codecs: faster, embedded previews, RAW and JPEG XL), else the command
 * (magick) as before -- pix not built, or a picture it can't read */
static int thumb_child(char **argv) {
  time_t mtime = (time_t)strtoll(argv[4], NULL, 10);
  char err[512] = "";
  const CTUI_WM_PLUGIN *p = ctui_wm_plugin_load("pix", NULL, err, sizeof err);
  if (p && p->pix && p->pix->thumb && p->pix->png &&
      ctui_wm_files_thumb_make(p->pix, argv[2], mtime, argv[3], err,
                               sizeof err) == 0) {
    return 0;
  }
  fprintf(stderr, "ctui-files: thumbnail through pix: %s; the command then\n",
          p && !p->pix ? "no pix slot" : err);
  char **cmd = ctui_wm_files_thumb_argv(argv[2], 'i', mtime, argv[3]);
  if (cmd) {
    execvp(cmd[0], cmd);
  }
  return 1;
}

int main(int argc, char **argv) {
  if (argc == 5 && !strcmp(argv[1], "--thumb")) {
    return thumb_child(argv);
  }
  if (ctui_wm_appshell_init(&g_sh, "files", &argc, argv) != 0) {
    return 2;
  }
  if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
    usage(stdout);
    return 0;
  }
  /* chooser flags (the supervisor's), then at most one place to start */
  const char *where = NULL, *name = NULL, *out = NULL;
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
    } else if (flags && !strncmp(a, "--chooser-out=", 14)) {
      out = a + 14;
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
    g_cur_filter = filter_index >= 0 && filter_index < g_nfilters ? filter_index
                   : g_nfilters                                   ? 0
                                                                  : -1;
    g_dir.keep = ctui_wm_files_ui_keep_file;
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

  g_table.style = &g_sh.style;
  g_side.style = &g_sh.style;
  g_text.style = &g_sh.style;
  g_md.style = &g_sh.style;
  g_filter.style = &g_sh.style;
  g_dlg.style = &g_sh.style;
  g_name_entry.style = &g_sh.style;
  g_kitty = (ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0;
  const char *cache = getenv("XDG_CACHE_HOME");
  int tn =
      cache && cache[0] == '/'
          ? snprintf(g_thumbs, sizeof g_thumbs, "%s/thumbnails", cache)
          : snprintf(g_thumbs, sizeof g_thumbs, "%s/.cache/thumbnails", g_home);
  if (tn < 0 || (size_t)tn >= sizeof g_thumbs) {
    g_thumbs[0] = '\0';
  }
  const char *data = getenv("XDG_DATA_HOME");
  int n =
      data && data[0] == '/'
          ? snprintf(g_trash, sizeof g_trash, "%s/Trash", data)
          : snprintf(g_trash, sizeof g_trash, "%s/.local/share/Trash", g_home);
  if (n < 0 || (size_t)n >= sizeof g_trash) {
    g_trash[0] = '\0'; /* no trash, rather than someone else's */
  }
  if (g_trash[0]) {
    snprintf(g_trash_files, sizeof g_trash_files, "%s/files", g_trash);
  }
  places_load();

  ctui_wm_files_ui_widgets_make();
  /* the frame first: it sets the inner area the others lay out in */
  CTUI_WIDGET *widgets[] = {&g_frame_w, &g_header_w, &g_rules_w,
                            &g_side_w_, &g_table_w_, &g_pv_w_,
                            &g_text_w,  &g_status_w, &g_dlg_w};
  if (ctui_app_init(&g_files_app, widgets, 9, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-files: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_files_app, &g_header_w);
  ctui_wm_files_ui_input_setup();
  ctui_wm_files_ui_icons_setup();

  g_inotify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (g_inotify >= 0) {
    ctui_io_watch(g_inotify, CTUI_IO_READ, &g_header_w,
                  ctui_wm_files_ui_on_inotify);
  }
  if (g_choose && g_choose_id) {
    static char role[32];
    snprintf(role, sizeof role, "chooser:%u", g_choose_id);
    g_choose_conn =
        (CTUI_WM_HUBCONN){.role = role,
                          .widget = &g_status_w,
                          .on_message = ctui_wm_files_ui_on_choose_message};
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
  if (ctui_wm_files_ui_go(dir, pick[0] ? pick : NULL) != 0 &&
      ctui_wm_files_ui_go(g_home, NULL) != 0) {
    ctui_wm_files_ui_go("/", NULL);
  }

  ctui_app_run(&g_files_app, screen, 0);

  ctui_wm_files_dnd_enable(&g_dnd, 0);
  ctui_wm_files_ui_arc_cleanup();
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
  ctui_wm_markup_view_free(&g_md);
  ctui_wm_files_ui_icons_free();
  ctui_wm_files_free(&g_dir);
  ctui_app_free(&g_files_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  if (g_inotify >= 0) {
    close(g_inotify);
  }
  for (int i = 0; i < g_nfilters; i++) {
    ctui_wm_files_filter_free(&g_filters[i]);
  }
  /* a chooser without a supervisor: the picks on stdout, a line each, or
   * into --chooser-out's file (an app running us in its terminal, whose
   * stdout is that terminal: ctui_wm_appshell_choose()) */
  FILE *picks = out ? fopen(out, "we") : stdout;
  for (int i = 0; picks && i < g_npicked; i++) {
    fprintf(picks, "%s\n", g_picked[i]);
  }
  if (picks && picks != stdout) {
    fclose(picks);
  }
  int picked = g_npicked > 0;
  ctui_wm_files_ui_paths_free(g_picked, g_npicked);
  return g_choose && !picked ? 1 : 0;
}
