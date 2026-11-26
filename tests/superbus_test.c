/* The supervisor whole (ctui_wm_super_run(): its main loop, the services'
 * glue in super_services.c, super_notify.c, super_agents.c,
 * super_devices.c, super_clip.c) run in a child against the bus fakes
 * (tests/bus_fake.h; the "system bus" is the same private one, as
 * CTUI_WM_SYSTEM_BUS=session does live), pactl_fake.py as pactl, a
 * scratch XDG_RUNTIME_DIR (never the live supervisor's sockets) and no
 * Wayland. The suite talks to it the way the zones do, as hub clients
 * with a role: each widget's snapshot, its commands reaching the fake
 * behind it, an agent's prompt answered, then a reload without the
 * services and a clean stop. The suite also plays ctui-nodefs (the
 * config's "nodes" with "daemon": false, CTUI_NODES_SOCK its socket):
 * the supervisor's nodes published, writes reaching the same fakes. */
/* mkdtemp/setenv/kill are POSIX, not C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

extern int __llvm_profile_write_file(void) __attribute__((weak));

static char root[] = "/tmp/ctui-wm-superbus-XXXXXX";
static char cfg_path[128];

static const char CONFIG[] =
    "{\"screens\": {},\n"
    " \"notifications\": {}, \"tray\": {}, \"osd\": {}, \"media\": {},\n"
    " \"volume\": {}, \"network\": {}, \"battery\": {}, \"bluetooth\": {},\n"
    " \"devices\": {\"automount\": true}, \"clipboard\": {},\n"
    " \"files\": {\"manager\": true, \"chooser\": true},\n"
    " \"agents\": {\"network\": true, \"bluetooth\": true, \"polkit\": true},\n"
    " \"idle\": {\"lock_command\": [\"true\"]},\n"
    " \"nodes\": {\"daemon\": false}, \"launcher\": {}}\n";

/* a reload: everything off */
static const char CONFIG_BARE[] = "{\"screens\": {}}\n";

static void write_text(const char *path, const char *text) {
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}

/* a hub client with a role, and everything it has heard */
typedef struct {
  int fd;
  CTUI_BUF heard;
} CLIENT;

static int client_open(CLIENT *c, const char *role) {
  *c = (CLIENT){.fd = -1};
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
  char hello[160];
  int n = snprintf(hello, sizeof hello, "{\"hello\":\"%s\"}\n", role);
  (void)!write(fd, hello, (size_t)n);
  c->fd = fd;
  return 0;
}

static void client_say(CLIENT *c, const char *line) {
  (void)!write(c->fd, line, strlen(line));
  (void)!write(c->fd, "\n", 1);
}

static void client_read(CLIENT *c) {
  char chunk[8192];
  ssize_t n;
  while ((n = read(c->fd, chunk, sizeof chunk)) > 0) {
    ctui_buf_add(&c->heard, chunk, (size_t)n);
  }
}

/* text heard within ms (our own bus served meanwhile: a call of ours may
 * be waiting) */
static int heard(BUS_FAKE *f, CLIENT *c, const char *text, int ms) {
  for (long end = bus_fake_now_ms() + ms;;) {
    client_read(c);
    if (c->heard.s && strstr(c->heard.s, text)) {
      return 1;
    }
    if (bus_fake_now_ms() >= end) {
      return 0;
    }
    bus_fake_pump(f, 10);
  }
}

/* forgets what c heard so far */
static void client_forget(CLIENT *c) {
  client_read(c);
  c->heard.len = 0;
  if (c->heard.s) {
    c->heard.s[0] = '\0';
  }
}

static void client_close(CLIENT *c) {
  if (c->fd >= 0) {
    close(c->fd);
  }
  free(c->heard.s);
  *c = (CLIENT){.fd = -1};
}

/* the last {"prompt":{"id":N,"round":R,...}} c heard: 0 if none */
static unsigned prompt_of(const CLIENT *c, int *round) {
  const char *last = NULL;
  for (const char *p = c->heard.s; p && (p = strstr(p, "{\"prompt\":{")); p++) {
    last = p;
  }
  unsigned id = 0;
  if (last &&
      sscanf(last, "{\"prompt\":{\"id\":%u,\"round\":%d", &id, round) != 2) {
    id = 0;
  }
  return id;
}

/* --- ctui-nodefs's side of the wire (ctui's node/node.h), played here --- */

