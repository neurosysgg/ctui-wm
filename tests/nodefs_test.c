/* ctui-nodefs's logic (apps/nodefs) without the kernel: apps on
 * socketpairs speaking the wire, the file operations called as the glue
 * calls them, its answers caught by a fake glue. The tree an app's hello
 * and pubs make (by-name/, implied directories, refusals), stat and
 * xattrs, reads (snapshots, offsets), writes to the owner and its acks
 * (errnos, a trigger's reply, timeouts, an owner gone: EIO), batches,
 * begin / commit held until the commit, poll(2), the events files (fan
 * out, escaping, overflow, EOF), interrupts, and entries kept for the
 * kernel and open files after they went. tests/nodefs_mount_test.c runs
 * the same through a real mount. */
#define _GNU_SOURCE

#include "nodefs/nodefs.h"

#include "ctui.h"
#include "ctui_test.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* --- the fake glue ------------------------------------------------------- */

typedef struct {
  int answered; /* how many replies */
  int err;      /* the last: an errno, or 0 */
  size_t count; /* reply_write's */
  char buf[512];
  size_t len; /* reply_buf's */
  void *req;
  int polls;   /* notify_poll's */
  int dropped; /* drop_poll's */
} SEEN;

static SEEN seen;

static void g_write(void *req, size_t count, void *ctx) {
  (void)ctx;
  seen.answered++;
  seen.err = 0;
  seen.count = count;
  seen.req = req;
}
static void g_err(void *req, int err, void *ctx) {
  (void)ctx;
  seen.answered++;
  seen.err = err;
  seen.req = req;
}
static void g_buf(void *req, const char *text, size_t len, void *ctx) {
  (void)ctx;
  seen.answered++;
  seen.err = 0;
  seen.req = req;
  seen.len = len < sizeof seen.buf - 1 ? len : sizeof seen.buf - 1;
  memcpy(seen.buf, text, seen.len);
  seen.buf[seen.len] = '\0';
}
static void g_notify(void *poll_handle, void *ctx) {
  (void)poll_handle, (void)ctx;
  seen.polls++;
}
static void g_drop(void *poll_handle, void *ctx) {
  (void)poll_handle, (void)ctx;
  seen.dropped++;
}
static const NF_GLUE GLUE = {g_write, g_err, g_buf, g_notify, g_drop};

static int64_t g_now;
static int64_t fake_now(void) { return g_now; }

/* --- an app on a socketpair ---------------------------------------------- */

typedef struct {
  int fd; /* the app's end */
  NF_PROC *p;
  char got[8192];
} APP;

static APP app_new(NODEFS *nodefs, pid_t pid) {
  int pair[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair) != 0) {
    perror("socketpair");
    exit(1);
  }

  APP app = {.fd = pair[0]};
  app.p = nodefs_proc_add(nodefs, pair[1], pid, getuid());
  return app;
}

static void say(NODEFS *nodefs, APP *app, const char *line) {
  char buf[4096];
  snprintf(buf, sizeof buf, "%s\n", line);
  nodefs_proc_input(nodefs, app->p, buf, strlen(buf));
}

/* what the daemon sent the app since the last call */
static const char *heard(APP *app) {
  ssize_t got_len = read(app->fd, app->got, sizeof app->got - 1);
  app->got[got_len > 0 ? got_len : 0] = '\0';
  return app->got;
}

static NF_ENTRY *at(NODEFS *nodefs, const char *path) {
  NF_ENTRY *entry = nodefs->root;
  char buf[256];

  snprintf(buf, sizeof buf, "%s", path);
  for (char *part = strtok(buf, "/"); part && entry; part = strtok(NULL, "/")) {
    entry = nodefs_lookup(nodefs, entry, part);
    if (entry) {
      nodefs_forget(nodefs, entry, 1);
    }
  }

  return entry;
}

static const char *text_of(NODEFS *nodefs, NF_OPEN *opened, off_t off) {
  static char buf[512];
  const char *text;
  size_t len;
  int rc = nodefs_read(nodefs, opened, off, sizeof buf - 1, NULL, &text, &len);

  if (rc != 1) {
    snprintf(buf, sizeof buf, "(read %d)", rc);
    return buf;
  }

  memcpy(buf, text, len);
  buf[len] = '\0';
  return buf;
}

