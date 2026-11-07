/* ctui-nodefs: the file operations -- open, read, write (to the owner),
 * batches, poll, the events files */
#define _GNU_SOURCE /* strndup, clock_gettime */

#include "nodefs_internal.h"

#include "ctui.h"
#include "json/json.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BATCH_MAX_BYTES (64 * 1024)
#define BATCH_MAX_LINES 1024

/* --- watching ------------------------------------------------------------ */

static void fire_poll(NODEFS *fs, NF_OPEN *o) {
  if (o->poll) {
    fs->glue->notify_poll(o->poll, fs->glue_user);
    o->poll = NULL;
  }
}

void nodefs_node_changed(NODEFS *fs, NF_ENTRY *e) {
  e->gen++;
  nodefs_touch(e);
  for (NF_OPEN *o = e->opens; o; o = o->next) {
    fire_poll(fs, o);
  }
}

/* a waiting read answered with what's queued */
static void deliver(NODEFS *fs, NF_OPEN *o) {
  size_t avail = o->queue.len - o->queue_off;
  if (!o->parked || avail == 0) {
    return;
  }
  size_t n = avail < o->parked_size ? avail : o->parked_size;
  void *req = o->parked;
  o->parked = NULL;
  fs->glue->reply_buf(req, o->queue.s + o->queue_off, n, fs->glue_user);
  o->queue_off += n;
}

static void push(NODEFS *fs, NF_OPEN *o, const char *line, size_t len) {
  if (o->queue_off == o->queue.len) {
    o->queue.len = o->queue_off = 0;
  }
  if (o->queue.len - o->queue_off + len > fs->queue_max) {
    /* this reader fell behind: it starts over from the tree */
    o->queue.len = o->queue_off = 0;
    ctui_buf_add(&o->queue, "lost\n", 5);
  } else {
    ctui_buf_add(&o->queue, line, len);
  }
  deliver(fs, o);
  fire_poll(fs, o);
}

static void push_all(NODEFS *fs, NF_ENTRY *events, const CTUI_BUF *line) {
  if (!events || !line->s) {
    return;
  }
  for (NF_OPEN *o = events->opens; o; o = o->next) {
    push(fs, o, line->s, line->len);
  }
}

/* a value on one line: \n and \ escaped */
static void escaped(CTUI_BUF *b, const char *s) {
  for (; *s; s++) {
    if (*s == '\n') {
      ctui_buf_add(b, "\\n", 2);
    } else if (*s == '\\') {
      ctui_buf_add(b, "\\\\", 2);
    } else {
      ctui_buf_add(b, s, 1);
    }
  }
}

void nodefs_emit(NODEFS *fs, NF_PROC *p, const char *verb, const char *path,
                 const char *value) {
  CTUI_BUF line = {0}, root = {0};
  ctui_buf_printf(&line, "%s %s", verb, path);
  ctui_buf_printf(&root, "%s %d/%s", verb, (int)p->pid, path);
  if (value) {
    ctui_buf_add(&line, " ", 1);
    escaped(&line, value);
    ctui_buf_add(&root, " ", 1);
    escaped(&root, value);
  }
  ctui_buf_add(&line, "\n", 1);
  ctui_buf_add(&root, "\n", 1);
  push_all(fs, p->events, &line);
  push_all(fs, fs->events, &root);
  free(line.s);
  free(root.s);
}

void nodefs_emit_root(NODEFS *fs, const char *verb, const char *what) {
  CTUI_BUF line = {0};
  ctui_buf_printf(&line, "%s %s\n", verb, what);
  push_all(fs, fs->events, &line);
  free(line.s);
}

void nodefs_opens_gone(NODEFS *fs, NF_ENTRY *e) {
  for (NF_OPEN *o = e->opens; o; o = o->next) {
    fire_poll(fs, o);
    if (o->parked && o->queue.len == o->queue_off) {
      void *req = o->parked;
      o->parked = NULL;
      fs->glue->reply_buf(req, "", 0, fs->glue_user); /* EOF */
    }
  }
}

/* --- open / release ------------------------------------------------------ */

int nodefs_open(NODEFS *fs, NF_ENTRY *e, int flags, NF_OPEN **out) {
  (void)fs;
  if (e->dead) {
    return ENOENT;
  }
  int writing = (flags & O_ACCMODE) != O_RDONLY;
  switch (e->kind) {
  case NF_DIR:
    return EISDIR;
  case NF_LINK:
    return ELOOP;
  case NF_NODE:
    if (writing && !(e->type->flags & CTUI_NODE_WRITABLE)) {
      return EACCES;
    }
    break;
  case NF_NAME:
  case NF_EVENTS:
    if (writing) {
      return EACCES;
    }
    break;
  case NF_BATCH:
    break;
  }
  NF_OPEN *o = calloc(1, sizeof *o);
  if (!o) {
    return ENOMEM;
  }
  o->e = e;
  o->flags = flags;
  o->gen_read = e->gen; /* poll(2) waits for the next change */
  o->next = e->opens;
  if (e->opens) {
    e->opens->prev = o;
  }
  e->opens = o;
  *out = o;
  return 0;
}

