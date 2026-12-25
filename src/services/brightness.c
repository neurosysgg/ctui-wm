/* fork/pipe2/prctl are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "services/brightness.h"

#include "base/spawn.h"
#include "json/json.h"

#include "ctui.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CTUI_WM_SB_NAME "org.kde.ScreenBrightness"
#define CTUI_WM_SB_PATH "/org/kde/ScreenBrightness"
#define CTUI_WM_SB_DISPLAY CTUI_WM_SB_NAME ".Display"
/* SetBrightness flags: no OSD (the slider shows the level itself) */
#define CTUI_WM_SB_SUPPRESS_OSD 1u

void ctui_wm_brightness_init(CTUI_WM_BRIGHTNESS *brightness) {
  *brightness = (CTUI_WM_BRIGHTNESS){0};
}

static void changed(CTUI_WM_BRIGHTNESS *brightness) {
  if (brightness->changed) {
    brightness->changed(brightness, brightness->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static CTUI_WM_DISPLAY *find(CTUI_WM_BRIGHTNESS *brightness, const char *name) {
  for (int i = 0; name && i < brightness->count; i++) {
    if (strcmp(brightness->displays[i].name, name) == 0) {
      return &brightness->displays[i];
    }
  }

  return NULL;
}

CTUI_WM_DISPLAY *ctui_wm_brightness_display(CTUI_WM_BRIGHTNESS *brightness,
                                            const char *name) {
  CTUI_WM_DISPLAY *display = find(brightness, name);
  if (display) {
    return display;
  }

  brightness->displays =
      realloc(brightness->displays,
              (size_t)(brightness->count + 1) * sizeof *brightness->displays);
  display = &brightness->displays[brightness->count++];
  *display = (CTUI_WM_DISPLAY){.name = strdup(name), .i2c = -1, .want = -1};

  return display;
}

static void remove_display(CTUI_WM_BRIGHTNESS *brightness,
                           CTUI_WM_DISPLAY *display) {
  free(display->name);
  free(display->label);
  int i = (int)(display - brightness->displays);

  memmove(display, display + 1,
          (size_t)(brightness->count - i - 1) * sizeof *display);
  brightness->count--;
}

static void clear(CTUI_WM_BRIGHTNESS *brightness) {
  while (brightness->count) {
    remove_display(brightness, &brightness->displays[0]);
  }

  free(brightness->displays);
  brightness->displays = NULL;
}

int ctui_wm_brightness_percent(const CTUI_WM_DISPLAY *display) {
  return display->max > 0
             ? (int)((double)display->value * 100 / display->max + 0.5)
             : 0;
}

void ctui_wm_brightness_json(const CTUI_WM_BRIGHTNESS *brightness,
                             CTUI_BUF *out) {
  ctui_buf_printf(out, ",\"displays\":[");
  int total = 0;

  for (int i = 0; i < brightness->count; i++) {
    const CTUI_WM_DISPLAY *display = &brightness->displays[i];
    if (!display->loaded) {
      continue;
    }

    ctui_buf_printf(out, "%s{\"name\":", total++ ? "," : "");
    ctui_json_quote(out, display->name);
    ctui_buf_printf(out, ",\"label\":");
    ctui_json_quote(out, display->label ? display->label : display->name);
    ctui_buf_printf(out, ",\"percent\":%d,\"internal\":%s}",
                    ctui_wm_brightness_percent(display),
                    display->internal ? "true" : "false");
  }

  if (brightness->more) {
    brightness->more(out, &total, brightness->more_data);
  }

  ctui_buf_printf(out, "]");
}

/* --- driven locally: ddcutil and backlights --- */

enum { JOB_NONE, JOB_DETECT, JOB_GET, JOB_SET };

static long mono_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static const char *ddcutil(void) {
  const char *value = getenv("CTUI_WM_DDCUTIL");
  return value && *value ? value : "ddcutil";
}

static const char *backlight_dir(void) {
  const char *value = getenv("CTUI_WM_BACKLIGHT_DIR");
  return value && *value ? value : "/sys/class/backlight";
}

/* the number in dir/name/file, or -1 */
static int read_int(const char *dir, const char *name, const char *file) {
  char path[4096];
  snprintf(path, sizeof path, "%s/%s/%s", dir, name, file);
  FILE *stream = fopen(path, "r");
  int value = -1;

  if (stream) {
    if (fscanf(stream, "%d", &value) != 1) {
      value = -1;
    }

    fclose(stream);
  }

  return value;
}

/* the backlights' levels into the store; 1 if anything changed */
static int backlights_read(CTUI_WM_BRIGHTNESS *brightness) {
  DIR *dir = opendir(backlight_dir());
  if (!dir) {
    return 0;
  }

  int any = 0;
  struct dirent *entry;

  while ((entry = readdir(dir))) {
    if (entry->d_name[0] == '.') {
      continue;
    }

    int value = read_int(backlight_dir(), entry->d_name, "brightness");
    int max = read_int(backlight_dir(), entry->d_name, "max_brightness");

    if (value < 0 || max <= 0) {
      continue;
    }

    CTUI_WM_DISPLAY *display = find(brightness, entry->d_name);
    if (!display) {
      display = ctui_wm_brightness_display(brightness, entry->d_name);
      set_str(&display->label, "Built-in display");
      display->internal = 1;
      any = 1;
    }

    if (display->i2c < 0 &&
        (display->value != value || display->max != max || !display->loaded)) {
      display->value = value;
      display->max = max;
      display->loaded = 1;
      any = 1;
    }
  }

  closedir(dir);
  return any;
}

int ctui_wm_brightness_parse_detect(CTUI_WM_BRIGHTNESS *brightness,
                                    const char *out) {
  /* blocks of "Display N" (or "Invalid display") and indented fields */
  int valid = 0;
  int i2c = -1;
  int count = 0;
  char connector[64] = "";
  char label[256] = "";

  for (const char *line = out;;) {
    size_t len = strcspn(line, "\n");
    const char *cur = line;

    while (*cur == ' ' || *cur == '\t') {
      cur++;
    }

    int top = cur == line && len;
    if (top || !*line) {
      /* a block ends: take the one before */
      if (valid && i2c >= 0) {
        char name[80];
        if (connector[0]) {
          const char *dash = strncmp(connector, "card", 4) == 0
                                 ? strchr(connector, '-')
                                 : NULL;
          snprintf(name, sizeof name, "%s", dash ? dash + 1 : connector);
        }

        else {
          snprintf(name, sizeof name, "i2c-%d", i2c);
        }

        CTUI_WM_DISPLAY *display = ctui_wm_brightness_display(brightness, name);
        display->i2c = i2c;
        set_str(&display->label, label[0] ? label : name);
        count++;
      }

      valid = top && strncmp(line, "Display ", 8) == 0;
      i2c = -1;
      connector[0] = label[0] = '\0';
    }

    else {
      const char *colon = memchr(cur, ':', len - (size_t)(cur - line));
      const char *value = colon ? colon + 1 : NULL;

      while (value && (*value == ' ' || *value == '\t')) {
        value++;
      }

      size_t vlen = value ? len - (size_t)(value - line) : 0;
      if (value && strncmp(cur, "I2C bus:", 8) == 0) {
        sscanf(value, "/dev/i2c-%d", &i2c);
      }

      else if (value && strncmp(cur, "DRM connector:", 14) == 0) {
        snprintf(connector, sizeof connector, "%.*s", (int)vlen, value);
      }

      else if (value && strncmp(cur, "Monitor:", 8) == 0) {
        /* "MFG:MODEL:SERIAL": maker and model */
        snprintf(label, sizeof label, "%.*s", (int)vlen, value);
        char *first_colon = strchr(label, ':');
        char *second_colon = first_colon ? strchr(first_colon + 1, ':') : NULL;

        if (second_colon) {
          *second_colon = '\0';
        }

        if (first_colon) {
          *first_colon = ' ';
        }
      }
    }

    if (!*line) {
      break;
    }

    line += len;
    line += *line == '\n';
  }

  return count;
}

int ctui_wm_brightness_parse_vcp(CTUI_WM_DISPLAY *display, const char *out) {
  int value;
  int max;

  if (sscanf(out, "VCP 10 C %d %d", &value, &max) != 2 || max <= 0) {
    return -1;
  }

  display->value = value;
  display->max = max;
  display->loaded = 1;

  return 0;
}

/* runs argv with its stdout on a pipe (non-blocking, in brightness->job_fd) and
 * stdin/stderr on /dev/null; the pipe EOFs when it exits */
static int job_run(CTUI_WM_BRIGHTNESS *brightness, int job,
                   char *const argv[]) {
  CTUI_WM_SPAWN spawn = {.argv = (const char *const *)argv,
                         .env = (const char *[]){"LC_ALL=C", NULL},
                         .out = CTUI_WM_SPAWN_PIPE,
                         .flags = CTUI_WM_SPAWN_TIED | CTUI_WM_SPAWN_PIDFD |
                                  CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    return -1;
  }

  brightness->job = job;
  brightness->job_fd = proc.out;
  brightness->job_pidfd = proc.pidfd;
  /* emptied, not just shortened: a job printing nothing must not parse
   * the last one's output */
  brightness->job_out.len = 0;

  if (brightness->job_out.s) {
    brightness->job_out.s[0] = '\0';
  }

  return 0;
}

/* the next ddcutil job, if none is running: a wanted level first, then a
 * monitor whose level isn't known yet */
static void job_next(CTUI_WM_BRIGHTNESS *brightness) {
  if (brightness->job || !brightness->local) {
    return;
  }

  CTUI_WM_DISPLAY *display = NULL;
  for (int i = 0; !display && i < brightness->count; i++) {
    if (brightness->displays[i].i2c >= 0 && brightness->displays[i].want >= 0) {
      display = &brightness->displays[i];
    }
  }

  for (int i = 0; !display && i < brightness->count; i++) {
    if (brightness->displays[i].i2c >= 0 && !brightness->displays[i].loaded) {
      display = &brightness->displays[i];
    }
  }

  if (!display) {
    return;
  }

  char bus[16];
  char value[16];

  snprintf(bus, sizeof bus, "%d", display->i2c);
  snprintf(value, sizeof value, "%d", display->want);
  char *get[] = {(char *)ddcutil(), "--bus", bus, "getvcp", "10",
                 "--terse",         NULL};
  char *set[] = {(char *)ddcutil(), "--bus", bus, "setvcp", "10", value,
                 "--noverify",      NULL};
  int job = display->want >= 0 ? JOB_SET : JOB_GET;

  display->want = -1;
  set_str(&brightness->job_display, display->name);

  if (job_run(brightness, job, job == JOB_SET ? set : get) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:BRIGHTNESS] - can't run %s\n", ddcutil());
  }

  else if (job == JOB_SET) {
    ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s to %s/%d (DDC/CI) @ tick %d\n",
              display->name, value, display->max, ctui_tick_advance());
  }
}

static void job_stop(CTUI_WM_BRIGHTNESS *brightness) {
  if (brightness->job) {
    close(brightness->job_fd);
    /* through the pidfd: the supervisor's waitpid(-1) may have reaped it
     * already, and its pid be someone else's by now */
    siginfo_t info;

    syscall(SYS_pidfd_send_signal, brightness->job_pidfd, SIGTERM, NULL, 0);
    waitid(P_PIDFD, (id_t)brightness->job_pidfd, &info, WEXITED);
    close(brightness->job_pidfd);
    brightness->job = JOB_NONE;
  }
}

static void job_done(CTUI_WM_BRIGHTNESS *brightness) {
  int job = brightness->job;
  close(brightness->job_fd);
  close(brightness->job_pidfd);
  brightness->job = JOB_NONE;
  const char *out = brightness->job_out.s ? brightness->job_out.s : "";
  CTUI_WM_DISPLAY *display = find(brightness, brightness->job_display);

  if (job == JOB_DETECT) {
    int count = ctui_wm_brightness_parse_detect(brightness, out);
    ctui_logf(count ? E_INF : E_WRN,
              "[CTUI_WM:BRIGHTNESS] - %s detect: %d DDC/CI monitor(s)%s\n",
              ddcutil(), count,
              count ? "" : " (is ddcutil installed, with i2c access?)");
  }

  else if (job == JOB_GET && display) {
    if (ctui_wm_brightness_parse_vcp(display, out) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s (%s) at %d/%d\n",
                display->name, display->label, display->value, display->max);
      changed(brightness);
    }

    else {
      ctui_logf(E_WRN,
                "[CTUI_WM:BRIGHTNESS] - %s tells no brightness: "
                "left out\n",
                display->name);
      remove_display(brightness, display);
    }
  }

  job_next(brightness);
}

