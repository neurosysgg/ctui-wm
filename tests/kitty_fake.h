/* A fake kitty for the supervisor's suites: a process listening on its
 * --listen-on socket that speaks kitty's remote control (one request per
 * connection, ESC P @kitty-cmd {json} ESC \) well enough for the
 * supervisor -- `ls` from the windows it keeps, `launch` adding one (an
 * os-panel's a real process, a `sleep` that dies with it, so a shared
 * zone has a pid to watch), `close-window` removing one, anything else
 * answered ok. Each request is appended as a line to ./requests, so a
 * suite reads what was asked of it.
 *
 * A suite runs it as itself: its main() hands `SELF fake-kitty ARGS...`
 * to kitty_fake_main(), and a `kitten` script first on PATH execs that
 * (the zone's argv: `panel --listen-on=unix:PATH ...`). Without
 * --listen-on it just sleeps. A zone's kitty starts with one tab: its
 * strip (window 1) and a shell (window 2); a shared kitty
 * (--start-as-hidden) with its own hidden window. */
#ifndef CTUI_WM_KITTY_FAKE_H
#define CTUI_WM_KITTY_FAKE_H

#include "ctui.h"

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define KF_MAX_WINDOWS 64

typedef struct {
  int id, tab;
  pid_t pid;
  int strip;
  char var[200]; /* "name=value", "" for none */
} KF_WINDOW;

typedef struct {
  KF_WINDOW w[KF_MAX_WINDOWS];
  int n, next_id, next_tab, active_tab;
} KF_STATE;

static void kf_add(KF_STATE *s, int tab, pid_t pid, int strip,
                   const char *var) {
  if (s->n == KF_MAX_WINDOWS) {
    return;
  }

  KF_WINDOW *w = &s->w[s->n++];
  *w = (KF_WINDOW){.id = s->next_id++, .tab = tab, .pid = pid, .strip = strip};
  snprintf(w->var, sizeof w->var, "%s", var ? var : "");
}

/* the windows as `ls --output-format=json` has them: one OS window, its
 * tabs in order of their ids */
static void kf_ls(const KF_STATE *s, CTUI_BUF *b) {
  ctui_buf_printf(b, "[{\"id\": 1, \"is_focused\": true, \"tabs\": [");
  int first_tab = 1;

  for (int t = 1; t < s->next_tab; t++) {
    int any = 0;
    for (int i = 0; i < s->n; i++) {
      any = any || s->w[i].tab == t;
    }

    if (!any) {
      continue;
    }

    ctui_buf_printf(b,
                    "%s{\"id\": %d, \"is_active\": %s, \"title\": \"t%d\", "
                    "\"active_window_history\": [], \"windows\": [",
                    first_tab ? "" : ", ", t,
                    t == s->active_tab ? "true" : "false", t);
    first_tab = 0;
    int first = 1;
    int last = 0;

    for (int i = 0; i < s->n; i++) {
      last = s->w[i].tab == t && !s->w[i].strip ? s->w[i].id : last;
    }

    for (int i = 0; i < s->n; i++) {
      const KF_WINDOW *w = &s->w[i];
      if (w->tab != t) {
        continue;
      }

      if (w->strip) {
        /* what a new tab's strip is cloned from (mux.c) */
        ctui_buf_printf(b,
                        "%s{\"cmdline\": [\"/bin/ctui-wm\", \"zone\", "
                        "\"strip\"], ",
                        first ? "" : ", ");
      }

      else {
        ctui_buf_printf(b, "%s{", first ? "" : ", ");
      }

      ctui_buf_printf(b,
                      "\"id\": %d, \"pid\": %d, \"is_active\": %s, "
                      "\"is_focused\": false, \"lines\": %d, \"title\": "
                      "\"w%d\", \"cwd\": \"/\", \"user_vars\": {",
                      w->id, (int)w->pid, w->id == last ? "true" : "false",
                      w->strip ? 1 : 30, w->id);
      first = 0;

      if (w->strip) {
        ctui_buf_printf(b, "\"ctui_wm\": \"strip\"");
      }

      else if (*w->var) {
        const char *eq = strchr(w->var, '=');
        CTUI_BUF k = {0};

        ctui_buf_add(&k, w->var, eq ? (size_t)(eq - w->var) : strlen(w->var));
        ctui_json_quote(b, k.s);
        ctui_buf_add(b, ": ", 2);
        ctui_json_quote(b, eq ? eq + 1 : "");
        free(k.s);
      }

      ctui_buf_add(b, "}}", 2);
    }

    ctui_buf_add(b, "]}", 2);
  }

  ctui_buf_add(b, "]}]", 3);
}

/* a process standing in for an os-panel's program: sleeps, and dies with
 * its kitty */
static pid_t kf_sleeper(void) {
  pid_t pid = fork();
  if (pid == 0) {
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    execlp("sleep", "sleep", "600", (char *)NULL);
    _exit(127);
  }

  return pid;
}

