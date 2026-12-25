/* super/super_stall.c: a main loop stuck in a read on a pipe is reported
 * once, past its limit, with the phase it marked, the syscall and the
 * pipe its fd is -- what systemd's watchdog kill never said (session
 * 334) -- and not while it beats. */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "ctui.h"
#include "ctui_test.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int g_pipe[2];

static void sleep_ms(long ms) {
  struct timespec now = {.tv_sec = ms / 1000,
                         .tv_nsec = (ms % 1000) * 1000000L};
  nanosleep(&now, NULL);
}

/* the stuck read's end, a while later */
static void *release(void *arg) {
  sleep_ms((long)(intptr_t)arg);
  (void)!write(g_pipe[1], "x", 1);
  return NULL;
}

static int count(const char *hay, const char *needle) {
  int total = 0;
  for (const char *cur = hay; (cur = strstr(cur, needle)); cur++) {
    total++;
  }

  return total;
}

int main(void) {
  char path[] = "/tmp/ctui-wm-stall-XXXXXX";
  int out = mkstemp(path);
  int saved = dup(2);

  if (out < 0 || saved < 0 || pipe(g_pipe) != 0) {
    perror("setup");
    return 1;
  }

  dup2(out, 2);

  ctui_wm_super_stall_start(300);
  /* beating: no report however long it runs */
  for (int i = 0; i < 8; i++) {
    ctui_wm_super_stall_beat();
    sleep_ms(100);
  }

  /* stuck in a read for 1 s, then going again */
  ctui_wm_super_stall_phase("a test's read");
  ctui_wm_super_stall_beat();
  pthread_t thread;
  pthread_create(&thread, NULL, release, (void *)(intptr_t)1000);

  char ch;
  (void)!read(g_pipe[0], &ch, 1);
  pthread_join(thread, NULL);
  ctui_wm_super_stall_beat();
  sleep_ms(200);
  /* the loop's end: quiet however long the rest takes */
  ctui_wm_super_stall_stop();
  sleep_ms(500);

  fflush(stderr);
  dup2(saved, 2);
  char buf[4096] = "";
  FILE *file = fopen(path, "r");
  size_t got = file ? fread(buf, 1, sizeof buf - 1, file) : 0;

  buf[got] = '\0';
  if (file) {
    fclose(file);
  }

  unlink(path);
  printf("  -- %s", buf);

  CTUI_TEST_ASSERT(count(buf, "the main loop stuck") == 1,
                   "one report for one stall, none while it beat");
  CTUI_TEST_ASSERT(strstr(buf, "in \"a test's read\"") != NULL,
                   "the phase it marked last");
  /* read is syscall 0 on x86-64, 63 on aarch64: the number, then fd */
  char fdarg[32];

  snprintf(fdarg, sizeof fdarg, " 0x%x ", g_pipe[0]);
  CTUI_TEST_ASSERT(strstr(buf, fdarg) != NULL && strstr(buf, "-> pipe:["),
                   "the syscall with its fd, and what the fd is (a pipe)");
  CTUI_TEST_ASSERT(strstr(buf, "wchan ") && !strstr(buf, "wchan ?"),
                   "the kernel's wait channel");

  return ctui_test_summary();
}
