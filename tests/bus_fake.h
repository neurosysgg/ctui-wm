/* A private session bus for a suite, with tools/NAME_fake.py on it: the
 * services' bus sides (src/services, src/agents) run against the same
 * fakes the live checks use. The daemon gets a config of its own with no
 * service directories, so nothing is ever activated on it (a bare
 * `dbus-daemon --session` would start portals, ksecretd, ... and leave
 * them behind: CLAUDE.md, tools/private-bus); a service's "system bus" is
 * this bus too, as CTUI_WM_SYSTEM_BUS=session does live.
 *
 *   BUS_FAKE f;
 *   if (bus_fake_open(&f) != 0) { skipped }      dbus-daemon, dbus-python
 *   bus_fake_run(&f, "upower", "org.kde...", NULL)  its last name owned
 *   ctui_wm_battery_bus(&b, f.bus);
 *   bus_fake_until(&f, cond, &b, 3000)   f.bus processed until cond holds
 *   bus_fake_logged(&f, "upower", "AddInhibition", 3000)   a line it printed
 *   bus_fake_signal(&f, "upower", SIGUSR1)
 *   bus_fake_call(&f, msg, 3000)         for what the suite serves itself:
 *                                        msg (on bus_fake_client()) sent,
 *                                        both ends served until its reply
 *   bus_fake_close(&f)                   fakes, daemon, scratch dir gone
 *
 * Each fake's output goes to DIR/NAME.log, printed by bus_fake_close()
 * when an assertion failed meanwhile (ctui_test.h included first).
 * Header-only, one per suite. */
#ifndef CTUI_WM_TESTS_BUS_FAKE_H
#define CTUI_WM_TESTS_BUS_FAKE_H

#include "base/bus.h"

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define BUS_FAKE_MAX 10

typedef struct {
  char dir[64];
  pid_t daemon;
  sd_bus *bus;    /* the suite's own connection */
  sd_bus *client; /* a second one, bus_fake_client()'s */
  struct {
    char name[32];
    pid_t pid;
  } fakes[BUS_FAKE_MAX];
  int count;
  int fails; /* ctui_test.h's failures at bus_fake_open() */
} BUS_FAKE;

static inline long bus_fake_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static inline const char *bus_fake_log(const BUS_FAKE *f, const char *name);

static inline void bus_fake_close(BUS_FAKE *f) {
  f->client = sd_bus_flush_close_unref(f->client);
  f->bus = sd_bus_flush_close_unref(f->bus);

  for (int i = 0; i < f->count; i++) {
    kill(f->fakes[i].pid, SIGTERM);
    waitpid(f->fakes[i].pid, NULL, 0);
  }
#ifdef CTUI_TEST_H
  for (int i = 0; ctui_test_fail_count > f->fails && i < f->count; i++) {
    printf("--- %s said:\n%s", f->fakes[i].name,
           bus_fake_log(f, f->fakes[i].name));
  }
#endif
  f->count = 0;
  if (f->daemon > 0) {
    kill(f->daemon, SIGTERM);
    waitpid(f->daemon, NULL, 0);
    f->daemon = 0;
  }

  if (f->dir[0]) {
    char cmd[128];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", f->dir);

    if (system(cmd) != 0) {
      fprintf(stderr, "bus_fake: %s failed\n", cmd);
    }

    f->dir[0] = '\0';
  }
}

/* -1 (said on stderr) without dbus-daemon or dbus-python: the caller
 * skips its bus tests */
