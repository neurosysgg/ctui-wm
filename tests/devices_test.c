/* The disks-and-devices store (devices.c) without a bus: which volumes
 * its JSON lists and how; and the devices widget (widgets/devview.c)
 * rendering both layouts and hit-testing. The bus side against
 * tools/udisks_fake.py on a private bus (tests/bus_fake.h). */
/* strdup(), mkdtemp(), kill() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "services/devices.h"
#include "widgets/devview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"
#include "drawn_fixture.h"
#include <stdlib.h>
#include <string.h>

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_JSON *snapshot(const CTUI_WM_DEVICES *devices) {
  CTUI_BUF buf = {0};
  ctui_wm_devices_json(devices, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && !strchr(buf.s, '\n'),
                   "devices JSON parses and is one line");
  free(buf.s);
  return msg;
}

static void load(const CTUI_WM_DEVICES *devices, CTUI_WM_DEVVIEW *view) {
  CTUI_JSON *msg = snapshot(devices);
  CTUI_TEST_ASSERT(ctui_wm_devview_load(view, msg),
                   "widget takes the snapshot");
  ctui_json_free(msg);
}

static CTUI_SCREEN *render(CTUI_WM_DEVVIEW *view, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, view, ctui_wm_devview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static CTUI_WM_DEV_VOLUME *volume(CTUI_WM_DEVICES *devices, const char *path,
                                  const char *drive, const char *device,
                                  const char *label, uint64_t size,
                                  const char *mount) {
  CTUI_WM_DEV_VOLUME *dev_volume = ctui_wm_devices_volume(devices, path);
  dev_volume->drive = strdup(drive);
  dev_volume->device = strdup(device);
  dev_volume->label = strdup(label);
  dev_volume->usage = strdup("filesystem");
  dev_volume->filesystem = 1;
  dev_volume->size = size;
  dev_volume->mount = mount ? strdup(mount) : NULL;

  return dev_volume;
}

static const CTUI_JSON *vol_at(const CTUI_JSON *msg, int i) {
  const CTUI_JSON *vols =
      ctui_json_get(ctui_json_get(msg, "devices"), "volumes");
  return vols && i < vols->count ? &vols->items[i] : NULL;
}

static const char *field(const CTUI_JSON *value, const char *key) {
  return ctui_json_str(ctui_json_get(value, key), "?");
}

static int count(const CTUI_JSON *msg) {
  return ctui_json_get(ctui_json_get(msg, "devices"), "volumes")->count;
}

/* --- the bus side: tools/udisks_fake.py --- */

#define UD_BLOCK "/org/freedesktop/UDisks2/block_devices/"
#define UD_STICK "/org/freedesktop/UDisks2/drives/Fake_Stick"

static char g_json[8192];

static void bus_changed(CTUI_WM_DEVICES *devices, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};

  ctui_wm_devices_json(devices, &out);
  snprintf(g_json, sizeof g_json, "%s", out.s);
  free(out.s);
}

static int json_has(void *text) { return strstr(g_json, text) != NULL; }

static int has_not(void *text) { return !strstr(g_json, text); }

