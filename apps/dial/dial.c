/* ctui-dial's logic (dial.h). */
/* strcasestr is GNU */
#define _GNU_SOURCE

#include "dial.h"

#include "xdg/apps.h"
#include "json/buf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

void ctui_wm_dial_init(CTUI_WM_DIAL *d, const CTUI_WM_DIAL_CFG *cfg,
                       CTUI_WM_LAUNCHER *l, CTUI_WM_DIRS *dirs,
                       const char *here, long now) {
  *d = (CTUI_WM_DIAL){.cfg = cfg, .l = l, .here = here, .now = now, .open = -1};
  d->home = l && l->home ? l->home : getenv("HOME");
  if (!d->home) {
    d->home = "/";
  }
  if (dirs) {
    d->dirs = *dirs;
    *dirs = (CTUI_WM_DIRS){0};
  }
  ctui_wm_dirs_rank(&d->dirs, now);
}

void ctui_wm_dial_free(CTUI_WM_DIAL *d) {
  ctui_wm_dirs_free(&d->dirs);
  ctui_wm_dirs_free(&d->progs);
}

void ctui_wm_dial_set_progs(CTUI_WM_DIAL *d, CTUI_WM_DIRS *progs) {
  ctui_wm_dirs_free(&d->progs);
  d->progs = *progs;
  *progs = (CTUI_WM_DIRS){0};
  ctui_wm_dirs_rank(&d->progs, d->now);
}

void ctui_wm_dial_tilde(const char *home, const char *path, char *out,
                        size_t cap) {
  size_t n = home ? strlen(home) : 0;
  if (n > 1 && strncmp(path, home, n) == 0 &&
      (path[n] == '/' || path[n] == '\0')) {
    snprintf(out, cap, "~%s", path + n);
  } else {
    snprintf(out, cap, "%s", path);
  }
}

void ctui_wm_dial_expand(const char *home, const char *here, const char *path,
                         char *out, size_t cap) {
  if (path[0] == '~' && (path[1] == '/' || path[1] == '\0')) {
    snprintf(out, cap, "%s%s", home, path + 1);
  } else if (path[0] == '/') {
    snprintf(out, cap, "%s", path);
  } else {
    snprintf(out, cap, "%s/%s", here ? here : home, path);
  }
}

static const CTUI_WM_APP *tile_app(const CTUI_WM_DIAL *d,
                                   const CTUI_WM_DIAL_TILE *t) {
  return t->app && d->l ? ctui_wm_apps_find(&d->l->apps, t->app) : NULL;
}

/* a command's first word, its last part */
static int first_word(const char *line, char *out, size_t cap) {
  line += strspn(line, " \t");
  size_t n = strcspn(line, " \t");
  if (!n || n >= cap) {
    return 0;
  }
  memcpy(out, line, n);
  out[n] = '\0';
  char *slash = strrchr(out, '/');
  if (slash) {
    memmove(out, slash + 1, strlen(slash + 1) + 1);
  }
  return *out != '\0';
}

int ctui_wm_dial_tile_prog(const CTUI_WM_DIAL *d, int i, char *out,
                           size_t cap) {
  const CTUI_WM_DIAL_TILE *t = &d->cfg->tiles[i];
  if (t->kind == CTUI_WM_DIAL_WORKSPACE) {
    /* the first pane that asks for its folder: its program's */
    const CTUI_WM_DIAL_WS *ws = &d->cfg->workspaces[t->ws];
    for (int k = 0; k < ws->pane_count; k++) {
      if (ws->panes[k].dir && strcmp(ws->panes[k].dir, "ask") == 0) {
        return ws->panes[k].run && first_word(ws->panes[k].run, out, cap);
      }
    }
    return 0;
  }
  if (t->dir) {
    return 0;
  }
  if (t->kind == CTUI_WM_DIAL_RUN) {
    return first_word(t->run, out, cap);
  }
  const CTUI_WM_APP *a = t->kind == CTUI_WM_DIAL_APP ? tile_app(d, t) : NULL;
  if (!a || !a->terminal) {
    return 0;
  }
  char **argv = ctui_wm_apps_argv(a);
  int ok = argv && argv[0] && first_word(argv[0], out, cap);
  ctui_wm_apps_argv_free(argv);
  return ok;
}

#define DIAL_PROG_DIRS 9

