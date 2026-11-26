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
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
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
static const char *zone_dir(const SUPER *sv, const char *zone) {
  static char path[4096 + 128];
  snprintf(path, sizeof path, "%s/T-1.%s", sv->state_dir, zone);
  return path;
}

/* how many times the fake kitten started in a zone's dir */
static int starts(const SUPER *sv, const char *zone) {
  char path[4096 + 160];
  snprintf(path, sizeof path, "%s/starts", zone_dir(sv, zone));
  char *t = read_text(path);
  int n = 0;
  for (const char *p = t; p && *p; p++) {
    n += *p == '\n';
  }
  free(t);
  return n;
}

/* the argv the fake kitten got last in a zone's dir, a line each */
static char *argv_of(const SUPER *sv, const char *zone) {
  char path[4096 + 160];
  snprintf(path, sizeof path, "%s/argv", zone_dir(sv, zone));
  /* written right after the fork: give it a moment */
  for (int i = 0; i < 200; i++) {
    char *t = read_text(path);
    if (t && *t) {
      return t;
    }
    free(t);
    sleep_ms(10);
  }
  return NULL;
}

/* waits until the fake kitten started n times in zone's dir: a kitten
 * stopped before it got that far would leave nothing written. 0, or -1
 * after 2 s */
static int await_starts(const SUPER *sv, const char *zone, int n) {
  for (int i = 0; i < 200; i++) {
    if (starts(sv, zone) >= n) {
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
  char *t = read_text(path);
  return t ? t : strdup("");
}

/* a request line in text holding every one of the strings (NULL-ended) */
static int asked(const char *text, const char *const *want) {
  for (const char *l = text; l && *l;) {
    const char *nl = strchr(l, '\n');
    size_t len = nl ? (size_t)(nl - l) : strlen(l);
    int all = 1;
    for (int i = 0; all && want[i]; i++) {
      const char *hit = strstr(l, want[i]);
      all = hit && hit < l + len;
    }
    if (all) {
      return 1;
    }
    l = nl ? nl + 1 : NULL;
  }
  return 0;
}

/* the ticks the main loop would give until zone runs; 0, or -1 after 3 s */
static int await_running(SUPER *sv, CHILD **c, const char *zone) {
  for (int i = 0; i < 300; i++) {
    *c = NULL;
    for (int k = 0; k < sv->child_count; k++) {
      if (strcmp(sv->children[k].zone, zone) == 0) {
        *c = &sv->children[k];
      }
    }
    if (*c && (*c)->pid > 0) {
      return 0;
    }
    ctui_wm_super_zones_tick(sv, ctui_wm_super_now_ms() + 2000);
    sleep_ms(10);
  }
  return -1;
}

static CHILD *child(SUPER *sv, const char *zone) {
  for (int i = 0; i < sv->child_count; i++) {
    if (strcmp(sv->children[i].zone, zone) == 0) {
      return &sv->children[i];
    }
  }
  return NULL;
}

/* reaps until c (or h) is seen exited; 0, or -1 after 5 s */
static int await_exit(SUPER *sv, const pid_t *pid) {
  for (int i = 0; i < 500; i++) {
    ctui_wm_super_reap(sv);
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
static void pump(SUPER *sv) {
  for (int round = 0; round < 5; round++) {
    struct pollfd pfds[CTUI_WM_HUB_MAX_CLIENTS + 1];
    int n = ctui_wm_hub_prepare(sv->hub, pfds, CTUI_WM_HUB_MAX_CLIENTS + 1);
    if (poll(pfds, (nfds_t)n, 20) > 0) {
      ctui_wm_hub_dispatch(sv->hub, pfds, n);
    }
  }
}

/* a client of sv's hub that said hello as role ("" = none); -1 if it
 * can't connect */
static int hub_client(SUPER *sv, const char *role) {
  struct sockaddr_un sa = {.sun_family = AF_UNIX};
  snprintf(sa.sun_path, sizeof sa.sun_path, "%s", ctui_wm_hub_socket());
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0 || connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
    if (fd >= 0) {
      close(fd);
    }
    return -1;
  }
  fcntl(fd, F_SETFL, O_NONBLOCK);
  if (*role) {
    char hello[160];
    int n = snprintf(hello, sizeof hello, "{\"hello\":\"%s\"}\n", role);
    (void)!write(fd, hello, (size_t)n);
  }
  pump(sv);
  return fd;
}

/* a line to the hub, as the client fd */
static void hub_say(SUPER *sv, int fd, const char *line) {
  (void)!write(fd, line, strlen(line));
  (void)!write(fd, "\n", 1);
  pump(sv);
}

/* everything the hub sent fd so far (malloc'd, "" for nothing) */
static char *hub_heard(int fd) {
  CTUI_BUF b = {0};
  char chunk[4096];
  ssize_t n;
  while ((n = read(fd, chunk, sizeof chunk)) > 0) {
    ctui_buf_add(&b, chunk, (size_t)n);
  }
  return b.s ? b.s : strdup("");
}

/* in the last {"menu":...} line of text: the menu's gen, and the id of
 * the item labelled label (submenus too), 0 if none */
static int menu_item(const char *text, const char *label, unsigned *gen) {
  const char *line = NULL;
  for (const char *p = text; (p = strstr(p, "{\"menu\":")) != NULL; p++) {
    line = p;
  }
  if (!line) {
    return 0;
  }
  const char *nl = strchr(line, '\n');
  char *one = strndup(line, nl ? (size_t)(nl - line) : strlen(line));
  char err[128];
  CTUI_JSON *doc = ctui_json_parse(one, err, sizeof err);
  free(one);
  const CTUI_JSON *m = ctui_json_get(doc, "menu");
  *gen = ctui_json_uint(ctui_json_get(m, "gen"), 0);
  /* depth-first over the items, a stack of lists */
  const CTUI_JSON *stack[8] = {ctui_json_get(m, "items")};
  int at[8] = {0}, depth = 1, id = 0;
  while (depth > 0 && !id) {
    const CTUI_JSON *list = stack[depth - 1];
    if (!list || at[depth - 1] >= list->count) {
      depth--;
      continue;
    }
    const CTUI_JSON *it = &list->items[at[depth - 1]++];
    if (strcmp(ctui_json_str(ctui_json_get(it, "label"), ""), label) == 0) {
      id = ctui_json_int(ctui_json_get(it, "id"), 0);
    } else if (ctui_json_get(it, "items") && depth < 8) {
      stack[depth] = ctui_json_get(it, "items");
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
  int o = dup(1), e = dup(2);
  int fo = open(out, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  int fe = open(err, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  int rc = -2;
  if (o >= 0 && e >= 0 && fo >= 0 && fe >= 0) {
    dup2(fo, 1);
    dup2(fe, 2);
    rc = ctui_wm_super_check(path);
    fflush(stdout);
    fflush(stderr);
    dup2(o, 1);
    dup2(e, 2);
  }
  int fds[] = {o, e, fo, fe};
  for (int i = 0; i < 4; i++) {
    if (fds[i] >= 0) {
      close(fds[i]);
    }
  }
  return rc;
}

/* `ctui-wm check`: the report on stdout, what's wrong on stderr */
static void test_check(void) {
  char out[300], err[300];
  snprintf(out, sizeof out, "%s/check.txt", root);
  snprintf(err, sizeof err, "%s/check.err", root);
  int rc = check_into(cfg_path, out, err);
  char *t = read_text(out);
  CTUI_TEST_ASSERT(rc == 0 && t && strstr(t, "config OK"),
                   "check: the config is OK (%d)", rc);
  CTUI_TEST_ASSERT(t && strstr(t, "T-1/term: 960x1080 @ 0,0") &&
                       strstr(t, "T-1/clock: 480x540 @ 960,0"),
                   "check: each zone's rect, in px of the configured size");
  CTUI_TEST_ASSERT(t && strstr(t, "kitten panel --app-id=") &&
                       strstr(t, "T-1.term.sock"),
                   "check: a zone of its own's kitten command line");
  CTUI_TEST_ASSERT(t && strstr(t, "in shared kitty 1: kitten @ --to=unix:") &&
                       strstr(t, "\nshared kitty 1:\n  kitten panel "
                                 "--start-as-hidden"),
                   "check: the shared zone's kitty and its command line");
  free(t);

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
  t = read_text(err);
  CTUI_TEST_ASSERT(rc == 1 && t && strstr(t, "T-1/t: too many or too long"),
                   "check: a command line that doesn't fit is an error");
  free(t);
}

/* everything from the config: a kitten each for the zones of their own
 * and the shared kitty; its zone waits for it to answer */
static void test_start(SUPER *sv) {
  char err[256] = "";
  sv->cfg = ctui_wm_config_load(cfg_path, err, sizeof err);
  CTUI_TEST_ASSERT(sv->cfg != NULL, "config A loads (%s)", err);
  int n = ctui_wm_super_start_all(sv);
  CTUI_TEST_ASSERT(n == 5 && sv->host_count == 1, "5 zones, 1 shared kitty");
  CHILD *term = child(sv, "term"), *panel = child(sv, "panel");
  CTUI_TEST_ASSERT(term && term->pid > 0 && term->host < 0 &&
                       child(sv, "clock")->pid > 0 &&
                       child(sv, "doomed")->pid > 0,
                   "the zones of their own are running");
  /* (its kitty answers only a moment after starting: in a slow run, under
   * valgrind, it may already) */
  CTUI_TEST_ASSERT(sv->hosts[0].pid > 0 && panel && panel->host == 0 &&
                       (panel->pid > 0 || panel->respawn_at_ms > 0),
                   "the shared zone waits for its kitty to answer");

  CTUI_TEST_ASSERT(await_starts(sv, "term", 1) == 0 &&
                       await_starts(sv, "clock", 1) == 0 &&
                       await_starts(sv, "other", 1) == 0 &&
                       await_starts(sv, "doomed", 1) == 0,
                   "each kitten ran");
  char *a = argv_of(sv, "term");
  char sock[4096 + 64];
  snprintf(sock, sizeof sock, "--listen-on=unix:%s/T-1.term.sock",
           sv->runtime_dir);
  CTUI_TEST_ASSERT(
      a && strncmp(a, "panel\n-o\nenv=GOGC\n-o\nenv=GOMAXPROCS\n", 34) == 0,
      "kitten panel, its shells without the Go settings");
  CTUI_TEST_ASSERT(a && strstr(a, sock) && strstr(a, "\nT-1/term\n") &&
                       strstr(a, "\n--box=960x1080@1\n") &&
                       strstr(a, "\nzone\n"),
                   "its socket, the zone command with its box");
  CTUI_TEST_ASSERT(
      a && strstr(a, "\nmap=ctrl+shift+t launch --type=background "),
      "a terminal zone gets the default keys");
  free(a);
  char env[4096 + 160];
  snprintf(env, sizeof env, "%s/env", zone_dir(sv, "term"));
  char *t = read_text(env);
  /* (not printed: the environment is the test runner's) */
  CTUI_TEST_ASSERT(t && strstr(t, "GOGC=20") && strstr(t, "GOMAXPROCS=1"),
                   "kitty itself gets the Go settings");
  free(t);

  /* a zone to focus later is a timer */
  CTUI_TEST_ASSERT(await_running(sv, &panel, "panel") == 0,
                   "the shared zone runs once its kitty answers");
  ctui_wm_super_zone_focus_later(sv, "T-1/clock", 700);
  long next = ctui_wm_super_zones_next_ms(sv, ctui_wm_super_now_ms());
  CTUI_TEST_ASSERT(next > 0 && next <= 700, "the focus is due (%ld ms)", next);
  child(sv, "clock")->focus_at_ms = 0;
  CTUI_TEST_ASSERT(ctui_wm_super_zones_next_ms(sv, ctui_wm_super_now_ms()) ==
                       -1,
                   "then nothing");
  /* the zone finder sees only running ones */
  pid_t was = term->pid;
  term->pid = 0;
  CTUI_TEST_ASSERT(ctui_wm_super_find_child(sv, "T-1", "clock") ==
                           child(sv, "clock") &&
                       ctui_wm_super_find_child(sv, "T-1", "term") == NULL &&
                       ctui_wm_super_find_child(sv, "T-1", "nope") == NULL,
                   "find_child: running zones only");
  term->pid = was;
}

/* the shared zone: launched in its kitty once that answers, an os-panel
 * whose process is kitty's child, watched by pidfd and respawned when it
 * dies */
static void test_shared(SUPER *sv) {
  CHILD *p = NULL;
  CTUI_TEST_ASSERT(await_running(sv, &p, "panel") == 0 && p->pidfd >= 0,
                   "the shared zone runs in its kitty, a pidfd on it");
  char *r = requests_in(sv->state_dir);
  CTUI_TEST_ASSERT(
      asked(r, (const char *[]){"\"cmd\":\"launch\"", "\"type\":\"os-panel\"",
                                "\"output-name=T-1\"", "\"edge=top\"",
                                "\"lines=30px\"", "\"ctui_wm_zone=T-1/panel\"",
                                "\"T-1/panel\"]", NULL}),
      "launched as an os-panel on its edge, the zone command in "
      "it");
  free(r);
  pid_t was = p->pid;
  kill(p->pid, SIGKILL);
  for (int i = 0; i < 300 && p->pid; i++) {
    struct pollfd pfds[16];
    int n = ctui_wm_super_zones_prepare(sv, pfds, 16);
    if (poll(pfds, (nfds_t)n, 10) > 0) {
      ctui_wm_super_zones_dispatch(sv, pfds, n);
    }
  }
  CTUI_TEST_ASSERT(p->pid == 0 && p->pidfd == -1 && p->crashes == 1 &&
                       p->respawn_at_ms > 0,
                   "its death heard through the pidfd: a crash, respawning");
  ctui_wm_super_zones_tick(sv, p->respawn_at_ms);
  CTUI_TEST_ASSERT(p->pid > 0 && p->pid != was, "back in its kitty");
}

/* giving a zone the keyboard: exclusive for a moment, then back to on
 * demand (a layer surface gets it no other way) */
static void test_focus(SUPER *sv) {
  ctui_wm_super_zone_focus_later(sv, "T-1/term", 0);
  CHILD *t = child(sv, "term");
  ctui_wm_super_zones_tick(sv, ctui_wm_super_now_ms());
  char *r = requests_in(zone_dir(sv, "term"));
  CTUI_TEST_ASSERT(
      t->focus_at_ms == 0 && t->unflip_at_ms > 0 &&
          asked(r, (const char *[]){"resize-os-window", "\"layer=top\"",
                                    "\"focus-policy=exclusive\"",
                                    "\"incremental\":true", NULL}),
      "focus: an exclusive top surface for now");
  free(r);
  long next = ctui_wm_super_zones_next_ms(sv, ctui_wm_super_now_ms());
  CTUI_TEST_ASSERT(next >= 0 && next <= CTUI_WM_SUPER_UNFLIP_MS,
                   "the way back is the next timer (%ld ms)", next);
  ctui_wm_super_zones_tick(sv, t->unflip_at_ms);
  r = requests_in(zone_dir(sv, "term"));
  CTUI_TEST_ASSERT(
      t->unflip_at_ms == 0 &&
          asked(r, (const char *[]){"resize-os-window", "\"layer=bottom\"",
                                    "\"focus-policy=on-demand\"", NULL}),
      "then back to its layer, on demand");
  free(r);
}

/* a built-in app's {"cmd":"app","action":"tab"}: a tab in the terminal
 * zone, its own strip first, the command quoted for the shell */
static void test_tab(SUPER *sv) {
  char err[128] = "";
  CTUI_JSON *msg =
      ctui_json_parse("{\"cmd\":\"app\",\"action\":\"tab\",\"cwd\":\"/tmp\","
                      "\"argv\":[\"less\",\"it's\"]}",
                      err, sizeof err);
  ctui_wm_super_app_command(sv, -1, msg);
  ctui_json_free(msg);
  char *r = requests_in(zone_dir(sv, "term"));
  CTUI_TEST_ASSERT(
      asked(r,
            (const char *[]){"\"cmd\":\"launch\"", "\"type\":\"tab\"",
                             "\"args\":[\"/bin/ctui-wm\",\"zone\",\"strip\"]",
                             NULL}),
      "a new tab: its strip first");
  CTUI_TEST_ASSERT(
      asked(r,
            (const char *[]){"\"type\":\"tab\"", "\"CTUI_WM_SHELL_CWD=/tmp\"",
                             "\"CTUI_WM_SHELL_CMD='less' 'it'\\\\''s'\"",
                             NULL}),
      "which starts the command in its cwd, quoted for the shell");
  free(r);
  /* not an absolute cwd: refused */
  msg = ctui_json_parse("{\"cmd\":\"app\",\"action\":\"tab\",\"cwd\":"
                        "\"tmp\",\"argv\":[\"ls\"]}",
                        err, sizeof err);
  int before = 0;
  r = requests_in(zone_dir(sv, "term"));
  for (const char *c = r; *c; c++) {
    before += *c == '\n';
  }
  free(r);
  ctui_wm_super_app_command(sv, -1, msg);
  ctui_json_free(msg);
  r = requests_in(zone_dir(sv, "term"));
  int after = 0;
  for (const char *c = r; *c; c++) {
    after += *c == '\n';
  }
  free(r);
  CTUI_TEST_ASSERT(after == before, "a relative cwd: nothing asked");
}

/* edited: unchanged ones keep running, a moved one is moved (kitty not
 * answering is only logged), a changed one restarts, a dropped one
 * stops, a new one starts; a broken file changes nothing */
static void test_reload(SUPER *sv) {
  pid_t term = child(sv, "term")->pid, clock = child(sv, "clock")->pid,
        other = child(sv, "other")->pid, doomed = child(sv, "doomed")->pid,
        host = sv->hosts[0].pid;

  write_text(cfg_path, "{ \"screens\": ");
  ctui_wm_super_reload(sv);
  CTUI_TEST_ASSERT(sv->child_count == 5 && child(sv, "term")->pid == term &&
                       child(sv, "doomed")->pid == doomed,
                   "a config that doesn't parse: everything as it was");

  write_text(cfg_path, CONFIG_B);
  ctui_wm_super_reload(sv);
  CTUI_TEST_ASSERT(sv->child_count == 5, "5 zones again");
  CTUI_TEST_ASSERT(child(sv, "term")->pid == term,
                   "an unchanged zone keeps running (its shells live on)");
  CTUI_TEST_ASSERT(child(sv, "clock")->pid == clock &&
                       child(sv, "clock")->rect.y == 54 &&
                       child(sv, "clock")->rect.w == 576,
                   "a moved and resized one too, in its new rect");
  char *r = requests_in(zone_dir(sv, "clock"));
  CTUI_TEST_ASSERT(
      asked(r, (const char *[]){"resize-os-window", "\"margin-top=54\"",
                                "\"columns=576px\"", "\"all\":true", NULL}),
      "moved by kitty, all its panel settings anew");
  CTUI_TEST_ASSERT(asked(r, (const char *[]){"\"cmd\":\"signal-child\"",
                                             "\"SIGWINCH\"", NULL}),
                   "then nudged, so it reads its new box");
  free(r);
  r = read_text(ctui_wm_zone_box_path("T-1", "clock"));
  CTUI_TEST_ASSERT(r && strcmp(r, "576x540@1\n") == 0,
                   "its box written where it reads it (%s)", r ? r : "");
  free(r);
  r = requests_in(zone_dir(sv, "term"));
  CTUI_TEST_ASSERT(!strstr(r, "signal-child"),
                   "a terminal zone (no bar to redraw) isn't nudged");
  free(r);
  CTUI_TEST_ASSERT(child(sv, "other")->pid > 0 &&
                       child(sv, "other")->pid != other && gone(other),
                   "a changed one restarts");
  CTUI_TEST_ASSERT(child(sv, "doomed") == NULL && gone(doomed),
                   "a dropped one stops");
  CTUI_TEST_ASSERT(child(sv, "fresh") && child(sv, "fresh")->pid > 0,
                   "a new one starts");
  CTUI_TEST_ASSERT(sv->hosts[0].pid == host,
                   "the shared kitty with the same options stays");
  await_starts(sv, "other", 2);
  CTUI_TEST_ASSERT(starts(sv, "term") == 1 && starts(sv, "other") == 2,
                   "kitten starts: term once, other twice (%d, %d)",
                   starts(sv, "term"), starts(sv, "other"));
}

/* the terminal zone's tab menu (a right click on its strip): opened over
 * the hub, its popup launched in the shared kitty under the click, its
 * items to the popup, a click run against the zone's kitty */
static void test_tabmenu(SUPER *sv) {
  sv->hub = ctui_wm_hub_open(ctui_wm_hub_socket(), ctui_wm_super_on_hub, sv);
  int ctl = hub_client(sv, "");
  hub_say(sv, ctl,
          "{\"cmd\":\"tab\",\"action\":\"menu\",\"zone\":\"T-1/term\","
          "\"tab\":1,\"col\":2,\"row\":0,\"cols\":80,\"rows\":1,"
          "\"xpixel\":960,\"ypixel\":20}");
  CTUI_TEST_ASSERT(sv->menu.open && strcmp(sv->menu.key, "tab:T-1/term") == 0,
                   "the tab menu is open");
  /* the main loop's turn: no popup showing it yet */
  ctui_wm_super_menu_check(sv);
  char *r = requests_in(sv->state_dir);
  CTUI_TEST_ASSERT(
      asked(r, (const char *[]){"\"cmd\":\"launch\"", "\"menu\",\"-c\"",
                                "\"layer=overlay\"", "\"output-name=T-1\"",
                                "\"margin-left=24\"", "\"margin-top=20\"",
                                "\"tooltip\"", NULL}),
      "its popup: in the shared kitty, right under the clicked cell");
  free(r);

  /* the popup says hello: the items */
  int pop = hub_client(sv, "menu");
  char *t = hub_heard(pop);
  unsigned gen = 0;
  int new_tab = menu_item(t, "New tab", &gen);
  int quarters = menu_item(t, "Quarters", &gen);
  CTUI_TEST_ASSERT(new_tab > 0 && quarters > 0 && gen == sv->menu.gen &&
                       menu_item(t, "Close tab", &gen) > 0,
                   "the popup gets the items, Arrange's too");
  free(t);

  /* a click from an older menu is dropped; this one's runs */
  char line[160];
  snprintf(line, sizeof line,
           "{\"cmd\":\"menu\",\"action\":\"click\",\"gen\":%u,\"id\":%d}",
           gen + 7, new_tab);
  hub_say(sv, pop, line);
  r = requests_in(zone_dir(sv, "term"));
  int before = 0;
  for (const char *c = r; *c; c++) {
    before += *c == '\n';
  }
  free(r);
  snprintf(line, sizeof line,
           "{\"cmd\":\"menu\",\"action\":\"click\",\"gen\":%u,\"id\":%d}", gen,
           new_tab);
  hub_say(sv, pop, line);
  r = requests_in(zone_dir(sv, "term"));
  int after = 0;
  for (const char *c = r; *c; c++) {
    after += *c == '\n';
  }
  CTUI_TEST_ASSERT(after > before &&
                       asked(r, (const char *[]){"\"type\":\"tab\"", NULL}),
                   "New tab: a tab launched in the zone's kitty");
  free(r);
  CTUI_TEST_ASSERT(child(sv, "term")->focus_at_ms > 0,
                   "and the zone gets the keyboard back after");
  child(sv, "term")->focus_at_ms = 0;

  CTUI_TEST_ASSERT(!sv->menu.open, "a click closes the menu");

  /* not a terminal zone: no menu */
  hub_say(sv, ctl,
          "{\"cmd\":\"tab\",\"action\":\"menu\",\"zone\":\"T-1/clock\","
          "\"tab\":1,\"col\":0,\"cols\":10,\"rows\":1}");
  CTUI_TEST_ASSERT(!sv->menu.open, "a widget zone has no tab menu");
  close(pop);
  pump(sv);

  /* the Arrange menu a key opens: centred, a quarter down the screen */
  char sock[4096 + 64];
  snprintf(sock, sizeof sock,
           "{\"cmd\":\"tab\",\"action\":\"arrange-menu\",\"socket\":\"%s\"}",
           ctui_wm_zone_socket("T-1", "term"));
  hub_say(sv, ctl, sock);
  CTUI_TEST_ASSERT(sv->menu.open &&
                       strcmp(sv->menu.key, "arrange:T-1/term") == 0,
                   "arrange-menu: open");
  ctui_wm_super_menu_check(sv);
  r = requests_in(sv->state_dir);
  CTUI_TEST_ASSERT(
      asked(r,
            (const char *[]){"\"menu\",\"-c\"", "\"margin-left=806\"",
                             "\"margin-top=270\"", "\"columns=307px\"", NULL}),
      "centred, a sixth of the screen wide, a quarter down");
  free(r);

  /* closed by its popup with a key: the keyboard back to the zone, and
   * the same key right after doesn't open it again */
  pop = hub_client(sv, "menu");
  snprintf(line, sizeof line,
           "{\"cmd\":\"menu\",\"action\":\"close\",\"gen\":%u,"
           "\"key\":true}",
           sv->menu.gen);
  hub_say(sv, pop, line);
  CTUI_TEST_ASSERT(!sv->menu.open && child(sv, "term")->focus_at_ms > 0,
                   "closed with a key: the zone's keyboard back");
  child(sv, "term")->focus_at_ms = 0;
  hub_say(sv, ctl, sock);
  CTUI_TEST_ASSERT(!sv->menu.open,
                   "the key again right after: not reopened (that press "
                   "closed it)");
  close(pop);

  close(ctl);
  pump(sv);
  ctui_wm_hub_close(sv->hub);
  sv->hub = NULL;
}

/* the layout editor (`ctui-wm layout`): its overlay started once, the
 * running layout to it, a drag applied (a reload moving the zone), saved
 * into the file through its symlink, or reverted */
static void test_layout(SUPER *sv) {
  char hub_path[4096];
  snprintf(hub_path, sizeof hub_path, "%s", ctui_wm_hub_socket());
  sv->hub = ctui_wm_hub_open(hub_path, ctui_wm_super_on_hub, sv);
  CTUI_TEST_ASSERT(sv->hub != NULL, "the hub opens");
  int ctl = hub_client(sv, "");
  hub_say(sv, ctl, "{\"cmd\":\"layout\",\"action\":\"edit\"}");
  hub_say(sv, ctl, "{\"cmd\":\"layout\",\"action\":\"toggle\"}");
  char dir[4096 + 16];
  snprintf(dir, sizeof dir, "%s/layout", sv->state_dir);
  char path[4096 + 64];
  snprintf(path, sizeof path, "%s/argv", dir);
  char *a = NULL;
  for (int i = 0; i < 200 && !a; i++) {
    a = read_text(path);
    if (a && !*a) {
      free(a);
      a = NULL;
    }
    sleep_ms(10);
  }
  CTUI_TEST_ASSERT(a && strstr(a, "\nlayout-editor\n") &&
                       strstr(a, "\n--output-name=T-1\n") &&
                       strstr(a, "\n--columns=1920px\n"),
                   "edit: an editor over the screen");
  free(a);
  snprintf(path, sizeof path, "%s/starts", dir);
  char *st = read_text(path);
  CTUI_TEST_ASSERT(st && strchr(st, '\n') == strrchr(st, '\n'),
                   "a toggle while it starts doesn't start another");
  pid_t editor = st ? (pid_t)atoi(st) : 0;
  free(st);

  /* the editor says hello: the running layout */
  int ed = hub_client(sv, "layout:T-1");
  char *t = hub_heard(ed);
  CTUI_TEST_ASSERT(strstr(t, "\"screen\":\"T-1\",\"w\":1920,\"h\":1080") &&
                       strstr(t, "\"unsaved\":false") &&
                       strstr(t, "{\"name\":\"clock\",\"edge\":\"none\","
                                 "\"x\":960,\"y\":54,\"w\":576,\"h\":540}"),
                   "hello: the running layout, in px");
  free(t);

  /* a drag: clock down a bit; a zone that isn't there is left out */
  pid_t clock = child(sv, "clock")->pid;
  hub_say(sv, ed,
          "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":\"T-1\","
          "\"zones\":[{\"name\":\"clock\",\"x\":960,\"y\":108,"
          "\"w\":480,\"h\":540},{\"name\":\"nope\",\"x\":1}]}");
  CTUI_TEST_ASSERT(sv->layout_pending && sv->layout_text &&
                       strstr(sv->layout_text, "\"y\": \"10%\""),
                   "set: the edited layout, a reload pending");
  /* what the main loop does with it */
  sv->layout_pending = 0;
  ctui_wm_super_reload(sv);
  CTUI_TEST_ASSERT(child(sv, "clock")->pid == clock &&
                       child(sv, "clock")->rect.y == 108,
                   "the zone moved in place");
  t = hub_heard(ed);
  CTUI_TEST_ASSERT(strstr(t, "\"unsaved\":true") &&
                       strstr(t, "\"name\":\"clock\",\"edge\":\"none\","
                                 "\"x\":960,\"y\":108"),
                   "the editor hears the new layout, unsaved");
  free(t);

  /* the terminal zone made narrower: moved in place too, its shells live
   * on (a resize used to restart it: --box was in its signature) */
  pid_t term = child(sv, "term")->pid;
  hub_say(sv, ed,
          "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":\"T-1\","
          "\"zones\":[{\"name\":\"term\",\"w\":900}]}");
  sv->layout_pending = 0;
  ctui_wm_super_reload(sv);
  t = read_text(ctui_wm_zone_box_path("T-1", "term"));
  CTUI_TEST_ASSERT(child(sv, "term")->pid == term &&
                       child(sv, "term")->rect.w == 900 && t &&
                       strcmp(t, "900x1080@1\n") == 0,
                   "the terminal zone resized in place, its box rewritten");
  free(t);
  t = hub_heard(ed);
  free(t);

  /* saved through a symlink to a private config: the link stays, the
   * mode too, the old text kept as .bak */
  char *before = read_text(cfg_path);
  chmod(cfg_path, 0600);
  char link[300];
  snprintf(link, sizeof link, "%s/link.json", root);
  CTUI_TEST_ASSERT(symlink(cfg_path, link) == 0, "symlink made");
  sv->config_path = link;
  hub_say(sv, ed, "{\"cmd\":\"layout\",\"action\":\"save\"}");
  struct stat ls, cs;
  char *after = read_text(cfg_path);
  char bak[300];
  snprintf(bak, sizeof bak, "%s.bak", cfg_path);
  char *kept = read_text(bak);
  CTUI_TEST_ASSERT(lstat(link, &ls) == 0 && S_ISLNK(ls.st_mode) &&
                       stat(cfg_path, &cs) == 0 && (cs.st_mode & 07777) == 0600,
                   "save: through the link, the mode kept");
  CTUI_TEST_ASSERT(after && strstr(after, "\"y\": \"10%\"") && kept && before &&
                       strcmp(kept, before) == 0 && !sv->layout_text,
                   "save: the new layout in the file, the old in .bak");
  free(before);
  free(after);
  free(kept);
  t = hub_heard(ed);
  CTUI_TEST_ASSERT(strstr(t, "\"unsaved\":false") &&
                       strstr(t, "{\"layout_close\":true}"),
                   "save: saved, the editor told to close");
  free(t);
  sv->config_path = cfg_path;

  /* an edit reverted: the file's layout back */
  hub_say(sv, ed,
          "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":\"T-1\","
          "\"zones\":[{\"name\":\"clock\",\"y\":0}]}");
  CTUI_TEST_ASSERT(sv->layout_text != NULL, "another drag");
  sv->layout_pending = 0;
  hub_say(sv, ed, "{\"cmd\":\"layout\",\"action\":\"revert\"}");
  CTUI_TEST_ASSERT(!sv->layout_text && sv->layout_pending,
                   "revert: the file's layout, a reload pending");
  sv->layout_pending = 0;
  /* a set for a screen with no zones, or no zones: nothing */
  hub_say(sv, ed,
          "{\"cmd\":\"layout\",\"action\":\"set\",\"screen\":\"X-9\","
          "\"zones\":[]}");
  hub_say(sv, ed,
          "{\"cmd\":\"layout\",\"action\":\"set\","
          "\"screen\":\"T-1\"}");
  CTUI_TEST_ASSERT(!sv->layout_text && !sv->layout_pending,
                   "set: another screen, or no zones: ignored");
  /* an unknown command is only logged */
  hub_say(sv, ctl, "{\"cmd\":\"no-such\"}");

  close(ed);
  close(ctl);
  pump(sv);
  ctui_wm_hub_close(sv->hub);
  sv->hub = NULL;
  if (editor > 0) {
    kill(editor, SIGKILL);
  }
}

/* a zone dying young comes back after 0.5 s, 1 s, 2 s, 4 s, then stays
 * down; one that ran a while comes back after 0.2 s */
static void test_crashes(SUPER *sv) {
  CHILD *c = child(sv, "clock");
  char crash[4096 + 160];
  snprintf(crash, sizeof crash, "%s/crash", zone_dir(sv, "clock"));
  write_text(crash, "");
  int before = starts(sv, "clock");
  kill(c->pid, SIGKILL);
  long delays[8];
  int n = 0;
  while (n < 8) {
    if (await_exit(sv, &c->pid) != 0) {
      break;
    }
    long now = ctui_wm_super_now_ms();
    delays[n++] = c->respawn_at_ms ? c->respawn_at_ms - now : 0;
    if (!c->respawn_at_ms) {
      break;
    }
    /* its time come (no waiting it out here) */
    ctui_wm_super_zones_tick(sv, c->respawn_at_ms);
    CTUI_TEST_ASSERT(c->pid > 0, "respawned after crash %d", n);
  }
  CTUI_TEST_ASSERT(n == 5 && c->crashes == 5 && c->respawn_at_ms == 0,
                   "five quick deaths: left down (%d, %d)", n, c->crashes);
  int ok = n == 5;
  for (int i = 0; ok && i < 4; i++) {
    long want = 500L << i;
    ok = delays[i] <= want && delays[i] > want - 200;
  }
  CTUI_TEST_ASSERT(ok, "backoff 0.5 s, 1 s, 2 s, 4 s");
  CTUI_TEST_ASSERT(starts(sv, "clock") == before + 4, "4 respawns (%d)",
                   starts(sv, "clock") - before);
  unlink(crash);
  long now = ctui_wm_super_now_ms();
  ctui_wm_super_zones_tick(sv, now + 60000);
  CTUI_TEST_ASSERT(c->pid == 0, "left down: no tick brings it back");

  /* ran for a while (as if): no crash, 0.2 s */
  CHILD *t = child(sv, "term");
  pid_t was = t->pid;
  t->started_ms -= 6000;
  t->crashes = 2;
  if (t->pid > 0) { /* never kill(0) or kill(-1) */
    kill(t->pid, SIGTERM);
  }
  CTUI_TEST_ASSERT(await_exit(sv, &t->pid) == 0, "term's exit reaped");
  now = ctui_wm_super_now_ms();
  CTUI_TEST_ASSERT(t->crashes == 0 && t->respawn_at_ms - now <= 200 &&
                       t->respawn_at_ms - now > 0,
                   "after a long run: no crash, back in 0.2 s");
  ctui_wm_super_zones_tick(sv, t->respawn_at_ms);
  CTUI_TEST_ASSERT(t->pid > 0 && t->pid != was, "term is back");
}

/* the shared kitty's exit takes its zones with it, not as their crash */
static void test_host_exit(SUPER *sv) {
  HOST *h = &sv->hosts[0];
  CHILD *p = child(sv, "panel");
  p->crashes = 3;
  kill(h->pid, SIGKILL);
  CTUI_TEST_ASSERT(await_exit(sv, &h->pid) == 0, "the host's exit reaped");
  CTUI_TEST_ASSERT(h->crashes == 1 && h->respawn_at_ms > 0,
                   "the host respawns with backoff");
  CTUI_TEST_ASSERT(p->crashes == 0 && p->respawn_at_ms == h->respawn_at_ms + 50,
                   "its zone follows it, no crash of its own");
  ctui_wm_super_zones_tick(sv, h->respawn_at_ms);
  CTUI_TEST_ASSERT(h->pid > 0, "the host is back");
  CTUI_TEST_ASSERT(await_running(sv, &p, "panel") == 0,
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
  static SUPER sv;
  sv.config_path = path;
  ctui_wm_super_init_dirs(&sv);
  /* ctui-host and the zone beside "our" binary: the scripts */
  snprintf(sv.self_exe, sizeof sv.self_exe, "%s/bin/ctui-wm", root);
  char err[256] = "";
  sv.cfg = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(sv.cfg != NULL, "the ctui config loads (%s)", err);
  int n = ctui_wm_super_start_all(&sv);
  CHILD *bar = child(&sv, "cbar"), *free_z = child(&sv, "cfree"),
        *kbar = child(&sv, "kbar");
  CTUI_TEST_ASSERT(n == 3 && sv.host_count == 2 && bar && free_z && kbar &&
                       bar->host >= 0 && sv.hosts[bar->host].ctui &&
                       free_z->host == bar->host && kbar->host >= 0 &&
                       !sv.hosts[kbar->host].ctui,
                   "3 zones: the two ctui ones on one ctui-host, the other "
                   "in a shared kitty");
  HOST *h = &sv.hosts[bar->host];
  char want[4200];
  snprintf(want, sizeof want, "%s/ctui-host.sock", sv.runtime_dir);
  CTUI_TEST_ASSERT(strcmp(h->sock, want) == 0 && h->pid > 0,
                   "ctui-host runs, its socket in the runtime dir");
  CTUI_TEST_ASSERT(await_running(&sv, &bar, "cbar") == 0 && bar->pidfd >= 0 &&
                       await_running(&sv, &free_z, "cfree") == 0,
                   "its zones run once it answers, a pidfd on each");
  char hostdir[4200];
  snprintf(hostdir, sizeof hostdir, "%s/ctui-host", sv.state_dir);
  char argvp[4300];
  snprintf(argvp, sizeof argvp, "%s/argv", hostdir);
  char *t = read_text(argvp);
  snprintf(want, sizeof want, "--socket=%s/ctui-host.sock\n", sv.runtime_dir);
  CTUI_TEST_ASSERT(t && strstr(t, want),
                   "ctui-host beside our binary, in a dir of its own");
  free(t);

  char *r = NULL;
  for (int i = 0; i < 200; i++) {
    free(r);
    r = requests_in(hostdir);
    if (asked(r, (const char *[]){"surface T-1/cfree", NULL})) {
      break;
    }
    sleep_ms(10);
  }
  CTUI_TEST_ASSERT(
      asked(r,
            (const char *[]){"surface T-1/cbar|", "output-name=T-1|",
                             "edge=top|", "lines=30px|", "namespace=desktop|",
                             "padding=4,0,0,10|", " fd=1", NULL}),
      "the bar's surface asked of the host: its panel settings, its "
      "padding as kitty's px (3 and 7.5 pt), its link");
  const char *fr = r ? strstr(r, "surface T-1/cfree|") : NULL;
  CTUI_TEST_ASSERT(fr && !strstr(fr, "padding="),
                   "no padding asked for the zone without one");
  CTUI_TEST_ASSERT(
      asked(r, (const char *[]){"surface T-1/cfree|", "layer=background|",
                                "edge=none|", "margin-top=108|",
                                "columns=384px|", " fd=1", NULL}),
      "the free zone's: placed by its margins");
  free(r);
  t = argv_of(&sv, "cbar");
  CTUI_TEST_ASSERT(t && strncmp(t, "zone\n", 5) == 0 &&
                       strstr(t, "\n--box=1920x30@1\n") &&
                       strstr(t, "\nT-1/cbar\n--link=3\n"),
                   "the zone is our binary, its link on fd 3");
  free(t);
  snprintf(path, sizeof path, "%s/env", zone_dir(&sv, "cbar"));
  t = read_text(path);
  CTUI_TEST_ASSERT(t && !strstr(t, "KITTY_LISTEN_ON="),
                   "no kitty of ours in its environment");
  free(t);
  snprintf(path, sizeof path, "/proc/%d/fd/3", (int)bar->pid);
  char link[64] = "";
  ssize_t ln = readlink(path, link, sizeof link - 1);
  link[ln > 0 ? ln : 0] = '\0';
  CTUI_TEST_ASSERT(strncmp(link, "socket:", 7) == 0, "its fd 3 a socket (%s)",
                   link);

  CTUI_TEST_ASSERT(ctui_wm_super_focus_zone(&sv, bar) == 0,
                   "the bar given the keyboard");
  const char *const flip[] = {"set T-1/cbar|layer=top|"
                              "focus-policy=exclusive| fd=0",
                              NULL};
  r = NULL;
  for (int i = 0; i < 200; i++) {
    free(r);
    r = requests_in(hostdir);
    if (asked(r, flip)) {
      break;
    }
    sleep_ms(10);
  }
  CTUI_TEST_ASSERT(asked(r, flip),
                   "as a set of the host's: only the lines that change");
  free(r);

  /* a popup a ctui zone's click places: on its host (z6) */
  CTUI_TEST_ASSERT(ctui_wm_super_popup_in(&sv, bar) == bar &&
                       ctui_wm_super_popup_in(&sv, kbar) == kbar,
                   "a ctui zone's popup on its host, a kitty zone's in its "
                   "kitty");
  /* the popups a screen picks (notifications, the OSD, ...): on the host
   * its zones are drawn by; the ones only a kitty holds in kitty's */
  const CHILD *oh = ctui_wm_super_overlay_host(&sv, "T-1");
  const CHILD *ok = ctui_wm_super_overlay_kitty(&sv, "T-1");
  CTUI_TEST_ASSERT(oh && oh->host == bar->host &&
                       (kbar->pid > 0 ? ok == kbar : ok == NULL),
                   "a screen's popups on its ctui-host (a kitty-only one in "
                   "the shared kitty)");
  CTUI_TEST_ASSERT(ctui_wm_super_overlay_host(&sv, "GONE-1") == oh,
                   "a screen without zones: another's, the host's too");
  const char *pargs[] = {sv.self_exe, "widget-popup", "T-1/cbar/0", NULL};
  const char *ppanel[] = {"edge=none",  "layer=overlay", "margin-left=40",
                          "columns=48", "lines=14",      NULL};
  CTUI_TEST_ASSERT(
      ctui_wm_super_host_popup(&sv, bar, pargs, root, "dialog", ppanel) == 1 &&
          ctui_wm_super_host_popup(&sv, kbar, pargs, root, "dialog", ppanel) ==
              0,
      "a popup on ctui-host for its zone (none for a kitty zone's)");
  const char *const popup[] = {"surface T-1/~widget-popup.",
                               "namespace=dialog|",
                               "layer=overlay|",
                               "margin-left=40|",
                               "columns=48|",
                               "lines=14|",
                               " fd=1",
                               NULL};
  r = NULL;
  for (int i = 0; i < 200; i++) {
    free(r);
    r = requests_in(hostdir);
    if (asked(r, popup)) {
      break;
    }
    sleep_ms(10);
  }
  CTUI_TEST_ASSERT(asked(r, popup),
                   "its surface asked of the host: a name of its own, the "
                   "class as its namespace, its panel settings, its link");
  free(r);

  /* the layout editor on the screen's host: over the whole output,
   * see-through as kitty's 0.55 panel (z6b) */
  char jerr[128];
  CTUI_JSON *edit = ctui_json_parse("{\"action\":\"edit\"}", jerr, sizeof jerr);
  ctui_wm_super_layout_command(&sv, -1, edit);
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
  r = NULL;
  for (int i = 0; i < 200; i++) {
    free(r);
    r = requests_in(hostdir);
    if (asked(r, editor)) {
      break;
    }
    sleep_ms(10);
  }
  CTUI_TEST_ASSERT(asked(r, editor),
                   "the layout editor on the host: the output's size, the "
                   "keyboard, see-through");
  free(r);

  /* a host that stops taking connections (stuck on a surface: session
   * 334's watchdog kill) mustn't hang the supervisor: past its backlog
   * the asks fail at once, and none of them waits */
  pid_t hp = sv.hosts[bar->host].pid;
  kill(hp, SIGSTOP);
  long t0 = ctui_wm_super_now_ms();
  int refused = 0;
  for (int i = 0; i < 16; i++) {
    refused +=
        ctui_wm_super_host_popup(&sv, bar, pargs, root, "dialog", ppanel) == 0;
  }
  long took = ctui_wm_super_now_ms() - t0;
  kill(hp, SIGCONT);
  CTUI_TEST_ASSERT(refused > 0 && took < 500,
                   "a stopped host: %d of 16 popups refused, in %ld ms "
                   "(none waited)",
                   refused, took);
  int again = 0;
  for (int i = 0; i < 20 && !again; i++) {
    again =
        ctui_wm_super_host_popup(&sv, bar, pargs, root, "dialog", ppanel) == 1;
    if (!again) {
      sleep_ms(10);
    }
  }
  CTUI_TEST_ASSERT(again, "going again: its popups taken again");

  pid_t was = bar->pid;
  kill(bar->pid, SIGKILL);
  for (int i = 0; i < 300 && bar->pid; i++) {
    struct pollfd pfds[16];
    int np = ctui_wm_super_zones_prepare(&sv, pfds, 16);
    if (poll(pfds, (nfds_t)np, 10) > 0) {
      ctui_wm_super_zones_dispatch(&sv, pfds, np);
    }
    ctui_wm_super_reap(&sv);
  }
  CTUI_TEST_ASSERT(bar->pid == 0 && bar->crashes == 1 && bar->respawn_at_ms > 0,
                   "its death heard through the pidfd: a crash, respawning");
  ctui_wm_super_zones_tick(&sv, bar->respawn_at_ms);
  CTUI_TEST_ASSERT(bar->pid > 0 && bar->pid != was, "back, with a new link");
  int surfaces = 0;
  for (int i = 0; i < 200 && surfaces < 2; i++) {
    surfaces = 0;
    r = requests_in(hostdir);
    for (const char *q = r; (q = strstr(q, "surface T-1/cbar|")); q++) {
      surfaces++;
    }
    free(r);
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
    CTUI_BUF hb = {0};
    ctui_wm_super_handoff_write(&sv, &hb);
    CTUI_JSON *ho = ctui_json_parse(hb.s, NULL, 0);
    static SUPER sv2;
    static char cfg2[400]; /* (sv's config_path is a buffer reused since) */
    snprintf(cfg2, sizeof cfg2, "%s/ctui.json", root);
    sv2.config_path = cfg2;
    ctui_wm_super_init_dirs(&sv2);
    snprintf(sv2.self_exe, sizeof sv2.self_exe, "%s", sv.self_exe);
    char e2[256] = "";
    sv2.cfg = ctui_wm_config_load(cfg2, e2, sizeof e2);
    if (ho && sv2.cfg) {
      ctui_wm_super_adopt_all(&sv2, ho);
    }
    char *rq = NULL;
    for (int i = 0; i < 200; i++) {
      free(rq);
      rq = requests_in(hostdir);
      if (asked(rq, (const char *[]){"exec host|", NULL})) {
        break;
      }
      sleep_ms(10);
    }
    CTUI_TEST_ASSERT(asked(rq, (const char *[]){"exec host|", NULL}),
                     "a re-exec of ours: the adopted older host told to "
                     "re-exec (%s)",
                     rq ? rq : "-");
    free(rq);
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
    ctui_json_free(ho);
    free(hb.s);
  }

  ctui_wm_super_stop_all(&sv);
  ctui_wm_super_reap(&sv);
  CTUI_TEST_ASSERT(gone(was) && sv.child_count == 0, "all stopped");
  ctui_wm_config_free(sv.cfg);
  unsetenv("KITTY_LISTEN_ON");

  /* check: where they live */
  char out[300], cerr[300];
  snprintf(out, sizeof out, "%s/check-ctui.txt", root);
  snprintf(cerr, sizeof cerr, "%s/check-ctui.err", root);
  snprintf(path, sizeof path, "%s/ctui.json", root);
  int rc = check_into(path, out, cerr);
  t = read_text(out);
  CTUI_TEST_ASSERT(rc == 0 && t && strstr(t, "on ctui-host (1): ") &&
                       strstr(t, "\nctui-host (1):\n  ") &&
                       strstr(t, "ctui-host --socket="),
                   "check: the ctui zones on ctui-host, its command line");
  free(t);

  static const char *const bad[][2] = {
      {"\"renderer\": \"gtk\"", "\"renderer\" is"},
      {"\"renderer\": \"ctui\", \"shared\": false", "is for a shared zone"},
  };
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    CTUI_BUF b = {0};
    ctui_buf_printf(&b,
                    "{ \"screens\": { \"T-1\": { \"zones\": { \"z\": { "
                    "\"rect\": { \"edge\": \"top\", \"height\": \"30px\" }, "
                    "%s, \"content\": { \"widget\": \"clock\" } } } } } }",
                    bad[i][0]);
    write_text(path, b.s);
    free(b.s);
    char e[512] = "";
    CTUI_WM_CONFIG *c = ctui_wm_config_load(path, e, sizeof e);
    CTUI_TEST_ASSERT(!c && strstr(e, bad[i][1]), "refused: %s (%s)", bad[i][0],
                     e);
    ctui_wm_config_free(c);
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
  struct sockaddr_un sa = {.sun_family = AF_UNIX};
  if (!path || strlen(path) >= sizeof sa.sun_path) {
    return 2;
  }
  memcpy(sa.sun_path, path, strlen(path) + 1);
  int ls = socket(AF_UNIX, SOCK_STREAM, 0);
  unlink(path);
  if (ls < 0 || bind(ls, (struct sockaddr *)&sa, sizeof sa) != 0 ||
      listen(ls, 8) != 0) {
    return 1;
  }
  for (;;) {
    int c = accept(ls, NULL, NULL);
    if (c < 0) {
      continue;
    }
    char buf[512];
    size_t n = 0;
    ssize_t got;
    while (n < sizeof buf - 1 &&
           (got = read(c, buf + n, sizeof buf - 1 - n)) > 0) {
      n += (size_t)got;
    }
    FILE *f = fopen("lines", "a");
    if (f) {
      fwrite(buf, 1, n, f);
      fclose(f);
    }
    (void)!send(c, "ok\n", 3, MSG_NOSIGNAL);
    close(c);
  }
}

static const char CONFIG_TERM[] =
    "{ \"screens\": { \"T-1\": { \"size\": \"1920x1080\", \"zones\": {\n"
    "  \"cterm\": { \"rect\": { \"x\": \"0%\", \"y\": \"0%\", \"w\": "
    "\"50%\", \"h\": \"100%\" }, \"renderer\": \"ctui\", "
    "\"content\": { \"widget\": \"terminal\", \"keys\": { \"super+a\": \"\", "
    "\"ctrl+shift+alt+h\": \"layout halves\" } } }\n"
    "} } } }\n";

static void hub_tab(SUPER *sv, const char *json) {
  char jerr[128];
  CTUI_JSON *m = ctui_json_parse(json, jerr, sizeof jerr);
  ctui_wm_super_tab_command(sv, -1, m);
  ctui_json_free(m);
}

/* the lines the fake ctui-term in zone's dir got, waiting for want */
static char *term_lines(const SUPER *sv, const char *zone, const char *want) {
  char path[4096 + 160];
  snprintf(path, sizeof path, "%s/lines", zone_dir(sv, zone));
  char *t = NULL;
  for (int i = 0; i < 200; i++) {
    free(t);
    t = read_text(path);
    if (t && want && strstr(t, want)) {
      break;
    }
    sleep_ms(10);
  }
  return t;
}

/* the same zone with a "dial": ctui-term's --blank, from the config being
 * planned -- `check` has no sv->cfg (it crashed on one, session 351), and a
 * reload plans the new config's argv while sv->cfg is still the old one
 * (adding the dial didn't restart the zone) */
static int argv_has(const ARGV *a, const char *prefix) {
  for (int i = 0; i < a->argc; i++) {
    if (strncmp(a->argv[i], prefix, strlen(prefix)) == 0) {
      return 1;
    }
  }
  return 0;
}

static void test_term_dial(void) {
  static const char DIAL[] =
      ", \"dial\": { \"pinned\": [ { \"dir\": \"~\" } ] } }\n";
  char plain[600], dial[600], out[600], err[600];
  snprintf(plain, sizeof plain, "%s/term.json", root);
  snprintf(dial, sizeof dial, "%s/dial.json", root);
  snprintf(out, sizeof out, "%s/check.txt", root);
  snprintf(err, sizeof err, "%s/check.err", root);
  write_text(plain, CONFIG_TERM);
  CTUI_BUF b = {0};
  ctui_buf_add(&b, CONFIG_TERM, strlen(CONFIG_TERM) - 2); /* the last "}\n" */
  ctui_buf_add(&b, DIAL, strlen(DIAL));
  write_text(dial, b.s);
  free(b.s);
  int rc = check_into(plain, out, err);
  char *t = read_text(out);
  CTUI_TEST_ASSERT(rc == 0 && t && strstr(t, "ctui-term --listen=") &&
                       !strstr(t, "--blank="),
                   "check: a ctui-term zone without a dial, no --blank (%d)",
                   rc);
  free(t);
  rc = check_into(dial, out, err);
  t = read_text(out);
  CTUI_TEST_ASSERT(rc == 0 && t && strstr(t, "/ctui-dial --key=") &&
                       strstr(t, " --key=super+d dial") &&
                       !strstr(t, "--on-exit"),
                   "check: with a dial, ctui-term's --blank beside our binary, "
                   "super+d, no --on-exit (%d)",
                   rc);
  free(t);

  static SUPER sv;
  ctui_wm_super_init_dirs(&sv);
  snprintf(sv.self_exe, sizeof sv.self_exe, "%s/bin/ctui-wm", root);
  char e[256] = "";
  sv.cfg = ctui_wm_config_load(plain, e, sizeof e);
  CTUI_WM_CONFIG *next = ctui_wm_config_load(dial, e, sizeof e);
  CHILD *kids = NULL;
  int n = sv.cfg && next ? ctui_wm_super_plan_children(&sv, next, &kids) : 0;
  HOST *hosts = NULL;
  ARGV a = {0};
  if (n == 1) {
    sv.host_count = ctui_wm_super_plan_hosts(&sv, kids, n, &hosts);
    sv.hosts = hosts;
    ctui_wm_super_build_argv(&sv, &kids[0], &a);
  }
  CTUI_TEST_ASSERT(
      n == 1 && argv_has(&a, "--blank="),
      "a reload adding the dial: the new argv has --blank while "
      "sv->cfg is still the old config (so the zone restarts; %d, %s)",
      n, a.argc ? a.argv[0] : e);
  free(hosts);
  free(kids);
  ctui_wm_config_free(next);
  ctui_wm_config_free(sv.cfg);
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
  static SUPER sv;
  sv.config_path = path;
  sv.wm_panes_sent = -1;
  ctui_wm_super_init_dirs(&sv);
  snprintf(sv.self_exe, sizeof sv.self_exe, "%s/bin/ctui-wm", root);
  char err[256] = "";
  sv.cfg = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(sv.cfg != NULL, "a ctui terminal zone loads (%s)", err);
  int n = ctui_wm_super_start_all(&sv);
  CHILD *t = child(&sv, "cterm");
  CTUI_TEST_ASSERT(n == 1 && sv.host_count == 1 && t && t->host == 0 &&
                       sv.hosts[0].ctui,
                   "its zone on ctui-host");
  CTUI_TEST_ASSERT(await_running(&sv, &t, "cterm") == 0 && t->pidfd >= 0,
                   "running once the host answers, a pidfd on it");
  char *a = argv_of(&sv, "cterm");
  char want[4300];
  snprintf(want, sizeof want,
           "--listen=%s/T-1.cterm.sock\n--zone=T-1/cterm\n--key=ctrl+shift+t "
           "new-tab\n",
           sv.runtime_dir);
  CTUI_TEST_ASSERT(a && strncmp(a, want, strlen(want)) == 0 &&
                       strstr(a, "\n--key=super+g group\n") &&
                       strstr(a, "\n--key=super+ctrl+9 tab 9\n") &&
                       !strstr(a, "--key=super+a ") &&
                       strstr(a, "\n--key=ctrl+shift+alt+h layout halves\n"
                                 "--link=3\n"),
                   "ctui-term: its control socket, its name, the keys (the "
                   "defaults, the zone's; \"\" unbinds), its link (%s)",
                   a ? a : "-");
  free(a);
  char hostdir[4200];
  snprintf(hostdir, sizeof hostdir, "%s/ctui-host", sv.state_dir);
  char *r = NULL;
  for (int i = 0; i < 200; i++) {
    free(r);
    r = requests_in(hostdir);
    if (asked(r, (const char *[]){"surface T-1/cterm|", NULL})) {
      break;
    }
    sleep_ms(10);
  }
  CTUI_TEST_ASSERT(
      asked(r, (const char *[]){"surface T-1/cterm|", "columns=960px|",
                                "lines=1080px|", " fd=1", NULL}),
      "its surface asked of the host, its link with it");
  free(r);
  CTUI_TEST_ASSERT(ctui_wm_super_terminal_zone(&sv) == NULL &&
                       ctui_wm_super_popup_in(&sv, t) == t,
                   "not kitty's terminal: no launcher tabs, popups on its "
                   "host");

  struct stat st;
  for (int i = 0;
       i < 200 && stat(ctui_wm_zone_socket("T-1", "cterm"), &st) != 0; i++) {
    sleep_ms(10);
  }
  CTUI_TEST_ASSERT(ctui_wm_super_term_keys(&sv) == NULL, "no keyboard yet");
  hub_tab(&sv, "{\"action\":\"move-pane\",\"dir\":\"left\"}");
  hub_tab(&sv, "{\"action\":\"focus\",\"zone\":\"T-1/cterm\","
               "\"focused\":true}");
  CTUI_TEST_ASSERT(ctui_wm_super_term_keys(&sv) == t, "its keyboard heard");
  hub_tab(&sv, "{\"action\":\"move-pane\",\"dir\":\"sideways\"}");
  hub_tab(&sv, "{\"action\":\"move-pane\",\"dir\":\"top\"}");
  char *l = term_lines(&sv, "cterm", "move-pane top");
  CTUI_TEST_ASSERT(l && strcmp(l, "move-pane top\n") == 0,
                   "the WM's move-pane on its socket, only while it has the "
                   "keyboard, a known way only (%s)",
                   l ? l : "-");
  free(l);
  hub_tab(&sv, "{\"action\":\"focus\",\"zone\":\"T-1/other\","
               "\"focused\":false}");
  CTUI_TEST_ASSERT(ctui_wm_super_term_keys(&sv) == t,
                   "another zone's focus-out leaves it");
  hub_tab(&sv, "{\"action\":\"focus\",\"zone\":\"T-1/cterm\","
               "\"focused\":false}");
  CTUI_TEST_ASSERT(ctui_wm_super_term_keys(&sv) == NULL, "its own clears it");
  /* the window list and Alt+Tab: its tabs' state lists it, a click on a
   * tab goes to its socket by id */
  sv.windows_on = 1;
  hub_tab(&sv, "{\"action\":\"state\",\"zone\":\"T-1/cterm\","
               "\"focused\":false,\"tabs\":[{\"tab\":1,\"title\":\"zsh\","
               "\"active\":false},{\"tab\":2,\"title\":\"vim\","
               "\"active\":true}]}");
  CTUI_TEST_ASSERT(sv.windows.term_zone &&
                       strcmp(sv.windows.term_zone, "T-1/cterm") == 0 &&
                       strcmp(sv.windows.term_title, "vim") == 0,
                   "its tabs' state: in the window list, titled by its "
                   "active tab");
  ctui_wm_super_terminal_focus(&sv, 1, 0, 0);
  l = term_lines(&sv, "cterm", "tab-id 1");
  CTUI_TEST_ASSERT(l && strstr(l, "\ntab-id 1\n"),
                   "a click on its tab: tab-id on its socket (%s)",
                   l ? l : "-");
  free(l);
  sv.windows_on = 0;
  /* the launcher's shift+Enter: a tab of ctui-term's, by its launch verb */
  CTUI_TEST_ASSERT(ctui_wm_super_terminal_any(&sv) == t,
                   "the terminal the launcher aims at");
  ctui_wm_super_launcher_run(&sv, "line", "htop -d 5", "tab", "htop -d 5");
  char want_l[600];
  snprintf(want_l, sizeof want_l, "\nlaunch %s\thtop -d 5\n", getenv("HOME"));
  l = term_lines(&sv, "cterm", "htop -d 5");
  CTUI_TEST_ASSERT(l && strstr(l, want_l),
                   "shift+Enter: launch HOME<tab>LINE on its socket (%s)",
                   l ? l : "-");
  free(l);
  hub_tab(&sv, "{\"action\":\"focus\",\"zone\":\"T-1/cterm\","
               "\"focused\":true}");
  pid_t was = t->pid;
  kill(t->pid, SIGKILL);
  for (int i = 0; i < 300 && t->pid; i++) {
    struct pollfd pfds[16];
    int np = ctui_wm_super_zones_prepare(&sv, pfds, 16);
    if (poll(pfds, (nfds_t)np, 10) > 0) {
      ctui_wm_super_zones_dispatch(&sv, pfds, np);
    }
    ctui_wm_super_reap(&sv);
  }
  CTUI_TEST_ASSERT(t->pid == 0 && ctui_wm_super_term_keys(&sv) == NULL,
                   "gone, its keyboard with it");
  ctui_wm_super_stop_all(&sv);
  ctui_wm_super_reap(&sv);
  CTUI_TEST_ASSERT(gone(was) && sv.child_count == 0, "all stopped");
  ctui_wm_config_free(sv.cfg);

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
    CTUI_BUF b = {0};
    ctui_buf_printf(&b, "{ \"screens\": { \"T-1\": { \"zones\": { %s } } } }",
                    cases[i][0]);
    write_text(path, b.s);
    free(b.s);
    char e[512] = "";
    CTUI_WM_CONFIG *c = ctui_wm_config_load(path, e, sizeof e);
    if (!cases[i][1]) {
      int kinds = c && ctui_wm_zone_kitty_terminal(&c->screens[0].zones[0]) &&
                  c->screens[0].zones[1].terminal &&
                  c->screens[0].zones[1].ctui &&
                  !ctui_wm_zone_kitty_terminal(&c->screens[0].zones[1]);
      CTUI_TEST_ASSERT(kinds, "a kitty terminal beside a ctui-term (%s)", e);
    } else {
      CTUI_TEST_ASSERT(!c && strstr(e, cases[i][1]), "refused: %s (%s)",
                       cases[i][1], e);
    }
    ctui_wm_config_free(c);
  }
}

/* a re-exec: the new image takes over every zone the config describes
 * the same way, stops what it dropped */
static void test_handoff(SUPER *sv) {
  CTUI_BUF b = {0};
  ctui_wm_super_handoff_write(sv, &b);
  char err[256] = "";
  CTUI_JSON *ho = ctui_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(ho != NULL, "the handoff is JSON (%s)", err);
  const CTUI_JSON *zones = ctui_json_get(ho, "zones");
  /* clock was left down: not handed over */
  CTUI_TEST_ASSERT(zones && zones->count == 4 &&
                       ctui_json_get(ho, "hosts")->count == 1,
                   "the 4 running zones and the shared kitty");
  int fds[8], nfds = 0;
  ctui_wm_super_handoff_fds(sv, fds, 8, &nfds);
  CTUI_TEST_ASSERT(nfds == 1 && fds[0] == child(sv, "panel")->pidfd,
                   "the shared zone's pidfd goes along");

  pid_t panel = child(sv, "panel")->pid;
  pid_t term = child(sv, "term")->pid, other = child(sv, "other")->pid,
        fresh = child(sv, "fresh")->pid, host = sv->hosts[0].pid;
  /* the new image's config: fresh's content changed */
  CTUI_BUF c = {0};
  ctui_buf_printf(&c, "%s", CONFIG_B);
  char *at = strstr(c.s, "\"fresh\"");
  char *w = at ? strstr(at, "\"clock\" }") : NULL;
  if (w) {
    memcpy(w, "\"date\"  ", 8);
  }
  write_text(cfg_path, c.s);
  free(c.s);

  static SUPER sv2;
  sv2.config_path = cfg_path;
  ctui_wm_super_init_dirs(&sv2);
  sv2.cfg = ctui_wm_config_load(cfg_path, err, sizeof err);
  CTUI_TEST_ASSERT(sv2.cfg != NULL, "the edited config loads (%s)", err);
  int n = ctui_wm_super_adopt_all(&sv2, ho);
  CTUI_TEST_ASSERT(n == 5, "the new image plans 5 zones");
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
  ctui_json_free(ho);
  free(b.s);

  /* the old image's records are the new one's now */
  for (int i = 0; i < sv->child_count; i++) {
    sv->children[i].pid = 0;
  }
  sv->hosts[0].pid = 0;
  ctui_wm_super_stop_all(sv);
  ctui_wm_config_free(sv->cfg);
  sv->cfg = NULL;

  pid_t all[8];
  int na = 0;
  for (int i = 0; i < sv2.child_count; i++) {
    if (sv2.children[i].pid > 0) {
      all[na++] = sv2.children[i].pid;
    }
  }
  all[na++] = sv2.hosts[0].pid;
  ctui_wm_super_stop_all(&sv2);
  int ok = 1;
  for (int i = 0; i < na; i++) {
    ok = ok && gone(all[i]);
  }
  CTUI_TEST_ASSERT(ok && sv2.child_count == 0 && sv2.host_count == 0,
                   "stop_all: every process gone (%d)", na);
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
  ssize_t sn = readlink("/proc/self/exe", self, sizeof self - 1);
  self[sn > 0 ? sn : 0] = '\0';
  setenv("CTUI_WM_TEST_SELF", self, 1);
  CTUI_BUF p = {0};
  ctui_buf_printf(&p, "%s:%s", bin, getenv("PATH") ? getenv("PATH") : "");
  setenv("PATH", p.s, 1);
  free(p.s);
  snprintf(cfg_path, sizeof cfg_path, "%s/config.json", root);
  write_text(cfg_path, CONFIG_A);

  test_check();
  static SUPER sv;
  sv.config_path = cfg_path;
  ctui_wm_super_init_dirs(&sv);
  test_start(&sv);
  test_reload(&sv);
  test_shared(&sv);
  test_focus(&sv);
  test_tab(&sv);
  test_tabmenu(&sv);
  test_layout(&sv);
  test_crashes(&sv);
  test_host_exit(&sv);
  test_handoff(&sv);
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
