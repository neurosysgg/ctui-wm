/* `ctui-wm run`: which endings are worth a note, and real runs against a
 * fake notification server (a child on a private dbus-daemon writing each
 * Notify down), with the command's stderr passed on. */
/* mkdtemp/setenv/dup/kill are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "launcher/run.h"

#include "base/bus.h"
#include "ctui.h"
#include "ctui_test.h"

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char g_dir[] = "/tmp/ctui-wm-run-XXXXXX";

static void test_failed(void) {
  char text[256];
  char buf[1024];

  CTUI_TEST_ASSERT(!ctui_wm_run_failed(0, 100, "true", "", text, sizeof text,
                                       buf, sizeof buf),
                   "a clean exit: no note");
  CTUI_TEST_ASSERT(ctui_wm_run_failed(3 << 8, 100, "make", "make: *** No rule",
                                      text, sizeof text, buf, sizeof buf) &&
                       strcmp(text, "Failed: make") == 0 &&
                       strcmp(buf, "make: *** No rule\n(exit status 3)") == 0,
                   "a quick non-zero exit: its last stderr line (%s / %s)",
                   text, buf);
  CTUI_TEST_ASSERT(ctui_wm_run_failed(127 << 8, 10, "fo", "", text, sizeof text,
                                      buf, sizeof buf) &&
                       strcmp(buf, "Command not found.") == 0,
                   "127 without output: not found (%s)", buf);
  CTUI_TEST_ASSERT(ctui_wm_run_failed(1 << 8, 10, "x", "", text, sizeof text,
                                      buf, sizeof buf) &&
                       strcmp(buf, "Exit status 1.") == 0,
                   "no output: the status (%s)", buf);
  CTUI_TEST_ASSERT(!ctui_wm_run_failed(1 << 8, CTUI_WM_RUN_QUICK_MS, "x", "",
                                       text, sizeof text, buf, sizeof buf),
                   "failing later isn't a failed launch");
  CTUI_TEST_ASSERT(ctui_wm_run_failed(SIGSEGV, 10, "x", "", text, sizeof text,
                                      buf, sizeof buf) &&
                       strcmp(buf, "Crashed (SEGV).") == 0,
                   "a crash (%s)", buf);
  CTUI_TEST_ASSERT(!ctui_wm_run_failed(SIGTERM, 10, "x", "", text, sizeof text,
                                       buf, sizeof buf),
                   "being stopped isn't");
  char longname[200];

  memset(longname, 'a', sizeof longname - 1);
  longname[sizeof longname - 1] = '\0';
  ctui_wm_run_failed(1 << 8, 10, longname, "", text, sizeof text, buf,
                     sizeof buf);
  CTUI_TEST_ASSERT(strlen(text) == strlen("Failed: ") + 80 + 3,
                   "a long command line is cut");
}

static char *slurp(const char *path) {
  static char buf[8192];
  buf[0] = '\0';
  FILE *file = fopen(path, "r");

  if (file) {
    size_t got = fread(buf, 1, sizeof buf - 1, file);
    buf[got] = '\0';
    fclose(file);
  }

  return buf;
}

/* runs `ctui-wm run -- sh -c script` with our stderr in a file; returns
 * its status, the notes and the stderr it passed on */
static int run_sh(const char *name, const char *script, char **notes,
                  char **err) {
  char notes_path[4200];
  char err_path[4200];

  snprintf(notes_path, sizeof notes_path, "%s/notes", g_dir);
  snprintf(err_path, sizeof err_path, "%s/err", g_dir);
  unlink(notes_path);
  int saved = dup(2);
  int fd = open(err_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);

  if (fd >= 0) {
    dup2(fd, 2);
    close(fd);
  }

  char name_arg[256];
  snprintf(name_arg, sizeof name_arg, "--name=%s", name);
  char *argv[] = {name_arg, "--", "sh", "-c", (char *)script, NULL};
  int rc = ctui_wm_run_main(5, argv);

  if (saved >= 0) {
    dup2(saved, 2);
    close(saved);
  }

  static char notes_text[8192];
  static char end[8192];

  snprintf(notes_text, sizeof notes_text, "%s", slurp(notes_path));
  snprintf(end, sizeof end, "%s", slurp(err_path));
  *notes = notes_text;
  *err = end;

  return rc;
}

/* the fake server's Notify: app|icon|summary|body, one per line */
static int fake_notify(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)userdata;
  (void)err;
  const char *app;
  const char *icon;
  const char *summary;
  const char *body;
  uint32_t replaces;
  sd_bus_message_read(msg, "susss", &app, &replaces, &icon, &summary, &body);

  char path[4200];
  snprintf(path, sizeof path, "%s/notes", g_dir);
  FILE *file = fopen(path, "a");

  if (file) {
    fprintf(file, "%s|%s|%s|%s\n", app, icon, summary, body);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }

  return sd_bus_reply_method_return(msg, "u", (uint32_t)1);
}

static const sd_bus_vtable FAKE_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Notify", "susssasa{sv}i", "u", fake_notify, 0),
    SD_BUS_VTABLE_END};

/* a private dbus-daemon with the fake server on it: the daemon's pid, and
 * the server's in *server; -1 if there's no dbus-daemon */
