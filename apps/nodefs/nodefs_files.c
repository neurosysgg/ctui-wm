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

static void fire_poll(NODEFS *nodefs, NF_OPEN *opened) {
  if (opened->poll) {
    nodefs->glue->notify_poll(opened->poll, nodefs->glue_user);
    opened->poll = NULL;
  }
}

void nodefs_node_changed(NODEFS *nodefs, NF_ENTRY *entry) {
  entry->gen++;
  nodefs_touch(entry);

  for (NF_OPEN *opened = entry->opens; opened; opened = opened->next) {
    fire_poll(nodefs, opened);
  }
}

/* a waiting read answered with what's queued */
static void deliver(NODEFS *nodefs, NF_OPEN *opened) {
  size_t avail = opened->queue.len - opened->queue_off;
  if (!opened->parked || avail == 0) {
    return;
  }

  size_t size = avail < opened->parked_size ? avail : opened->parked_size;
  void *req = opened->parked;

  opened->parked = NULL;
  nodefs->glue->reply_buf(req, opened->queue.s + opened->queue_off, size,
                          nodefs->glue_user);
  opened->queue_off += size;
}

static void push(NODEFS *nodefs, NF_OPEN *opened, const char *line,
                 size_t len) {
  if (opened->queue_off == opened->queue.len) {
    opened->queue.len = opened->queue_off = 0;
  }

  if (opened->queue.len - opened->queue_off + len > nodefs->queue_max) {
    /* this reader fell behind: it starts over from the tree */
    opened->queue.len = opened->queue_off = 0;
    ctui_buf_add(&opened->queue, "lost\n", 5);
  }

  else {
    ctui_buf_add(&opened->queue, line, len);
  }

  deliver(nodefs, opened);
  fire_poll(nodefs, opened);
}

static void push_all(NODEFS *nodefs, NF_ENTRY *events, const CTUI_BUF *line) {
  if (!events || !line->s) {
    return;
  }

  for (NF_OPEN *opened = events->opens; opened; opened = opened->next) {
    push(nodefs, opened, line->s, line->len);
  }
}

/* a value on one line: \n and \ escaped */
static void escaped(CTUI_BUF *buf, const char *text) {
  for (; *text; text++) {
    if (*text == '\n') {
      ctui_buf_add(buf, "\\n", 2);
    }

    else if (*text == '\\') {
      ctui_buf_add(buf, "\\\\", 2);
    }

    else {
      ctui_buf_add(buf, text, 1);
    }
  }
}

void nodefs_emit(NODEFS *nodefs, NF_PROC *proc, const char *verb,
                 const char *path, const char *value) {
  CTUI_BUF line = {0};
  CTUI_BUF root = {0};

  ctui_buf_printf(&line, "%s %s", verb, path);
  ctui_buf_printf(&root, "%s %d/%s", verb, (int)proc->pid, path);

  if (value) {
    ctui_buf_add(&line, " ", 1);
    escaped(&line, value);
    ctui_buf_add(&root, " ", 1);
    escaped(&root, value);
  }

  ctui_buf_add(&line, "\n", 1);
  ctui_buf_add(&root, "\n", 1);
  push_all(nodefs, proc->events, &line);
  push_all(nodefs, nodefs->events, &root);
  free(line.s);
  free(root.s);
}

void nodefs_emit_root(NODEFS *nodefs, const char *verb, const char *what) {
  CTUI_BUF line = {0};
  ctui_buf_printf(&line, "%s %s\n", verb, what);
  push_all(nodefs, nodefs->events, &line);
  free(line.s);
}

void nodefs_opens_gone(NODEFS *nodefs, NF_ENTRY *entry) {
  for (NF_OPEN *opened = entry->opens; opened; opened = opened->next) {
    fire_poll(nodefs, opened);
    if (opened->parked && opened->queue.len == opened->queue_off) {
      void *req = opened->parked;
      opened->parked = NULL;
      nodefs->glue->reply_buf(req, "", 0, nodefs->glue_user); /* EOF */
    }
  }
}

/* --- open / release ------------------------------------------------------ */

