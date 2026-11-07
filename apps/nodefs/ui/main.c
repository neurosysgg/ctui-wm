/* ctui-nodefs: the apps' control nodes as files (notes/nodes.md). The FUSE
 * glue: libfuse's low-level requests onto nodefs.h's calls, and one poll
 * loop over the kernel's fd, the apps' socket and the apps. */
#define _GNU_SOURCE /* accept4, SO_PEERCRED, pipe2 */
#define FUSE_USE_VERSION 312

#include "nodefs.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <fuse_lowlevel.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define LOG "[CTUI_WM:NODEFS]"

extern char **environ;

static NODEFS *g_fs;
static int g_stop[2] = {-1, -1};

static NF_ENTRY *entry_of(fuse_ino_t ino) {
  return ino == FUSE_ROOT_ID ? g_fs->root : (NF_ENTRY *)(uintptr_t)ino;
}

static fuse_ino_t ino_of(const NF_ENTRY *e) {
  return e == g_fs->root ? FUSE_ROOT_ID : (fuse_ino_t)(uintptr_t)e;
}

static NF_OPEN *open_of(const struct fuse_file_info *fi) {
  return (NF_OPEN *)(uintptr_t)fi->fh;
}

static void stat_of(const NF_ENTRY *e, struct stat *st) {
  nodefs_stat(g_fs, e, st);
  st->st_ino = ino_of(e);
}

/* --- the glue's answers -------------------------------------------------- */

static void glue_write(void *req, size_t count, void *user) {
  (void)user;
  fuse_reply_write(req, count);
}

static void glue_err(void *req, int err, void *user) {
  (void)user;
  fuse_reply_err(req, err);
}

static void glue_buf(void *req, const char *s, size_t len, void *user) {
  (void)user;
  fuse_reply_buf(req, s, len);
}

static void glue_notify(void *ph, void *user) {
  (void)user;
  fuse_lowlevel_notify_poll(ph);
  fuse_pollhandle_destroy(ph);
}

static void glue_drop(void *ph, void *user) {
  (void)user;
  fuse_pollhandle_destroy(ph);
}

static const NF_GLUE GLUE = {glue_write, glue_err, glue_buf, glue_notify,
                             glue_drop};

static void interrupted(fuse_req_t req, void *data) {
  (void)data;
  nodefs_interrupt(g_fs, req);
}

/* --- the requests -------------------------------------------------------- */

static void op_lookup(fuse_req_t req, fuse_ino_t parent, const char *name) {
  NF_ENTRY *e = nodefs_lookup(g_fs, entry_of(parent), name);
  if (!e) {
    fuse_reply_err(req, ENOENT);
    return;
  }
  /* timeouts 0: the kernel caches no name and no attribute */
  struct fuse_entry_param ep = {.ino = ino_of(e), .generation = e->generation};
  stat_of(e, &ep.attr);
  if (fuse_reply_entry(req, &ep) != 0) {
    nodefs_forget(g_fs, e, 1);
  }
}

static void op_forget(fuse_req_t req, fuse_ino_t ino, uint64_t n) {
  nodefs_forget(g_fs, entry_of(ino), n);
  fuse_reply_none(req);
}

static void op_forget_multi(fuse_req_t req, size_t count,
                            struct fuse_forget_data *forgets) {
  for (size_t i = 0; i < count; i++) {
    nodefs_forget(g_fs, entry_of(forgets[i].ino), forgets[i].nlookup);
  }
  fuse_reply_none(req);
}

static void op_getattr(fuse_req_t req, fuse_ino_t ino,
                       struct fuse_file_info *fi) {
  (void)fi;
  struct stat st;
  stat_of(entry_of(ino), &st);
  fuse_reply_attr(req, &st, 0);
}

/* echo's O_TRUNC arrives as a size of 0: taken, and nothing else */
static void op_setattr(fuse_req_t req, fuse_ino_t ino, struct stat *attr,
                       int to_set, struct fuse_file_info *fi) {
  (void)attr, (void)fi;
  if (to_set & (FUSE_SET_ATTR_MODE | FUSE_SET_ATTR_UID | FUSE_SET_ATTR_GID)) {
    fuse_reply_err(req, EPERM);
    return;
  }
  struct stat st;
  stat_of(entry_of(ino), &st);
  fuse_reply_attr(req, &st, 0);
}

