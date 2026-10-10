/* brightness.h without powerdevil: ddcutil's output parsed, then the local
 * side run for real against a fake ddcutil (a script writing its calls
 * down) and a fake /sys/class/backlight: detect, one getvcp per monitor, a
 * monitor without brightness dropped, a wheel's steps collapsed into the
 * latest set, a backlight read and re-read. And powerdevil's displays
 * (tools/upower_fake.py) on a private bus, then without it the backlight
 * set through logind (tools/logind_fake.py; tests/bus_fake.h). */
/* mkdtemp/setenv are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "services/brightness.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static char g_dir[] = "/tmp/ctui-wm-brightness-XXXXXX";

/* `ddcutil detect --brief` as it prints on the user's machine, plus a
 * display ddcutil can't talk to */
static const char DETECT[] = "Display 1\n"
                             "   I2C bus:          /dev/i2c-2\n"
                             "   DRM connector:    card1-HDMI-A-1\n"
                             "   drm_connector_id: 828\n"
                             "   Monitor:          MSI:MPG322UX OLED:\n"
                             "\n"
                             "Invalid display\n"
                             "   I2C bus:          /dev/i2c-5\n"
                             "   DRM connector:    card1-eDP-1\n"
                             "\n"
                             "Display 2\n"
                             "   I2C bus:          /dev/i2c-3\n"
                             "   DRM connector:    card1-DP-1\n"
                             "   drm_connector_id: 833\n"
                             "   Monitor:          LEN:G27qc-30:URB6H7N3\n"
                             "\n"
                             "Display 3\n"
                             "   I2C bus:          /dev/i2c-7\n"
                             "   Monitor:          ACME:Old:\n";

static void test_parse(void) {
  CTUI_WM_BRIGHTNESS br;
  ctui_wm_brightness_init(&br);
  CTUI_TEST_ASSERT(ctui_wm_brightness_parse_detect(&br, DETECT) == 3 &&
                       br.count == 3,
                   "three monitors, the invalid one left out (%d)", br.count);
  CTUI_TEST_ASSERT(
      strcmp(br.displays[0].name, "HDMI-A-1") == 0 && br.displays[0].i2c == 2 &&
          strcmp(br.displays[0].label, "MSI MPG322UX OLED") == 0,
      "named by connector, labelled maker + model (%s)", br.displays[0].label);
  CTUI_TEST_ASSERT(strcmp(br.displays[1].name, "DP-1") == 0 &&
                       strcmp(br.displays[1].label, "LEN G27qc-30") == 0,
                   "the serial isn't in the label (%s)", br.displays[1].label);
  CTUI_TEST_ASSERT(strcmp(br.displays[2].name, "i2c-7") == 0 &&
                       !br.displays[2].loaded,
                   "no connector: named by its bus; nothing read yet");
  CTUI_WM_DISPLAY *d = &br.displays[0];
  CTUI_TEST_ASSERT(ctui_wm_brightness_parse_vcp(d, "VCP 10 C 70 100\n") == 0 &&
                       d->value == 70 && d->max == 100 && d->loaded,
                   "getvcp --terse");
  CTUI_TEST_ASSERT(ctui_wm_brightness_parse_vcp(d, "VCP 10 ERR\n") == -1 &&
                       ctui_wm_brightness_parse_vcp(d, "") == -1,
                   "an error, or nothing: not a level");
  ctui_wm_brightness_free(&br);
}

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* the supervisor's loop, until no job runs (or 5 s) */
static void settle(CTUI_WM_BRIGHTNESS *br) {
  long until = now_ms() + 5000;
  struct pollfd pfd;
  while (ctui_wm_brightness_prepare(br, &pfd) && now_ms() < until) {
    poll(&pfd, 1, 100);
    ctui_wm_brightness_dispatch(br, &pfd, now_ms());
  }
}

static char *slurp(const char *path) {
  static char buf[8192];
  buf[0] = '\0';
  FILE *f = fopen(path, "r");
  if (f) {
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = '\0';
    fclose(f);
  }
  return buf;
}

static void put(const char *path, const char *text) {
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
}

static int g_changes;
static void on_change(CTUI_WM_BRIGHTNESS *br, void *userdata) {
  (void)br;
  (void)userdata;
  g_changes++;
}