typedef struct {
  int listen_fd, fd;
  CTUI_BUF heard;
} NODEFS;

static int nodefs_listen(NODEFS *d, const char *path) {
  *d = (NODEFS){.listen_fd = -1, .fd = -1};
  struct sockaddr_un sa = {.sun_family = AF_UNIX};
  snprintf(sa.sun_path, sizeof sa.sun_path, "%s", path);
  d->listen_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  return d->listen_fd >= 0 &&
                 bind(d->listen_fd, (struct sockaddr *)&sa, sizeof sa) == 0 &&
                 listen(d->listen_fd, 4) == 0
             ? 0
             : -1;
}

/* accepts the supervisor and reads what it said; 1 once it's connected */
static int nodefs_read(NODEFS *d) {
  if (d->fd < 0 && d->listen_fd >= 0) {
    d->fd = accept4(d->listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
  }
  char buf[4096];
  ssize_t n;
  while (d->fd >= 0 && (n = read(d->fd, buf, sizeof buf)) > 0) {
    ctui_buf_add(&d->heard, buf, (size_t)n);
  }
  return d->fd >= 0;
}

static int nodefs_heard(BUS_FAKE *f, NODEFS *d, const char *text, int ms) {
  for (long end = bus_fake_now_ms() + ms;;) {
    nodefs_read(d);
    if (d->heard.s && strstr(d->heard.s, text)) {
      return 1;
    }
    if (bus_fake_now_ms() >= end) {
      return 0;
    }
    bus_fake_pump(f, 10);
  }
}

/* the number the supervisor published path as (0: not yet) */
static unsigned nodefs_node(const NODEFS *d, const char *path) {
  char want[300];
  snprintf(want, sizeof want, "\"path\":\"%s\"", path);
  unsigned id = 0;
  for (const char *p = d->heard.s; p && (p = strstr(p, want)); p++) {
    const char *line = p;
    while (line > d->heard.s && line[-1] != '\n') {
      line--;
    }
    if (sscanf(line, "{\"pub\":%u,", &id) != 1) {
      id = 0;
    }
  }
  return id;
}

static void nodefs_write(NODEFS *d, unsigned seq, unsigned node,
                         const char *text) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"write\":%u,\"node\":%u,\"v\":", seq, node);
  ctui_json_quote(&b, text);
  ctui_buf_add(&b, "}\n", 2);
  (void)!write(d->fd, b.s, b.len);
  free(b.s);
}

static void nodefs_close(NODEFS *d) {
  if (d->fd >= 0) {
    close(d->fd);
  }
  if (d->listen_fd >= 0) {
    close(d->listen_fd);
  }
  free(d->heard.s);
}

/* the supervisor's nodes: published with the services' state, writes
 * through the services' own entry points, refusals and replies acked */