/* opens path, reads it whole, closes it */
static const char *cat(NODEFS *nodefs, const char *path) {
  static char buf[512];
  NF_ENTRY *entry = at(nodefs, path);
  NF_OPEN *opened;

  if (!entry || nodefs_open(nodefs, entry, O_RDONLY, &opened) != 0) {
    return "(no file)";
  }

  snprintf(buf, sizeof buf, "%s", text_of(nodefs, opened, 0));
  nodefs_release(nodefs, opened);
  return buf;
}

static void publish(NODEFS *nodefs, APP *app) {
  say(nodefs, app, "{\"hello\":\"demo\",\"v\":1,\"single\":true}");
  say(nodefs, app,
      "{\"pub\":1,\"path\":\"volume/sink/level\",\"type\":{\"kind\":"
      "\"float\",\"unit\":\"%\",\"min\":0,\"max\":150,\"def\":40,"
      "\"w\":1},\"v\":\"40\"}");
  say(nodefs, app,
      "{\"pub\":2,\"path\":\"notify/new\",\"type\":{\"kind\":"
      "\"trigger\",\"w\":1}}");
  say(nodefs, app,
      "{\"pub\":3,\"path\":\"title\",\"type\":{\"kind\":\"string\"},"
      "\"v\":\"a\\nb\"}");
  say(nodefs, app,
      "{\"pub\":4,\"path\":\"layout\",\"type\":{\"kind\":\"enum\","
      "\"labels\":[\"halves\",\"stack\"],\"def\":0,\"w\":1},"
      "\"v\":\"stack\"}");
}

/* --- the tree ------------------------------------------------------------ */