int nodefs_open(NODEFS *nodefs, NF_ENTRY *entry, int flags, NF_OPEN **out) {
  (void)nodefs;
  if (entry->dead) {
    return ENOENT;
  }

  int writing = (flags & O_ACCMODE) != O_RDONLY;
  switch (entry->kind) {
  case NF_DIR:
    return EISDIR;
  case NF_LINK:
    return ELOOP;
  case NF_NODE:
    if (writing && !(entry->type->flags & CTUI_NODE_WRITABLE)) {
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

  NF_OPEN *opened = calloc(1, sizeof *opened);
  if (!opened) {
    return ENOMEM;
  }

  opened->e = entry;
  opened->flags = flags;
  opened->gen_read = entry->gen; /* poll(2) waits for the next change */
  opened->next = entry->opens;

  if (entry->opens) {
    entry->opens->prev = opened;
  }

  entry->opens = opened;
  *out = opened;
  return 0;
}

void nodefs_release(NODEFS *nodefs, NF_OPEN *opened) {
  NF_ENTRY *entry = opened->e;
  if (opened->prev) {
    opened->prev->next = opened->next;
  }

  else {
    entry->opens = opened->next;
  }

  if (opened->next) {
    opened->next->prev = opened->prev;
  }

  if (opened->poll) {
    nodefs->glue->drop_poll(opened->poll, nodefs->glue_user);
  }

  free(opened->snap.s);
  free(opened->reply.s);
  free(opened->queue.s);
  free(opened);
  nodefs_entry_free_maybe(entry);
}

/* --- read ---------------------------------------------------------------- */

/* a reply read from where the write that made it ended (or from 0) */
static off_t reply_off(const NF_OPEN *opened, off_t off) {
  return off >= opened->reply_at ? off - opened->reply_at : off;
}

static int slice(const CTUI_BUF *buf, off_t off, size_t size,
                 const char **text_at, size_t *len) {
  size_t have = buf->s ? buf->len : 0;
  if (off < 0 || (size_t)off >= have) {
    *text_at = "";
    *len = 0;
    return 1;
  }

  *text_at = buf->s + off;
  *len = have - (size_t)off < size ? have - (size_t)off : size;
  return 1;
}

static void snapshot(NF_OPEN *opened, const char *text) {
  free(opened->snap.s);
  opened->snap = (CTUI_BUF){0};
  ctui_buf_printf(&opened->snap, "%s\n", text);
}

int nodefs_read(NODEFS *nodefs, NF_OPEN *opened, off_t off, size_t size,
                void *req, const char **text_at, size_t *len) {
  (void)nodefs;
  NF_ENTRY *entry = opened->e;

  switch (entry->kind) {
  case NF_NODE:
    if (entry->dead) {
      return -ENOENT;
    }

    if (entry->type->kind == CTUI_NODE_TRIGGER) {
      return slice(&opened->reply, reply_off(opened, off), size, text_at, len);
    }

    /* a snapshot at 0, the rest of a long value from the same one */
    if (off == 0 || !opened->snap.s) {
      snapshot(opened, entry->text);
      opened->gen_read = entry->gen;
    }

    return slice(&opened->snap, off, size, text_at, len);
  case NF_NAME:
    if (entry->dead || !entry->proc) {
      return -ENOENT;
    }

    if (off == 0 || !opened->snap.s) {
      snapshot(opened, entry->proc->name);
    }

    return slice(&opened->snap, off, size, text_at, len);
  case NF_BATCH:
    return slice(&opened->reply, reply_off(opened, off), size, text_at, len);
  case NF_EVENTS: {
    size_t avail = opened->queue.len - opened->queue_off;
    if (avail) {
      *text_at = opened->queue.s + opened->queue_off;
      *len = avail < size ? avail : size;
      opened->queue_off += *len; /* the glue copies it before anything else */

      return 1;
    }

    if (entry->dead) {
      *text_at = "";
      *len = 0;
      return 1;
    }

    if (opened->flags & O_NONBLOCK) {
      return -EAGAIN;
    }

    if (opened->parked) {
      return -EBUSY;
    }

    opened->parked = req;
    opened->parked_size = size;
    return 0;
  }

  default:
    return -EINVAL;
  }
}

/* --- write --------------------------------------------------------------- */

static void send_write(NODEFS *nodefs, NF_PROC *proc, uint64_t req,
                       uint32_t node, const char *text, size_t len) {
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
  nodefs_proc_send(nodefs, proc, &line);
  free(line.s);
  free(copy);
}

static int write_node(NODEFS *nodefs, NF_OPEN *opened, const char *buf,
                      size_t size, void *req) {
  NF_ENTRY *entry = opened->e;
  if (entry->dead || !entry->proc) {
    return -ENOENT;
  }

  if (!(entry->type->flags & CTUI_NODE_WRITABLE)) {
    return -EACCES;
  }

  if (size > CTUI_NODE_TEXT_MAX + 1) {
    return -EINVAL;
  }

  CTUI_NODE_VALUE value;
  int err = ctui_node_parse(entry->type, buf, size, &entry->val, &value);

  if (err) {
    return -err;
  }

  free(opened->reply.s);
  opened->reply = (CTUI_BUF){0};
  NF_PENDING *pending =
      nodefs_pending_add(nodefs, entry->proc, opened, req, size);

  if (!pending) {
    return -ENOMEM;
  }

  send_write(nodefs, entry->proc, pending->id, entry->id, buf, size);
  return 0;
}

/* "PATH VALUE" lines, every one checked, then one batch to the owner */
static int write_batch(NODEFS *nodefs, NF_OPEN *opened, const char *buf,
                       size_t size, void *req) {
  NF_PROC *proc = opened->e->proc;
  free(opened->reply.s);
  opened->reply = (CTUI_BUF){0};

  if (opened->e->dead || !proc) {
    return -ENOENT;
  }

  if (size > BATCH_MAX_BYTES) {
    ctui_buf_printf(&opened->reply, "a batch holds up to %d bytes\n",
                    BATCH_MAX_BYTES);
    return -EFBIG;
  }

  char *text = strndup(buf, size);
  int *lines = calloc(BATCH_MAX_LINES, sizeof *lines);
  CTUI_BUF msg = {0};
  int err = 0;
  int count = 0;
  int lineno = 0;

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

      NF_ENTRY *entry =
          ctui_node_path_ok(cur) ? nodefs_walk(proc->dir, cur) : NULL;
      CTUI_NODE_VALUE json_value;

      if (count == BATCH_MAX_LINES) {
        err = EFBIG;
      }

      else if (!entry || entry->kind != NF_NODE) {
        err = ENOENT;
      }

      else if (!(entry->type->flags & CTUI_NODE_WRITABLE)) {
        err = EACCES;
      }

      else {
        err = ctui_node_parse(entry->type, value, strlen(value), &entry->val,
                              &json_value);
      }

      if (!err) {
        ctui_buf_printf(&msg, "%s[%u,", count ? "," : "", entry->id);
        ctui_json_quote(&msg, value);
        ctui_buf_add(&msg, "]", 1);
        lines[count++] = lineno;
      }
    }

    cur = end ? end + 1 : NULL;
  }

  if (err) {
    ctui_buf_printf(&opened->reply, "line %d: %s\n", lineno, strerror(err));
  }

  free(text);
  if (!err && count == 0) {
    free(lines);
    free(msg.s);
    return 1; /* nothing to do */
  }

  NF_PENDING *pending =
      err ? NULL : nodefs_pending_add(nodefs, proc, opened, req, size);
  if (!pending) {
    free(lines);
    free(msg.s);
    return -(err ? err : ENOMEM);
  }

  pending->batch_lines = lines;
  pending->nbatch = count;
  CTUI_BUF line = {0};

  ctui_buf_printf(&line, "{\"batch\":%llu,\"w\":[%s]}",
                  (unsigned long long)pending->id, msg.s);
  nodefs_proc_send(nodefs, proc, &line);
  free(line.s);
  free(msg.s);

  return 0;
}

