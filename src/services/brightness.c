/* fork/pipe2/prctl are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "services/brightness.h"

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

void ctui_wm_brightness_init(CTUI_WM_BRIGHTNESS *br) {
  *br = (CTUI_WM_BRIGHTNESS){0};
}

static void changed(CTUI_WM_BRIGHTNESS *br) {
  if (br->changed) {
    br->changed(br, br->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

static CTUI_WM_DISPLAY *find(CTUI_WM_BRIGHTNESS *br, const char *name) {
  for (int i = 0; name && i < br->count; i++) {
    if (strcmp(br->displays[i].name, name) == 0) {
      return &br->displays[i];
    }
  }
  return NULL;
}

CTUI_WM_DISPLAY *ctui_wm_brightness_display(CTUI_WM_BRIGHTNESS *br,
                                            const char *name) {
  CTUI_WM_DISPLAY *d = find(br, name);
  if (d) {
    return d;
  }
  br->displays =
      realloc(br->displays, (size_t)(br->count + 1) * sizeof *br->displays);
  d = &br->displays[br->count++];
  *d = (CTUI_WM_DISPLAY){.name = strdup(name), .i2c = -1, .want = -1};
  return d;
}

static void remove_display(CTUI_WM_BRIGHTNESS *br, CTUI_WM_DISPLAY *d) {
  free(d->name);
  free(d->label);
  int i = (int)(d - br->displays);
  memmove(d, d + 1, (size_t)(br->count - i - 1) * sizeof *d);
  br->count--;
}

static void clear(CTUI_WM_BRIGHTNESS *br) {
  while (br->count) {
    remove_display(br, &br->displays[0]);
  }
  free(br->displays);
  br->displays = NULL;
}

int ctui_wm_brightness_percent(const CTUI_WM_DISPLAY *d) {
  return d->max > 0 ? (int)((double)d->value * 100 / d->max + 0.5) : 0;
}

void ctui_wm_brightness_json(const CTUI_WM_BRIGHTNESS *br, CTUI_WM_BUF *out) {
  ctui_wm_buf_printf(out, ",\"displays\":[");
  int n = 0;
  for (int i = 0; i < br->count; i++) {
    const CTUI_WM_DISPLAY *d = &br->displays[i];
    if (!d->loaded) {
      continue;
    }
    ctui_wm_buf_printf(out, "%s{\"name\":", n++ ? "," : "");
    ctui_wm_json_quote(out, d->name);
    ctui_wm_buf_printf(out, ",\"label\":");
    ctui_wm_json_quote(out, d->label ? d->label : d->name);
    ctui_wm_buf_printf(out, ",\"percent\":%d,\"internal\":%s}",
                       ctui_wm_brightness_percent(d),
                       d->internal ? "true" : "false");
  }
  if (br->more) {
    br->more(out, &n, br->more_data);
  }
  ctui_wm_buf_printf(out, "]");
}

/* --- driven locally: ddcutil and backlights --- */

enum { JOB_NONE, JOB_DETECT, JOB_GET, JOB_SET };

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static const char *ddcutil(void) {
  const char *p = getenv("CTUI_WM_DDCUTIL");
  return p && *p ? p : "ddcutil";
}

static const char *backlight_dir(void) {
  const char *p = getenv("CTUI_WM_BACKLIGHT_DIR");
  return p && *p ? p : "/sys/class/backlight";
}

/* the number in dir/name/file, or -1 */
static int read_int(const char *dir, const char *name, const char *file) {
  char path[4096];
  snprintf(path, sizeof path, "%s/%s/%s", dir, name, file);
  FILE *f = fopen(path, "r");
  int v = -1;
  if (f) {
    if (fscanf(f, "%d", &v) != 1) {
      v = -1;
    }
    fclose(f);
  }
  return v;
}

/* the backlights' levels into the store; 1 if anything changed */
static int backlights_read(CTUI_WM_BRIGHTNESS *br) {
  DIR *dir = opendir(backlight_dir());
  if (!dir) {
    return 0;
  }
  int any = 0;
  struct dirent *e;
  while ((e = readdir(dir))) {
    if (e->d_name[0] == '.') {
      continue;
    }
    int value = read_int(backlight_dir(), e->d_name, "brightness");
    int max = read_int(backlight_dir(), e->d_name, "max_brightness");
    if (value < 0 || max <= 0) {
      continue;
    }
    CTUI_WM_DISPLAY *d = find(br, e->d_name);
    if (!d) {
      d = ctui_wm_brightness_display(br, e->d_name);
      set_str(&d->label, "Built-in display");
      d->internal = 1;
      any = 1;
    }
    if (d->i2c < 0 && (d->value != value || d->max != max || !d->loaded)) {
      d->value = value;
      d->max = max;
      d->loaded = 1;
      any = 1;
    }
  }
  closedir(dir);
  return any;
}