/* tile i's folders' indices in progs, best first; how many */
static int tile_dirs(const CTUI_WM_DIAL *d, int i, int *out) {
  char prog[256];
  return d->cfg && i >= 0 && i < d->cfg->tile_count &&
                 ctui_wm_dial_tile_prog(d, i, prog, sizeof prog)
             ? ctui_wm_dirs_of_prog(&d->progs, prog, out, DIAL_PROG_DIRS)
             : 0;
}

int ctui_wm_dial_tile_dirs(const CTUI_WM_DIAL *d, int i) {
  int idx[DIAL_PROG_DIRS];
  return tile_dirs(d, i, idx);
}

/* a workspace whose folder is asked for */
static int asks(const CTUI_WM_DIAL *d, int tile) {
  const CTUI_WM_DIAL_TILE *t = &d->cfg->tiles[tile];
  return t->kind == CTUI_WM_DIAL_WORKSPACE && d->cfg->workspaces[t->ws].asks;
}

int ctui_wm_dial_opens(const CTUI_WM_DIAL *d, int i) {
  return ctui_wm_dial_tile_dirs(d, i) > 0 || (asks(d, i) && d->dirs.count > 0);
}

int ctui_wm_dial_open(CTUI_WM_DIAL *d, int tile) {
  if (tile >= 0 && !ctui_wm_dial_opens(d, tile)) {
    return 0;
  }
  int was = d->open;
  d->open = tile;
  return was != tile;
}

void ctui_wm_dial_tile_label(const CTUI_WM_DIAL *d, int i, char *out,
                             size_t cap) {
  const CTUI_WM_DIAL_TILE *t = &d->cfg->tiles[i];
  if (t->label) {
    snprintf(out, cap, "%s", t->label);
  } else if (t->kind == CTUI_WM_DIAL_APP) {
    const CTUI_WM_APP *a = tile_app(d, t);
    snprintf(out, cap, "%s", a ? a->name : t->app);
  } else if (t->kind == CTUI_WM_DIAL_RUN) {
    snprintf(out, cap, "%s", t->run);
  } else {
    ctui_wm_dial_tilde(d->home, t->dir, out, cap);
  }
}

/* how well needle matches a tile (0: not): its label, else its parts */
static int tile_match(const CTUI_WM_DIAL *d, int i, const char *needle) {
  const CTUI_WM_DIAL_TILE *t = &d->cfg->tiles[i];
  char label[1024];
  ctui_wm_dial_tile_label(d, i, label, sizeof label);
  if (strncasecmp(label, needle, strlen(needle)) == 0) {
    return 3;
  }
  if (strcasestr(label, needle)) {
    return 2;
  }
  const char *parts[] = {t->dir, t->app, t->run};
  for (size_t k = 0; k < sizeof parts / sizeof *parts; k++) {
    if (parts[k] && strcasestr(parts[k], needle)) {
      return 1;
    }
  }
  return 0;
}

/* a directory: its last part starting with needle, containing it, or
 * the path containing it */
static int dir_match(const char *path, const char *needle) {
  const char *base = strrchr(path, '/');
  base = base ? base + 1 : path;
  if (strncasecmp(base, needle, strlen(needle)) == 0) {
    return 3;
  }
  if (strcasestr(base, needle)) {
    return 2;
  }
  return strcasestr(path, needle) ? 1 : 0;
}

static void row_add(CTUI_WM_DIAL *d, CTUI_WM_DIAL_ROW_KIND kind, int index,
                    int key) {
  if (d->row_count < CTUI_WM_DIAL_ROWS) {
    d->rows[d->row_count++] = (CTUI_WM_DIAL_ROW){kind, index, -1, key};
  }
}

/* tile's folders as rows: those whose shown path matches needle (all for
 * ""), keyed by digit when keyed */
static void progdir_rows(CTUI_WM_DIAL *d, int tile, const char *needle,
                         int keyed) {
  int idx[DIAL_PROG_DIRS];
  int n = tile_dirs(d, tile, idx), k = 0;
  for (int i = 0; i < n && d->row_count < CTUI_WM_DIAL_ROWS; i++) {
    char shown[4096];
    ctui_wm_dial_tilde(d->home, d->progs.d[idx[i]].path, shown, sizeof shown);
    if (*needle && !strcasestr(shown, needle)) {
      continue;
    }
    d->rows[d->row_count++] = (CTUI_WM_DIAL_ROW){
        CTUI_WM_DIAL_ROW_PROGDIR, idx[i], tile, keyed ? ++k : -1};
  }
}

/* the i-th digit key: 1..9, then 0; -1 past ten */
static int digit_key(int i) { return i < 9 ? i + 1 : i == 9 ? 0 : -1; }

