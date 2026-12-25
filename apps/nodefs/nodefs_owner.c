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

NF_PROC *nodefs_proc_of_fd(const NODEFS *nodefs, int fd) {
  for (int i = 0; i < nodefs->nprocs; i++) {
    if (nodefs->procs[i]->fd == fd) {
      return nodefs->procs[i];
    }
  }

  return NULL;
}

NF_PROC *nodefs_proc_add(NODEFS *nodefs, int fd, pid_t pid, uid_t uid) {
  if (uid != nodefs->uid) {
    ctui_logf(E_WRN, NF_LOG " - pid %d: uid %u isn't ours, refused\n", (int)pid,
              (unsigned)uid);
    return NULL;
  }

  for (int i = 0; i < nodefs->nprocs; i++) {
    if (nodefs->procs[i]->pid == pid) {
      ctui_logf(E_WRN, NF_LOG " - pid %d connected twice: refused\n", (int)pid);
      return NULL;
    }
  }

  if (nodefs->nprocs == nodefs->procs_cap) {
    int cap = nodefs->procs_cap ? nodefs->procs_cap * 2 : 16;
    NF_PROC **nf_proc = realloc(nodefs->procs, (size_t)cap * sizeof *nf_proc);

    if (!nf_proc) {
      return NULL;
    }

    nodefs->procs = nf_proc;
    nodefs->procs_cap = cap;
  }

  NF_PROC *proc = calloc(1, sizeof *proc);
  if (!proc) {
    return NULL;
  }

  proc->fd = fd;
  proc->pid = pid;
  nodefs->procs[nodefs->nprocs++] = proc;

  return proc;
}

/* by-name/NAME -> ../PID for a single-instance `proc`: 0, or -1 when the name
 * is someone else's (or out of memory) */
static int proc_link(NODEFS *nodefs, NF_PROC *proc) {
  char pid[24];
  snprintf(pid, sizeof pid, "%d", (int)proc->pid);
  NF_ENTRY *entry = nodefs_entry_new(nodefs, NF_LINK, proc->name, NULL);

  if (entry && (entry->link = malloc(strlen(pid) + 4))) {
    sprintf(entry->link, "../%s", pid);
    if (nodefs_dir_insert(nodefs->by_name, entry) == 0) {
      proc->link = entry;
      return 0;
    }
  }

  if (entry) {
    entry->dead = 1;
    nodefs_entry_free_maybe(entry);
  }

  return -1;
}

void nodefs_proc_remove(NODEFS *nodefs, NF_PROC *proc) {
  for (int i = nodefs->npend - 1; i >= 0; i--) {
    if (nodefs->pend[i].proc == proc) {
      nodefs->glue->reply_err(nodefs->pend[i].req, EIO, nodefs->glue_user);
      nodefs_pending_drop(nodefs, &nodefs->pend[i]);
    }
  }

  if (proc->dir) {
    char pid[24];
    snprintf(pid, sizeof pid, "%d", (int)proc->pid);
    nodefs_detach(nodefs, proc->dir);
    nodefs_detach(nodefs, proc->link);
    nodefs_emit_root(nodefs, "del", pid);

    /* the alias to the next of the same name (a restart that overlapped:
     * the new one connected before the old one went) */
    for (int i = 0; proc->link && i < nodefs->nprocs; i++) {
      NF_PROC *nf_proc = nodefs->procs[i];
      if (nf_proc != proc && nf_proc->single && !nf_proc->link &&
          nf_proc->dir && nf_proc->name &&
          strcmp(nf_proc->name, proc->name) == 0 &&
          proc_link(nodefs, nf_proc) == 0) {
        ctui_logf(E_INF, NF_LOG " - by-name/%s now pid %d\n", nf_proc->name,
                  (int)nf_proc->pid);
        break;
      }
    }

    ctui_logf(E_INF, NF_LOG " - %s (pid %d) gone, %d nodes\n", proc->name,
              (int)proc->pid, proc->n);
  }

  for (int i = 0; i < nodefs->nprocs; i++) {
    if (nodefs->procs[i] == proc) {
      nodefs->procs[i] = nodefs->procs[--nodefs->nprocs];
      break;
    }
  }

  if (proc->fd >= 0) {
    close(proc->fd);
  }

  for (int i = 0; i < proc->nheld; i++) {
    free(proc->held[i]);
  }

  free(proc->held);
  free(proc->by_id);
  free(proc->in.s);
  free(proc->out.s);
  free(proc->name);
  free(proc);
}

