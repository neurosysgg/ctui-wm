/* The Wayland clients of src/compositor against a headless sway of the
 * suite's own (a scratch XDG_RUNTIME_DIR; skipped without sway): the
 * outputs (query, the hotplug watch through sway's create_output and
 * unplug), wlr-output-management (the heads, a scale applied and tested,
 * a bad one refused), the clipboard both ways (wlsel.c's one-shot calls,
 * wlclip.c's history following them, and serving its own), and the
 * window list's wlroots backend (wltop.c) with a kitty window: found,
 * activated, minimized, closed. */
/* mkdtemp/setenv/kill/strdup are POSIX, not C11 */
#define _GNU_SOURCE

#include "compositor/outman.h"
#include "compositor/outputs.h"
#include "compositor/windows.h"
#include "compositor/wlclip.h"
#include "compositor/wlsel.h"
#include "compositor/wltop.h"

#include "ctui.h"
#include "ctui_test.h"

#include <dirent.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char root[] = "/tmp/ctui-wm-wl-XXXXXX";

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void sleep_ms(long ms) {
  nanosleep(
      &(struct timespec){.tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000},
      NULL);
}

/* a child that dies with the suite */
static pid_t spawn(char *const *argv, const char *log) {
  fflush(NULL);
  pid_t pid = fork();

  if (pid == 0) {
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (!freopen(log, "w", stdout) || dup2(1, 2) < 0) {
      _exit(127);
    }

    execvp(argv[0], argv);
    _exit(127);
  }

  return pid;
}

static int swaymsg(const char *what) {
  char cmd[512];
  snprintf(cmd, sizeof cmd, "swaymsg -q '%s' >/dev/null 2>&1", what);
  return system(cmd);
}

/* --- outputs and their hotplug --- */

static void test_outputs(void) {
  CTUI_WM_OUTPUT outs[4];
  int count = ctui_wm_outputs_query(outs, 4);
  CTUI_TEST_ASSERT(count == 1 && strcmp(outs[0].name, "HEADLESS-1") == 0 &&
                       outs[0].width == 1280 && outs[0].height == 720,
                   "the one output, its size (%d: %s %dx%d)", count,
                   count > 0 ? outs[0].name : "", count > 0 ? outs[0].width : 0,
                   count > 0 ? outs[0].height : 0);
  CTUI_WM_OUTPUTS_WATCH *w = ctui_wm_outputs_watch_open();

  CTUI_TEST_ASSERT(w != NULL, "watching for hotplug");
  if (!w) {
    return;
  }

  swaymsg("create_output");
  int changed = 0;

  for (long end = now_ms() + 3000; !changed && now_ms() < end;) {
    struct pollfd poll_fd = {.fd = -1};
    if (ctui_wm_outputs_watch_prepare(w, &poll_fd)) {
      poll(&poll_fd, 1, 50);
      changed = ctui_wm_outputs_watch_dispatch(w, &poll_fd) > 0;
    }
  }

  count = ctui_wm_outputs_watch_list(w, outs, 4);
  CTUI_TEST_ASSERT(changed && count == 2, "a new output: noticed, two now (%d)",
                   count);
  swaymsg("output HEADLESS-2 unplug");
  changed = 0;

  for (long end = now_ms() + 3000; !changed && now_ms() < end;) {
    struct pollfd poll_fd = {.fd = -1};
    if (ctui_wm_outputs_watch_prepare(w, &poll_fd)) {
      poll(&poll_fd, 1, 50);
      changed = ctui_wm_outputs_watch_dispatch(w, &poll_fd) > 0;
    }
  }

  count = ctui_wm_outputs_watch_list(w, outs, 4);
  CTUI_TEST_ASSERT(changed && count == 1, "unplugged: one again (%d)", count);
  ctui_wm_outputs_watch_close(w);
}

/* --- wlr-output-management --- */

