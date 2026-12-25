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

void ctui_wm_dial_init(CTUI_WM_DIAL *dial, const CTUI_WM_DIAL_CFG *cfg,
                       CTUI_WM_LAUNCHER *launcher, CTUI_WM_DIRS *dirs,
                       const char *here, long now) {
  *dial = (CTUI_WM_DIAL){
      .cfg = cfg, .l = launcher, .here = here, .now = now, .open = -1};
  dial->home = launcher && launcher->home ? launcher->home : getenv("HOME");

  if (!dial->home) {
    dial->home = "/";
  }

  if (dirs) {
    dial->dirs = *dirs;
    *dirs = (CTUI_WM_DIRS){0};
  }

  ctui_wm_dirs_rank(&dial->dirs, now);
}

void ctui_wm_dial_free(CTUI_WM_DIAL *dial) {
  ctui_wm_dirs_free(&dial->dirs);
  ctui_wm_dirs_free(&dial->progs);
}

void ctui_wm_dial_set_progs(CTUI_WM_DIAL *dial, CTUI_WM_DIRS *progs) {
  ctui_wm_dirs_free(&dial->progs);
  dial->progs = *progs;
  *progs = (CTUI_WM_DIRS){0};
  ctui_wm_dirs_rank(&dial->progs, dial->now);
}

void ctui_wm_dial_tilde(const char *home, const char *path, char *out,
                        size_t cap) {
  size_t len = home ? strlen(home) : 0;
  if (len > 1 && strncmp(path, home, len) == 0 &&
      (path[len] == '/' || path[len] == '\0')) {
    snprintf(out, cap, "~%s", path + len);
  }

  else {
    snprintf(out, cap, "%s", path);
  }
}

void ctui_wm_dial_expand(const char *home, const char *here, const char *path,
                         char *out, size_t cap) {
  if (path[0] == '~' && (path[1] == '/' || path[1] == '\0')) {
    snprintf(out, cap, "%s%s", home, path + 1);
  }

  else if (path[0] == '/') {
    snprintf(out, cap, "%s", path);
  }

  else {
    snprintf(out, cap, "%s/%s", here ? here : home, path);
  }
}

static const CTUI_WM_APP *tile_app(const CTUI_WM_DIAL *dial,
                                   const CTUI_WM_DIAL_TILE *tile) {
  return tile->app && dial->l ? ctui_wm_apps_find(&dial->l->apps, tile->app)
                              : NULL;
}

/* a command's first word, its last part */
static int first_word(const char *line, char *out, size_t cap) {
  line += strspn(line, " \t");
  size_t len = strcspn(line, " \t");

  if (!len || len >= cap) {
    return 0;
  }

  memcpy(out, line, len);
  out[len] = '\0';
  char *slash = strrchr(out, '/');

  if (slash) {
    memmove(out, slash + 1, strlen(slash + 1) + 1);
  }

  return *out != '\0';
}

int ctui_wm_dial_tile_prog(const CTUI_WM_DIAL *dial, int i, char *out,
                           size_t cap) {
  const CTUI_WM_DIAL_TILE *tile = &dial->cfg->tiles[i];
  if (tile->kind == CTUI_WM_DIAL_WORKSPACE) {
    /* the first pane that asks for its folder: its program's */
    const CTUI_WM_DIAL_WS *workspace = &dial->cfg->workspaces[tile->ws];
    for (int k = 0; k < workspace->pane_count; k++) {
      if (workspace->panes[k].dir &&
          strcmp(workspace->panes[k].dir, "ask") == 0) {
        return workspace->panes[k].run &&
               first_word(workspace->panes[k].run, out, cap);
      }
    }

    return 0;
  }

  if (tile->dir) {
    return 0;
  }

  if (tile->kind == CTUI_WM_DIAL_RUN) {
    return first_word(tile->run, out, cap);
  }

  const CTUI_WM_APP *app =
      tile->kind == CTUI_WM_DIAL_APP ? tile_app(dial, tile) : NULL;
  if (!app || !app->terminal) {
    return 0;
  }

  char **argv = ctui_wm_apps_argv(app);
  int ok = argv && argv[0] && first_word(argv[0], out, cap);

  ctui_wm_apps_argv_free(argv);
  return ok;
}

#define DIAL_PROG_DIRS 9

/* tile i's folders' indices in progs, best first; how many */
static int tile_dirs(const CTUI_WM_DIAL *dial, int i, int *out) {
  char prog[256];
  return dial->cfg && i >= 0 && i < dial->cfg->tile_count &&
                 ctui_wm_dial_tile_prog(dial, i, prog, sizeof prog)
             ? ctui_wm_dirs_of_prog(&dial->progs, prog, out, DIAL_PROG_DIRS)
             : 0;
}