static void test_tree(void) {
  NODEFS *nodefs = nodefs_new(&GLUE, NULL);
  nodefs->now_ms = fake_now;
  APP app = app_new(nodefs, 4242);

  CTUI_TEST_ASSERT(app.p && !at(nodefs, "4242"),
                   "connected: no directory before the hello");
  CTUI_TEST_ASSERT(!nodefs_proc_add(nodefs, -1, 4242, getuid()) &&
                       !nodefs_proc_add(nodefs, -1, 4243, getuid() + 1),
                   "the same pid twice, another uid: refused");
  publish(nodefs, &app);
  CTUI_TEST_ASSERT(at(nodefs, "4242/volume/sink/level") &&
                       at(nodefs, "4242/notify/new") &&
                       at(nodefs, "4242/name") && at(nodefs, "4242/events") &&
                       at(nodefs, "4242/batch"),
                   "hello and pubs: the directory, its files, the nodes");
  NF_ENTRY *link = at(nodefs, "by-name/demo");

  CTUI_TEST_ASSERT(link && link->kind == NF_LINK &&
                       strcmp(link->link, "../4242") == 0,
                   "single-instance: by-name/demo -> ../4242");
  CTUI_TEST_ASSERT(strcmp(cat(nodefs, "4242/name"), "demo\n") == 0 &&
                       strcmp(cat(nodefs, "4242/volume/sink/level"), "40\n") ==
                           0 &&
                       strcmp(cat(nodefs, "4242/title"), "a\nb\n") == 0,
                   "reads: the name, a value, a string with its newline");

  struct stat file_info;
  nodefs_stat(nodefs, at(nodefs, "4242/volume/sink/level"), &file_info);

  int level_mode = (int)(file_info.st_mode & 07777);
  int level_size = (int)file_info.st_size;
  nodefs_stat(nodefs, at(nodefs, "4242/title"), &file_info);
  int title_mode = (int)(file_info.st_mode & 07777);

  nodefs_stat(nodefs, at(nodefs, "4242/volume"), &file_info);
  CTUI_TEST_ASSERT(level_mode == 0644 && level_size == 3 &&
                       title_mode == 0444 && S_ISDIR(file_info.st_mode),
                   "stat: writable 0644, read-only 0444, the size a read "
                   "gives, directories");

  /* refusals: none of these leave anything */
  int before = app.p->n;
  say(nodefs, &app,
      "{\"pub\":1,\"path\":\"x\",\"type\":{\"kind\":\"bool\"},"
      "\"v\":\"0\"}");
  say(nodefs, &app,
      "{\"pub\":9,\"path\":\"volume/sink/level\",\"type\":{\"kind\":"
      "\"bool\"},\"v\":\"0\"}");
  say(nodefs, &app,
      "{\"pub\":10,\"path\":\"volume/sink/level/deeper\",\"type\":"
      "{\"kind\":\"bool\"},\"v\":\"0\"}");
  say(nodefs, &app,
      "{\"pub\":11,\"path\":\"name\",\"type\":{\"kind\":\"bool\"},"
      "\"v\":\"0\"}");
  say(nodefs, &app,
      "{\"pub\":12,\"path\":\"new/dir/x\",\"type\":{\"kind\":"
      "\"bool\"},\"v\":\"maybe\"}");
  say(nodefs, &app,
      "{\"pub\":13,\"path\":\"../up\",\"type\":{\"kind\":\"bool\"},"
      "\"v\":\"0\"}");
  say(nodefs, &app, "not json at all");
  say(nodefs, &app, "{\"set\":77,\"v\":\"1\"}");
  CTUI_TEST_ASSERT(app.p->n == before && !at(nodefs, "4242/x") &&
                       !at(nodefs, "4242/new"),
                   "refused: a taken id, a taken path, under a node, a "
                   "reserved name, a bad value (its directories undone), "
                   "'..', garbage, an unknown id");

  say(nodefs, &app, "{\"set\":1,\"v\":\"55.5\"}");
  say(nodefs, &app, "{\"set\":1,\"v\":\"500\"}");
  CTUI_TEST_ASSERT(strcmp(cat(nodefs, "4242/volume/sink/level"), "55.5\n") == 0,
                   "set: taken; out of the node's range refused");

  CTUI_BUF buf = {0};
  nodefs_xattr_list(at(nodefs, "4242/volume/sink/level"), &buf);
  int listed = buf.s && memcmp(buf.s,
                               "user.node.kind\0user.node.unit\0"
                               "user.node.range\0",
                               46) == 0;

  free(buf.s);
  buf = (CTUI_BUF){0};
  int range_ok = nodefs_xattr_get(at(nodefs, "4242/volume/sink/level"),
                                  "user.node.range", &buf) == 0 &&
                 strcmp(buf.s, "0 150") == 0;

  free(buf.s);
  buf = (CTUI_BUF){0};
  int labels_ok = nodefs_xattr_get(at(nodefs, "4242/layout"),
                                   "user.node.labels", &buf) == 0 &&
                  strcmp(buf.s, "halves\nstack") == 0;

  free(buf.s);
  buf = (CTUI_BUF){0};
  int none = nodefs_xattr_get(at(nodefs, "4242/layout"), "user.node.range",
                              &buf) == ENODATA &&
             nodefs_xattr_get(at(nodefs, "4242/name"), "user.node.kind",
                              &buf) == ENODATA;

  free(buf.s);
  CTUI_TEST_ASSERT(listed && range_ok && labels_ok && none,
                   "xattrs: listed, a range, labels, none where none apply");

  /* a second "demo" that's single too: no alias */
  APP other_app = app_new(nodefs, 4300);
  say(nodefs, &other_app, "{\"hello\":\"demo\",\"v\":1,\"single\":true}");
  CTUI_TEST_ASSERT(at(nodefs, "4300") &&
                       strcmp(at(nodefs, "by-name/demo")->link, "../4242") == 0,
                   "a second single-instance demo: its directory, no alias");
  say(nodefs, &other_app, "{\"hello\":\"again\",\"v\":1}");
  CTUI_TEST_ASSERT(strcmp(cat(nodefs, "4300/name"), "demo\n") == 0,
                   "a second hello ignored");

  /* rm prunes the directories it leaves empty */
  say(nodefs, &app,
      "{\"pub\":20,\"path\":\"deep/a/b/c\",\"type\":{\"kind\":"
      "\"bool\"},\"v\":\"1\"}");
  say(nodefs, &app,
      "{\"pub\":21,\"path\":\"deep/x\",\"type\":{\"kind\":"
      "\"bool\"},\"v\":\"1\"}");
  say(nodefs, &app, "{\"rm\":20}");
  CTUI_TEST_ASSERT(!at(nodefs, "4242/deep/a") && at(nodefs, "4242/deep/x"),
                   "rm: emptied directories pruned, a busy one kept");
  say(nodefs, &app, "{\"rm\":21}");
  CTUI_TEST_ASSERT(!at(nodefs, "4242/deep"), "rm: up to the app's directory");

  nodefs_proc_remove(nodefs, app.p);
  CTUI_TEST_ASSERT(!at(nodefs, "4242") && at(nodefs, "by-name/demo") &&
                       strcmp(at(nodefs, "by-name/demo")->link, "../4300") == 0,
                   "the first gone: its directory with it, the alias to the "
                   "second");
  nodefs_proc_remove(nodefs, other_app.p);
  CTUI_TEST_ASSERT(!at(nodefs, "4300") && !at(nodefs, "by-name/demo") &&
                       nodefs->root->nkids == 2,
                   "the second gone: its directory and alias with it");
  close(app.fd);
  close(other_app.fd);
  nodefs_free(nodefs);
}

