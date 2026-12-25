/* ctui-nodefs: the tree -- entries, directories, lookups, attributes */
#define _GNU_SOURCE /* strndup, clock_gettime */

#include "nodefs_internal.h"

#include "ctui.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint64_t g_generation;

void nodefs_touch(NF_ENTRY *entry) {
  clock_gettime(CLOCK_REALTIME, &entry->mtime);
}

NF_ENTRY *nodefs_entry_new(NODEFS *nodefs, NF_KIND kind, const char *name,
                           NF_PROC *proc) {
  NF_ENTRY *entry = calloc(1, sizeof *entry);
  if (!entry || !(entry->name = strdup(name))) {
    free(entry);
    return NULL;
  }

  entry->fs = nodefs;
  entry->all_next = nodefs->all;

  if (nodefs->all) {
    nodefs->all->all_prev = entry;
  }

  nodefs->all = entry;
  entry->kind = kind;
  entry->proc = proc;
  entry->generation = ++g_generation;
  nodefs_touch(entry);

  return entry;
}

static int kid_slot(const NF_ENTRY *dir, const char *name, int *found) {
  int lo = 0;
  int hi = dir->nkids;

  while (lo < hi) {
    int mid = (lo + hi) / 2;
    int order = strcmp(dir->kids[mid]->name, name);

    if (order == 0) {
      *found = 1;
      return mid;
    }

    if (order < 0) {
      lo = mid + 1;
    }

    else {
      hi = mid;
    }
  }

  *found = 0;
  return lo;
}

NF_ENTRY *nodefs_dir_find(const NF_ENTRY *dir, const char *name) {
  if (!dir || dir->kind != NF_DIR) {
    return NULL;
  }

  int found;
  int i = kid_slot(dir, name, &found);
  return found ? dir->kids[i] : NULL;
}

int nodefs_dir_insert(NF_ENTRY *dir, NF_ENTRY *entry) {
  int found;
  int at = kid_slot(dir, entry->name, &found);

  if (found) {
    return -1;
  }

  if (dir->nkids == dir->kids_cap) {
    int cap = dir->kids_cap ? dir->kids_cap * 2 : 8;
    NF_ENTRY **nf_entry = realloc(dir->kids, (size_t)cap * sizeof *nf_entry);

    if (!nf_entry) {
      return -1;
    }

    dir->kids = nf_entry;
    dir->kids_cap = cap;
  }

  memmove(dir->kids + at + 1, dir->kids + at,
          (size_t)(dir->nkids - at) * sizeof *dir->kids);
  dir->kids[at] = entry;
  dir->nkids++;
  entry->parent = dir;
  nodefs_touch(dir);

  return 0;
}

static void dir_take(NF_ENTRY *dir, NF_ENTRY *entry) {
  int found;
  int i = kid_slot(dir, entry->name, &found);

  if (found && dir->kids[i] == entry) {
    memmove(dir->kids + i, dir->kids + i + 1,
            (size_t)(dir->nkids - i - 1) * sizeof *dir->kids);
    dir->nkids--;
    nodefs_touch(dir);
  }

  entry->parent = NULL;
}

static void entry_release(NF_ENTRY *entry) {
  free(entry->name);
  free(entry->kids);
  free(entry->type);
  free(entry->text);
  free(entry->link);
  free(entry);
}

static void entry_free(NF_ENTRY *entry) {
  if (entry->all_prev) {
    entry->all_prev->all_next = entry->all_next;
  }

  else {
    entry->fs->all = entry->all_next;
  }

  if (entry->all_next) {
    entry->all_next->all_prev = entry->all_prev;
  }

  entry_release(entry);
}

void nodefs_entry_free_maybe(NF_ENTRY *entry) {
  if (entry && entry->dead && entry->nlookup == 0 && !entry->opens &&
      entry->nkids == 0) {
    entry_free(entry);
  }
}

static void mark_dead(NODEFS *nodefs, NF_ENTRY *entry) {
  while (entry->nkids) {
    NF_ENTRY *kid = entry->kids[entry->nkids - 1];
    dir_take(entry, kid);
    mark_dead(nodefs, kid);
  }

  entry->dead = 1;
  entry->proc = NULL; /* its app may go before the kernel lets go of `entry` */

  if (entry->kind == NF_NODE) {
    entry->gen++;
  }

  nodefs_opens_gone(nodefs, entry);
  nodefs_entry_free_maybe(entry);
}

void nodefs_detach(NODEFS *nodefs, NF_ENTRY *entry) {
  if (!entry || entry->dead) {
    return;
  }

  if (entry->parent) {
    dir_take(entry->parent, entry);
  }

  mark_dead(nodefs, entry);
}

void nodefs_prune(NODEFS *nodefs, NF_ENTRY *dir, const NF_ENTRY *stop) {
  while (dir && dir != stop && dir->kind == NF_DIR && dir->nkids == 0 &&
         !dir->dead) {
    NF_ENTRY *up = dir->parent;
    nodefs_detach(nodefs, dir);
    dir = up;
  }
}