void ctui_wm_dial_filter(CTUI_WM_DIAL *d, const char *input) {
  d->row_count = d->tile_rows = d->prog_rows = d->dir_rows = 0;
  while (*input == ' ') {
    input++;
  }
  int recent = d->cfg ? d->cfg->recent : 8;
  int tiles = d->cfg ? d->cfg->tile_count : 0;
  if (d->open >= 0 && d->open < tiles) {
    /* a tile opened: its folders (the line filters them), then itself,
     * which runs here */
    progdir_rows(d, d->open, input, 1);
    d->prog_rows = d->row_count;
    if (asks(d, d->open)) { /* a workspace's folder: the recent ones too */
      for (int i = 0; i < d->dirs.count && d->row_count < 9; i++) {
        int dup = 0;
        for (int r = 0; r < d->prog_rows && !dup; r++) {
          dup =
              strcmp(d->progs.d[d->rows[r].index].path, d->dirs.d[i].path) == 0;
        }
        char shown[4096];
        ctui_wm_dial_tilde(d->home, d->dirs.d[i].path, shown, sizeof shown);
        if (!dup && (!*input || strcasestr(shown, input))) {
          row_add(d, CTUI_WM_DIAL_ROW_DIR, i, d->row_count + 1);
        }
      }
      d->dir_rows = d->row_count - d->prog_rows;
    }
    row_add(d, CTUI_WM_DIAL_ROW_TILE, d->open, 0);
    return;
  }
  if (!*input) {
    for (int i = 0; i < tiles; i++) {
      row_add(d, CTUI_WM_DIAL_ROW_TILE, i, digit_key(i));
    }
    d->tile_rows = d->row_count;
    for (int i = 0; i < d->dirs.count && i < recent; i++) {
      row_add(d, CTUI_WM_DIAL_ROW_DIR, i, digit_key(i));
    }
    d->dir_rows = d->row_count - d->tile_rows;
    return;
  }
  /* the line has arguments: only the launcher's completion fits it */
  int words = strpbrk(input, " \t") != NULL;
  for (int pass = 3; pass >= 1 && !words; pass--) {
    for (int i = 0; i < tiles; i++) {
      if (tile_match(d, i, input) == pass) {
        row_add(d, CTUI_WM_DIAL_ROW_TILE, i, digit_key(i));
      }
    }
  }
  d->tile_rows = d->row_count;
  /* a matched tile's program's folders right after the tiles: typing
   * "claude" offers "claude in ..." */
  for (int r = 0; r < d->tile_rows; r++) {
    char prog[256];
    if (d->cfg->tiles[d->rows[r].index].kind != CTUI_WM_DIAL_WORKSPACE &&
        ctui_wm_dial_tile_prog(d, d->rows[r].index, prog, sizeof prog) &&
        strncasecmp(prog, input, strlen(input)) == 0) {
      progdir_rows(d, d->rows[r].index, "", 0);
    }
  }
  d->prog_rows = d->row_count - d->tile_rows;
  int shown = 0;
  for (int pass = 3; pass >= 1 && !words; pass--) {
    for (int i = 0; i < d->dirs.count && shown < recent; i++) {
      char shown_as[4096]; /* as shown: home's own path isn't matched */
      ctui_wm_dial_tilde(d->home, d->dirs.d[i].path, shown_as, sizeof shown_as);
      if (dir_match(shown_as, input) == pass) {
        row_add(d, CTUI_WM_DIAL_ROW_DIR, i, -1);
        shown++;
      }
    }
  }
  d->dir_rows = d->row_count - d->tile_rows - d->prog_rows;
  if (d->l) {
    int zsh = d->zsh_rows && words;
    d->l->zsh = zsh; /* zsh's rows take the place of the paths */
    ctui_wm_launcher_complete(d->l, input);
    if (zsh) {
      ctui_wm_launcher_add_zsh(d->l, input, d->zsh_rows);
    }
    d->l->zsh = 0;
    for (int i = 0; i < d->l->cand_count; i++) {
      row_add(d, CTUI_WM_DIAL_ROW_CAND, i, -1);
    }
  }
}