int ctui_wm_brightness_parse_detect(CTUI_WM_BRIGHTNESS *br, const char *out) {
  /* blocks of "Display N" (or "Invalid display") and indented fields */
  int valid = 0, i2c = -1, n = 0;
  char connector[64] = "", label[256] = "";
  for (const char *line = out;;) {
    size_t len = strcspn(line, "\n");
    const char *p = line;
    while (*p == ' ' || *p == '\t') {
      p++;
    }
    int top = p == line && len;
    if (top || !*line) {
      /* a block ends: take the one before */
      if (valid && i2c >= 0) {
        char name[80];
        if (connector[0]) {
          const char *dash = strncmp(connector, "card", 4) == 0
                                 ? strchr(connector, '-')
                                 : NULL;
          snprintf(name, sizeof name, "%s", dash ? dash + 1 : connector);
        } else {
          snprintf(name, sizeof name, "i2c-%d", i2c);
        }
        CTUI_WM_DISPLAY *d = ctui_wm_brightness_display(br, name);
        d->i2c = i2c;
        set_str(&d->label, label[0] ? label : name);
        n++;
      }
      valid = top && strncmp(line, "Display ", 8) == 0;
      i2c = -1;
      connector[0] = label[0] = '\0';
    } else {
      const char *colon = memchr(p, ':', len - (size_t)(p - line));
      const char *v = colon ? colon + 1 : NULL;
      while (v && (*v == ' ' || *v == '\t')) {
        v++;
      }
      size_t vlen = v ? len - (size_t)(v - line) : 0;
      if (v && strncmp(p, "I2C bus:", 8) == 0) {
        sscanf(v, "/dev/i2c-%d", &i2c);
      } else if (v && strncmp(p, "DRM connector:", 14) == 0) {
        snprintf(connector, sizeof connector, "%.*s", (int)vlen, v);
      } else if (v && strncmp(p, "Monitor:", 8) == 0) {
        /* "MFG:MODEL:SERIAL": maker and model */
        snprintf(label, sizeof label, "%.*s", (int)vlen, v);
        char *c1 = strchr(label, ':');
        char *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
        if (c2) {
          *c2 = '\0';
        }
        if (c1) {
          *c1 = ' ';
        }
      }
    }
    if (!*line) {
      break;
    }
    line += len;
    line += *line == '\n';
  }
  return n;
}

int ctui_wm_brightness_parse_vcp(CTUI_WM_DISPLAY *d, const char *out) {
  int value, max;
  if (sscanf(out, "VCP 10 C %d %d", &value, &max) != 2 || max <= 0) {
    return -1;
  }
  d->value = value;
  d->max = max;
  d->loaded = 1;
  return 0;
}

/* runs argv with its stdout on a pipe (non-blocking, in br->job_fd) and
 * stdin/stderr on /dev/null; the pipe EOFs when it exits */
static int job_run(CTUI_WM_BRIGHTNESS *br, int job, char *const argv[]) {
  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) {
    return -1;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(p[0]);
    close(p[1]);
    return -1;
  }
  if (pid == 0) {
    /* the supervisor blocks these for signalfd */
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    int null = open("/dev/null", O_RDWR);
    dup2(null, 0);
    dup2(p[1], 1);
    dup2(null, 2);
    setenv("LC_ALL", "C", 1);
    execvp(argv[0], argv);
    _exit(127);
  }
  close(p[1]);
  /* not reaped yet: nothing between the fork and here waits */
  int pidfd = (int)syscall(SYS_pidfd_open, pid, 0);
  if (pidfd < 0) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    close(p[0]);
    return -1;
  }
  fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
  br->job = job;
  br->job_fd = p[0];
  br->job_pidfd = pidfd;
  /* emptied, not just shortened: a job printing nothing must not parse
   * the last one's output */
  br->job_out.len = 0;
  if (br->job_out.s) {
    br->job_out.s[0] = '\0';
  }
  return 0;
}

