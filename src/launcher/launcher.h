#ifndef CTUI_WM_LAUNCHER_H
#define CTUI_WM_LAUNCHER_H

#include "base/sites.h"
#include "launcher/dirs.h"
#include "xdg/apps.h"
#include "json/json.h"

/* The launcher's brains (Tier 1 completion, see HISTORY.md "Phase 6"): given
 * what's typed, the candidates to offer, and what Enter on one of them
 * runs. Plain C over plain data, so the tests drive it directly; the
 * popup (widgets/launchview.h) draws it and the supervisor runs the
 * result.
 *
 * The line is a shell command line; only its first word is special:
 *  - first word, no space typed yet: apps (by name, then generic name,
 *    keywords, id), earlier command lines starting with it, and $PATH
 *    executables starting with it, ranked in tiers and by how often and
 *    recently each was launched. Something starting with / ~ or . is a
 *    path instead (Enter runs an executable file, opens anything else).
 *    An empty line lists the history, most used first.
 *  - after a space: the last word completes as a path (relative ones
 *    against $HOME, where commands run), and earlier lines starting with
 *    the whole input are offered too. Nothing is preselected: Enter runs
 *    the line as typed.
 *    Tier 2: with a zsh running (zcomp.h), zsh's own completion replaces
 *    the paths: ctui_wm_launcher_add_zsh() puts its matches in front.
 *  - a search (sites.h, i6a): `!KEY query` or `? query` (the default
 *    site) always; `KEY query` too when KEY is no command on $PATH, else
 *    the search is only offered (`gh` is GitHub's CLI as well as its
 *    search). The search comes first and is preselected; Enter opens
 *    its results page. Typing `!` lists the sites, a bare KEY offers its
 *    search after the rest. The history keeps it as `!KEY query`.
 *  - the recent folders (dirs.h, notes/dial.md), when the caller loaded
 *    them into `dirs`: a first word matching a folder's last part offers
 *    it as a path (Enter opens it; the supervisor's shift+Enter, a tab
 *    there).
 *
 * The history is the supervisor's (a file in its state dir): one entry
 * per app id or command line, with a launch count and the last launch
 * time. The popup gets a copy on hello. */

typedef enum {
  CTUI_WM_CAND_APP,  /* an app; label = Name */
  CTUI_WM_CAND_LINE, /* a command line from the history */
  CTUI_WM_CAND_EXEC, /* a $PATH executable */
  CTUI_WM_CAND_PATH, /* a file or directory */
  CTUI_WM_CAND_ARG,  /* one of zsh's matches for the last word */
  CTUI_WM_CAND_SITE, /* a search (sites.h); insert = its line */
} CTUI_WM_CAND_KIND;

typedef struct {
  CTUI_WM_CAND_KIND kind;
  char *label;  /* what's shown */
  char *detail; /* shown dimmed after it */
  char *insert; /* the whole input line once this is completed (Tab) */
  int app;      /* APP: index into apps */
  int is_dir;   /* PATH, ARG */
  int is_exec;  /* PATH, ARG: an executable file */
  int score;
} CTUI_WM_CAND;

typedef struct {
  char *key; /* an app id or a command line */
  int app;
  int count;
  long last; /* unix seconds */
} CTUI_WM_HIST;

/* what accepting a candidate (or the bare line) should do */
typedef enum {
  CTUI_WM_RUN_NONE,
  CTUI_WM_RUN_APP,    /* start the app with id `arg` */
  CTUI_WM_RUN_LINE,   /* run the command line `arg` */
  CTUI_WM_RUN_OPEN,   /* xdg-open the absolute path `arg` */
  CTUI_WM_RUN_SEARCH, /* a search: `arg` is its line (`!gh ctui`), which
                         ctui_wm_launcher_search() turns into the URL */
} CTUI_WM_RUN_KIND;