static void op_readlink(fuse_req_t req, fuse_ino_t ino) {
  NF_ENTRY *e = entry_of(ino);
  if (e->kind != NF_LINK || e->dead) {
    fuse_reply_err(req, EINVAL);
    return;
  }
  fuse_reply_readlink(req, e->link);
}

static void op_opendir(fuse_req_t req, fuse_ino_t ino,
                       struct fuse_file_info *fi) {
  NF_ENTRY *e = entry_of(ino);
  if (e->kind != NF_DIR) {
    fuse_reply_err(req, ENOTDIR);
  } else if (e->dead) {
    fuse_reply_err(req, ENOENT);
  } else {
    fuse_reply_open(req, fi);
  }
}

static void op_readdir(fuse_req_t req, fuse_ino_t ino, size_t size, off_t off,
                       struct fuse_file_info *fi) {
  (void)fi;
  NF_ENTRY *dir = entry_of(ino);
  char *buf = malloc(size);
  if (!buf) {
    fuse_reply_err(req, ENOMEM);
    return;
  }
  size_t pos = 0;
  /* offsets: 1 past ".", 2 past "..", 3 + i past the i-th entry */
  for (off_t i = off; i >= 0; i++) {
    struct stat st = {0};
    const char *name;
    if (i == 0) {
      name = ".";
      st.st_ino = ino;
      st.st_mode = S_IFDIR;
    } else if (i == 1) {
      name = "..";
      st.st_ino = dir->parent ? ino_of(dir->parent) : FUSE_ROOT_ID;
      st.st_mode = S_IFDIR;
    } else {
      NF_ENTRY *e = nodefs_dir_entry(dir, (int)(i - 2));
      if (!e) {
        break;
      }
      name = e->name;
      stat_of(e, &st);
    }
    size_t need =
        fuse_add_direntry(req, buf + pos, size - pos, name, &st, i + 1);
    if (need > size - pos) {
      break;
    }
    pos += need;
  }
  fuse_reply_buf(req, buf, pos);
  free(buf);
}

static void op_releasedir(fuse_req_t req, fuse_ino_t ino,
                          struct fuse_file_info *fi) {
  (void)ino, (void)fi;
  fuse_reply_err(req, 0);
}

static void op_open(fuse_req_t req, fuse_ino_t ino, struct fuse_file_info *fi) {
  NF_ENTRY *e = entry_of(ino);
  NF_OPEN *o;
  int err = nodefs_open(g_fs, e, fi->flags, &o);
  if (err) {
    fuse_reply_err(req, err);
    return;
  }
  fi->fh = (uint64_t)(uintptr_t)o;
  fi->direct_io = 1; /* no page cache: every read asks */
  fi->keep_cache = 0;
  if (e->kind == NF_EVENTS) {
    fi->nonseekable = 1;
  }
  if (fuse_reply_open(req, fi) != 0) {
    nodefs_release(g_fs, o);
  }
}

static void op_read(fuse_req_t req, fuse_ino_t ino, size_t size, off_t off,
                    struct fuse_file_info *fi) {
  (void)ino;
  const char *s;
  size_t len;
  int r = nodefs_read(g_fs, open_of(fi), off, size, req, &s, &len);
  if (r > 0) {
    fuse_reply_buf(req, s, len);
  } else if (r == 0) {
    fuse_req_interrupt_func(req, interrupted, NULL);
  } else {
    fuse_reply_err(req, -r);
  }
}

static void op_write(fuse_req_t req, fuse_ino_t ino, const char *buf,
                     size_t size, off_t off, struct fuse_file_info *fi) {
  (void)ino;
  int r = nodefs_write(g_fs, open_of(fi), buf, size, off, req);
  if (r > 0) {
    fuse_reply_write(req, size);
  } else if (r == 0) {
    fuse_req_interrupt_func(req, interrupted, NULL);
  } else {
    fuse_reply_err(req, -r);
  }
}