/* --- reads, writes, acks ------------------------------------------------- */

static void test_writes(void) {
  NODEFS *nodefs = nodefs_new(&GLUE, NULL);
  nodefs->now_ms = fake_now;
  g_now = 1000;
  APP app = app_new(nodefs, 5000);

  publish(nodefs, &app);
  heard(&app);

  NF_OPEN *opened;
  NF_ENTRY *level = at(nodefs, "5000/volume/sink/level");
  CTUI_TEST_ASSERT(nodefs_open(nodefs, level, O_RDWR, &opened) == 0,
                   "open a writable node");
  int rc = nodefs_write(nodefs, opened, "+=2\n", 4, 0, (void *)0x11);

  CTUI_TEST_ASSERT(rc == 0 &&
                       strcmp(heard(&app), "{\"write\":1,\"node\":1,"
                                           "\"v\":\"+=2\\u000a\"}\n") == 0,
                   "a write: kept, sent to the owner as written");
  memset(&seen, 0, sizeof seen);
  say(nodefs, &app, "{\"set\":1,\"v\":\"42\"}");
  say(nodefs, &app, "{\"ack\":1,\"err\":0}");
  CTUI_TEST_ASSERT(seen.answered == 1 && seen.err == 0 && seen.count == 4 &&
                       seen.req == (void *)0x11 &&
                       strcmp(text_of(nodefs, opened, 0), "42\n") == 0,
                   "its ack: the write answered with its size, the value "
                   "set before it");
  say(nodefs, &app, "{\"ack\":1,\"err\":0}");
  CTUI_TEST_ASSERT(seen.answered == 1, "a second ack for it ignored");

  CTUI_TEST_ASSERT(nodefs_write(nodefs, opened, "200", 3, 0, NULL) == -ERANGE &&
                       nodefs_write(nodefs, opened, "loud", 4, 0, NULL) ==
                           -EINVAL &&
                       strcmp(heard(&app), "") == 0,
                   "the daemon refuses what the grammar does: nothing sent");

  memset(&seen, 0, sizeof seen);
  nodefs_write(nodefs, opened, "13", 2, 0, (void *)0x12);
  say(nodefs, &app, "{\"ack\":2,\"err\":16}");
  CTUI_TEST_ASSERT(seen.err == EBUSY, "the owner's errno to the writer");
  nodefs_write(nodefs, opened, "14", 2, 0, (void *)0x13);
  say(nodefs, &app, "{\"ack\":3,\"err\":99999}");
  CTUI_TEST_ASSERT(seen.err == EIO, "an errno out of range: EIO");

  /* a timeout, then the late ack */
  memset(&seen, 0, sizeof seen);
  nodefs_write(nodefs, opened, "15", 2, 0, (void *)0x14);
  CTUI_TEST_ASSERT(nodefs_tick(nodefs) == 2000, "the next deadline: 2 s");
  g_now += 2000;
  nodefs_tick(nodefs);
  CTUI_TEST_ASSERT(seen.err == ETIMEDOUT && nodefs->npend == 0,
                   "not answered in time: ETIMEDOUT");
  say(nodefs, &app, "{\"ack\":4,\"err\":0}");
  CTUI_TEST_ASSERT(seen.answered == 1, "the late ack ignored");

  /* an interrupted write */
  memset(&seen, 0, sizeof seen);
  nodefs_write(nodefs, opened, "16", 2, 0, (void *)0x15);
  nodefs_interrupt(nodefs, (void *)0x15);
  CTUI_TEST_ASSERT(seen.err == EINTR && nodefs->npend == 0,
                   "interrupted: EINTR, forgotten");
  nodefs_release(nodefs, opened);
  heard(&app);

  /* a trigger's reply, read from where its write left the offset */
  NF_ENTRY *new = at(nodefs, "5000/notify/new");
  nodefs_open(nodefs, new, O_RDWR, &opened);
  nodefs_write(nodefs, opened, "hi\n", 3, 0, (void *)0x16);
  say(nodefs, &app, "{\"ack\":6,\"err\":0,\"reply\":\"42\"}");
  CTUI_TEST_ASSERT(strcmp(text_of(nodefs, opened, 3), "42\n") == 0 &&
                       strcmp(text_of(nodefs, opened, 0), "42\n") == 0,
                   "a trigger: its reply on the same open file");
  nodefs_release(nodefs, opened);

  CTUI_TEST_ASSERT(nodefs_open(nodefs, at(nodefs, "5000/title"), O_WRONLY,
                               &opened) == EACCES &&
                       nodefs_open(nodefs, at(nodefs, "5000/name"), O_WRONLY,
                                   &opened) == EACCES &&
                       nodefs_open(nodefs, at(nodefs, "5000/volume"), O_RDONLY,
                                   &opened) == EISDIR,
                   "open: read-only nodes and name for writing, a directory");

  /* the owner goes with a write waiting */
  memset(&seen, 0, sizeof seen);
  nodefs_open(nodefs, level, O_RDWR, &opened);
  level->nlookup++; /* the kernel still knows it */
  nodefs_write(nodefs, opened, "1", 1, 0, (void *)0x17);
  nodefs_proc_remove(nodefs, app.p);
  CTUI_TEST_ASSERT(seen.err == EIO && level->dead,
                   "the owner gone: its waiting write EIO, its nodes dead");
  CTUI_TEST_ASSERT(nodefs_write(nodefs, opened, "1", 1, 0, NULL) == -ENOENT &&
                       strcmp(text_of(nodefs, opened, 0), "(read -2)") == 0,
                   "a dead node open: ENOENT both ways");
  nodefs_release(nodefs, opened);
  nodefs_forget(nodefs, level, 1); /* freed here: ASan sees a use after */
  close(app.fd);
  nodefs_free(nodefs);
}