int nodefs_proc_flush(NODEFS *nodefs, NF_PROC *proc) {
  (void)nodefs;
  while (!proc->broken && proc->out_off < proc->out.len) {
    ssize_t w =
        send(proc->fd, proc->out.s + proc->out_off,
             proc->out.len - proc->out_off, MSG_NOSIGNAL | MSG_DONTWAIT);
    if (w < 0) {
      if (errno == EINTR) {
        continue;
      }

      if (errno != EAGAIN && errno != EWOULDBLOCK) {
        proc->broken = 1;
      }

      break;
    }

    proc->out_off += (size_t)w;
  }

  if (proc->out_off == proc->out.len) {
    proc->out.len = proc->out_off = 0;
    return 0;
  }

  if (proc->out.len - proc->out_off > OUT_MAX) {
    ctui_logf(E_WRN, NF_LOG " - %s (pid %d) doesn't read: dropped\n",
              proc->name ? proc->name : "?", (int)proc->pid);
    proc->broken = 1;
  }

  return !proc->broken;
}

void nodefs_proc_send(NODEFS *nodefs, NF_PROC *proc, const CTUI_BUF *line) {
  if (proc->broken || !line->s) {
    return;
  }

  ctui_buf_add(&proc->out, line->s, line->len);
  ctui_buf_add(&proc->out, "\n", 1);
  nodefs_proc_flush(nodefs, proc);
}

/* --- pending writes ------------------------------------------------------ */

NF_PENDING *nodefs_pending_add(NODEFS *nodefs, NF_PROC *proc, NF_OPEN *opened,
                               void *req, size_t size) {
  if (nodefs->npend == nodefs->pend_cap) {
    int cap = nodefs->pend_cap ? nodefs->pend_cap * 2 : 16;
    NF_PENDING *pending = realloc(nodefs->pend, (size_t)cap * sizeof *pending);

    if (!pending) {
      return NULL;
    }

    nodefs->pend = pending;
    nodefs->pend_cap = cap;
  }

  NF_PENDING *nf_pending = &nodefs->pend[nodefs->npend++];
  *nf_pending =
      (NF_PENDING){.id = nodefs->next_req++,
                   .req = req,
                   .open = opened,
                   .proc = proc,
                   .deadline_ms = nodefs->now_ms() + nodefs->write_timeout_ms,
                   .size = size};
  return nf_pending;
}

void nodefs_pending_drop(NODEFS *nodefs, NF_PENDING *pending) {
  free(pending->batch_lines);
  *pending = nodefs->pend[--nodefs->npend];
}

int nodefs_tick(NODEFS *nodefs) {
  int64_t now = nodefs->now_ms();
  int64_t next = -1;

  for (int i = nodefs->npend - 1; i >= 0; i--) {
    NF_PENDING *pending = &nodefs->pend[i];
    if (pending->deadline_ms <= now) {
      ctui_logf(E_WRN,
                NF_LOG " - a write to %s (pid %d) not answered in "
                       "time\n",
                pending->proc->name, (int)pending->proc->pid);
      nodefs->glue->reply_err(pending->req, ETIMEDOUT, nodefs->glue_user);
      nodefs_pending_drop(nodefs, pending);
    }

    else if (next < 0 || pending->deadline_ms < next) {
      next = pending->deadline_ms;
    }
  }

  return next < 0 ? -1 : (int)(next - now);
}

/* --- the lines ----------------------------------------------------------- */

static int id_slot(const NF_PROC *proc, uint32_t id, int *found) {
  int lo = 0;
  int hi = proc->n;

  while (lo < hi) {
    int mid = (lo + hi) / 2;
    if (proc->by_id[mid]->id == id) {
      *found = 1;
      return mid;
    }

    if (proc->by_id[mid]->id < id) {
      lo = mid + 1;
    }

    else {
      hi = mid;
    }
  }

  *found = 0;
  return lo;
}

static uint32_t node_id(const CTUI_JSON *value) {
  if (!value || value->type != CTUI_JSON_NUMBER || value->number < 1 ||
      value->number > UINT32_MAX ||
      value->number != (double)(uint32_t)value->number) {
    return 0;
  }

  return (uint32_t)value->number;
}

static NF_ENTRY *node_of(const NF_PROC *proc, const CTUI_JSON *value) {
  uint32_t id = node_id(value);
  int found;
  int i = id ? id_slot(proc, id, &found) : 0;

  return id && found ? proc->by_id[i] : NULL;
}