/* the next ddcutil job, if none is running: a wanted level first, then a
 * monitor whose level isn't known yet */
static void job_next(CTUI_WM_BRIGHTNESS *br) {
  if (br->job || !br->local) {
    return;
  }
  CTUI_WM_DISPLAY *d = NULL;
  for (int i = 0; !d && i < br->count; i++) {
    if (br->displays[i].i2c >= 0 && br->displays[i].want >= 0) {
      d = &br->displays[i];
    }
  }
  for (int i = 0; !d && i < br->count; i++) {
    if (br->displays[i].i2c >= 0 && !br->displays[i].loaded) {
      d = &br->displays[i];
    }
  }
  if (!d) {
    return;
  }
  char bus[16], value[16];
  snprintf(bus, sizeof bus, "%d", d->i2c);
  snprintf(value, sizeof value, "%d", d->want);
  char *get[] = {(char *)ddcutil(), "--bus", bus, "getvcp", "10",
                 "--terse",         NULL};
  char *set[] = {(char *)ddcutil(), "--bus", bus, "setvcp", "10", value,
                 "--noverify",      NULL};
  int job = d->want >= 0 ? JOB_SET : JOB_GET;
  d->want = -1;
  set_str(&br->job_display, d->name);
  if (job_run(br, job, job == JOB_SET ? set : get) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:BRIGHTNESS] - can't run %s\n", ddcutil());
  } else if (job == JOB_SET) {
    ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s to %s/%d (DDC/CI) @ tick %d\n",
              d->name, value, d->max, ctui_tick_advance());
  }
}

static void job_stop(CTUI_WM_BRIGHTNESS *br) {
  if (br->job) {
    close(br->job_fd);
    /* through the pidfd: the supervisor's waitpid(-1) may have reaped it
     * already, and its pid be someone else's by now */
    siginfo_t si;
    syscall(SYS_pidfd_send_signal, br->job_pidfd, SIGTERM, NULL, 0);
    waitid(P_PIDFD, (id_t)br->job_pidfd, &si, WEXITED);
    close(br->job_pidfd);
    br->job = JOB_NONE;
  }
}

static void job_done(CTUI_WM_BRIGHTNESS *br) {
  int job = br->job;
  close(br->job_fd);
  close(br->job_pidfd);
  br->job = JOB_NONE;
  const char *out = br->job_out.s ? br->job_out.s : "";
  CTUI_WM_DISPLAY *d = find(br, br->job_display);
  if (job == JOB_DETECT) {
    int n = ctui_wm_brightness_parse_detect(br, out);
    ctui_logf(n ? E_INF : E_WRN,
              "[CTUI_WM:BRIGHTNESS] - %s detect: %d DDC/CI monitor(s)%s\n",
              ddcutil(), n,
              n ? "" : " (is ddcutil installed, with i2c access?)");
  } else if (job == JOB_GET && d) {
    if (ctui_wm_brightness_parse_vcp(d, out) == 0) {
      ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s (%s) at %d/%d\n", d->name,
                d->label, d->value, d->max);
      changed(br);
    } else {
      ctui_logf(E_WRN,
                "[CTUI_WM:BRIGHTNESS] - %s tells no brightness: "
                "left out\n",
                d->name);
      remove_display(br, d);
    }
  }
  job_next(br);
}

/* powerdevil is gone (or never came): go local after a grace period */
static void local_soon(CTUI_WM_BRIGHTNESS *br) {
  if (!br->local) {
    br->local_at_ms = mono_ms() + CTUI_WM_BRIGHTNESS_LOCAL_MS;
  }
}

static void local_start(CTUI_WM_BRIGHTNESS *br, long now_ms) {
  br->local = 1;
  br->reread_at_ms = now_ms + CTUI_WM_BRIGHTNESS_REREAD_MS;
  if (backlights_read(br)) {
    changed(br);
  }
  char *detect[] = {(char *)ddcutil(), "detect", "--brief", NULL};
  if (job_run(br, JOB_DETECT, detect) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:BRIGHTNESS] - can't run %s\n", ddcutil());
  }
  ctui_logf(E_INF,
            "[CTUI_WM:BRIGHTNESS] - driving the displays without "
            "powerdevil @ tick %d\n",
            ctui_tick_advance());
}

static void local_stop(CTUI_WM_BRIGHTNESS *br) {
  job_stop(br);
  br->local = 0;
  br->local_at_ms = 0;
}