static void test_outman(void) {
  char err[256] = "";
  CTUI_WM_OUTMAN *outman = ctui_wm_outman_open(err, sizeof err);

  CTUI_TEST_ASSERT(outman != NULL, "output management (%s)", err);
  if (!outman) {
    return;
  }

  const CTUI_WM_OUTHEAD *heads;
  int count = ctui_wm_outman_heads(outman, &heads);
  CTUI_TEST_ASSERT(count == 1 && heads[0].enabled && heads[0].scale == 1.0 &&
                       heads[0].mode_count >= 1,
                   "the head, on, at scale 1 (%d)", count);
  CTUI_WM_OUTPUT_CFG set = {.name = "HEADLESS-1",
                            .enabled = 1,
                            .scale = 2,
                            .transform = -1,
                            .adaptive_sync = -1};

  CTUI_TEST_ASSERT(ctui_wm_outman_apply(outman, &set, 1, 1, err, sizeof err) ==
                       0,
                   "scale 2: would work (%s)", err);
  CTUI_TEST_ASSERT(ctui_wm_outman_apply(outman, &set, 1, 0, err, sizeof err) ==
                       0,
                   "applied (%s)", err);
  CTUI_WM_OUTPUT outs[2];

  count = ctui_wm_outputs_query(outs, 2);
  CTUI_TEST_ASSERT(count == 1 && outs[0].width == 640 && outs[0].height == 360,
                   "the logical size halved (%dx%d)",
                   count > 0 ? outs[0].width : 0,
                   count > 0 ? outs[0].height : 0);
  ctui_wm_outman_refresh(outman);
  count = ctui_wm_outman_heads(outman, &heads);
  CTUI_TEST_ASSERT(count == 1 && heads[0].scale == 2.0 &&
                       !ctui_wm_outman_differs(&heads[0], &set),
                   "read back: nothing left to change");
  CTUI_WM_OUTPUT_CFG back = set;

  back.scale = 1;
  ctui_wm_outman_apply(outman, &back, 1, 0, err, sizeof err);
  CTUI_WM_OUTPUT_CFG off = {
      .name = "HEADLESS-1", .enabled = 0, .transform = -1, .adaptive_sync = -1};

  CTUI_TEST_ASSERT(ctui_wm_outman_apply(outman, &off, 1, 1, err, sizeof err) ==
                       0,
                   "turning the only output off: a test only (%s)", err);
  ctui_wm_outman_refresh(outman);
  count = ctui_wm_outman_heads(outman, &heads);
  CTUI_TEST_ASSERT(count == 1 && heads[0].enabled && heads[0].scale == 1.0,
                   "still on, back at scale 1");
  ctui_wm_outman_close(outman);
}

/* --- the clipboard --- */

static char g_got[256];
static int g_gots;

static void on_got(CTUI_WM_WLCLIP *clip, const char *text, size_t len,
                   void *userdata) {
  (void)clip, (void)userdata;
  snprintf(g_got, sizeof g_got, "%.*s", (int)len, text ? text : "(not text)");
  g_gots++;
}

static void clip_pump(CTUI_WM_WLCLIP *clip, int ms) {
  for (long end = now_ms() + ms; now_ms() < end;) {
    struct pollfd pfds[CTUI_WM_WLCLIP_MAX_WRITES + 2];
    int count =
        ctui_wm_wlclip_prepare(clip, pfds, CTUI_WM_WLCLIP_MAX_WRITES + 2);

    /* dispatch after every prepare, ready or not, as the supervisor's
     * loop does: prepare holds libwayland's read */
    poll(pfds, (nfds_t)count, 20);
    ctui_wm_wlclip_dispatch(clip, pfds, count, now_ms());
    ctui_wm_wlclip_tick(clip, now_ms());
  }
}

