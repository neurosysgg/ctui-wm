/* The zones' processes as the supervisor runs them (super_spawn.c,
 * super_reload.c, super_zones.c, super.c's check): started from a config,
 * a crash respawned with backoff and left down after five, a shared
 * kitty's exit taking its zones along, a reload keeping / moving /
 * restarting / stopping zones, the layout editor over the hub, the
 * re-exec handoff taken over, `check`'s report. kitty is a fake `kitten` first
 * on PATH that writes down its argv and sleeps (or exits at once while its zone
 * dir holds "crash"). */
/* mkdtemp/setenv/kill are POSIX, not C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "ctui.h"
#include "ctui_test.h"
#include "host_fake.h"
#include "kitty_fake.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

static char root[] = "/tmp/ctui-wm-lifecycle-XXXXXX";
static char cfg_path[256];

static void write_text(const char *path, const char *text) {
  FILE *file = fopen(path, "w");
  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

/* path's contents (malloc'd), NULL if it can't be read */
static char *read_text(const char *path) { return ctui_wm_config_read(path); }

static void sleep_ms(long ms) {
  nanosleep(
      &(struct timespec){.tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000},
      NULL);
}

/* a zone's dir: its cwd, where the fake kitten writes */
static const char *zone_dir(const SUPER *super, const char *zone) {
  static char path[4096 + 128];
  snprintf(path, sizeof path, "%s/T-1.%s", super->state_dir, zone);
  return path;
}

/* how many times the fake kitten started in a zone's dir */
static int starts(const SUPER *super, const char *zone) {
  char path[4096 + 160];
  snprintf(path, sizeof path, "%s/starts", zone_dir(super, zone));
  char *text = read_text(path);
  int count = 0;

  for (const char *cur = text; cur && *cur; cur++) {
    count += *cur == '\n';
  }

  free(text);
  return count;
}

/* the argv the fake kitten got last in a zone's dir, a line each */
static char *argv_of(const SUPER *super, const char *zone) {
  char path[4096 + 160];
  snprintf(path, sizeof path, "%s/argv", zone_dir(super, zone));

  /* written right after the fork: give it a moment */
  for (int i = 0; i < 200; i++) {
    char *text = read_text(path);
    if (text && *text) {
      return text;
    }

    free(text);
    sleep_ms(10);
  }

  return NULL;
}

/* waits until the fake kitten started `want_starts` times in zone's dir: a
 * kitten stopped before it got that far would leave nothing written. 0, or -1
 * after 2 s */
static int await_starts(const SUPER *super, const char *zone, int want_starts) {
  for (int i = 0; i < 200; i++) {
    if (starts(super, zone) >= want_starts) {
      return 0;
    }

    sleep_ms(10);
  }

  return -1;
}

/* what the fake kitty in dir was asked so far, a request a line */
static char *requests_in(const char *dir) {
  char path[4096 + 160];
  snprintf(path, sizeof path, "%s/requests", dir);
  char *text = read_text(path);

  return text ? text : strdup("");
}

/* a request line in text holding every one of the strings (NULL-ended) */
static int asked(const char *text, const char *const *want) {
  for (const char *line = text; line && *line;) {
    const char *newline = strchr(line, '\n');
    size_t len = newline ? (size_t)(newline - line) : strlen(line);
    int all = 1;

    for (int i = 0; all && want[i]; i++) {
      const char *hit = strstr(line, want[i]);
      all = hit && hit < line + len;
    }

    if (all) {
      return 1;
    }

    line = newline ? newline + 1 : NULL;
  }

  return 0;
}

/* the ticks the main loop would give until zone runs; 0, or -1 after 3 s */
static int await_running(SUPER *super, CHILD **child_at, const char *zone) {
  for (int i = 0; i < 300; i++) {
    *child_at = NULL;
    for (int k = 0; k < super->child_count; k++) {
      if (strcmp(super->children[k].zone, zone) == 0) {
        *child_at = &super->children[k];
      }
    }

    if (*child_at && (*child_at)->pid > 0) {
      return 0;
    }

    ctui_wm_super_zones_tick(super, ctui_wm_super_now_ms() + 2000);
    sleep_ms(10);
  }

  return -1;
}

static CHILD *child(SUPER *super, const char *zone) {
  for (int i = 0; i < super->child_count; i++) {
    if (strcmp(super->children[i].zone, zone) == 0) {
      return &super->children[i];
    }
  }

  return NULL;
}

/* reaps until c (or h) is seen exited; 0, or -1 after 5 s */
static int await_exit(SUPER *super, const pid_t *pid) {
  for (int i = 0; i < 500; i++) {
    ctui_wm_super_reap(super);
    if (*pid == 0) {
      return 0;
    }

    sleep_ms(10);
  }

  return -1;
}

/* whether pid is gone (reaped, or never ours) */
static int gone(pid_t pid) { return kill(pid, 0) != 0 && errno == ESRCH; }

/* --- the hub, as a zone sees it --- */

/* a few rounds of the hub's share of the main loop */
static void pump(SUPER *super) {
  for (int round = 0; round < 5; round++) {
    struct pollfd pfds[CTUI_WM_HUB_MAX_CLIENTS + 1];
    int count =
        ctui_wm_hub_prepare(super->hub, pfds, CTUI_WM_HUB_MAX_CLIENTS + 1);

    if (poll(pfds, (nfds_t)count, 20) > 0) {
      ctui_wm_hub_dispatch(super->hub, pfds, count);
    }
  }
}

/* a client of `super`'s hub that said hello as role ("" = none); -1 if it
 * can't connect */
static int hub_client(SUPER *super, const char *role) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", ctui_wm_hub_socket());
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    if (fd >= 0) {
      close(fd);
    }

    return -1;
  }

  fcntl(fd, F_SETFL, O_NONBLOCK);
  if (*role) {
    char hello[160];
    int written = snprintf(hello, sizeof hello, "{\"hello\":\"%s\"}\n", role);

    (void)!write(fd, hello, (size_t)written);
  }

  pump(super);
  return fd;
}

/* a line to the hub, as the client fd */
static void hub_say(SUPER *super, int fd, const char *line) {
  (void)!write(fd, line, strlen(line));
  (void)!write(fd, "\n", 1);
  pump(super);
}

/* everything the hub sent fd so far (malloc'd, "" for nothing) */
static char *hub_heard(int fd) {
  CTUI_BUF buf = {0};
  char chunk[4096];
  ssize_t got;

  while ((got = read(fd, chunk, sizeof chunk)) > 0) {
    ctui_buf_add(&buf, chunk, (size_t)got);
  }

  return buf.s ? buf.s : strdup("");
}

/* in the last {"menu":...} line of text: the menu's gen, and the id of
 * the item labelled label (submenus too), 0 if none */
static int menu_item(const char *text, const char *label, unsigned *gen) {
  const char *line = NULL;
  for (const char *cur = text; (cur = strstr(cur, "{\"menu\":")) != NULL;
       cur++) {
    line = cur;
  }

  if (!line) {
    return 0;
  }

  const char *newline = strchr(line, '\n');
  char *one = strndup(line, newline ? (size_t)(newline - line) : strlen(line));
  char err[128];
  CTUI_JSON *doc = ctui_json_parse(one, err, sizeof err);
  free(one);
  const CTUI_JSON *member = ctui_json_get(doc, "menu");
  *gen = ctui_json_uint(ctui_json_get(member, "gen"), 0);
  /* depth-first over the items, a stack of lists */
  const CTUI_JSON *stack[8] = {ctui_json_get(member, "items")};
  int at[8] = {0};
  int depth = 1;
  int id = 0;

  while (depth > 0 && !id) {
    const CTUI_JSON *list = stack[depth - 1];
    if (!list || at[depth - 1] >= list->count) {
      depth--;
      continue;
    }

    const CTUI_JSON *item = &list->items[at[depth - 1]++];
    if (strcmp(ctui_json_str(ctui_json_get(item, "label"), ""), label) == 0) {
      id = ctui_json_int(ctui_json_get(item, "id"), 0);
    }

    else if (ctui_json_get(item, "items") && depth < 8) {
      stack[depth] = ctui_json_get(item, "items");
      at[depth++] = 0;
    }
  }

  ctui_json_free(doc);
  return id;
}

/* the screen every config here has: a terminal zone, two widget zones in
 * kittys of their own, one in a shared kitty (named: ctui-host's is the
 * default) */
static const char CONFIG_A[] =
    "{ \"screens\": { \"T-1\": { \"size\": \"1920x1080\", \"zones\": {\n"
    "  \"term\": { \"rect\": { \"x\": \"0%\", \"y\": \"0%\", \"w\": \"50%\","
    "    \"h\": \"100%\" }, \"content\": { \"widget\": \"terminal\" } },\n"
    "  \"clock\": { \"rect\": { \"x\": \"50%\", \"y\": \"0%\", \"w\": \"25%\","
    "    \"h\": \"50%\" }, \"shared\": false,"
    "    \"content\": { \"widget\": \"clock\" } },\n"
    "  \"other\": { \"rect\": { \"x\": \"75%\", \"y\": \"0%\", \"w\": \"25%\","
    "    \"h\": \"50%\" }, \"shared\": false,"
    "    \"content\": { \"widget\": \"clock\", \"format\": \"%H\" } },\n"
    "  \"doomed\": { \"rect\": { \"x\": \"50%\", \"y\": \"50%\", \"w\": "
    "    \"50%\", \"h\": \"50%\" }, \"shared\": false,"
    "    \"content\": { \"widget\": \"clock\" } },\n"
    "  \"panel\": { \"rect\": { \"edge\": \"top\", \"height\": \"30px\" },"
    "    \"renderer\": \"kitty\", \"content\": { \"widget\": \"clock\" } }\n"
    "} } } }\n";

/* A edited: clock moved and resized, other's content changed, doomed dropped,
 * fresh added; term and panel as they were */
static const char CONFIG_B[] =
    "{ \"screens\": { \"T-1\": { \"size\": \"1920x1080\", \"zones\": {\n"
    "  \"term\": { \"rect\": { \"x\": \"0%\", \"y\": \"0%\", \"w\": \"50%\","
    "    \"h\": \"100%\" }, \"content\": { \"widget\": \"terminal\" } },\n"
    "  \"clock\": { \"rect\": { \"x\": \"50%\", \"y\": \"5%\", \"w\": \"30%\","
    "    \"h\": \"50%\" }, \"shared\": false,"
    "    \"content\": { \"widget\": \"clock\" } },\n"
    "  \"other\": { \"rect\": { \"x\": \"75%\", \"y\": \"0%\", \"w\": \"25%\","
    "    \"h\": \"50%\" }, \"shared\": false,"
    "    \"content\": { \"widget\": \"clock\", \"format\": \"%M\" } },\n"
    "  \"fresh\": { \"rect\": { \"x\": \"50%\", \"y\": \"50%\", \"w\": "
    "    \"50%\", \"h\": \"50%\" }, \"shared\": false,"
    "    \"content\": { \"widget\": \"clock\" } },\n"
    "  \"panel\": { \"rect\": { \"edge\": \"top\", \"height\": \"30px\" },"
    "    \"renderer\": \"kitty\", \"content\": { \"widget\": \"clock\" } }\n"
    "} } } }\n";