static void test_batches(void) {
  NODEFS *nodefs = nodefs_new(&GLUE, NULL);
  nodefs->now_ms = fake_now;
  APP app = app_new(nodefs, 6000);

  publish(nodefs, &app);
  heard(&app);
  NF_OPEN *opened;
  nodefs_open(nodefs, at(nodefs, "6000/batch"), O_RDWR, &opened);

  const char *ok = "volume/sink/level 12\n\nlayout halves\nnotify/new\n";
  CTUI_TEST_ASSERT(
      nodefs_write(nodefs, opened, ok, strlen(ok), 0, (void *)0x21) == 0 &&
          strcmp(heard(&app), "{\"batch\":1,\"w\":[[1,\"12\"],[4,\"halves\"],"
                              "[2,\"\"]]}\n") == 0,
      "a batch: one line to the owner, blank lines skipped");
  memset(&seen, 0, sizeof seen);
  say(nodefs, &app, "{\"ack\":1,\"err\":34,\"line\":1}");
  CTUI_TEST_ASSERT(seen.err == ERANGE &&
                       strncmp(text_of(nodefs, opened, 0), "line 3: ", 8) == 0,
                   "its owner refused one: the errno, and the file's line "
                   "number read back");
  const char *bad = "volume/sink/level 12\nnope 1\n";
  CTUI_TEST_ASSERT(
      nodefs_write(nodefs, opened, bad, strlen(bad), 0, NULL) == -ENOENT &&
          strncmp(text_of(nodefs, opened, 0), "line 2: ", 8) == 0 &&
          strcmp(heard(&app), "") == 0,
      "an unknown path: refused here, nothing sent");
  const char *read_only = "title x\n";
  const char *range = "volume/sink/level 999\n";

  CTUI_TEST_ASSERT(nodefs_write(nodefs, opened, read_only, strlen(read_only), 0,
                                NULL) == -EACCES &&
                       nodefs_write(nodefs, opened, range, strlen(range), 0,
                                    NULL) == -ERANGE &&
                       nodefs_write(nodefs, opened, "\n\n", 2, 0, NULL) == 1,
                   "read-only, out of range refused; an empty batch done");
  nodefs_release(nodefs, opened);
  nodefs_proc_remove(nodefs, app.p);
  close(app.fd);
  nodefs_free(nodefs);
}