static void test_local(void) {
  char path[8500], log[4200], det[4200];
  snprintf(log, sizeof log, "%s/calls", g_dir);
  snprintf(det, sizeof det, "%s/detect", g_dir);
  put(det, DETECT);
  /* the fake: HDMI-A-1 at 40, DP-1 fails silently (no output: not the
   * previous job's), i2c-7 at 10/50; a set
   * takes a moment, so the wheel's next steps pile up behind it */
  snprintf(path, sizeof path, "%s/ddcutil", g_dir);
  FILE *f = fopen(path, "w");
  if (f) {
    fprintf(f,
            "#!/bin/sh\n"
            "echo \"$*\" >> '%s'\n"
            "case \"$*\" in\n"
            "detect*) cat '%s' ;;\n"
            "'--bus 2 getvcp'*) echo 'VCP 10 C 40 100' ;;\n"
            "'--bus 3 getvcp'*) exit 1 ;;\n"
            "'--bus 7 getvcp'*) echo 'VCP 10 C 10 50' ;;\n"
            "*setvcp*) sleep 0.3 ;;\n"
            "esac\n",
            log, det);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
  chmod(path, 0755);
  setenv("CTUI_WM_DDCUTIL", path, 1);
  char bl[4200];
  snprintf(bl, sizeof bl, "%s/backlight", g_dir);
  setenv("CTUI_WM_BACKLIGHT_DIR", bl, 1);
  mkdir(bl, 0700);
  snprintf(path, sizeof path, "%s/intel_backlight", bl);
  mkdir(path, 0700);
  snprintf(path, sizeof path, "%s/intel_backlight/max_brightness", bl);
  put(path, "1000\n");
  snprintf(path, sizeof path, "%s/intel_backlight/brightness", bl);
  put(path, "300\n");

  CTUI_WM_BRIGHTNESS br;
  ctui_wm_brightness_init(&br);
  br.changed = on_change;
  /* powerdevil turned out missing CTUI_WM_BRIGHTNESS_LOCAL_MS ago */
  long now = now_ms();
  br.local_at_ms = now;
  CTUI_TEST_ASSERT(ctui_wm_brightness_next_ms(&br, now) == 0,
                   "going local is due");
  ctui_wm_brightness_tick(&br, now);
  CTUI_TEST_ASSERT(br.local && br.count == 1 && br.displays[0].loaded &&
                       br.displays[0].internal &&
                       ctui_wm_brightness_percent(&br.displays[0]) == 30,
                   "the backlight right away (%d)", br.count);
  settle(&br);
  CTUI_BUF json = {0};
  ctui_wm_brightness_json(&br, &json);
  CTUI_TEST_ASSERT(
      strstr(json.s, "\"name\":\"HDMI-A-1\",\"label\":\"MSI "
                     "MPG322UX OLED\",\"percent\":40") &&
          strstr(json.s, "\"name\":\"i2c-7\"") &&
          strstr(json.s, "\"percent\":20") && !strstr(json.s, "DP-1"),
      "the monitors read, the one without brightness gone (%s)", json.s);
  free(json.s);
  CTUI_TEST_ASSERT(strcmp(slurp(log), "detect --brief\n"
                                      "--bus 2 getvcp 10 --terse\n"
                                      "--bus 3 getvcp 10 --terse\n"
                                      "--bus 7 getvcp 10 --terse\n") == 0,
                   "one detect, one getvcp each, one at a time (%s)",
                   slurp(log));

  /* a fast wheel: the first step goes out, the rest wait and collapse */
  put(log, "");
  for (int i = 0; i < 4; i++) {
    ctui_wm_brightness_step(&br, "HDMI-A-1", 5);
  }
  CTUI_TEST_ASSERT(ctui_wm_brightness_percent(&br.displays[1]) == 60,
                   "the store follows every step at once");
  settle(&br);
  CTUI_TEST_ASSERT(strcmp(slurp(log), "--bus 2 setvcp 10 45 --noverify\n"
                                      "--bus 2 setvcp 10 60 --noverify\n") == 0,
                   "steps behind a set in flight: only the latest (%s)",
                   slurp(log));

  /* the brightness keys moved the backlight: seen at the next re-read */
  put(path, "800\n");
  g_changes = 0;
  now = now_ms();
  ctui_wm_brightness_tick(&br, now);
  CTUI_TEST_ASSERT(g_changes == 0, "not before the re-read is due");
  ctui_wm_brightness_tick(&br, now + CTUI_WM_BRIGHTNESS_REREAD_MS);
  CTUI_TEST_ASSERT(g_changes == 1 &&
                       ctui_wm_brightness_percent(&br.displays[0]) == 80,
                   "re-read (%d)", ctui_wm_brightness_percent(&br.displays[0]));
  CTUI_TEST_ASSERT(ctui_wm_brightness_set(&br, "intel_backlight", 50) == -1 &&
                       ctui_wm_brightness_percent(&br.displays[0]) == 50,
                   "no logind bus: the store moves, the set says it failed");
  ctui_wm_brightness_free(&br);
  CTUI_TEST_ASSERT(!br.local && !br.job, "freed: nothing left running");
}

/* --- powerdevil's ScreenBrightness, then logind --- */

static char g_json[2048];

static void bus_change(CTUI_WM_BRIGHTNESS *br, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};
  ctui_wm_brightness_json(br, &out);
  snprintf(g_json, sizeof g_json, "%s", out.s ? out.s : "");
  free(out.s);
}