int ctui_wm_dial_tile_dirs(const CTUI_WM_DIAL *dial, int i) {
  int idx[DIAL_PROG_DIRS];
  return tile_dirs(dial, i, idx);
}

/* a workspace whose folder is asked for */
static int asks(const CTUI_WM_DIAL *dial, int tile) {
  const CTUI_WM_DIAL_TILE *dial_tile = &dial->cfg->tiles[tile];
  return dial_tile->kind == CTUI_WM_DIAL_WORKSPACE &&
         dial->cfg->workspaces[dial_tile->ws].asks;
}

int ctui_wm_dial_opens(const CTUI_WM_DIAL *dial, int i) {
  return ctui_wm_dial_tile_dirs(dial, i) > 0 ||
         (asks(dial, i) && dial->dirs.count > 0);
}

int ctui_wm_dial_open(CTUI_WM_DIAL *dial, int tile) {
  if (tile >= 0 && !ctui_wm_dial_opens(dial, tile)) {
    return 0;
  }

  int was = dial->open;
  dial->open = tile;
  return was != tile;
}

void ctui_wm_dial_tile_label(const CTUI_WM_DIAL *dial, int i, char *out,
                             size_t cap) {
  const CTUI_WM_DIAL_TILE *tile = &dial->cfg->tiles[i];
  if (tile->label) {
    snprintf(out, cap, "%s", tile->label);
  }

  else if (tile->kind == CTUI_WM_DIAL_APP) {
    const CTUI_WM_APP *app = tile_app(dial, tile);
    snprintf(out, cap, "%s", app ? app->name : tile->app);
  }

  else if (tile->kind == CTUI_WM_DIAL_RUN) {
    snprintf(out, cap, "%s", tile->run);
  }

  else {
    ctui_wm_dial_tilde(dial->home, tile->dir, out, cap);
  }
}