/* powerdevil is gone (or never came): go local after a grace period */
static void local_soon(CTUI_WM_BRIGHTNESS *brightness) {
  if (!brightness->local) {
    brightness->local_at_ms = mono_ms() + CTUI_WM_BRIGHTNESS_LOCAL_MS;
  }
}

static void local_start(CTUI_WM_BRIGHTNESS *brightness, long now_ms) {
  brightness->local = 1;
  brightness->reread_at_ms = now_ms + CTUI_WM_BRIGHTNESS_REREAD_MS;

  if (backlights_read(brightness)) {
    changed(brightness);
  }

  char *detect[] = {(char *)ddcutil(), "detect", "--brief", NULL};
  if (job_run(brightness, JOB_DETECT, detect) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:BRIGHTNESS] - can't run %s\n", ddcutil());
  }

  ctui_logf(E_INF,
            "[CTUI_WM:BRIGHTNESS] - driving the displays without "
            "powerdevil @ tick %d\n",
            ctui_tick_advance());
}

static void local_stop(CTUI_WM_BRIGHTNESS *brightness) {
  job_stop(brightness);
  brightness->local = 0;
  brightness->local_at_ms = 0;
}

static int local_set(CTUI_WM_BRIGHTNESS *brightness, CTUI_WM_DISPLAY *display);