/* ctui_wm_super_check(path) with its stdout and stderr in out and err;
 * what it returns, -2 if they can't be redirected */
static int check_into(const char *path, const char *out, const char *err) {
  fflush(stdout);
  fflush(stderr);
  int old_out = dup(1);
  int old_err = dup(2);
  int fd = open(out, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  int err_fd = open(err, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  int rc = -2;

  if (old_out >= 0 && old_err >= 0 && fd >= 0 && err_fd >= 0) {
    dup2(fd, 1);
    dup2(err_fd, 2);
    rc = ctui_wm_super_check(path);
    fflush(stdout);
    fflush(stderr);
    dup2(old_out, 1);
    dup2(old_err, 2);
  }

  int fds[] = {old_out, old_err, fd, err_fd};
  for (int i = 0; i < 4; i++) {
    if (fds[i] >= 0) {
      close(fds[i]);
    }
  }

  return rc;
}

/* `ctui-wm check`: the report on stdout, what's wrong on stderr */
static void test_check(void) {
  char out[300];
  char err[300];

  snprintf(out, sizeof out, "%s/check.txt", root);
  snprintf(err, sizeof err, "%s/check.err", root);
  int rc = check_into(cfg_path, out, err);
  char *text = read_text(out);

  CTUI_TEST_ASSERT(rc == 0 && text && strstr(text, "config OK"),
                   "check: the config is OK (%d)", rc);
  CTUI_TEST_ASSERT(text && strstr(text, "T-1/term: 960x1080 @ 0,0") &&
                       strstr(text, "T-1/clock: 480x540 @ 960,0"),
                   "check: each zone's rect, in px of the configured size");
  CTUI_TEST_ASSERT(text && strstr(text, "kitten panel --app-id=") &&
                       strstr(text, "T-1.term.sock"),
                   "check: a zone of its own's kitten command line");
  CTUI_TEST_ASSERT(text &&
                       strstr(text, "in shared kitty 1: kitten @ --to=unix:") &&
                       strstr(text, "\nshared kitty 1:\n  kitten panel "
                                    "--start-as-hidden"),
                   "check: the shared zone's kitty and its command line");
  free(text);

  /* a "keys" too many for one command line: an error, said why */
  CTUI_BUF big = {0};
  ctui_buf_printf(&big, "{ \"screens\": { \"T-1\": { \"size\": \"800x600\","
                        " \"zones\": { \"t\": { \"rect\": { \"edge\": "
                        "\"top\", \"height\": \"50%%\" }, \"content\": "
                        "{ \"widget\": \"terminal\", \"keys\": {");

  for (int i = 0; i < 400; i++) {
    ctui_buf_printf(&big, "%s\"ctrl+alt+f%d\": \"tab %d\"", i ? ", " : "", i,
                    i % 9 + 1);
  }

  ctui_buf_printf(&big, "} } } } } } }\n");
  char bad[300];

  snprintf(bad, sizeof bad, "%s/big.json", root);
  write_text(bad, big.s);
  free(big.s);
  rc = check_into(bad, out, err);
  text = read_text(err);
  CTUI_TEST_ASSERT(rc == 1 && text &&
                       strstr(text, "T-1/t: too many or too long"),
                   "check: a command line that doesn't fit is an error");
  free(text);
}

/* everything from the config: a kitten each for the zones of their own
 * and the shared kitty; its zone waits for it to answer */
static void test_start(SUPER *super) {
  char err[256] = "";
  super->cfg = ctui_wm_config_load(cfg_path, err, sizeof err);
  CTUI_TEST_ASSERT(super->cfg != NULL, "config A loads (%s)", err);
  int count = ctui_wm_super_start_all(super);
  CTUI_TEST_ASSERT(count == 5 && super->host_count == 1,
                   "5 zones, 1 shared kitty");
  CHILD *term = child(super, "term");
  CHILD *panel = child(super, "panel");

  CTUI_TEST_ASSERT(term && term->pid > 0 && term->host < 0 &&
                       child(super, "clock")->pid > 0 &&
                       child(super, "doomed")->pid > 0,
                   "the zones of their own are running");
  /* (its kitty answers only a moment after starting: in a slow run, under
   * valgrind, it may already) */
  CTUI_TEST_ASSERT(super->hosts[0].pid > 0 && panel && panel->host == 0 &&
                       (panel->pid > 0 || panel->respawn_at_ms > 0),
                   "the shared zone waits for its kitty to answer");

  CTUI_TEST_ASSERT(await_starts(super, "term", 1) == 0 &&
                       await_starts(super, "clock", 1) == 0 &&
                       await_starts(super, "other", 1) == 0 &&
                       await_starts(super, "doomed", 1) == 0,
                   "each kitten ran");
  char *arg = argv_of(super, "term");
  char sock[4096 + 64];

  snprintf(sock, sizeof sock, "--listen-on=unix:%s/T-1.term.sock",
           super->runtime_dir);
  CTUI_TEST_ASSERT(
      arg && strncmp(arg, "panel\n-o\nenv=GOGC\n-o\nenv=GOMAXPROCS\n", 34) == 0,
      "kitten panel, its shells without the Go settings");
  CTUI_TEST_ASSERT(arg && strstr(arg, sock) && strstr(arg, "\nT-1/term\n") &&
                       strstr(arg, "\n--box=960x1080@1\n") &&
                       strstr(arg, "\nzone\n"),
                   "its socket, the zone command with its box");
  CTUI_TEST_ASSERT(
      arg && strstr(arg, "\nmap=ctrl+shift+t launch --type=background "),
      "a terminal zone gets the default keys");
  free(arg);
  char env[4096 + 160];
  snprintf(env, sizeof env, "%s/env", zone_dir(super, "term"));
  char *text = read_text(env);

  /* (not printed: the environment is the test runner's) */
  CTUI_TEST_ASSERT(text && strstr(text, "GOGC=20") &&
                       strstr(text, "GOMAXPROCS=1"),
                   "kitty itself gets the Go settings");
  free(text);

  /* a zone to focus later is a timer */
  CTUI_TEST_ASSERT(await_running(super, &panel, "panel") == 0,
                   "the shared zone runs once its kitty answers");
  ctui_wm_super_zone_focus_later(super, "T-1/clock", 700);
  long next = ctui_wm_super_zones_next_ms(super, ctui_wm_super_now_ms());

  CTUI_TEST_ASSERT(next > 0 && next <= 700, "the focus is due (%ld ms)", next);
  child(super, "clock")->focus_at_ms = 0;
  CTUI_TEST_ASSERT(ctui_wm_super_zones_next_ms(super, ctui_wm_super_now_ms()) ==
                       -1,
                   "then nothing");
  /* the zone finder sees only running ones */
  pid_t was = term->pid;

  term->pid = 0;
  CTUI_TEST_ASSERT(ctui_wm_super_find_child(super, "T-1", "clock") ==
                           child(super, "clock") &&
                       ctui_wm_super_find_child(super, "T-1", "term") == NULL &&
                       ctui_wm_super_find_child(super, "T-1", "nope") == NULL,
                   "find_child: running zones only");
  term->pid = was;
}

/* the shared zone: launched in its kitty once that answers, an os-panel
 * whose process is kitty's child, watched by pidfd and respawned when it
 * dies */
static void test_shared(SUPER *super) {
  CHILD *panel = NULL;
  CTUI_TEST_ASSERT(await_running(super, &panel, "panel") == 0 &&
                       panel->pidfd >= 0,
                   "the shared zone runs in its kitty, a pidfd on it");
  char *rest = requests_in(super->state_dir);

  CTUI_TEST_ASSERT(
      asked(rest,
            (const char *[]){"\"cmd\":\"launch\"", "\"type\":\"os-panel\"",
                             "\"output-name=T-1\"", "\"edge=top\"",
                             "\"lines=30px\"", "\"ctui_wm_zone=T-1/panel\"",
                             "\"T-1/panel\"]", NULL}),
      "launched as an os-panel on its edge, the zone command in "
      "it");
  free(rest);
  pid_t was = panel->pid;

  kill(panel->pid, SIGKILL);
  for (int i = 0; i < 300 && panel->pid; i++) {
    struct pollfd pfds[16];
    int count = ctui_wm_super_zones_prepare(super, pfds, 16);

    if (poll(pfds, (nfds_t)count, 10) > 0) {
      ctui_wm_super_zones_dispatch(super, pfds, count);
    }
  }

  CTUI_TEST_ASSERT(panel->pid == 0 && panel->pidfd == -1 &&
                       panel->crashes == 1 && panel->respawn_at_ms > 0,
                   "its death heard through the pidfd: a crash, respawning");
  ctui_wm_super_zones_tick(super, panel->respawn_at_ms);
  CTUI_TEST_ASSERT(panel->pid > 0 && panel->pid != was, "back in its kitty");
}

/* giving a zone the keyboard: exclusive for a moment, then back to on
 * demand (a layer surface gets it no other way) */
static void test_focus(SUPER *super) {
  ctui_wm_super_zone_focus_later(super, "T-1/term", 0);
  CHILD *term = child(super, "term");
  ctui_wm_super_zones_tick(super, ctui_wm_super_now_ms());
  char *rest = requests_in(zone_dir(super, "term"));

  CTUI_TEST_ASSERT(
      term->focus_at_ms == 0 && term->unflip_at_ms > 0 &&
          asked(rest, (const char *[]){"resize-os-window", "\"layer=top\"",
                                       "\"focus-policy=exclusive\"",
                                       "\"incremental\":true", NULL}),
      "focus: an exclusive top surface for now");
  free(rest);
  long next = ctui_wm_super_zones_next_ms(super, ctui_wm_super_now_ms());

  CTUI_TEST_ASSERT(next >= 0 && next <= CTUI_WM_SUPER_UNFLIP_MS,
                   "the way back is the next timer (%ld ms)", next);
  ctui_wm_super_zones_tick(super, term->unflip_at_ms);
  rest = requests_in(zone_dir(super, "term"));
  CTUI_TEST_ASSERT(
      term->unflip_at_ms == 0 &&
          asked(rest, (const char *[]){"resize-os-window", "\"layer=bottom\"",
                                       "\"focus-policy=on-demand\"", NULL}),
      "then back to its layer, on demand");
  free(rest);
}

/* a built-in app's {"cmd":"app","action":"tab"}: a tab in the terminal
 * zone, its own strip first, the command quoted for the shell */
static void test_tab(SUPER *super) {
  char err[128] = "";
  CTUI_JSON *msg =
      ctui_json_parse("{\"cmd\":\"app\",\"action\":\"tab\",\"cwd\":\"/tmp\","
                      "\"argv\":[\"less\",\"it's\"]}",
                      err, sizeof err);

  ctui_wm_super_app_command(super, -1, msg);
  ctui_json_free(msg);
  char *rest = requests_in(zone_dir(super, "term"));

  CTUI_TEST_ASSERT(
      asked(rest,
            (const char *[]){"\"cmd\":\"launch\"", "\"type\":\"tab\"",
                             "\"args\":[\"/bin/ctui-wm\",\"zone\",\"strip\"]",
                             NULL}),
      "a new tab: its strip first");
  CTUI_TEST_ASSERT(
      asked(rest,
            (const char *[]){"\"type\":\"tab\"", "\"CTUI_WM_SHELL_CWD=/tmp\"",
                             "\"CTUI_WM_SHELL_CMD='less' 'it'\\\\''s'\"",
                             NULL}),
      "which starts the command in its cwd, quoted for the shell");
  free(rest);
  /* not an absolute cwd: refused */
  msg = ctui_json_parse("{\"cmd\":\"app\",\"action\":\"tab\",\"cwd\":"
                        "\"tmp\",\"argv\":[\"ls\"]}",
                        err, sizeof err);
  int before = 0;

  rest = requests_in(zone_dir(super, "term"));
  for (const char *c = rest; *c; c++) {
    before += *c == '\n';
  }

  free(rest);
  ctui_wm_super_app_command(super, -1, msg);
  ctui_json_free(msg);
  rest = requests_in(zone_dir(super, "term"));
  int after = 0;

  for (const char *c = rest; *c; c++) {
    after += *c == '\n';
  }

  free(rest);
  CTUI_TEST_ASSERT(after == before, "a relative cwd: nothing asked");
}

/* edited: unchanged ones keep running, a moved one is moved (kitty not
 * answering is only logged), a changed one restarts, a dropped one
 * stops, a new one starts; a broken file changes nothing */
static void test_reload(SUPER *super) {
  pid_t term = child(super, "term")->pid;
  pid_t clock = child(super, "clock")->pid;
  pid_t other = child(super, "other")->pid;
  pid_t doomed = child(super, "doomed")->pid;
  pid_t host = super->hosts[0].pid;

  write_text(cfg_path, "{ \"screens\": ");
  ctui_wm_super_reload(super);
  CTUI_TEST_ASSERT(super->child_count == 5 &&
                       child(super, "term")->pid == term &&
                       child(super, "doomed")->pid == doomed,
                   "a config that doesn't parse: everything as it was");

  write_text(cfg_path, CONFIG_B);
  ctui_wm_super_reload(super);
  CTUI_TEST_ASSERT(super->child_count == 5, "5 zones again");
  CTUI_TEST_ASSERT(child(super, "term")->pid == term,
                   "an unchanged zone keeps running (its shells live on)");
  CTUI_TEST_ASSERT(child(super, "clock")->pid == clock &&
                       child(super, "clock")->rect.y == 54 &&
                       child(super, "clock")->rect.w == 576,
                   "a moved and resized one too, in its new rect");
  char *rest = requests_in(zone_dir(super, "clock"));

  CTUI_TEST_ASSERT(
      asked(rest, (const char *[]){"resize-os-window", "\"margin-top=54\"",
                                   "\"columns=576px\"", "\"all\":true", NULL}),
      "moved by kitty, all its panel settings anew");
  CTUI_TEST_ASSERT(asked(rest, (const char *[]){"\"cmd\":\"signal-child\"",
                                                "\"SIGWINCH\"", NULL}),
                   "then nudged, so it reads its new box");
  free(rest);
  rest = read_text(ctui_wm_zone_box_path("T-1", "clock"));
  CTUI_TEST_ASSERT(rest && strcmp(rest, "576x540@1\n") == 0,
                   "its box written where it reads it (%s)", rest ? rest : "");
  free(rest);
  rest = requests_in(zone_dir(super, "term"));
  CTUI_TEST_ASSERT(!strstr(rest, "signal-child"),
                   "a terminal zone (no bar to redraw) isn't nudged");
  free(rest);
  CTUI_TEST_ASSERT(child(super, "other")->pid > 0 &&
                       child(super, "other")->pid != other && gone(other),
                   "a changed one restarts");
  CTUI_TEST_ASSERT(child(super, "doomed") == NULL && gone(doomed),
                   "a dropped one stops");
  CTUI_TEST_ASSERT(child(super, "fresh") && child(super, "fresh")->pid > 0,
                   "a new one starts");
  CTUI_TEST_ASSERT(super->hosts[0].pid == host,
                   "the shared kitty with the same options stays");
  await_starts(super, "other", 2);
  CTUI_TEST_ASSERT(starts(super, "term") == 1 && starts(super, "other") == 2,
                   "kitten starts: term once, other twice (%d, %d)",
                   starts(super, "term"), starts(super, "other"));
}

/* the terminal zone's tab menu (a right click on its strip): opened over
 * the hub, its popup launched in the shared kitty under the click, its
 * items to the popup, a click run against the zone's kitty */
static void test_tabmenu(SUPER *super) {
  super->hub =
      ctui_wm_hub_open(ctui_wm_hub_socket(), ctui_wm_super_on_hub, super);
  int ctl = hub_client(super, "");

  hub_say(super, ctl,
          "{\"cmd\":\"tab\",\"action\":\"menu\",\"zone\":\"T-1/term\","
          "\"tab\":1,\"col\":2,\"row\":0,\"cols\":80,\"rows\":1,"
          "\"xpixel\":960,\"ypixel\":20}");
  CTUI_TEST_ASSERT(super->menu.open &&
                       strcmp(super->menu.key, "tab:T-1/term") == 0,
                   "the tab menu is open");
  /* the main loop's turn: no popup showing it yet */
  ctui_wm_super_menu_check(super);
  char *rest = requests_in(super->state_dir);

  CTUI_TEST_ASSERT(
      asked(rest, (const char *[]){"\"cmd\":\"launch\"", "\"menu\",\"-c\"",
                                   "\"layer=overlay\"", "\"output-name=T-1\"",
                                   "\"margin-left=24\"", "\"margin-top=20\"",
                                   "\"tooltip\"", NULL}),
      "its popup: in the shared kitty, right under the clicked cell");
  free(rest);

  /* the popup says hello: the items */
  int pop = hub_client(super, "menu");
  char *text = hub_heard(pop);
  unsigned gen = 0;
  int new_tab = menu_item(text, "New tab", &gen);
  int quarters = menu_item(text, "Quarters", &gen);

  CTUI_TEST_ASSERT(new_tab > 0 && quarters > 0 && gen == super->menu.gen &&
                       menu_item(text, "Close tab", &gen) > 0,
                   "the popup gets the items, Arrange's too");
  free(text);

  /* a click from an older menu is dropped; this one's runs */
  char line[160];
  snprintf(line, sizeof line,
           "{\"cmd\":\"menu\",\"action\":\"click\",\"gen\":%u,\"id\":%d}",
           gen + 7, new_tab);
  hub_say(super, pop, line);
  rest = requests_in(zone_dir(super, "term"));
  int before = 0;

  for (const char *c = rest; *c; c++) {
    before += *c == '\n';
  }

  free(rest);
  snprintf(line, sizeof line,
           "{\"cmd\":\"menu\",\"action\":\"click\",\"gen\":%u,\"id\":%d}", gen,
           new_tab);
  hub_say(super, pop, line);
  rest = requests_in(zone_dir(super, "term"));
  int after = 0;

  for (const char *c = rest; *c; c++) {
    after += *c == '\n';
  }

  CTUI_TEST_ASSERT(after > before &&
                       asked(rest, (const char *[]){"\"type\":\"tab\"", NULL}),
                   "New tab: a tab launched in the zone's kitty");
  free(rest);
  CTUI_TEST_ASSERT(child(super, "term")->focus_at_ms > 0,
                   "and the zone gets the keyboard back after");
  child(super, "term")->focus_at_ms = 0;

  CTUI_TEST_ASSERT(!super->menu.open, "a click closes the menu");

  /* not a terminal zone: no menu */
  hub_say(super, ctl,
          "{\"cmd\":\"tab\",\"action\":\"menu\",\"zone\":\"T-1/clock\","
          "\"tab\":1,\"col\":0,\"cols\":10,\"rows\":1}");
  CTUI_TEST_ASSERT(!super->menu.open, "a widget zone has no tab menu");
  close(pop);
  pump(super);

  /* the Arrange menu a key opens: centred, a quarter down the screen */
  char sock[4096 + 64];
  snprintf(sock, sizeof sock,
           "{\"cmd\":\"tab\",\"action\":\"arrange-menu\",\"socket\":\"%s\"}",
           ctui_wm_zone_socket("T-1", "term"));
  hub_say(super, ctl, sock);
  CTUI_TEST_ASSERT(super->menu.open &&
                       strcmp(super->menu.key, "arrange:T-1/term") == 0,
                   "arrange-menu: open");
  ctui_wm_super_menu_check(super);
  rest = requests_in(super->state_dir);
  CTUI_TEST_ASSERT(
      asked(rest,
            (const char *[]){"\"menu\",\"-c\"", "\"margin-left=806\"",
                             "\"margin-top=270\"", "\"columns=307px\"", NULL}),
      "centred, a sixth of the screen wide, a quarter down");
  free(rest);

  /* closed by its popup with a key: the keyboard back to the zone, and
   * the same key right after doesn't open it again */
  pop = hub_client(super, "menu");
  snprintf(line, sizeof line,
           "{\"cmd\":\"menu\",\"action\":\"close\",\"gen\":%u,"
           "\"key\":true}",
           super->menu.gen);
  hub_say(super, pop, line);
  CTUI_TEST_ASSERT(!super->menu.open && child(super, "term")->focus_at_ms > 0,
                   "closed with a key: the zone's keyboard back");
  child(super, "term")->focus_at_ms = 0;
  hub_say(super, ctl, sock);
  CTUI_TEST_ASSERT(!super->menu.open,
                   "the key again right after: not reopened (that press "
                   "closed it)");
  close(pop);

  close(ctl);
  pump(super);
  ctui_wm_hub_close(super->hub);
  super->hub = NULL;
}

/* the layout editor (`ctui-wm layout`): its overlay started once, the
 * running layout to it, a drag applied (a reload moving the zone), saved
 * into the file through its symlink, or reverted */
static void test_layout(SUPER *super) {
  char hub_path[4096];
  snprintf(hub_path, sizeof hub_path, "%s", ctui_wm_hub_socket());
  super->hub = ctui_wm_hub_open(hub_path, ctui_wm_super_on_hub, super);
  CTUI_TEST_ASSERT(super->hub != NULL, "the hub opens");
  int ctl = hub_client(super, "");

  hub_say(super, ctl, "{\"cmd\":\"layout\",\"action\":\"edit\"}");
  hub_say(super, ctl, "{\"cmd\":\"layout\",\"action\":\"toggle\"}");
  char dir[4096 + 16];
  snprintf(dir, sizeof dir, "%s/layout", super->state_dir);
  char path[4096 + 64];
  snprintf(path, sizeof path, "%s/argv", dir);
  char *args_text = NULL;

  for (int i = 0; i < 200 && !args_text; i++) {
    args_text = read_text(path);
    if (args_text && !*args_text) {
      free(args_text);
      args_text = NULL;
    }

    sleep_ms(10);
  }

  CTUI_TEST_ASSERT(args_text && strstr(args_text, "\nlayout-editor\n") &&
                       strstr(args_text, "\n--output-name=T-1\n") &&
                       strstr(args_text, "\n--columns=1920px\n"),
                   "edit: an editor over the screen");
  free(args_text);
  snprintf(path, sizeof path, "%s/starts", dir);
  char *st = read_text(path);
  CTUI_TEST_ASSERT(st && strchr(st, '\n') == strrchr(st, '\n'),
                   "a toggle while it starts doesn't start another");
  pid_t editor = st ? (pid_t)atoi(st) : 0;
  free(st);

  /* the editor says hello: the running layout */
  int editor_id = hub_client(super, "layout:T-1");
  char *text = hub_heard(editor_id);

  CTUI_TEST_ASSERT(strstr(text, "\"screen\":\"T-1\",\"w\":1920,\"h\":1080") &&
                       strstr(text, "\"unsaved\":false") &&
                       strstr(text, "{\"name\":\"clock\",\"edge\":\"none\","
                                    "\"x\":960,\"y\":54,\"w\":576,\"h\":540}"),
                   "hello: the running layout, in px");
  free(text);

  /* a drag: clock down a bit; a zone that isn't there is left out */
  pid_t clock = child(super, "clock")->pid;
  hub_say(super, editor_id,
          "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":\"T-1\","
          "\"zones\":[{\"name\":\"clock\",\"x\":960,\"y\":108,"
          "\"w\":480,\"h\":540},{\"name\":\"nope\",\"x\":1}]}");
  CTUI_TEST_ASSERT(super->layout_pending && super->layout_text &&
                       strstr(super->layout_text, "\"y\": \"10%\""),
                   "set: the edited layout, a reload pending");
  /* what the main loop does with it */
  super->layout_pending = 0;
  ctui_wm_super_reload(super);
  CTUI_TEST_ASSERT(child(super, "clock")->pid == clock &&
                       child(super, "clock")->rect.y == 108,
                   "the zone moved in place");
  text = hub_heard(editor_id);
  CTUI_TEST_ASSERT(strstr(text, "\"unsaved\":true") &&
                       strstr(text, "\"name\":\"clock\",\"edge\":\"none\","
                                    "\"x\":960,\"y\":108"),
                   "the editor hears the new layout, unsaved");
  free(text);

  /* the terminal zone made narrower: moved in place too, its shells live
   * on (a resize used to restart it: --box was in its signature) */
  pid_t term = child(super, "term")->pid;
  hub_say(super, editor_id,
          "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":\"T-1\","
          "\"zones\":[{\"name\":\"term\",\"w\":900}]}");
  super->layout_pending = 0;
  ctui_wm_super_reload(super);
  text = read_text(ctui_wm_zone_box_path("T-1", "term"));
  CTUI_TEST_ASSERT(child(super, "term")->pid == term &&
                       child(super, "term")->rect.w == 900 && text &&
                       strcmp(text, "900x1080@1\n") == 0,
                   "the terminal zone resized in place, its box rewritten");
  free(text);
  text = hub_heard(editor_id);
  free(text);

  /* saved through a symlink to a private config: the link stays, the
   * mode too, the old text kept as .bak */
  char *before = read_text(cfg_path);
  chmod(cfg_path, 0600);
  char link[300];

  snprintf(link, sizeof link, "%s/link.json", root);
  CTUI_TEST_ASSERT(symlink(cfg_path, link) == 0, "symlink made");
  super->config_path = link;
  hub_say(super, editor_id, "{\"cmd\":\"layout\",\"action\":\"save\"}");
  struct stat info;
  struct stat cfg_info;
  char *after = read_text(cfg_path);
  char bak[300];
  snprintf(bak, sizeof bak, "%s.bak", cfg_path);
  char *kept = read_text(bak);

  CTUI_TEST_ASSERT(lstat(link, &info) == 0 && S_ISLNK(info.st_mode) &&
                       stat(cfg_path, &cfg_info) == 0 &&
                       (cfg_info.st_mode & 07777) == 0600,
                   "save: through the link, the mode kept");
  CTUI_TEST_ASSERT(after && strstr(after, "\"y\": \"10%\"") && kept && before &&
                       strcmp(kept, before) == 0 && !super->layout_text,
                   "save: the new layout in the file, the old in .bak");
  free(before);
  free(after);
  free(kept);
  text = hub_heard(editor_id);
  CTUI_TEST_ASSERT(strstr(text, "\"unsaved\":false") &&
                       strstr(text, "{\"layout_close\":true}"),
                   "save: saved, the editor told to close");
  free(text);
  super->config_path = cfg_path;

  /* an edit reverted: the file's layout back */
  hub_say(super, editor_id,
          "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":\"T-1\","
          "\"zones\":[{\"name\":\"clock\",\"y\":0}]}");
  CTUI_TEST_ASSERT(super->layout_text != NULL, "another drag");
  super->layout_pending = 0;
  hub_say(super, editor_id, "{\"cmd\":\"layout\",\"action\":\"revert\"}");
  CTUI_TEST_ASSERT(!super->layout_text && super->layout_pending,
                   "revert: the file's layout, a reload pending");
  super->layout_pending = 0;
  /* a set for a screen with no zones, or no zones: nothing */
  hub_say(super, editor_id,
          "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":\"X-9\","
          "\"zones\":[]}");
  hub_say(super, editor_id,
          "{\"cmd\":\"layout\",\"action\":\"set\","
          "\"screen\":\"T-1\"}");
  CTUI_TEST_ASSERT(!super->layout_text && !super->layout_pending,
                   "set: another screen, or no zones: ignored");
  /* an unknown command is only logged */
  hub_say(super, ctl, "{\"cmd\":\"no-such\"}");

  close(editor_id);
  close(ctl);
  pump(super);
  ctui_wm_hub_close(super->hub);
  super->hub = NULL;

  if (editor > 0) {
    kill(editor, SIGKILL);
  }
}

/* a zone dying young comes back after 0.5 s, 1 s, 2 s, 4 s, then stays
 * down; one that ran a while comes back after 0.2 s */
static void test_crashes(SUPER *super) {
  CHILD *kid = child(super, "clock");
  char crash[4096 + 160];

  snprintf(crash, sizeof crash, "%s/crash", zone_dir(super, "clock"));
  write_text(crash, "");
  int before = starts(super, "clock");
  kill(kid->pid, SIGKILL);
  long delays[8];
  int count = 0;

  while (count < 8) {
    if (await_exit(super, &kid->pid) != 0) {
      break;
    }

    long now = ctui_wm_super_now_ms();
    delays[count++] = kid->respawn_at_ms ? kid->respawn_at_ms - now : 0;

    if (!kid->respawn_at_ms) {
      break;
    }

    /* its time come (no waiting it out here) */
    ctui_wm_super_zones_tick(super, kid->respawn_at_ms);
    CTUI_TEST_ASSERT(kid->pid > 0, "respawned after crash %d", count);
  }

  CTUI_TEST_ASSERT(count == 5 && kid->crashes == 5 && kid->respawn_at_ms == 0,
                   "five quick deaths: left down (%d, %d)", count,
                   kid->crashes);
  int ok = count == 5;

  for (int i = 0; ok && i < 4; i++) {
    long want = 500L << i;
    ok = delays[i] <= want && delays[i] > want - 200;
  }

  CTUI_TEST_ASSERT(ok, "backoff 0.5 s, 1 s, 2 s, 4 s");
  CTUI_TEST_ASSERT(starts(super, "clock") == before + 4, "4 respawns (%d)",
                   starts(super, "clock") - before);
  unlink(crash);
  long now = ctui_wm_super_now_ms();

  ctui_wm_super_zones_tick(super, now + 60000);
  CTUI_TEST_ASSERT(kid->pid == 0, "left down: no tick brings it back");

  /* ran for a while (as if): no crash, 0.2 s */
  CHILD *term = child(super, "term");
  pid_t was = term->pid;

  term->started_ms -= 6000;
  term->crashes = 2;

  if (term->pid > 0) {
    /* never kill(0) or kill(-1) */
    kill(term->pid, SIGTERM);
  }

  CTUI_TEST_ASSERT(await_exit(super, &term->pid) == 0, "term's exit reaped");
  now = ctui_wm_super_now_ms();
  CTUI_TEST_ASSERT(term->crashes == 0 && term->respawn_at_ms - now <= 200 &&
                       term->respawn_at_ms - now > 0,
                   "after a long run: no crash, back in 0.2 s");
  ctui_wm_super_zones_tick(super, term->respawn_at_ms);
  CTUI_TEST_ASSERT(term->pid > 0 && term->pid != was, "term is back");
}

/* the shared kitty's exit takes its zones with it, not as their crash */
static void test_host_exit(SUPER *super) {
  HOST *host = &super->hosts[0];
  CHILD *panel = child(super, "panel");

  panel->crashes = 3;
  kill(host->pid, SIGKILL);
  CTUI_TEST_ASSERT(await_exit(super, &host->pid) == 0,
                   "the host's exit reaped");
  CTUI_TEST_ASSERT(host->crashes == 1 && host->respawn_at_ms > 0,
                   "the host respawns with backoff");
  CTUI_TEST_ASSERT(panel->crashes == 0 &&
                       panel->respawn_at_ms == host->respawn_at_ms + 50,
                   "its zone follows it, no crash of its own");
  ctui_wm_super_zones_tick(super, host->respawn_at_ms);
  CTUI_TEST_ASSERT(host->pid > 0, "the host is back");
  CTUI_TEST_ASSERT(await_running(super, &panel, "panel") == 0,
                   "and its zone with it, once it answers");
}

/* --- "renderer": "ctui": the zones on ctui-host --- */

static const char CONFIG_CTUI[] =
    "{ \"screens\": { \"T-1\": { \"size\": \"1920x1080\", \"zones\": {\n"
    "  \"cbar\": { \"rect\": { \"edge\": \"top\", \"height\": \"30px\" },"
    "    \"renderer\": \"ctui\", \"padding\": { \"top\": 3, \"left\": 7.5 },"
    "    \"content\": { \"widget\": \"clock\" } },\n"
    "  \"cfree\": { \"rect\": { \"x\": \"0%\", \"y\": \"10%\", \"w\": "
    "\"20%\", \"h\": \"50%\" }, \"layer\": \"background\", \"renderer\": "
    "\"ctui\", \"content\": { \"widget\": \"text\", \"text\": \"hi\" } },\n"
    "  \"kbar\": { \"rect\": { \"edge\": \"bottom\", \"height\": \"30px\" },"
    "    \"renderer\": \"kitty\", \"content\": { \"widget\": \"clock\" } }\n"
    "} } } }\n";

/* the zones a config of ctui and kitty zones plans: one ctui-host for the
 * ctui ones, its socket and argv; each zone the supervisor's own child
 * with its link on fd 3, its surface asked of the host with the panel
 * settings and that link; a focus flip and a death the way a shared
 * kitty's go; `check` saying where they live; the config's refusals */
static void test_ctui(void) {
  char path[600];
  snprintf(path, sizeof path, "%s/ctui.json", root);
  write_text(path, CONFIG_CTUI);
  /* the kitty this suite might run in: the zones mustn't take it */
  setenv("KITTY_LISTEN_ON", "unix:/nonexistent", 1);
  static SUPER super;

  super.config_path = path;
  ctui_wm_super_init_dirs(&super);
  /* ctui-host and the zone beside "our" binary: the scripts */
  snprintf(super.self_exe, sizeof super.self_exe, "%s/bin/ctui-wm", root);
  char err[256] = "";

  super.cfg = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(super.cfg != NULL, "the ctui config loads (%s)", err);
  int count = ctui_wm_super_start_all(&super);
  CHILD *bar = child(&super, "cbar");
  CHILD *free_z = child(&super, "cfree");
  CHILD *kbar = child(&super, "kbar");
  CTUI_TEST_ASSERT(count == 3 && super.host_count == 2 && bar && free_z &&
                       kbar && bar->host >= 0 && super.hosts[bar->host].ctui &&
                       free_z->host == bar->host && kbar->host >= 0 &&
                       !super.hosts[kbar->host].ctui,
                   "3 zones: the two ctui ones on one ctui-host, the other "
                   "in a shared kitty");
  HOST *host = &super.hosts[bar->host];
  char want[4200];

  snprintf(want, sizeof want, "%s/ctui-host.sock", super.runtime_dir);
  CTUI_TEST_ASSERT(strcmp(host->sock, want) == 0 && host->pid > 0,
                   "ctui-host runs, its socket in the runtime dir");
  CTUI_TEST_ASSERT(await_running(&super, &bar, "cbar") == 0 &&
                       bar->pidfd >= 0 &&
                       await_running(&super, &free_z, "cfree") == 0,
                   "its zones run once it answers, a pidfd on each");
  char hostdir[4200];
  snprintf(hostdir, sizeof hostdir, "%s/ctui-host", super.state_dir);
  char argvp[4300];
  snprintf(argvp, sizeof argvp, "%s/argv", hostdir);
  char *text = read_text(argvp);

  snprintf(want, sizeof want, "--socket=%s/ctui-host.sock\n",
           super.runtime_dir);
  CTUI_TEST_ASSERT(text && strstr(text, want),
                   "ctui-host beside our binary, in a dir of its own");
  free(text);

  char *rest = NULL;
  for (int i = 0; i < 200; i++) {
    free(rest);
    rest = requests_in(hostdir);

    if (asked(rest, (const char *[]){"surface T-1/cfree", NULL})) {
      break;
    }

    sleep_ms(10);
  }

  CTUI_TEST_ASSERT(
      asked(rest,
            (const char *[]){"surface T-1/cbar|", "output-name=T-1|",
                             "edge=top|", "lines=30px|", "namespace=desktop|",
                             "padding=4,0,0,10|", " fd=1", NULL}),
      "the bar's surface asked of the host: its panel settings, its "
      "padding as kitty's px (3 and 7.5 pt), its link");
  const char *frame_line = rest ? strstr(rest, "surface T-1/cfree|") : NULL;

  CTUI_TEST_ASSERT(frame_line && !strstr(frame_line, "padding="),
                   "no padding asked for the zone without one");
  CTUI_TEST_ASSERT(
      asked(rest, (const char *[]){"surface T-1/cfree|", "layer=background|",
                                   "edge=none|", "margin-top=108|",
                                   "columns=384px|", " fd=1", NULL}),
      "the free zone's: placed by its margins");
  free(rest);
  text = argv_of(&super, "cbar");
  CTUI_TEST_ASSERT(text && strncmp(text, "zone\n", 5) == 0 &&
                       strstr(text, "\n--box=1920x30@1\n") &&
                       strstr(text, "\nT-1/cbar\n--link=3\n"),
                   "the zone is our binary, its link on fd 3");
  free(text);
  snprintf(path, sizeof path, "%s/env", zone_dir(&super, "cbar"));
  text = read_text(path);
  CTUI_TEST_ASSERT(text && !strstr(text, "KITTY_LISTEN_ON="),
                   "no kitty of ours in its environment");
  free(text);
  snprintf(path, sizeof path, "/proc/%d/fd/3", (int)bar->pid);
  char link[64] = "";
  ssize_t got = readlink(path, link, sizeof link - 1);

  link[got > 0 ? got : 0] = '\0';
  CTUI_TEST_ASSERT(strncmp(link, "socket:", 7) == 0, "its fd 3 a socket (%s)",
                   link);

  CTUI_TEST_ASSERT(ctui_wm_super_focus_zone(&super, bar) == 0,
                   "the bar given the keyboard");
  const char *const flip[] = {"set T-1/cbar|layer=top|"
                              "focus-policy=exclusive| fd=0",
                              NULL};

  rest = NULL;
  for (int i = 0; i < 200; i++) {
    free(rest);
    rest = requests_in(hostdir);

    if (asked(rest, flip)) {
      break;
    }

    sleep_ms(10);
  }

  CTUI_TEST_ASSERT(asked(rest, flip),
                   "as a set of the host's: only the lines that change");
  free(rest);

  /* a popup a ctui zone's click places: on its host (z6) */
  CTUI_TEST_ASSERT(ctui_wm_super_popup_in(&super, bar) == bar &&
                       ctui_wm_super_popup_in(&super, kbar) == kbar,
                   "a ctui zone's popup on its host, a kitty zone's in its "
                   "kitty");
  /* the popups a screen picks (notifications, the OSD, ...): on the host
   * its zones are drawn by, a shared kitty beside it or not */
  const CHILD *overlay_host = ctui_wm_super_overlay_host(&super, "T-1");

  CTUI_TEST_ASSERT(overlay_host && overlay_host->host == bar->host,
                   "a screen's popups on its ctui-host");
  CTUI_TEST_ASSERT(ctui_wm_super_overlay_host(&super, "GONE-1") == overlay_host,
                   "a screen without zones: another's, the host's too");
  const char *pargs[] = {super.self_exe, "widget-popup", "T-1/cbar/0", NULL};
  const char *ppanel[] = {"edge=none",  "layer=overlay", "margin-left=40",
                          "columns=48", "lines=14",      NULL};
  CTUI_TEST_ASSERT(
      ctui_wm_super_host_popup(&super, bar, pargs, root, "dialog", ppanel) ==
              1 &&
          ctui_wm_super_host_popup(&super, kbar, pargs, root, "dialog",
                                   ppanel) == 0,
      "a popup on ctui-host for its zone (none for a kitty zone's)");
  const char *const popup[] = {"surface T-1/~widget-popup.",
                               "namespace=dialog|",
                               "layer=overlay|",
                               "margin-left=40|",
                               "columns=48|",
                               "lines=14|",
                               " fd=1",
                               NULL};

  rest = NULL;
  for (int i = 0; i < 200; i++) {
    free(rest);
    rest = requests_in(hostdir);

    if (asked(rest, popup)) {
      break;
    }

    sleep_ms(10);
  }

  CTUI_TEST_ASSERT(asked(rest, popup),
                   "its surface asked of the host: a name of its own, the "
                   "class as its namespace, its panel settings, its link");
  free(rest);

  /* the file chooser: an app of ours there too, its link among its flags
   * -- before the "--" that ends them -- however many filters it has */
  char choose_dir[300];
  char flags[20][16];
  const char *cargs[26] = {super.self_exe, "--popup"};
  int nargs = 2;

  snprintf(choose_dir, sizeof choose_dir, "%s/chooser", root);
  mkdir(choose_dir, 0700);

  for (int i = 0; i < 20; i++) {
    snprintf(flags[i], sizeof flags[i], "--filter=%d", i);
    cargs[nargs++] = flags[i];
  }

  cargs[nargs++] = "--";
  cargs[nargs++] = "/tmp";
  CTUI_TEST_ASSERT(ctui_wm_super_overlay_launch_argv(
                       &super, bar, cargs, choose_dir, "dialog", ppanel) == 1,
                   "the file chooser started for a ctui zone");
  char *chooser_argv = NULL;
  snprintf(path, sizeof path, "%s/argv", choose_dir);

  for (int i = 0; i < 200; i++) {
    free(chooser_argv);
    chooser_argv = read_text(path);

    if (chooser_argv && strstr(chooser_argv, "/tmp\n")) {
      break;
    }

    sleep_ms(10);
  }

  const char *link_flag =
      chooser_argv ? strstr(chooser_argv, "--popup\n--link=3\n") : NULL;
  CTUI_TEST_ASSERT(link_flag && strstr(link_flag, "--filter=19\n--\n/tmp\n"),
                   "all its arguments, the link before the \"--\" (%s)",
                   chooser_argv ? chooser_argv : "-");
  free(chooser_argv);
  const char *const chooser[] = {"surface T-1/~popup.", "layer=overlay|",
                                 " fd=1", NULL};

  rest = NULL;
  for (int i = 0; i < 200; i++) {
    free(rest);
    rest = requests_in(hostdir);

    if (asked(rest, chooser)) {
      break;
    }

    sleep_ms(10);
  }

  CTUI_TEST_ASSERT(asked(rest, chooser), "its surface asked of the host");
  free(rest);

  /* the layout editor on the screen's host: over the whole output,
   * see-through as kitty's 0.55 panel (z6b) */
  char jerr[128];
  CTUI_JSON *edit = ctui_json_parse("{\"action\":\"edit\"}", jerr, sizeof jerr);

  ctui_wm_super_layout_command(&super, -1, edit);
  ctui_json_free(edit);
  const char *const editor[] = {"surface T-1/~layout-editor.",
                                "namespace=ctui-wm-layout|",
                                "output-name=T-1|",
                                "layer=overlay|",
                                "columns=1920px|",
                                "lines=1080px|",
                                "focus-policy=exclusive|",
                                "opacity=0.55|",
                                " fd=1",
                                NULL};

  rest = NULL;
  for (int i = 0; i < 200; i++) {
    free(rest);
    rest = requests_in(hostdir);

    if (asked(rest, editor)) {
      break;
    }

    sleep_ms(10);
  }

  CTUI_TEST_ASSERT(asked(rest, editor),
                   "the layout editor on the host: the output's size, the "
                   "keyboard, see-through");
  free(rest);

  /* a host that stops taking connections (stuck on a surface: session
   * 334's watchdog kill) mustn't hang the supervisor: past its backlog
   * the asks fail at once, and none of them waits */
  pid_t host_pid = super.hosts[bar->host].pid;
  kill(host_pid, SIGSTOP);
  long started = ctui_wm_super_now_ms();
  int refused = 0;

  for (int i = 0; i < 16; i++) {
    refused += ctui_wm_super_host_popup(&super, bar, pargs, root, "dialog",
                                        ppanel) == 0;
  }

  long took = ctui_wm_super_now_ms() - started;
  kill(host_pid, SIGCONT);
  CTUI_TEST_ASSERT(refused > 0 && took < 500,
                   "a stopped host: %d of 16 popups refused, in %ld ms "
                   "(none waited)",
                   refused, took);
  int again = 0;

  for (int i = 0; i < 20 && !again; i++) {
    again = ctui_wm_super_host_popup(&super, bar, pargs, root, "dialog",
                                     ppanel) == 1;
    if (!again) {
      sleep_ms(10);
    }
  }

  CTUI_TEST_ASSERT(again, "going again: its popups taken again");

  pid_t was = bar->pid;
  kill(bar->pid, SIGKILL);

  for (int i = 0; i < 300 && bar->pid; i++) {
    struct pollfd pfds[16];
    int piece_count = ctui_wm_super_zones_prepare(&super, pfds, 16);

    if (poll(pfds, (nfds_t)piece_count, 10) > 0) {
      ctui_wm_super_zones_dispatch(&super, pfds, piece_count);
    }

    ctui_wm_super_reap(&super);
  }

  CTUI_TEST_ASSERT(bar->pid == 0 && bar->crashes == 1 && bar->respawn_at_ms > 0,
                   "its death heard through the pidfd: a crash, respawning");
  ctui_wm_super_zones_tick(&super, bar->respawn_at_ms);
  CTUI_TEST_ASSERT(bar->pid > 0 && bar->pid != was, "back, with a new link");
  int surfaces = 0;

  for (int i = 0; i < 200 && surfaces < 2; i++) {
    surfaces = 0;
    rest = requests_in(hostdir);

    for (const char *query = rest; (query = strstr(query, "surface T-1/cbar|"));
         query++) {
      surfaces++;
    }

    free(rest);
    sleep_ms(10);
  }

  CTUI_TEST_ASSERT(surfaces == 2, "its surface asked for again (%d)", surfaces);

  /* a re-exec of ours (an install): the host it adopts may be an older
   * build than the one installed -- here always, its binary never being
   * the ctui-host script -- and is told to re-exec too (session 351: it
   * wasn't, and refused every popup of the new build) */
  {
    char req[4300];
    snprintf(req, sizeof req, "%s/requests", hostdir);
    unlink(req);
    CTUI_BUF handoff_buf = {0};
    ctui_wm_super_handoff_write(&super, &handoff_buf);
    CTUI_JSON *handoff = ctui_json_parse(handoff_buf.s, NULL, 0);
    static SUPER sv2;
    static char
        cfg2[400]; /* (`super`'s config_path is a buffer reused since) */

    snprintf(cfg2, sizeof cfg2, "%s/ctui.json", root);
    sv2.config_path = cfg2;
    ctui_wm_super_init_dirs(&sv2);
    snprintf(sv2.self_exe, sizeof sv2.self_exe, "%s", super.self_exe);
    char err2[256] = "";

    sv2.cfg = ctui_wm_config_load(cfg2, err2, sizeof err2);
    if (handoff && sv2.cfg) {
      ctui_wm_super_adopt_all(&sv2, handoff);
    }

    char *request = NULL;
    for (int i = 0; i < 200; i++) {
      free(request);
      request = requests_in(hostdir);

      if (asked(request, (const char *[]){"exec host|", NULL})) {
        break;
      }

      sleep_ms(10);
    }

    CTUI_TEST_ASSERT(asked(request, (const char *[]){"exec host|", NULL}),
                     "a re-exec of ours: the adopted older host told to "
                     "re-exec (%s)",
                     request ? request : "-");
    free(request);

    /* the processes stay the old image's records (the test goes on) */
    for (int i = 0; i < sv2.child_count; i++) {
      sv2.children[i].pid = 0;
      sv2.children[i].pidfd = -1;
    }

    for (int i = 0; i < sv2.host_count; i++) {
      sv2.hosts[i].pid = 0;
    }

    ctui_wm_super_stop_all(&sv2);
    ctui_wm_config_free(sv2.cfg);
    ctui_json_free(handoff);
    free(handoff_buf.s);
  }

  ctui_wm_super_stop_all(&super);
  ctui_wm_super_reap(&super);
  CTUI_TEST_ASSERT(gone(was) && super.child_count == 0, "all stopped");
  ctui_wm_config_free(super.cfg);
  unsetenv("KITTY_LISTEN_ON");

  /* check: where they live */
  char out[300];
  char cerr[300];

  snprintf(out, sizeof out, "%s/check-ctui.txt", root);
  snprintf(cerr, sizeof cerr, "%s/check-ctui.err", root);
  snprintf(path, sizeof path, "%s/ctui.json", root);
  int rc = check_into(path, out, cerr);

  text = read_text(out);
  CTUI_TEST_ASSERT(rc == 0 && text && strstr(text, "on ctui-host (1): ") &&
                       strstr(text, "\nctui-host (1):\n  ") &&
                       strstr(text, "ctui-host --socket="),
                   "check: the ctui zones on ctui-host, its command line");
  free(text);

  static const char *const bad[][2] = {
      {"\"renderer\": \"gtk\"", "\"renderer\" is"},
      {"\"renderer\": \"ctui\", \"shared\": false", "is for a shared zone"},
  };
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf,
                    "{ \"screens\": { \"T-1\": { \"zones\": { \"z\": { "
                    "\"rect\": { \"edge\": \"top\", \"height\": \"30px\" }, "
                    "%s, \"content\": { \"widget\": \"clock\" } } } } } }",
                    bad[i][0]);
    write_text(path, buf.s);
    free(buf.s);
    char end[512] = "";
    CTUI_WM_CONFIG *config = ctui_wm_config_load(path, end, sizeof end);

    CTUI_TEST_ASSERT(!config && strstr(end, bad[i][1]), "refused: %s (%s)",
                     bad[i][0], end);
    ctui_wm_config_free(config);
  }
}