static pid_t fake_bus(pid_t *server) {
  FILE *file = popen("dbus-daemon --session --fork --print-address=1 "
                     "--print-pid=1",
                     "r");
  char addr[1024] = "";
  char pid[64] = "";

  if (!file || !fgets(addr, sizeof addr, file) ||
      !fgets(pid, sizeof pid, file)) {
    if (file) {
      pclose(file);
    }

    return -1;
  }

  pclose(file);
  addr[strcspn(addr, "\n")] = '\0';
  setenv("DBUS_SESSION_BUS_ADDRESS", addr, 1);
  int ready[2];

  if (pipe(ready) != 0) {
    return -1;
  }

  *server = fork();
  if (*server == 0) {
    sd_bus *bus = NULL;
    sd_bus_slot *slot = NULL;

    if (sd_bus_open_user(&bus) < 0 ||
        sd_bus_add_object_vtable(bus, &slot, "/org/freedesktop/Notifications",
                                 "org.freedesktop.Notifications", FAKE_VTABLE,
                                 NULL) < 0 ||
        sd_bus_request_name(bus, "org.freedesktop.Notifications", 0) < 0) {
      _exit(1);
    }

    if (write(ready[1], "", 1) != 1) {
      _exit(1);
    }

    for (;;) {
      if (sd_bus_process(bus, NULL) == 0) {
        sd_bus_wait(bus, UINT64_MAX);
      }
    }
  }

  char ch;
  close(ready[1]);
  int ok = read(ready[0], &ch, 1) == 1;

  close(ready[0]);
  return ok ? (pid_t)atol(pid) : -1;
}

static void test_run(void) {
  /* the scratch dir as the runtime dir from the start: run's scope request
   * (when this runs inside ctui-wm's own service) never reaches the real
   * user manager */
  setenv("XDG_RUNTIME_DIR", g_dir, 1);
  pid_t server = -1;
  pid_t daemon = fake_bus(&server);
  CTUI_TEST_ASSERT(daemon > 0, "a private bus with a fake server");

  char *notes;
  char *err;
  int rc = run_sh("fine", "echo chatter >&2", &notes, &err);

  CTUI_TEST_ASSERT(rc == 0 && !*notes && strcmp(err, "chatter\n") == 0,
                   "a clean run: stderr passed on, no note");
  rc = run_sh("fo --x", "echo one >&2; echo 'fo: not here' >&2; exit 3", &notes,
              &err);
  CTUI_TEST_ASSERT(rc == 3 && strcmp(err, "one\nfo: not here\n") == 0,
                   "the exit status comes back (%d)", rc);
  CTUI_TEST_ASSERT(strcmp(notes, "ctui-wm|dialog-error|Failed: fo --x|"
                                 "fo: not here\n(exit status 3)\n") == 0,
                   "a quick failure: a note with the last line (%s)", notes);
  rc = run_sh("bg", "sleep 0.3 >/dev/null 2>&1 & exit 4", &notes, &err);
  CTUI_TEST_ASSERT(rc == 4 && strstr(notes, "Exit status 4."),
                   "noted even while something it started lives on");
  /* the note comes at the exit, not when the pipe closes */
  rc = run_sh("late", "(sleep 1; echo late >&2) & exit 5", &notes, &err);
  CTUI_TEST_ASSERT(rc == 5 && strstr(err, "late") &&
                       strstr(notes, "Exit status 5."),
                   "the pipe is followed to its end (%s)", err);
  char *argv[] = {"--", "/nonexistent/prog", NULL};

  rc = ctui_wm_run_main(2, argv);
  CTUI_TEST_ASSERT(rc == 127, "a missing program: 127");
  char *bad[] = {"--oops", NULL};

  CTUI_TEST_ASSERT(ctui_wm_run_main(1, bad) == 2, "bad arguments: 2");

  if (server > 0) {
    kill(server, SIGTERM);
    waitpid(server, NULL, 0);
  }

  if (daemon > 0) {
    kill(daemon, SIGTERM);
  }

  /* no server at all: the run still ends, just without a note */
  unsetenv("DBUS_SESSION_BUS_ADDRESS");
  setenv("XDG_RUNTIME_DIR", g_dir, 1);
  rc = run_sh("nobus", "exit 6", &notes, &err);
  CTUI_TEST_ASSERT(rc == 6 && strstr(err, "no note"),
                   "no bus: said on stderr (%s)", err);
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }

  test_failed();
  test_run();

  char unit[256];
  CTUI_TEST_ASSERT(ctui_wm_run_scope_name("org.gnome.Nautilus.desktop", 42,
                                          unit, sizeof unit) == 0 &&
                       strcmp(unit, "app-ctui\\x2dwm-org.gnome.Nautilus-42."
                                    "scope") == 0,
                   "a desktop id names the scope, .desktop dropped");
  CTUI_TEST_ASSERT(
      ctui_wm_run_scope_name("xdg-open", 7, unit, sizeof unit) == 0 &&
          strcmp(unit, "app-ctui\\x2dwm-xdg\\x2dopen-7.scope") == 0,
      "'-' in the app is escaped: it separates the name's parts");
  CTUI_TEST_ASSERT(
      ctui_wm_run_scope_name(".hidden tool", 1, unit, sizeof unit) == 0 &&
          strcmp(unit, "app-ctui\\x2dwm-\\x2ehidden\\x20tool-1."
                       "scope") == 0,
      "a leading '.' and a space are escaped too");
  CTUI_TEST_ASSERT(ctui_wm_run_scope_name("", 1, unit, sizeof unit) == 0 &&
                       strcmp(unit, "app-ctui\\x2dwm-command-1.scope") == 0,
                   "no app: \"command\"");
  CTUI_TEST_ASSERT(ctui_wm_run_scope_name("zen", 1, unit, 8) == -1,
                   "too small a buffer says so");

  char cmd[4200];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);

  if (system(cmd) != 0) {
    fprintf(stderr, "couldn't remove %s\n", g_dir);
  }

  return ctui_test_summary();
}
