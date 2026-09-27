#ifndef CTUI_WM_FILES_OPS_H
#define CTUI_WM_FILES_OPS_H

#include <limits.h>
#include <stddef.h>
#include <sys/types.h>
#include <time.h>

/* ctui-files' operations: new folders and renames (quick, done in place),
 * the clipboard's formats (what nautilus and dolphin put there), the
 * trash (the freedesktop spec: the same trash nautilus shows), and the
 * job that copies, moves, trashes or deletes in a child process, telling
 * the app its progress and asking it about conflicts. */

/* --- names --- */

/* 0 if name can be a new entry's name, else EINVAL (empty, ".", "..",
 * a '/') or ENAMETOOLONG */
int ctui_wm_files_name_check(const char *name);

/* dir/name as a new directory: 0 or -errno */
int ctui_wm_files_mkdir(const char *dir, const char *name);

/* dir/from renamed to dir/to, never over something: 0 or -errno (-EEXIST
 * when to is taken) */
int ctui_wm_files_rename(const char *dir, const char *from, const char *to);

/* a name like name that nothing in dir has: "a (2).txt", "a (3).txt", ...
 * or, with copy, "a (copy).txt", "a (copy 2).txt", ... (the extension
 * kept, for a file) */
void ctui_wm_files_free_name(const char *dir, const char *name, int is_dir,
                             int copy, char *out, size_t cap);

/* --- the clipboard --- */

enum { CTUI_WM_FILES_COPY, CTUI_WM_FILES_CUT };

typedef struct {
  int op;       /* CTUI_WM_FILES_COPY / _CUT */
  char **paths; /* absolute */
  int count;
} CTUI_WM_FILES_CLIP;

/* a path as a file:// URI ("%20" for a blank, ...) */
void ctui_wm_files_uri(const char *path, char *out, size_t cap);

/* the formats, malloc'd: x-special/gnome-copied-files ("copy\nfile://..."),
 * text/uri-list ("file://...\r\n" each) and text/plain (a path a line) */
char *ctui_wm_files_clip_gnome(const CTUI_WM_FILES_CLIP *c);
char *ctui_wm_files_clip_uris(const CTUI_WM_FILES_CLIP *c);
char *ctui_wm_files_clip_text(const CTUI_WM_FILES_CLIP *c);

/* the local files in text: gnome-copied-files (gnome = 1: its first line
 * says copy or cut) or a URI list (op left as it was). 0 with c filled,
 * -1 if it names no local file */
int ctui_wm_files_clip_parse(CTUI_WM_FILES_CLIP *c, const char *text,
                             int gnome);
void ctui_wm_files_clip_free(CTUI_WM_FILES_CLIP *c);

/* --- the trash --- */

/* where path goes to be trashed: home_trash ($XDG_DATA_HOME/Trash) when
 * it's on the same file system, else the top of its own file system's
 * .Trash/UID (a sticky, shared .Trash) or .Trash-UID. Created as needed.
 * 0 (home) or 1 (a top directory; *top is it), -errno if there's none */
int ctui_wm_files_trash_dir(const char *path, const char *home_trash,
                            char *out, size_t cap, char *top, size_t topcap);

/* moves path into its trash with a .trashinfo (Path, DeletionDate at
 * now): 0, or -errno (the file stays) */
int ctui_wm_files_trash(const char *path, const char *home_trash,
                        time_t now);

/* trash's (a trash directory: files/, info/) record of name: the path it
 * came from (absolute) and when. 0, or -1 without a readable .trashinfo */
int ctui_wm_files_trash_info(const char *trash, const char *name, char *path,
                             size_t cap, time_t *deleted);

/* name back where it came from (its folder made again if gone; a taken
 * name gets a free one, "a (2).txt"), its .trashinfo removed. 0 with the
 * path it went to in out, or -errno */
int ctui_wm_files_restore(const char *trash, const char *name, char *out,
                          size_t cap);

/* removes .trashinfo files whose entry in files/ is gone (deleted for good,
 * moved out): how many */
int ctui_wm_files_trash_tidy(const char *trash);

/* whether path is a trash's files/ folder: home_trash's, or a drive's
 * (<top>/.Trash-UID/files, <top>/.Trash/UID/files, UID = uid). 1 with
 * that trash (path without "/files") in trash, else 0 */
int ctui_wm_files_view_trash(const char *path, const char *home_trash,
                             unsigned uid, char *trash, size_t cap);

/* --- the job --- */

enum {
  CTUI_WM_FILES_JOB_COPY,
  CTUI_WM_FILES_JOB_MOVE,
  CTUI_WM_FILES_JOB_TRASH,
  CTUI_WM_FILES_JOB_DELETE,
};

/* a conflict's answers (ctui_wm_files_job_answer()) */
enum {
  CTUI_WM_FILES_REPLACE = 'r',
  CTUI_WM_FILES_REPLACE_ALL = 'R',
  CTUI_WM_FILES_SKIP = 's',
  CTUI_WM_FILES_SKIP_ALL = 'S',
  CTUI_WM_FILES_KEEP = 'k', /* keep both: the new one under a free name */
  CTUI_WM_FILES_CANCEL = 'c',
};

/* what ctui_wm_files_job_read() saw */
enum {
  CTUI_WM_FILES_JOB_NOTHING = 0,
  CTUI_WM_FILES_JOB_PROGRESS,
  CTUI_WM_FILES_JOB_CONFLICT, /* answer it */
  CTUI_WM_FILES_JOB_DONE,     /* the child is gone */
};

typedef struct {
  /* the work: sources (absolute), a destination directory (copy, move) */
  int kind;
  char **srcs;
  int count;
  char dest[PATH_MAX];
  char home_trash[PATH_MAX];
  /* what the child said */
  long long bytes_total, bytes_done;
  int items_total, items_done;
  char current[256];  /* the name being worked on */
  char first[256];    /* the first name made in dest (to select after) */
  int errors;
  char error[512];    /* the first error */
  int conflict;       /* waiting for an answer */
  int conflict_mixed; /* a file against a folder: no replacing */
  char conflict_name[256];
  int cancelled;
  int done;
  /* the child */
  pid_t pid;
  int from_child, to_child;
  char line[1024];
  size_t line_len;
} CTUI_WM_FILES_JOB;

/* forks the child doing j's work; j->from_child is the fd to watch.
 * 0, or -1 */
int ctui_wm_files_job_start(CTUI_WM_FILES_JOB *j);

/* reads what the child said (non-blocking), the latest of it in j */
int ctui_wm_files_job_read(CTUI_WM_FILES_JOB *j);

/* answers a conflict (CTUI_WM_FILES_REPLACE, ...) */
void ctui_wm_files_job_answer(CTUI_WM_FILES_JOB *j, int answer);

/* stops the child: what's done stays done, the file in progress is
 * removed; a job_read() then reports DONE */
void ctui_wm_files_job_cancel(CTUI_WM_FILES_JOB *j);

/* frees srcs and closes the pipes (reaping the child if it's still
 * there) */
void ctui_wm_files_job_free(CTUI_WM_FILES_JOB *j);

/* 0-1000: how far it is (bytes when there are any, else items) */
int ctui_wm_files_job_permille(const CTUI_WM_FILES_JOB *j);

#endif
