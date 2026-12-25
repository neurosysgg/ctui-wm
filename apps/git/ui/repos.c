/* ctui-git's Repos page: the repos under the config's scan dirs (and
 * their submodules), each one's status read by a few git children at a
 * time */
#define _GNU_SOURCE

#include "git_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define LOADERS GIT_LOADERS
#define SUB_LEVELS 4 /* submodules in submodules, this deep */

static const CTUI_TABLE_COLUMN REPO_COLUMNS[] = {
    {.title = "Repo"},
    {.title = "Branch", .width = 18},
    {.title = "Changes", .width = 14},
    {.title = "Sync", .width = 8},
    {.title = "Last", .width = 6, .align_right = 1},
};

/* the state's starting values (main.c's ui_init()) */
void ctui_wm_git_repos_init(GIT_UI *ui) {
  ui->repo_table = (CTUI_TABLE){.columns = REPO_COLUMNS,
                                .column_count = 5,
                                .header = 1,
                                .sort_col = -1,
                                .cell = ctui_wm_git_repo_cell,
                                .cell_icon = ctui_wm_git_repo_cell_icon,
                                .row_fg = ctui_wm_git_repo_fg,
                                .ctx = ui};
}

/* --- repos --- */

void ctui_wm_git_home_short(const char *path, char *out, size_t cap) {
  const char *home = getenv("HOME");
  size_t len = home ? strlen(home) : 0;

  if (len && !strncmp(path, home, len) && (path[len] == '/' || !path[len])) {
    snprintf(out, cap, "~%s", path + len);
  }

  else {
    snprintf(out, cap, "%s", path);
  }
}

void ctui_wm_git_tilde(const char *in, char *out, size_t cap) {
  const char *home = getenv("HOME");
  if (in[0] == '~' && (in[1] == '/' || !in[1]) && home) {
    snprintf(out, cap, "%s%s", home, in + 1);
  }

  else {
    snprintf(out, cap, "%s", in);
  }
}

/* by name, any case; one name under two roots by path (qsort isn't
 * stable) */
static int repo_cmp(const void *a, const void *b) {
  const REPO *x = a;
  const REPO *y = b;
  int order = strcasecmp(x->name, y->name);

  order = order ? order : strcmp(x->name, y->name);
  return order ? order : strcmp(x->path ? x->path : "", y->path ? y->path : "");
}

static void loader_next(GIT_UI *ui, int slot);

static void loader_done(CTUI_WM_GIT_JOB *job) {
  GIT_UI *ui = job->ctx;
  int slot = 0;

  while (slot < LOADERS - 1 && job != &ui->loaders[slot].job) {
    slot++;
  }

  REPO *repo = &ui->repos[ui->loaders[slot].repo];
  if (ui->loaders[slot].stage == 0) {
    if (job->status != 0) {
      ctui_wm_git_first_line(job->err, repo->err, sizeof repo->err);
      repo->state = -1;
      ctui_wm_git_clear(job);
      loader_next(ui, slot);

      return;
    }

    ctui_wm_git_status_sum(job->out.s ? job->out.s : "", job->out.len,
                           &repo->sum);
    ctui_wm_git_clear(job);
    ui->loaders[slot].stage = 1;
    const char *args[] = {"log", "-1", "--format=%ct", NULL};

    if (ctui_wm_git_start(job, repo->path, args) != 0) {
      repo->state = 2;
      loader_next(ui, slot);
    }

    return;
  }

  repo->last =
      job->status == 0 && job->out.s ? strtoll(job->out.s, NULL, 10) : 0;
  repo->state = 2;
  ctui_wm_git_clear(job);
  loader_next(ui, slot);
}

/* the slot's next repo still waiting, if any */
static void loader_next(GIT_UI *ui, int slot) {
  for (int i = 0; i < ui->repo_count; i++) {
    REPO *repo = &ui->repos[i];
    if (repo->state != 0) {
      continue;
    }

    repo->state = 1;
    ui->loaders[slot].repo = i;
    ui->loaders[slot].stage = 0;
    CTUI_WM_GIT_JOB *job = &ui->loaders[slot].job;

    job->on_done = loader_done;
    job->ctx = ui;
    const char *args[] = {"status", "--porcelain=v2", "--branch", "-z", NULL};

    if (ctui_wm_git_start(job, repo->path, args) != 0) {
      snprintf(repo->err, sizeof repo->err, "%.159s", job->err);
      repo->state = -1;
      continue;
    }

    return;
  }
}