static void test_clipboard(void) {
  CTUI_WM_WLCLIP clip = {.got = on_got};
  CTUI_TEST_ASSERT(ctui_wm_wlclip_open(&clip) == 0 &&
                       ctui_wm_wlclip_connected(&clip),
                   "the clipboard history's data-control client");
  CTUI_WM_WLSEL_ITEM items[] = {
      {"text/plain;charset=utf-8", "copied by an app", 16},
      {"text/uri-list", "file:///tmp/x\r\n", 15}};

  CTUI_TEST_ASSERT(ctui_wm_wlsel_serve(items, 2) == 0,
                   "an app's selection set (wlsel, a detached child)");
  for (long end = now_ms() + 3000; !g_gots && now_ms() < end;) {
    clip_pump(&clip, 50);
  }

  CTUI_TEST_ASSERT(strcmp(g_got, "copied by an app") == 0,
                   "the history read its text (%s)", g_got);
  const char *want[] = {"text/uri-list", "text/plain"};
  char *out = NULL;
  size_t len = 0;
  int which = -1;

  CTUI_TEST_ASSERT(ctui_wm_wlsel_get(want, 2, 2000, &out, &len, &which) == 0 &&
                       which == 0 && strcmp(out, "file:///tmp/x\r\n") == 0,
                   "read back by type: the first wanted that's offered");
  free(out);

  /* the history's own selection: served to a paste */
  ctui_wm_wlclip_set(&clip, "from the history", 16);
  clip_pump(&clip, 200);
  const char *text[] = {"text/plain;charset=utf-8"};
  out = NULL;
  pid_t pid = fork();

  if (pid == 0) {
    /* the paste: the history serves it meanwhile */
    char *got = NULL;
    size_t size = 0;
    int ok = ctui_wm_wlsel_get(text, 1, 2000, &got, &size, &which) == 0 &&
             strcmp(got, "from the history") == 0;

    _exit(ok ? 0 : 1);
  }

  int status = -1;
  for (long end = now_ms() + 3000; now_ms() < end;) {
    clip_pump(&clip, 20);
    if (waitpid(pid, &status, WNOHANG) == pid) {
      break;
    }
  }

  CTUI_TEST_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0,
                   "its own text pasted elsewhere");
  int before = g_gots;

  CTUI_TEST_ASSERT(ctui_wm_wlsel_clear() == 0, "emptied by someone else");
  clip_pump(&clip, CTUI_WM_WLCLIP_EMPTY_MS + 300);
  CTUI_TEST_ASSERT(g_gots == before, "an empty selection isn't an entry");
  ctui_wm_wlclip_close(&clip);
}

/* --- the window list's wlroots backend --- */

static int g_win_changes;

static void win_changed(CTUI_WM_WINDOWS *windows, void *userdata) {
  (void)windows, (void)userdata;
  g_win_changes++;
}

static void win_pump(CTUI_WM_WINDOWS *windows, int ms) {
  for (long end = now_ms() + ms; now_ms() < end;) {
    struct pollfd poll_fd = {.fd = -1};
    if (ctui_wm_windows_prepare(windows, &poll_fd)) {
      poll(&poll_fd, 1, 20);
      ctui_wm_windows_dispatch(windows, &poll_fd);
    }

    else {
      sleep_ms(20);
    }

    ctui_wm_windows_tick(windows, now_ms());
  }
}

static const CTUI_WM_WINDOW *win_of(CTUI_WM_WINDOWS *windows, const char *cls) {
  for (int i = 0; i < windows->count; i++) {
    if (windows->windows[i].cls && strcmp(windows->windows[i].cls, cls) == 0) {
      return &windows->windows[i];
    }
  }

  return NULL;
}