/* text as type `type`'s value, made canonical into *canon: 0 or an errno */
static int value_of(const CTUI_NODE_TYPE *type, const char *text,
                    CTUI_NODE_VALUE *val, CTUI_BUF *canon) {
  if (type->kind == CTUI_NODE_TRIGGER) {
    ctui_buf_add(canon, "", 0);
    return 0;
  }

  if (!text) {
    return EINVAL;
  }

  size_t len = strlen(text);
  if (type->kind == CTUI_NODE_STRING) {
    if (!ctui_node_string_ok(type, text, len)) {
      return EINVAL;
    }

    ctui_buf_add(canon, text, len);
    if (!canon->s) {
      ctui_buf_add(canon, "", 0);
    }

    return 0;
  }

  int err = ctui_node_parse(type, text, len, NULL, val);
  if (!err) {
    ctui_node_format(type, val, canon);
  }

  return err;
}

static void set_text(NF_ENTRY *entry, CTUI_BUF *canon,
                     const CTUI_NODE_VALUE *value) {
  free(entry->text);
  entry->text = canon->s;
  *canon = (CTUI_BUF){0};
  entry->val = *value;

  if (entry->type->kind == CTUI_NODE_STRING) {
    entry->val.s = entry->text;
    entry->val.len = strlen(entry->text);
  }
}

static int name_ok(const char *name) {
  return ctui_node_path_ok(name) && !strchr(name, '/');
}

static void on_hello(NODEFS *nodefs, NF_PROC *proc, const CTUI_JSON *msg) {
  const char *name = ctui_json_str(ctui_json_get(msg, "hello"), NULL);
  if (proc->dir || !name || !name_ok(name)) {
    ctui_logf(E_WRN, NF_LOG " - pid %d: a hello refused\n", (int)proc->pid);
    return;
  }

  char pid[24];
  snprintf(pid, sizeof pid, "%d", (int)proc->pid);

  if (!(proc->name = strdup(name)) ||
      !(proc->dir = nodefs_entry_new(nodefs, NF_DIR, pid, proc))) {
    return;
  }

  NF_ENTRY *entry = nodefs_entry_new(nodefs, NF_NAME, "name", proc);
  proc->events = nodefs_entry_new(nodefs, NF_EVENTS, "events", proc);
  NF_ENTRY *nf_entry = nodefs_entry_new(nodefs, NF_BATCH, "batch", proc);

  if (entry) {
    nodefs_dir_insert(proc->dir, entry);
  }

  if (proc->events) {
    nodefs_dir_insert(proc->dir, proc->events);
  }

  if (nf_entry) {
    nodefs_dir_insert(proc->dir, nf_entry);
  }

  nodefs_dir_insert(nodefs->root, proc->dir);
  proc->single = ctui_json_bool(ctui_json_get(msg, "single"), 0);

  if (proc->single && proc_link(nodefs, proc) != 0) {
    ctui_logf(E_WRN,
              NF_LOG " - a second single-instance \"%s\" (pid %d): "
                     "no by-name/ alias while the first runs\n",
              name, (int)proc->pid);
  }

  nodefs_emit_root(nodefs, "new", pid);
  ctui_logf(E_INF, NF_LOG " - %s (pid %d) connected\n", name, (int)proc->pid);
}

static void on_pub(NODEFS *nodefs, NF_PROC *proc, const CTUI_JSON *msg) {
  uint32_t id = node_id(ctui_json_get(msg, "pub"));
  const char *path = ctui_json_str(ctui_json_get(msg, "path"), NULL);
  int found;
  int at = id ? id_slot(proc, id, &found) : 0;

  if (!id || found || !path || !ctui_node_path_ok(path) ||
      ctui_node_path_reserved(path)) {
    ctui_logf(E_WRN, NF_LOG " - %s: a pub refused (id or path)\n", proc->name);
    return;
  }

  if (proc->n == proc->cap) {
    int cap = proc->cap ? proc->cap * 2 : 32;
    NF_ENTRY **nf_entry = realloc(proc->by_id, (size_t)cap * sizeof *nf_entry);

    if (!nf_entry) {
      return;
    }

    proc->by_id = nf_entry;
    proc->cap = cap;
  }

  CTUI_NODE_TYPE *node_type =
      ctui_node_type_from_json(ctui_json_get(msg, "type"));
  CTUI_NODE_VALUE value = {0};
  CTUI_BUF canon = {0};

  if (!node_type ||
      value_of(node_type, ctui_json_str(ctui_json_get(msg, "v"), NULL), &value,
               &canon) != 0) {
    ctui_logf(E_WRN, NF_LOG " - %s: \"%s\" refused (type or value)\n",
              proc->name, path);
    free(node_type);
    free(canon.s);

    return;
  }

  /* its directories, made as needed; nothing may be a node on the way */
  NF_ENTRY *dir = proc->dir;
  NF_ENTRY *made = NULL;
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
      next = nodefs_entry_new(nodefs, NF_DIR, part, proc);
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
    }

    else if (next->kind != NF_DIR) {
      ok = 0;
      break;
    }

    dir = next;
  }

  NF_ENTRY *entry = NULL;
  if (ok && !nodefs_dir_find(dir, part)) {
    entry = nodefs_entry_new(nodefs, NF_NODE, part, proc);
  }

  if (entry) {
    entry->id = id;
    entry->type = node_type;
    set_text(entry, &canon, &value);
  }

  if (!entry || !entry->text || nodefs_dir_insert(dir, entry) != 0) {
    ctui_logf(E_WRN,
              NF_LOG " - %s: \"%s\" refused (taken, or a node on "
                     "its way)\n",
              proc->name, path);
    if (entry) {
      if (entry->parent) {
        nodefs_detach(nodefs, entry);
      }

      else {
        entry->dead = 1;
        nodefs_entry_free_maybe(entry);
      }
    }

    else {
      free(node_type);
    }

    free(canon.s);
    if (made) {
      nodefs_prune(nodefs, dir, proc->dir);
    }

    return;
  }

  memmove(proc->by_id + at + 1, proc->by_id + at,
          (size_t)(proc->n - at) * sizeof *proc->by_id);
  proc->by_id[at] = entry;
  proc->n++;
  nodefs_emit(nodefs, proc, "new", path, NULL);
}