int ctui_wm_brightness_prepare(CTUI_WM_BRIGHTNESS *brightness,
                               struct pollfd *poll_fds) {
  if (!brightness->job) {
    return 0;
  }

  *poll_fds = (struct pollfd){.fd = brightness->job_fd, .events = POLLIN};
  return 1;
}

void ctui_wm_brightness_dispatch(CTUI_WM_BRIGHTNESS *brightness,
                                 const struct pollfd *poll_fds, long now_ms) {
  (void)now_ms;
  if (!brightness->job || poll_fds->fd != brightness->job_fd ||
      !poll_fds->revents) {
    return;
  }

  char buf[4096];
  for (;;) {
    ssize_t got = read(brightness->job_fd, buf, sizeof buf);
    if (got > 0) {
      ctui_buf_add(&brightness->job_out, buf, (size_t)got);
    }

    else if (got == 0 || (errno != EAGAIN && errno != EINTR)) {
      job_done(brightness);
      return;
    }

    else {
      return;
    }
  }
}

long ctui_wm_brightness_next_ms(const CTUI_WM_BRIGHTNESS *brightness,
                                long now_ms) {
  long at = brightness->local_at_ms;
  if (brightness->local) {
    at = brightness->reread_at_ms;
  }

  return at ? (at > now_ms ? at - now_ms : 0) : -1;
}

