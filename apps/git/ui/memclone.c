/* ctui-git's GitHub repos cloned into memory (ghclone.h): `c` on a
 * search's result clones it blobless under the runtime dir and opens its
 * Log; the Log, a commit, the Branches page work on it as on any repo (a
 * commit's files fetched when shown), nothing is checked out, so the
 * Status page and whatever changes the repo stay off. `K` keeps one as a
 * real clone (a dir the user picks, ~/Projects by default). The clones
 * are removed when ctui-git quits; the ones of a ctui-git that died are
 * swept at the next start. */
#define _GNU_SOURCE

#include "git_internal.h"

#include "ghclone.h"

#include <errno.h>
#include <ftw.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

typedef GIT_CLONE CLONE;

/* the state's starting values (main.c's ui_init()) */
void ctui_wm_git_mem_init(GIT_UI *ui) {
  ui->mem.clone_job = ui->mem.keep_job =
      (CTUI_WM_GIT_JOB){.fd = -1, .err_fd = -1};
  ui->mem.cloning = ui->mem.keeping = -1;
  ui->mem.keep_entry = (CTUI_ENTRY){.buf = ui->mem.keep_text,
                                    .cap = sizeof ui->mem.keep_text,
                                    .placeholder = "~/Projects/NAME"};
}

static int alive(long pid) {
  return kill((pid_t)pid, 0) == 0 || errno == EPERM;
}

void ctui_wm_git_mem_sweep(GIT_UI *ui) {
  ctui_wm_gh_clone_root(ui->mem.root, sizeof ui->mem.root);
  int n = ctui_wm_gh_clone_sweep(ui->mem.root, alive);
  if (n) {
    ctui_logf(E_INF, "[CTUI_WM:GIT] removed %d clone dir%s left behind", n,
              n == 1 ? "" : "s");
  }
}

static CLONE *find_name(GIT_UI *ui, const char *name) {
  for (int i = 0; i < ui->mem.nclones; i++) {
    if (!strcmp(ui->mem.clones[i].name, name)) {
      return &ui->mem.clones[i];
    }
  }
  return NULL;
}

static CLONE *find_dir(GIT_UI *ui, const char *dir) {
  for (int i = 0; i < ui->mem.nclones; i++) {
    if (!strcmp(ui->mem.clones[i].dir, dir)) {
      return &ui->mem.clones[i];
    }
  }
  return NULL;
}

const char *ctui_wm_git_mem_name(GIT_UI *ui, const char *path) {
  const CLONE *c = find_dir(ui, path);
  return c && c->done ? c->name : NULL;
}

int ctui_wm_git_mem_shown(GIT_UI *ui) {
  return ui->repo[0] && find_dir(ui, ui->repo) != NULL;
}

static void drop(GIT_UI *ui, int i) {
  ctui_wm_gh_rmtree(ui->mem.clones[i].dir);
  ui->mem.clones[i] = ui->mem.clones[--ui->mem.nclones];
  /* the last one moved into i */
  if (ui->mem.cloning == ui->mem.nclones) {
    ui->mem.cloning = i;
  }
  if (ui->mem.keeping == ui->mem.nclones) {
    ui->mem.keeping = i;
  }
}

/* add_size()'s sum: nftw() takes no userdata, so it stays a global */
static long long used_bytes;
static int add_size(const char *path, const struct stat *st, int flag,
                    struct FTW *f) {
  (void)path;
  (void)flag;
  (void)f;
  used_bytes += (long long)st->st_blocks * 512;
  return 0;
}

