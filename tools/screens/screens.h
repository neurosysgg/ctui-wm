#ifndef SCREENS_H
#define SCREENS_H

/* The apps' screens as C cases (notes/c-harness.md): each tools/screens/
 * APP.c is a table of cases -- step arrays on ctui's pty harness
 * (ctui/tools/harness/harness.h) -- and how a case's fixture is made and
 * its app started. run.c runs them for tools/screens.py:
 *
 *   build/bin/screens APP OUTDIR BIN      ($SCRATCH: fixtures.sh's dir,
 *                                          $ONLY: "case case ...")
 *
 * writing OUTDIR/CASE.txt (the dumps), CASE.style (their colours and
 * attributes: ctui_vt_styles()) and whatever finish() adds, the way
 * tools/screens/APP.sh does. */

#include "harness/harness.h"

#include <stddef.h>

typedef struct {
  const char *name;
  const CTUI_HARNESS_STEP *steps;
  int rows, cols;
  const char *arg; /* the app's to use (ctui-web: the address) */
} SCREENS_CASE;

/* one case's run: what prepare() fills in. Strings it builds go in pool
 * (screens_fmt()), for this case only. */
typedef struct {
  const char *scratch, *out, *bin;
  const char *root;   /* this checkout (tools/mailsink, ...) */
  const char *bindir; /* bin's directory (its plugins/) */
  CTUI_PTY_SPAWN spawn;
  const char *argv[8];
  const char *env[24];
  /* a path in the dumps shown as mask_as (the scratch dir: RUN) */
  const char *mask, *mask_as;
  /* started by screens_bg(): SIGTERMed after the app ends, before
   * finish() */
  int bg[4], nbg;
  char pool[8192];
  size_t used;
  int full; /* pool or env ran out: the case fails */
} SCREENS_RUN;

typedef struct {
  const char *name;
  const SCREENS_CASE *cases; /* ended by a case without a name */
  /* the case's fixture made and run->spawn filled in: 0, else -1 */
  int (*prepare)(const SCREENS_CASE *test_case, SCREENS_RUN *run);
  /* after the app ended: other outputs (NULL: none) */
  void (*finish)(const SCREENS_CASE *test_case, SCREENS_RUN *run);
} SCREENS_APP;

/* printf into run's pool; NULL once it's full */
const char *screens_fmt(SCREENS_RUN *run, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* "NAME=value" (printf-formatted) added to the app's environment */
void screens_env(SCREENS_RUN *run, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* a shell command line (printf-formatted), its exit status */
int screens_sh(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* a shell command line run in the background for this case (a server),
 * exec'd by the shell so the signal reaches it; -1 if it didn't start */
int screens_bg(SCREENS_RUN *run, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* 0 once something accepts on 127.0.0.1:port, -1 after timeout_ms */
int screens_port(int port, int timeout_ms);

extern const SCREENS_APP screens_audio, screens_dial, screens_feeds,
    screens_files, screens_git, screens_mail, screens_settings, screens_top,
    screens_vms, screens_web;

#endif
