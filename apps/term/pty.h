#ifndef CTUI_WM_TERM_PTY_H
#define CTUI_WM_TERM_PTY_H

/* A program on a pseudo-terminal for ctui-term's panes: posix_openpt (no
 * -lutil), the child its session leader with the pty as its controlling
 * terminal, TERM / COLORTERM set as a terminal sets them. */

#include <stddef.h>
#include <sys/types.h>

/* argv[0] run (from $PATH) in cwd (NULL: ours) on a rows x cols pty, a cell
 * `cell_w` x `cell_h` pixels (0: unknown); env entries ("K=V", NULL-ended,
 * may be NULL) added. The master's fd (nonblocking, close-on-exec), the child
 * into *pid; -1 on failure (logged) */
int ctui_wm_term_pty_spawn(char *const argv[], const char *cwd,
                           char *const env[], int rows, int cols, int cell_w,
                           int cell_h, pid_t *pid);

/* the pty's size now: the child gets its SIGWINCH. 0, or -1 */
int ctui_wm_term_pty_resize(int fd, int rows, int cols, int cell_w, int cell_h);

/* `len` bytes to the program, as far as the pty takes them now: the count
 * written (short when it's full), -1 once it's gone */
long ctui_wm_term_pty_write(int fd, const void *data, size_t len);

#endif