void ctui_wm_brightness_tick(CTUI_WM_BRIGHTNESS *brightness, long now_ms) {
  if (brightness->local_at_ms && now_ms >= brightness->local_at_ms) {
    brightness->local_at_ms = 0;
    if (!brightness->owner && !brightness->local) {
      local_start(brightness, now_ms);
    }
  }

  if (brightness->local && now_ms >= brightness->reread_at_ms) {
    brightness->reread_at_ms = now_ms + CTUI_WM_BRIGHTNESS_REREAD_MS;
    if (backlights_read(brightness)) {
      changed(brightness);
    }
  }
}

/* --- the bus side --- */

/* bumped when the calls in flight go stale (the service gone, the state
 * freed); process-wide on purpose: the async calls are floating and point
 * at the state, which a reload frees and inits again in place -- a count
 * kept in it would start over and match a late reply from before */
static unsigned g_generation;

typedef struct {
  CTUI_WM_BRIGHTNESS *br;
  unsigned generation;
  char name[];
} CALL;

static CALL *call_new(CTUI_WM_BRIGHTNESS *brightness, const char *name) {
  size_t len = strlen(name);
  CALL *call = malloc(sizeof(*call) + len + 1);

  call->br = brightness;
  call->generation = g_generation;
  memcpy(call->name, name, len + 1);

  return call;
}

