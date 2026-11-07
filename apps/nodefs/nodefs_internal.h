#ifndef CTUI_WM_NODEFS_INTERNAL_H
#define CTUI_WM_NODEFS_INTERNAL_H

/* what nodefs_tree.c, nodefs_owner.c and nodefs_files.c share */

#include "nodefs.h"

#define NF_LOG "[CTUI_WM:NODEFS]"

NF_ENTRY *nodefs_entry_new(NODEFS *fs, NF_KIND kind, const char *name,
                           NF_PROC *p);
/* e into dir (by name): 0, or -1 if the name is taken / out of memory */
int nodefs_dir_insert(NF_ENTRY *dir, NF_ENTRY *e);
NF_ENTRY *nodefs_dir_find(const NF_ENTRY *dir, const char *name);
/* e (and all under it) out of the tree: readers told, freed once nothing
 * holds them */
void nodefs_detach(NODEFS *fs, NF_ENTRY *e);
/* a directory a path implied, gone empty: detached, and its parents up to
 * (not including) stop the same */
void nodefs_prune(NODEFS *fs, NF_ENTRY *dir, const NF_ENTRY *stop);
void nodefs_entry_free_maybe(NF_ENTRY *e);
void nodefs_touch(NF_ENTRY *e);

/* e's path under its app's directory ("volume/sink/level") */
void nodefs_path(const NF_ENTRY *e, CTUI_BUF *b);
/* the entry at path under dir (components split on '/'), NULL if none */
NF_ENTRY *nodefs_walk(const NF_ENTRY *dir, const char *path);

/* a node's value changed (or it went): gen bumped, polls fired */
void nodefs_node_changed(NODEFS *fs, NF_ENTRY *e);
/* "VERB PATH[ VALUE]" to p's events and the root's (with "PID/") */
void nodefs_emit(NODEFS *fs, NF_PROC *p, const char *verb, const char *path,
                 const char *value);
/* a root-only line: "new PID" / "del PID" */
void nodefs_emit_root(NODEFS *fs, const char *verb, const char *what);
/* the opens on an entry that went: polls fired, waiting reads at EOF */
void nodefs_opens_gone(NODEFS *fs, NF_ENTRY *e);

/* a kept write */
NF_PENDING *nodefs_pending_add(NODEFS *fs, NF_PROC *p, NF_OPEN *o, void *req,
                               size_t size);
void nodefs_pending_drop(NODEFS *fs, NF_PENDING *pd);
/* a line onto p's socket (the newline added) */
void nodefs_proc_send(NODEFS *fs, NF_PROC *p, const CTUI_BUF *line);

#endif