/* --- "renderer": "ctui" on a terminal: ctui-term's zone (t2e) --- */

/* a fake ctui-term: listens where --listen says, each connection's line
 * appended to ./lines (its zone's dir), "ok" back as the real one does */
static int term_fake_main(int argc, char **argv) {
  const char *path = NULL;
  for (int i = 0; i < argc; i++) {
    if (strncmp(argv[i], "--listen=", 9) == 0) {
      path = argv[i] + 9;
    }
  }

  prctl(PR_SET_PDEATHSIG, SIGTERM);
  struct sockaddr_un addr = {.sun_family = AF_UNIX};

  if (!path || strlen(path) >= sizeof addr.sun_path) {
    return 2;
  }

  memcpy(addr.sun_path, path, strlen(path) + 1);
  int fd = socket(AF_UNIX, SOCK_STREAM, 0);

  unlink(path);
  if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
      listen(fd, 8) != 0) {
    return 1;
  }

  for (;;) {
    int conn = accept(fd, NULL, NULL);
    if (conn < 0) {
      continue;
    }

    char buf[512];
    size_t len = 0;
    ssize_t got;

    while (len < sizeof buf - 1 &&
           (got = read(conn, buf + len, sizeof buf - 1 - len)) > 0) {
      len += (size_t)got;
    }

    FILE *file = fopen("lines", "a");
    if (file) {
      fwrite(buf, 1, len, file);
      fclose(file);
    }

    (void)!send(conn, "ok\n", 3, MSG_NOSIGNAL);
    close(conn);
  }
}