static int call_live(const CALL *call) {
  return call->br->bus && call->generation == g_generation;
}

static int from_owner(const CTUI_WM_BRIGHTNESS *brightness,
                      sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return brightness->owner && sender && strcmp(sender, brightness->owner) == 0;
}

/* a display's a{sv} */
static int read_display(sd_bus_message *msg, CTUI_WM_DISPLAY *display) {
  int rc = sd_bus_message_enter_container(msg, 'a', "{sv}");
  while (rc >= 0 && (rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key;
    const char *type;
    const char *text;
    char type_at;

    if ((rc = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (rc = sd_bus_message_peek_type(msg, &type_at, &type)) < 0) {
      break;
    }

    if (strcmp(key, "Label") == 0 && strcmp(type, "s") == 0) {
      if ((rc = sd_bus_message_read(msg, "v", "s", &text)) >= 0) {
        set_str(&display->label, text);
      }
    }

    else if (strcmp(key, "Brightness") == 0 && strcmp(type, "i") == 0) {
      rc = sd_bus_message_read(msg, "v", "i", &display->value);
    }

    else if (strcmp(key, "MaxBrightness") == 0 && strcmp(type, "i") == 0) {
      rc = sd_bus_message_read(msg, "v", "i", &display->max);
    }

    else if (strcmp(key, "IsInternal") == 0 && strcmp(type, "b") == 0) {
      rc = sd_bus_message_read(msg, "v", "b", &display->internal);
    }

    else {
      rc = sd_bus_message_skip(msg, "v");
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
      break;
    }
  }

  return rc < 0 ? rc : sd_bus_message_exit_container(msg);
}

static int display_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_DISPLAY *display =
      call_live(call) ? find(call->br, call->name) : NULL;

  if (display && !sd_bus_message_is_method_error(msg, NULL) &&
      read_display(msg, display) >= 0) {
    if (!display->loaded) {
      ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s \"%s\" at %d%% @ tick %d\n",
                display->name, display->label ? display->label : "",
                ctui_wm_brightness_percent(display), ctui_tick_advance());
    }

    display->loaded = 1;
    changed(call->br);
  }

  free(call);
  return 0;
}

static void fetch_display(CTUI_WM_BRIGHTNESS *brightness, const char *name) {
  ctui_wm_brightness_display(brightness, name);
  char path[256];
  snprintf(path, sizeof path, CTUI_WM_SB_PATH "/%s", name);
  CALL *call = call_new(brightness, name);

  if (sd_bus_call_method_async(brightness->bus, NULL, brightness->owner, path,
                               "org.freedesktop.DBus.Properties", "GetAll",
                               display_reply, call, "s",
                               CTUI_WM_SB_DISPLAY) < 0) {
    free(call);
  }
}

/* DisplaysDBusNames (as, inside a variant or not): add what's new, drop
 * what's gone */
static int read_names(CTUI_WM_BRIGHTNESS *brightness, sd_bus_message *msg,
                      int in_variant) {
  int rc = in_variant ? sd_bus_message_enter_container(msg, 'v', "as") : 0;
  char **names = NULL;

  if (rc >= 0 && (rc = sd_bus_message_read_strv(msg, &names)) >= 0) {
    for (int i = brightness->count - 1; i >= 0; i--) {
      int keep = 0;
      for (char **names_at = names; names_at && *names_at; names_at++) {
        keep |= strcmp(*names_at, brightness->displays[i].name) == 0;
      }

      if (!keep) {
        remove_display(brightness, &brightness->displays[i]);
      }
    }

    for (char **names_at = names; names_at && *names_at; names_at++) {
      if (!find(brightness, *names_at)) {
        fetch_display(brightness, *names_at);
      }
    }

    for (char **names_at = names; names_at && *names_at; names_at++) {
      free(*names_at);
    }

    free(names);
  }

  if (rc >= 0 && in_variant) {
    rc = sd_bus_message_exit_container(msg);
  }

  return rc;
}