static int local_set(CTUI_WM_BRIGHTNESS *br, CTUI_WM_DISPLAY *d);

int ctui_wm_brightness_prepare(CTUI_WM_BRIGHTNESS *br, struct pollfd *pfd) {
  if (!br->job) {
    return 0;
  }
  *pfd = (struct pollfd){.fd = br->job_fd, .events = POLLIN};
  return 1;
}

void ctui_wm_brightness_dispatch(CTUI_WM_BRIGHTNESS *br,
                                 const struct pollfd *pfd, long now_ms) {
  (void)now_ms;
  if (!br->job || pfd->fd != br->job_fd || !pfd->revents) {
    return;
  }
  char buf[4096];
  for (;;) {
    ssize_t n = read(br->job_fd, buf, sizeof buf);
    if (n > 0) {
      ctui_wm_buf_add(&br->job_out, buf, (size_t)n);
    } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
      job_done(br);
      return;
    } else {
      return;
    }
  }
}

long ctui_wm_brightness_next_ms(const CTUI_WM_BRIGHTNESS *br, long now_ms) {
  long at = br->local_at_ms;
  if (br->local) {
    at = br->reread_at_ms;
  }
  return at ? (at > now_ms ? at - now_ms : 0) : -1;
}

void ctui_wm_brightness_tick(CTUI_WM_BRIGHTNESS *br, long now_ms) {
  if (br->local_at_ms && now_ms >= br->local_at_ms) {
    br->local_at_ms = 0;
    if (!br->owner && !br->local) {
      local_start(br, now_ms);
    }
  }
  if (br->local && now_ms >= br->reread_at_ms) {
    br->reread_at_ms = now_ms + CTUI_WM_BRIGHTNESS_REREAD_MS;
    if (backlights_read(br)) {
      changed(br);
    }
  }
}

/* --- the bus side --- */

static unsigned g_generation;

typedef struct {
  CTUI_WM_BRIGHTNESS *br;
  unsigned generation;
  char name[];
} CALL;

static CALL *call_new(CTUI_WM_BRIGHTNESS *br, const char *name) {
  size_t len = strlen(name);
  CALL *c = malloc(sizeof(*c) + len + 1);
  c->br = br;
  c->generation = g_generation;
  memcpy(c->name, name, len + 1);
  return c;
}

static int call_live(const CALL *c) {
  return c->br->bus && c->generation == g_generation;
}

static int from_owner(const CTUI_WM_BRIGHTNESS *br, sd_bus_message *msg) {
  const char *sender = sd_bus_message_get_sender(msg);
  return br->owner && sender && strcmp(sender, br->owner) == 0;
}

/* a display's a{sv} */
static int read_display(sd_bus_message *msg, CTUI_WM_DISPLAY *d) {
  int r = sd_bus_message_enter_container(msg, 'a', "{sv}");
  while (r >= 0 && (r = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key, *type, *s;
    char t;
    if ((r = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (r = sd_bus_message_peek_type(msg, &t, &type)) < 0) {
      break;
    }
    if (strcmp(key, "Label") == 0 && strcmp(type, "s") == 0) {
      if ((r = sd_bus_message_read(msg, "v", "s", &s)) >= 0) {
        set_str(&d->label, s);
      }
    } else if (strcmp(key, "Brightness") == 0 && strcmp(type, "i") == 0) {
      r = sd_bus_message_read(msg, "v", "i", &d->value);
    } else if (strcmp(key, "MaxBrightness") == 0 && strcmp(type, "i") == 0) {
      r = sd_bus_message_read(msg, "v", "i", &d->max);
    } else if (strcmp(key, "IsInternal") == 0 && strcmp(type, "b") == 0) {
      r = sd_bus_message_read(msg, "v", "b", &d->internal);
    } else {
      r = sd_bus_message_skip(msg, "v");
    }
    if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
      break;
    }
  }
  return r < 0 ? r : sd_bus_message_exit_container(msg);
}

static int display_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_DISPLAY *d = call_live(c) ? find(c->br, c->name) : NULL;
  if (d && !sd_bus_message_is_method_error(msg, NULL) &&
      read_display(msg, d) >= 0) {
    if (!d->loaded) {
      ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s \"%s\" at %d%% @ tick %d\n",
                d->name, d->label ? d->label : "",
                ctui_wm_brightness_percent(d), ctui_tick_advance());
    }
    d->loaded = 1;
    changed(c->br);
  }
  free(c);
  return 0;
}