static void on_set(NODEFS *nodefs, NF_PROC *proc, const CTUI_JSON *msg) {
  NF_ENTRY *entry = node_of(proc, ctui_json_get(msg, "set"));
  if (!entry || entry->type->kind == CTUI_NODE_TRIGGER) {
    ctui_logf(E_WRN, NF_LOG " - %s: a set of no node\n", proc->name);
    return;
  }

  CTUI_NODE_VALUE value = {0};
  CTUI_BUF canon = {0};

  if (value_of(entry->type, ctui_json_str(ctui_json_get(msg, "v"), NULL),
               &value, &canon) != 0) {
    ctui_logf(E_WRN, NF_LOG " - %s: a set of a bad value refused\n",
              proc->name);
    free(canon.s);
    return;
  }

  if (strcmp(canon.s, entry->text) == 0) {
    free(canon.s);
    return;
  }

  set_text(entry, &canon, &value);
  nodefs_node_changed(nodefs, entry);
  CTUI_BUF path = {0};

  nodefs_path(entry, &path);
  nodefs_emit(nodefs, proc, "set", path.s, entry->text);
  free(path.s);
}

static void on_rm(NODEFS *nodefs, NF_PROC *proc, const CTUI_JSON *msg) {
  uint32_t id = node_id(ctui_json_get(msg, "rm"));
  int found;
  int i = id ? id_slot(proc, id, &found) : 0;

  if (!id || !found) {
    return;
  }

  NF_ENTRY *entry = proc->by_id[i];
  memmove(proc->by_id + i, proc->by_id + i + 1,
          (size_t)(proc->n - i - 1) * sizeof *proc->by_id);
  proc->n--;
  CTUI_BUF path = {0};
  nodefs_path(entry, &path);
  NF_ENTRY *dir = entry->parent;

  nodefs_detach(nodefs, entry);
  nodefs_prune(nodefs, dir, proc->dir);
  nodefs_emit(nodefs, proc, "del", path.s, NULL);
  free(path.s);
}

static void on_ack(NODEFS *nodefs, NF_PROC *proc, const CTUI_JSON *msg) {
  const CTUI_JSON *req = ctui_json_get(msg, "ack");
  if (!req || req->type != CTUI_JSON_NUMBER) {
    return;
  }

  NF_PENDING *pending = NULL;
  for (int i = 0; i < nodefs->npend; i++) {
    if (nodefs->pend[i].proc == proc &&
        (double)nodefs->pend[i].id == req->number) {
      pending = &nodefs->pend[i];
      break;
    }
  }

  if (!pending) {
    return; /* answered already: timed out, interrupted */
  }

  int err = ctui_json_int(ctui_json_get(msg, "err"), EIO);
  NF_OPEN *opened = pending->open;

  free(opened->reply.s);
  opened->reply = (CTUI_BUF){0};

  if (err == 0) {
    const char *reply = ctui_json_str(ctui_json_get(msg, "reply"), "");
    if (*reply) {
      ctui_buf_printf(&opened->reply, "%s\n", reply);
    }

    opened->reply_at += (off_t)pending->size;
    nodefs->glue->reply_write(pending->req, pending->size, nodefs->glue_user);
  }

  else {
    if (err < 1 || err > 4095) {
      err = EIO;
    }

    int line = ctui_json_int(ctui_json_get(msg, "line"), -1);
    if (pending->batch_lines && line >= 0 && line < pending->nbatch) {
      ctui_buf_printf(&opened->reply, "line %d: %s\n",
                      pending->batch_lines[line], strerror(err));
    }

    nodefs->glue->reply_err(pending->req, err, nodefs->glue_user);
  }

  nodefs_pending_drop(nodefs, pending);
}