static int names_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;

  if (call_live(call) && !sd_bus_message_is_method_error(msg, NULL) &&
      read_names(call->br, msg, 1) >= 0) {
    changed(call->br);
  }

  free(call);
  return 0;
}

static void appeared(CTUI_WM_BRIGHTNESS *brightness, const char *owner) {
  g_generation++;
  local_stop(brightness);
  clear(brightness);
  set_str(&brightness->owner, owner);
  CALL *call = call_new(brightness, "");

  if (sd_bus_call_method_async(brightness->bus, NULL, owner, CTUI_WM_SB_PATH,
                               "org.freedesktop.DBus.Properties", "Get",
                               names_reply, call, "ss", CTUI_WM_SB_NAME,
                               "DisplaysDBusNames") < 0) {
    free(call);
  }
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  const char *owner;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (!call_live(call)) {
  }

  else if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BRIGHTNESS] - no powerdevil: %s\n",
              bus_err->message);
    local_soon(call->br);
  }

  else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    appeared(call->br, owner);
  }

  free(call);
  return 0;
}

static int on_owner(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BRIGHTNESS *brightness = userdata;
  const char *name;
  const char *old;
  const char *owner;

  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strcmp(name, CTUI_WM_SB_NAME) != 0) {
    return 0;
  }

  if (owner[0]) {
    appeared(brightness, owner);
  }

  else {
    g_generation++;
    clear(brightness);
    free(brightness->owner);
    brightness->owner = NULL;
    changed(brightness);
    local_soon(brightness);
  }

  return 0;
}

static int on_props(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BRIGHTNESS *brightness = userdata;
  const char *path = sd_bus_message_get_path(msg);
  const char *iface;

  if (!path || !from_owner(brightness, msg) ||
      sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }

  if (strcmp(iface, CTUI_WM_SB_DISPLAY) == 0) {
    const char *slash = strrchr(path, '/');
    CTUI_WM_DISPLAY *display = slash ? find(brightness, slash + 1) : NULL;

    if (display && read_display(msg, display) >= 0) {
      changed(brightness);
    }

    return 0;
  }

  if (strcmp(iface, CTUI_WM_SB_NAME) != 0 ||
      sd_bus_message_enter_container(msg, 'a', "{sv}") < 0) {
    return 0;
  }

  while (sd_bus_message_enter_container(msg, 'e', "sv") > 0) {
    const char *key;
    if (sd_bus_message_read(msg, "s", &key) < 0) {
      break;
    }

    if (strcmp(key, "DisplaysDBusNames") == 0) {
      read_names(brightness, msg, 1);
      changed(brightness);
    }

    else {
      sd_bus_message_skip(msg, "v");
    }

    sd_bus_message_exit_container(msg);
  }

  return 0;
}

/* DisplayAdded/DisplayRemoved: the names list says the same, but not
 * every version signals its change */
static int on_display(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BRIGHTNESS *brightness = userdata;
  const char *name;

  if (!from_owner(brightness, msg) ||
      sd_bus_message_read(msg, "s", &name) < 0) {
    return 0;
  }

  if (sd_bus_message_is_signal(msg, NULL, "DisplayAdded") &&
      !find(brightness, name)) {
    fetch_display(brightness, name);
  }

  else if (sd_bus_message_is_signal(msg, NULL, "DisplayRemoved") &&
           find(brightness, name)) {
    remove_display(brightness, find(brightness, name));
    changed(brightness);
  }

  return 0;
}

