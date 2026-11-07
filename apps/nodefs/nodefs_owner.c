/* ctui-nodefs: the apps -- their connections, their lines (hello, pub,
 * set, rm, begin / commit, ack), the writes waiting for them */
#define _GNU_SOURCE /* MSG_NOSIGNAL */

#include "nodefs_internal.h"

#include "ctui.h"
#include "json/json.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define LINE_MAX_BYTES (1u << 20)
#define OUT_MAX (8u << 20)
#define HELD_MAX_LINES 65536
#define HELD_MAX_BYTES (16u << 20)

/* --- connections --------------------------------------------------------- */

NF_PROC *nodefs_proc_of_fd(const NODEFS *fs, int fd) {
  for (int i = 0; i < fs->nprocs; i++) {
    if (fs->procs[i]->fd == fd) {
      return fs->procs[i];
    }
  }
  return NULL;
}

NF_PROC *nodefs_proc_add(NODEFS *fs, int fd, pid_t pid, uid_t uid) {
  if (uid != fs->uid) {
    ctui_logf(E_WRN, NF_LOG " - pid %d: uid %u isn't ours, refused\n", (int)pid,
              (unsigned)uid);
    return NULL;
  }
  for (int i = 0; i < fs->nprocs; i++) {
    if (fs->procs[i]->pid == pid) {
      ctui_logf(E_WRN, NF_LOG " - pid %d connected twice: refused\n", (int)pid);
      return NULL;
    }
  }
  if (fs->nprocs == fs->procs_cap) {
    int cap = fs->procs_cap ? fs->procs_cap * 2 : 16;
    NF_PROC **a = realloc(fs->procs, (size_t)cap * sizeof *a);
    if (!a) {
      return NULL;
    }
    fs->procs = a;
    fs->procs_cap = cap;
  }
  NF_PROC *p = calloc(1, sizeof *p);
  if (!p) {
    return NULL;
  }
  p->fd = fd;
  p->pid = pid;
  fs->procs[fs->nprocs++] = p;
  return p;
}

/* by-name/NAME -> ../PID for a single-instance p: 0, or -1 when the name
 * is someone else's (or out of memory) */
static int proc_link(NODEFS *fs, NF_PROC *p) {
  char pid[24];
  snprintf(pid, sizeof pid, "%d", (int)p->pid);
  NF_ENTRY *l = nodefs_entry_new(fs, NF_LINK, p->name, NULL);
  if (l && (l->link = malloc(strlen(pid) + 4))) {
    sprintf(l->link, "../%s", pid);
    if (nodefs_dir_insert(fs->by_name, l) == 0) {
      p->link = l;
      return 0;
    }
  }
  if (l) {
    l->dead = 1;
    nodefs_entry_free_maybe(l);
  }
  return -1;
}

void nodefs_proc_remove(NODEFS *fs, NF_PROC *p) {
  for (int i = fs->npend - 1; i >= 0; i--) {
    if (fs->pend[i].proc == p) {
      fs->glue->reply_err(fs->pend[i].req, EIO, fs->glue_user);
      nodefs_pending_drop(fs, &fs->pend[i]);
    }
  }
  if (p->dir) {
    char pid[24];
    snprintf(pid, sizeof pid, "%d", (int)p->pid);
    nodefs_detach(fs, p->dir);
    nodefs_detach(fs, p->link);
    nodefs_emit_root(fs, "del", pid);
    /* the alias to the next of the same name (a restart that overlapped:
     * the new one connected before the old one went) */
    for (int i = 0; p->link && i < fs->nprocs; i++) {
      NF_PROC *q = fs->procs[i];
      if (q != p && q->single && !q->link && q->dir && q->name &&
          strcmp(q->name, p->name) == 0 && proc_link(fs, q) == 0) {
        ctui_logf(E_INF, NF_LOG " - by-name/%s now pid %d\n", q->name,
                  (int)q->pid);
        break;
      }
    }
    ctui_logf(E_INF, NF_LOG " - %s (pid %d) gone, %d nodes\n", p->name,
              (int)p->pid, p->n);
  }
  for (int i = 0; i < fs->nprocs; i++) {
    if (fs->procs[i] == p) {
      fs->procs[i] = fs->procs[--fs->nprocs];
      break;
    }
  }
  if (p->fd >= 0) {
    close(p->fd);
  }
  for (int i = 0; i < p->nheld; i++) {
    free(p->held[i]);
  }
  free(p->held);
  free(p->by_id);
  free(p->in.s);
  free(p->out.s);
  free(p->name);
  free(p);
}