static const char CONFIG_TERM[] =
    "{ \"screens\": { \"T-1\": { \"size\": \"1920x1080\", \"zones\": {\n"
    "  \"cterm\": { \"rect\": { \"x\": \"0%\", \"y\": \"0%\", \"w\": "
    "\"50%\", \"h\": \"100%\" }, \"renderer\": \"ctui\", "
    "\"content\": { \"widget\": \"terminal\", \"keys\": { \"super+a\": \"\", "
    "\"ctrl+shift+alt+h\": \"layout halves\" } } }\n"
    "} } } }\n";

static void hub_tab(SUPER *super, const char *json) {
  char jerr[128];
  CTUI_JSON *member = ctui_json_parse(json, jerr, sizeof jerr);

  ctui_wm_super_tab_command(super, -1, member);
  ctui_json_free(member);
}

/* the lines the fake ctui-term in zone's dir got, waiting for want */
static char *term_lines(const SUPER *super, const char *zone,
                        const char *want) {
  char path[4096 + 160];
  snprintf(path, sizeof path, "%s/lines", zone_dir(super, zone));
  char *text = NULL;

  for (int i = 0; i < 200; i++) {
    free(text);
    text = read_text(path);

    if (text && want && strstr(text, want)) {
      break;
    }

    sleep_ms(10);
  }

  return text;
}