static void fetch_display(CTUI_WM_BRIGHTNESS *br, const char *name) {
  ctui_wm_brightness_display(br, name);
  char path[256];
  snprintf(path, sizeof path, CTUI_WM_SB_PATH "/%s", name);
  CALL *c = call_new(br, name);
  if (sd_bus_call_method_async(br->bus, NULL, br->owner, path,
                               "org.freedesktop.DBus.Properties", "GetAll",
                               display_reply, c, "s", CTUI_WM_SB_DISPLAY) < 0) {
    free(c);
  }
}

/* DisplaysDBusNames (as, inside a variant or not): add what's new, drop
 * what's gone */
static int read_names(CTUI_WM_BRIGHTNESS *br, sd_bus_message *msg,
                      int in_variant) {
  int r = in_variant ? sd_bus_message_enter_container(msg, 'v', "as") : 0;
  char **names = NULL;
  if (r >= 0 && (r = sd_bus_message_read_strv(msg, &names)) >= 0) {
    for (int i = br->count - 1; i >= 0; i--) {
      int keep = 0;
      for (char **n = names; n && *n; n++) {
        keep |= strcmp(*n, br->displays[i].name) == 0;
      }
      if (!keep) {
        remove_display(br, &br->displays[i]);
      }
    }
    for (char **n = names; n && *n; n++) {
      if (!find(br, *n)) {
        fetch_display(br, *n);
      }
    }
    for (char **n = names; n && *n; n++) {
      free(*n);
    }
    free(names);
  }
  if (r >= 0 && in_variant) {
    r = sd_bus_message_exit_container(msg);
  }
  return r;
}

static int names_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  if (call_live(c) && !sd_bus_message_is_method_error(msg, NULL) &&
      read_names(c->br, msg, 1) >= 0) {
    changed(c->br);
  }
  free(c);
  return 0;
}

static void appeared(CTUI_WM_BRIGHTNESS *br, const char *owner) {
  g_generation++;
  local_stop(br);
  clear(br);
  set_str(&br->owner, owner);
  CALL *c = call_new(br, "");
  if (sd_bus_call_method_async(br->bus, NULL, owner, CTUI_WM_SB_PATH,
                               "org.freedesktop.DBus.Properties", "Get",
                               names_reply, c, "ss", CTUI_WM_SB_NAME,
                               "DisplaysDBusNames") < 0) {
    free(c);
  }
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const char *owner;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (!call_live(c)) {
  } else if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:BRIGHTNESS] - no powerdevil: %s\n", e->message);
    local_soon(c->br);
  } else if (sd_bus_message_read(msg, "s", &owner) >= 0) {
    appeared(c->br, owner);
  }
  free(c);
  return 0;
}

static int on_owner(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BRIGHTNESS *br = userdata;
  const char *name, *old, *owner;
  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strcmp(name, CTUI_WM_SB_NAME) != 0) {
    return 0;
  }
  if (owner[0]) {
    appeared(br, owner);
  } else {
    g_generation++;
    clear(br);
    free(br->owner);
    br->owner = NULL;
    changed(br);
    local_soon(br);
  }
  return 0;
}