static inline int bus_fake_open(BUS_FAKE *f) {
  memset(f, 0, sizeof *f);
#ifdef CTUI_TEST_H
  f->fails = ctui_test_fail_count;
#endif
  if (system("command -v dbus-daemon >/dev/null && "
             "python3 -c 'import dbus, gi' 2>/dev/null") != 0) {
    fprintf(stderr, "bus_fake: no dbus-daemon or dbus-python, skipped\n");
    return -1;
  }

  snprintf(f->dir, sizeof f->dir, "/tmp/ctui-wm-bus-XXXXXX");
  if (!mkdtemp(f->dir)) {
    f->dir[0] = '\0';
    return -1;
  }

  char conf[128];
  snprintf(conf, sizeof conf, "%s/bus.conf", f->dir);
  FILE *c = fopen(conf, "w");

  if (!c) {
    bus_fake_close(f);
    return -1;
  }

  fprintf(c,
          "<!DOCTYPE busconfig PUBLIC \"-//freedesktop//DTD D-Bus Bus "
          "Configuration 1.0//EN\" "
          "\"http://www.freedesktop.org/standards/dbus/1.0/"
          "busconfig.dtd\">\n"
          "<busconfig><type>session</type>"
          "<listen>unix:path=%s/bus</listen><auth>EXTERNAL</auth>"
          "<policy context=\"default\"><allow send_destination=\"*\" "
          "eavesdrop=\"true\"/><allow eavesdrop=\"true\"/>"
          "<allow own=\"*\"/></policy></busconfig>\n",
          f->dir);
  fclose(c);
  /* our child, not a daemon of its own (--fork): a suite that crashes
   * takes it along (PR_SET_PDEATHSIG), like its fakes */
  int pipefd[2];

  if (pipe(pipefd) != 0) {
    bus_fake_close(f);
    return -1;
  }

  fflush(NULL);
  pid_t pid = fork();

  if (pid == 0) {
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    close(pipefd[0]);
    char conf_arg[160];
    char fd_arg[48];

    snprintf(conf_arg, sizeof conf_arg, "--config-file=%s", conf);
    snprintf(fd_arg, sizeof fd_arg, "--print-address=%d", pipefd[1]);
    execlp("dbus-daemon", "dbus-daemon", conf_arg, "--nofork", fd_arg,
           (char *)NULL);
    _exit(127);
  }

  close(pipefd[1]);
  char addr[512] = "";
  FILE *p = pid > 0 ? fdopen(pipefd[0], "r") : NULL;
  int ok = p && fgets(addr, sizeof addr, p);

  if (p) {
    fclose(p);
  }

  else {
    close(pipefd[0]);
  }

  f->daemon = pid;
  if (!ok) {
    bus_fake_close(f);
    return -1;
  }

  addr[strcspn(addr, "\n")] = '\0';
  setenv("DBUS_SESSION_BUS_ADDRESS", addr, 1);

  if (sd_bus_open_user(&f->bus) < 0) {
    bus_fake_close(f);
    return -1;
  }

  return 0;
}

static inline pid_t bus_fake_pid(const BUS_FAKE *f, const char *name) {
  for (int i = 0; i < f->count; i++) {
    if (strcmp(f->fakes[i].name, name) == 0) {
      return f->fakes[i].pid;
    }
  }

  return -1;
}

/* one round of the suite's connections: what's queued, then up to ms */
static inline void bus_fake_pump(BUS_FAKE *f, int ms) {
  while (sd_bus_process(f->bus, NULL) > 0) {
  }

  while (f->client && sd_bus_process(f->client, NULL) > 0) {
  }

  sd_bus_wait(f->bus, (uint64_t)(f->client ? 2 : ms) * 1000);
  while (sd_bus_process(f->bus, NULL) > 0) {
  }

  while (f->client && sd_bus_process(f->client, NULL) > 0) {
  }
}

/* a second connection to the bus: the client of what the suite serves on
 * f->bus (closed with the rest) */
static inline sd_bus *bus_fake_client(BUS_FAKE *f) {
  if (!f->client && sd_bus_open_user(&f->client) < 0) {
    f->client = NULL;
  }

  return f->client;
}

static inline int bus_fake_reply(sd_bus_message *m, void *userdata,
                                 sd_bus_error *err) {
  (void)err;
  *(sd_bus_message **)userdata = sd_bus_message_ref(m);
  return 0;
}

/* m (a call made on bus_fake_client()) sent: *reply is set when its
 * reply comes (an error is one too; sd_bus_message_unref() it), and
 * bus_fake_replied(reply) says so. m is unreffed; the slot is the call's
 * (unref it once done). */
static inline sd_bus_slot *bus_fake_send(BUS_FAKE *f, sd_bus_message *m,
                                         sd_bus_message **reply) {
  sd_bus_slot *slot = NULL;
  *reply = NULL;

  if (sd_bus_call_async(f->client, &slot, m, bus_fake_reply, reply,
                        30 * 1000000ULL) < 0) {
    slot = NULL;
  }

  sd_bus_message_unref(m);
  return slot;
}

static inline int bus_fake_replied(void *reply) {
  return *(sd_bus_message **)reply != NULL;
}

static inline int bus_fake_until(BUS_FAKE *f, int (*cond)(void *), void *arg,
                                 int ms);

/* bus_fake_send() and waiting for its reply: it, or NULL after ms */
static inline sd_bus_message *bus_fake_call(BUS_FAKE *f, sd_bus_message *m,
                                            int ms) {
  sd_bus_message *reply;
  sd_bus_slot *slot = bus_fake_send(f, m, &reply);

  if (slot) {
    bus_fake_until(f, bus_fake_replied, &reply, ms);
  }

  sd_bus_slot_unref(slot);
  return reply;
}