static void clone_done(CTUI_WM_GIT_JOB *j) {
  GIT_UI *ui = j->ctx;
  int i = ui->mem.cloning;
  ui->mem.cloning = -1;
  if (i < 0) {
    return;
  }
  CLONE *c = &ui->mem.clones[i];
  if (j->status != 0) {
    char why[300];
    ctui_wm_git_fail_line(j->tail, why, sizeof why);
    ctui_wm_git_status(ui, 1, "%s: %s", c->name, why[0] ? why : "clone failed");
    drop(ui, i);
    ctui_wm_git_clear(j);
    return;
  }
  c->done = 1;
  ctui_wm_git_clear(j);
  used_bytes = 0;
  nftw(c->dir, add_size, 16, FTW_PHYS);
  char size[32];
  ctui_wm_gh_size(used_bytes / 1024, size, sizeof size);
  ctui_logf(E_INF, "[CTUI_WM:GIT] cloned %s into %s (%s)", c->name, c->dir,
            size);
  ctui_wm_git_repo_open(ui, c->dir);
  ctui_wm_git_status(ui, 0, "%s in memory (%s) \xc2\xb7 K keeps it as a clone",
                     c->name, size);
}

static void progress(CTUI_WM_GIT_JOB *j) { (void)j; /* redrawn: the tail */ }

static void clone_start(GIT_UI *ui, const char *name, const char *url) {
  if (ui->mem.cloning >= 0) {
    ctui_logf(E_INF, "[CTUI_WM:GIT] clone of %s stopped for %s",
              ui->mem.clones[ui->mem.cloning].name, name);
    ctui_wm_git_kill(&ui->mem.clone_job);
    ctui_wm_git_clear(&ui->mem.clone_job);
    int i = ui->mem.cloning;
    ui->mem.cloning = -1;
    drop(ui, i);
  }
  if (!ui->mem.base[0]) {
    snprintf(ui->mem.base, sizeof ui->mem.base, "%s/%ld", ui->mem.root,
             (long)getpid());
  }
  CLONE c = {0};
  const char *argv[12];
  if (ctui_wm_gh_clone_dir(ui->mem.root, (long)getpid(), name, c.dir,
                           sizeof c.dir) != 0 ||
      ctui_wm_gh_clone_args(url, c.dir, argv) != 0) {
    ctui_wm_git_status(ui, 1, "can't clone %s", name);
    return;
  }
  size_t n = (size_t)ui->mem.nclones + 1;
  CLONE *grown = realloc(ui->mem.clones, n * sizeof *grown);
  if (!grown) {
    return;
  }
  ui->mem.clones = grown;
  snprintf(c.name, sizeof c.name, "%s", name);
  snprintf(c.url, sizeof c.url, "%s", url);
  /* its parents: git makes only the last dir; 0700, it's the user's */
  char owner[4096];
  snprintf(owner, sizeof owner, "%s", c.dir);
  *strrchr(owner, '/') = '\0';
  mkdir(ui->mem.root, 0700);
  mkdir(ui->mem.base, 0700);
  mkdir(owner, 0700);
  ui->mem.clones[ui->mem.nclones] = c;
  ui->mem.clone_job.on_done = clone_done;
  ui->mem.clone_job.ctx = ui;
  ui->mem.clone_job.on_err = progress;
  if (ctui_wm_git_start(&ui->mem.clone_job, NULL, argv) != 0) {
    ctui_wm_git_status(ui, 1, "%s", ui->mem.clone_job.err);
    return;
  }
  ui->mem.cloning = ui->mem.nclones++;
}