/* the same zone with a "dial": ctui-term's --blank, from the config being
 * planned -- `check` has no sv->cfg (it crashed on one, session 351), and a
 * reload plans the new config's argv while sv->cfg is still the old one
 * (adding the dial didn't restart the zone) */
static int argv_has(const ARGV *args, const char *prefix) {
  for (int i = 0; i < args->argc; i++) {
    if (strncmp(args->argv[i], prefix, strlen(prefix)) == 0) {
      return 1;
    }
  }

  return 0;
}

static void test_term_dial(void) {
  static const char DIAL[] =
      ", \"dial\": { \"pinned\": [ { \"dir\": \"~\" } ] } }\n";
  char plain[600];
  char dial[600];
  char out[600];
  char err[600];

  snprintf(plain, sizeof plain, "%s/term.json", root);
  snprintf(dial, sizeof dial, "%s/dial.json", root);
  snprintf(out, sizeof out, "%s/check.txt", root);
  snprintf(err, sizeof err, "%s/check.err", root);
  write_text(plain, CONFIG_TERM);
  CTUI_BUF buf = {0};

  ctui_buf_add(&buf, CONFIG_TERM, strlen(CONFIG_TERM) - 2); /* the last "}\n" */
  ctui_buf_add(&buf, DIAL, strlen(DIAL));
  write_text(dial, buf.s);
  free(buf.s);
  int rc = check_into(plain, out, err);
  char *text = read_text(out);

  CTUI_TEST_ASSERT(rc == 0 && text && strstr(text, "ctui-term --listen=") &&
                       !strstr(text, "--blank="),
                   "check: a ctui-term zone without a dial, no --blank (%d)",
                   rc);
  free(text);
  rc = check_into(dial, out, err);
  text = read_text(out);
  CTUI_TEST_ASSERT(rc == 0 && text && strstr(text, "/ctui-dial --key=") &&
                       strstr(text, " --key=super+d dial") &&
                       !strstr(text, "--on-exit"),
                   "check: with a dial, ctui-term's --blank beside our binary, "
                   "super+d, no --on-exit (%d)",
                   rc);
  free(text);

  static SUPER super;
  ctui_wm_super_init_dirs(&super);
  snprintf(super.self_exe, sizeof super.self_exe, "%s/bin/ctui-wm", root);
  char end[256] = "";
  super.cfg = ctui_wm_config_load(plain, end, sizeof end);
  CTUI_WM_CONFIG *next = ctui_wm_config_load(dial, end, sizeof end);
  CHILD *kids = NULL;
  int count =
      super.cfg && next ? ctui_wm_super_plan_children(&super, next, &kids) : 0;
  HOST *hosts = NULL;
  ARGV args = {0};

  if (count == 1) {
    super.host_count = ctui_wm_super_plan_hosts(&super, kids, count, &hosts);
    super.hosts = hosts;
    ctui_wm_super_build_argv(&super, &kids[0], &args);
  }

  CTUI_TEST_ASSERT(
      count == 1 && argv_has(&args, "--blank="),
      "a reload adding the dial: the new argv has --blank while "
      "sv->cfg is still the old config (so the zone restarts; %d, %s)",
      count, args.argc ? args.argv[0] : end);
  free(hosts);
  free(kids);
  ctui_wm_config_free(next);
  ctui_wm_config_free(super.cfg);
}

