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
  FILE *file = fopen(path, "w");
  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

/* a hub client with a role, and everything it has heard */
typedef struct {
  int fd;
  CTUI_BUF heard;
} CLIENT;

static int client_open(CLIENT *client, const char *role) {
  *client = (CLIENT){.fd = -1};
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", ctui_wm_hub_socket());
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    if (fd >= 0) {
      close(fd);
    }

    return -1;
  }

  fcntl(fd, F_SETFL, O_NONBLOCK);
  char hello[160];
  int written = snprintf(hello, sizeof hello, "{\"hello\":\"%s\"}\n", role);

  (void)!write(fd, hello, (size_t)written);
  client->fd = fd;
  return 0;
}

static void client_say(CLIENT *client, const char *line) {
  (void)!write(client->fd, line, strlen(line));
  (void)!write(client->fd, "\n", 1);
}

static void client_read(CLIENT *client) {
  char chunk[8192];
  ssize_t got;

  while ((got = read(client->fd, chunk, sizeof chunk)) > 0) {
    ctui_buf_add(&client->heard, chunk, (size_t)got);
  }
}

/* text heard within ms (our own bus served meanwhile: a call of ours may
 * be waiting) */
static int heard(BUS_FAKE *fake, CLIENT *client, const char *text, int ms) {
  for (long end = bus_fake_now_ms() + ms;;) {
    client_read(client);
    if (client->heard.s && strstr(client->heard.s, text)) {
      return 1;
    }

    if (bus_fake_now_ms() >= end) {
      return 0;
    }

    bus_fake_pump(fake, 10);
  }
}

/* forgets what `client` heard so far */
static void client_forget(CLIENT *client) {
  client_read(client);
  client->heard.len = 0;

  if (client->heard.s) {
    client->heard.s[0] = '\0';
  }
}

static void client_close(CLIENT *client) {
  if (client->fd >= 0) {
    close(client->fd);
  }

  free(client->heard.s);
  *client = (CLIENT){.fd = -1};
}

/* the last {"prompt":{"id":N,"round":R,...}} `client` heard: 0 if none */
static unsigned prompt_of(const CLIENT *client, int *round) {
  const char *last = NULL;
  for (const char *cur = client->heard.s;
       cur && (cur = strstr(cur, "{\"prompt\":{")); cur++) {
    last = cur;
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

static int nodefs_listen(NODEFS *nodefs, const char *path) {
  *nodefs = (NODEFS){.listen_fd = -1, .fd = -1};
  struct sockaddr_un addr = {.sun_family = AF_UNIX};

  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);
  nodefs->listen_fd =
      socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  return nodefs->listen_fd >= 0 &&
                 bind(nodefs->listen_fd, (struct sockaddr *)&addr,
                      sizeof addr) == 0 &&
                 listen(nodefs->listen_fd, 4) == 0
             ? 0
             : -1;
}

/* accepts the supervisor and reads what it said; 1 once it's connected */
static int nodefs_read(NODEFS *nodefs) {
  if (nodefs->fd < 0 && nodefs->listen_fd >= 0) {
    nodefs->fd =
        accept4(nodefs->listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
  }

  char buf[4096];
  ssize_t got;

  while (nodefs->fd >= 0 && (got = read(nodefs->fd, buf, sizeof buf)) > 0) {
    ctui_buf_add(&nodefs->heard, buf, (size_t)got);
  }

  return nodefs->fd >= 0;
}

static int nodefs_heard(BUS_FAKE *fake, NODEFS *nodefs, const char *text,
                        int ms) {
  for (long end = bus_fake_now_ms() + ms;;) {
    nodefs_read(nodefs);
    if (nodefs->heard.s && strstr(nodefs->heard.s, text)) {
      return 1;
    }

    if (bus_fake_now_ms() >= end) {
      return 0;
    }

    bus_fake_pump(fake, 10);
  }
}

/* the number the supervisor published path as (0: not yet) */
static unsigned nodefs_node(const NODEFS *nodefs, const char *path) {
  char want[300];
  snprintf(want, sizeof want, "\"path\":\"%s\"", path);
  unsigned id = 0;

  for (const char *cur = nodefs->heard.s; cur && (cur = strstr(cur, want));
       cur++) {
    const char *line = cur;
    while (line > nodefs->heard.s && line[-1] != '\n') {
      line--;
    }

    if (sscanf(line, "{\"pub\":%u,", &id) != 1) {
      id = 0;
    }
  }

  return id;
}

static void nodefs_write(NODEFS *nodefs, unsigned seq, unsigned node,
                         const char *text) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"write\":%u,\"node\":%u,\"v\":", seq, node);
  ctui_json_quote(&buf, text);
  ctui_buf_add(&buf, "}\n", 2);
  (void)!write(nodefs->fd, buf.s, buf.len);
  free(buf.s);
}