/* a line that isn't begin / commit, now */
static void apply_line(NODEFS *nodefs, NF_PROC *proc, const CTUI_JSON *msg) {
  if (ctui_json_get(msg, "hello")) {
    on_hello(nodefs, proc, msg);
  }

  else if (!proc->dir) {
    ctui_logf(E_WRN, NF_LOG " - pid %d: a line before its hello\n",
              (int)proc->pid);
  }

  else if (ctui_json_get(msg, "pub")) {
    on_pub(nodefs, proc, msg);
  }

  else if (ctui_json_get(msg, "set")) {
    on_set(nodefs, proc, msg);
  }

  else if (ctui_json_get(msg, "rm")) {
    on_rm(nodefs, proc, msg);
  }

  else if (ctui_json_get(msg, "ack")) {
    on_ack(nodefs, proc, msg);
  }
}

static void apply_text(NODEFS *nodefs, NF_PROC *proc, const char *line) {
  char err[96];
  CTUI_JSON *msg = ctui_json_parse(line, err, sizeof err);

  if (msg && msg->type == CTUI_JSON_OBJECT) {
    apply_line(nodefs, proc, msg);
  }

  else {
    ctui_logf(E_WRN, NF_LOG " - pid %d: a line dropped (%s)\n", (int)proc->pid,
              msg ? "not an object" : err);
  }

  ctui_json_free(msg);
}

int nodefs_proc_line(NODEFS *nodefs, NF_PROC *proc, const char *line) {
  /* begin / commit are whole lines of their own (the library's) */
  if (strcmp(line, "{\"begin\":1}") == 0) {
    proc->depth++;
    return 0;
  }

  if (strcmp(line, "{\"commit\":1}") == 0) {
    if (proc->depth > 0 && --proc->depth == 0) {
      /* the held lines, all before any request is answered: nobody
       * reads between them */
      for (int i = 0; i < proc->nheld; i++) {
        apply_text(nodefs, proc, proc->held[i]);
        free(proc->held[i]);
      }

      proc->nheld = 0;
      proc->held_bytes = 0;
    }

    return 0;
  }

  if (proc->depth > 0) {
    size_t len = strlen(line);
    if (proc->nheld >= HELD_MAX_LINES ||
        proc->held_bytes + len > HELD_MAX_BYTES) {
      ctui_logf(E_WRN, NF_LOG " - %s: too much in one begin: dropped\n",
                proc->name ? proc->name : "?");
      return -1;
    }

    if (proc->nheld == proc->held_cap) {
      int cap = proc->held_cap ? proc->held_cap * 2 : 64;
      char **h = realloc(proc->held, (size_t)cap * sizeof *h);

      if (!h) {
        return -1;
      }

      proc->held = h;
      proc->held_cap = cap;
    }

    if (!(proc->held[proc->nheld] = strdup(line))) {
      return -1;
    }

    proc->nheld++;
    proc->held_bytes += len;
    return 0;
  }

  apply_text(nodefs, proc, line);
  return 0;
}

int nodefs_proc_input(NODEFS *nodefs, NF_PROC *proc, const char *buf,
                      size_t len) {
  ctui_buf_add(&proc->in, buf, len);
  if (!proc->in.s) {
    return 0;
  }

  size_t start = 0;
  char *newline;

  while ((newline = memchr(proc->in.s + start, '\n', proc->in.len - start))) {
    *newline = '\0';
    if (nodefs_proc_line(nodefs, proc, proc->in.s + start) != 0) {
      return -1;
    }

    start = (size_t)(newline - proc->in.s) + 1;
  }

  memmove(proc->in.s, proc->in.s + start, proc->in.len - start);
  proc->in.len -= start;
  proc->in.s[proc->in.len] = '\0';

  if (proc->in.len > LINE_MAX_BYTES) {
    ctui_logf(E_WRN, NF_LOG " - %s: a line too long: dropped\n",
              proc->name ? proc->name : "?");
    return -1;
  }

  return 0;
}