int ctui_wm_dial_key_row(const CTUI_WM_DIAL *d, int digit, int alt) {
  for (int i = 0; i < d->row_count; i++) {
    const CTUI_WM_DIAL_ROW *r = &d->rows[i];
    if (r->key == digit &&
        (alt ? r->kind == CTUI_WM_DIAL_ROW_DIR
             : r->kind == CTUI_WM_DIAL_ROW_TILE ||
                   r->kind == CTUI_WM_DIAL_ROW_PROGDIR ||
                   (d->open >= 0 && r->kind == CTUI_WM_DIAL_ROW_DIR))) {
      return i;
    }
  }
  return -1;
}

/* s single-quoted for a POSIX shell (and fish: no backslash inside) */
static void quote(CTUI_BUF *b, const char *s) {
  ctui_buf_add(b, "'", 1);
  for (; *s; s++) {
    if (*s == '\'') {
      ctui_buf_add(b, "'\\''", 4);
    } else {
      ctui_buf_add(b, s, 1);
    }
  }
  ctui_buf_add(b, "'", 1);
}

static int is_dir(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* an app: a terminal one runs here as a line, the rest elsewhere */
static CTUI_WM_DIAL_ACT_KIND
app_act(const CTUI_WM_DIAL *d, const CTUI_WM_APP *app, CTUI_WM_DIAL_ACT *a) {
  if (!app->terminal) {
    /* elsewhere: the shell left here */
    snprintf(a->cwd, sizeof a->cwd, "%s", d->here ? d->here : d->home);
    snprintf(a->arg, sizeof a->arg, "%s", app->id);
    return a->kind = CTUI_WM_DIAL_GUI;
  }
  char **argv = ctui_wm_apps_argv(app);
  if (!argv || !argv[0]) {
    ctui_wm_apps_argv_free(argv);
    return a->kind = CTUI_WM_DIAL_NONE;
  }
  CTUI_BUF b = {0};
  for (int i = 0; argv[i]; i++) {
    if (i) {
      ctui_buf_add(&b, " ", 1);
    }
    quote(&b, argv[i]);
  }
  ctui_wm_apps_argv_free(argv);
  int fits = b.len < sizeof a->arg;
  snprintf(a->arg, sizeof a->arg, "%s", fits ? b.s : "");
  free(b.s);
  return a->kind = fits ? CTUI_WM_DIAL_LINE : CTUI_WM_DIAL_NONE;
}

/* workspace ws with its asked folder (NULL: none asked: here) into a */
static CTUI_WM_DIAL_ACT_KIND ws_act(const CTUI_WM_DIAL *d,
                                    const CTUI_WM_DIAL_WS *ws,
                                    const char *asked, CTUI_WM_DIAL_ACT *a) {
  const char *here = d->here ? d->here : d->home;
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "%s", ws->layout);
  for (int k = 0; k < ws->pane_count; k++) {
    const char *dir = ws->panes[k].dir, *run = ws->panes[k].run;
    char where[4096];
    if (!dir || strcmp(dir, "ask") == 0) {
      snprintf(where, sizeof where, "%s", asked ? asked : here);
    } else {
      ctui_wm_dial_expand(d->home, here, dir, where, sizeof where);
    }
    if (k == 0) { /* the dial's own pane: it execs this */
      snprintf(a->cwd, sizeof a->cwd, "%s", where);
      snprintf(a->arg, sizeof a->arg, "%s", run ? run : "");
      a->kind = run ? CTUI_WM_DIAL_LINE : CTUI_WM_DIAL_SHELL;
      continue;
    }
    ctui_buf_printf(&b, "\t%s\t%s", where, run ? run : "");
  }
  int fits = b.len < sizeof a->ws;
  snprintf(a->ws, sizeof a->ws, "%s", fits ? b.s : "");
  free(b.s);
  return fits ? a->kind : (a->kind = CTUI_WM_DIAL_NONE);
}

