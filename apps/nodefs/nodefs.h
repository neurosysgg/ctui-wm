#ifndef CTUI_WM_NODEFS_H
#define CTUI_WM_NODEFS_H

#include "node/node.h"
#include "json/buf.h"

#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

/* ctui-nodefs: the files over the apps' control nodes (ctui's node/node.h,
 * notes/nodes.md). This is its logic, without the kernel: the tree, the
 * apps' lines on their sockets, and what each file operation does. The
 * FUSE glue (ui/) turns requests into these calls and NF_GLUE's callbacks
 * back into replies; the tests drive the same calls with fakes.
 *
 *   /                  root
 *     by-name/NAME  -> ../PID   (single-instance apps only)
 *     events            every app's changes, paths with their PID
 *     PID/              one per connected app
 *       name events batch
 *       the app's nodes, directories implied by their paths
 *
 * Requests that can't be answered at once (a write waits for its owner's
 * ack, a read of an empty events file for an event) are kept as the
 * glue's opaque req and answered through NF_GLUE later. */

typedef enum {
  NF_DIR,    /* root, by-name, a PID, a directory a path implies */
  NF_NODE,   /* an app's node */
  NF_NAME,   /* PID/name */
  NF_EVENTS, /* /events, PID/events */
  NF_BATCH,  /* PID/batch */
  NF_LINK,   /* by-name/NAME */
} NF_KIND;

typedef struct NF_ENTRY NF_ENTRY;
typedef struct NF_PROC NF_PROC;
typedef struct NF_OPEN NF_OPEN;
typedef struct NODEFS NODEFS;

struct NF_ENTRY {
  NF_KIND kind;
  NODEFS *fs;
  NF_ENTRY *all_prev, *all_next; /* every entry, freed or not by the kernel
                                    when the daemon goes (fs->all) */
  char *name;
  NF_ENTRY *parent; /* NULL: the root, or taken out of the tree */
  NF_ENTRY **kids;  /* NF_DIR: by name (strcmp) */
  int nkids, kids_cap;
  NF_PROC *proc;       /* the app it belongs to (NULL: the daemon's) */
  uint64_t nlookup;    /* the kernel's references */
  uint64_t generation; /* FUSE's, for an ino a freed entry had */
  int dead;            /* out of the tree: kept for the kernel / opens */
  struct timespec mtime;
  NF_OPEN *opens; /* the files open on it */
  /* NF_NODE */
  uint32_t id;
  CTUI_NODE_TYPE *type;
  char *text;          /* its value as read, without the newline */
  CTUI_NODE_VALUE val; /* parsed from text (STRING: val.s = text) */
  uint64_t gen;        /* bumped by every change */
  /* NF_LINK */
  char *link;
};

struct NF_OPEN {
  NF_ENTRY *e;
  NF_OPEN *next, *prev; /* on e->opens */
  int flags;            /* open(2)'s */
  uint64_t gen_read;    /* the node's gen its last read saw */
  CTUI_BUF snap;        /* what reads at an offset serve */
  CTUI_BUF reply;       /* a trigger's reply / a batch's error */
  off_t reply_at;       /* where it starts: the offset its write left
                           (exec 3<>f; echo x >&3; read r <&3): past
                           the write when it went through */
  CTUI_BUF queue;       /* NF_EVENTS: lines not read yet */
  size_t queue_off;
  int lost;     /* NF_EVENTS: overflowed, "lost" queued */
  void *poll;   /* the glue's poll handle, until it fires */
  void *parked; /* NF_EVENTS: a read waiting for a line */
  size_t parked_size;
};

/* an app's connection */
struct NF_PROC {
  int fd;
  pid_t pid;
  char *name; /* NULL until its hello */
  int single;
  NF_ENTRY *dir, *events, *link;
  NF_ENTRY **by_id; /* its nodes by their ids, ascending */
  int n, cap;
  CTUI_BUF in, out;
  size_t out_off;
  int depth; /* in a begin: lines held until the commit */
  char **held;
  int nheld, held_cap;
  size_t held_bytes;
  int broken; /* its socket failed: drop it (the loop does) */
};

/* how the logic answers kept requests */
typedef struct {
  void (*reply_write)(void *req, size_t count, void *user);
  void (*reply_err)(void *req, int err, void *user);
  void (*reply_buf)(void *req, const char *text, size_t len, void *user);
  /* the poll handle fired: the glue notifies and lets it go */
  void (*notify_poll)(void *poll_handle, void *user);
  void (*drop_poll)(void *poll_handle, void *user);
} NF_GLUE;