/* tools/NAME_fake.py (or tools/NAME.py: mpris_player, sni_item) with
 * args (NULL-terminated); a second one of the same is "NAME:other" (its
 * log and its name for the calls below). Up once `owned` has an
 * owner on the bus (its last name: they're taken after the objects are
 * exported; NULL: don't wait). 0, or -1 if it didn't come up within
 * 5 s. */
static inline int bus_fake_run(BUS_FAKE *f, const char *name, const char *owned,
                               ...) {
  if (f->count == BUS_FAKE_MAX) {
    return -1;
  }

  const char *argv[16] = {"python3", "-u", NULL};
  char script[64];
  char log[128];
  int len = (int)strcspn(name, ":");

  snprintf(script, sizeof script, "tools/%.*s.py", len, name);
  if (access(script, R_OK) != 0) {
    snprintf(script, sizeof script, "tools/%.*s_fake.py", len, name);
  }

  snprintf(log, sizeof log, "%s/%s.log", f->dir, name);
  argv[2] = script;
  int n = 3;
  va_list ap;

  va_start(ap, owned);
  for (const char *a; n < 15 && (a = va_arg(ap, const char *));) {
    argv[n++] = a;
  }

  va_end(ap);
  argv[n] = NULL;
  fflush(NULL);
  pid_t pid = fork();

  if (pid == 0) {
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (!freopen(log, "w", stdout) || dup2(1, 2) < 0) {
      _exit(127);
    }

    execvp(argv[0], (char *const *)argv);
    _exit(127);
  }

  if (pid < 0) {
    return -1;
  }

  snprintf(f->fakes[f->count].name, sizeof f->fakes[0].name, "%s", name);
  f->fakes[f->count++].pid = pid;

  if (!owned) {
    return 0;
  }

  for (long end = bus_fake_now_ms() + 5000; bus_fake_now_ms() < end;) {
    sd_bus_message *reply = NULL;
    int r = sd_bus_call_method(f->bus, "org.freedesktop.DBus",
                               "/org/freedesktop/DBus", "org.freedesktop.DBus",
                               "NameHasOwner", NULL, &reply, "s", owned);
    int has = 0;

    if (r >= 0) {
      sd_bus_message_read(reply, "b", &has);
    }

    sd_bus_message_unref(reply);
    if (has) {
      return 0;
    }

    usleep(20000);
  }

  fprintf(stderr, "bus_fake: %s didn't take %s\n", name, owned);
  return -1;
}

static inline int bus_fake_signal(BUS_FAKE *f, const char *name, int sig) {
  pid_t pid = bus_fake_pid(f, name);
  return pid > 0 ? kill(pid, sig) : -1;
}

/* the bus processed until cond(arg) holds: 1, or 0 after ms */
static inline int bus_fake_until(BUS_FAKE *f, int (*cond)(void *), void *arg,
                                 int ms) {
  for (long end = bus_fake_now_ms() + ms;;) {
    if (cond(arg)) {
      return 1;
    }

    if (bus_fake_now_ms() >= end) {
      return 0;
    }

    bus_fake_pump(f, 10);
  }
}

/* the bus processed for ms, whatever happens (letting things settle) */
static inline void bus_fake_settle(BUS_FAKE *f, int ms) {
  for (long end = bus_fake_now_ms() + ms; bus_fake_now_ms() < end;) {
    bus_fake_pump(f, 10);
  }
}

/* the fake's output so far (a static buffer, the last 64 KB) */
static inline const char *bus_fake_log(const BUS_FAKE *f, const char *name) {
  static char buf[65536];
  char path[128];

  snprintf(path, sizeof path, "%s/%s.log", f->dir, name);
  buf[0] = '\0';
  FILE *in = fopen(path, "r");

  if (in) {
    long size = fseek(in, 0, SEEK_END) == 0 ? ftell(in) : -1;
    long from = size > (long)sizeof buf - 1 ? size - (long)(sizeof buf - 1) : 0;
    size_t n =
        fseek(in, from, SEEK_SET) == 0 ? fread(buf, 1, sizeof buf - 1, in) : 0;

    buf[n] = '\0';
    fclose(in);
  }

  return buf;
}

/* the bus processed until the fake has printed text (it may be waiting
 * for an answer of ours): 1, or 0 after ms */
static inline int bus_fake_logged(BUS_FAKE *f, const char *name,
                                  const char *text, int ms) {
  for (long end = bus_fake_now_ms() + ms;;) {
    if (strstr(bus_fake_log(f, name), text)) {
      return 1;
    }

    if (bus_fake_now_ms() >= end) {
      return 0;
    }

    bus_fake_pump(f, 10);
  }
}

#endif