static void test_windows(void) {
  CTUI_WM_WINDOWS windows;
  ctui_wm_windows_init(&windows);
  windows.changed = win_changed;
  CTUI_TEST_ASSERT(ctui_wm_wltop_open(&windows) == 0,
                   "the wlroots window list");

  if (system("command -v kitty >/dev/null") != 0) {
    printf("  -- no kitty: its window skipped\n");
    ctui_wm_windows_free(&windows);
    return;
  }

  char log[128];
  snprintf(log, sizeof log, "%s/kitty.log", root);
  char *argv[] = {"kitty",
                  "--class",
                  "wltest",
                  "-T",
                  "A window",
                  "-o",
                  "font_size=10",
                  "-o",
                  "confirm_os_window_close=0",
                  "sh",
                  "-c",
                  "sleep 60",
                  NULL};
  pid_t kitty = spawn(argv, log);

  if (kitty <= 0) {
    ctui_wm_windows_free(&windows);
    return;
  }

  const CTUI_WM_WINDOW *win = NULL;
  for (long end = now_ms() + 8000; !win && now_ms() < end;) {
    win_pump(&windows, 50);
    win = win_of(&windows, "wltest");
  }

  CTUI_TEST_ASSERT(win && strcmp(win->caption, "A window") == 0 &&
                       strncmp(win->id, "wlr-", 4) == 0 && g_win_changes > 0,
                   "kitty's window listed: its app_id, title, a wlr- id");
  if (win) {
    char id[64];
    snprintf(id, sizeof id, "%s", win->id);
    CTUI_TEST_ASSERT(ctui_wm_windows_command(&windows, "minimize", id) == 0,
                     "minimize asked");
    win_pump(&windows, 300);
    CTUI_TEST_ASSERT(ctui_wm_windows_command(&windows, "activate", id) == 0,
                     "activate asked");
    win_pump(&windows, 300);
    CTUI_BUF json = {0};

    ctui_wm_windows_json(&windows, &json);
    CTUI_TEST_ASSERT(json.s && strstr(json.s, "A window"),
                     "in the JSON the zones get");
    free(json.s);
    CTUI_TEST_ASSERT(ctui_wm_windows_command(&windows, "close", id) == 0,
                     "close asked");

    for (long end = now_ms() + 3000;
         win_of(&windows, "wltest") && now_ms() < end;) {
      win_pump(&windows, 50);
    }

    CTUI_TEST_ASSERT(!win_of(&windows, "wltest"), "closed: gone from the list");
    CTUI_TEST_ASSERT(ctui_wm_windows_command(&windows, "close", "wlr-999") != 0,
                     "an unknown window refused");
  }

  kill(kitty, SIGTERM);
  waitpid(kitty, NULL, 0);
  ctui_wm_windows_free(&windows);
}

int main(void) {
  ctui_log_init(E_ALL);
  if (system("command -v sway >/dev/null && command -v swaymsg >/dev/null") !=
      0) {
    printf("  -- no sway: skipped\n");
    return ctui_test_summary();
  }

  if (!mkdtemp(root)) {
    perror("mkdtemp");
    return 1;
  }

  chmod(root, 0700);
  setenv("XDG_RUNTIME_DIR", root, 1);
  unsetenv("WAYLAND_DISPLAY");
  unsetenv("DISPLAY");
  unsetenv("SWAYSOCK");
  setenv("WLR_BACKENDS", "headless", 1);
  setenv("WLR_LIBINPUT_NO_DEVICES", "1", 1);
  char conf[128];
  char log[128];
  snprintf(conf, sizeof conf, "%s/sway.conf", root);
  FILE *file = fopen(conf, "w");

  if (file) {
    fputs("output HEADLESS-1 resolution 1280x720\n", file);
    fclose(file);
  }

  snprintf(log, sizeof log, "%s/sway.log", root);
  char *argv[] = {"sway", "--unsupported-gpu", "-c", conf, NULL};
  pid_t sway = spawn(argv, log);

  if (sway <= 0) {
    return 1;
  }

  /* its sockets: wayland-N and sway-ipc.*.sock */
  char display_name[64] = "";
  char ipc[256] = "";

  for (long end = now_ms() + 5000;
       (!display_name[0] || !ipc[0]) && now_ms() < end;) {
    DIR *folder = opendir(root);
    struct dirent *entry;

    while (folder && (entry = readdir(folder))) {
      if (!strncmp(entry->d_name, "wayland-", 8) &&
          !strchr(entry->d_name, '.')) {
        snprintf(display_name, sizeof display_name, "%s", entry->d_name);
      }

      else if (!strncmp(entry->d_name, "sway-ipc.", 9)) {
        snprintf(ipc, sizeof ipc, "%s/%s", root, entry->d_name);
      }
    }

    if (folder) {
      closedir(folder);
    }

    sleep_ms(50);
  }

  CTUI_TEST_ASSERT(display_name[0] && ipc[0], "a headless sway (%s)",
                   display_name);
  if (display_name[0] && ipc[0]) {
    setenv("WAYLAND_DISPLAY", display_name, 1);
    setenv("SWAYSOCK", ipc, 1);
    sleep_ms(300);
    test_outputs();
    test_outman();
    test_clipboard();
    test_windows();
  }

  kill(sway, SIGTERM);
  waitpid(sway, NULL, 0);
  char cmd[128];

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
  if (system(cmd) != 0) {
    printf("  -- couldn't remove %s\n", root);
  }

  return ctui_test_summary();
}
