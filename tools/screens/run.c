/* build/bin/screens APP OUTDIR BIN: an app's C cases (screens.h) */
#define _DEFAULT_SOURCE /* realpath */

#include "screens.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static const SCREENS_APP *const apps[] = {
    &screens_audio, &screens_dial, &screens_feeds,    &screens_files,
    &screens_git,   &screens_mail, &screens_settings, &screens_top,
    &screens_vms,   &screens_web};

const char *screens_fmt(SCREENS_RUN *run, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t room = sizeof run->pool - run->used;
  int written = vsnprintf(run->pool + run->used, room, fmt, ap);

  va_end(ap);
  if (written < 0 || (size_t)written >= room) {
    run->full = 1;
    return NULL;
  }

  const char *text = run->pool + run->used;
  run->used += (size_t)written + 1;
  return text;
}

int screens_sh(const char *fmt, ...) {
  char cmd[4096];
  va_list ap;
  va_start(ap, fmt);
  int written = vsnprintf(cmd, sizeof cmd, fmt, ap);

  va_end(ap);
  if (written < 0 || (size_t)written >= sizeof cmd) {
    return -1;
  }

  fflush(NULL);
  return system(cmd);
}

int screens_bg(SCREENS_RUN *run, const char *fmt, ...) {
  char cmd[4096] = "exec ";
  va_list ap;
  va_start(ap, fmt);
  int written = vsnprintf(cmd + 5, sizeof cmd - 5, fmt, ap);

  va_end(ap);
  if (written < 0 || (size_t)written >= sizeof cmd - 5 ||
      run->nbg == (int)(sizeof run->bg / sizeof *run->bg)) {
    return -1;
  }

  fflush(NULL);
  pid_t pid = fork();

  if (pid == 0) {
    execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
    _exit(127);
  }

  if (pid < 0) {
    return -1;
  }

  run->bg[run->nbg++] = pid;
  return 0;
}

int screens_port(int port, int timeout_ms) {
  struct sockaddr_in addr = {.sin_family = AF_INET,
                             .sin_port = htons((unsigned short)port),
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  for (int waited = 0; waited < timeout_ms; waited += 20) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int ok = fd >= 0 && connect(fd, (struct sockaddr *)&addr, sizeof addr) == 0;

    if (fd >= 0) {
      close(fd);
    }

    if (ok) {
      return 0;
    }

    nanosleep(&(struct timespec){0, 20 * 1000000L}, NULL);
  }

  return -1;
}

static void stop_bg(SCREENS_RUN *run) {
  for (int i = 0; i < run->nbg; i++) {
    kill(run->bg[i], SIGTERM);
  }

  for (int i = 0; i < run->nbg; i++) {
    waitpid(run->bg[i], NULL, 0);
  }

  run->nbg = 0;
}

void screens_env(SCREENS_RUN *run, const char *fmt, ...) {
  size_t count = 0;
  while (run->env[count]) {
    count++;
  }

  va_list ap;
  va_start(ap, fmt);
  size_t room = sizeof run->pool - run->used;
  int len = vsnprintf(run->pool + run->used, room, fmt, ap);

  va_end(ap);
  if (len < 0 || (size_t)len >= room ||
      count + 1 >= sizeof run->env / sizeof *run->env) {
    run->full = 1;
    return;
  }

  run->env[count] = run->pool + run->used;
  run->used += (size_t)len + 1;
}

/* in "a b c" as a word */
static int listed(const char *list, const char *name) {
  size_t len = strlen(name);
  for (const char *found = strstr(list, name); found;
       found = strstr(found + 1, name)) {
    if ((found == list || found[-1] == ' ') &&
        (found[len] == ' ' || found[len] == '\0')) {
      return 1;
    }
  }

  return 0;
}

/* data with every mask replaced by mask_as, written to path */
static int write_masked(const char *path, const char *data, size_t len,
                        const char *mask, const char *mask_as) {
  FILE *file = fopen(path, "w");
  if (file == NULL) {
    return -1;
  }

  size_t mlen = mask ? strlen(mask) : 0;
  for (size_t i = 0; i < len;) {
    if (mlen && len - i >= mlen && memcmp(data + i, mask, mlen) == 0) {
      fputs(mask_as, file);
      i += mlen;
    }

    else {
      fputc(data[i++], file);
    }
  }

  return fclose(file);
}

