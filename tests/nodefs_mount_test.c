/* ctui-nodefs through a real mount: the binary on a scratch directory, an
 * app in a child process publishing through ctui's node/node.h, and this
 * process using the files with plain syscalls -- listings, reads, writes
 * and their errnos (echo's O_TRUNC too), a trigger's reply on the same fd,
 * a batch, xattrs, poll(2) on a value, the events file, the app going and
 * the daemon unmounting. Skipped without /dev/fuse or fusermount3 (a
 * container, musl-check's root). */
#define _GNU_SOURCE

#include "node/node.h"

#include "ctui.h"
#include "ctui_test.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <time.h>
#include <unistd.h>

static char g_dir[64], g_mount[128], g_sock[128], g_app[160];

static void nap_ms(int ms) {
  struct timespec now = {ms / 1000, (long)(ms % 1000) * 1000000L};
  nanosleep(&now, NULL);
}

/* up to 5 s for path to exist (1) or to be gone (0) */
static int wait_for(const char *path, int present) {
  for (int i = 0; i < 500; i++) {
    struct stat file_info;
    if ((lstat(path, &file_info) == 0) == present) {
      return 1;
    }

    nap_ms(10);
  }

  return 0;
}

static int in_path(const char *prog) {
  const char *path = getenv("PATH");
  char buf[4096];

  snprintf(buf, sizeof buf, "%s", path ? path : "/usr/bin:/bin");
  for (char *part = strtok(buf, ":"); part; part = strtok(NULL, ":")) {
    char full[4200];
    snprintf(full, sizeof full, "%s/%s", part, prog);

    if (access(full, X_OK) == 0) {
      return 1;
    }
  }

  return 0;
}

/* --- the app ------------------------------------------------------------- */

static CTUI_NODE *g_level;
static volatile sig_atomic_t g_quit;

static const CTUI_NODE_TYPE LEVEL = {
    CTUI_NODE_FLOAT,   "%", 0, 150, 40, CTUI_NODE_LINEAR, NULL, 0,
    CTUI_NODE_WRITABLE};
static const char *const LAYOUTS[] = {"halves", "stack", "quad", NULL};
static const CTUI_NODE_TYPE LAYOUT = {
    CTUI_NODE_ENUM,    NULL, 1, 0, 0, CTUI_NODE_LINEAR, LAYOUTS, 0,
    CTUI_NODE_WRITABLE};
static const CTUI_NODE_TYPE TITLE = {CTUI_NODE_STRING, NULL, 1, 0, 0,
                                     CTUI_NODE_LINEAR, NULL, 0, 0};
static const CTUI_NODE_TYPE PRESS = {
    CTUI_NODE_TRIGGER, NULL, 1, 0, 0, CTUI_NODE_LINEAR, NULL, 0,
    CTUI_NODE_WRITABLE};

static int take(CTUI_NODE *node, const CTUI_NODE_VALUE *value, CTUI_BUF *reply,
                void *user) {
  (void)node, (void)value, (void)reply, (void)user;
  return 0;
}

static int no_quad(CTUI_NODE *node, const CTUI_NODE_VALUE *value, void *user) {
  (void)node, (void)user;
  return value->e == 2 ? EBUSY : 0;
}

static int press(CTUI_NODE *node, const CTUI_NODE_VALUE *value, CTUI_BUF *reply,
                 void *user) {
  (void)node, (void)user;
  if (strcmp(value->s, "bump") == 0) {
    ctui_node_set_float(g_level, 77);
  }

  ctui_buf_printf(reply, "id-%zu", value->len);
  return 0;
}

static const CTUI_NODE_OPS TAKE = {take, NULL};
static const CTUI_NODE_OPS LAYOUT_OPS = {take, no_quad};
static const CTUI_NODE_OPS PRESS_OPS = {press, NULL};

static void on_term(int sig) {
  (void)sig;
  g_quit = 1;
}

static int run_app(void) {
  signal(SIGTERM, on_term);
  setenv("CTUI_NODES_SOCK", g_sock, 1);
  CTUI_NODES *ns = ctui_nodes_open("e2e", CTUI_NODES_SINGLE);

  g_level = ctui_node_publish(ns, "volume/level", &LEVEL, &TAKE, NULL);
  ctui_node_publish(ns, "layout", &LAYOUT, &LAYOUT_OPS, NULL);
  ctui_node_set_str(ctui_node_publish(ns, "title", &TITLE, NULL, NULL),
                    "two\nlines");
  ctui_node_publish(ns, "notify/new", &PRESS, &PRESS_OPS, NULL);

  while (!g_quit) {
    if (ctui_nodes_fd(ns) < 0) {
      ctui_nodes_connect(ns);
      nap_ms(20);
      continue;
    }

    struct pollfd poll_fd = {ctui_nodes_fd(ns), POLLIN, 0};
    if (ctui_nodes_pending(ns)) {
      poll_fd.events |= POLLOUT;
    }

    if (poll(&poll_fd, 1, 100) > 0) {
      ctui_nodes_dispatch(ns);
    }
  }

  ctui_nodes_close(ns);
  return 0;
}