/* the reply to one request (its JSON), into r ("" for none wanted) */
static void kf_answer(KF_STATE *s, const CTUI_JSON *req, CTUI_BUF *r) {
  const char *cmd = ctui_json_str(ctui_json_get(req, "cmd"), "");
  const CTUI_JSON *p = ctui_json_get(req, "payload");
  int quiet = ctui_json_bool(ctui_json_get(req, "no_response"), 0);
  CTUI_BUF data = {0};

  if (strcmp(cmd, "ls") == 0) {
    CTUI_BUF ls = {0};
    kf_ls(s, &ls);
    ctui_json_quote(&data, ls.s);
    free(ls.s);
  }

  else if (strcmp(cmd, "launch") == 0) {
    const char *type = ctui_json_str(ctui_json_get(p, "type"), "window");
    const CTUI_JSON *vars = ctui_json_get(p, "var");
    const char *var =
        vars && vars->count ? ctui_json_str(&vars->items[0], "") : "";
    const char *match = ctui_json_str(ctui_json_get(p, "match"), "");
    int tab = s->active_tab;

    if (strcmp(type, "tab") == 0 || strcmp(type, "os-panel") == 0) {
      tab = s->next_tab++;
      if (strcmp(type, "tab") == 0) {
        s->active_tab = tab;
      }
    }

    else if (strncmp(match, "id:", 3) == 0) {
      tab = atoi(match + 3);
    }

    pid_t pid = strcmp(type, "os-panel") == 0 ? kf_sleeper() : getpid();
    const CTUI_JSON *args = ctui_json_get(p, "args");
    int strip = 0;

    for (int i = 0; args && i < args->count; i++) {
      strip = strip || strcmp(ctui_json_str(&args->items[i], ""), "zone") == 0;
    }

    kf_add(s, tab, pid, strip && strcmp(type, "os-panel") != 0, var);
    ctui_buf_printf(&data, "\"%d\"", s->next_id - 1);
  }

  else if (strcmp(cmd, "close-window") == 0) {
    const char *match = ctui_json_str(ctui_json_get(p, "match"), "");
    int id = strncmp(match, "id:", 3) == 0 ? atoi(match + 3) : -1;

    for (int i = 0; i < s->n; i++) {
      if (s->w[i].id == id) {
        if (s->w[i].pid != getpid()) {
          kill(s->w[i].pid, SIGKILL);
        }

        s->w[i] = s->w[--s->n];
        break;
      }
    }
  }

  if (!quiet) {
    ctui_buf_printf(r, "\x1bP@kitty-cmd{\"ok\": true");
    if (data.s) {
      ctui_buf_printf(r, ", \"data\": %s", data.s);
    }

    ctui_buf_add(r, "}\x1b\\", 3);
  }

  free(data.s);
}

/* the next request on fd, up to its ESC \ (malloc'd JSON), NULL at EOF;
 * b carries what was read past it (kitty takes several on a connection:
 * a background image's stream) */
static char *kf_read(int fd, CTUI_BUF *b) {
  char chunk[4096];
  for (;;) {
    const char *start = b->s ? strstr(b->s, "@kitty-cmd") : NULL;
    const char *end = start ? strstr(start, "\x1b\\") : NULL;

    if (end) {
      char *json = strndup(start + 10, (size_t)(end - start - 10));
      size_t used = (size_t)(end + 2 - b->s);

      memmove(b->s, b->s + used, b->len - used + 1);
      b->len -= used;
      return json;
    }

    ssize_t n = read(fd, chunk, sizeof chunk);
    if (n <= 0) {
      return NULL;
    }

    ctui_buf_add(b, chunk, (size_t)n);
  }
}

static int kitty_fake_main(int argc, char **argv) {
  const char *path = NULL;
  int hidden = 0;

  for (int i = 0; i < argc; i++) {
    if (strncmp(argv[i], "--listen-on=unix:", 17) == 0) {
      path = argv[i] + 17;
    }

    hidden = hidden || strcmp(argv[i], "--start-as-hidden") == 0;
  }

  signal(SIGPIPE, SIG_IGN);
  signal(SIGCHLD, SIG_IGN); /* the sleepers reap themselves */

  while (!path) {
    pause();
  }

  struct sockaddr_un sa = {.sun_family = AF_UNIX};
  snprintf(sa.sun_path, sizeof sa.sun_path, "%s", path);
  int lfd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  unlink(path);
  if (lfd < 0 || bind(lfd, (struct sockaddr *)&sa, sizeof sa) != 0 ||
      listen(lfd, 16) != 0) {
    perror("fake kitty");
    return 1;
  }

  KF_STATE s = {.next_id = 1, .next_tab = 2, .active_tab = 1};
  if (hidden) {
    kf_add(&s, 1, getpid(), 0, NULL);
  }

  else {
    kf_add(&s, 1, getpid(), 1, NULL);
    kf_add(&s, 1, getpid(), 0, NULL);
  }

  for (;;) {
    int fd = accept(lfd, NULL, NULL);
    if (fd < 0) {
      continue;
    }

    CTUI_BUF in = {0};
    char *json;

    while ((json = kf_read(fd, &in)) != NULL) {
      int log =
          open("requests", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
      if (log >= 0) {
        (void)!write(log, json, strlen(json));
        (void)!write(log, "\n", 1);
        close(log);
      }

      char err[128];
      CTUI_JSON *req = ctui_json_parse(json, err, sizeof err);
      CTUI_BUF r = {0};

      kf_answer(&s, req, &r);
      if (r.len) {
        (void)!write(fd, r.s, r.len);
      }

      free(r.s);
      ctui_json_free(req);
      free(json);
    }

    free(in.s);
    close(fd);
  }
}

#endif
