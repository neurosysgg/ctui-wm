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

typedef struct {
  char name[256]; /* "owner/name" */
  char dir[4096];
  char url[512];
  int done; /* cloned: 0 while cloning */
} CLONE;

static CLONE *g_clones;
static int g_nclones;
static char g_root[4096], g_base[4096]; /* ROOT, ROOT/PID ("" = none yet) */

static CTUI_WM_GIT_JOB g_clone_job = {.fd = -1, .err_fd = -1};
static int g_cloning = -1; /* into g_clones */
static CTUI_WM_GIT_JOB g_keep_job = {.fd = -1, .err_fd = -1};
static int g_keeping = -1;
static char g_keep_dest[4096];

/* a big one asked about first */
static char g_ask_name[256], g_ask_url[512];
static char g_ask_text[1024];

static char g_keep_text[4096];
static CTUI_ENTRY g_keep_entry = {.buf = g_keep_text,
                                  .cap = sizeof g_keep_text,
                                  .placeholder = "~/Projects/NAME"};

static int alive(long pid) {
  return kill((pid_t)pid, 0) == 0 || errno == EPERM;
}

void ctui_wm_git_mem_sweep(void) {
  ctui_wm_gh_clone_root(g_root, sizeof g_root);
  int n = ctui_wm_gh_clone_sweep(g_root, alive);
  if (n) {
    ctui_logf(E_INF, "[CTUI_WM:GIT] removed %d clone dir%s left behind", n,
              n == 1 ? "" : "s");
  }
}

static CLONE *find_name(const char *name) {
  for (int i = 0; i < g_nclones; i++) {
    if (!strcmp(g_clones[i].name, name)) {
      return &g_clones[i];
    }
  }
  return NULL;
}

static CLONE *find_dir(const char *dir) {
  for (int i = 0; i < g_nclones; i++) {
    if (!strcmp(g_clones[i].dir, dir)) {
      return &g_clones[i];
    }
  }
  return NULL;
}

const char *ctui_wm_git_mem_name(const char *path) {
  const CLONE *c = find_dir(path);
  return c && c->done ? c->name : NULL;
}

int ctui_wm_git_mem_shown(void) {
  return g_repo[0] && find_dir(g_repo) != NULL;
}

static void drop(int i) {
  ctui_wm_gh_rmtree(g_clones[i].dir);
  g_clones[i] = g_clones[--g_nclones];
  /* the last one moved into i */
  if (g_cloning == g_nclones) {
    g_cloning = i;
  }
  if (g_keeping == g_nclones) {
    g_keeping = i;
  }
}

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
  int i = g_cloning;
  g_cloning = -1;
  if (i < 0) {
    return;
  }
  CLONE *c = &g_clones[i];
  if (j->status != 0) {
    char why[300];
    ctui_wm_git_fail_line(j->tail, why, sizeof why);
    ctui_wm_git_status(1, "%s: %s", c->name, why[0] ? why : "clone failed");
    drop(i);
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
  ctui_wm_git_repo_open(c->dir);
  ctui_wm_git_status(0, "%s in memory (%s) \xc2\xb7 K keeps it as a clone",
                     c->name, size);
}

static void progress(CTUI_WM_GIT_JOB *j) { (void)j; /* redrawn: the tail */ }