static void test_nodes(BUS_FAKE *f, NODEFS *d) {
  CTUI_TEST_ASSERT(nodefs_heard(f, d, "{\"hello\":\"ctui-wm\"", 5000) &&
                       nodefs_heard(f, d, "\"single\":true", 100),
                   "nodes: the supervisor's hello, single-instance");
  CTUI_TEST_ASSERT(
      nodefs_heard(f, d, "\"path\":\"reload\"", 3000) &&
          nodefs_heard(f, d, "\"path\":\"notify/new\"", 3000) &&
          nodefs_heard(f, d, "\"path\":\"media/fake/title\"", 3000) &&
          nodefs_heard(f, d, "\"path\":\"volume/sink/level\"", 3000),
      "nodes: reload, notify, media and volume published");
  unsigned level = nodefs_node(d, "volume/sink/level");
  unsigned next = nodefs_node(d, "media/fake/next");
  unsigned news = nodefs_node(d, "notify/new");
  CTUI_TEST_ASSERT(level && next && news, "nodes: their numbers (%u %u %u)",
                   level, next, news);

  nodefs_write(d, 1, level, "45\n");
  char log[300];
  snprintf(log, sizeof log, "%s/pactl/state.log", root);
  int ran = 0;
  for (long end = bus_fake_now_ms() + 3000; !ran && bus_fake_now_ms() < end;) {
    char *text = ctui_wm_config_read(log);
    ran = text && strstr(text, "set-sink-volume alsa_output.speakers 45%");
    free(text);
    bus_fake_pump(f, 20);
  }
  char set[64];
  snprintf(set, sizeof set, "{\"set\":%u,\"v\":\"45\"}", level);
  CTUI_TEST_ASSERT(ran && nodefs_heard(f, d, "{\"ack\":1,\"err\":0}", 3000) &&
                       nodefs_heard(f, d, set, 100),
                   "nodes: a level written goes through pactl, the node moves");
  nodefs_write(d, 2, level, "loud");
  char refused[64];
  snprintf(refused, sizeof refused, "{\"ack\":2,\"err\":%d}", EINVAL);
  CTUI_TEST_ASSERT(nodefs_heard(f, d, refused, 3000),
                   "nodes: a level that isn't a number refused");

  nodefs_write(d, 3, next, "");
  CTUI_TEST_ASSERT(nodefs_heard(f, d, "{\"ack\":3,\"err\":0}", 3000) &&
                       bus_fake_logged(f, "mpris_player", "Next", 3000),
                   "nodes: media/fake/next reaches the player");

  nodefs_write(d, 4, news, "From the files\nits body");
  CTUI_TEST_ASSERT(
      nodefs_heard(f, d, "{\"ack\":4,\"err\":0,\"reply\":\"", 3000) &&
          nodefs_heard(f, d, "\"v\":\"From the files\"", 3000),
      "nodes: notify/new answers with its id, the note published");
  unsigned id = 0;
  const char *at = d->heard.s
                       ? strstr(d->heard.s, "{\"ack\":4,\"err\":0,\"reply\":\"")
                       : NULL;
  if (at) {
    id = (unsigned)strtoul(at + strlen("{\"ack\":4,\"err\":0,\"reply\":\""),
                           NULL, 10);
  }
  char path[64];
  snprintf(path, sizeof path, "notify/%u/dismiss", id);
  unsigned dismiss = nodefs_node(d, path);
  CTUI_TEST_ASSERT(id && dismiss, "nodes: %s published", path);
  unsigned summary = 0;
  snprintf(path, sizeof path, "notify/%u/summary", id);
  summary = nodefs_node(d, path);
  nodefs_write(d, 5, dismiss, "");
  char rm[32];
  snprintf(rm, sizeof rm, "{\"rm\":%u}", summary);
  CTUI_TEST_ASSERT(nodefs_heard(f, d, "{\"ack\":5,\"err\":0}", 3000) &&
                       nodefs_heard(f, d, rm, 3000),
                   "nodes: dismissed through its file, its nodes removed");
  nodefs_write(d, 6, dismiss, "");
  snprintf(refused, sizeof refused, "{\"ack\":6,\"err\":%d}", ENOENT);
  CTUI_TEST_ASSERT(nodefs_heard(f, d, refused, 3000),
                   "nodes: a write to a removed node: ENOENT");
}

static pid_t start_supervisor(void) {
  fflush(NULL);
  pid_t pid = fork();
  if (pid == 0) {
    int rc = ctui_wm_super_run(cfg_path, E_ALL, -1);
    if (__llvm_profile_write_file) {
      __llvm_profile_write_file();
    }
    _exit(rc);
  }
  return pid;
}

/* ctui-dial's tiles: "icon-paths" answered at once, a name still looked
 * up left out and asked again, "" for none; the popup's client untouched */
static void test_icon_paths(BUS_FAKE *f) {
  char png[600], line[1400];
  snprintf(png, sizeof png, "%s/tile.png", root);
  write_text(png, "\x89PNG\r\n\x1a\n");
  CLIENT dial = {.fd = -1};
  CTUI_TEST_ASSERT(client_open(&dial, "dial") == 0, "a dial's client");
  snprintf(line, sizeof line,
           "{\"cmd\":\"launcher\",\"action\":\"icon-paths\",\"names\":"
           "[\"%s\",\"%s/none.png\"]}",
           png, root);
  char want_png[700], want_none[700];
  snprintf(want_png, sizeof want_png, "\"%s\":\"%s\"", png, png);
  snprintf(want_none, sizeof want_none, "\"%s/none.png\":\"\"", root);
  int got = 0;
  for (int i = 0; i < 20 && !got; i++) {
    client_say(&dial, line);
    got = heard(f, &dial, want_png, 250) && heard(f, &dial, want_none, 50);
  }
  CTUI_TEST_ASSERT(got && strstr(dial.heard.s, "{\"icon_paths\":{"),
                   "icon-paths: the PNG found, \"\" for none, asked again "
                   "while looked up (%s)",
                   dial.heard.s ? dial.heard.s : "-");
  client_close(&dial);
}