/* how well needle matches a tile (0: not): its label, else its parts */
static int tile_match(const CTUI_WM_DIAL *dial, int i, const char *needle) {
  const CTUI_WM_DIAL_TILE *tile = &dial->cfg->tiles[i];
  char label[1024];

  ctui_wm_dial_tile_label(dial, i, label, sizeof label);
  if (strncasecmp(label, needle, strlen(needle)) == 0) {
    return 3;
  }

  if (strcasestr(label, needle)) {
    return 2;
  }

  const char *parts[] = {tile->dir, tile->app, tile->run};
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

static void row_add(CTUI_WM_DIAL *dial, CTUI_WM_DIAL_ROW_KIND kind, int index,
                    int digit) {
  if (dial->row_count < CTUI_WM_DIAL_ROWS) {
    dial->rows[dial->row_count++] = (CTUI_WM_DIAL_ROW){kind, index, -1, digit};
  }
}

/* tile's folders as rows: those whose shown path matches needle (all for
 * ""), keyed by digit when keyed */
static void progdir_rows(CTUI_WM_DIAL *dial, int tile, const char *needle,
                         int keyed) {
  int idx[DIAL_PROG_DIRS];
  int count = tile_dirs(dial, tile, idx);
  int row_count = 0;

  for (int i = 0; i < count && dial->row_count < CTUI_WM_DIAL_ROWS; i++) {
    char shown[4096];
    ctui_wm_dial_tilde(dial->home, dial->progs.d[idx[i]].path, shown,
                       sizeof shown);

    if (*needle && !strcasestr(shown, needle)) {
      continue;
    }

    dial->rows[dial->row_count++] = (CTUI_WM_DIAL_ROW){
        CTUI_WM_DIAL_ROW_PROGDIR, idx[i], tile, keyed ? ++row_count : -1};
  }
}

/* the i-th digit key: 1..9, then 0; -1 past ten */
static int digit_key(int i) { return i < 9 ? i + 1 : i == 9 ? 0 : -1; }

void ctui_wm_dial_filter(CTUI_WM_DIAL *dial, const char *input) {
  dial->row_count = dial->tile_rows = dial->prog_rows = dial->dir_rows = 0;
  while (*input == ' ') {
    input++;
  }

  int recent = dial->cfg ? dial->cfg->recent : 8;
  int tiles = dial->cfg ? dial->cfg->tile_count : 0;

  if (dial->open >= 0 && dial->open < tiles) {
    /* a tile opened: its folders (the line filters them), then itself,
     * which runs here */
    progdir_rows(dial, dial->open, input, 1);
    dial->prog_rows = dial->row_count;

    if (asks(dial, dial->open)) {
      /* a workspace's folder: the recent ones too */
      for (int i = 0; i < dial->dirs.count && dial->row_count < 9; i++) {
        int dup = 0;
        for (int r = 0; r < dial->prog_rows && !dup; r++) {
          dup = strcmp(dial->progs.d[dial->rows[r].index].path,
                       dial->dirs.d[i].path) == 0;
        }

        char shown[4096];
        ctui_wm_dial_tilde(dial->home, dial->dirs.d[i].path, shown,
                           sizeof shown);

        if (!dup && (!*input || strcasestr(shown, input))) {
          row_add(dial, CTUI_WM_DIAL_ROW_DIR, i, dial->row_count + 1);
        }
      }

      dial->dir_rows = dial->row_count - dial->prog_rows;
    }

    row_add(dial, CTUI_WM_DIAL_ROW_TILE, dial->open, 0);
    return;
  }

  if (!*input) {
    for (int i = 0; i < tiles; i++) {
      row_add(dial, CTUI_WM_DIAL_ROW_TILE, i, digit_key(i));
    }

    dial->tile_rows = dial->row_count;
    for (int i = 0; i < dial->dirs.count && i < recent; i++) {
      row_add(dial, CTUI_WM_DIAL_ROW_DIR, i, digit_key(i));
    }

    dial->dir_rows = dial->row_count - dial->tile_rows;
    return;
  }

  /* the line has arguments: only the launcher's completion fits it */
  int words = strpbrk(input, " \t") != NULL;
  for (int pass = 3; pass >= 1 && !words; pass--) {
    for (int i = 0; i < tiles; i++) {
      if (tile_match(dial, i, input) == pass) {
        row_add(dial, CTUI_WM_DIAL_ROW_TILE, i, digit_key(i));
      }
    }
  }

  dial->tile_rows = dial->row_count;
  /* a matched tile's program's folders right after the tiles: typing
   * "claude" offers "claude in ..." */
  for (int r = 0; r < dial->tile_rows; r++) {
    char prog[256];
    if (dial->cfg->tiles[dial->rows[r].index].kind != CTUI_WM_DIAL_WORKSPACE &&
        ctui_wm_dial_tile_prog(dial, dial->rows[r].index, prog, sizeof prog) &&
        strncasecmp(prog, input, strlen(input)) == 0) {
      progdir_rows(dial, dial->rows[r].index, "", 0);
    }
  }

  dial->prog_rows = dial->row_count - dial->tile_rows;
  int shown = 0;

  for (int pass = 3; pass >= 1 && !words; pass--) {
    for (int i = 0; i < dial->dirs.count && shown < recent; i++) {
      char shown_as[4096]; /* as shown: home's own path isn't matched */
      ctui_wm_dial_tilde(dial->home, dial->dirs.d[i].path, shown_as,
                         sizeof shown_as);

      if (dir_match(shown_as, input) == pass) {
        row_add(dial, CTUI_WM_DIAL_ROW_DIR, i, -1);
        shown++;
      }
    }
  }

  dial->dir_rows = dial->row_count - dial->tile_rows - dial->prog_rows;
  if (dial->l) {
    int zsh = dial->zsh_rows && words;
    dial->l->zsh = zsh; /* zsh's rows take the place of the paths */
    ctui_wm_launcher_complete(dial->l, input);

    if (zsh) {
      ctui_wm_launcher_add_zsh(dial->l, input, dial->zsh_rows);
    }

    dial->l->zsh = 0;
    for (int i = 0; i < dial->l->cand_count; i++) {
      row_add(dial, CTUI_WM_DIAL_ROW_CAND, i, -1);
    }
  }
}

int ctui_wm_dial_key_row(const CTUI_WM_DIAL *dial, int digit, int alt) {
  for (int i = 0; i < dial->row_count; i++) {
    const CTUI_WM_DIAL_ROW *row = &dial->rows[i];
    if (row->key == digit &&
        (alt ? row->kind == CTUI_WM_DIAL_ROW_DIR
             : row->kind == CTUI_WM_DIAL_ROW_TILE ||
                   row->kind == CTUI_WM_DIAL_ROW_PROGDIR ||
                   (dial->open >= 0 && row->kind == CTUI_WM_DIAL_ROW_DIR))) {
      return i;
    }
  }

  return -1;
}

/* `text` single-quoted for a POSIX shell (and fish: no backslash inside) */
static void quote(CTUI_BUF *buf, const char *text) {
  ctui_buf_add(buf, "'", 1);
  for (; *text; text++) {
    if (*text == '\'') {
      ctui_buf_add(buf, "'\\''", 4);
    }

    else {
      ctui_buf_add(buf, text, 1);
    }
  }

  ctui_buf_add(buf, "'", 1);
}

static int is_dir(const char *path) {
  struct stat file_info;
  return stat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode);
}