typedef struct {
  uint64_t id;
  void *req;
  NF_OPEN *open;
  NF_PROC *proc;
  int64_t deadline_ms;
  size_t size;      /* what the write's reply says */
  int *batch_lines; /* a batch: the file's line of each write */
  int nbatch;
} NF_PENDING;

struct NODEFS {
  NF_ENTRY *root, *by_name, *events;
  NF_ENTRY *all;
  NF_PROC **procs;
  int nprocs, procs_cap;
  NF_PENDING *pend;
  int npend, pend_cap;
  uint64_t next_req;
  const NF_GLUE *glue;
  void *glue_user;
  int64_t (*now_ms)(void);
  int64_t write_timeout_ms; /* 2000 */
  size_t queue_max;         /* an events reader's, 64 KiB */
  uid_t uid;
  gid_t gid;
};

/* the root and its fixed entries; NULL when out of memory */
NODEFS *nodefs_new(const NF_GLUE *glue, void *glue_user);
void nodefs_free(NODEFS *nodefs);

/* --- the apps ------------------------------------------------------------ */

/* a connection accepted (pid and uid from SO_PEERCRED): NULL when it's
 * refused -- another uid, a pid already connected (logged) */
NF_PROC *nodefs_proc_add(NODEFS *nodefs, int fd, pid_t pid, uid_t uid);
/* the connection went: its directory, alias and nodes gone, its pending
 * writes answered EIO */
void nodefs_proc_remove(NODEFS *nodefs, NF_PROC *proc);
/* bytes read from `proc`'s socket: its lines handled. -1 when `proc` must be
 * dropped (a line too long, too much held in a begin) */
int nodefs_proc_input(NODEFS *nodefs, NF_PROC *proc, const char *buf,
                      size_t len);
/* one line (no newline): what nodefs_proc_input() runs per line; -1
 * when `proc` must be dropped */
int nodefs_proc_line(NODEFS *nodefs, NF_PROC *proc, const char *line);
NF_PROC *nodefs_proc_of_fd(const NODEFS *nodefs, int fd);
/* sends what waits for p's socket; 1 while some still waits (poll it for
 * writing) */
int nodefs_proc_flush(NODEFS *nodefs, NF_PROC *proc);

/* writes past their deadline answered ETIMEDOUT; ms to the next deadline
 * (-1: none) */
int nodefs_tick(NODEFS *nodefs);

/* --- the files ----------------------------------------------------------- */

NF_ENTRY *nodefs_lookup(NODEFS *nodefs, NF_ENTRY *dir, const char *name);
void nodefs_forget(NODEFS *nodefs, NF_ENTRY *entry, uint64_t count);
void nodefs_stat(const NODEFS *nodefs, const NF_ENTRY *entry,
                 struct stat *file_info);
/* a directory's i-th entry, NULL past the last */
NF_ENTRY *nodefs_dir_entry(const NF_ENTRY *dir, int i);

/* 0 with *out, or an errno */
int nodefs_open(NODEFS *nodefs, NF_ENTRY *entry, int flags, NF_OPEN **out);
void nodefs_release(NODEFS *nodefs, NF_OPEN *opened);
/* 1 with *text_at, *len (pointing into `opened`; len 0 = EOF), 0 when req was
 * kept (an empty events file: answered by reply_buf later), or -errno */
int nodefs_read(NODEFS *nodefs, NF_OPEN *opened, off_t off, size_t size,
                void *req, const char **text_at, size_t *len);
/* 1 when done (reply size: an empty batch), 0 when req was kept (the
 * owner answers), or -errno */
int nodefs_write(NODEFS *nodefs, NF_OPEN *opened, const char *buf, size_t size,
                 off_t off, void *req);
/* what poll(2) reports now; `poll_handle` kept to fire later when nothing is
 * ready (NULL: only asking) */
unsigned nodefs_poll(NODEFS *nodefs, NF_OPEN *opened, void *poll_handle);
/* a kept request's caller gave up: answered EINTR */
void nodefs_interrupt(NODEFS *nodefs, void *req);

/* e's xattrs: the names, NUL after each (list), or one's value: 0 or
 * ENODATA */
void nodefs_xattr_list(const NF_ENTRY *entry, CTUI_BUF *buf);
int nodefs_xattr_get(const NF_ENTRY *entry, const char *name, CTUI_BUF *buf);

#endif
