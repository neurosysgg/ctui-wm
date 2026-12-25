#ifndef CTUI_WM_NODEFS_INTERNAL_H
#define CTUI_WM_NODEFS_INTERNAL_H

/* what nodefs_tree.c, nodefs_owner.c and nodefs_files.c share */

#include "nodefs.h"

#define NF_LOG "[CTUI_WM:NODEFS]"

NF_ENTRY *nodefs_entry_new(NODEFS *nodefs, NF_KIND kind, const char *name,
                           NF_PROC *proc);
/* `entry` into dir (by name): 0, or -1 if the name is taken / out of memory */
int nodefs_dir_insert(NF_ENTRY *dir, NF_ENTRY *entry);
NF_ENTRY *nodefs_dir_find(const NF_ENTRY *dir, const char *name);
/* `entry` (and all under it) out of the tree: readers told, freed once nothing
 * holds them */
void nodefs_detach(NODEFS *nodefs, NF_ENTRY *entry);
/* a directory a path implied, gone empty: detached, and its parents up to
 * (not including) stop the same */
void nodefs_prune(NODEFS *nodefs, NF_ENTRY *dir, const NF_ENTRY *stop);
void nodefs_entry_free_maybe(NF_ENTRY *entry);
void nodefs_touch(NF_ENTRY *entry);

/* e's path under its app's directory ("volume/sink/level") */
void nodefs_path(const NF_ENTRY *entry, CTUI_BUF *buf);
/* the entry at path under dir (components split on '/'), NULL if none */
NF_ENTRY *nodefs_walk(const NF_ENTRY *dir, const char *path);

/* a node's value changed (or it went): gen bumped, polls fired */
void nodefs_node_changed(NODEFS *nodefs, NF_ENTRY *entry);
/* "VERB PATH[ VALUE]" to p's events and the root's (with "PID/") */
void nodefs_emit(NODEFS *nodefs, NF_PROC *proc, const char *verb,
                 const char *path, const char *value);
/* a root-only line: "new PID" / "del PID" */
void nodefs_emit_root(NODEFS *nodefs, const char *verb, const char *what);
/* the opens on an entry that went: polls fired, waiting reads at EOF */
void nodefs_opens_gone(NODEFS *nodefs, NF_ENTRY *entry);

/* a kept write */
NF_PENDING *nodefs_pending_add(NODEFS *nodefs, NF_PROC *proc, NF_OPEN *opened,
                               void *req, size_t size);
void nodefs_pending_drop(NODEFS *nodefs, NF_PENDING *pending);
/* a line onto p's socket (the newline added) */
void nodefs_proc_send(NODEFS *nodefs, NF_PROC *proc, const CTUI_BUF *line);

#endif