static void clone_start(const char *name, const char *url) {
  if (g_cloning >= 0) {
    ctui_logf(E_INF, "[CTUI_WM:GIT] clone of %s stopped for %s",
              g_clones[g_cloning].name, name);
    ctui_wm_git_kill(&g_clone_job);
    ctui_wm_git_clear(&g_clone_job);
    int i = g_cloning;
    g_cloning = -1;
    drop(i);
  }
  if (!g_base[0]) {
    snprintf(g_base, sizeof g_base, "%s/%ld", g_root, (long)getpid());
  }
  CLONE c = {0};
  const char *argv[12];
  if (ctui_wm_gh_clone_dir(g_root, (long)getpid(), name, c.dir, sizeof c.dir) !=
          0 ||
      ctui_wm_gh_clone_args(url, c.dir, argv) != 0) {
    ctui_wm_git_status(1, "can't clone %s", name);
    return;
  }
  CLONE *grown = realloc(g_clones, (g_nclones + 1) * sizeof *grown);
  if (!grown) {
    return;
  }
  g_clones = grown;
  snprintf(c.name, sizeof c.name, "%s", name);
  snprintf(c.url, sizeof c.url, "%s", url);
  /* its parents: git makes only the last dir; 0700, it's the user's */
  char owner[4096];
  snprintf(owner, sizeof owner, "%s", c.dir);
  *strrchr(owner, '/') = '\0';
  mkdir(g_root, 0700);
  mkdir(g_base, 0700);
  mkdir(owner, 0700);
  g_clones[g_nclones] = c;
  g_clone_job.on_done = clone_done;
  g_clone_job.on_err = progress;
  if (ctui_wm_git_start(&g_clone_job, NULL, argv) != 0) {
    ctui_wm_git_status(1, "%s", g_clone_job.err);
    return;
  }
  g_cloning = g_nclones++;
}

void ctui_wm_git_mem_clone(const CTUI_WM_GH_REPO *r) {
  if (!r || !r->full_name || !r->html_url) {
    return;
  }
  CLONE *c = find_name(r->full_name);
  if (c && c->done) {
    ctui_wm_git_repo_open(c->dir);
    return;
  }
  if (c) {
    ctui_wm_git_status(0, "still cloning %s", c->name);
    return;
  }
  if (!g_root[0]) {
    ctui_wm_gh_clone_root(g_root, sizeof g_root);
  }
  char parent[4096];
  snprintf(parent, sizeof parent, "%s", g_root);
  *strrchr(parent, '/') = '\0';
  struct statvfs vs;
  unsigned long long avail = statvfs(parent, &vs) == 0
                                 ? (unsigned long long)vs.f_bavail * vs.f_frsize
                                 : ~0ull;
  if (!ctui_wm_gh_clone_big(r->size_kb, avail)) {
    clone_start(r->full_name, r->html_url);
    return;
  }
  char size[32], room[32];
  ctui_wm_gh_size(r->size_kb, size, sizeof size);
  ctui_wm_gh_size((long long)(avail / 1024), room, sizeof room);
  snprintf(g_ask_name, sizeof g_ask_name, "%s", r->full_name);
  snprintf(g_ask_url, sizeof g_ask_url, "%s", r->html_url);
  snprintf(g_ask_text, sizeof g_ask_text,
           "%s is %s on GitHub, every version of every file. The clone "
           "takes its history without the files' contents (a fraction of "
           "that; a commit's files are fetched when shown), into memory: "
           "%s has %s free.",
           r->full_name, size, parent, room);
  g_dlg_kind = DLG_CLONE;
  g_dlg.title = "Clone into memory";
  g_dlg.text = g_ask_text;
  g_dlg.buttons[0] = "Clone";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 64;
  g_dlg.entry = NULL;
  g_dlg.focus = 1;
  g_dlg.open = 1;
}

void ctui_wm_git_mem_asked(int pick) {
  if (pick == 0) {
    clone_start(g_ask_name, g_ask_url);
  }
}

/* --- keeping one --- */

static void keep_done(CTUI_WM_GIT_JOB *j) {
  int i = g_keeping;
  g_keeping = -1;
  if (i < 0) {
    return;
  }
  char dest[4096];
  snprintf(dest, sizeof dest, "%s", g_keep_dest);
  if (j->status != 0) {
    char why[300];
    ctui_wm_git_fail_line(j->tail, why, sizeof why);
    ctui_wm_git_status(1, "keeping %s: %s", g_clones[i].name,
                       why[0] ? why : "git clone failed");
    ctui_wm_git_clear(j);
    return;
  }
  ctui_wm_git_clear(j);
  char name[256], shown[4096];
  snprintf(name, sizeof name, "%s", g_clones[i].name);
  ctui_logf(E_INF, "[CTUI_WM:GIT] kept %s as %s", name, dest);
  int was_open = !strcmp(g_repo, g_clones[i].dir);
  drop(i);
  ctui_wm_git_repos_scan();
  if (was_open) {
    ctui_wm_git_repo_open(dest);
  }
  ctui_wm_git_home_short(dest, shown, sizeof shown);
  ctui_wm_git_status(0, "%s kept as %s", name, shown);
}

