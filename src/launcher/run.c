/* fork/pipe2/pidfd_open are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "launcher/run.h"

#include "base/libc.h"

#include "base/bus.h"
#include "base/spawn.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

int ctui_wm_run_failed(int status, long lived_ms, const char *name,
                       const char *last, char *summary, size_t summary_cap,
                       char *body, size_t body_cap) {
  if (lived_ms >= CTUI_WM_RUN_QUICK_MS) {
    return 0;
  }

  int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  int sig = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
  /* a crash, not someone stopping it */
  int crashed = sig == SIGSEGV || sig == SIGBUS || sig == SIGABRT ||
                sig == SIGFPE || sig == SIGILL;

  if (code <= 0 && !crashed) {
    return 0;
  }

  snprintf(summary, summary_cap, "Failed: %.80s%s", name,
           strlen(name) > 80 ? "\xe2\x80\xa6" : ""); /* … */
  char why[64];

  if (crashed) {
    snprintf(why, sizeof why, "crashed (%s)", ctui_wm_signame(sig));
  }

  else if (code == 127 && !*last) {
    snprintf(why, sizeof why, "command not found");
  }

  else {
    snprintf(why, sizeof why, "exit status %d", code);
  }

  if (*last) {
    snprintf(body, body_cap, "%s\n(%s)", last, why);
  }

  else {
    snprintf(body, body_cap, "%c%s.", why[0] - 'a' + 'A', why + 1);
  }

  return 1;
}

int ctui_wm_run_scope_name(const char *app, long pid, char *out, size_t cap) {
  size_t len = strlen(app);
  if (len > 8 && strcmp(app + len - 8, ".desktop") == 0) {
    len -= 8;
  }

  /* systemd's unit name escaping; '-' separates the name's parts */
  char esc[128];
  size_t count = 0;

  for (size_t i = 0; i < len && count + 5 < sizeof esc; i++) {
    unsigned char ch = (unsigned char)app[i];
    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
        (ch >= '0' && ch <= '9') || ch == '_' || ch == ':' ||
        (ch == '.' && i)) {
      esc[count++] = (char)ch;
    }

    else {
      count += (size_t)snprintf(esc + count, sizeof esc - count, "\\x%02x", ch);
    }
  }

  esc[count] = '\0';
  int w = snprintf(out, cap, "app-ctui\\x2dwm-%s-%ld.scope",
                   count ? esc : "command", pid);
  return w > 0 && (size_t)w < cap ? 0 : -1;
}

/* whether /proc/self/cgroup names unit */
static int in_unit(const char *unit) {
  FILE *file = fopen("/proc/self/cgroup", "r");
  if (!file) {
    return 0;
  }

  char line[4096];
  int in = 0;

  while (!in && fgets(line, sizeof line, file)) {
    in = strstr(line, unit) != NULL;
  }

  fclose(file);
  return in;
}

/* whether we're in ctui-wm's own service's cgroup (ctui-wm*.service),
 * the one place its stop would take us down with it */
static int in_ctui_wm_service(void) {
  FILE *file = fopen("/proc/self/cgroup", "r");
  if (!file) {
    return 0;
  }

  char line[4096];
  int in = 0;

  while (!in && fgets(line, sizeof line, file)) {
    line[strcspn(line, "\n")] = '\0';
    const char *last = strrchr(line, '/');
    last = last ? last + 1 : line;
    size_t len = strlen(last);

    in = strncmp(last, "ctui-wm", 7) == 0 && len > 8 &&
         strcmp(last + len - 8, ".service") == 0;
  }

  fclose(file);
  return in;
}

/* moves us into a transient scope unit of our own (see run.h); quietly
 * nothing outside ctui-wm's service or without the user manager's socket */