int nodefs_proc_flush(NODEFS *fs, NF_PROC *p) {
  (void)fs;
  while (!p->broken && p->out_off < p->out.len) {
    ssize_t w = send(p->fd, p->out.s + p->out_off, p->out.len - p->out_off,
                     MSG_NOSIGNAL | MSG_DONTWAIT);
    if (w < 0) {
      if (errno == EINTR) {
        continue;
      }
      if (errno != EAGAIN && errno != EWOULDBLOCK) {
        p->broken = 1;
      }
      break;
    }
    p->out_off += (size_t)w;
  }
  if (p->out_off == p->out.len) {
    p->out.len = p->out_off = 0;
    return 0;
  }
  if (p->out.len - p->out_off > OUT_MAX) {
    ctui_logf(E_WRN, NF_LOG " - %s (pid %d) doesn't read: dropped\n",
              p->name ? p->name : "?", (int)p->pid);
    p->broken = 1;
  }
  return !p->broken;
}

void nodefs_proc_send(NODEFS *fs, NF_PROC *p, const CTUI_BUF *line) {
  if (p->broken || !line->s) {
    return;
  }
  ctui_buf_add(&p->out, line->s, line->len);
  ctui_buf_add(&p->out, "\n", 1);
  nodefs_proc_flush(fs, p);
}

/* --- pending writes ------------------------------------------------------ */

NF_PENDING *nodefs_pending_add(NODEFS *fs, NF_PROC *p, NF_OPEN *o, void *req,
                               size_t size) {
  if (fs->npend == fs->pend_cap) {
    int cap = fs->pend_cap ? fs->pend_cap * 2 : 16;
    NF_PENDING *a = realloc(fs->pend, (size_t)cap * sizeof *a);
    if (!a) {
      return NULL;
    }
    fs->pend = a;
    fs->pend_cap = cap;
  }
  NF_PENDING *pd = &fs->pend[fs->npend++];
  *pd = (NF_PENDING){.id = fs->next_req++,
                     .req = req,
                     .open = o,
                     .proc = p,
                     .deadline_ms = fs->now_ms() + fs->write_timeout_ms,
                     .size = size};
  return pd;
}

void nodefs_pending_drop(NODEFS *fs, NF_PENDING *pd) {
  free(pd->batch_lines);
  *pd = fs->pend[--fs->npend];
}

int nodefs_tick(NODEFS *fs) {
  int64_t now = fs->now_ms(), next = -1;
  for (int i = fs->npend - 1; i >= 0; i--) {
    NF_PENDING *pd = &fs->pend[i];
    if (pd->deadline_ms <= now) {
      ctui_logf(E_WRN,
                NF_LOG " - a write to %s (pid %d) not answered in "
                       "time\n",
                pd->proc->name, (int)pd->proc->pid);
      fs->glue->reply_err(pd->req, ETIMEDOUT, fs->glue_user);
      nodefs_pending_drop(fs, pd);
    } else if (next < 0 || pd->deadline_ms < next) {
      next = pd->deadline_ms;
    }
  }
  return next < 0 ? -1 : (int)(next - now);
}

/* --- the lines ----------------------------------------------------------- */