void nodefs_release(NODEFS *fs, NF_OPEN *o) {
  NF_ENTRY *e = o->e;
  if (o->prev) {
    o->prev->next = o->next;
  } else {
    e->opens = o->next;
  }
  if (o->next) {
    o->next->prev = o->prev;
  }
  if (o->poll) {
    fs->glue->drop_poll(o->poll, fs->glue_user);
  }
  free(o->snap.s);
  free(o->reply.s);
  free(o->queue.s);
  free(o);
  nodefs_entry_free_maybe(e);
}

/* --- read ---------------------------------------------------------------- */

/* a reply read from where the write that made it ended (or from 0) */
static off_t reply_off(const NF_OPEN *o, off_t off) {
  return off >= o->reply_at ? off - o->reply_at : off;
}

static int slice(const CTUI_BUF *b, off_t off, size_t size, const char **s,
                 size_t *len) {
  size_t have = b->s ? b->len : 0;
  if (off < 0 || (size_t)off >= have) {
    *s = "";
    *len = 0;
    return 1;
  }
  *s = b->s + off;
  *len = have - (size_t)off < size ? have - (size_t)off : size;
  return 1;
}

static void snapshot(NF_OPEN *o, const char *text) {
  free(o->snap.s);
  o->snap = (CTUI_BUF){0};
  ctui_buf_printf(&o->snap, "%s\n", text);
}

int nodefs_read(NODEFS *fs, NF_OPEN *o, off_t off, size_t size, void *req,
                const char **s, size_t *len) {
  (void)fs;
  NF_ENTRY *e = o->e;
  switch (e->kind) {
  case NF_NODE:
    if (e->dead) {
      return -ENOENT;
    }
    if (e->type->kind == CTUI_NODE_TRIGGER) {
      return slice(&o->reply, reply_off(o, off), size, s, len);
    }
    /* a snapshot at 0, the rest of a long value from the same one */
    if (off == 0 || !o->snap.s) {
      snapshot(o, e->text);
      o->gen_read = e->gen;
    }
    return slice(&o->snap, off, size, s, len);
  case NF_NAME:
    if (e->dead || !e->proc) {
      return -ENOENT;
    }
    if (off == 0 || !o->snap.s) {
      snapshot(o, e->proc->name);
    }
    return slice(&o->snap, off, size, s, len);
  case NF_BATCH:
    return slice(&o->reply, reply_off(o, off), size, s, len);
  case NF_EVENTS: {
    size_t avail = o->queue.len - o->queue_off;
    if (avail) {
      *s = o->queue.s + o->queue_off;
      *len = avail < size ? avail : size;
      o->queue_off += *len; /* the glue copies it before anything else */
      return 1;
    }
    if (e->dead) {
      *s = "";
      *len = 0;
      return 1;
    }
    if (o->flags & O_NONBLOCK) {
      return -EAGAIN;
    }
    if (o->parked) {
      return -EBUSY;
    }
    o->parked = req;
    o->parked_size = size;
    return 0;
  }
  default:
    return -EINVAL;
  }
}

/* --- write --------------------------------------------------------------- */

static void send_write(NODEFS *fs, NF_PROC *p, uint64_t req, uint32_t node,
                       const char *text, size_t len) {
  char *copy = strndup(text, len);
  if (!copy) {
    return;
  }
  CTUI_BUF line = {0};
  ctui_buf_printf(&line,
                  "{\"write\":%llu,\"node\":%u,\"v\":", (unsigned long long)req,
                  node);
  ctui_json_quote(&line, copy);
  ctui_buf_add(&line, "}", 1);
  nodefs_proc_send(fs, p, &line);
  free(line.s);
  free(copy);
}

static int write_node(NODEFS *fs, NF_OPEN *o, const char *buf, size_t size,
                      void *req) {
  NF_ENTRY *e = o->e;
  if (e->dead || !e->proc) {
    return -ENOENT;
  }
  if (!(e->type->flags & CTUI_NODE_WRITABLE)) {
    return -EACCES;
  }
  if (size > CTUI_NODE_TEXT_MAX + 1) {
    return -EINVAL;
  }
  CTUI_NODE_VALUE v;
  int err = ctui_node_parse(e->type, buf, size, &e->val, &v);
  if (err) {
    return -err;
  }
  free(o->reply.s);
  o->reply = (CTUI_BUF){0};
  NF_PENDING *pd = nodefs_pending_add(fs, e->proc, o, req, size);
  if (!pd) {
    return -ENOMEM;
  }
  send_write(fs, e->proc, pd->id, e->id, buf, size);
  return 0;
}

