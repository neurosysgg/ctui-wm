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

void nodefs_touch(NF_ENTRY *e) { clock_gettime(CLOCK_REALTIME, &e->mtime); }

NF_ENTRY *nodefs_entry_new(NODEFS *fs, NF_KIND kind, const char *name,
                           NF_PROC *p) {
  NF_ENTRY *e = calloc(1, sizeof *e);
  if (!e || !(e->name = strdup(name))) {
    free(e);
    return NULL;
  }
  e->fs = fs;
  e->all_next = fs->all;
  if (fs->all) {
    fs->all->all_prev = e;
  }
  fs->all = e;
  e->kind = kind;
  e->proc = p;
  e->generation = ++g_generation;
  nodefs_touch(e);
  return e;
}

static int kid_slot(const NF_ENTRY *dir, const char *name, int *found) {
  int lo = 0, hi = dir->nkids;
  while (lo < hi) {
    int mid = (lo + hi) / 2;
    int c = strcmp(dir->kids[mid]->name, name);
    if (c == 0) {
      *found = 1;
      return mid;
    }
    if (c < 0) {
      lo = mid + 1;
    } else {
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

int nodefs_dir_insert(NF_ENTRY *dir, NF_ENTRY *e) {
  int found;
  int at = kid_slot(dir, e->name, &found);
  if (found) {
    return -1;
  }
  if (dir->nkids == dir->kids_cap) {
    int cap = dir->kids_cap ? dir->kids_cap * 2 : 8;
    NF_ENTRY **k = realloc(dir->kids, (size_t)cap * sizeof *k);
    if (!k) {
      return -1;
    }
    dir->kids = k;
    dir->kids_cap = cap;
  }
  memmove(dir->kids + at + 1, dir->kids + at,
          (size_t)(dir->nkids - at) * sizeof *dir->kids);
  dir->kids[at] = e;
  dir->nkids++;
  e->parent = dir;
  nodefs_touch(dir);
  return 0;
}

static void dir_take(NF_ENTRY *dir, NF_ENTRY *e) {
  int found;
  int i = kid_slot(dir, e->name, &found);
  if (found && dir->kids[i] == e) {
    memmove(dir->kids + i, dir->kids + i + 1,
            (size_t)(dir->nkids - i - 1) * sizeof *dir->kids);
    dir->nkids--;
    nodefs_touch(dir);
  }
  e->parent = NULL;
}

static void entry_release(NF_ENTRY *e) {
  free(e->name);
  free(e->kids);
  free(e->type);
  free(e->text);
  free(e->link);
  free(e);
}

static void entry_free(NF_ENTRY *e) {
  if (e->all_prev) {
    e->all_prev->all_next = e->all_next;
  } else {
    e->fs->all = e->all_next;
  }
  if (e->all_next) {
    e->all_next->all_prev = e->all_prev;
  }
  entry_release(e);
}

void nodefs_entry_free_maybe(NF_ENTRY *e) {
  if (e && e->dead && e->nlookup == 0 && !e->opens && e->nkids == 0) {
    entry_free(e);
  }
}

static void mark_dead(NODEFS *fs, NF_ENTRY *e) {
  while (e->nkids) {
    NF_ENTRY *k = e->kids[e->nkids - 1];
    dir_take(e, k);
    mark_dead(fs, k);
  }
  e->dead = 1;
  e->proc = NULL; /* its app may go before the kernel lets go of e */
  if (e->kind == NF_NODE) {
    e->gen++;
  }
  nodefs_opens_gone(fs, e);
  nodefs_entry_free_maybe(e);
}

void nodefs_detach(NODEFS *fs, NF_ENTRY *e) {
  if (!e || e->dead) {
    return;
  }
  if (e->parent) {
    dir_take(e->parent, e);
  }
  mark_dead(fs, e);
}

void nodefs_prune(NODEFS *fs, NF_ENTRY *dir, const NF_ENTRY *stop) {
  while (dir && dir != stop && dir->kind == NF_DIR && dir->nkids == 0 &&
         !dir->dead) {
    NF_ENTRY *up = dir->parent;
    nodefs_detach(fs, dir);
    dir = up;
  }
}

NF_ENTRY *nodefs_walk(const NF_ENTRY *dir, const char *path) {
  char part[CTUI_NODE_NAME_MAX + 1];
  const NF_ENTRY *e = dir;
  while (e && *path) {
    size_t len = strcspn(path, "/");
    if (len == 0 || len > CTUI_NODE_NAME_MAX) {
      return NULL;
    }
    memcpy(part, path, len);
    part[len] = '\0';
    e = nodefs_dir_find(e, part);
    path += len;
    if (*path == '/') {
      path++;
    }
  }
  return (NF_ENTRY *)e;
}

void nodefs_path(const NF_ENTRY *e, CTUI_BUF *b) {
  const NF_ENTRY *chain[CTUI_NODE_DEPTH_MAX + 2];
  int n = 0;
  const NF_ENTRY *top = e->proc ? e->proc->dir : NULL;
  for (const NF_ENTRY *x = e;
       x && x != top && n < (int)(sizeof chain / sizeof *chain);
       x = x->parent) {
    chain[n++] = x;
  }
  for (int i = n - 1; i >= 0; i--) {
    ctui_buf_printf(b, "%s%s", i == n - 1 ? "" : "/", chain[i]->name);
  }
  if (!b->s) {
    ctui_buf_add(b, "", 0);
  }
}

/* --- the root ------------------------------------------------------------ */

static int64_t monotonic_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

NODEFS *nodefs_new(const NF_GLUE *glue, void *glue_user) {
  NODEFS *fs = calloc(1, sizeof *fs);
  if (!fs) {
    return NULL;
  }
  fs->now_ms = monotonic_ms;
  fs->glue = glue;
  fs->glue_user = glue_user;
  fs->write_timeout_ms = 2000;
  fs->queue_max = 64 * 1024;
  fs->uid = getuid();
  fs->gid = getgid();
  fs->next_req = 1;
  fs->root = nodefs_entry_new(fs, NF_DIR, "", NULL);
  fs->by_name = nodefs_entry_new(fs, NF_DIR, "by-name", NULL);
  fs->events = nodefs_entry_new(fs, NF_EVENTS, "events", NULL);
  if (!fs->root || !fs->by_name || !fs->events ||
      nodefs_dir_insert(fs->root, fs->by_name) != 0 ||
      nodefs_dir_insert(fs->root, fs->events) != 0) {
    nodefs_free(fs);
    return NULL;
  }
  return fs;
}

/* e and the files open on it, whatever still holds them: the daemon's
 * going (the kernel sends no forget or release after the unmount) */
static void free_whole(NF_ENTRY *e) {
  while (e->opens) {
    NF_OPEN *o = e->opens;
    e->opens = o->next;
    free(o->snap.s);
    free(o->reply.s);
    free(o->queue.s);
    free(o);
  }
  entry_release(e);
}

void nodefs_free(NODEFS *fs) {
  if (!fs) {
    return;
  }
  while (fs->nprocs) {
    nodefs_proc_remove(fs, fs->procs[fs->nprocs - 1]);
  }
  NF_ENTRY *next;
  for (NF_ENTRY *e = fs->all; e; e = next) {
    next = e->all_next;
    free_whole(e);
  }
  fs->all = NULL;
  free(fs->procs);
  for (int i = 0; i < fs->npend; i++) {
    free(fs->pend[i].batch_lines);
  }
  free(fs->pend);
  free(fs);
}

/* --- what the kernel asks ------------------------------------------------ */

NF_ENTRY *nodefs_lookup(NODEFS *fs, NF_ENTRY *dir, const char *name) {
  (void)fs;
  NF_ENTRY *e = nodefs_dir_find(dir, name);
  if (e) {
    e->nlookup++;
  }
  return e;
}

void nodefs_forget(NODEFS *fs, NF_ENTRY *e, uint64_t n) {
  if (e == fs->root) {
    return;
  }
  e->nlookup = n > e->nlookup ? 0 : e->nlookup - n;
  nodefs_entry_free_maybe(e);
}

NF_ENTRY *nodefs_dir_entry(const NF_ENTRY *dir, int i) {
  return dir->kind == NF_DIR && i >= 0 && i < dir->nkids ? dir->kids[i] : NULL;
}

void nodefs_stat(const NODEFS *fs, const NF_ENTRY *e, struct stat *st) {
  memset(st, 0, sizeof *st);
  st->st_uid = fs->uid;
  st->st_gid = fs->gid;
  st->st_nlink = 1;
  st->st_mtim = st->st_atim = st->st_ctim = e->mtime;
  switch (e->kind) {
  case NF_DIR:
    st->st_mode = S_IFDIR | 0555;
    st->st_nlink = 2;
    break;
  case NF_NODE:
    st->st_mode =
        S_IFREG | ((e->type->flags & CTUI_NODE_WRITABLE) ? 0644 : 0444);
    st->st_size =
        e->type->kind == CTUI_NODE_TRIGGER ? 0 : (off_t)strlen(e->text) + 1;
    break;
  case NF_NAME:
    st->st_mode = S_IFREG | 0444;
    st->st_size =
        e->proc && e->proc->name ? (off_t)strlen(e->proc->name) + 1 : 0;
    break;
  case NF_EVENTS:
    st->st_mode = S_IFREG | 0444;
    break;
  case NF_BATCH:
    st->st_mode = S_IFREG | 0644;
    break;
  case NF_LINK:
    st->st_mode = S_IFLNK | 0777;
    st->st_size = (off_t)strlen(e->link);
    break;
  }
}

/* --- the schema as xattrs ------------------------------------------------ */

static const char *const KIND_NAMES[] = {"int",  "float",  "bool",
                                         "enum", "string", "trigger"};

static int has_range(const CTUI_NODE_TYPE *t) {
  return (t->kind == CTUI_NODE_INT || t->kind == CTUI_NODE_FLOAT) &&
         t->min <= t->max;
}

/* every attribute e has, in order; value into b when name matches (or
 * every name into b when name is NULL) */
static int xattrs(const NF_ENTRY *e, const char *name, CTUI_BUF *b) {
  if (e->kind != NF_NODE) {
    return ENODATA;
  }
  const CTUI_NODE_TYPE *t = e->type;
  struct {
    const char *name;
    int has;
  } attrs[] = {
      {"user.node.kind", 1},
      {"user.node.unit", t->unit && *t->unit},
      {"user.node.range", has_range(t)},
      {"user.node.default",
       t->kind != CTUI_NODE_STRING && t->kind != CTUI_NODE_TRIGGER},
      {"user.node.labels", t->kind == CTUI_NODE_ENUM},
      {"user.node.scale",
       t->kind == CTUI_NODE_INT || t->kind == CTUI_NODE_FLOAT},
      {"user.node.len",
       t->kind == CTUI_NODE_STRING || t->kind == CTUI_NODE_TRIGGER},
      {"user.node.clamp", (t->flags & CTUI_NODE_CLAMP) != 0},
  };
  for (size_t i = 0; i < sizeof attrs / sizeof *attrs; i++) {
    if (!attrs[i].has) {
      continue;
    }
    if (!name) {
      ctui_buf_add(b, attrs[i].name, strlen(attrs[i].name) + 1);
      continue;
    }
    if (strcmp(name, attrs[i].name) != 0) {
      continue;
    }
    switch (i) {
    case 0:
      ctui_buf_printf(b, "%s", KIND_NAMES[t->kind]);
      break;
    case 1:
      ctui_buf_printf(b, "%s", t->unit);
      break;
    case 2: {
      CTUI_NODE_TYPE ft = {.kind = CTUI_NODE_FLOAT, .min = 1, .max = 0};
      ctui_node_format(&ft, &(CTUI_NODE_VALUE){.f = t->min}, b);
      ctui_buf_add(b, " ", 1);
      ctui_node_format(&ft, &(CTUI_NODE_VALUE){.f = t->max}, b);
      break;
    }
    case 3: {
      CTUI_NODE_VALUE v = {.i = (int64_t)t->def,
                           .f = t->def,
                           .b = t->def != 0,
                           .e = (unsigned)t->def};
      ctui_node_format(t, &v, b);
      break;
    }
    case 4:
      for (int k = 0; t->labels[k]; k++) {
        ctui_buf_printf(b, "%s%s", k ? "\n" : "", t->labels[k]);
      }
      break;
    case 5:
      ctui_buf_printf(b, "%s", t->scale == CTUI_NODE_LOG ? "log" : "linear");
      break;
    case 6:
      ctui_buf_printf(b, "%zu", t->max_len ? t->max_len : CTUI_NODE_TEXT_MAX);
      break;
    case 7:
      ctui_buf_add(b, "1", 1);
      break;
    }
    if (!b->s) {
      ctui_buf_add(b, "", 0);
    }
    return 0;
  }
  return name ? ENODATA : 0;
}

void nodefs_xattr_list(const NF_ENTRY *e, CTUI_BUF *b) { xattrs(e, NULL, b); }

int nodefs_xattr_get(const NF_ENTRY *e, const char *name, CTUI_BUF *b) {
  return xattrs(e, name, b);
}