static void op_release(fuse_req_t req, fuse_ino_t ino,
                       struct fuse_file_info *fi) {
  (void)ino;
  nodefs_release(g_fs, open_of(fi));
  fuse_reply_err(req, 0);
}

static void op_poll(fuse_req_t req, fuse_ino_t ino, struct fuse_file_info *fi,
                    struct fuse_pollhandle *ph) {
  (void)ino;
  fuse_reply_poll(req, nodefs_poll(g_fs, open_of(fi), ph));
}

static void reply_xattr(fuse_req_t req, int err, const CTUI_BUF *b,
                        size_t size) {
  size_t len = b->s ? b->len : 0;
  if (err) {
    fuse_reply_err(req, err);
  } else if (size == 0) {
    fuse_reply_xattr(req, len);
  } else if (len > size) {
    fuse_reply_err(req, ERANGE);
  } else {
    fuse_reply_buf(req, b->s, len);
  }
}

static void op_getxattr(fuse_req_t req, fuse_ino_t ino, const char *name,
                        size_t size) {
  CTUI_BUF b = {0};
  int err = nodefs_xattr_get(entry_of(ino), name, &b);
  reply_xattr(req, err, &b, size);
  free(b.s);
}

static void op_listxattr(fuse_req_t req, fuse_ino_t ino, size_t size) {
  CTUI_BUF b = {0};
  nodefs_xattr_list(entry_of(ino), &b);
  reply_xattr(req, 0, &b, size);
  free(b.s);
}

/* nothing is made, renamed or removed from outside */
static void op_mknod(fuse_req_t req, fuse_ino_t parent, const char *name,
                     mode_t mode, dev_t rdev) {
  (void)parent, (void)name, (void)mode, (void)rdev;
  fuse_reply_err(req, EPERM);
}
static void op_mkdir(fuse_req_t req, fuse_ino_t parent, const char *name,
                     mode_t mode) {
  (void)parent, (void)name, (void)mode;
  fuse_reply_err(req, EPERM);
}
static void op_unlink(fuse_req_t req, fuse_ino_t parent, const char *name) {
  (void)parent, (void)name;
  fuse_reply_err(req, EPERM);
}
static void op_rename(fuse_req_t req, fuse_ino_t parent, const char *name,
                      fuse_ino_t newparent, const char *newname,
                      unsigned int flags) {
  (void)parent, (void)name, (void)newparent, (void)newname, (void)flags;
  fuse_reply_err(req, EPERM);
}
static void op_symlink(fuse_req_t req, const char *link, fuse_ino_t parent,
                       const char *name) {
  (void)link, (void)parent, (void)name;
  fuse_reply_err(req, EPERM);
}
static void op_create(fuse_req_t req, fuse_ino_t parent, const char *name,
                      mode_t mode, struct fuse_file_info *fi) {
  (void)parent, (void)name, (void)mode, (void)fi;
  fuse_reply_err(req, EPERM);
}

static const struct fuse_lowlevel_ops OPS = {
    .lookup = op_lookup,
    .forget = op_forget,
    .forget_multi = op_forget_multi,
    .getattr = op_getattr,
    .setattr = op_setattr,
    .readlink = op_readlink,
    .mknod = op_mknod,
    .mkdir = op_mkdir,
    .unlink = op_unlink,
    .rmdir = op_unlink,
    .symlink = op_symlink,
    .rename = op_rename,
    .open = op_open,
    .read = op_read,
    .write = op_write,
    .release = op_release,
    .opendir = op_opendir,
    .readdir = op_readdir,
    .releasedir = op_releasedir,
    .getxattr = op_getxattr,
    .listxattr = op_listxattr,
    .create = op_create,
    .poll = op_poll,
};

/* --- setup --------------------------------------------------------------- */

static void on_signal(int sig) {
  (void)sig;
  int saved = errno;
  if (write(g_stop[1], "x", 1) < 0) {
    /* nothing to do: the loop wakes on its next timeout */
  }
  errno = saved;
}

static int usage(FILE *f) {
  fprintf(f, "usage: ctui-nodefs [-v] [--mount DIR] [--socket PATH]\n"
             "  serves the apps' control nodes (ctui's node/node.h) as files:\n"
             "  DIR defaults to $XDG_RUNTIME_DIR/nodes, PATH to\n"
             "  $CTUI_NODES_SOCK or $XDG_RUNTIME_DIR/ctui-nodes.sock\n");
  return f == stdout ? 0 : 2;
}