void ctui_wm_git_mem_keep_ask(void) {
  const CLONE *c = find_dir(g_repo);
  if (!c) {
    return;
  }
  if (g_keeping >= 0) {
    ctui_wm_git_status(0, "still keeping %s", g_clones[g_keeping].name);
    return;
  }
  char projects[4096], fill[4096];
  ctui_wm_git_tilde("~/Projects", projects, sizeof projects);
  struct stat st;
  const char *slash = strrchr(c->name, '/');
  snprintf(fill, sizeof fill, "%s/%s",
           stat(projects, &st) == 0 && S_ISDIR(st.st_mode) ? "~/Projects" : "~",
           slash ? slash + 1 : c->name);
  ctui_entry_set(&g_keep_entry, fill);
  g_dlg_kind = DLG_KEEP;
  g_dlg.title = "Keep the clone";
  g_dlg.text = "Clones it for good into this dir (a new one), from the "
               "one in memory, and checks it out: the files of older "
               "commits are fetched when git wants them (a blobless "
               "clone, as here).";
  g_dlg.buttons[0] = "Keep";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 64;
  g_dlg.entry = &g_keep_entry;
  g_dlg.focus = 0;
  g_dlg.open = 1;
}

void ctui_wm_git_mem_keep_done(int pick) {
  const CLONE *c = find_dir(g_repo);
  if (pick != 0 || !c) {
    return;
  }
  const char *t = g_keep_text;
  while (*t == ' ') {
    t++;
  }
  ctui_wm_git_tilde(t, g_keep_dest, sizeof g_keep_dest);
  size_t n = strlen(g_keep_dest);
  while (n > 1 && g_keep_dest[n - 1] == '/') {
    g_keep_dest[--n] = '\0';
  }
  if (g_keep_dest[0] != '/') {
    ctui_wm_git_status(1, "a full path, please (~/… or /…)");
    return;
  }
  struct stat st;
  if (lstat(g_keep_dest, &st) == 0) {
    ctui_wm_git_status(1, "%s is there already", t);
    return;
  }
  const char *argv[12];
  if (ctui_wm_gh_keep_args(c->url, c->dir, g_keep_dest, argv) != 0) {
    return;
  }
  g_keep_job.on_done = keep_done;
  g_keep_job.on_err = progress;
  if (ctui_wm_git_start(&g_keep_job, NULL, argv) != 0) {
    ctui_wm_git_status(1, "%s", g_keep_job.err);
    return;
  }
  g_keeping = (int)(c - g_clones);
}

/* --- the status line, quitting --- */

const char *ctui_wm_git_mem_line(void) {
  static char line[512];
  const CTUI_WM_GIT_JOB *j = g_cloning >= 0   ? &g_clone_job
                             : g_keeping >= 0 ? &g_keep_job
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
  snprintf(line, sizeof line, "%s %s\xe2\x80\xa6 %s",
           g_cloning >= 0 ? "cloning" : "keeping",
           g_clones[g_cloning >= 0 ? g_cloning : g_keeping].name, last);
  return line;
}

void ctui_wm_git_mem_free(void) {
  ctui_wm_git_kill(&g_clone_job);
  ctui_wm_git_clear(&g_clone_job);
  ctui_wm_git_kill(&g_keep_job); /* git removes what it made */
  ctui_wm_git_clear(&g_keep_job);
  if (g_base[0] && ctui_wm_gh_rmtree(g_base) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:GIT] can't remove %s: %s", g_base,
              strerror(errno));
  }
  free(g_clones);
  g_clones = NULL;
  g_nclones = 0;
  g_cloning = g_keeping = -1;
}