void ctui_wm_git_repos_free(GIT_UI *ui) {
  for (int slot_at = 0; slot_at < LOADERS; slot_at++) {
    ctui_wm_git_kill(&ui->loaders[slot_at].job);
    ctui_wm_git_clear(&ui->loaders[slot_at].job);
  }

  for (int i = 0; i < ui->repo_count; i++) {
    free(ui->repos[i].path);
  }

  free(ui->repos);
  ui->repos = NULL;
  ui->repo_count = ui->top_count = 0;
  free(ui->vis);
  ui->vis = NULL;
  ui->vis_count = 0;
}

/* the rows shown: the top-level repos, a submodule when every repo above
 * it is open */
static void vis_build(GIT_UI *ui) {
  free(ui->vis);
  ui->vis = calloc(ui->repo_count ? ui->repo_count : 1, sizeof *ui->vis);
  ui->vis_count = 0;

  for (int i = 0; ui->vis && i < ui->repo_count; i++) {
    int shown = 1;
    for (int parent = ui->repos[i].parent; parent >= 0;
         parent = ui->repos[parent].parent) {
      shown &= ui->repos[parent].open;
    }

    if (shown) {
      ui->vis[ui->vis_count++] = i;
    }
  }

  ui->repo_table.count = ui->vis_count;
}

REPO *ctui_wm_git_repo_selected(GIT_UI *ui) {
  int row = ui->repo_table.selected;
  return row >= 0 && row < ui->vis_count ? &ui->repos[ui->vis[row]] : NULL;
}

/* repo i's submodules open or closed; the selection stays on it */
void ctui_wm_git_repo_fold(GIT_UI *ui, int i, int open) {
  if (!ui->repos[i].kids || ui->repos[i].open == open) {
    return;
  }

  ui->repos[i].open = open;
  vis_build(ui);

  for (int r = 0; r < ui->vis_count; r++) {
    if (ui->vis[r] == i) {
      ctui_table_select(&ui->repo_table, r);
    }
  }
}

/* the submodules of g_repos[parent] (and theirs) after it, into *out */
static void subs_add(REPO **out, int *count, int *cap, int parent) {
  if ((*out)[parent].level >= SUB_LEVELS) {
    return;
  }

  char **paths = NULL;
  int total = 0;
  int pcap = 0;

  ctui_wm_git_submodules((*out)[parent].path, &paths, &total, &pcap);
  for (int k = 0; k < total; k++) {
    if (*count == *cap) {
      int new_cap = *cap * 2 + 8;
      REPO *grown = realloc(*out, new_cap * sizeof *grown);

      if (!grown) {
        free(paths[k]);
        continue;
      }

      *out = grown;
      *cap = new_cap;
    }

    const REPO *repo = &(*out)[parent];
    REPO *new_repo = &(*out)[(*count)++];
    *new_repo =
        (REPO){.path = paths[k], .parent = parent, .level = repo->level + 1};
    size_t len = strlen(repo->path);
    /* through a copy: gcc can't tell `repo` and `new_repo` apart
     * (-Wrestrict) */
    char name[sizeof new_repo->name];

    snprintf(name, sizeof name, "%.127s/%.127s", repo->name,
             new_repo->path + len + 1);
    memcpy(new_repo->name, name, sizeof name);
    size_t nl = strlen(repo->name) + 1;

    new_repo->leaf = nl < strlen(new_repo->name) ? (int)nl : 0;
    (*out)[parent].kids++;
    subs_add(out, count, cap, *count - 1);
  }

  free(paths);
}

/* root_of[from..count) = root, root_of grown to count; once a realloc
 * fails it's NULL for good (every repo then named from ~), not a shorter
 * array than paths */
static void root_mark(int **root_of, int *lost, int from, int count, int root) {
  int *grown_roots =
      *lost ? NULL : realloc(*root_of, (count + 1) * sizeof *grown_roots);
  if (!grown_roots) {
    free(*root_of);
    *root_of = NULL;
    *lost = 1;

    return;
  }

  *root_of = grown_roots;
  for (int k = from; k < count; k++) {
    grown_roots[k] = root;
  }
}

/* the config's "git": {"scan": [dirs], "depth": N, "repos": [dirs]};
 * without it ~/Projects, else ~, two levels down */