static void own_scope(const char *app) {
  char unit[256];
  if (!in_ctui_wm_service() ||
      ctui_wm_run_scope_name(app, (long)getpid(), unit, sizeof unit) != 0) {
    return;
  }

  const char *value = getenv("XDG_RUNTIME_DIR");
  char addr[4096 + 64];
  snprintf(addr, sizeof addr, "unix:path=%s/systemd/private",
           value ? value : "");
  /* the manager's own socket, as systemctl --user uses: there even when
   * $DBUS_SESSION_BUS_ADDRESS is a private test bus */
  sd_bus *bus = NULL;
  sd_bus_message *msg = NULL;
  sd_bus_message *reply = NULL;
  sd_bus_error err = SD_BUS_ERROR_NULL;
  int rc = value && *value ? sd_bus_new(&bus) : -ENOENT;

  if (rc >= 0) {
    rc = sd_bus_set_address(bus, addr);
  }

  if (rc >= 0) {
    rc = sd_bus_start(bus);
    if (rc == -ENOENT) {
      /* no user manager's socket there (a chroot, a test's runtime dir):
       * as quiet as outside ctui-wm's service */
      sd_bus_unref(bus);
      return;
    }
  }

  if (rc >= 0) {
    rc = sd_bus_message_new_method_call(
        bus, &msg, "org.freedesktop.systemd1", "/org/freedesktop/systemd1",
        "org.freedesktop.systemd1.Manager", "StartTransientUnit");
  }

  if (rc >= 0) {
    rc = sd_bus_message_append(
        msg, "ssa(sv)a(sa(sv))", unit, "fail", 4, "PIDs", "au", 1,
        (uint32_t)getpid(), "Slice", "s", "app.slice", "CollectMode", "s",
        "inactive-or-failed", "Description", "s", "Launched by ctui-wm", 0);
  }

  if (rc >= 0) {
    rc = sd_bus_call(bus, msg, 0, &err, &reply);
  }

  if (rc < 0) {
    fprintf(stderr,
            "ctui-wm run: no scope of its own (%s), staying in "
            "ctui-wm's cgroup\n",
            err.message ? err.message : strerror(-rc));
  }

  else {
    /* the move happens when the job runs: before forking, or COMMAND
     * stays behind */
    for (int i = 0; i < 200 && !in_unit(unit); i++) {
      nanosleep(&(struct timespec){.tv_nsec = 5000000}, NULL);
    }
  }

  sd_bus_error_free(&err);
  sd_bus_message_unref(reply);
  sd_bus_message_unref(msg);
  sd_bus_flush_close_unref(bus);
}

/* a note through whatever serves org.freedesktop.Notifications (the
 * supervisor's own notifications, usually), as notify-send would send it */
static void notify(const char *summary, const char *body) {
  sd_bus *bus = NULL;
  sd_bus_error err = SD_BUS_ERROR_NULL;
  int rc = sd_bus_open_user(&bus);

  if (rc >= 0) {
    rc = sd_bus_call_method(
        bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications", "Notify", &err, NULL, "susssasa{sv}i",
        "ctui-wm", (uint32_t)0, "dialog-error", summary, body, 0, 0, -1);
  }

  if (rc < 0) {
    fprintf(stderr, "ctui-wm run: no note (%s): %s\n",
            err.message ? err.message : strerror(-rc), summary);
  }

  sd_bus_error_free(&err);
  sd_bus_flush_close_unref(bus);
}

/* the stderr lines going by: the last non-empty one */
typedef struct {
  char last[512];
  char part[512];
  size_t len;
} TAIL;

static void tail_add(TAIL *tail, const char *buf, size_t text_len) {
  for (size_t i = 0; i < text_len; i++) {
    if (buf[i] == '\n' || buf[i] == '\r') {
      if (tail->len) {
        memcpy(tail->last, tail->part, tail->len);
        tail->last[tail->len] = '\0';
        tail->len = 0;
      }
    }

    else if (tail->len + 1 < sizeof tail->part) {
      tail->part[tail->len++] = buf[i];
    }
  }
}

static const char *tail_get(TAIL *tail) {
  if (tail->len) {
    /* a last line without its newline */
    memcpy(tail->last, tail->part, tail->len);
    tail->last[tail->len] = '\0';
  }

  return tail->last;
}