/* a terminal zone ctui-term draws on ctui-host: its surface asked of the
 * host, ctui-term beside our binary with its link, socket and name; not
 * "the terminal" kitty's code means (launcher, popups, tab menus); the
 * keyboard it reports routing the WM's move-pane to its socket; the
 * config's rules for it */
static void test_term_ctui(void) {
  char path[600];
  snprintf(path, sizeof path, "%s/term.json", root);
  write_text(path, CONFIG_TERM);
  static SUPER super;

  super.config_path = path;
  super.wm_panes_sent = -1;
  ctui_wm_super_init_dirs(&super);
  snprintf(super.self_exe, sizeof super.self_exe, "%s/bin/ctui-wm", root);
  char err[256] = "";

  super.cfg = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(super.cfg != NULL, "a ctui terminal zone loads (%s)", err);
  int count = ctui_wm_super_start_all(&super);
  CHILD *term = child(&super, "cterm");

  CTUI_TEST_ASSERT(count == 1 && super.host_count == 1 && term &&
                       term->host == 0 && super.hosts[0].ctui,
                   "its zone on ctui-host");
  CTUI_TEST_ASSERT(await_running(&super, &term, "cterm") == 0 &&
                       term->pidfd >= 0,
                   "running once the host answers, a pidfd on it");
  char *arg = argv_of(&super, "cterm");
  char want[4300];

  snprintf(want, sizeof want,
           "--listen=%s/T-1.cterm.sock\n--zone=T-1/cterm\n--key=ctrl+shift+t "
           "new-tab\n",
           super.runtime_dir);
  CTUI_TEST_ASSERT(arg && strncmp(arg, want, strlen(want)) == 0 &&
                       strstr(arg, "\n--key=super+g group\n") &&
                       strstr(arg, "\n--key=super+ctrl+9 tab 9\n") &&
                       !strstr(arg, "--key=super+a ") &&
                       strstr(arg, "\n--key=ctrl+shift+alt+h layout halves\n"
                                   "--link=3\n"),
                   "ctui-term: its control socket, its name, the keys (the "
                   "defaults, the zone's; \"\" unbinds), its link (%s)",
                   arg ? arg : "-");
  free(arg);
  char hostdir[4200];
  snprintf(hostdir, sizeof hostdir, "%s/ctui-host", super.state_dir);
  char *rest = NULL;

  for (int i = 0; i < 200; i++) {
    free(rest);
    rest = requests_in(hostdir);

    if (asked(rest, (const char *[]){"surface T-1/cterm|", NULL})) {
      break;
    }

    sleep_ms(10);
  }

  CTUI_TEST_ASSERT(
      asked(rest, (const char *[]){"surface T-1/cterm|", "columns=960px|",
                                   "lines=1080px|", " fd=1", NULL}),
      "its surface asked of the host, its link with it");
  free(rest);
  CTUI_TEST_ASSERT(ctui_wm_super_terminal_zone(&super) == NULL &&
                       ctui_wm_super_popup_in(&super, term) == term,
                   "not kitty's terminal: no launcher tabs, popups on its "
                   "host");

  struct stat file_info;
  for (int i = 0;
       i < 200 && stat(ctui_wm_zone_socket("T-1", "cterm"), &file_info) != 0;
       i++) {
    sleep_ms(10);
  }

  CTUI_TEST_ASSERT(ctui_wm_super_term_keys(&super) == NULL, "no keyboard yet");
  hub_tab(&super, "{\"action\":\"move-pane\",\"dir\":\"left\"}");
  hub_tab(&super, "{\"action\":\"focus\",\"zone\":\"T-1/cterm\","
                  "\"focused\":true}");
  CTUI_TEST_ASSERT(ctui_wm_super_term_keys(&super) == term,
                   "its keyboard heard");
  hub_tab(&super, "{\"action\":\"move-pane\",\"dir\":\"sideways\"}");
  hub_tab(&super, "{\"action\":\"move-pane\",\"dir\":\"top\"}");
  char *line = term_lines(&super, "cterm", "move-pane top");

  CTUI_TEST_ASSERT(line && strcmp(line, "move-pane top\n") == 0,
                   "the WM's move-pane on its socket, only while it has the "
                   "keyboard, a known way only (%s)",
                   line ? line : "-");
  free(line);
  hub_tab(&super, "{\"action\":\"focus\",\"zone\":\"T-1/other\","
                  "\"focused\":false}");
  CTUI_TEST_ASSERT(ctui_wm_super_term_keys(&super) == term,
                   "another zone's focus-out leaves it");
  hub_tab(&super, "{\"action\":\"focus\",\"zone\":\"T-1/cterm\","
                  "\"focused\":false}");
  CTUI_TEST_ASSERT(ctui_wm_super_term_keys(&super) == NULL,
                   "its own clears it");
  /* the window list and Alt+Tab: its tabs' state lists it, a click on a
   * tab goes to its socket by id */
  super.windows_on = 1;
  hub_tab(&super, "{\"action\":\"state\",\"zone\":\"T-1/cterm\","
                  "\"focused\":false,\"tabs\":[{\"tab\":1,\"title\":\"zsh\","
                  "\"active\":false},{\"tab\":2,\"title\":\"vim\","
                  "\"active\":true}]}");
  CTUI_TEST_ASSERT(super.windows.term_zone &&
                       strcmp(super.windows.term_zone, "T-1/cterm") == 0 &&
                       strcmp(super.windows.term_title, "vim") == 0,
                   "its tabs' state: in the window list, titled by its "
                   "active tab");
  ctui_wm_super_terminal_focus(&super, 1, 0, 0);
  line = term_lines(&super, "cterm", "tab-id 1");
  CTUI_TEST_ASSERT(line && strstr(line, "\ntab-id 1\n"),
                   "a click on its tab: tab-id on its socket (%s)",
                   line ? line : "-");
  free(line);
  super.windows_on = 0;
  /* the launcher's shift+Enter: a tab of ctui-term's, by its launch verb */
  CTUI_TEST_ASSERT(ctui_wm_super_terminal_any(&super) == term,
                   "the terminal the launcher aims at");
  ctui_wm_super_launcher_run(&super, "line", "htop -d 5", "tab", "htop -d 5");
  char want_l[600];

  snprintf(want_l, sizeof want_l, "\nlaunch %s\thtop -d 5\n", getenv("HOME"));
  line = term_lines(&super, "cterm", "htop -d 5");
  CTUI_TEST_ASSERT(line && strstr(line, want_l),
                   "shift+Enter: launch HOME<tab>LINE on its socket (%s)",
                   line ? line : "-");
  free(line);
  hub_tab(&super, "{\"action\":\"focus\",\"zone\":\"T-1/cterm\","
                  "\"focused\":true}");
  pid_t was = term->pid;

  kill(term->pid, SIGKILL);
  for (int i = 0; i < 300 && term->pid; i++) {
    struct pollfd pfds[16];
    int piece_count = ctui_wm_super_zones_prepare(&super, pfds, 16);

    if (poll(pfds, (nfds_t)piece_count, 10) > 0) {
      ctui_wm_super_zones_dispatch(&super, pfds, piece_count);
    }

    ctui_wm_super_reap(&super);
  }

  CTUI_TEST_ASSERT(term->pid == 0 && ctui_wm_super_term_keys(&super) == NULL,
                   "gone, its keyboard with it");
  ctui_wm_super_stop_all(&super);
  ctui_wm_super_reap(&super);
  CTUI_TEST_ASSERT(gone(was) && super.child_count == 0, "all stopped");
  ctui_wm_config_free(super.cfg);

  /* one kitty terminal and one ctui-term side by side; never two of a
   * kind, nor kitty options on ctui-term */
  static const char *const cases[][2] = {
      {"\"a\": { \"rect\": { \"edge\": \"top\", \"height\": \"30%\" }, "
       "\"content\": { \"widget\": \"terminal\" } }, \"b\": { \"rect\": { "
       "\"edge\": \"bottom\", \"height\": \"30%\" }, \"renderer\": "
       "\"ctui\", \"content\": { \"widget\": \"terminal\" } }",
       NULL},
      {"\"a\": { \"rect\": { \"edge\": \"top\", \"height\": \"30%\" }, "
       "\"content\": { \"widget\": \"terminal\" } }, \"b\": { \"rect\": { "
       "\"edge\": \"bottom\", \"height\": \"30%\" }, \"content\": { "
       "\"widget\": \"terminal\" } }",
       "only one \"terminal\" zone is"},
      {"\"a\": { \"rect\": { \"edge\": \"top\", \"height\": \"30%\" }, "
       "\"renderer\": \"ctui\", \"content\": { \"widget\": \"terminal\" } "
       "}, \"b\": { \"rect\": { \"edge\": \"bottom\", \"height\": "
       "\"30%\" }, \"renderer\": \"ctui\", \"content\": { \"widget\": "
       "\"terminal\" } }",
       "with \"renderer\": \"ctui\" is"},
      {"\"a\": { \"rect\": { \"edge\": \"top\", \"height\": \"30%\" }, "
       "\"renderer\": \"ctui\", \"kitty\": { \"font_size\": 9 }, "
       "\"content\": { \"widget\": \"terminal\" } }",
       "no kitty to take"},
  };
  for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf, "{ \"screens\": { \"T-1\": { \"zones\": { %s } } } }",
                    cases[i][0]);
    write_text(path, buf.s);
    free(buf.s);
    char end[512] = "";
    CTUI_WM_CONFIG *config = ctui_wm_config_load(path, end, sizeof end);

    if (!cases[i][1]) {
      int kinds = config &&
                  ctui_wm_zone_kitty_terminal(&config->screens[0].zones[0]) &&
                  config->screens[0].zones[1].terminal &&
                  config->screens[0].zones[1].ctui &&
                  !ctui_wm_zone_kitty_terminal(&config->screens[0].zones[1]);
      CTUI_TEST_ASSERT(kinds, "a kitty terminal beside a ctui-term (%s)", end);
    }

    else {
      CTUI_TEST_ASSERT(!config && strstr(end, cases[i][1]), "refused: %s (%s)",
                       cases[i][1], end);
    }

    ctui_wm_config_free(config);
  }
}