NF_ENTRY *nodefs_walk(const NF_ENTRY *dir, const char *path) {
  char part[CTUI_NODE_NAME_MAX + 1];
  const NF_ENTRY *entry = dir;

  while (entry && *path) {
    size_t len = strcspn(path, "/");
    if (len == 0 || len > CTUI_NODE_NAME_MAX) {
      return NULL;
    }

    memcpy(part, path, len);
    part[len] = '\0';
    entry = nodefs_dir_find(entry, part);
    path += len;

    if (*path == '/') {
      path++;
    }
  }

  return (NF_ENTRY *)entry;
}

void nodefs_path(const NF_ENTRY *entry, CTUI_BUF *buf) {
  const NF_ENTRY *chain[CTUI_NODE_DEPTH_MAX + 2];
  int count = 0;
  const NF_ENTRY *top = entry->proc ? entry->proc->dir : NULL;

  for (const NF_ENTRY *x = entry;
       x && x != top && count < (int)(sizeof chain / sizeof *chain);
       x = x->parent) {
    chain[count++] = x;
  }

  for (int i = count - 1; i >= 0; i--) {
    ctui_buf_printf(buf, "%s%s", i == count - 1 ? "" : "/", chain[i]->name);
  }

  if (!buf->s) {
    ctui_buf_add(buf, "", 0);
  }
}

/* --- the root ------------------------------------------------------------ */

static int64_t monotonic_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

NODEFS *nodefs_new(const NF_GLUE *glue, void *glue_user) {
  NODEFS *nodefs = calloc(1, sizeof *nodefs);
  if (!nodefs) {
    return NULL;
  }

  nodefs->now_ms = monotonic_ms;
  nodefs->glue = glue;
  nodefs->glue_user = glue_user;
  nodefs->write_timeout_ms = 2000;
  nodefs->queue_max = 64 * 1024;
  nodefs->uid = getuid();
  nodefs->gid = getgid();
  nodefs->next_req = 1;
  nodefs->root = nodefs_entry_new(nodefs, NF_DIR, "", NULL);
  nodefs->by_name = nodefs_entry_new(nodefs, NF_DIR, "by-name", NULL);
  nodefs->events = nodefs_entry_new(nodefs, NF_EVENTS, "events", NULL);

  if (!nodefs->root || !nodefs->by_name || !nodefs->events ||
      nodefs_dir_insert(nodefs->root, nodefs->by_name) != 0 ||
      nodefs_dir_insert(nodefs->root, nodefs->events) != 0) {
    nodefs_free(nodefs);
    return NULL;
  }

  return nodefs;
}

/* `entry` and the files open on it, whatever still holds them: the daemon's
 * going (the kernel sends no forget or release after the unmount) */
static void free_whole(NF_ENTRY *entry) {
  while (entry->opens) {
    NF_OPEN *opened = entry->opens;
    entry->opens = opened->next;
    free(opened->snap.s);
    free(opened->reply.s);
    free(opened->queue.s);
    free(opened);
  }

  entry_release(entry);
}

void nodefs_free(NODEFS *nodefs) {
  if (!nodefs) {
    return;
  }

  while (nodefs->nprocs) {
    nodefs_proc_remove(nodefs, nodefs->procs[nodefs->nprocs - 1]);
  }

  NF_ENTRY *next;
  for (NF_ENTRY *entry = nodefs->all; entry; entry = next) {
    next = entry->all_next;
    free_whole(entry);
  }

  nodefs->all = NULL;
  free(nodefs->procs);

  for (int i = 0; i < nodefs->npend; i++) {
    free(nodefs->pend[i].batch_lines);
  }

  free(nodefs->pend);
  free(nodefs);
}

/* --- what the kernel asks ------------------------------------------------ */

NF_ENTRY *nodefs_lookup(NODEFS *nodefs, NF_ENTRY *dir, const char *name) {
  (void)nodefs;
  NF_ENTRY *entry = nodefs_dir_find(dir, name);

  if (entry) {
    entry->nlookup++;
  }

  return entry;
}

void nodefs_forget(NODEFS *nodefs, NF_ENTRY *entry, uint64_t count) {
  if (entry == nodefs->root) {
    return;
  }

  entry->nlookup = count > entry->nlookup ? 0 : entry->nlookup - count;
  nodefs_entry_free_maybe(entry);
}

NF_ENTRY *nodefs_dir_entry(const NF_ENTRY *dir, int i) {
  return dir->kind == NF_DIR && i >= 0 && i < dir->nkids ? dir->kids[i] : NULL;
}

