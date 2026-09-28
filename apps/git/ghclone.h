#ifndef CTUI_WM_GIT_GHCLONE_H
#define CTUI_WM_GIT_GHCLONE_H

#include <stddef.h>

/* ctui-git's GitHub repos cloned into memory: a blobless clone (commits
 * and trees; a file's contents fetched when a diff wants them) with
 * nothing checked out, under the runtime dir (tmpfs), one dir per
 * ctui-git process (ROOT/PID/OWNER/NAME), removed when it quits; a
 * process that died leaves its dir to the next one's sweep. Keeping one
 * clones it again into a real dir, from the one in memory
 * (--reference-if-able + --dissociate: nothing fetched twice), and
 * checks it out. */

/* the clones' root: $XDG_RUNTIME_DIR/ctui-git, else /tmp/ctui-git-UID */
void ctui_wm_gh_clone_root(char *out, size_t cap);

/* a repo's dir: ROOT/PID/OWNER/NAME. 0, or -1 when full_name isn't
 * "owner/name" of the characters GitHub allows (no "..", no more
 * slashes) or it doesn't fit. */
int ctui_wm_gh_clone_dir(const char *root, long pid, const char *full_name,
                         char *out, size_t cap);

/* removes ROOT/PID of each PID alive() says is gone (names that aren't
 * a number are left); the number removed */
int ctui_wm_gh_clone_sweep(const char *root, int (*alive)(long pid));

/* removes dir and everything under it (links not followed): 0, or -1
 * (errno) at the first thing it couldn't remove; a dir not there is 0 */
int ctui_wm_gh_rmtree(const char *dir);

/* the arguments after "git" (argv: 12 slots, NULL-terminated): the
 * clone into memory of url, and the keep of the clone in from as dest.
 * -1 when url isn't https:// or a path is empty. */
int ctui_wm_gh_clone_args(const char *url, const char *dir, const char **argv);
int ctui_wm_gh_keep_args(const char *url, const char *from, const char *dest,
                         const char **argv);

/* ask before cloning: GitHub's size (KB, the whole history with every
 * file's contents: a blobless clone is a fraction) past 256 MB, or past
 * half the space free */
int ctui_wm_gh_clone_big(long long size_kb, unsigned long long free_bytes);

/* git's stderr's end (--progress: lines ended by \r or \n): its last
 * line, for the progress ("Receiving objects:  45% (…)") */
void ctui_wm_git_last_line(const char *tail, char *out, size_t cap);
/* why it failed: the last "fatal: " or "error: " line (without it), else
 * the last line */
void ctui_wm_git_fail_line(const char *tail, char *out, size_t cap);

#endif