/* an app: a terminal one runs here as a line, the rest elsewhere */
static CTUI_WM_DIAL_ACT_KIND app_act(const CTUI_WM_DIAL *dial,
                                     const CTUI_WM_APP *app,
                                     CTUI_WM_DIAL_ACT *act) {
  if (!app->terminal) {
    /* elsewhere: the shell left here */
    snprintf(act->cwd, sizeof act->cwd, "%s",
             dial->here ? dial->here : dial->home);
    snprintf(act->arg, sizeof act->arg, "%s", app->id);
    return act->kind = CTUI_WM_DIAL_GUI;
  }

  char **argv = ctui_wm_apps_argv(app);
  if (!argv || !argv[0]) {
    ctui_wm_apps_argv_free(argv);
    return act->kind = CTUI_WM_DIAL_NONE;
  }

  CTUI_BUF buf = {0};
  for (int i = 0; argv[i]; i++) {
    if (i) {
      ctui_buf_add(&buf, " ", 1);
    }

    quote(&buf, argv[i]);
  }

  ctui_wm_apps_argv_free(argv);
  int fits = buf.len < sizeof act->arg;

  snprintf(act->arg, sizeof act->arg, "%s", fits ? buf.s : "");
  free(buf.s);
  return act->kind = fits ? CTUI_WM_DIAL_LINE : CTUI_WM_DIAL_NONE;
}

/* `workspace` with its asked folder (NULL: none asked: here) into a */
static CTUI_WM_DIAL_ACT_KIND ws_act(const CTUI_WM_DIAL *dial,
                                    const CTUI_WM_DIAL_WS *workspace,
                                    const char *asked, CTUI_WM_DIAL_ACT *act) {
  const char *here = dial->here ? dial->here : dial->home;
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "%s", workspace->layout);
  for (int k = 0; k < workspace->pane_count; k++) {
    const char *dir = workspace->panes[k].dir;
    const char *run = workspace->panes[k].run;
    char where[4096];

    if (!dir || strcmp(dir, "ask") == 0) {
      snprintf(where, sizeof where, "%s", asked ? asked : here);
    }

    else {
      ctui_wm_dial_expand(dial->home, here, dir, where, sizeof where);
    }

    if (k == 0) {
      /* the dial's own pane: it execs this */
      snprintf(act->cwd, sizeof act->cwd, "%s", where);
      snprintf(act->arg, sizeof act->arg, "%s", run ? run : "");
      act->kind = run ? CTUI_WM_DIAL_LINE : CTUI_WM_DIAL_SHELL;
      continue;
    }

    ctui_buf_printf(&buf, "\t%s\t%s", where, run ? run : "");
  }

  int fits = buf.len < sizeof act->ws;
  snprintf(act->ws, sizeof act->ws, "%s", fits ? buf.s : "");
  free(buf.s);

  return fits ? act->kind : (act->kind = CTUI_WM_DIAL_NONE);
}