static int json_has(void *text) { return strstr(g_json, text) != NULL; }

static int has_not(void *text) { return !strstr(g_json, text); }

static void test_bus(void) {
  BUS_FAKE f;
  if (bus_fake_open(&f) != 0) {
    return;
  }
  CTUI_TEST_ASSERT(bus_fake_run(&f, "upower",
                                "org.kde.Solid.PowerManagement.PolicyAgent",
                                NULL) == 0,
                   "the fake powerdevil is up");
  CTUI_WM_BRIGHTNESS br;
  ctui_wm_brightness_init(&br);
  br.changed = bus_change;
  br.system = f.bus;
  CTUI_TEST_ASSERT(ctui_wm_brightness_bus(&br, f.bus) == 0, "on the bus");
  CTUI_TEST_ASSERT(
      bus_fake_until(&f, json_has, "DELL", 3000) &&
          bus_fake_until(&f, json_has, "Built-in", 3000) &&
          strstr(g_json, "{\"name\":\"display1\",\"label\":\"DELL U2720Q\","
                         "\"percent\":40,\"internal\":false}") &&
          strstr(g_json, "\"percent\":30,\"internal\":true"),
      "powerdevil's displays read (%s)", g_json);
  CTUI_TEST_ASSERT(
      ctui_wm_brightness_set(&br, "display0", 50) == 0 &&
          bus_fake_logged(&f, "upower", "SetBrightness display0 200", 3000) &&
          bus_fake_until(&f, json_has, "\"percent\":50", 3000),
      "set: powerdevil asked in its own units");
  CTUI_TEST_ASSERT(
      ctui_wm_brightness_step(&br, "display1", -15) == 0 &&
          bus_fake_logged(&f, "upower", "SetBrightness display1 25", 3000) &&
          ctui_wm_brightness_set(&br, "display9", 10) == -1,
      "a step from where it is; an unknown display refused");
  bus_fake_signal(&f, "upower", SIGHUP);
  CTUI_TEST_ASSERT(bus_fake_until(&f, has_not, "DELL", 3000),
                   "the monitor unplugged: gone");
  bus_fake_signal(&f, "upower", SIGHUP);
  CTUI_TEST_ASSERT(bus_fake_until(&f, json_has, "DELL", 3000),
                   "plugged back in: there again");

  /* powerdevil gone: the backlight, set through logind */
  char dir[4200], path[4300];
  snprintf(dir, sizeof dir, "%s/bus-backlight", g_dir);
  mkdir(dir, 0700);
  setenv("CTUI_WM_BACKLIGHT_DIR", dir, 1);
  snprintf(path, sizeof path, "%s/intel_backlight", dir);
  mkdir(path, 0700);
  snprintf(path, sizeof path, "%s/intel_backlight/max_brightness", dir);
  put(path, "1000\n");
  snprintf(path, sizeof path, "%s/intel_backlight/brightness", dir);
  put(path, "300\n");
  setenv("CTUI_WM_DDCUTIL", "/bin/true", 1);
  bus_fake_signal(&f, "upower", SIGTERM);
  CTUI_TEST_ASSERT(bus_fake_until(&f, has_not, "DELL", 3000) && !br.owner,
                   "powerdevil gone: its displays dropped");
  long now = now_ms();
  long due = ctui_wm_brightness_next_ms(&br, now);
  CTUI_TEST_ASSERT(due > 0 && due <= CTUI_WM_BRIGHTNESS_LOCAL_MS,
                   "local in a while (%ld ms)", due);
  ctui_wm_brightness_tick(&br, now + due);
  CTUI_TEST_ASSERT(br.local && strstr(g_json, "intel_backlight"),
                   "then the backlight, locally");
  bus_fake_run(&f, "logind", "org.freedesktop.login1", NULL);
  CTUI_TEST_ASSERT(ctui_wm_brightness_set(&br, "intel_backlight", 70) == 0 &&
                       bus_fake_logged(&f, "logind",
                                       "SetBrightness backlight "
                                       "intel_backlight 700",
                                       3000),
                   "set through logind");
  settle(&br);
  ctui_wm_brightness_free(&br);
  unsetenv("CTUI_WM_DDCUTIL");
  unsetenv("CTUI_WM_BACKLIGHT_DIR");
  bus_fake_close(&f);
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }
  test_parse();
  test_local();
  test_bus();
  char cmd[4200];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
  if (system(cmd) != 0) {
    fprintf(stderr, "couldn't remove %s\n", g_dir);
  }
  return ctui_test_summary();
}