void ctui_wm_git_repos_scan(GIT_UI *ui) {
  char sel[4096] = "";
  if (ctui_wm_git_repo_selected(ui)) {
    snprintf(sel, sizeof sel, "%s", ctui_wm_git_repo_selected(ui)->path);
  }

  /* which were open: they stay open */
  char **opened = calloc(ui->repo_count + 1, sizeof *opened);
  int nopened = 0;

  for (int i = 0; opened && i < ui->repo_count; i++) {
    if (ui->repos[i].open) {
      opened[nopened++] = strdup(ui->repos[i].path);
    }
  }

  ctui_wm_git_repos_free(ui);
  const CTUI_JSON *git = ui->cfg ? ui->cfg->git : NULL;
  const CTUI_JSON *scan = ctui_json_get(git, "scan");
  const CTUI_JSON *extra = ctui_json_get(git, "repos");
  long long depth = ctui_json_llong(ctui_json_get(git, "depth"), 2);
  char **paths = NULL;
  const char **roots = NULL;
  int count = 0;
  int cap = 0;
  int nroots = scan ? scan->count : 1;
  roots = calloc(nroots + (extra ? extra->count : 0) + 1, sizeof *roots);
  int *root_of = NULL;
  int lost = 0;
  char default_path[4096];

  if (!scan) {
    ctui_wm_git_tilde("~/Projects", default_path, sizeof default_path);
    struct stat file_info;

    if (stat(default_path, &file_info) != 0) {
      ctui_wm_git_tilde("~", default_path, sizeof default_path);
    }
  }

  for (int i = 0; i < nroots; i++) {
    char dir[4096];
    if (scan) {
      const char *text = ctui_json_str(&scan->items[i], NULL);
      if (!text) {
        continue;
      }

      ctui_wm_git_tilde(text, dir, sizeof dir);
    }

    else {
      snprintf(dir, sizeof dir, "%s", default_path);
    }

    int from = count;
    ctui_wm_git_scan(dir, depth > 0 ? (int)depth : 1, &paths, &count, &cap);
    root_mark(&root_of, &lost, from, count, i);
    roots[i] = strdup(dir);
  }

  for (int i = 0; extra && i < extra->count; i++) {
    const char *text = ctui_json_str(&extra->items[i], NULL);
    char dir[4096];

    if (!text) {
      continue;
    }

    ctui_wm_git_tilde(text, dir, sizeof dir);
    int from = count;
    ctui_wm_git_scan(dir, 0, &paths, &count, &cap);
    root_mark(&root_of, &lost, from, count, -1);
  }

  ui->repos = calloc(count ? count : 1, sizeof *ui->repos);
  for (int i = 0; ui->repos && i < count; i++) {
    REPO *repo = &ui->repos[ui->repo_count];
    int dup = 0;

    for (int k = 0; k < ui->repo_count; k++) {
      dup |= !strcmp(ui->repos[k].path, paths[i]);
    }

    if (dup) {
      free(paths[i]);
      continue;
    }

    repo->path = paths[i];
    const char *root = root_of && root_of[i] >= 0 ? roots[root_of[i]] : NULL;
    size_t len = root ? strlen(root) : 0;

    if (root && !strncmp(repo->path, root, len) && repo->path[len] == '/') {
      snprintf(repo->name, sizeof repo->name, "%s", repo->path + len + 1);
    }

    else {
      ctui_wm_git_home_short(repo->path, repo->name, sizeof repo->name);
    }

    ui->repo_count++;
  }

  for (int i = 0; i < nroots; i++) {
    free((char *)roots[i]);
  }

  free(roots);
  free(root_of);
  free(paths);

  if (ui->repo_count) {
    qsort(ui->repos, ui->repo_count, sizeof *ui->repos, repo_cmp);
  }

  /* the tree: each repo, then its submodules */
  ui->top_count = ui->repo_count;
  int tcap = ui->repo_count + 8;
  int total = 0;
  REPO *tree = calloc(tcap, sizeof *tree);

  for (int i = 0; tree && i < ui->top_count; i++) {
    /* the submodules before it may have taken the room left */
    if (total == tcap) {
      REPO *grown = realloc(tree, (size_t)(tcap * 2) * sizeof *grown);
      if (!grown) {
        free(tree);
        tree = NULL;
        break;
      }

      tree = grown;
      tcap *= 2;
    }

    tree[total] = ui->repos[i];
    tree[total].parent = -1;
    tree[total].leaf = 0;
    total++;
    subs_add(&tree, &total, &tcap, total - 1);
  }

  if (tree) {
    free(ui->repos);
    ui->repos = tree;
    ui->repo_count = total;
  }

  for (int i = 0; i < ui->repo_count; i++) {
    for (int k = 0; k < nopened; k++) {
      ui->repos[i].open |=
          ui->repos[i].kids && !strcmp(ui->repos[i].path, opened[k]);
    }
  }

  for (int k = 0; k < nopened; k++) {
    free(opened[k]);
  }

  free(opened);
  vis_build(ui);
  int at = 0;

  for (int r = 0; r < ui->vis_count; r++) {
    if (!strcmp(ui->repos[ui->vis[r]].path, sel)) {
      at = r;
    }
  }

  ctui_table_select(&ui->repo_table, at);
  for (int sub_at = 0; sub_at < LOADERS; sub_at++) {
    loader_next(ui, sub_at);
  }

  ctui_logf(E_INF, "[CTUI_WM:GIT] %d repos found, %d submodules", ui->top_count,
            ui->repo_count - ui->top_count);
}