CTUI_WM_DIAL_ACT_KIND ctui_wm_dial_accept(const CTUI_WM_DIAL *d,
                                          const char *input, int row,
                                          CTUI_WM_DIAL_ACT *a) {
  *a = (CTUI_WM_DIAL_ACT){.kind = CTUI_WM_DIAL_SHELL};
  const char *here = d->here ? d->here : d->home;
  snprintf(a->cwd, sizeof a->cwd, "%s", here);
  if (row >= 0 && row < d->row_count) {
    const CTUI_WM_DIAL_ROW *r = &d->rows[row];
    /* a workspace: its own tile (its folder here), or a folder picked for
     * it while it's open */
    int wt = r->kind == CTUI_WM_DIAL_ROW_TILE      ? r->index
             : r->kind == CTUI_WM_DIAL_ROW_PROGDIR ? r->tile
             : r->kind == CTUI_WM_DIAL_ROW_DIR     ? d->open
                                                   : -1;
    if (wt >= 0 && d->cfg->tiles[wt].kind == CTUI_WM_DIAL_WORKSPACE) {
      const char *asked =
          r->kind == CTUI_WM_DIAL_ROW_PROGDIR ? d->progs.d[r->index].path
          : r->kind == CTUI_WM_DIAL_ROW_DIR   ? d->dirs.d[r->index].path
                                              : NULL;
      return ws_act(d, &d->cfg->workspaces[d->cfg->tiles[wt].ws], asked, a);
    }
    if (r->kind == CTUI_WM_DIAL_ROW_DIR) {
      snprintf(a->cwd, sizeof a->cwd, "%s", d->dirs.d[r->index].path);
      return a->kind;
    }
    if (r->kind == CTUI_WM_DIAL_ROW_TILE ||
        r->kind == CTUI_WM_DIAL_ROW_PROGDIR) {
      int tile = r->kind == CTUI_WM_DIAL_ROW_TILE ? r->index : r->tile;
      const CTUI_WM_DIAL_TILE *t = &d->cfg->tiles[tile];
      if (r->kind == CTUI_WM_DIAL_ROW_PROGDIR) {
        snprintf(a->cwd, sizeof a->cwd, "%s", d->progs.d[r->index].path);
      } else if (t->dir) {
        ctui_wm_dial_expand(d->home, here, t->dir, a->cwd, sizeof a->cwd);
      }
      if (t->kind == CTUI_WM_DIAL_APP) {
        const CTUI_WM_APP *app = tile_app(d, t);
        return app ? app_act(d, app, a) : (a->kind = CTUI_WM_DIAL_NONE);
      }
      if (t->kind == CTUI_WM_DIAL_RUN) {
        snprintf(a->arg, sizeof a->arg, "%s", t->run);
        a->kind = CTUI_WM_DIAL_LINE;
      }
      return a->kind;
    }
  }
  if (!d->l) {
    if (*input) {
      snprintf(a->arg, sizeof a->arg, "%s", input);
      a->kind = CTUI_WM_DIAL_LINE;
    }
    return a->kind;
  }
  int sel = row >= 0 && row < d->row_count &&
                    d->rows[row].kind == CTUI_WM_DIAL_ROW_CAND
                ? d->rows[row].index
                : -1;
  char arg[4096];
  switch (ctui_wm_launcher_accept(d->l, input, sel, arg, sizeof arg)) {
  case CTUI_WM_RUN_NONE:
    return a->kind; /* an empty line: the shell here */
  case CTUI_WM_RUN_APP: {
    const CTUI_WM_APP *app = ctui_wm_apps_find(&d->l->apps, arg);
    return app ? app_act(d, app, a) : (a->kind = CTUI_WM_DIAL_NONE);
  }
  case CTUI_WM_RUN_LINE:
    snprintf(a->arg, sizeof a->arg, "%s", arg);
    return a->kind = CTUI_WM_DIAL_LINE;
  case CTUI_WM_RUN_OPEN:
    if (is_dir(arg)) {
      snprintf(a->cwd, sizeof a->cwd, "%s", arg);
      return a->kind = CTUI_WM_DIAL_SHELL;
    }
    snprintf(a->arg, sizeof a->arg, "%s", arg);
    return a->kind = CTUI_WM_DIAL_OPEN;
  case CTUI_WM_RUN_SEARCH:
    /* arg is the line as the history keeps it; its URL again from it */
    if (ctui_wm_launcher_search(d->l, arg, NULL, a->url, sizeof a->url, a->arg,
                                sizeof a->arg) == 0) {
      return a->kind = CTUI_WM_DIAL_NONE;
    }
    return a->kind = CTUI_WM_DIAL_SEARCH;
  }
  return a->kind;
}

void ctui_wm_dial_argv(const char *shell, const CTUI_WM_DIAL_ACT *a,
                       char *argv[6]) {
  memset(argv, 0, 6 * sizeof *argv);
  argv[0] = (char *)shell;
  if (a->kind != CTUI_WM_DIAL_LINE) {
    return;
  }
  const char *base = strrchr(shell, '/');
  int fish = strcmp(base ? base + 1 : shell, "fish") == 0;
  argv[1] = "-ic";
  argv[2] = fish ? "eval $argv[2]; exec $argv[1]" : "eval \"$1\"; exec \"$0\"";
  argv[3] = (char *)shell;
  argv[4] = (char *)a->arg;
}
