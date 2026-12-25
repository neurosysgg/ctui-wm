/* base/kittyconf.c: asking kitty about kitty.conf lines -- against a fake
 * `kitty` on PATH that answers like the real script, fails, or hangs up.
 * (The real parser: `ctui-wm check` on a config with a bad option.) */
#define _POSIX_C_SOURCE 200809L

#include "base/kittyconf.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[] = "/tmp/ctui-wm-kittyconf-XXXXXX";

/* a fake kitty: the shell body after reading its stdin */
static void fake(const char *body) {
  char path[128];
  snprintf(path, sizeof path, "%s/kitty", g_dir);
  FILE *file = fopen(path, "w");

  if (file == NULL) {
    perror(path);
    exit(1);
  }

  fprintf(file, "#!/bin/sh\ncat > %s/in\n%s\n", g_dir, body);
  fclose(file);
  chmod(path, 0755);
}

int main(void) {
  ctui_log_init(E_WRN | E_ERR);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }

  char path[512];
  const char *env_path = getenv("PATH");
  char *saved = strdup(env_path ? env_path : "/usr/bin:/bin");

  snprintf(path, sizeof path, "%s:%s", g_dir, saved);
  setenv("PATH", path, 1);

  const char *lines[] = {"font_size 11", "fnot_size 9", "cursor_shape \"x\""};
  char *why[3];

  fake("echo '[[], [\"Ignoring unknown config key: fnot_size\"], "
       "[\"Invalid cursor shape: x\", \"second\"]]'");
  CTUI_TEST_ASSERT(
      ctui_wm_kitty_conf_check(lines, 3, why) == 0 && why[0] == NULL &&
          why[1] && !strcmp(why[1], "Ignoring unknown config key: fnot_size") &&
          why[2] && !strcmp(why[2], "Invalid cursor shape: x"),
      "kitty's first complaint per line, NULL for a good one");

  for (int i = 0; i < 3; i++) {
    free(why[i]);
  }

  char in[256] = "";
  snprintf(path, sizeof path, "%s/in", g_dir);
  FILE *file = fopen(path, "r");
  size_t got = file ? fread(in, 1, sizeof in - 1, file) : 0;

  in[got] = '\0';
  if (file) {
    fclose(file);
  }

  CTUI_TEST_ASSERT(!strcmp(in, "[\"font_size 11\",\"fnot_size 9\","
                               "\"cursor_shape \\\"x\\\"\"]"),
                   "the lines go to kitty as a JSON array: %s", in);

  fake("echo '[[]]'");
  CTUI_TEST_ASSERT(ctui_wm_kitty_conf_check(lines, 3, why) == -1 && !why[0] &&
                       !why[1] && !why[2],
                   "an answer for fewer lines: nothing known");
  fake("echo oops; exit 1");
  CTUI_TEST_ASSERT(ctui_wm_kitty_conf_check(lines, 3, why) == -1,
                   "kitty failing: nothing known");
  snprintf(path, sizeof path, "%s/kitty", g_dir);
  unlink(path);
  setenv("PATH", g_dir, 1);
  CTUI_TEST_ASSERT(ctui_wm_kitty_conf_check(lines, 3, why) == -1,
                   "no kitty at all: nothing known");

  setenv("PATH", saved, 1);
  free(saved);
  char remove_cmd[128];

  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf '%s'", g_dir);
  (void)!system(remove_cmd);
  ctui_log_shutdown();

  return ctui_test_summary();
}