static int on_props(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_BRIGHTNESS *br = userdata;
  const char *path = sd_bus_message_get_path(msg), *iface;
  if (!path || !from_owner(br, msg) ||
      sd_bus_message_read(msg, "s", &iface) < 0) {
    return 0;
  }
  if (strcmp(iface, CTUI_WM_SB_DISPLAY) == 0) {
    const char *slash = strrchr(path, '/');
    CTUI_WM_DISPLAY *d = slash ? find(br, slash + 1) : NULL;
    if (d && read_display(msg, d) >= 0) {
      changed(br);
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
      read_names(br, msg, 1);
      changed(br);
    } else {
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
  CTUI_WM_BRIGHTNESS *br = userdata;
  const char *name;
  if (!from_owner(br, msg) || sd_bus_message_read(msg, "s", &name) < 0) {
    return 0;
  }
  if (sd_bus_message_is_signal(msg, NULL, "DisplayAdded") && !find(br, name)) {
    fetch_display(br, name);
  } else if (sd_bus_message_is_signal(msg, NULL, "DisplayRemoved") &&
             find(br, name)) {
    remove_display(br, find(br, name));
    changed(br);
  }
  return 0;
}

int ctui_wm_brightness_bus(CTUI_WM_BRIGHTNESS *br, sd_bus *bus) {
  br->bus = bus;
  g_generation++;
  int r = sd_bus_add_match(bus, &br->slots[0],
                           "type='signal',sender='org.freedesktop.DBus',"
                           "interface='org.freedesktop.DBus',"
                           "member='NameOwnerChanged',"
                           "arg0='" CTUI_WM_SB_NAME "'",
                           on_owner, br);
  if (r >= 0) {
    r = sd_bus_add_match(bus, &br->slots[1],
                         "type='signal',"
                         "interface='org.freedesktop.DBus.Properties',"
                         "member='PropertiesChanged',"
                         "path_namespace='" CTUI_WM_SB_PATH "'",
                         on_props, br);
  }
  if (r >= 0) {
    r = sd_bus_add_match(bus, &br->slots[2],
                         "type='signal',interface='" CTUI_WM_SB_NAME "',"
                         "path='" CTUI_WM_SB_PATH "'",
                         on_display, br);
  }
  CALL *c = call_new(br, "");
  if (r >= 0) {
    r = sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                                 "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "GetNameOwner",
                                 owner_reply, c, "s", CTUI_WM_SB_NAME);
  }
  if (r < 0) {
    free(c);
    ctui_logf(E_ERR, "[CTUI_WM:BRIGHTNESS] - can't join the bus: %s\n",
              strerror(-r));
    ctui_wm_brightness_free(br);
    return -1;
  }
  return 0;
}

void ctui_wm_brightness_free(CTUI_WM_BRIGHTNESS *br) {
  for (int i = 0; i < 3; i++) {
    br->slots[i] = sd_bus_slot_unref(br->slots[i]);
  }
  local_stop(br);
  free(br->job_out.s);
  free(br->job_display);
  clear(br);
  free(br->owner);
  *br = (CTUI_WM_BRIGHTNESS){0};
  g_generation++;
}

static int set_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:BRIGHTNESS] - %s refused: %s\n", c->name,
              e->message);
  }
  free(c);
  return 0;
}

/* a monitor: the level waits for the ddcutil in flight (only the latest
 * one is sent); a backlight: logind sets it */
static int local_set(CTUI_WM_BRIGHTNESS *br, CTUI_WM_DISPLAY *d) {
  if (d->i2c >= 0) {
    d->want = d->value;
    job_next(br);
    return 0;
  }
  if (!br->system) {
    return -1;
  }
  CALL *c = call_new(br, d->name);
  if (sd_bus_call_method_async(br->system, NULL, "org.freedesktop.login1",
                               "/org/freedesktop/login1/session/auto",
                               "org.freedesktop.login1.Session",
                               "SetBrightness", set_reply, c, "ssu",
                               "backlight", d->name, (uint32_t)d->value) < 0) {
    free(c);
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s to %d/%d (logind) @ tick %d\n",
            d->name, d->value, d->max, ctui_tick_advance());
  return 0;
}

int ctui_wm_brightness_set(CTUI_WM_BRIGHTNESS *br, const char *name,
                           int percent) {
  CTUI_WM_DISPLAY *d = find(br, name);
  if (!d || !d->loaded || d->max <= 0) {
    return -1;
  }
  percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
  d->value = (int)((double)percent * d->max / 100 + 0.5);
  changed(br);
  if (br->local) {
    return local_set(br, d);
  }
  if (!br->bus || !br->owner) {
    return -1;
  }
  char path[256];
  snprintf(path, sizeof path, CTUI_WM_SB_PATH "/%s", name);
  CALL *c = call_new(br, name);
  if (sd_bus_call_method_async(
          br->bus, NULL, br->owner, path, CTUI_WM_SB_DISPLAY, "SetBrightness",
          set_reply, c, "iu", d->value, CTUI_WM_SB_SUPPRESS_OSD) < 0) {
    free(c);
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:BRIGHTNESS] - %s to %d%% @ tick %d\n", name,
            percent, ctui_tick_advance());
  return 0;
}

int ctui_wm_brightness_step(CTUI_WM_BRIGHTNESS *br, const char *name,
                            int delta) {
  CTUI_WM_DISPLAY *d = find(br, name);
  return d ? ctui_wm_brightness_set(br, name,
                                    ctui_wm_brightness_percent(d) + delta)
           : -1;
}