void ctui_wm_git_mem_clone(GIT_UI *ui, const CTUI_WM_GH_REPO *r) {
  if (!r || !r->full_name || !r->html_url) {
    return;
  }
  CLONE *c = find_name(ui, r->full_name);
  if (c && c->done) {
    ctui_wm_git_repo_open(ui, c->dir);
    return;
  }
  if (c) {
    ctui_wm_git_status(ui, 0, "still cloning %s", c->name);
    return;
  }
  if (!ui->mem.root[0]) {
    ctui_wm_gh_clone_root(ui->mem.root, sizeof ui->mem.root);
  }
  char parent[4096];
  snprintf(parent, sizeof parent, "%s", ui->mem.root);
  *strrchr(parent, '/') = '\0';
  struct statvfs vs;
  unsigned long long avail = statvfs(parent, &vs) == 0
                                 ? (unsigned long long)vs.f_bavail * vs.f_frsize
                                 : ~0ull;
  if (!ctui_wm_gh_clone_big(r->size_kb, avail)) {
    clone_start(ui, r->full_name, r->html_url);
    return;
  }
  char size[32], room[32];
  ctui_wm_gh_size(r->size_kb, size, sizeof size);
  ctui_wm_gh_size((long long)(avail / 1024), room, sizeof room);
  snprintf(ui->mem.ask_name, sizeof ui->mem.ask_name, "%s", r->full_name);
  snprintf(ui->mem.ask_url, sizeof ui->mem.ask_url, "%s", r->html_url);
  snprintf(ui->mem.ask_text, sizeof ui->mem.ask_text,
           "%s is %s on GitHub, every version of every file. The clone "
           "takes its history without the files' contents (a fraction of "
           "that; a commit's files are fetched when shown), into memory: "
           "%s has %s free.",
           r->full_name, size, parent, room);
  ui->dlg_kind = DLG_CLONE;
  ui->dlg.title = "Clone into memory";
  ui->dlg.text = ui->mem.ask_text;
  ui->dlg.buttons[0] = "Clone";
  ui->dlg.buttons[1] = "Cancel";
  ui->dlg.button_count = 2;
  ui->dlg.width = 64;
  ui->dlg.entry = NULL;
  ui->dlg.focus = 1;
  ui->dlg.open = 1;
}

void ctui_wm_git_mem_asked(GIT_UI *ui, int pick) {
  if (pick == 0) {
    clone_start(ui, ui->mem.ask_name, ui->mem.ask_url);
  }
}

/* --- keeping one --- */

static void keep_done(CTUI_WM_GIT_JOB *j) {
  GIT_UI *ui = j->ctx;
  int i = ui->mem.keeping;
  ui->mem.keeping = -1;
  if (i < 0) {
    return;
  }
  char dest[4096];
  snprintf(dest, sizeof dest, "%s", ui->mem.keep_dest);
  if (j->status != 0) {
    char why[300];
    ctui_wm_git_fail_line(j->tail, why, sizeof why);
    ctui_wm_git_status(ui, 1, "keeping %s: %s", ui->mem.clones[i].name,
                       why[0] ? why : "git clone failed");
    ctui_wm_git_clear(j);
    return;
  }
  ctui_wm_git_clear(j);
  char name[256], shown[4096];
  snprintf(name, sizeof name, "%s", ui->mem.clones[i].name);
  ctui_logf(E_INF, "[CTUI_WM:GIT] kept %s as %s", name, dest);
  int was_open = !strcmp(ui->repo, ui->mem.clones[i].dir);
  drop(ui, i);
  ctui_wm_git_repos_scan(ui);
  if (was_open) {
    ctui_wm_git_repo_open(ui, dest);
  }
  ctui_wm_git_home_short(dest, shown, sizeof shown);
  ctui_wm_git_status(ui, 0, "%s kept as %s", name, shown);
}

void ctui_wm_git_mem_keep_ask(GIT_UI *ui) {
  const CLONE *c = find_dir(ui, ui->repo);
  if (!c) {
    return;
  }
  if (ui->mem.keeping >= 0) {
    ctui_wm_git_status(ui, 0, "still keeping %s",
                       ui->mem.clones[ui->mem.keeping].name);
    return;
  }
  char projects[4096], fill[4096];
  ctui_wm_git_tilde("~/Projects", projects, sizeof projects);
  struct stat st;
  const char *slash = strrchr(c->name, '/');
  snprintf(fill, sizeof fill, "%s/%s",
           stat(projects, &st) == 0 && S_ISDIR(st.st_mode) ? "~/Projects" : "~",
           slash ? slash + 1 : c->name);
  ctui_entry_set(&ui->mem.keep_entry, fill);
  ui->dlg_kind = DLG_KEEP;
  ui->dlg.title = "Keep the clone";
  ui->dlg.text = "Clones it for good into this dir (a new one), from the "
                 "one in memory, and checks it out: the files of older "
                 "commits are fetched when git wants them (a blobless "
                 "clone, as here).";
  ui->dlg.buttons[0] = "Keep";
  ui->dlg.buttons[1] = "Cancel";
  ui->dlg.button_count = 2;
  ui->dlg.width = 64;
  ui->dlg.entry = &ui->mem.keep_entry;
  ui->dlg.focus = 0;
  ui->dlg.open = 1;
}