/* the apps' socket: -1 (said why) if another daemon answers on it */
static int listen_on(const char *path) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof addr.sun_path) {
    fprintf(stderr, "ctui-nodefs: %s: too long for a socket\n", path);
    return -1;
  }
  memcpy(addr.sun_path, path, strlen(path) + 1);
  int probe = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (probe >= 0 &&
      connect(probe, (struct sockaddr *)&addr, sizeof addr) == 0) {
    close(probe);
    fprintf(stderr, "ctui-nodefs: %s answers: one runs already\n", path);
    return -1;
  }
  if (probe >= 0) {
    close(probe);
  }
  unlink(path); /* a stale one */
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
      listen(fd, 64) != 0) {
    fprintf(stderr, "ctui-nodefs: %s: %s\n", path, strerror(errno));
    if (fd >= 0) {
      close(fd);
    }
    return -1;
  }
  chmod(path, 0600);
  return fd;
}

/* a mount a dead daemon left ("Transport endpoint is not connected")
 * taken down first */
static void unmount_stale(const char *dir) {
  struct stat st;
  if (stat(dir, &st) == 0 || errno != ENOTCONN) {
    return;
  }
  char *argv[] = {"fusermount3", "-u", "-z", (char *)dir, NULL};
  pid_t pid;
  if (posix_spawnp(&pid, "fusermount3", NULL, NULL, argv, environ) == 0) {
    waitpid(pid, NULL, 0);
    ctui_logf(E_INF, LOG " - a stale mount on %s taken down\n", dir);
  }
}

static void accept_apps(int lfd) {
  for (;;) {
    int fd = accept4(lfd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) {
      return;
    }
    struct ucred cred;
    socklen_t len = sizeof cred;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0 ||
        !nodefs_proc_add(g_fs, fd, cred.pid, cred.uid)) {
      close(fd);
    }
  }
}

/* what came from an app's socket; 0 when it must go */
static int app_readable(NF_PROC *p) {
  char buf[65536];
  for (;;) {
    ssize_t r = read(p->fd, buf, sizeof buf);
    if (r > 0) {
      if (nodefs_proc_input(g_fs, p, buf, (size_t)r) != 0) {
        return 0;
      }
      continue;
    }
    if (r < 0 && errno == EINTR) {
      continue;
    }
    return r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
  }
}

static int serve(struct fuse_session *se, int lfd) {
  struct fuse_buf fbuf;
  memset(&fbuf, 0, sizeof fbuf); /* libfuse fills it */
  struct pollfd *pfds = NULL;
  int cap = 0, ret = 0;
  while (!fuse_session_exited(se)) {
    int want = 3 + g_fs->nprocs;
    if (!pfds || want > cap) {
      struct pollfd *a = realloc(pfds, (size_t)want * sizeof *a);
      if (!a) {
        ret = 1;
        break;
      }
      pfds = a;
      cap = want;
    }
    pfds[0] = (struct pollfd){.fd = fuse_session_fd(se), .events = POLLIN};
    pfds[1] = (struct pollfd){.fd = lfd, .events = POLLIN};
    pfds[2] = (struct pollfd){.fd = g_stop[0], .events = POLLIN};
    int n = 3;
    for (int i = 0; i < g_fs->nprocs; i++) {
      NF_PROC *p = g_fs->procs[i];
      pfds[n++] = (struct pollfd){
          .fd = p->fd,
          .events = (short)(POLLIN | (p->out_off < p->out.len ? POLLOUT : 0))};
    }
    int timeout = nodefs_tick(g_fs);
    if (poll(pfds, (nfds_t)n, timeout) < 0 && errno != EINTR) {
      ret = 1;
      break;
    }
    if (pfds[2].revents) {
      break;
    }
    if (pfds[0].revents & (POLLHUP | POLLERR)) {
      break; /* unmounted from outside */
    }
    if (pfds[0].revents & POLLIN) {
      int r = fuse_session_receive_buf(se, &fbuf);
      if (r == 0) {
        break;
      }
      if (r > 0) {
        fuse_session_process_buf(se, &fbuf);
      } else if (r != -EINTR && r != -EAGAIN) {
        ret = 1;
        break;
      }
    }
    if (pfds[1].revents & POLLIN) {
      accept_apps(lfd);
    }
    for (int i = 3; i < n; i++) {
      NF_PROC *p = nodefs_proc_of_fd(g_fs, pfds[i].fd);
      if (!p || !pfds[i].revents) {
        continue;
      }
      int keep = 1;
      if (pfds[i].revents & POLLIN) {
        keep = app_readable(p);
      } else if (pfds[i].revents & (POLLHUP | POLLERR)) {
        keep = 0;
      }
      if (keep && (pfds[i].revents & POLLOUT)) {
        nodefs_proc_flush(g_fs, p);
      }
      if (!keep || p->broken) {
        nodefs_proc_remove(g_fs, p);
      }
    }
  }
  free(pfds);
  free(fbuf.mem);
  return ret;
}