static void nodefs_close(NODEFS *nodefs) {
  if (nodefs->fd >= 0) {
    close(nodefs->fd);
  }

  if (nodefs->listen_fd >= 0) {
    close(nodefs->listen_fd);
  }

  free(nodefs->heard.s);
}

/* the supervisor's nodes: published with the services' state, writes
 * through the services' own entry points, refusals and replies acked */
static void test_nodes(BUS_FAKE *fake, NODEFS *nodefs) {
  CTUI_TEST_ASSERT(nodefs_heard(fake, nodefs, "{\"hello\":\"ctui-wm\"", 5000) &&
                       nodefs_heard(fake, nodefs, "\"single\":true", 100),
                   "nodes: the supervisor's hello, single-instance");
  CTUI_TEST_ASSERT(
      nodefs_heard(fake, nodefs, "\"path\":\"reload\"", 3000) &&
          nodefs_heard(fake, nodefs, "\"path\":\"notify/new\"", 3000) &&
          nodefs_heard(fake, nodefs, "\"path\":\"media/fake/title\"", 3000) &&
          nodefs_heard(fake, nodefs, "\"path\":\"volume/sink/level\"", 3000),
      "nodes: reload, notify, media and volume published");
  unsigned level = nodefs_node(nodefs, "volume/sink/level");
  unsigned next = nodefs_node(nodefs, "media/fake/next");
  unsigned news = nodefs_node(nodefs, "notify/new");

  CTUI_TEST_ASSERT(level && next && news, "nodes: their numbers (%u %u %u)",
                   level, next, news);

  nodefs_write(nodefs, 1, level, "45\n");
  char log[300];
  snprintf(log, sizeof log, "%s/pactl/state.log", root);
  int ran = 0;

  for (long end = bus_fake_now_ms() + 3000; !ran && bus_fake_now_ms() < end;) {
    char *text = ctui_wm_config_read(log);
    ran = text && strstr(text, "set-sink-volume alsa_output.speakers 45%");
    free(text);
    bus_fake_pump(fake, 20);
  }

  char set[64];
  snprintf(set, sizeof set, "{\"set\":%u,\"v\":\"45\"}", level);
  CTUI_TEST_ASSERT(
      ran && nodefs_heard(fake, nodefs, "{\"ack\":1,\"err\":0}", 3000) &&
          nodefs_heard(fake, nodefs, set, 100),
      "nodes: a level written goes through pactl, the node moves");
  nodefs_write(nodefs, 2, level, "loud");
  char refused[64];

  snprintf(refused, sizeof refused, "{\"ack\":2,\"err\":%d}", EINVAL);
  CTUI_TEST_ASSERT(nodefs_heard(fake, nodefs, refused, 3000),
                   "nodes: a level that isn't a number refused");

  nodefs_write(nodefs, 3, next, "");
  CTUI_TEST_ASSERT(nodefs_heard(fake, nodefs, "{\"ack\":3,\"err\":0}", 3000) &&
                       bus_fake_logged(fake, "mpris_player", "Next", 3000),
                   "nodes: media/fake/next reaches the player");

  nodefs_write(nodefs, 4, news, "From the files\nits body");
  CTUI_TEST_ASSERT(
      nodefs_heard(fake, nodefs, "{\"ack\":4,\"err\":0,\"reply\":\"", 3000) &&
          nodefs_heard(fake, nodefs, "\"v\":\"From the files\"", 3000),
      "nodes: notify/new answers with its id, the note published");
  unsigned id = 0;
  const char *at = nodefs->heard.s ? strstr(nodefs->heard.s,
                                            "{\"ack\":4,\"err\":0,\"reply\":\"")
                                   : NULL;

  if (at) {
    id = (unsigned)strtoul(at + strlen("{\"ack\":4,\"err\":0,\"reply\":\""),
                           NULL, 10);
  }

  char path[64];
  snprintf(path, sizeof path, "notify/%u/dismiss", id);
  unsigned dismiss = nodefs_node(nodefs, path);
  CTUI_TEST_ASSERT(id && dismiss, "nodes: %s published", path);
  unsigned summary = 0;

  snprintf(path, sizeof path, "notify/%u/summary", id);
  summary = nodefs_node(nodefs, path);
  nodefs_write(nodefs, 5, dismiss, "");
  char remove_cmd[32];

  snprintf(remove_cmd, sizeof remove_cmd, "{\"rm\":%u}", summary);
  CTUI_TEST_ASSERT(nodefs_heard(fake, nodefs, "{\"ack\":5,\"err\":0}", 3000) &&
                       nodefs_heard(fake, nodefs, remove_cmd, 3000),
                   "nodes: dismissed through its file, its nodes removed");
  nodefs_write(nodefs, 6, dismiss, "");
  snprintf(refused, sizeof refused, "{\"ack\":6,\"err\":%d}", ENOENT);
  CTUI_TEST_ASSERT(nodefs_heard(fake, nodefs, refused, 3000),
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
static void test_icon_paths(BUS_FAKE *fake) {
  char png[600];
  char line[1400];

  snprintf(png, sizeof png, "%s/tile.png", root);
  write_text(png, "\x89PNG\r\n\x1a\n");
  CLIENT dial = {.fd = -1};

  CTUI_TEST_ASSERT(client_open(&dial, "dial") == 0, "a dial's client");
  snprintf(line, sizeof line,
           "{\"cmd\":\"launcher\",\"action\":\"icon-paths\",\"names\":"
           "[\"%s\",\"%s/none.png\"]}",
           png, root);
  char want_png[700];
  char want_none[700];

  snprintf(want_png, sizeof want_png, "\"%s\":\"%s\"", png, png);
  snprintf(want_none, sizeof want_none, "\"%s/none.png\":\"\"", root);
  int got = 0;

  for (int i = 0; i < 20 && !got; i++) {
    client_say(&dial, line);
    got =
        heard(fake, &dial, want_png, 250) && heard(fake, &dial, want_none, 50);
  }

  CTUI_TEST_ASSERT(got && strstr(dial.heard.s, "{\"icon_paths\":{"),
                   "icon-paths: the PNG found, \"\" for none, asked again "
                   "while looked up (%s)",
                   dial.heard.s ? dial.heard.s : "-");
  client_close(&dial);
}

static void test_services(BUS_FAKE *fake) {
  CLIENT bat = {.fd = -1};
  CLIENT net = bat;
  CLIENT bt_client = bat;
  CLIENT dev = bat;
  CLIENT media = bat;
  CLIENT vol = bat;
  CLIENT notes = bat;
  CLIENT prompt = bat;
  CLIENT clip = bat;
  CLIENT tray = bat;
  CTUI_TEST_ASSERT(client_open(&bat, "battery") == 0 &&
                       client_open(&net, "network") == 0 &&
                       client_open(&bt_client, "bluetooth") == 0 &&
                       client_open(&dev, "devices") == 0 &&
                       client_open(&media, "media") == 0 &&
                       client_open(&vol, "volume") == 0 &&
                       client_open(&notes, "notifications") == 0 &&
                       client_open(&prompt, "prompt") == 0 &&
                       client_open(&clip, "clipboard") == 0 &&
                       client_open(&tray, "tray") == 0,
                   "the widgets' roles connected");

  /* each widget's snapshot, then a command reaching its fake */
  CTUI_TEST_ASSERT(heard(fake, &bat, "\"name\":\"BAT0\"", 5000) &&
                       heard(fake, &bat, "\"profile\":\"balanced\"", 3000),
                   "battery: UPower's state");
  client_say(&bat, "{\"cmd\":\"battery\",\"action\":\"profile\","
                   "\"value\":\"performance\"}");
  CTUI_TEST_ASSERT(
      bus_fake_logged(fake, "upower", "profile performance", 3000) &&
          heard(fake, &bat, "\"profile\":\"performance\"", 3000),
      "battery: a profile picked, the new one sent back");
  client_say(&bat, "{\"cmd\":\"battery\",\"action\":\"brightness\","
                   "\"display\":\"display1\",\"delta\":10}");
  client_say(&bat, "{\"cmd\":\"battery\",\"action\":\"block\",\"value\":1}");
  CTUI_TEST_ASSERT(
      bus_fake_logged(fake, "upower", "SetBrightness display1 50", 3000) &&
          bus_fake_logged(fake, "upower", "AddInhibition", 3000),
      "battery: brightness and the sleep block");

  CTUI_TEST_ASSERT(heard(fake, &net, "\"primary\":{\"name\":\"HomeNet\"", 5000),
                   "network: NM's state");
  client_say(&net, "{\"cmd\":\"network\",\"action\":\"connect\",\"ssid\":"
                   "\"Neighbour\"}");
  int round = -1;
  unsigned id = 0;
  CTUI_TEST_ASSERT(heard(fake, &prompt, "Neighbour", 5000) &&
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
      bus_fake_logged(fake, "nm", "connected Neighbour", 5000) &&
          heard(fake, &net, "\"primary\":{\"name\":\"Neighbour\"", 3000),
      "network: answered, connected");

  CTUI_TEST_ASSERT(heard(fake, &bt_client, "\"name\":\"Headphones\"", 5000),
                   "bluetooth: bluez's devices");
  client_say(&bt_client, "{\"cmd\":\"bluetooth\",\"action\":\"connect\","
                         "\"address\":\"AA:00:00:00:00:02\"}");
  CTUI_TEST_ASSERT(bus_fake_logged(fake, "bluez",
                                   "Connect /org/bluez/hci0/"
                                   "dev_AA_00_00_00_00_02",
                                   3000),
                   "bluetooth: connect");

  CTUI_TEST_ASSERT(heard(fake, &dev, "\"name\":\"STICK\"", 5000),
                   "devices: udisks' volumes");
  client_say(&dev, "{\"cmd\":\"devices\",\"action\":\"mount\",\"id\":"
                   "\"/org/freedesktop/UDisks2/block_devices/sdc2\"}");
  CTUI_TEST_ASSERT(bus_fake_logged(fake, "udisks",
                                   "Mount /org/freedesktop/"
                                   "UDisks2/block_devices/sdc2",
                                   3000) &&
                       heard(fake, &dev, "/run/media/fake/sdc2", 3000),
                   "devices: mounted");

  /* the stick removed, plugged back in: automounted, and a note offering
   * to remove it again */
  client_say(&dev, "{\"cmd\":\"devices\",\"action\":\"remove\",\"id\":"
                   "\"/org/freedesktop/UDisks2/block_devices/sdc1\"}");
  CTUI_TEST_ASSERT(bus_fake_logged(fake, "udisks", "unplugged", 5000),
                   "devices: removed (unmounted, powered off)");
  client_forget(&notes);
  client_forget(&dev);
  bus_fake_signal(fake, "udisks", SIGUSR2);
  CTUI_TEST_ASSERT(
      bus_fake_logged(fake, "udisks", "plugged the stick in", 3000) &&
          heard(fake, &notes, "Safely remove", 5000),
      "devices: plugged in, a note");
  CTUI_TEST_ASSERT(bus_fake_logged(fake, "udisks",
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
    const char *in =
        strstr(bus_fake_log(fake, "udisks"), "plugged the stick in");
    again = in && strstr(in, "unplugged") != NULL;
    bus_fake_pump(fake, 20);
  }

  CTUI_TEST_ASSERT(dnote && again, "devices: the note's Safely remove");

  CTUI_TEST_ASSERT(heard(fake, &media, "\"identity\":\"Fake Player\"", 5000),
                   "media: the player");
  client_say(&media, "{\"cmd\":\"media\",\"action\":\"next\"}");
  CTUI_TEST_ASSERT(bus_fake_logged(fake, "mpris_player", "Next", 3000) &&
                       heard(fake, &media, "Cornfield Chase", 3000),
                   "media: next, the current player's");

  CTUI_TEST_ASSERT(heard(fake, &vol, "alsa_output.speakers", 5000),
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
    bus_fake_pump(fake, 20);
  }

  CTUI_TEST_ASSERT(ran, "volume: set through pactl");

  /* notifications: an app's Notify, shown, invoked */
  sd_bus_message *msg = NULL;
  sd_bus_message_new_method_call(fake->client, &msg,
                                 "org.freedesktop.Notifications",
                                 "/org/freedesktop/Notifications",
                                 "org.freedesktop.Notifications", "Notify");
  const char *actions[] = {"default", "Open", NULL};

  sd_bus_message_append(msg, "susss", "test", 0u, "", "Hello there", "body");
  sd_bus_message_append_strv(msg, (char **)actions);
  sd_bus_message_append(msg, "a{sv}i", 0, -1);
  sd_bus_message *reply = bus_fake_call(fake, msg, 3000);
  unsigned note = 0;

  CTUI_TEST_ASSERT(reply && sd_bus_message_read(reply, "u", &note) >= 0 &&
                       note && heard(fake, &notes, "Hello there", 3000),
                   "notifications: an app's note reaches the widget");
  sd_bus_message_unref(reply);
  snprintf(line, sizeof line, "{\"cmd\":\"dismiss\",\"id\":%u}", note);
  client_forget(&notes);
  client_say(&notes, line);
  CTUI_TEST_ASSERT(heard(fake, &notes, "{\"notifications\":[]", 3000),
                   "notifications: dismissed");

  /* the clipboard: klipper's setClipboardContents, in the history */
  sd_bus_message_new_method_call(fake->client, &msg, "org.kde.klipper",
                                 "/klipper", "org.kde.klipper.klipper",
                                 "setClipboardContents");
  sd_bus_message_append(msg, "s", "copied text");
  sd_bus_message_unref(bus_fake_call(fake, msg, 3000));
  CTUI_TEST_ASSERT(heard(fake, &clip, "copied text", 3000),
                   "clipboard: klipper's call lands in the history");
  client_say(&clip, "{\"cmd\":\"clipboard\",\"action\":\"clear\"}");

  /* FileManager1 and the portal chooser: owned; with no zone to open
   * ctui-files in, a chooser ends at once */
  sd_bus_message_new_method_call(fake->client, &msg,
                                 "org.freedesktop.FileManager1",
                                 "/org/freedesktop/FileManager1",
                                 "org.freedesktop.FileManager1", "ShowItems");
  const char *items[] = {"file:///tmp/x.txt", NULL};

  sd_bus_message_append_strv(msg, (char **)items);
  sd_bus_message_append(msg, "s", "");
  reply = bus_fake_call(fake, msg, 3000);
  CTUI_TEST_ASSERT(reply && !sd_bus_message_is_method_error(reply, NULL),
                   "FileManager1: ShowItems answered");
  sd_bus_message_unref(reply);
  sd_bus_message_new_method_call(
      fake->client, &msg, "org.freedesktop.impl.portal.desktop.ctuiwm",
      "/org/freedesktop/portal/desktop",
      "org.freedesktop.impl.portal.FileChooser", "OpenFile");
  sd_bus_message_append(msg, "osssa{sv}",
                        "/org/freedesktop/portal/desktop/"
                        "request/1_1/x",
                        "app", "", "Open", 0);
  reply = bus_fake_call(fake, msg, 3000);
  unsigned response = 9;

  CTUI_TEST_ASSERT(reply && sd_bus_message_read(reply, "u", &response) >= 0 &&
                       response == 2,
                   "the chooser: no zone to show it in, ended");
  sd_bus_message_unref(reply);

  /* the tray: an item registering with our watcher */
  bus_fake_run(fake, "sni_item", NULL, "--title", "Traytest", NULL);
  CTUI_TEST_ASSERT(heard(fake, &tray, "Traytest", 5000), "tray: an item shows");

  CLIENT *all[] = {&bat, &net,   &bt_client, &dev,  &media,
                   &vol, &notes, &prompt,    &clip, &tray};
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

  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0 || !bus_fake_client(&fake)) {
    bus_fake_close(&fake);
    return ctui_test_summary();
  }

  /* kitty: popups and zones are a stub that only writes down its argv;
   * pactl: the fake, which the suite makes sure is the one found */
  char cwd[4096];
  char bin[300];
  char cmd[8192];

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
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "%s:%s", bin, getenv("PATH") ? getenv("PATH") : "");
  setenv("PATH", buf.s, 1);
  free(buf.s);
  snprintf(path, sizeof path, "%s/state", bin);
  setenv("PACTL_FAKE_STATE", path, 1);
  snprintf(cmd + strlen(cmd), sizeof cmd - strlen(cmd),
           " && [ \"$(command -v pactl)\" = '%s/pactl' ]", bin);

  if (system(cmd) != 0) {
    printf("  -- the fake pactl isn't the one found: skipped\n");
    bus_fake_close(&fake);
    return ctui_test_summary();
  }

  char sock[128];
  snprintf(sock, sizeof sock, "%s/helper.sock", fake.dir);
  setenv("CTUI_WM_POLKIT_HELPER", sock, 1);
  CTUI_TEST_ASSERT(
      bus_fake_run(&fake, "upower", "org.kde.Solid.PowerManagement.PolicyAgent",
                   NULL) == 0 &&
          bus_fake_run(&fake, "nm", "org.freedesktop.NetworkManager", NULL) ==
              0 &&
          bus_fake_run(&fake, "bluez", "org.bluez", NULL) == 0 &&
          bus_fake_run(&fake, "udisks", "org.freedesktop.UDisks2", NULL) == 0 &&
          bus_fake_run(&fake, "logind", "org.freedesktop.login1", NULL) == 0 &&
          bus_fake_run(&fake, "polkit", "org.freedesktop.PolicyKit1", sock,
                       NULL) == 0 &&
          bus_fake_run(&fake, "mpris_player", "org.mpris.MediaPlayer2.fake",
                       NULL) == 0,
      "the fakes are up");
  snprintf(cfg_path, sizeof cfg_path, "%s/config.json", root);
  write_text(cfg_path, CONFIG);
  char err[256] = "";
  CTUI_WM_CONFIG *config = ctui_wm_config_load(cfg_path, err, sizeof err);

  CTUI_TEST_ASSERT(config != NULL, "the config loads (%s)", err);
  ctui_wm_config_free(config);

  NODEFS nodefs;
  snprintf(path, sizeof path, "%s/run/nodes.sock", root);
  setenv("CTUI_NODES_SOCK", path, 1);
  CTUI_TEST_ASSERT(nodefs_listen(&nodefs, path) == 0, "the nodes' socket");

  pid_t sup = start_supervisor();
  if (sup <= 0) {
    /* never kill(-1) below */
    bus_fake_close(&fake);
    return ctui_test_summary();
  }

  int up = 0;
  for (long end = bus_fake_now_ms() + 5000; !up && bus_fake_now_ms() < end;) {
    up = ctui_wm_hub_alive(ctui_wm_hub_socket());
    bus_fake_pump(&fake, 20);
  }

  CTUI_TEST_ASSERT(up, "the supervisor's hub answers");
  if (up) {
    test_services(&fake);
    test_icon_paths(&fake);
    test_nodes(&fake, &nodefs);
  }

  /* a reload without the services: they stop; then SIGTERM: a clean exit */
  write_text(cfg_path, CONFIG_BARE);
  kill(sup, SIGHUP);
  bus_fake_settle(&fake, 300);
  CTUI_TEST_ASSERT(
      bus_fake_logged(&fake, "upower", "ReleaseInhibition", 3000) ||
          bus_fake_logged(&fake, "upower", "caller left", 3000),
      "reloaded without battery: its block let go");
  int gone = 0;

  for (long end = bus_fake_now_ms() + 3000; !gone && bus_fake_now_ms() < end;) {
    char ch;
    gone = nodefs.fd >= 0 && read(nodefs.fd, &ch, 1) == 0;
    bus_fake_pump(&fake, 20);
  }

  CTUI_TEST_ASSERT(gone, "reloaded without nodes: the table let go");
  nodefs_close(&nodefs);
  kill(sup, SIGTERM);
  int status = -1;

  for (long end = bus_fake_now_ms() + 5000; bus_fake_now_ms() < end;) {
    if (waitpid(sup, &status, WNOHANG) == sup) {
      break;
    }

    bus_fake_pump(&fake, 20);
  }

  CTUI_TEST_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0,
                   "SIGTERM: a clean exit (%d)", status);
  if (!WIFEXITED(status)) {
    kill(sup, SIGKILL);
    waitpid(sup, NULL, 0);
  }

  bus_fake_close(&fake);
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);

  if (system(cmd) != 0) {
    printf("  -- couldn't remove %s\n", root);
  }

  return ctui_test_summary();
}