int ctui_wm_brightness_bus(CTUI_WM_BRIGHTNESS *brightness, sd_bus *bus) {
  brightness->bus = bus;
  g_generation++;
  int rc = sd_bus_add_match(bus, &brightness->slots[0],
                            "type='signal',sender='org.freedesktop.DBus',"
                            "interface='org.freedesktop.DBus',"
                            "member='NameOwnerChanged',"
                            "arg0='" CTUI_WM_SB_NAME "'",
                            on_owner, brightness);

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &brightness->slots[1],
                          "type='signal',"
                          "interface='org.freedesktop.DBus.Properties',"
                          "member='PropertiesChanged',"
                          "path_namespace='" CTUI_WM_SB_PATH "'",
                          on_props, brightness);
  }

  if (rc >= 0) {
    rc = sd_bus_add_match(bus, &brightness->slots[2],
                          "type='signal',interface='" CTUI_WM_SB_NAME "',"
                          "path='" CTUI_WM_SB_PATH "'",
                          on_display, brightness);
  }

  CALL *call = call_new(brightness, "");
  if (rc >= 0) {
    rc = sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                                  "/org/freedesktop/DBus",
                                  "org.freedesktop.DBus", "GetNameOwner",
                                  owner_reply, call, "s", CTUI_WM_SB_NAME);
  }

  if (rc < 0) {
    free(call);
    ctui_logf(E_ERR, "[CTUI_WM:BRIGHTNESS] - can't join the bus: %s\n",
              strerror(-rc));
    ctui_wm_brightness_free(brightness);

    return -1;
  }

  return 0;
}

void ctui_wm_brightness_free(CTUI_WM_BRIGHTNESS *brightness) {
  for (int i = 0; i < 3; i++) {
    brightness->slots[i] = sd_bus_slot_unref(brightness->slots[i]);
  }

  local_stop(brightness);
  free(brightness->job_out.s);
  free(brightness->job_display);
  clear(brightness);
  free(brightness->owner);
  *brightness = (CTUI_WM_BRIGHTNESS){0};
  g_generation++;
}

static int set_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:BRIGHTNESS] - %s refused: %s\n", call->name,
              bus_err->message);
  }

  free(call);
  return 0;
}

/* a monitor: the level waits for the ddcutil in flight (only the latest
 * one is sent); a backlight: logind sets it */
static int local_set(CTUI_WM_BRIGHTNESS *brightness, CTUI_WM_DISPLAY *display) {
  if (display->i2c >= 0) {
    display->want = display->value;
    job_next(brightness);
    return 0;
  }

  if (!brightness->system) {
    return -1;
  }

  CALL *call = call_new(brightness, display->name);
  if (sd_bus_call_method_async(
          brightness->system, NULL, "org.freedesktop.login1",
          "/org/freedesktop/login1/session/auto",
          "org.freedesktop.login1.Session", "SetBrightness", set_reply, call,
          "ssu", "backlight", display->name, (uint32_t)display->value) < 0) {
    free(call);
    return -1;
  }

  ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s to %d/%d (logind) @ tick %d\n",
            display->name, display->value, display->max, ctui_tick_advance());
  return 0;
}

int ctui_wm_brightness_set(CTUI_WM_BRIGHTNESS *brightness, const char *name,
                           int percent) {
  CTUI_WM_DISPLAY *display = find(brightness, name);
  if (!display || !display->loaded || display->max <= 0) {
    return -1;
  }

  percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
  display->value = (int)((double)percent * display->max / 100 + 0.5);
  changed(brightness);

  if (brightness->local) {
    return local_set(brightness, display);
  }

  if (!brightness->bus || !brightness->owner) {
    return -1;
  }

  char path[256];
  snprintf(path, sizeof path, CTUI_WM_SB_PATH "/%s", name);
  CALL *call = call_new(brightness, name);

  if (sd_bus_call_method_async(brightness->bus, NULL, brightness->owner, path,
                               CTUI_WM_SB_DISPLAY, "SetBrightness", set_reply,
                               call, "iu", display->value,
                               CTUI_WM_SB_SUPPRESS_OSD) < 0) {
    free(call);
    return -1;
  }

  ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s to %d%% @ tick %d\n", name,
            percent, ctui_tick_advance());
  return 0;
}

int ctui_wm_brightness_step(CTUI_WM_BRIGHTNESS *brightness, const char *name,
                            int delta) {
  CTUI_WM_DISPLAY *display = find(brightness, name);
  return display ? ctui_wm_brightness_set(brightness, name,
                                          ctui_wm_brightness_percent(display) +
                                              delta)
                 : -1;
}