/* a re-exec: the new image takes over every zone the config describes
 * the same way, stops what it dropped */
static void test_handoff(SUPER *super) {
  CTUI_BUF buf = {0};
  ctui_wm_super_handoff_write(super, &buf);
  char err[256] = "";
  CTUI_JSON *handoff = ctui_json_parse(buf.s, err, sizeof err);
  CTUI_TEST_ASSERT(handoff != NULL, "the handoff is JSON (%s)", err);
  const CTUI_JSON *zones = ctui_json_get(handoff, "zones");
  /* clock was left down: not handed over */
  CTUI_TEST_ASSERT(zones && zones->count == 4 &&
                       ctui_json_get(handoff, "hosts")->count == 1,
                   "the 4 running zones and the shared kitty");
  int fds[8];
  int nfds = 0;

  ctui_wm_super_handoff_fds(super, fds, 8, &nfds);
  CTUI_TEST_ASSERT(nfds == 1 && fds[0] == child(super, "panel")->pidfd,
                   "the shared zone's pidfd goes along");

  pid_t panel = child(super, "panel")->pid;
  pid_t term = child(super, "term")->pid;
  pid_t other = child(super, "other")->pid;
  pid_t fresh = child(super, "fresh")->pid;
  pid_t host = super->hosts[0].pid;
  /* the new image's config: fresh's content changed */
  CTUI_BUF config_buf = {0};
  ctui_buf_printf(&config_buf, "%s", CONFIG_B);
  char *at = strstr(config_buf.s, "\"fresh\"");
  char *w = at ? strstr(at, "\"clock\" }") : NULL;

  if (w) {
    memcpy(w, "\"date\"  ", 8);
  }

  write_text(cfg_path, config_buf.s);
  free(config_buf.s);

  static SUPER sv2;
  sv2.config_path = cfg_path;
  ctui_wm_super_init_dirs(&sv2);
  sv2.cfg = ctui_wm_config_load(cfg_path, err, sizeof err);
  CTUI_TEST_ASSERT(sv2.cfg != NULL, "the edited config loads (%s)", err);
  int total = ctui_wm_super_adopt_all(&sv2, handoff);

  CTUI_TEST_ASSERT(total == 5, "the new image plans 5 zones");
  CTUI_TEST_ASSERT(
      child(&sv2, "term")->pid == term && child(&sv2, "other")->pid == other &&
          sv2.hosts[0].pid == host && child(&sv2, "panel")->pid == panel &&
          child(&sv2, "panel")->pidfd >= 0,
      "the unchanged zones and the shared kitty taken over");
  CTUI_TEST_ASSERT(child(&sv2, "fresh")->pid > 0 &&
                       child(&sv2, "fresh")->pid != fresh && gone(fresh),
                   "the changed one stopped and started anew");
  CTUI_TEST_ASSERT(child(&sv2, "clock")->pid > 0,
                   "the one left down starts (a re-exec is a fix too)");
  ctui_json_free(handoff);
  free(buf.s);

  /* the old image's records are the new one's now */
  for (int i = 0; i < super->child_count; i++) {
    super->children[i].pid = 0;
  }

  super->hosts[0].pid = 0;
  ctui_wm_super_stop_all(super);
  ctui_wm_config_free(super->cfg);
  super->cfg = NULL;

  pid_t all[8];
  int arg_count = 0;

  for (int i = 0; i < sv2.child_count; i++) {
    if (sv2.children[i].pid > 0) {
      all[arg_count++] = sv2.children[i].pid;
    }
  }

  all[arg_count++] = sv2.hosts[0].pid;
  ctui_wm_super_stop_all(&sv2);
  int ok = 1;

  for (int i = 0; i < arg_count; i++) {
    ok = ok && gone(all[i]);
  }

  CTUI_TEST_ASSERT(ok && sv2.child_count == 0 && sv2.host_count == 0,
                   "stop_all: every process gone (%d)", arg_count);
  ctui_wm_config_free(sv2.cfg);
}