int main(int argc, char **argv) {
  const char *mount = NULL, *sock = NULL;
  int verbosity = E_WRN | E_ERR;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-v") == 0) {
      verbosity = E_ALL;
    } else if (strcmp(argv[i], "--mount") == 0 && i + 1 < argc) {
      mount = argv[++i];
    } else if (strcmp(argv[i], "--socket") == 0 && i + 1 < argc) {
      sock = argv[++i];
    } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
      return usage(stdout);
    } else {
      return usage(stderr);
    }
  }
  const char *run = getenv("XDG_RUNTIME_DIR");
  char mount_buf[4096], sock_buf[4096];
  if (!mount || !sock) {
    if (!run || !*run) {
      fprintf(stderr, "ctui-nodefs: XDG_RUNTIME_DIR isn't set\n");
      return 1;
    }
  }
  if (!mount) {
    snprintf(mount_buf, sizeof mount_buf, "%s/nodes", run);
    mount = mount_buf;
  }
  if (!sock) {
    const char *env = getenv("CTUI_NODES_SOCK");
    if (env && *env) {
      sock = env;
    } else {
      snprintf(sock_buf, sizeof sock_buf, "%s/ctui-nodes.sock", run);
      sock = sock_buf;
    }
  }
  ctui_log_init(verbosity);

  int lfd = listen_on(sock);
  if (lfd < 0) {
    return 1;
  }
  unmount_stale(mount);
  if (mkdir(mount, 0700) != 0 && errno != EEXIST) {
    fprintf(stderr, "ctui-nodefs: %s: %s\n", mount, strerror(errno));
    close(lfd);
    unlink(sock);
    return 1;
  }
  g_fs = nodefs_new(&GLUE, NULL);
  char *fargv[] = {argv[0], "-o",
                   "fsname=ctui-nodes,subtype=ctui-nodes,default_permissions",
                   NULL};
  struct fuse_args args = FUSE_ARGS_INIT(3, fargv);
  struct fuse_session *se =
      g_fs ? fuse_session_new(&args, &OPS, sizeof OPS, NULL) : NULL;
  fuse_opt_free_args(&args);
  if (!se || fuse_session_mount(se, mount) != 0) {
    fprintf(stderr, "ctui-nodefs: can't mount on %s\n", mount);
    if (se) {
      fuse_session_destroy(se);
    }
    nodefs_free(g_fs);
    close(lfd);
    unlink(sock);
    return 1;
  }
  if (pipe2(g_stop, O_CLOEXEC | O_NONBLOCK) != 0) {
    return 1;
  }
  signal(SIGPIPE, SIG_IGN);
  struct sigaction sa = {.sa_handler = on_signal};
  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGHUP, &sa, NULL);
  ctui_logf(E_INF, LOG " - on %s, apps on %s\n", mount, sock);

  int ret = serve(se, lfd);

  /* the requests still waiting answered while the session can */
  nodefs_free(g_fs);
  fuse_session_unmount(se);
  fuse_session_destroy(se);
  close(lfd);
  unlink(sock);
  ctui_logf(E_INF, LOG " - %s unmounted\n", mount);
  return ret;
}