typedef struct {
  CTUI_WM_APPS apps;
  char **execs; /* $PATH executables, sorted, unique */
  int exec_count;
  CTUI_WM_HIST *hist;
  int hist_count, hist_cap;
  int hist_max; /* entries kept, the least used/oldest go first */
  const char *home;
  long now;            /* unix seconds, for ranking */
  int zsh;             /* zsh completes arguments: no Tier 1 paths for them */
  CTUI_WM_SITES sites; /* the searches (empty: none; sites.h loads them) */
  CTUI_WM_DIRS dirs;   /* the recent folders, ranked (empty: none) */

  /* the last ctui_wm_launcher_complete() */
  CTUI_WM_CAND *cands;
  int cand_count;
  int arg_mode; /* the line has arguments: nothing preselected */
  int presel;   /* ... but for this candidate (a search), -1 if none */
} CTUI_WM_LAUNCHER;

void ctui_wm_launcher_init(CTUI_WM_LAUNCHER *launcher);
void ctui_wm_launcher_free(CTUI_WM_LAUNCHER *launcher);

/* lists the executables in path_env's dirs (NULL = $PATH) */
void ctui_wm_launcher_scan_path(CTUI_WM_LAUNCHER *launcher,
                                const char *path_env);

/* recomputes cands (at most CTUI_WM_LAUNCHER_MAX, best first) for input */
#define CTUI_WM_LAUNCHER_MAX 200
void ctui_wm_launcher_complete(CTUI_WM_LAUNCHER *launcher, const char *input);

/* where input's last word starts (leading blanks skipped), -1 while it's
 * still the first word: the line has arguments */
int ctui_wm_launcher_arg_start(const char *input);

/* Tier 2: puts zsh's rows (zcomp.h) for input's last word in front of
 * the candidates ctui_wm_launcher_complete(`launcher`, input) left, groups in
 * zsh's order (each sorted unless zsh said not to), duplicates dropped.
 * Only for a line with arguments. */
void ctui_wm_launcher_add_zsh(CTUI_WM_LAUNCHER *launcher, const char *input,
                              const char *rows);

/* Tab with candidate sel (-1 = none selected) for input: writes the new
 * input into out. With none selected, the candidates' longest common
 * insert (if it's longer than input), else the only candidate's. Returns
 * 1 if out differs from input. */
int ctui_wm_launcher_tab(const CTUI_WM_LAUNCHER *launcher, const char *input,
                         int sel, char *out, size_t cap);

/* Enter with candidate sel (-1 = the line as typed): what to run, the
 * argument (app id, line or path) written into arg */
CTUI_WM_RUN_KIND ctui_wm_launcher_accept(const CTUI_WM_LAUNCHER *launcher,
                                         const char *input, int sel, char *arg,
                                         size_t cap);

/* line (as typed or as the history keeps it) as a search: 2 if it is
 * one (`!KEY ...`, `? ...`, `KEY ...` with KEY no command), 1 if it could
 * be (KEY is a command too), 0 if not. For 1 and 2: the site into *site
 * (may be NULL), its URL into url and the line as the history keeps it
 * (`!KEY query`, `? query`) into canon. */
int ctui_wm_launcher_search(const CTUI_WM_LAUNCHER *launcher, const char *line,
                            const CTUI_WM_SITE **site, char *url,
                            size_t url_cap, char *canon, size_t canon_cap);

/* --- the history --- */

/* one more launch of key (app: an app id) at now */
void ctui_wm_launcher_hist_add(CTUI_WM_LAUNCHER *launcher, int app,
                               const char *key, long now);
/* {"history":[{"key","app","count","last"},...]} */
void ctui_wm_launcher_hist_json(const CTUI_WM_LAUNCHER *launcher,
                                CTUI_BUF *out);
/* replaces the history with such an object's; 1 if it had one */
int ctui_wm_launcher_hist_load(CTUI_WM_LAUNCHER *launcher,
                               const CTUI_JSON *obj);
/* the file: read (missing = empty) / written via a temp file */
int ctui_wm_launcher_hist_read(CTUI_WM_LAUNCHER *launcher, const char *path);
int ctui_wm_launcher_hist_write(const CTUI_WM_LAUNCHER *launcher,
                                const char *path);

/* `text` with shell specials backslash-escaped (a leading ~ stays), and back */
void ctui_wm_launcher_escape(const char *text, char *out, size_t cap);
void ctui_wm_launcher_unescape(const char *text, char *out, size_t cap);

#endif