static void test_bus(void) {
  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0) {
    return;
  }

  CTUI_TEST_ASSERT(
      bus_fake_run(&fake, "udisks", "org.freedesktop.UDisks2", NULL) == 0,
      "the fake udisks is up");
  CTUI_WM_DEVICES devices;
  ctui_wm_devices_init(&devices);
  devices.changed = bus_changed;
  CTUI_TEST_ASSERT(ctui_wm_devices_bus(&devices, fake.bus) == 0,
                   "followed on the bus");
  CTUI_TEST_ASSERT(
      bus_fake_until(&fake, json_has, "\"loaded\":true", 5000) &&
          strstr(g_json,
                 "{\"id\":\"" UD_BLOCK "sdc1\",\"name\":\"STICK\",\"size\":"
                 "\"32 GB\",\"device\":\"/dev/sdc1\",\"mount\":"
                 "\"/run/media/fake/STICK\",\"removable\":true,\"optical\":"
                 "false,\"state\":\"mounted\"") &&
          strstr(g_json, "\"name\":\"1.5 GB volume\"") &&
          strstr(g_json, "\"name\":\"HOLIDAY\"") &&
          strstr(g_json, "\"optical\":true") && !strstr(g_json, "nvme"),
      "the removable volumes as JSON, not the fixed disk (%s)", g_json);
  const char *plugged[4];

  CTUI_TEST_ASSERT(ctui_wm_devices_take_plugged(&devices, plugged, 4) == 0,
                   "there at the start: not plugged in");

  CTUI_TEST_ASSERT(
      ctui_wm_devices_command(&devices, "mount", UD_BLOCK "sdc2") == 0 &&
          bus_fake_until(&fake, json_has, "\"state\":\"mounting\"", 3000) &&
          bus_fake_until(&fake, json_has, "\"/run/media/fake/sdc2\"", 3000),
      "mounted (%s)", g_json);
  const char *at = ctui_wm_devices_mount_of(&devices, UD_BLOCK "sdc2");

  CTUI_TEST_ASSERT(at && strcmp(at, "/run/media/fake/sdc2") == 0 &&
                       !ctui_wm_devices_mount_of(&devices, UD_BLOCK "nope"),
                   "its mount point looked up");
  CTUI_TEST_ASSERT(
      ctui_wm_devices_command(&devices, "mount", UD_BLOCK "sdc2") == -1,
      "mounted already: nothing to do");

  bus_fake_signal(&fake, "udisks", SIGUSR1);
  bus_fake_logged(&fake, "udisks", "STICK in use", 3000);
  CTUI_TEST_ASSERT(
      ctui_wm_devices_command(&devices, "unmount", UD_BLOCK "sdc1") == 0 &&
          bus_fake_until(&fake, json_has, "\"error\":\"in use\"", 3000) &&
          strstr(g_json, "\"/run/media/fake/STICK\""),
      "busy: still mounted, \"in use\" (%s)", g_json);
  bus_fake_signal(&fake, "udisks", SIGUSR1);
  bus_fake_logged(&fake, "udisks", "STICK not in use", 3000);
  CTUI_TEST_ASSERT(
      ctui_wm_devices_command(&devices, "remove", UD_BLOCK "sdc1") == 0 &&
          bus_fake_until(&fake, json_has, "\"state\":\"removing\"", 3000) &&
          bus_fake_logged(&fake, "udisks", "PowerOff " UD_STICK, 5000) &&
          bus_fake_until(&fake, has_not, "sdc", 3000),
      "removed: both unmounted, the stick powered off (%s)", g_json);

  bus_fake_signal(&fake, "udisks", SIGUSR2);
  CTUI_TEST_ASSERT(
      bus_fake_until(&fake, json_has, "\"name\":\"STICK\"", 3000) &&
          bus_fake_until(&fake, json_has, "1.5 GB volume", 3000) &&
          ctui_wm_devices_take_plugged(&devices, plugged, 4) == 1 &&
          strcmp(plugged[0], UD_STICK) == 0 &&
          ctui_wm_devices_take_plugged(&devices, plugged, 4) == 0,
      "plugged back in: reported once");
  CTUI_WM_DEV_NOTE note;
  CTUI_TEST_ASSERT(
      ctui_wm_devices_note(&devices, UD_STICK, &note) == 0 &&
          strstr(note.summary, "STICK") && note.action_count == 3 &&
          strcmp(note.keys[2], "remove:" UD_BLOCK "sdc1") == 0,
      "its note: open each, remove (%s, %d)", note.summary, note.action_count);

  /* a remove while a mount on the drive is still on its way (automount
   * right after a plug-in): it waits for the mount, then unmounts both
   * and powers the stick off */
  CTUI_TEST_ASSERT(
      ctui_wm_devices_command(&devices, "mount", UD_BLOCK "sdc2") == 0 &&
          ctui_wm_devices_command(&devices, "remove", UD_BLOCK "sdc1") == 0 &&
          bus_fake_until(&fake, json_has, "\"state\":\"removing\"", 1000),
      "a remove during a mount: taken, waiting");
  int gone = 0;

  for (long end = bus_fake_now_ms() + 5000; !gone && bus_fake_now_ms() < end;) {
    const char *in =
        strstr(bus_fake_log(&fake, "udisks"), "plugged the stick in");
    gone = in && strstr(in, "unplugged") != NULL;
    bus_fake_pump(&fake, 20);
  }

  CTUI_TEST_ASSERT(gone && bus_fake_until(&fake, has_not, "sdc", 3000),
                   "and done once the mount answered: unplugged (%s)", g_json);
  bus_fake_signal(&fake, "udisks", SIGUSR2); /* back for what follows */
  bus_fake_until(&fake, json_has, "\"name\":\"STICK\"", 3000);

  CTUI_TEST_ASSERT(
      ctui_wm_devices_command(&devices, "remove", UD_BLOCK "sr0") == 0 &&
          bus_fake_logged(&fake, "udisks", "disc ejected", 3000) &&
          bus_fake_until(&fake, has_not, "HOLIDAY", 3000),
      "the disc ejected");
  CTUI_TEST_ASSERT(
      ctui_wm_devices_command(&devices, "mount", UD_BLOCK "nope") == -1 &&
          ctui_wm_devices_command(&devices, "format", UD_BLOCK "sdc1") == -1,
      "an unknown volume or action: refused");

  bus_fake_signal(&fake, "udisks", SIGTERM);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, json_has, "\"loaded\":false", 3000) &&
                       strstr(g_json, "\"volumes\":[]"),
                   "udisks gone: nothing listed (%s)", g_json);
  ctui_wm_devices_free(&devices);
  bus_fake_close(&fake);
}