/* --- the checks ---------------------------------------------------------- */

static const char *path_of(const char *rel) {
  static char buf[4][256];
  static int i;

  i = (i + 1) % 4;
  snprintf(buf[i], sizeof buf[i], "%s/by-name/e2e/%s", g_mount, rel);
  return buf[i];
}

static const char *read_file(const char *rel) {
  static char buf[512];
  int fd = open(path_of(rel), O_RDONLY);

  if (fd < 0) {
    snprintf(buf, sizeof buf, "(open: %s)", strerror(errno));
    return buf;
  }

  ssize_t got = read(fd, buf, sizeof buf - 1);
  buf[got > 0 ? got : 0] = '\0';
  close(fd);

  return buf;
}

/* echo VALUE > rel: 0 or the errno */
static int echo(const char *rel, const char *value) {
  int fd = open(path_of(rel), O_WRONLY | O_TRUNC);
  if (fd < 0) {
    return errno;
  }

  char line[256];
  snprintf(line, sizeof line, "%s\n", value);
  int err = write(fd, line, strlen(line)) == (ssize_t)strlen(line) ? 0 : errno;

  close(fd);
  return err;
}

static int listed(const char *rel, const char *name) {
  DIR *folder = opendir(path_of(rel));
  int found = 0;
  struct dirent *entry;

  while (folder && (entry = readdir(folder))) {
    found |= strcmp(entry->d_name, name) == 0;
  }

  if (folder) {
    closedir(folder);
  }

  return found;
}

static void checks(void) {
  CTUI_TEST_ASSERT(listed("", "volume") && listed("", "name") &&
                       listed("", "events") && listed("volume", "level"),
                   "readdir: the app's directory and a node in a directory");
  CTUI_TEST_ASSERT(strcmp(read_file("name"), "e2e\n") == 0 &&
                       strcmp(read_file("volume/level"), "40\n") == 0 &&
                       strcmp(read_file("title"), "two\nlines\n") == 0,
                   "reads through the mount");

  CTUI_TEST_ASSERT(echo("volume/level", "99.5") == 0 &&
                       strcmp(read_file("volume/level"), "99.5\n") == 0,
                   "echo 99.5 > level, then cat: 99.5");
  CTUI_TEST_ASSERT(echo("volume/level", "+=0.5") == 0 &&
                       strcmp(read_file("volume/level"), "100\n") == 0,
                   "a relative write");
  CTUI_TEST_ASSERT(echo("volume/level", "200") == ERANGE &&
                       echo("volume/level", "loud") == EINVAL &&
                       echo("title", "x") == EACCES &&
                       echo("layout", "quad") == EBUSY,
                   "refusals reach the writer: ERANGE, EINVAL, EACCES, and the "
                   "app's own EBUSY");
  CTUI_TEST_ASSERT(strcmp(read_file("volume/level"), "100\n") == 0 &&
                       strcmp(read_file("layout"), "halves\n") == 0,
                   "nothing moved by them");

  int fd = open(path_of("notify/new"), O_RDWR);
  char got[64] = "";

  if (fd >= 0) {
    if (write(fd, "hello\n", 6) == 6) {
      ssize_t got_len = read(fd, got, sizeof got - 1);
      got[got_len > 0 ? got_len : 0] = '\0';
    }

    close(fd);
  }

  CTUI_TEST_ASSERT(strcmp(got, "id-5\n") == 0,
                   "a trigger: written and its reply read on the same fd");

  fd = open(path_of("batch"), O_RDWR);
  const char *batch = "volume/level 12\nlayout stack\n";
  int ok = fd >= 0 && write(fd, batch, strlen(batch)) == (ssize_t)strlen(batch);
  const char *bad = "volume/level 13\nlayout quad\n";
  int refused = fd >= 0 && write(fd, bad, strlen(bad)) < 0 && errno == EBUSY;

  got[0] = '\0';
  if (fd >= 0) {
    ssize_t received = read(fd, got, sizeof got - 1);
    got[received > 0 ? received : 0] = '\0';
    close(fd);
  }

  CTUI_TEST_ASSERT(ok && strcmp(read_file("volume/level"), "12\n") == 0 &&
                       strcmp(read_file("layout"), "stack\n") == 0,
                   "a batch applied");
  CTUI_TEST_ASSERT(refused && strncmp(got, "line 2: ", 8) == 0 &&
                       strcmp(read_file("volume/level"), "12\n") == 0,
                   "a batch the app refuses in part: nothing applied, the "
                   "line read back");

  char attr[64];
  ssize_t received = getxattr(path_of("volume/level"), "user.node.range", attr,
                              sizeof attr - 1);

  attr[received > 0 ? received : 0] = '\0';
  CTUI_TEST_ASSERT(strcmp(attr, "0 150") == 0, "getxattr: the range");

  /* poll(2) on a value, the events file */
  int vfd = open(path_of("volume/level"), O_RDONLY);
  int efd = open(path_of("events"), O_RDONLY | O_NONBLOCK);

  CTUI_TEST_ASSERT(vfd >= 0 && efd >= 0, "open a value and the events");
  if (vfd < 0 || efd < 0) {
    return;
  }

  char buf[256];
  ssize_t first = read(vfd, buf, sizeof buf);
  struct pollfd poll_fd = {vfd, POLLPRI | POLLIN, 0};
  int quiet = poll(&poll_fd, 1, 100) == 0;
  int eagain = read(efd, buf, sizeof buf) < 0 && errno == EAGAIN;

  echo("notify/new", "bump");
  poll_fd.revents = 0;
  int fired = poll(&poll_fd, 1, 2000) == 1 && (poll_fd.revents & POLLPRI);

  lseek(vfd, 0, SEEK_SET);
  received = read(vfd, buf, sizeof buf - 1);
  buf[received > 0 ? received : 0] = '\0';
  CTUI_TEST_ASSERT(first > 0 && quiet && fired && strcmp(buf, "77\n") == 0,
                   "poll: quiet, then POLLPRI when the app moved the value");
  received = read(efd, buf, sizeof buf - 1);
  buf[received > 0 ? received : 0] = '\0';
  CTUI_TEST_ASSERT(eagain && strcmp(buf, "set volume/level 77\n") == 0,
                   "events: EAGAIN while empty, then the app's change");
  close(vfd);
  close(efd);
}