void nodefs_stat(const NODEFS *nodefs, const NF_ENTRY *entry,
                 struct stat *file_info) {
  memset(file_info, 0, sizeof *file_info);
  file_info->st_uid = nodefs->uid;
  file_info->st_gid = nodefs->gid;
  file_info->st_nlink = 1;
  file_info->st_mtim = file_info->st_atim = file_info->st_ctim = entry->mtime;

  switch (entry->kind) {
  case NF_DIR:
    file_info->st_mode = S_IFDIR | 0555;
    file_info->st_nlink = 2;
    break;
  case NF_NODE:
    file_info->st_mode =
        S_IFREG | ((entry->type->flags & CTUI_NODE_WRITABLE) ? 0644 : 0444);
    file_info->st_size = entry->type->kind == CTUI_NODE_TRIGGER
                             ? 0
                             : (off_t)strlen(entry->text) + 1;
    break;
  case NF_NAME:
    file_info->st_mode = S_IFREG | 0444;
    file_info->st_size = entry->proc && entry->proc->name
                             ? (off_t)strlen(entry->proc->name) + 1
                             : 0;
    break;
  case NF_EVENTS:
    file_info->st_mode = S_IFREG | 0444;
    break;
  case NF_BATCH:
    file_info->st_mode = S_IFREG | 0644;
    break;
  case NF_LINK:
    file_info->st_mode = S_IFLNK | 0777;
    file_info->st_size = (off_t)strlen(entry->link);
    break;
  }
}

/* --- the schema as xattrs ------------------------------------------------ */

static const char *const KIND_NAMES[] = {"int",  "float",  "bool",
                                         "enum", "string", "trigger"};

static int has_range(const CTUI_NODE_TYPE *type) {
  return (type->kind == CTUI_NODE_INT || type->kind == CTUI_NODE_FLOAT) &&
         type->min <= type->max;
}

/* every attribute `entry` has, in order; value into b when name matches (or
 * every name into b when name is NULL) */
static int xattrs(const NF_ENTRY *entry, const char *name, CTUI_BUF *buf) {
  if (entry->kind != NF_NODE) {
    return ENODATA;
  }

  const CTUI_NODE_TYPE *node_type = entry->type;
  struct {
    const char *name;
    int has;
  } attrs[] = {
      {"user.node.kind", 1},
      {"user.node.unit", node_type->unit && *node_type->unit},
      {"user.node.range", has_range(node_type)},
      {"user.node.default", node_type->kind != CTUI_NODE_STRING &&
                                node_type->kind != CTUI_NODE_TRIGGER},
      {"user.node.labels", node_type->kind == CTUI_NODE_ENUM},
      {"user.node.scale",
       node_type->kind == CTUI_NODE_INT || node_type->kind == CTUI_NODE_FLOAT},
      {"user.node.len", node_type->kind == CTUI_NODE_STRING ||
                            node_type->kind == CTUI_NODE_TRIGGER},
      {"user.node.clamp", (node_type->flags & CTUI_NODE_CLAMP) != 0},
  };

  for (size_t i = 0; i < sizeof attrs / sizeof *attrs; i++) {
    if (!attrs[i].has) {
      continue;
    }

    if (!name) {
      ctui_buf_add(buf, attrs[i].name, strlen(attrs[i].name) + 1);
      continue;
    }

    if (strcmp(name, attrs[i].name) != 0) {
      continue;
    }

    switch (i) {
    case 0:
      ctui_buf_printf(buf, "%s", KIND_NAMES[node_type->kind]);
      break;
    case 1:
      ctui_buf_printf(buf, "%s", node_type->unit);
      break;
    case 2: {
      CTUI_NODE_TYPE float_type = {.kind = CTUI_NODE_FLOAT, .min = 1, .max = 0};
      ctui_node_format(&float_type, &(CTUI_NODE_VALUE){.f = node_type->min},
                       buf);
      ctui_buf_add(buf, " ", 1);
      ctui_node_format(&float_type, &(CTUI_NODE_VALUE){.f = node_type->max},
                       buf);
      break;
    }

    case 3: {
      CTUI_NODE_VALUE value = {.i = (int64_t)node_type->def,
                               .f = node_type->def,
                               .b = node_type->def != 0,
                               .e = (unsigned)node_type->def};
      ctui_node_format(node_type, &value, buf);
      break;
    }

    case 4:
      for (int k = 0; node_type->labels[k]; k++) {
        ctui_buf_printf(buf, "%s%s", k ? "\n" : "", node_type->labels[k]);
      }

      break;
    case 5:
      ctui_buf_printf(buf, "%s",
                      node_type->scale == CTUI_NODE_LOG ? "log" : "linear");
      break;
    case 6:
      ctui_buf_printf(buf, "%zu",
                      node_type->max_len ? node_type->max_len
                                         : CTUI_NODE_TEXT_MAX);
      break;
    case 7:
      ctui_buf_add(buf, "1", 1);
      break;
    }

    if (!buf->s) {
      ctui_buf_add(buf, "", 0);
    }

    return 0;
  }

  return name ? ENODATA : 0;
}

void nodefs_xattr_list(const NF_ENTRY *entry, CTUI_BUF *buf) {
  xattrs(entry, NULL, buf);
}

int nodefs_xattr_get(const NF_ENTRY *entry, const char *name, CTUI_BUF *buf) {
  return xattrs(entry, name, buf);
}