int main(int argc, char **argv) {
  if (argc > 1 && strcmp(argv[1], "fake-kitty") == 0) {
    return kitty_fake_main(argc - 2, argv + 2);
  }

  if (argc > 1 && strcmp(argv[1], "fake-host") == 0) {
    return host_fake_main(argc - 2, argv + 2);
  }

  if (argc > 1 && strcmp(argv[1], "fake-term") == 0) {
    return term_fake_main(argc - 2, argv + 2);
  }

  ctui_log_init(E_ALL);
  if (!mkdtemp(root)) {
    perror("mkdtemp");
    return 1;
  }

  /* never the live supervisor's sockets */
  char path[512];
  snprintf(path, sizeof path, "%s/run", root);
  mkdir(path, 0700);
  setenv("XDG_RUNTIME_DIR", path, 1);
  snprintf(path, sizeof path, "%s/state", root);
  setenv("XDG_STATE_HOME", path, 1);
  setenv("HOME", root, 1);
  unsetenv("WAYLAND_DISPLAY");
  unsetenv("GOGC");
  unsetenv("GOMAXPROCS");
  char bin[300];

  snprintf(bin, sizeof bin, "%s/bin", root);
  mkdir(bin, 0700);
  snprintf(path, sizeof path, "%s/kitten", bin);
  write_text(path, "#!/bin/sh\n"
                   "printf '%s\\n' \"$@\" > argv\n"
                   "env > env\n"
                   "echo $$ >> starts\n"
                   "[ -e crash ] && exit 3\n"
                   "exec \"$CTUI_WM_TEST_SELF\" fake-kitty \"$@\"\n");
  chmod(path, 0755);
  /* ctui-host and a ctui zone, beside test_ctui()'s "binary" */
  snprintf(path, sizeof path, "%s/ctui-host", bin);
  write_text(path, "#!/bin/sh\n"
                   "printf '%s\\n' \"$@\" > argv\n"
                   "exec \"$CTUI_WM_TEST_SELF\" fake-host \"$@\"\n");
  chmod(path, 0755);
  snprintf(path, sizeof path, "%s/ctui-term", bin);
  write_text(path, "#!/bin/sh\n"
                   "printf '%s\\n' \"$@\" > argv\n"
                   "exec \"$CTUI_WM_TEST_SELF\" fake-term \"$@\"\n");
  chmod(path, 0755);
  snprintf(path, sizeof path, "%s/ctui-wm", bin);
  write_text(path, "#!/bin/sh\n"
                   "printf '%s\\n' \"$@\" > argv\n"
                   "env > env\n"
                   "echo $$ >> starts\n"
                   "exec sleep 1000\n");
  chmod(path, 0755);
  char self[4096];
  ssize_t got = readlink("/proc/self/exe", self, sizeof self - 1);

  self[got > 0 ? got : 0] = '\0';
  setenv("CTUI_WM_TEST_SELF", self, 1);
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "%s:%s", bin, getenv("PATH") ? getenv("PATH") : "");
  setenv("PATH", buf.s, 1);
  free(buf.s);
  snprintf(cfg_path, sizeof cfg_path, "%s/config.json", root);
  write_text(cfg_path, CONFIG_A);

  test_check();
  static SUPER super;

  super.config_path = cfg_path;
  ctui_wm_super_init_dirs(&super);
  test_start(&super);
  test_reload(&super);
  test_shared(&super);
  test_focus(&super);
  test_tab(&super);
  test_tabmenu(&super);
  test_layout(&super);
  test_crashes(&super);
  test_host_exit(&super);
  test_handoff(&super);
  test_ctui();
  test_term_ctui();
  test_term_dial();

  if (getenv("CTUI_WM_TEST_KEEP")) {
    return ctui_test_summary();
  }

  char cmd[400];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
  CTUI_TEST_ASSERT(system(cmd) == 0, "scratch dir removed");

  return ctui_test_summary();
}
