/* ctui-term's panes' working directories (term_ui.h): what a shell is in
 * after its `cd`s, read from /proc -- no shell hook, any shell. New tabs
 * and splits start there, and with --blank (the dial on) each new one
 * goes into the recent folders (launcher/dirs.h) the dial and the Meta
 * launcher offer -- and a program that stays in front of a pane's shell
 * for TERM_PROG_MS into the programs' folders ("claude ran here"), which
 * the dial's tiles offer. */
/* readlink is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "term_ui.h"

#include "launcher/dirs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* a program's name: its argv[0]'s last part, an interpreter's script's
 * (node, python, ...: argv[1]'s); 0, or -1 (gone, a shell, nothing) */
static int proc_prog(pid_t pid, char *out, size_t cap) {
  char path[64];
  char buf[4096];
  snprintf(path, sizeof path, "/proc/%ld/cmdline", (long)pid);
  FILE *file = fopen(path, "rb");

  if (!file) {
    return -1;
  }

  size_t got = fread(buf, 1, sizeof buf - 1, file);
  fclose(file);
  buf[got] = '\0';
  static const char *const INTERP[] = {"node", "python", "python3", "bun",
                                       "deno", "ruby",   "perl",    "lua"};
  static const char *const SHELLS[] = {"sh", "bash", "zsh", "fish", "dash"};
  const char *arg = buf;

  for (int k = 0; k < 2 && arg < buf + got; k++) {
    const char *slash = strrchr(arg, '/');
    const char *base = slash ? slash + 1 : arg;

    if (*base == '-') {
      /* a login shell's "-zsh" */
      base++;
    }

    int interp = 0;
    for (size_t i = 0; k == 0 && i < sizeof INTERP / sizeof *INTERP; i++) {
      interp |= strcmp(base, INTERP[i]) == 0;
    }

    const char *next = arg + strlen(arg) + 1;
    if (interp && next < buf + got && *next && *next != '-') {
      arg = next;
      continue;
    }

    for (size_t i = 0; i < sizeof SHELLS / sizeof *SHELLS; i++) {
      if (strcmp(base, SHELLS[i]) == 0) {
        return -1;
      }
    }

    if (!*base) {
      return -1;
    }

    snprintf(out, cap, "%s", base);
    return 0;
  }

  return -1;
}

/* the directory pid is in, into out; 0, or -1 (gone, a zombie) */
static int proc_cwd(pid_t pid, char *out, size_t cap) {
  char link[64];
  snprintf(link, sizeof link, "/proc/%ld/cwd", (long)pid);
  ssize_t got = readlink(link, out, cap - 1);

  if (got <= 0 || out[0] != '/') {
    return -1;
  }

  out[got] = '\0';
  return 0;
}

void term_ui_cwd_refresh(TERM_UI *ui, CTUI_WM_TERM_PANE *pane) {
  TERM_PANE *term_pane = pane ? pane->data : NULL;
  if (!term_pane || term_pane->fd < 0) {
    return;
  }

  char cwd[4096];
  /* the program in front (an editor started from the shell), else the
   * shell itself */
  pid_t fg = tcgetpgrp(term_pane->fd);

  if ((fg <= 0 || proc_cwd(fg, cwd, sizeof cwd) != 0) &&
      (term_pane->pid <= 0 || proc_cwd(term_pane->pid, cwd, sizeof cwd) != 0)) {
    return;
  }

  if (!pane->cwd || strcmp(pane->cwd, cwd) != 0) {
    free(pane->cwd);
    pane->cwd = strdup(cwd);
  }

  if (!ui->blank[0] || !ui->dirs_file[0]) {
    return;
  }

  /* a program in front of the shell: once it has stayed, its folder */
  uint64_t now = (uint64_t)time(NULL) * 1000u;
  if (fg <= 0 || fg == term_pane->pid) {
    term_pane->front = 0;
  }

  else if (fg != term_pane->front) {
    term_pane->front = fg;
    term_pane->front_ms = now;
    term_pane->front_noted = 0;
  }

  else if (!term_pane->front_noted &&
           now - term_pane->front_ms >= TERM_PROG_MS && ui->progs_file[0]) {
    char prog[256];
    term_pane->front_noted = 1;

    if (proc_prog(fg, prog, sizeof prog) == 0) {
      int rc = ctui_wm_dirs_note_prog(ui->progs_file, prog, cwd,
                                      (long)(now / 1000u));
      ctui_logf(rc == 0 ? E_INF : E_WRN,
                "[CTUI_WM:TERM] - pane %d: %s in %s%s @ tick %d\n",
                term_pane->id, prog, cwd, rc == 0 ? "" : ": not noted",
                ctui_tick_advance());
    }
  }

  if (!term_pane->noted || strcmp(term_pane->noted, cwd) != 0) {
    free(term_pane->noted);
    term_pane->noted = strdup(cwd);
    int rc = ctui_wm_dirs_note(ui->dirs_file, cwd, (long)time(NULL));

    ctui_logf(rc == 0 ? E_INF : E_WRN,
              "[CTUI_WM:TERM] - pane %d in %s%s @ tick %d\n", term_pane->id,
              cwd, rc == 0 ? "" : ": not noted", ctui_tick_advance());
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
    CTUI_WM_TERM_PANE *panes[TERM_MAX_PLACES];
    int count = ctui_wm_term_mux_panes(ui->mux.tabs[k], panes, TERM_MAX_PLACES);

    for (int i = 0; i < count && i < TERM_MAX_PLACES; i++) {
      term_ui_cwd_refresh(ui, panes[i]);
    }
  }
}