static int id_slot(const NF_PROC *p, uint32_t id, int *found) {
  int lo = 0, hi = p->n;
  while (lo < hi) {
    int mid = (lo + hi) / 2;
    if (p->by_id[mid]->id == id) {
      *found = 1;
      return mid;
    }
    if (p->by_id[mid]->id < id) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  *found = 0;
  return lo;
}

static uint32_t node_id(const CTUI_JSON *v) {
  if (!v || v->type != CTUI_JSON_NUMBER || v->number < 1 ||
      v->number > UINT32_MAX || v->number != (double)(uint32_t)v->number) {
    return 0;
  }
  return (uint32_t)v->number;
}

static NF_ENTRY *node_of(const NF_PROC *p, const CTUI_JSON *v) {
  uint32_t id = node_id(v);
  int found;
  int i = id ? id_slot(p, id, &found) : 0;
  return id && found ? p->by_id[i] : NULL;
}

/* text as type t's value, made canonical into *canon: 0 or an errno */
static int value_of(const CTUI_NODE_TYPE *t, const char *text,
                    CTUI_NODE_VALUE *val, CTUI_BUF *canon) {
  if (t->kind == CTUI_NODE_TRIGGER) {
    ctui_buf_add(canon, "", 0);
    return 0;
  }
  if (!text) {
    return EINVAL;
  }
  size_t len = strlen(text);
  if (t->kind == CTUI_NODE_STRING) {
    if (!ctui_node_string_ok(t, text, len)) {
      return EINVAL;
    }
    ctui_buf_add(canon, text, len);
    if (!canon->s) {
      ctui_buf_add(canon, "", 0);
    }
    return 0;
  }
  int err = ctui_node_parse(t, text, len, NULL, val);
  if (!err) {
    ctui_node_format(t, val, canon);
  }
  return err;
}

static void set_text(NF_ENTRY *e, CTUI_BUF *canon, const CTUI_NODE_VALUE *v) {
  free(e->text);
  e->text = canon->s;
  *canon = (CTUI_BUF){0};
  e->val = *v;
  if (e->type->kind == CTUI_NODE_STRING) {
    e->val.s = e->text;
    e->val.len = strlen(e->text);
  }
}

static int name_ok(const char *name) {
  return ctui_node_path_ok(name) && !strchr(name, '/');
}

static void on_hello(NODEFS *fs, NF_PROC *p, const CTUI_JSON *msg) {
  const char *name = ctui_json_str(ctui_json_get(msg, "hello"), NULL);
  if (p->dir || !name || !name_ok(name)) {
    ctui_logf(E_WRN, NF_LOG " - pid %d: a hello refused\n", (int)p->pid);
    return;
  }
  char pid[24];
  snprintf(pid, sizeof pid, "%d", (int)p->pid);
  if (!(p->name = strdup(name)) ||
      !(p->dir = nodefs_entry_new(fs, NF_DIR, pid, p))) {
    return;
  }
  NF_ENTRY *n = nodefs_entry_new(fs, NF_NAME, "name", p);
  p->events = nodefs_entry_new(fs, NF_EVENTS, "events", p);
  NF_ENTRY *b = nodefs_entry_new(fs, NF_BATCH, "batch", p);
  if (n) {
    nodefs_dir_insert(p->dir, n);
  }
  if (p->events) {
    nodefs_dir_insert(p->dir, p->events);
  }
  if (b) {
    nodefs_dir_insert(p->dir, b);
  }
  nodefs_dir_insert(fs->root, p->dir);
  p->single = ctui_json_bool(ctui_json_get(msg, "single"), 0);
  if (p->single && proc_link(fs, p) != 0) {
    ctui_logf(E_WRN,
              NF_LOG " - a second single-instance \"%s\" (pid %d): "
                     "no by-name/ alias while the first runs\n",
              name, (int)p->pid);
  }
  nodefs_emit_root(fs, "new", pid);
  ctui_logf(E_INF, NF_LOG " - %s (pid %d) connected\n", name, (int)p->pid);
}

static void on_pub(NODEFS *fs, NF_PROC *p, const CTUI_JSON *msg) {
  uint32_t id = node_id(ctui_json_get(msg, "pub"));
  const char *path = ctui_json_str(ctui_json_get(msg, "path"), NULL);
  int found;
  int at = id ? id_slot(p, id, &found) : 0;
  if (!id || found || !path || !ctui_node_path_ok(path) ||
      ctui_node_path_reserved(path)) {
    ctui_logf(E_WRN, NF_LOG " - %s: a pub refused (id or path)\n", p->name);
    return;
  }
  if (p->n == p->cap) {
    int cap = p->cap ? p->cap * 2 : 32;
    NF_ENTRY **a = realloc(p->by_id, (size_t)cap * sizeof *a);
    if (!a) {
      return;
    }
    p->by_id = a;
    p->cap = cap;
  }
  CTUI_NODE_TYPE *t = ctui_node_type_from_json(ctui_json_get(msg, "type"));
  CTUI_NODE_VALUE v = {0};
  CTUI_BUF canon = {0};
  if (!t || value_of(t, ctui_json_str(ctui_json_get(msg, "v"), NULL), &v,
                     &canon) != 0) {
    ctui_logf(E_WRN, NF_LOG " - %s: \"%s\" refused (type or value)\n", p->name,
              path);
    free(t);
    free(canon.s);
    return;
  }

  /* its directories, made as needed; nothing may be a node on the way */
  NF_ENTRY *dir = p->dir, *made = NULL;
  const char *rest = path;
  char part[CTUI_NODE_NAME_MAX + 1];
  int ok = 1;
  for (;;) {
    size_t len = strcspn(rest, "/");
    memcpy(part, rest, len);
    part[len] = '\0';
    if (!rest[len]) {
      break;
    }
    rest += len + 1;
    NF_ENTRY *next = nodefs_dir_find(dir, part);
    if (!next) {
      next = nodefs_entry_new(fs, NF_DIR, part, p);
      if (!next || nodefs_dir_insert(dir, next) != 0) {
        if (next) {
          next->dead = 1;
          nodefs_entry_free_maybe(next);
        }
        ok = 0;
        break;
      }
      if (!made) {
        made = next;
      }
    } else if (next->kind != NF_DIR) {
      ok = 0;
      break;
    }
    dir = next;
  }
  NF_ENTRY *e = NULL;
  if (ok && !nodefs_dir_find(dir, part)) {
    e = nodefs_entry_new(fs, NF_NODE, part, p);
  }
  if (e) {
    e->id = id;
    e->type = t;
    set_text(e, &canon, &v);
  }
  if (!e || !e->text || nodefs_dir_insert(dir, e) != 0) {
    ctui_logf(E_WRN,
              NF_LOG " - %s: \"%s\" refused (taken, or a node on "
                     "its way)\n",
              p->name, path);
    if (e) {
      if (e->parent) {
        nodefs_detach(fs, e);
      } else {
        e->dead = 1;
        nodefs_entry_free_maybe(e);
      }
    } else {
      free(t);
    }
    free(canon.s);
    if (made) {
      nodefs_prune(fs, dir, p->dir);
    }
    return;
  }
  memmove(p->by_id + at + 1, p->by_id + at,
          (size_t)(p->n - at) * sizeof *p->by_id);
  p->by_id[at] = e;
  p->n++;
  nodefs_emit(fs, p, "new", path, NULL);
}

static void on_set(NODEFS *fs, NF_PROC *p, const CTUI_JSON *msg) {
  NF_ENTRY *e = node_of(p, ctui_json_get(msg, "set"));
  if (!e || e->type->kind == CTUI_NODE_TRIGGER) {
    ctui_logf(E_WRN, NF_LOG " - %s: a set of no node\n", p->name);
    return;
  }
  CTUI_NODE_VALUE v = {0};
  CTUI_BUF canon = {0};
  if (value_of(e->type, ctui_json_str(ctui_json_get(msg, "v"), NULL), &v,
               &canon) != 0) {
    ctui_logf(E_WRN, NF_LOG " - %s: a set of a bad value refused\n", p->name);
    free(canon.s);
    return;
  }
  if (strcmp(canon.s, e->text) == 0) {
    free(canon.s);
    return;
  }
  set_text(e, &canon, &v);
  nodefs_node_changed(fs, e);
  CTUI_BUF path = {0};
  nodefs_path(e, &path);
  nodefs_emit(fs, p, "set", path.s, e->text);
  free(path.s);
}

static void on_rm(NODEFS *fs, NF_PROC *p, const CTUI_JSON *msg) {
  uint32_t id = node_id(ctui_json_get(msg, "rm"));
  int found;
  int i = id ? id_slot(p, id, &found) : 0;
  if (!id || !found) {
    return;
  }
  NF_ENTRY *e = p->by_id[i];
  memmove(p->by_id + i, p->by_id + i + 1,
          (size_t)(p->n - i - 1) * sizeof *p->by_id);
  p->n--;
  CTUI_BUF path = {0};
  nodefs_path(e, &path);
  NF_ENTRY *dir = e->parent;
  nodefs_detach(fs, e);
  nodefs_prune(fs, dir, p->dir);
  nodefs_emit(fs, p, "del", path.s, NULL);
  free(path.s);
}

static void on_ack(NODEFS *fs, NF_PROC *p, const CTUI_JSON *msg) {
  const CTUI_JSON *req = ctui_json_get(msg, "ack");
  if (!req || req->type != CTUI_JSON_NUMBER) {
    return;
  }
  NF_PENDING *pd = NULL;
  for (int i = 0; i < fs->npend; i++) {
    if (fs->pend[i].proc == p && (double)fs->pend[i].id == req->number) {
      pd = &fs->pend[i];
      break;
    }
  }
  if (!pd) {
    return; /* answered already: timed out, interrupted */
  }
  int err = ctui_json_int(ctui_json_get(msg, "err"), EIO);
  NF_OPEN *o = pd->open;
  free(o->reply.s);
  o->reply = (CTUI_BUF){0};
  if (err == 0) {
    const char *reply = ctui_json_str(ctui_json_get(msg, "reply"), "");
    if (*reply) {
      ctui_buf_printf(&o->reply, "%s\n", reply);
    }
    o->reply_at += (off_t)pd->size;
    fs->glue->reply_write(pd->req, pd->size, fs->glue_user);
  } else {
    if (err < 1 || err > 4095) {
      err = EIO;
    }
    int line = ctui_json_int(ctui_json_get(msg, "line"), -1);
    if (pd->batch_lines && line >= 0 && line < pd->nbatch) {
      ctui_buf_printf(&o->reply, "line %d: %s\n", pd->batch_lines[line],
                      strerror(err));
    }
    fs->glue->reply_err(pd->req, err, fs->glue_user);
  }
  nodefs_pending_drop(fs, pd);
}

/* a line that isn't begin / commit, now */
static void apply_line(NODEFS *fs, NF_PROC *p, const CTUI_JSON *msg) {
  if (ctui_json_get(msg, "hello")) {
    on_hello(fs, p, msg);
  } else if (!p->dir) {
    ctui_logf(E_WRN, NF_LOG " - pid %d: a line before its hello\n",
              (int)p->pid);
  } else if (ctui_json_get(msg, "pub")) {
    on_pub(fs, p, msg);
  } else if (ctui_json_get(msg, "set")) {
    on_set(fs, p, msg);
  } else if (ctui_json_get(msg, "rm")) {
    on_rm(fs, p, msg);
  } else if (ctui_json_get(msg, "ack")) {
    on_ack(fs, p, msg);
  }
}

static void apply_text(NODEFS *fs, NF_PROC *p, const char *line) {
  char err[96];
  CTUI_JSON *msg = ctui_json_parse(line, err, sizeof err);
  if (msg && msg->type == CTUI_JSON_OBJECT) {
    apply_line(fs, p, msg);
  } else {
    ctui_logf(E_WRN, NF_LOG " - pid %d: a line dropped (%s)\n", (int)p->pid,
              msg ? "not an object" : err);
  }
  ctui_json_free(msg);
}

int nodefs_proc_line(NODEFS *fs, NF_PROC *p, const char *line) {
  /* begin / commit are whole lines of their own (the library's) */
  if (strcmp(line, "{\"begin\":1}") == 0) {
    p->depth++;
    return 0;
  }
  if (strcmp(line, "{\"commit\":1}") == 0) {
    if (p->depth > 0 && --p->depth == 0) {
      /* the held lines, all before any request is answered: nobody
       * reads between them */
      for (int i = 0; i < p->nheld; i++) {
        apply_text(fs, p, p->held[i]);
        free(p->held[i]);
      }
      p->nheld = 0;
      p->held_bytes = 0;
    }
    return 0;
  }
  if (p->depth > 0) {
    size_t len = strlen(line);
    if (p->nheld >= HELD_MAX_LINES || p->held_bytes + len > HELD_MAX_BYTES) {
      ctui_logf(E_WRN, NF_LOG " - %s: too much in one begin: dropped\n",
                p->name ? p->name : "?");
      return -1;
    }
    if (p->nheld == p->held_cap) {
      int cap = p->held_cap ? p->held_cap * 2 : 64;
      char **h = realloc(p->held, (size_t)cap * sizeof *h);
      if (!h) {
        return -1;
      }
      p->held = h;
      p->held_cap = cap;
    }
    if (!(p->held[p->nheld] = strdup(line))) {
      return -1;
    }
    p->nheld++;
    p->held_bytes += len;
    return 0;
  }
  apply_text(fs, p, line);
  return 0;
}

int nodefs_proc_input(NODEFS *fs, NF_PROC *p, const char *buf, size_t len) {
  ctui_buf_add(&p->in, buf, len);
  if (!p->in.s) {
    return 0;
  }
  size_t start = 0;
  char *nl;
  while ((nl = memchr(p->in.s + start, '\n', p->in.len - start))) {
    *nl = '\0';
    if (nodefs_proc_line(fs, p, p->in.s + start) != 0) {
      return -1;
    }
    start = (size_t)(nl - p->in.s) + 1;
  }
  memmove(p->in.s, p->in.s + start, p->in.len - start);
  p->in.len -= start;
  p->in.s[p->in.len] = '\0';
  if (p->in.len > LINE_MAX_BYTES) {
    ctui_logf(E_WRN, NF_LOG " - %s: a line too long: dropped\n",
              p->name ? p->name : "?");
    return -1;
  }
  return 0;
}
