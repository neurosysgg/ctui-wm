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
  size_t hl = home ? strlen(home) : 0;
  if (hl && !strncmp(path, home, hl) && (path[hl] == '/' || !path[hl])) {
    snprintf(out, cap, "~%s", path + hl);
  } else {
    snprintf(out, cap, "%s", path);
  }
}

void ctui_wm_git_tilde(const char *in, char *out, size_t cap) {
  const char *home = getenv("HOME");
  if (in[0] == '~' && (in[1] == '/' || !in[1]) && home) {
    snprintf(out, cap, "%s%s", home, in + 1);
  } else {
    snprintf(out, cap, "%s", in);
  }
}

/* by name, any case; one name under two roots by path (qsort isn't
 * stable) */
static int repo_cmp(const void *a, const void *b) {
  const REPO *x = a, *y = b;
  int c = strcasecmp(x->name, y->name);
  c = c ? c : strcmp(x->name, y->name);
  return c ? c : strcmp(x->path ? x->path : "", y->path ? y->path : "");
}

static void loader_next(GIT_UI *ui, int slot);

static void loader_done(CTUI_WM_GIT_JOB *j) {
  GIT_UI *ui = j->ctx;
  int slot = 0;
  while (slot < LOADERS - 1 && j != &ui->loaders[slot].job) {
    slot++;
  }
  REPO *r = &ui->repos[ui->loaders[slot].repo];
  if (ui->loaders[slot].stage == 0) {
    if (j->status != 0) {
      ctui_wm_git_first_line(j->err, r->err, sizeof r->err);
      r->state = -1;
      ctui_wm_git_clear(j);
      loader_next(ui, slot);
      return;
    }
    ctui_wm_git_status_sum(j->out.s ? j->out.s : "", j->out.len, &r->sum);
    ctui_wm_git_clear(j);
    ui->loaders[slot].stage = 1;
    const char *args[] = {"log", "-1", "--format=%ct", NULL};
    if (ctui_wm_git_start(j, r->path, args) != 0) {
      r->state = 2;
      loader_next(ui, slot);
    }
    return;
  }
  r->last = j->status == 0 && j->out.s ? strtoll(j->out.s, NULL, 10) : 0;
  r->state = 2;
  ctui_wm_git_clear(j);
  loader_next(ui, slot);
}

/* the slot's next repo still waiting, if any */
static void loader_next(GIT_UI *ui, int slot) {
  for (int i = 0; i < ui->repo_count; i++) {
    REPO *r = &ui->repos[i];
    if (r->state != 0) {
      continue;
    }
    r->state = 1;
    ui->loaders[slot].repo = i;
    ui->loaders[slot].stage = 0;
    CTUI_WM_GIT_JOB *j = &ui->loaders[slot].job;
    j->on_done = loader_done;
    j->ctx = ui;
    const char *args[] = {"status", "--porcelain=v2", "--branch", "-z", NULL};
    if (ctui_wm_git_start(j, r->path, args) != 0) {
      snprintf(r->err, sizeof r->err, "%.159s", j->err);
      r->state = -1;
      continue;
    }
    return;
  }
}