int main(void) {
  ctui_log_init(E_ALL);

  char size[32];
  ctui_wm_devices_size(31914983424ULL, size, sizeof size);
  CTUI_TEST_ASSERT(strcmp(size, "32 GB") == 0, "sizes: SI, whole from 10 up");
  ctui_wm_devices_size(1500000000ULL, size, sizeof size);
  CTUI_TEST_ASSERT(strcmp(size, "1.5 GB") == 0, "... one decimal below 10");
  ctui_wm_devices_size(999700000000ULL, size, sizeof size);
  CTUI_TEST_ASSERT(strcmp(size, "1.0 TB") == 0, "... rounded up a unit");
  ctui_wm_devices_size(512, size, sizeof size);
  CTUI_TEST_ASSERT(strcmp(size, "512 B") == 0, "... bytes as they are");

  /* --- the store --- */
  CTUI_WM_DEVICES devices;
  ctui_wm_devices_init(&devices);

  CTUI_WM_DEV_DRIVE *drive = ctui_wm_devices_drive(&devices, "/drives/stick");
  drive->bus = strdup("usb");
  drive->can_power_off = 1;
  drive = ctui_wm_devices_drive(&devices, "/drives/dvd");
  drive->bus = strdup("sata");
  drive->removable = 1;
  drive->ejectable = 1;
  drive->optical = 1;
  drive = ctui_wm_devices_drive(&devices, "/drives/ssd");
  drive->bus = strdup("");

  volume(&devices, "/block/sdc2", "/drives/stick", "/dev/sdc2", "",
         1500000000ULL, NULL);
  volume(&devices, "/block/sdc1", "/drives/stick", "/dev/sdc1", "STICK",
         31914983424ULL, "/run/media/me/STICK");
  volume(&devices, "/block/sr0", "/drives/dvd", "/dev/sr0", "HOLIDAY",
         4700000000ULL, NULL);
  volume(&devices, "/block/nvme1", "/drives/ssd", "/dev/nvme0n1p2", "nvme",
         3571271598080ULL, "/run/media/me/nvme");
  volume(&devices, "/block/root", "/drives/ssd", "/dev/nvme0n1p4",
         "endeavouros", 398000000000ULL, "/");
  volume(&devices, "/block/win", "/drives/ssd", "/dev/nvme0n1p5", "Windows",
         900000000000ULL, NULL);
  CTUI_WM_DEV_VOLUME *dev_volume = volume(
      &devices, "/block/swap", "/drives/stick", "/dev/sdc3", "", 1000, NULL);

  free(dev_volume->usage);
  dev_volume->usage = strdup("other");
  dev_volume = volume(&devices, "/block/hidden", "/drives/stick", "/dev/sdc4",
                      "EFI", 1000, NULL);
  dev_volume->ignore = 1;
  volume(&devices, "/block/loop0", "/", "/dev/loop0", "img", 1000, NULL);
  devices.loaded = 1; /* what GetManagedObjects listed */

  CTUI_JSON *msg = snapshot(&devices);
  CTUI_TEST_ASSERT(count(msg) == 3,
                   "removable drives only; no swap, no hidden, no loop");
  CTUI_TEST_ASSERT(
      strcmp(field(vol_at(msg, 0), "name"), "HOLIDAY") == 0 &&
          ctui_json_bool(ctui_json_get(vol_at(msg, 0), "optical"), 0) &&
          strcmp(field(vol_at(msg, 1), "name"), "STICK") == 0 &&
          strcmp(field(vol_at(msg, 1), "state"), "mounted") == 0 &&
          strcmp(field(vol_at(msg, 1), "mount"), "/run/media/me/STICK") == 0 &&
          strcmp(field(vol_at(msg, 1), "size"), "32 GB") == 0 &&
          strcmp(field(vol_at(msg, 2), "name"), "1.5 GB volume") == 0 &&
          strcmp(field(vol_at(msg, 2), "state"), "unmounted") == 0 &&
          ctui_json_bool(ctui_json_get(vol_at(msg, 2), "removable"), 0),
      "by drive, then device; an unlabeled one named by its size");
  ctui_json_free(msg);

  devices.show_all = 1;
  msg = snapshot(&devices);
  CTUI_TEST_ASSERT(
      count(msg) == 5 && strcmp(field(vol_at(msg, 3), "name"), "nvme") == 0 &&
          !ctui_json_bool(ctui_json_get(vol_at(msg, 3), "removable"), 1) &&
          strcmp(field(vol_at(msg, 4), "name"), "Windows") == 0,
      "\"all\": fixed disks after, but not what the system mounted (/)");
  ctui_json_free(msg);
  devices.show_all = 0;

  devices.volumes[1].busy = "removing";
  devices.volumes[0].error = strdup("in use");
  msg = snapshot(&devices);
  CTUI_TEST_ASSERT(strcmp(field(vol_at(msg, 1), "state"), "removing") == 0 &&
                       strcmp(field(vol_at(msg, 2), "error"), "in use") == 0,
                   "our state and the last refusal");
  ctui_json_free(msg);
  CTUI_TEST_ASSERT(ctui_wm_devices_command(&devices, "mount", "/block/sdc2") ==
                       -1,
                   "no bus: commands refused");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_devices_mount_of(&devices, "/block/sdc1"),
                          "/run/media/me/STICK") == 0 &&
                       !ctui_wm_devices_mount_of(&devices, "/block/sdc2") &&
                       !ctui_wm_devices_mount_of(&devices, "/nope"),
                   "the mount point to open");

  /* --- the widget, full layout --- */
  CTUI_WM_DEVVIEW view = ctui_wm_devview_make();
  load(&devices, &view);
  CTUI_SCREEN *screen = render(&view, 5, 32);

  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "💿 HOLIDAY") &&
                       ctui_test_row_contains(screen, 0, "4.7 GB ⏏"),
                   "a disc: 💿, size, ⏏");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "💾 STICK") &&
                       ctui_test_row_contains(screen, 1, "32 GB …"),
                   "busy: … instead of ⏏");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "1.5 GB volume") &&
                       ctui_test_row_contains(screen, 2, "in use ⏏"),
                   "a refusal in place of the size");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&view, 5, 32);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_at(screen, 0, 30, 2) &&
                       drawn_at(screen, 1, 0, 2) &&
                       drawn_at(screen, 1, 30, 2) &&
                       ctui_test_row_contains(screen, 0, " HOLIDAY") &&
                       ctui_test_row_contains(screen, 0, "4.7 GB") &&
                       !ctui_test_row_contains(screen, 0, "⏏"),
                   "in a look: disc and drive drawn, ⏏ and … chips");
  ctui_screen_free(screen);
  drawn_end();

  char cmd[256];
  CTUI_TEST_ASSERT(ctui_wm_devview_click(&view, 0, 5, 0, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"devices\",\"action\":\"mount\","
                                   "\"id\":\"/block/sr0\"}") == 0,
                   "a click on an unmounted one mounts it");
  CTUI_TEST_ASSERT(ctui_wm_devview_click(&view, 0, 31, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"remove\""),
                   "⏏ removes the drive");
  CTUI_TEST_ASSERT(!ctui_wm_devview_click(&view, 1, 5, 0, cmd, sizeof cmd) &&
                       !ctui_wm_devview_click(&view, 1, 31, 0, cmd, sizeof cmd),
                   "a busy row: nothing");
  CTUI_TEST_ASSERT(!ctui_wm_devview_click(&view, 0, 5, 2, cmd, sizeof cmd),
                   "right click on an unmounted one: nothing");

  devices.volumes[1].busy = NULL;
  devices.show_all = 1;
  load(&devices, &view);
  screen = render(&view, 5, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 3, "nvme") &&
                       ctui_test_row_contains(screen, 3, "⏏") &&
                       ctui_test_row_contains(screen, 4, "Windows") &&
                       !ctui_test_row_contains(screen, 4, "⏏"),
                   "fixed: ⏏ only while mounted");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      ctui_wm_devview_click(&view, 1, 5, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"action\":\"open\",\"id\":\"/block/sdc1\""),
      "a click on a mounted one opens it");
  CTUI_TEST_ASSERT(ctui_wm_devview_click(&view, 1, 5, 2, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"unmount\""),
                   "a right click unmounts it only");
  CTUI_TEST_ASSERT(ctui_wm_devview_click(&view, 3, 31, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"unmount\","
                                   "\"id\":\"/block/nvme1\""),
                   "⏏ on a fixed disk unmounts");
  devices.show_all = 0;

  /* --- one row, nothing --- */
  load(&devices, &view);
  screen = render(&view, 1, 40);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "⏏ HOLIDAY, STICK, 1.5 GB volume"),
      "one row: the names");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&view, 1, 40);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_cells(screen, 0) == 2 &&
                       ctui_test_row_contains(screen, 0, " HOLIDAY, STICK"),
                   "in a look: ⏏ drawn over 2 cells");
  ctui_screen_free(screen);
  drawn_end();

  /* --- plug-in notes --- */
  const char *plugged[4];
  CTUI_TEST_ASSERT(ctui_wm_devices_take_plugged(&devices, plugged, 4) == 0,
                   "what was there at the load: no notes");
  drive = ctui_wm_devices_drive(&devices, "/drives/iso");
  drive->bus = strdup("usb");
  volume(&devices, "/block/sdd2", "/drives/iso", "/dev/sdd2", "EFI", 4000000ULL,
         NULL);
  volume(&devices, "/block/sdd1", "/drives/iso", "/dev/sdd1", "ISO",
         2000000000ULL, "/run/media/me/ISO");
  dev_volume = volume(&devices, "/block/sde1", "/drives/iso2", "/dev/sde1",
                      "LATE", 1000, NULL);
  dev_volume->filesystem = 0;
  drive = ctui_wm_devices_drive(&devices, "/drives/iso2");
  drive->bus = strdup("usb");
  int total = ctui_wm_devices_take_plugged(&devices, plugged, 4);

  CTUI_TEST_ASSERT(total == 1 && strcmp(plugged[0], "/drives/iso") == 0,
                   "plugged in: the drive, once for all its volumes");
  CTUI_TEST_ASSERT(ctui_wm_devices_take_plugged(&devices, plugged, 4) == 0,
                   "... and only once");
  ctui_wm_devices_volume(&devices, "/block/sde1")->filesystem = 1;
  total = ctui_wm_devices_take_plugged(&devices, plugged, 4);
  CTUI_TEST_ASSERT(total == 1 && strcmp(plugged[0], "/drives/iso2") == 0,
                   "a volume counts once it's shown");

  CTUI_WM_DEV_NOTE note;
  CTUI_TEST_ASSERT(ctui_wm_devices_note(&devices, "/drives/iso", &note) == 0 &&
                       strcmp(note.summary, "ISO, EFI") == 0 &&
                       strcmp(note.body, "ISO  2.0 GB\nEFI  4.0 MB") == 0,
                   "the note: names, then one line per volume, by device");
  CTUI_TEST_ASSERT(note.action_count == 3 &&
                       strcmp(note.keys[0], "open:/block/sdd1") == 0 &&
                       strcmp(note.labels[0], "Open ISO") == 0 &&
                       strcmp(note.keys[1], "open:/block/sdd2") == 0 &&
                       strcmp(note.keys[2], "remove:/block/sdd1") == 0 &&
                       strcmp(note.labels[2], "Safely remove") == 0,
                   "... Open per volume, then Safely remove");
  CTUI_TEST_ASSERT(ctui_wm_devices_note(&devices, "/drives/dvd", &note) == 0 &&
                       strcmp(note.summary, "HOLIDAY") == 0 &&
                       note.action_count == 2 &&
                       strcmp(note.labels[0], "Open") == 0,
                   "one volume: just \"Open\"");
  CTUI_TEST_ASSERT(ctui_wm_devices_note(&devices, "/drives/gone", &note) == -1,
                   "a drive with nothing shown: no note");

  ctui_wm_devices_free(&devices);
  load(&devices, &view);
  screen = render(&view, 3, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no devices"),
                   "nothing to list: the empty text");
  ctui_screen_free(screen);

  ctui_wm_devview_clear(&view);
  test_bus();
  return ctui_test_summary();
}
