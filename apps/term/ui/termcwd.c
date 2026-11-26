/* ctui-term's panes' working directories (term_ui.h): what a shell is in
 * after its `cd`s, read from /proc -- no shell hook, any shell. New tabs
 * and splits start there, and with --blank (the dial on) each new one
 * goes into the recent folders (launcher/dirs.h) the dial and the Meta
 * launcher offer. */
/* readlink is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "term_ui.h"

#include "launcher/dirs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* the directory pid is in, into out; 0, or -1 (gone, a zombie) */
static int proc_cwd(pid_t pid, char *out, size_t cap) {
  char link[64];
  snprintf(link, sizeof link, "/proc/%ld/cwd", (long)pid);
  ssize_t n = readlink(link, out, cap - 1);
  if (n <= 0 || out[0] != '/') {
    return -1;
  }
  out[n] = '\0';
  return 0;
}

void term_ui_cwd_refresh(TERM_UI *ui, CTUI_WM_TERM_PANE *p) {
  TERM_PANE *tp = p ? p->data : NULL;
  if (!tp || tp->fd < 0) {
    return;
  }
  char cwd[4096];
  /* the program in front (an editor started from the shell), else the
   * shell itself */
  pid_t fg = tcgetpgrp(tp->fd);
  if ((fg <= 0 || proc_cwd(fg, cwd, sizeof cwd) != 0) &&
      (tp->pid <= 0 || proc_cwd(tp->pid, cwd, sizeof cwd) != 0)) {
    return;
  }
  if (!p->cwd || strcmp(p->cwd, cwd) != 0) {
    free(p->cwd);
    p->cwd = strdup(cwd);
  }
  if (!ui->blank[0] || !ui->dirs_file[0]) {
    return;
  }
  if (!tp->noted || strcmp(tp->noted, cwd) != 0) {
    free(tp->noted);
    tp->noted = strdup(cwd);
    int rc = ctui_wm_dirs_note(ui->dirs_file, cwd, (long)time(NULL));
    ctui_logf(rc == 0 ? E_INF : E_WRN,
              "[CTUI_WM:TERM] - pane %d in %s%s @ tick %d\n", tp->id, cwd,
              rc == 0 ? "" : ": not noted", ctui_tick_advance());
  }
}

void term_ui_cwd_focused(TERM_UI *ui) {
  term_ui_cwd_refresh(ui, ctui_wm_term_mux_focused(&ui->mux));
}

void term_ui_cwd_tick(TERM_UI *ui) {
  if (++ui->cwd_ticks % TERM_CWD_TICKS) {
    return;
  }
  for (int k = 0; k < ui->mux.tab_count; k++) {
    CTUI_WM_TERM_PANE *ps[TERM_MAX_PLACES];
    int n = ctui_wm_term_mux_panes(ui->mux.tabs[k], ps, TERM_MAX_PLACES);
    for (int i = 0; i < n && i < TERM_MAX_PLACES; i++) {
      term_ui_cwd_refresh(ui, ps[i]);
    }
  }
}
