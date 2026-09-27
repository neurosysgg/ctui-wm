#ifndef CTUI_WM_ZCOMP_H
#define CTUI_WM_ZCOMP_H

#include <stddef.h>
#include <sys/types.h>

/* The launcher's Tier 2 (HISTORY.md "Phase 6 launcher"): zsh's own completion
 * for a command line, from a headless zsh on a pty. Its rc (written into
 * a dir of ours, zsh runs with ZDOTDIR there and no global rcs) runs
 * compinit and replaces compadd with a function that prints the matches
 * instead of adding them (the zsh-capture-completion technique); Tab is a
 * widget printing \x02 <the line> \x1f <rows> \x03 around complete-word.
 * One zsh answers every query of a popup: ctrl+u clears the line in
 * between, and ctrl+c aborts a query that's still running when the next
 * one comes (so a slow one, like `man ` listing every page, never holds
 * up typing).
 *
 * A row, tab-separated, one per match:
 *   group  sorted  iprefix  prefix  match  suffix  flags  description
 * group: the -J/-V group's name, sorted: 1 unless -V; iprefix: what zsh
 * keeps of the typed word ($IPREFIX, as typed); prefix: -P and -p;
 * suffix: -s; flags: any of Q (already quoted), d (a dir), x (an
 * executable), f (another file), S (a -S suffix follows it: flags end with
 * "S=<suffix>"). launcher.h turns rows into candidates. */

typedef struct {
  pid_t pid;
  int fd;          /* the pty's master side, -1 when zsh isn't running */
  int ready;       /* the rc has run */
  int busy;        /* a query is out */
  char line[1024]; /* the line last asked about */
  int answered;    /* rows are line's answer */
  char *in;        /* read from the pty since the last answer */
  size_t len, cap;
  char *rows; /* the last answer, NUL-terminated (owned) */
} CTUI_WM_ZCOMP;

/* starts zsh in cwd with its rc written into dir (made if missing);
 * 0 if it runs */
int ctui_wm_zcomp_start(CTUI_WM_ZCOMP *z, const char *dir, const char *cwd);

/* asks for the completions at the end of line, aborting the last query
 * if it's still running; -1 if zsh isn't running or isn't ready yet, or
 * if line has a control byte (it reaches zsh as keystrokes) */
int ctui_wm_zcomp_ask(CTUI_WM_ZCOMP *z, const char *line);

/* reads what the pty has (never blocks): 1 when the answer to z->line
 * is complete (in z->rows), 0 not yet, -1 zsh is gone */
int ctui_wm_zcomp_read(CTUI_WM_ZCOMP *z);

/* reads until the rc has run (ask 0) or an answer is complete, for at
 * most timeout_ms (tests; the popup watches z->fd instead): 1, 0 on a
 * timeout, -1 zsh is gone */
int ctui_wm_zcomp_wait(CTUI_WM_ZCOMP *z, int timeout_ms);

void ctui_wm_zcomp_stop(CTUI_WM_ZCOMP *z);

#endif