static void test_services(BUS_FAKE *f) {
  CLIENT bat = {.fd = -1}, net = bat, bt = bat, dev = bat, media = bat,
         vol = bat, notes = bat, prompt = bat, clip = bat, tray = bat;
  CTUI_TEST_ASSERT(client_open(&bat, "battery") == 0 &&
                       client_open(&net, "network") == 0 &&
                       client_open(&bt, "bluetooth") == 0 &&
                       client_open(&dev, "devices") == 0 &&
                       client_open(&media, "media") == 0 &&
                       client_open(&vol, "volume") == 0 &&
                       client_open(&notes, "notifications") == 0 &&
                       client_open(&prompt, "prompt") == 0 &&
                       client_open(&clip, "clipboard") == 0 &&
                       client_open(&tray, "tray") == 0,
                   "the widgets' roles connected");

  /* each widget's snapshot, then a command reaching its fake */
  CTUI_TEST_ASSERT(heard(f, &bat, "\"name\":\"BAT0\"", 5000) &&
                       heard(f, &bat, "\"profile\":\"balanced\"", 3000),
                   "battery: UPower's state");
  client_say(&bat, "{\"cmd\":\"battery\",\"action\":\"profile\","
                   "\"value\":\"performance\"}");
  CTUI_TEST_ASSERT(bus_fake_logged(f, "upower", "profile performance", 3000) &&
                       heard(f, &bat, "\"profile\":\"performance\"", 3000),
                   "battery: a profile picked, the new one sent back");
  client_say(&bat, "{\"cmd\":\"battery\",\"action\":\"brightness\","
                   "\"display\":\"display1\",\"delta\":10}");
  client_say(&bat, "{\"cmd\":\"battery\",\"action\":\"block\",\"value\":1}");
  CTUI_TEST_ASSERT(
      bus_fake_logged(f, "upower", "SetBrightness display1 50", 3000) &&
          bus_fake_logged(f, "upower", "AddInhibition", 3000),
      "battery: brightness and the sleep block");

  CTUI_TEST_ASSERT(heard(f, &net, "\"primary\":{\"name\":\"HomeNet\"", 5000),
                   "network: NM's state");
  client_say(&net, "{\"cmd\":\"network\",\"action\":\"connect\",\"ssid\":"
                   "\"Neighbour\"}");
  int round = -1;
  unsigned id = 0;
  CTUI_TEST_ASSERT(heard(f, &prompt, "Neighbour", 5000) &&
                       (id = prompt_of(&prompt, &round)) > 0,
                   "network: a secured one, its password asked in the "
                   "prompt popup");
  char line[256];
  snprintf(line, sizeof line,
           "{\"cmd\":\"prompt\",\"action\":\"answer\",\"id\":%u,"
           "\"round\":%d,\"values\":[\"hunter22\"]}",
           id, round);
  client_say(&prompt, line);
  CTUI_TEST_ASSERT(
      bus_fake_logged(f, "nm", "connected Neighbour", 5000) &&
          heard(f, &net, "\"primary\":{\"name\":\"Neighbour\"", 3000),
      "network: answered, connected");

  CTUI_TEST_ASSERT(heard(f, &bt, "\"name\":\"Headphones\"", 5000),
                   "bluetooth: bluez's devices");
  client_say(&bt, "{\"cmd\":\"bluetooth\",\"action\":\"connect\","
                  "\"address\":\"AA:00:00:00:00:02\"}");
  CTUI_TEST_ASSERT(bus_fake_logged(f, "bluez",
                                   "Connect /org/bluez/hci0/"
                                   "dev_AA_00_00_00_00_02",
                                   3000),
                   "bluetooth: connect");

  CTUI_TEST_ASSERT(heard(f, &dev, "\"name\":\"STICK\"", 5000),
                   "devices: udisks' volumes");
  client_say(&dev, "{\"cmd\":\"devices\",\"action\":\"mount\",\"id\":"
                   "\"/org/freedesktop/UDisks2/block_devices/sdc2\"}");
  CTUI_TEST_ASSERT(bus_fake_logged(f, "udisks",
                                   "Mount /org/freedesktop/"
                                   "UDisks2/block_devices/sdc2",
                                   3000) &&
                       heard(f, &dev, "/run/media/fake/sdc2", 3000),
                   "devices: mounted");

  /* the stick removed, plugged back in: automounted, and a note offering
   * to remove it again */
  client_say(&dev, "{\"cmd\":\"devices\",\"action\":\"remove\",\"id\":"
                   "\"/org/freedesktop/UDisks2/block_devices/sdc1\"}");
  CTUI_TEST_ASSERT(bus_fake_logged(f, "udisks", "unplugged", 5000),
                   "devices: removed (unmounted, powered off)");
  client_forget(&notes);
  client_forget(&dev);
  bus_fake_signal(f, "udisks", SIGUSR2);
  CTUI_TEST_ASSERT(bus_fake_logged(f, "udisks", "plugged the stick in", 3000) &&
                       heard(f, &notes, "Safely remove", 5000),
                   "devices: plugged in, a note");
  CTUI_TEST_ASSERT(bus_fake_logged(f, "udisks",
                                   "Mount /org/freedesktop/UDisks2/"
                                   "block_devices/sdc2",
                                   3000),
                   "devices: \"automount\" mounted what wasn't");
  unsigned dnote = 0;
  const char *at = notes.heard.s ? strstr(notes.heard.s, "{\"id\":") : NULL;
  if (at) {
    sscanf(at, "{\"id\":%u", &dnote);
  }
  char inv[512];
  snprintf(inv, sizeof inv,
           "{\"cmd\":\"invoke\",\"id\":%u,\"action\":\"remove:/org/"
           "freedesktop/UDisks2/block_devices/sdc1\"}",
           dnote);
  client_say(&notes, inv);
  int again = 0;
  for (long end = bus_fake_now_ms() + 5000;
       !again && bus_fake_now_ms() < end;) {
    const char *in = strstr(bus_fake_log(f, "udisks"), "plugged the stick in");
    again = in && strstr(in, "unplugged") != NULL;
    bus_fake_pump(f, 20);
  }
  CTUI_TEST_ASSERT(dnote && again, "devices: the note's Safely remove");

  CTUI_TEST_ASSERT(heard(f, &media, "\"identity\":\"Fake Player\"", 5000),
                   "media: the player");
  client_say(&media, "{\"cmd\":\"media\",\"action\":\"next\"}");
  CTUI_TEST_ASSERT(bus_fake_logged(f, "mpris_player", "Next", 3000) &&
                       heard(f, &media, "Cornfield Chase", 3000),
                   "media: next, the current player's");

  CTUI_TEST_ASSERT(heard(f, &vol, "alsa_output.speakers", 5000),
                   "volume: pactl's state");
  client_say(&vol, "{\"cmd\":\"volume\",\"action\":\"set\",\"kind\":\"sink\","
                   "\"key\":\"alsa_output.speakers\",\"value\":30}");
  char log[300];
  snprintf(log, sizeof log, "%s/pactl/state.log", root);
  int ran = 0;
  for (long end = bus_fake_now_ms() + 3000; !ran && bus_fake_now_ms() < end;) {
    char *text = ctui_wm_config_read(log);
    ran = text && strstr(text, "set-sink-volume alsa_output.speakers 30%");
    free(text);
    bus_fake_pump(f, 20);
  }
  CTUI_TEST_ASSERT(ran, "volume: set through pactl");

  /* notifications: an app's Notify, shown, invoked */
  sd_bus_message *m = NULL;
  sd_bus_message_new_method_call(f->client, &m, "org.freedesktop.Notifications",
                                 "/org/freedesktop/Notifications",
                                 "org.freedesktop.Notifications", "Notify");
  const char *actions[] = {"default", "Open", NULL};
  sd_bus_message_append(m, "susss", "test", 0u, "", "Hello there", "body");
  sd_bus_message_append_strv(m, (char **)actions);
  sd_bus_message_append(m, "a{sv}i", 0, -1);
  sd_bus_message *r = bus_fake_call(f, m, 3000);
  unsigned note = 0;
  CTUI_TEST_ASSERT(r && sd_bus_message_read(r, "u", &note) >= 0 && note &&
                       heard(f, &notes, "Hello there", 3000),
                   "notifications: an app's note reaches the widget");
  sd_bus_message_unref(r);
  snprintf(line, sizeof line, "{\"cmd\":\"dismiss\",\"id\":%u}", note);
  client_forget(&notes);
  client_say(&notes, line);
  CTUI_TEST_ASSERT(heard(f, &notes, "{\"notifications\":[]", 3000),
                   "notifications: dismissed");

  /* the clipboard: klipper's setClipboardContents, in the history */
  sd_bus_message_new_method_call(f->client, &m, "org.kde.klipper", "/klipper",
                                 "org.kde.klipper.klipper",
                                 "setClipboardContents");
  sd_bus_message_append(m, "s", "copied text");
  sd_bus_message_unref(bus_fake_call(f, m, 3000));
  CTUI_TEST_ASSERT(heard(f, &clip, "copied text", 3000),
                   "clipboard: klipper's call lands in the history");
  client_say(&clip, "{\"cmd\":\"clipboard\",\"action\":\"clear\"}");

  /* FileManager1 and the portal chooser: owned; with no zone to open
   * ctui-files in, a chooser ends at once */
  sd_bus_message_new_method_call(f->client, &m, "org.freedesktop.FileManager1",
                                 "/org/freedesktop/FileManager1",
                                 "org.freedesktop.FileManager1", "ShowItems");
  const char *items[] = {"file:///tmp/x.txt", NULL};
  sd_bus_message_append_strv(m, (char **)items);
  sd_bus_message_append(m, "s", "");
  r = bus_fake_call(f, m, 3000);
  CTUI_TEST_ASSERT(r && !sd_bus_message_is_method_error(r, NULL),
                   "FileManager1: ShowItems answered");
  sd_bus_message_unref(r);
  sd_bus_message_new_method_call(
      f->client, &m, "org.freedesktop.impl.portal.desktop.ctuiwm",
      "/org/freedesktop/portal/desktop",
      "org.freedesktop.impl.portal.FileChooser", "OpenFile");
  sd_bus_message_append(m, "osssa{sv}",
                        "/org/freedesktop/portal/desktop/"
                        "request/1_1/x",
                        "app", "", "Open", 0);
  r = bus_fake_call(f, m, 3000);
  unsigned response = 9;
  CTUI_TEST_ASSERT(r && sd_bus_message_read(r, "u", &response) >= 0 &&
                       response == 2,
                   "the chooser: no zone to show it in, ended");
  sd_bus_message_unref(r);

  /* the tray: an item registering with our watcher */
  bus_fake_run(f, "sni_item", NULL, "--title", "Traytest", NULL);
  CTUI_TEST_ASSERT(heard(f, &tray, "Traytest", 5000), "tray: an item shows");

  CLIENT *all[] = {&bat, &net,   &bt,     &dev,  &media,
                   &vol, &notes, &prompt, &clip, &tray};
  for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
    client_close(all[i]);
  }
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(root)) {
    perror("mkdtemp");
    return 1;
  }
  char path[512];
  snprintf(path, sizeof path, "%s/run", root);
  mkdir(path, 0700);
  setenv("XDG_RUNTIME_DIR", path, 1);
  snprintf(path, sizeof path, "%s/state", root);
  setenv("XDG_STATE_HOME", path, 1);
  snprintf(path, sizeof path, "%s/config", root);
  setenv("XDG_CONFIG_HOME", path, 1);
  setenv("HOME", root, 1);
  unsetenv("WAYLAND_DISPLAY");
  unsetenv("DISPLAY");
  unsetenv("NOTIFY_SOCKET");
  unsetenv("WATCHDOG_USEC");
  setenv("CTUI_WM_SYSTEM_BUS", "session", 1);

  BUS_FAKE f;
  if (bus_fake_open(&f) != 0 || !bus_fake_client(&f)) {
    bus_fake_close(&f);
    return ctui_test_summary();
  }
  /* kitty: popups and zones are a stub that only writes down its argv;
   * pactl: the fake, which the suite makes sure is the one found */
  char cwd[4096], bin[300], cmd[8192];
  if (!getcwd(cwd, sizeof cwd)) {
    return 1;
  }
  snprintf(bin, sizeof bin, "%s/pactl", root);
  mkdir(bin, 0700);
  snprintf(path, sizeof path, "%s/kitten", bin);
  write_text(path, "#!/bin/sh\nprintf '%s\\n' \"$*\" >> \"$0.argv\"\n");
  chmod(path, 0755);
  snprintf(cmd, sizeof cmd, "ln -s '%s/tools/pactl_fake.py' '%s/pactl'", cwd,
           bin);
  CTUI_BUF p = {0};
  ctui_buf_printf(&p, "%s:%s", bin, getenv("PATH") ? getenv("PATH") : "");
  setenv("PATH", p.s, 1);
  free(p.s);
  snprintf(path, sizeof path, "%s/state", bin);
  setenv("PACTL_FAKE_STATE", path, 1);
  snprintf(cmd + strlen(cmd), sizeof cmd - strlen(cmd),
           " && [ \"$(command -v pactl)\" = '%s/pactl' ]", bin);
  if (system(cmd) != 0) {
    printf("  -- the fake pactl isn't the one found: skipped\n");
    bus_fake_close(&f);
    return ctui_test_summary();
  }
  char sock[128];
  snprintf(sock, sizeof sock, "%s/helper.sock", f.dir);
  setenv("CTUI_WM_POLKIT_HELPER", sock, 1);
  CTUI_TEST_ASSERT(
      bus_fake_run(&f, "upower", "org.kde.Solid.PowerManagement.PolicyAgent",
                   NULL) == 0 &&
          bus_fake_run(&f, "nm", "org.freedesktop.NetworkManager", NULL) == 0 &&
          bus_fake_run(&f, "bluez", "org.bluez", NULL) == 0 &&
          bus_fake_run(&f, "udisks", "org.freedesktop.UDisks2", NULL) == 0 &&
          bus_fake_run(&f, "logind", "org.freedesktop.login1", NULL) == 0 &&
          bus_fake_run(&f, "polkit", "org.freedesktop.PolicyKit1", sock,
                       NULL) == 0 &&
          bus_fake_run(&f, "mpris_player", "org.mpris.MediaPlayer2.fake",
                       NULL) == 0,
      "the fakes are up");
  snprintf(cfg_path, sizeof cfg_path, "%s/config.json", root);
  write_text(cfg_path, CONFIG);
  char err[256] = "";
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(cfg_path, err, sizeof err);
  CTUI_TEST_ASSERT(cfg != NULL, "the config loads (%s)", err);
  ctui_wm_config_free(cfg);

  NODEFS nodefs;
  snprintf(path, sizeof path, "%s/run/nodes.sock", root);
  setenv("CTUI_NODES_SOCK", path, 1);
  CTUI_TEST_ASSERT(nodefs_listen(&nodefs, path) == 0, "the nodes' socket");

  pid_t sup = start_supervisor();
  if (sup <= 0) { /* never kill(-1) below */
    bus_fake_close(&f);
    return ctui_test_summary();
  }
  int up = 0;
  for (long end = bus_fake_now_ms() + 5000; !up && bus_fake_now_ms() < end;) {
    up = ctui_wm_hub_alive(ctui_wm_hub_socket());
    bus_fake_pump(&f, 20);
  }
  CTUI_TEST_ASSERT(up, "the supervisor's hub answers");
  if (up) {
    test_services(&f);
    test_icon_paths(&f);
    test_nodes(&f, &nodefs);
  }

  /* a reload without the services: they stop; then SIGTERM: a clean exit */
  write_text(cfg_path, CONFIG_BARE);
  kill(sup, SIGHUP);
  bus_fake_settle(&f, 300);
  CTUI_TEST_ASSERT(bus_fake_logged(&f, "upower", "ReleaseInhibition", 3000) ||
                       bus_fake_logged(&f, "upower", "caller left", 3000),
                   "reloaded without battery: its block let go");
  int gone = 0;
  for (long end = bus_fake_now_ms() + 3000; !gone && bus_fake_now_ms() < end;) {
    char c;
    gone = nodefs.fd >= 0 && read(nodefs.fd, &c, 1) == 0;
    bus_fake_pump(&f, 20);
  }
  CTUI_TEST_ASSERT(gone, "reloaded without nodes: the table let go");
  nodefs_close(&nodefs);
  kill(sup, SIGTERM);
  int status = -1;
  for (long end = bus_fake_now_ms() + 5000; bus_fake_now_ms() < end;) {
    if (waitpid(sup, &status, WNOHANG) == sup) {
      break;
    }
    bus_fake_pump(&f, 20);
  }
  CTUI_TEST_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0,
                   "SIGTERM: a clean exit (%d)", status);
  if (!WIFEXITED(status)) {
    kill(sup, SIGKILL);
    waitpid(sup, NULL, 0);
  }
  bus_fake_close(&f);
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
  if (system(cmd) != 0) {
    printf("  -- couldn't remove %s\n", root);
  }
  return ctui_test_summary();
}