void ctui_wm_git_repos_free(GIT_UI *ui) {
  for (int s = 0; s < LOADERS; s++) {
    ctui_wm_git_kill(&ui->loaders[s].job);
    ctui_wm_git_clear(&ui->loaders[s].job);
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
    for (int p = ui->repos[i].parent; p >= 0; p = ui->repos[p].parent) {
      shown &= ui->repos[p].open;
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
  int n = 0, pcap = 0;
  ctui_wm_git_submodules((*out)[parent].path, &paths, &n, &pcap);
  for (int k = 0; k < n; k++) {
    if (*count == *cap) {
      int c = *cap * 2 + 8;
      REPO *nr = realloc(*out, c * sizeof *nr);
      if (!nr) {
        free(paths[k]);
        continue;
      }
      *out = nr;
      *cap = c;
    }
    const REPO *p = &(*out)[parent];
    REPO *r = &(*out)[(*count)++];
    *r = (REPO){.path = paths[k], .parent = parent, .level = p->level + 1};
    size_t pl = strlen(p->path);
    /* through a copy: gcc can't tell p and r apart (-Wrestrict) */
    char name[sizeof r->name];
    snprintf(name, sizeof name, "%.127s/%.127s", p->name, r->path + pl + 1);
    memcpy(r->name, name, sizeof name);
    size_t nl = strlen(p->name) + 1;
    r->leaf = nl < strlen(r->name) ? (int)nl : 0;
    (*out)[parent].kids++;
    subs_add(out, count, cap, *count - 1);
  }
  free(paths);
}

/* root_of[from..count) = root, root_of grown to count; once a realloc
 * fails it's NULL for good (every repo then named from ~), not a shorter
 * array than paths */
static void root_mark(int **root_of, int *lost, int from, int count, int root) {
  int *ro = *lost ? NULL : realloc(*root_of, (count + 1) * sizeof *ro);
  if (!ro) {
    free(*root_of);
    *root_of = NULL;
    *lost = 1;
    return;
  }
  *root_of = ro;
  for (int k = from; k < count; k++) {
    ro[k] = root;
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
  int count = 0, cap = 0;
  int nroots = scan ? scan->count : 1;
  roots = calloc(nroots + (extra ? extra->count : 0) + 1, sizeof *roots);
  int *root_of = NULL, lost = 0;
  char def[4096];
  if (!scan) {
    ctui_wm_git_tilde("~/Projects", def, sizeof def);
    struct stat st;
    if (stat(def, &st) != 0) {
      ctui_wm_git_tilde("~", def, sizeof def);
    }
  }
  for (int i = 0; i < nroots; i++) {
    char dir[4096];
    if (scan) {
      const char *s = ctui_json_str(&scan->items[i], NULL);
      if (!s) {
        continue;
      }
      ctui_wm_git_tilde(s, dir, sizeof dir);
    } else {
      snprintf(dir, sizeof dir, "%s", def);
    }
    int from = count;
    ctui_wm_git_scan(dir, depth > 0 ? (int)depth : 1, &paths, &count, &cap);
    root_mark(&root_of, &lost, from, count, i);
    roots[i] = strdup(dir);
  }
  for (int i = 0; extra && i < extra->count; i++) {
    const char *s = ctui_json_str(&extra->items[i], NULL);
    char dir[4096];
    if (!s) {
      continue;
    }
    ctui_wm_git_tilde(s, dir, sizeof dir);
    int from = count;
    ctui_wm_git_scan(dir, 0, &paths, &count, &cap);
    root_mark(&root_of, &lost, from, count, -1);
  }
  ui->repos = calloc(count ? count : 1, sizeof *ui->repos);
  for (int i = 0; ui->repos && i < count; i++) {
    REPO *r = &ui->repos[ui->repo_count];
    int dup = 0;
    for (int k = 0; k < ui->repo_count; k++) {
      dup |= !strcmp(ui->repos[k].path, paths[i]);
    }
    if (dup) {
      free(paths[i]);
      continue;
    }
    r->path = paths[i];
    const char *root = root_of && root_of[i] >= 0 ? roots[root_of[i]] : NULL;
    size_t rl = root ? strlen(root) : 0;
    if (root && !strncmp(r->path, root, rl) && r->path[rl] == '/') {
      snprintf(r->name, sizeof r->name, "%s", r->path + rl + 1);
    } else {
      ctui_wm_git_home_short(r->path, r->name, sizeof r->name);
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
  int tcap = ui->repo_count + 8, n = 0;
  REPO *tree = calloc(tcap, sizeof *tree);
  for (int i = 0; tree && i < ui->top_count; i++) {
    /* the submodules before it may have taken the room left */
    if (n == tcap) {
      REPO *nt = realloc(tree, (size_t)(tcap * 2) * sizeof *nt);
      if (!nt) {
        free(tree);
        tree = NULL;
        break;
      }
      tree = nt;
      tcap *= 2;
    }
    tree[n] = ui->repos[i];
    tree[n].parent = -1;
    tree[n].leaf = 0;
    n++;
    subs_add(&tree, &n, &tcap, n - 1);
  }
  if (tree) {
    free(ui->repos);
    ui->repos = tree;
    ui->repo_count = n;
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
  for (int s = 0; s < LOADERS; s++) {
    loader_next(ui, s);
  }
  ctui_logf(E_INF, "[CTUI_WM:GIT] %d repos found, %d submodules", ui->top_count,
            ui->repo_count - ui->top_count);
}
