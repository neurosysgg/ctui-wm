/* ctui-git: a local git browser and stager in the terminal (the pile). The
 * repos under the config's scan dirs with their branch, changes and
 * ahead/behind; a repo's log as a commit graph (graph.h), streamed from
 * git log and read a page at a time; a commit's view: its header, its
 * files, its patch with the changed words marked; the status: what's
 * staged, changed and untracked, a file's diff, staging a file or a hunk,
 * discarding, committing; the branches, tags and stashes: switching,
 * creating, renaming, deleting, stashing; GitHub's repos searched (through
 * gh), a result's card, its files browsed in memory, its history cloned
 * into memory (and kept, if asked). Nothing is pushed or fetched into the
 * user's repos. Every git and gh call is a child (gitrun.h); see
 * docs/git.md.
 * This file: the
 * state every page shares, the setup; the pages are ui/'s other files
 * (git_internal.h). */
#define _GNU_SOURCE

#include "git_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/wait.h>
#include <unistd.h>

CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app; /* static: ctui has a global g_app of its own */
CTUI_WM_CONFIG *g_cfg;

int g_page;
int g_page_from[PAGES], g_page_to[PAGES];

/* --- the dialog: the log's filter, a commit's message, a question, a
 * name --- */
int g_dlg_kind;
CTUI_DIALOG g_dlg = {.progress = -1};
char g_name_at[512];
char g_confirm_text[4300], g_confirm_what[64];
const char *g_confirm_args[12];
char g_confirm_arg[4096];
CTUI_BUF g_confirm_patch;
int g_confirm_moves;

char g_status[512];
int g_status_error;
CTUI_WIDGET g_header_w, g_body_w;
static CTUI_WIDGET g_status_w, g_dlg_w;

void ctui_wm_git_status(int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_status_error = error;
}

/* git's complaint, its first line */
void ctui_wm_git_first_line(const char *s, char *out, size_t cap) {
  const char *p = s;
  if (!strncmp(p, "fatal: ", 7)) {
    p += 7;
  }
  size_t n = strcspn(p, "\n");
  snprintf(out, cap, "%.*s", (int)n, p);
}

void ctui_wm_git_title_set(void) {
  char t[300];
  if (g_repo[0]) {
    snprintf(t, sizeof t, "Git \xc2\xb7 %s", g_repo_name);
  } else {
    snprintf(t, sizeof t, "Git");
  }
  ctui_wm_appshell_title(t);
}

/* --- setup --- */

static void usage(FILE *f) {
  fprintf(f,
          "usage: ctui-git [--config=PATH] [--github[=QUERY]] [PATH]\n"
          "A local git browser: the repos under the config's \"git\": "
          "{\"scan\"} dirs,\na repo's log as a graph, a commit's files and "
          "patch, its status: staging\nfiles and hunks, committing. PATH (or "
          "the cwd, when it's in a repo) opens\nthat repo's log. --github "
          "starts on the GitHub page (searching for QUERY),\nthrough gh; a "
          "found repo is browsed or cloned into memory. Nothing is\npushed "
          "or fetched into your repos. See docs/git.md.\n");
}

/* SIGHUP (the tab closed) and SIGTERM quit the way q does, so what's in
 * memory is removed: the handler only writes to a pipe the loop watches */
static int g_sig_pipe[2] = {-1, -1};

static void on_signal(int sig) {
  (void)sig;
  int e = errno;
  if (write(g_sig_pipe[1], "q", 1) < 0) {
    /* full: a quit is on its way already */
  }
  errno = e;
}

static int on_sig_pipe(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  char b[16];
  while (read(g_sig_pipe[0], b, sizeof b) > 0) {
  }
  ctui_app_quit();
  return 1;
}