/* "PATH VALUE" lines, every one checked, then one batch to the owner */
static int write_batch(NODEFS *fs, NF_OPEN *o, const char *buf, size_t size,
                       void *req) {
  NF_PROC *p = o->e->proc;
  free(o->reply.s);
  o->reply = (CTUI_BUF){0};
  if (o->e->dead || !p) {
    return -ENOENT;
  }
  if (size > BATCH_MAX_BYTES) {
    ctui_buf_printf(&o->reply, "a batch holds up to %d bytes\n",
                    BATCH_MAX_BYTES);
    return -EFBIG;
  }
  char *text = strndup(buf, size);
  int *lines = calloc(BATCH_MAX_LINES, sizeof *lines);
  CTUI_BUF msg = {0};
  int err = 0, count = 0, lineno = 0;
  if (!text || !lines) {
    err = ENOMEM;
  }
  char *cur = text;
  while (!err && cur && *cur) {
    char *end = strchr(cur, '\n');
    if (end) {
      *end = '\0';
    }
    lineno++;
    if (*cur) {
      char *space = strchr(cur, ' ');
      const char *value = space ? space + 1 : "";
      if (space) {
        *space = '\0';
      }
      NF_ENTRY *e = ctui_node_path_ok(cur) ? nodefs_walk(p->dir, cur) : NULL;
      CTUI_NODE_VALUE v;
      if (count == BATCH_MAX_LINES) {
        err = EFBIG;
      } else if (!e || e->kind != NF_NODE) {
        err = ENOENT;
      } else if (!(e->type->flags & CTUI_NODE_WRITABLE)) {
        err = EACCES;
      } else {
        err = ctui_node_parse(e->type, value, strlen(value), &e->val, &v);
      }
      if (!err) {
        ctui_buf_printf(&msg, "%s[%u,", count ? "," : "", e->id);
        ctui_json_quote(&msg, value);
        ctui_buf_add(&msg, "]", 1);
        lines[count++] = lineno;
      }
    }
    cur = end ? end + 1 : NULL;
  }
  if (err) {
    ctui_buf_printf(&o->reply, "line %d: %s\n", lineno, strerror(err));
  }
  free(text);
  if (!err && count == 0) {
    free(lines);
    free(msg.s);
    return 1; /* nothing to do */
  }
  NF_PENDING *pd = err ? NULL : nodefs_pending_add(fs, p, o, req, size);
  if (!pd) {
    free(lines);
    free(msg.s);
    return -(err ? err : ENOMEM);
  }
  pd->batch_lines = lines;
  pd->nbatch = count;
  CTUI_BUF line = {0};
  ctui_buf_printf(&line, "{\"batch\":%llu,\"w\":[%s]}",
                  (unsigned long long)pd->id, msg.s);
  nodefs_proc_send(fs, p, &line);
  free(line.s);
  free(msg.s);
  return 0;
}

int nodefs_write(NODEFS *fs, NF_OPEN *o, const char *buf, size_t size,
                 off_t off, void *req) {
  /* a failed write leaves the file's offset where it was, one that went
   * through moves it past itself (on_ack's) */
  o->reply_at = off;
  int r;
  switch (o->e->kind) {
  case NF_NODE:
    r = write_node(fs, o, buf, size, req);
    break;
  case NF_BATCH:
    r = write_batch(fs, o, buf, size, req);
    break;
  default:
    r = -EACCES;
  }
  if (r > 0) {
    o->reply_at += (off_t)size;
  }
  return r;
}

/* --- poll, interrupts ---------------------------------------------------- */

unsigned nodefs_poll(NODEFS *fs, NF_OPEN *o, void *ph) {
  NF_ENTRY *e = o->e;
  unsigned ready = 0;
  switch (e->kind) {
  case NF_NODE:
  case NF_NAME:
    if (e->dead) {
      ready = POLLERR | POLLHUP | POLLPRI | POLLIN;
    } else if (e->gen != o->gen_read) {
      ready = POLLPRI | POLLIN; /* sysfs's: read it again */
    }
    break;
  case NF_EVENTS:
    if (o->queue.len > o->queue_off) {
      ready = POLLIN;
    } else if (e->dead) {
      ready = POLLIN | POLLHUP;
    }
    break;
  default:
    ready = POLLIN | POLLOUT;
  }
  if (ph) {
    if (o->poll) {
      fs->glue->drop_poll(o->poll, fs->glue_user);
      o->poll = NULL;
    }
    if (ready) {
      fs->glue->drop_poll(ph, fs->glue_user);
    } else {
      o->poll = ph;
    }
  }
  return ready;
}

static int unpark(NODEFS *fs, NF_ENTRY *events, void *req) {
  for (NF_OPEN *o = events ? events->opens : NULL; o; o = o->next) {
    if (o->parked == req) {
      o->parked = NULL;
      fs->glue->reply_err(req, EINTR, fs->glue_user);
      return 1;
    }
  }
  return 0;
}

void nodefs_interrupt(NODEFS *fs, void *req) {
  for (int i = 0; i < fs->npend; i++) {
    if (fs->pend[i].req == req) {
      fs->glue->reply_err(req, EINTR, fs->glue_user);
      nodefs_pending_drop(fs, &fs->pend[i]);
      return;
    }
  }
  if (unpark(fs, fs->events, req)) {
    return;
  }
  for (int i = 0; i < fs->nprocs; i++) {
    if (unpark(fs, fs->procs[i]->events, req)) {
      return;
    }
  }
}
