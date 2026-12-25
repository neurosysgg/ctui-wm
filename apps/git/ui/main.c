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

/* --- the dialog: the log's filter, a commit's message, a question, a
 * name --- */

void ctui_wm_git_status(GIT_UI *ui, int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->status, sizeof ui->status, fmt, ap);
  va_end(ap);
  ui->status_error = error;
}

/* git's complaint, its first line */
void ctui_wm_git_first_line(const char *text, char *out, size_t cap) {
  const char *cur = text;
  if (!strncmp(cur, "fatal: ", 7)) {
    cur += 7;
  }

  size_t len = strcspn(cur, "\n");
  snprintf(out, cap, "%.*s", (int)len, cur);
}

void ctui_wm_git_title_set(GIT_UI *ui) {
  char text[300];
  if (ui->repo[0]) {
    snprintf(text, sizeof text, "Git \xc2\xb7 %s", ui->repo_name);
  }

  else {
    snprintf(text, sizeof text, "Git");
  }

  ctui_wm_appshell_title(text);
}

/* --- setup --- */

static void usage(FILE *file) {
  fprintf(file,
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
/* the signal handler's pipe: a handler gets no userdata, so it stays a global
 */
static int g_sig_pipe[2] = {-1, -1};

static void on_signal(int sig) {
  (void)sig;
  int saved_errno = errno;

  if (write(g_sig_pipe[1], "q", 1) < 0) {
    /* full: a quit is on its way already */
  }

  errno = saved_errno;
}

static int on_sig_pipe(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  (void)event;
  char buf[16];

  while (read(g_sig_pipe[0], buf, sizeof buf) > 0) {
  }

  ctui_app_quit();
  return 1;
}

static void signals_setup(GIT_UI *ui) {
  if (pipe2(g_sig_pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
    return;
  }

  ctui_io_watch(g_sig_pipe[0], CTUI_IO_READ, &ui->status_w, on_sig_pipe);
  struct sigaction action = {.sa_handler = on_signal};

  sigemptyset(&action.sa_mask);
  sigaction(SIGHUP, &action, NULL);
  sigaction(SIGTERM, &action, NULL);
}

/* the top of the repo dir is in, into out: 0, or -1 if it's in none */
static int repo_top(const char *dir, char *out, size_t cap) {
  CTUI_BUF buf = {0};
  const char *args[] = {"rev-parse", "--show-toplevel", NULL};
  int st = ctui_wm_git_run(dir, args, &buf);
  int ok = st == 0 && buf.s && buf.s[0];

  if (ok) {
    buf.s[strcspn(buf.s, "\n")] = '\0';
    snprintf(out, cap, "%s", buf.s);
  }

  free(buf.s);
  return ok ? 0 : -1;
}

/* the state's starting values: what isn't zero, and what points into it */
static void ui_init(GIT_UI *ui) {
  ui->dlg = (CTUI_DIALOG){.progress = -1};
  ui->log_table = (CTUI_TABLE){.sort_col = -1};
  ui->inotify = -1;

  for (int i = 0; i < GIT_WDS; i++) {
    ui->wds[i] = -1;
  }

  ui->filter_entry = (CTUI_ENTRY){.buf = ui->filter_text,
                                  .cap = sizeof ui->filter_text,
                                  .placeholder = "words, @author, :path"};
  ui->msg_entry = (CTUI_ENTRY){.buf = ui->msg_text,
                               .cap = sizeof ui->msg_text,
                               .placeholder = "the commit's message"};
  ui->name_entry =
      (CTUI_ENTRY){.buf = ui->name_text, .cap = sizeof ui->name_text};
  ctui_wm_git_repos_init(ui);
  ctui_wm_git_gh_init(ui);
  ctui_wm_git_ghb_init(ui);
  ctui_wm_git_mem_init(ui);
}

/* a git or gh child running (the log's paused one waits for us, not the
 * other way round), a README being fetched: ui/busy */
static int git_busy(void *user) {
  GIT_UI *ui = user;
  const CTUI_WM_GIT_JOB *jobs[] = {
      &ui->cv_job,      &ui->st_job,        &ui->dv_job,
      &ui->op_job,      &ui->br_job,        &ui->bs_job,
      &ui->gh_job,      &ui->ghb.tree_job,  &ui->ghb.file_job,
      &ui->ghb.dir_job, &ui->mem.clone_job, &ui->mem.keep_job};

  for (size_t i = 0; i < sizeof jobs / sizeof *jobs; i++) {
    if (jobs[i]->pid > 0) {
      return 1;
    }
  }

  for (int i = 0; i < GIT_LOADERS; i++) {
    if (ui->loaders[i].job.pid > 0) {
      return 1;
    }
  }

  long long got;
  long long total;
  return (ui->log_job.pid > 0 && !ui->log_paused) ||
         ctui_wm_webview_loading(&ui->web.wv, &got, &total) > 0;
}

int main(int argc, char **argv) {
  static GIT_UI state;
  GIT_UI *ui = &state;

  ui_init(ui);
  if (ctui_wm_appshell_init(&ui->sh, "git", &argc, argv) != 0) {
    return 2;
  }

  const char *path = NULL;
  const char *github = NULL;

  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (!strcmp(arg, "-h") || !strcmp(arg, "--help")) {
      usage(stdout);
      return 0;
    }

    if (!strcmp(arg, "--github") || !strncmp(arg, "--github=", 9)) {
      github = arg[8] ? arg + 9 : "";
      continue;
    }

    if (arg[0] == '-' || path) {
      usage(stderr);
      return 2;
    }

    path = arg;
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
  ui->cfg = ctui_wm_config_load(ui->sh.config, err, sizeof err);

  if (ctui_wm_git_web_init(ui) != 0) {
    fprintf(stderr, "ctui-git: can't start fetching\n");
    return 1;
  }

  CTUI_GFX_MODE mode = CTUI_GFX_ANSI16;
  int rows;
  int cols;

  /* a ctui-term pane's link when there's one, else the terminal */
  if (ctui_wm_appshell_start(&ui->sh, E_WRN | E_ERR, &mode, &rows, &cols) !=
      0) {
    fprintf(stderr, "ctui-git: can't set up the terminal\n");
    return 1;
  }

  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);

  ui->repo_table.style = &ui->sh.style;
  ui->log_table.style = &ui->sh.style;
  ui->dlg.style = &ui->sh.style;

  ui->header_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_git_header_render,
                                  ctui_wm_git_header_layout);
  ui->body_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_git_body_render,
                                ctui_wm_git_body_layout);
  ui->status_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_git_status_render,
                                  ctui_wm_git_status_layout);
  ui->dlg_w = ctui_widget_make(0, 0, 0, 0, &ui->dlg, ctui_wm_git_dlg_render,
                               ctui_wm_git_full_layout);
  CTUI_WIDGET *widgets[] = {&ui->header_w, &ui->body_w, &ui->status_w,
                            &ui->dlg_w};

  if (ctui_app_init(&ui->app, widgets, 4, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-git: can't set up the app\n");
    return 1;
  }

  ctui_wm_appshell_setup(&ui->sh, &ui->app, &ui->header_w);
  ctui_ui_busy(ui->sh.ui, git_busy, ui);
  /* the selectors a test reads (node/ui.h; nothing without ui/) */
  ctui_ui_name(ui->sh.ui, &ui->repo_table, "repos", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->filter_entry, "filter", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->log_table, "log", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->msg_entry, "message", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->name_entry, "name", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->query_entry, "search", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->gh_table, "github", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->ghb.tv, "browse", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->ghb.find_entry, "browse_find", CTUI_UI_RDONLY,
               NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->dlg, "dialog", CTUI_UI_RDONLY, NULL, NULL);
  ctui_wm_git_web_start(ui, cols, rows, &ui->status_w);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->header_w,
                      ctui_wm_git_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->header_w,
                      ctui_wm_git_on_mouse);

  if (!ui->sh.popup) {
    ctui_focus_enable();
    ctui_event_register("input", CTUI_FOCUS_EVENT, &ui->status_w,
                        ctui_wm_git_on_focus);
  }

  ui->inotify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (ui->inotify >= 0) {
    ctui_io_watch(ui->inotify, CTUI_IO_READ, &ui->status_w,
                  ctui_wm_git_on_inotify);
  }

  if (!ui->cfg && err[0]) {
    ctui_wm_git_status(ui, 1, "config: %s", err);
  }

  signals_setup(ui);
  ctui_wm_git_mem_sweep(ui);
  ctui_wm_git_repos_scan(ui);

  if (top[0]) {
    ctui_wm_git_repo_open(ui, top);
  }

  else {
    ctui_wm_git_title_set(ui);
  }

  if (github) {
    ui->page = PAGE_GITHUB;
    if (github[0]) {
      ctui_wm_git_gh_search(ui, github);
    }
  }

  ctui_wm_appshell_attach(&ui->sh, screen);
  ctui_app_run(&ui->app, screen, 0);

  ctui_wm_appshell_done(&ui->sh);

  ctui_wm_git_kill(&ui->log_job);
  ctui_wm_git_clear(&ui->log_job);
  ctui_wm_git_kill(&ui->cv_job);
  ctui_wm_git_clear(&ui->cv_job);

  /* a change under way is let finish: it's the user's index */
  if (ui->op_running) {
    int st;
    waitpid(ui->op_job.pid, &st, 0);

    if (ui->op_patch[0]) {
      unlink(ui->op_patch);
    }
  }

  ctui_wm_git_status_clear(ui);
  ctui_wm_git_branches_clear(ui);
  ctui_wm_git_gh_free(ui);
  ctui_wm_git_web_free(ui);
  ctui_wm_git_mem_free(ui);
  free(ui->confirm_patch.s);

  if (ui->inotify >= 0) {
    close(ui->inotify);
  }

  ctui_wm_git_rows_free(ui);
  ctui_wm_git_view_free(&ui->cv);
  ctui_wm_git_repos_free(ui);
  ctui_app_free(&ui->app);
  ctui_wm_appshell_stop(&ui->sh); /* the link gives the screen its sink back */
  ctui_screen_free(screen);
  ctui_shutdown();
  ctui_wm_config_free(ui->cfg);

  return 0;
}