static char root[4096], bindir[4096];

static int run_case(const SCREENS_APP *app, const SCREENS_CASE *test_case,
                    const char *scratch, const char *out, const char *bin) {
  SCREENS_RUN *run = calloc(1, sizeof *run);
  if (run == NULL) {
    return -1;
  }

  run->scratch = scratch;
  run->out = out;
  run->bin = bin;
  run->root = root;
  run->bindir = bindir;
  run->argv[0] = bin;
  /* through the nodes too: node steps work, and every dump is checked
   * against what the app says it drew (ctui_pty_check_screen()) */
  run->spawn = (CTUI_PTY_SPAWN){.argv = run->argv,
                                .env = run->env,
                                .rows = test_case->rows,
                                .cols = test_case->cols,
                                .nodes = 1};
  int ret = -1;

  if (app->prepare(test_case, run) != 0 || run->full) {
    fprintf(stderr, "%s/%s: its fixture failed\n", app->name, test_case->name);
    stop_bg(run);
    goto done;
  }

  CTUI_PTY *pty = ctui_pty_spawn(&run->spawn);
  if (pty == NULL) {
    fprintf(stderr, "%s/%s: no pty\n", app->name, test_case->name);
    stop_bg(run);
    goto done;
  }

  char *dump = NULL;
  char *styles = NULL;
  size_t len = 0;
  size_t slen = 0;
  FILE *file = open_memstream(&dump, &len);
  FILE *style_file = open_memstream(&styles, &slen);

  if (ctui_harness_steps(pty, test_case->steps, file, style_file) != 0) {
    fprintf(stderr, "%s/%s: a wait failed (in its .txt)\n", app->name,
            test_case->name);
  }

  ctui_pty_close(pty, file);
  fclose(file);
  fclose(style_file);
  char path[4096];

  snprintf(path, sizeof path, "%s/%s.txt", out, test_case->name);
  ret = write_masked(path, dump, len, run->mask, run->mask_as);
  snprintf(path, sizeof path, "%s/%s.style", out, test_case->name);
  ret |= write_masked(path, styles, slen, NULL, NULL);
  free(dump);
  free(styles);
  stop_bg(run);

  if (app->finish) {
    app->finish(test_case, run);
  }

done:
  free(run);
  return ret;
}

int main(int argc, char **argv) {
  const char *scratch = getenv("SCRATCH");
  if (argc != 4 || scratch == NULL) {
    fprintf(stderr, "usage: SCRATCH=DIR [ONLY='case ...'] %s APP OUTDIR BIN\n",
            argv[0]);
    return 2;
  }

  const SCREENS_APP *app = NULL;
  for (size_t i = 0; i < sizeof apps / sizeof *apps; i++) {
    if (strcmp(apps[i]->name, argv[1]) == 0) {
      app = apps[i];
    }
  }

  if (app == NULL) {
    fprintf(stderr, "%s: no cases for %s\n", argv[0], argv[1]);
    return 2;
  }

  /* build/bin/screens -> the checkout */
  if (realpath("/proc/self/exe", root) == NULL ||
      realpath(argv[3], bindir) == NULL) {
    fprintf(stderr, "%s: where am I, or %s?\n", argv[0], argv[3]);
    return 2;
  }

  for (int up = 0; up < 3; up++) {
    *strrchr(root, '/') = '\0';
  }

  *strrchr(bindir, '/') = '\0';
  mkdir(argv[2], 0755);
  ctui_log_init(E_ERR);
  const char *only = getenv("ONLY");
  int bad = 0;

  for (const SCREENS_CASE *test_case = app->cases; test_case->name;
       test_case++) {
    if (only && *only && !listed(only, test_case->name)) {
      continue;
    }

    bad |= run_case(app, test_case, scratch, argv[2], argv[3]) != 0;
  }

  return bad;
}