static void signals_setup(void) {
  if (pipe2(g_sig_pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
    return;
  }
  ctui_io_watch(g_sig_pipe[0], CTUI_IO_READ, &g_status_w, on_sig_pipe);
  struct sigaction sa = {.sa_handler = on_signal};
  sigemptyset(&sa.sa_mask);
  sigaction(SIGHUP, &sa, NULL);
  sigaction(SIGTERM, &sa, NULL);
}

/* the top of the repo dir is in, into out: 0, or -1 if it's in none */
static int repo_top(const char *dir, char *out, size_t cap) {
  CTUI_BUF b = {0};
  const char *args[] = {"rev-parse", "--show-toplevel", NULL};
  int st = ctui_wm_git_run(dir, args, &b);
  int ok = st == 0 && b.s && b.s[0];
  if (ok) {
    b.s[strcspn(b.s, "\n")] = '\0';
    snprintf(out, cap, "%s", b.s);
  }
  free(b.s);
  return ok ? 0 : -1;
}

int main(int argc, char **argv) {
  if (ctui_wm_appshell_init(&g_sh, "git", &argc, argv) != 0) {
    return 2;
  }
  const char *path = NULL, *github = NULL;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(stdout);
      return 0;
    }
    if (!strcmp(a, "--github") || !strncmp(a, "--github=", 9)) {
      github = a[8] ? a + 9 : "";
      continue;
    }
    if (a[0] == '-' || path) {
      usage(stderr);
      return 2;
    }
    path = a;
  }
  char top[4096] = "";
  if (path && repo_top(path, top, sizeof top) != 0) {
    fprintf(stderr, "ctui-git: %s: not in a git repo\n", path);
    return 1;
  }
  if (!path) {
    repo_top(".", top, sizeof top); /* the cwd's, if any */
  }
  char err[512] = "";
  g_cfg = ctui_wm_config_load(g_sh.config, err, sizeof err);

  if (ctui_wm_git_web_init() != 0) {
    fprintf(stderr, "ctui-git: can't start fetching\n");
    return 1;
  }
  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-git: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);

  g_repo_table.cell = ctui_wm_git_repo_cell;
  g_repo_table.cell_icon = ctui_wm_git_repo_cell_icon;
  g_repo_table.row_fg = ctui_wm_git_repo_fg;
  g_repo_table.style = &g_sh.style;
  g_log_table.style = &g_sh.style;
  g_dlg.style = &g_sh.style;

  g_header_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_git_header_render,
                                ctui_wm_git_header_layout);
  g_body_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_git_body_render,
                              ctui_wm_git_body_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_git_status_render,
                                ctui_wm_git_status_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, ctui_wm_git_dlg_render,
                             ctui_wm_git_full_layout);
  CTUI_WIDGET *widgets[] = {&g_header_w, &g_body_w, &g_status_w, &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 4, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-git: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_header_w);
  ctui_wm_git_web_start(cols, rows, &g_status_w);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w,
                      ctui_wm_git_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w,
                      ctui_wm_git_on_mouse);
  if (!g_sh.popup) {
    ctui_focus_enable();
    ctui_event_register("input", CTUI_FOCUS_EVENT, &g_status_w,
                        ctui_wm_git_on_focus);
  }
  g_inotify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (g_inotify >= 0) {
    ctui_io_watch(g_inotify, CTUI_IO_READ, &g_status_w, ctui_wm_git_on_inotify);
  }
  if (!g_cfg && err[0]) {
    ctui_wm_git_status(1, "config: %s", err);
  }

  signals_setup();
  ctui_wm_git_mem_sweep();
  ctui_wm_git_repos_scan();
  if (top[0]) {
    ctui_wm_git_repo_open(top);
  } else {
    ctui_wm_git_title_set();
  }
  if (github) {
    g_page = PAGE_GITHUB;
    if (github[0]) {
      ctui_wm_git_gh_search(github);
    }
  }

  ctui_app_run(&g_app, screen, 0);

  ctui_wm_git_kill(&g_log_job);
  ctui_wm_git_clear(&g_log_job);
  ctui_wm_git_kill(&g_cv_job);
  ctui_wm_git_clear(&g_cv_job);
  /* a change under way is let finish: it's the user's index */
  if (g_op_running) {
    int st;
    waitpid(g_op_job.pid, &st, 0);
    if (g_op_patch[0]) {
      unlink(g_op_patch);
    }
  }
  ctui_wm_git_status_clear();
  ctui_wm_git_branches_clear();
  ctui_wm_git_gh_free();
  ctui_wm_git_web_free();
  ctui_wm_git_mem_free();
  free(g_confirm_patch.s);
  if (g_inotify >= 0) {
    close(g_inotify);
  }
  ctui_wm_git_rows_free();
  ctui_wm_git_view_free(&g_cv);
  ctui_wm_git_repos_free();
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  ctui_wm_config_free(g_cfg);
  return 0;
}