int nodefs_write(NODEFS *nodefs, NF_OPEN *opened, const char *buf, size_t size,
                 off_t off, void *req) {
  /* a failed write leaves the file's offset where it was, one that went
   * through moves it past itself (on_ack's) */
  opened->reply_at = off;
  int wrote;

  switch (opened->e->kind) {
  case NF_NODE:
    wrote = write_node(nodefs, opened, buf, size, req);
    break;
  case NF_BATCH:
    wrote = write_batch(nodefs, opened, buf, size, req);
    break;
  default:
    wrote = -EACCES;
  }

  if (wrote > 0) {
    opened->reply_at += (off_t)size;
  }

  return wrote;
}

/* --- poll, interrupts ---------------------------------------------------- */

unsigned nodefs_poll(NODEFS *nodefs, NF_OPEN *opened, void *poll_handle) {
  NF_ENTRY *entry = opened->e;
  unsigned ready = 0;

  switch (entry->kind) {
  case NF_NODE:
  case NF_NAME:
    if (entry->dead) {
      ready = POLLERR | POLLHUP | POLLPRI | POLLIN;
    }

    else if (entry->gen != opened->gen_read) {
      ready = POLLPRI | POLLIN; /* sysfs's: read it again */
    }

    break;
  case NF_EVENTS:
    if (opened->queue.len > opened->queue_off) {
      ready = POLLIN;
    }

    else if (entry->dead) {
      ready = POLLIN | POLLHUP;
    }

    break;
  default:
    ready = POLLIN | POLLOUT;
  }

  if (poll_handle) {
    if (opened->poll) {
      nodefs->glue->drop_poll(opened->poll, nodefs->glue_user);
      opened->poll = NULL;
    }

    if (ready) {
      nodefs->glue->drop_poll(poll_handle, nodefs->glue_user);
    }

    else {
      opened->poll = poll_handle;
    }
  }

  return ready;
}

static int unpark(NODEFS *nodefs, NF_ENTRY *events, void *req) {
  for (NF_OPEN *opened = events ? events->opens : NULL; opened;
       opened = opened->next) {
    if (opened->parked == req) {
      opened->parked = NULL;
      nodefs->glue->reply_err(req, EINTR, nodefs->glue_user);
      return 1;
    }
  }

  return 0;
}

void nodefs_interrupt(NODEFS *nodefs, void *req) {
  for (int i = 0; i < nodefs->npend; i++) {
    if (nodefs->pend[i].req == req) {
      nodefs->glue->reply_err(req, EINTR, nodefs->glue_user);
      nodefs_pending_drop(nodefs, &nodefs->pend[i]);
      return;
    }
  }

  if (unpark(nodefs, nodefs->events, req)) {
    return;
  }

  for (int i = 0; i < nodefs->nprocs; i++) {
    if (unpark(nodefs, nodefs->procs[i]->events, req)) {
      return;
    }
  }
}