void ctui_wm_git_mem_keep_done(GIT_UI *ui, int pick) {
  const CLONE *c = find_dir(ui, ui->repo);
  if (pick != 0 || !c) {
    return;
  }
  const char *t = ui->mem.keep_text;
  while (*t == ' ') {
    t++;
  }
  ctui_wm_git_tilde(t, ui->mem.keep_dest, sizeof ui->mem.keep_dest);
  size_t n = strlen(ui->mem.keep_dest);
  while (n > 1 && ui->mem.keep_dest[n - 1] == '/') {
    ui->mem.keep_dest[--n] = '\0';
  }
  if (ui->mem.keep_dest[0] != '/') {
    ctui_wm_git_status(ui, 1, "a full path, please (~/… or /…)");
    return;
  }
  struct stat st;
  if (lstat(ui->mem.keep_dest, &st) == 0) {
    ctui_wm_git_status(ui, 1, "%s is there already", t);
    return;
  }
  const char *argv[12];
  if (ctui_wm_gh_keep_args(c->url, c->dir, ui->mem.keep_dest, argv) != 0) {
    return;
  }
  ui->mem.keep_job.on_done = keep_done;
  ui->mem.keep_job.ctx = ui;
  ui->mem.keep_job.on_err = progress;
  if (ctui_wm_git_start(&ui->mem.keep_job, NULL, argv) != 0) {
    ctui_wm_git_status(ui, 1, "%s", ui->mem.keep_job.err);
    return;
  }
  ui->mem.keeping = (int)(c - ui->mem.clones);
}

/* --- the status line, quitting --- */

const char *ctui_wm_git_mem_line(GIT_UI *ui) {
  const CTUI_WM_GIT_JOB *j = ui->mem.cloning >= 0   ? &ui->mem.clone_job
                             : ui->mem.keeping >= 0 ? &ui->mem.keep_job
                                                    : NULL;
  if (!j) {
    return NULL;
  }
  char last[300];
  ctui_wm_git_last_line(j->tail, last, sizeof last);
  if (!strncmp(last, "remote: ", 8)) {
    memmove(last, last + 8, strlen(last + 8) + 1);
  }
  if (!strncmp(last, "Cloning into", 12)) {
    last[0] = '\0';
  }
  snprintf(
      ui->mem.line, sizeof ui->mem.line, "%s %s\xe2\x80\xa6 %s",
      ui->mem.cloning >= 0 ? "cloning" : "keeping",
      ui->mem.clones[ui->mem.cloning >= 0 ? ui->mem.cloning : ui->mem.keeping]
          .name,
      last);
  return ui->mem.line;
}

void ctui_wm_git_mem_free(GIT_UI *ui) {
  ctui_wm_git_kill(&ui->mem.clone_job);
  ctui_wm_git_clear(&ui->mem.clone_job);
  ctui_wm_git_kill(&ui->mem.keep_job); /* git removes what it made */
  ctui_wm_git_clear(&ui->mem.keep_job);
  if (ui->mem.base[0] && ctui_wm_gh_rmtree(ui->mem.base) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:GIT] can't remove %s: %s", ui->mem.base,
              strerror(errno));
  }
  free(ui->mem.clones);
  ui->mem.clones = NULL;
  ui->mem.nclones = 0;
  ui->mem.cloning = ui->mem.keeping = -1;
}