/* passes on what's in the pipe; 0 at EOF */
static int forward(int fd, TAIL *tail) {
  char buf[4096];
  for (;;) {
    ssize_t got = read(fd, buf, sizeof buf);
    if (got > 0) {
      tail_add(tail, buf, (size_t)got);
      for (ssize_t off = 0; off < got;) {
        ssize_t w = write(2, buf + off, (size_t)(got - off));
        if (w <= 0 && errno != EINTR) {
          break; /* our stderr's gone: keep reading anyway */
        }

        off += w > 0 ? w : 0;
      }
    }

    else if (got == 0) {
      return 0;
    }

    else if (errno != EINTR) {
      return errno == EAGAIN ? 1 : 0;
    }
  }
}

/* the command exited: reaps it, and a note if it failed quickly */
static void exit_seen(pid_t pid, int *status, long started, const char *name,
                      TAIL *tail) {
  while (waitpid(pid, status, 0) < 0 && errno == EINTR) {
  }

  char summary[256];
  char body[1024];

  if (ctui_wm_run_failed(*status, now_ms() - started, name, tail_get(tail),
                         summary, sizeof summary, body, sizeof body)) {
    notify(summary, body);
  }
}

int ctui_wm_run_main(int argc, char **argv) {
  const char *name = NULL;
  const char *app = NULL;
  int i = 0;

  for (; i < argc && strcmp(argv[i], "--") != 0; i++) {
    if (strncmp(argv[i], "--name=", 7) == 0) {
      name = argv[i] + 7;
    }

    else if (strncmp(argv[i], "--app=", 6) == 0) {
      app = argv[i] + 6;
    }

    else {
      break;
    }
  }

  if (i + 1 >= argc || strcmp(argv[i], "--") != 0) {
    fprintf(stderr,
            "usage: ctui-wm run [--name=NAME] [--app=ID] -- COMMAND...\n");
    return 2;
  }

  char **cmd = argv + i + 1;
  name = name && *name ? name : cmd[0];

  if (!app || !*app) {
    app = strrchr(cmd[0], '/') ? strrchr(cmd[0], '/') + 1 : cmd[0];
  }

  own_scope(app);

  long started = now_ms();
  CTUI_WM_SPAWN spawn = {.argv = (const char *const *)cmd,
                         .in = CTUI_WM_SPAWN_INHERIT,
                         .out = CTUI_WM_SPAWN_INHERIT,
                         .err = CTUI_WM_SPAWN_PIPE,
                         .flags = CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC proc;
  TAIL tail = {0};

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    /* said the way the shell would, and noted like its 127 */
    char msg[512];
    int len = snprintf(msg, sizeof msg, "%s: %s\n", cmd[0], strerror(errno));

    fputs(msg, stderr);
    tail_add(&tail, msg, len < (int)sizeof msg ? (size_t)len : sizeof msg - 1);
    char summary[256];
    char body[1024];

    if (ctui_wm_run_failed(127 << 8, now_ms() - started, name, tail_get(&tail),
                           summary, sizeof summary, body, sizeof body)) {
      notify(summary, body);
    }

    return 127;
  }

  pid_t pid = proc.pid;
  int err = proc.err;
  /* readable once the command exits, even while something it started
   * keeps the pipe open */
  int pidfd = (int)syscall(SYS_pidfd_open, pid, 0);

  int piped = 1;
  int exited = 0;
  int status = 0;

  while (piped) {
    struct pollfd poll_fds[2] = {{.fd = err, .events = POLLIN},
                                 {.fd = pidfd, .events = POLLIN}};
    int count = !exited && pidfd >= 0 ? 2 : 1;

    if (poll(poll_fds, (nfds_t)count, -1) < 0) {
      if (errno == EINTR) {
        continue;
      }

      break;
    }

    if (poll_fds[0].revents) {
      piped = forward(err, &tail);
    }

    if (count == 2 && poll_fds[1].revents) {
      if (piped) {
        piped = forward(err, &tail); /* what it wrote just before */
      }

      exit_seen(pid, &status, started, name, &tail);
      exited = 1;
    }
  }

  if (!exited) {
    /* no pidfd: the exit only shows after EOF */
    exit_seen(pid, &status, started, name, &tail);
  }

  close(err);
  if (pidfd >= 0) {
    close(pidfd);
  }

  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