CTUI_WM_DIAL_ACT_KIND ctui_wm_dial_accept(const CTUI_WM_DIAL *dial,
                                          const char *input, int row,
                                          CTUI_WM_DIAL_ACT *act) {
  *act = (CTUI_WM_DIAL_ACT){.kind = CTUI_WM_DIAL_SHELL};
  const char *here = dial->here ? dial->here : dial->home;

  snprintf(act->cwd, sizeof act->cwd, "%s", here);
  if (row >= 0 && row < dial->row_count) {
    const CTUI_WM_DIAL_ROW *dial_row = &dial->rows[row];
    /* a workspace: its own tile (its folder here), or a folder picked for
     * it while it's open */
    int want_tile = dial_row->kind == CTUI_WM_DIAL_ROW_TILE ? dial_row->index
                    : dial_row->kind == CTUI_WM_DIAL_ROW_PROGDIR
                        ? dial_row->tile
                    : dial_row->kind == CTUI_WM_DIAL_ROW_DIR ? dial->open
                                                             : -1;

    if (want_tile >= 0 &&
        dial->cfg->tiles[want_tile].kind == CTUI_WM_DIAL_WORKSPACE) {
      const char *asked = dial_row->kind == CTUI_WM_DIAL_ROW_PROGDIR
                              ? dial->progs.d[dial_row->index].path
                          : dial_row->kind == CTUI_WM_DIAL_ROW_DIR
                              ? dial->dirs.d[dial_row->index].path
                              : NULL;
      return ws_act(dial,
                    &dial->cfg->workspaces[dial->cfg->tiles[want_tile].ws],
                    asked, act);
    }

    if (dial_row->kind == CTUI_WM_DIAL_ROW_DIR) {
      snprintf(act->cwd, sizeof act->cwd, "%s",
               dial->dirs.d[dial_row->index].path);
      return act->kind;
    }

    if (dial_row->kind == CTUI_WM_DIAL_ROW_TILE ||
        dial_row->kind == CTUI_WM_DIAL_ROW_PROGDIR) {
      int tile = dial_row->kind == CTUI_WM_DIAL_ROW_TILE ? dial_row->index
                                                         : dial_row->tile;
      const CTUI_WM_DIAL_TILE *dial_tile = &dial->cfg->tiles[tile];

      if (dial_row->kind == CTUI_WM_DIAL_ROW_PROGDIR) {
        snprintf(act->cwd, sizeof act->cwd, "%s",
                 dial->progs.d[dial_row->index].path);
      }

      else if (dial_tile->dir) {
        ctui_wm_dial_expand(dial->home, here, dial_tile->dir, act->cwd,
                            sizeof act->cwd);
      }

      if (dial_tile->kind == CTUI_WM_DIAL_APP) {
        const CTUI_WM_APP *app = tile_app(dial, dial_tile);
        return app ? app_act(dial, app, act) : (act->kind = CTUI_WM_DIAL_NONE);
      }

      if (dial_tile->kind == CTUI_WM_DIAL_RUN) {
        snprintf(act->arg, sizeof act->arg, "%s", dial_tile->run);
        act->kind = CTUI_WM_DIAL_LINE;
      }

      return act->kind;
    }
  }

  if (!dial->l) {
    if (*input) {
      snprintf(act->arg, sizeof act->arg, "%s", input);
      act->kind = CTUI_WM_DIAL_LINE;
    }

    return act->kind;
  }

  int sel = row >= 0 && row < dial->row_count &&
                    dial->rows[row].kind == CTUI_WM_DIAL_ROW_CAND
                ? dial->rows[row].index
                : -1;
  char arg[4096];

  switch (ctui_wm_launcher_accept(dial->l, input, sel, arg, sizeof arg)) {
  case CTUI_WM_RUN_NONE:
    return act->kind; /* an empty line: the shell here */
  case CTUI_WM_RUN_APP: {
    const CTUI_WM_APP *app = ctui_wm_apps_find(&dial->l->apps, arg);
    return app ? app_act(dial, app, act) : (act->kind = CTUI_WM_DIAL_NONE);
  }

  case CTUI_WM_RUN_LINE:
    snprintf(act->arg, sizeof act->arg, "%s", arg);
    return act->kind = CTUI_WM_DIAL_LINE;
  case CTUI_WM_RUN_OPEN:
    if (is_dir(arg)) {
      snprintf(act->cwd, sizeof act->cwd, "%s", arg);
      return act->kind = CTUI_WM_DIAL_SHELL;
    }

    snprintf(act->arg, sizeof act->arg, "%s", arg);
    return act->kind = CTUI_WM_DIAL_OPEN;
  case CTUI_WM_RUN_SEARCH:
    /* arg is the line as the history keeps it; its URL again from it */
    if (ctui_wm_launcher_search(dial->l, arg, NULL, act->url, sizeof act->url,
                                act->arg, sizeof act->arg) == 0) {
      return act->kind = CTUI_WM_DIAL_NONE;
    }

    return act->kind = CTUI_WM_DIAL_SEARCH;
  }

  return act->kind;
}

void ctui_wm_dial_argv(const char *shell, const CTUI_WM_DIAL_ACT *act,
                       char *argv[6]) {
  memset(argv, 0, 6 * sizeof *argv);
  argv[0] = (char *)shell;

  if (act->kind != CTUI_WM_DIAL_LINE) {
    return;
  }

  const char *base = strrchr(shell, '/');
  int fish = strcmp(base ? base + 1 : shell, "fish") == 0;

  argv[1] = "-ic";
  argv[2] = fish ? "eval $argv[2]; exec $argv[1]" : "eval \"$1\"; exec \"$0\"";
  argv[3] = (char *)shell;
  argv[4] = (char *)act->arg;
}