/* --- watching ------------------------------------------------------------ */

static void test_watching(void) {
  NODEFS *nodefs = nodefs_new(&GLUE, NULL);
  nodefs->now_ms = fake_now;
  APP app = app_new(nodefs, 7000);
  NF_OPEN *root_ev;
  nodefs_open(nodefs, nodefs->events, O_RDONLY, &root_ev);
  publish(nodefs, &app);
  NF_OPEN *events_open;
  NF_OPEN *ev2;
  NF_OPEN *val;

  nodefs_open(nodefs, at(nodefs, "7000/events"), O_RDONLY, &events_open);
  nodefs_open(nodefs, at(nodefs, "7000/events"), O_RDONLY | O_NONBLOCK, &ev2);
  nodefs_open(nodefs, at(nodefs, "7000/volume/sink/level"), O_RDONLY, &val);
  CTUI_TEST_ASSERT(strncmp(text_of(nodefs, root_ev, 0),
                           "new 7000\nnew 7000/volume/sink/level\n", 36) == 0,
                   "the root's events: the app, then its nodes");

  text_of(nodefs, val, 0);
  memset(&seen, 0, sizeof seen);
  CTUI_TEST_ASSERT(nodefs_poll(nodefs, val, (void *)0x31) == 0,
                   "poll: nothing new, its handle kept");
  say(nodefs, &app, "{\"set\":1,\"v\":\"60\"}");
  say(nodefs, &app, "{\"set\":3,\"v\":\"two\\nlines \\\\ here\"}");
  CTUI_TEST_ASSERT(seen.polls == 1 &&
                       nodefs_poll(nodefs, val, NULL) == (POLLPRI | POLLIN),
                   "a change: the handle fired, POLLPRI | POLLIN");
  text_of(nodefs, val, 0);
  CTUI_TEST_ASSERT(nodefs_poll(nodefs, val, NULL) == 0, "read again: quiet");
  CTUI_TEST_ASSERT(strcmp(text_of(nodefs, events_open, 0),
                          "set volume/sink/level 60\n"
                          "set title two\\nlines \\\\ here\n") == 0 &&
                       strcmp(text_of(nodefs, ev2, 0),
                              "set volume/sink/level 60\n"
                              "set title two\\nlines \\\\ here\n") == 0,
                   "every events reader gets every line, values escaped");
  say(nodefs, &app, "{\"set\":1,\"v\":\"60\"}");
  CTUI_TEST_ASSERT(strcmp(text_of(nodefs, ev2, 0), "(read -11)") == 0,
                   "the same value: no line; non-blocking and empty: EAGAIN");

  memset(&seen, 0, sizeof seen);
  const char *text;
  size_t len;
  CTUI_TEST_ASSERT(nodefs_read(nodefs, events_open, 0, 100, (void *)0x32, &text,
                               &len) == 0 &&
                       nodefs_read(nodefs, events_open, 0, 100, (void *)0x33,
                                   &text, &len) == -EBUSY,
                   "an empty events file: the read kept (a second refused)");
  say(nodefs, &app, "{\"set\":1,\"v\":\"61\"}");
  CTUI_TEST_ASSERT(seen.req == (void *)0x32 &&
                       strcmp(seen.buf, "set volume/sink/level 61\n") == 0,
                   "the kept read answered by the next line");
  nodefs_read(nodefs, events_open, 0, 100, (void *)0x34, &text, &len);
  nodefs_interrupt(nodefs, (void *)0x34);
  CTUI_TEST_ASSERT(seen.err == EINTR && !events_open->parked,
                   "a kept read interrupted: EINTR");

  /* begin: nothing moves until the commit */
  text_of(nodefs, ev2, 0);
  say(nodefs, &app, "{\"begin\":1}");
  say(nodefs, &app, "{\"set\":1,\"v\":\"1\"}");
  say(nodefs, &app, "{\"set\":4,\"v\":\"halves\"}");
  int held = strcmp(cat(nodefs, "7000/volume/sink/level"), "61\n") == 0 &&
             strcmp(text_of(nodefs, ev2, 0), "(read -11)") == 0;

  say(nodefs, &app, "{\"commit\":1}");
  CTUI_TEST_ASSERT(
      held && strcmp(cat(nodefs, "7000/volume/sink/level"), "1\n") == 0 &&
          strcmp(text_of(nodefs, ev2, 0),
                 "set volume/sink/level 1\nset layout halves\n") == 0,
      "begin / commit: held, then applied together");

  /* a reader that falls behind */
  nodefs->queue_max = 64;
  for (int i = 0; i < 10; i++) {
    char line[64];
    snprintf(line, sizeof line, "{\"set\":1,\"v\":\"%d\"}", 100 + i);
    say(nodefs, &app, line);
  }

  CTUI_TEST_ASSERT(strncmp(text_of(nodefs, ev2, 0), "lost\n", 5) == 0,
                   "overflowed: 'lost', then what came after");
  nodefs->queue_max = 64 * 1024;

  /* the app goes: polls fire, kept reads end, the root says so */
  text_of(nodefs, val, 0);
  while (strcmp(text_of(nodefs, events_open, 0), "") != 0 &&
         strncmp(text_of(nodefs, events_open, 0), "(read", 5) != 0) {
  }

  memset(&seen, 0, sizeof seen);
  nodefs_poll(nodefs, val, (void *)0x35);
  nodefs_read(nodefs, events_open, 0, 100, (void *)0x36, &text, &len);
  nodefs_proc_remove(nodefs, app.p);
  CTUI_TEST_ASSERT(seen.polls == 1 && seen.req == (void *)0x36 && seen.len == 0,
                   "the app gone: the poll fired, the kept read at EOF");
  CTUI_TEST_ASSERT((nodefs_poll(nodefs, val, NULL) & POLLERR) &&
                       strcmp(text_of(nodefs, events_open, 0), "") == 0,
                   "after: POLLERR on the node, EOF on its events");
  CTUI_TEST_ASSERT(strstr(text_of(nodefs, root_ev, 0), "del 7000\n") != NULL,
                   "the root's events: del 7000");
  nodefs_release(nodefs, val);
  nodefs_release(nodefs, events_open);
  nodefs_release(nodefs, ev2);
  nodefs_release(nodefs, root_ev);
  close(app.fd);
  nodefs_free(nodefs);
}

static void test_input(void) {
  NODEFS *nodefs = nodefs_new(&GLUE, NULL);
  APP app = app_new(nodefs, 8000);
  const char *hello = "{\"hello\":\"cut\",\"v\":1}\n{\"pub\":1,\"path\":";

  nodefs_proc_input(nodefs, app.p, hello, strlen(hello));
  CTUI_TEST_ASSERT(at(nodefs, "8000") && app.p->n == 0, "half a line waits");
  const char *rest = "\"x\",\"type\":{\"kind\":\"bool\"},\"v\":\"1\"}\n";

  nodefs_proc_input(nodefs, app.p, rest, strlen(rest));
  CTUI_TEST_ASSERT(app.p->n == 1, "the rest arrives: handled");
  char *big = malloc((1u << 20) + 2);

  memset(big, 'x', (1u << 20) + 1);
  CTUI_TEST_ASSERT(nodefs_proc_input(nodefs, app.p, big, (1u << 20) + 1) == -1,
                   "a line past 1 MiB: the app dropped");
  free(big);
  nodefs_proc_remove(nodefs, app.p);
  close(app.fd);
  nodefs_free(nodefs);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_tree();
  test_writes();
  test_batches();
  test_watching();
  test_input();

  return ctui_test_summary();
}