int main(void) {
  ctui_log_init(E_ALL);
  if (access("/dev/fuse", R_OK | W_OK) != 0 || !in_path("fusermount3")) {
    printf("  (no /dev/fuse or fusermount3: skipped)\n");
    return ctui_test_summary();
  }

  char cwd[512];
  char bin[600];

  if (!getcwd(cwd, sizeof cwd)) {
    return 1;
  }

  snprintf(bin, sizeof bin, "%s/ctui-nodefs", cwd);
  snprintf(g_dir, sizeof g_dir, "/tmp/ctui-nodefs-test-XXXXXX");

  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }

  snprintf(g_mount, sizeof g_mount, "%s/m", g_dir);
  snprintf(g_sock, sizeof g_sock, "%s/s.sock", g_dir);
  snprintf(g_app, sizeof g_app, "%s/by-name/e2e", g_mount);

  pid_t daemon = fork();
  if (daemon == 0) {
    if (chdir(g_dir) != 0) {
      _exit(127);
    }

    execl(bin, "ctui-nodefs", "-v", "--mount", g_mount, "--socket", g_sock,
          (char *)NULL);
    _exit(127);
  }

  char events[200];
  snprintf(events, sizeof events, "%s/events", g_mount);
  int mounted = wait_for(events, 1) && wait_for(g_sock, 1);

  CTUI_TEST_ASSERT(mounted, "the daemon mounted");
  if (!mounted) {
    kill(daemon, SIGTERM);
    waitpid(daemon, NULL, 0);
    return ctui_test_summary();
  }

  pid_t app = fork();
  if (app == 0) {
    _exit(run_app());
  }

  char level[220];
  snprintf(level, sizeof level, "%s/volume/level", g_app);
  CTUI_TEST_ASSERT(wait_for(level, 1), "the app's nodes appeared");
  checks();

  kill(app, SIGTERM);
  waitpid(app, NULL, 0);
  CTUI_TEST_ASSERT(wait_for(g_app, 0), "the app gone: its alias went");

  kill(daemon, SIGTERM);
  int status = 0;

  waitpid(daemon, &status, 0);
  CTUI_TEST_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
                       !wait_for(events, 1),
                   "SIGTERM: the daemon exits 0 and unmounts");
  char log[200];

  snprintf(log, sizeof log, "%s/ctui.log", g_dir);
  unlink(log);
  unlink(g_sock);
  rmdir(g_mount);
  rmdir(g_dir);

  return ctui_test_summary();
}
