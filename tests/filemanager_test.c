/* filemanager.c: the URIs FileManager1 callers send, as paths; its
 * methods called on a private bus (tests/bus_fake.h). (End to end with
 * ctui-files: HISTORY.md, session 59.) */
/* mkdtemp(), kill() are POSIX, not C11 */
#define _DEFAULT_SOURCE
#include "services/filemanager.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"

#include <stdlib.h>
#include <string.h>

static int is(const char *uri, const char *want) {
  char *got = ctui_wm_uri_path(uri);
  int ok = want ? got && !strcmp(got, want) : !got;

  free(got);
  return ok;
}

/* a browser's "show in folder" on a private bus */
static char g_shown[1024];

static void bus_show(CTUI_WM_FILEMANAGER *filemanager, const char *path,
                     int select, void *userdata) {
  (void)filemanager, (void)userdata;
  size_t len = strlen(g_shown);

  snprintf(g_shown + len, sizeof g_shown - len, "%s%s ", select ? "+" : "",
           path);
}

static int show(BUS_FAKE *fake, const char *member, const char *const *uris) {
  sd_bus_message *msg = NULL;
  sd_bus_message_new_method_call(fake->client, &msg, CTUI_WM_FILEMANAGER_NAME,
                                 CTUI_WM_FILEMANAGER_PATH,
                                 "org.freedesktop.FileManager1", member);
  sd_bus_message_append_strv(msg, (char **)uris);
  sd_bus_message_append(msg, "s", "startup-id");
  g_shown[0] = '\0';
  sd_bus_message *reply = bus_fake_call(fake, msg, 3000);
  int ok = reply && !sd_bus_message_is_method_error(reply, NULL);

  sd_bus_message_unref(reply);
  return ok;
}

static void test_bus(void) {
  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0 || !bus_fake_client(&fake)) {
    bus_fake_close(&fake);
    return;
  }

  CTUI_WM_FILEMANAGER filemanager = {.show = bus_show};
  CTUI_TEST_ASSERT(ctui_wm_filemanager_bus(&filemanager, fake.bus) == 0,
                   "exported");
  bus_fake_settle(&fake, 50);
  const char *folders[] = {"file:///home/me/a%20b", "/tmp", NULL};
  CTUI_TEST_ASSERT(show(&fake, "ShowFolders", folders) &&
                       strcmp(g_shown, "/home/me/a b /tmp ") == 0,
                   "ShowFolders: each folder opened (%s)", g_shown);
  const char *items[] = {"file:///home/me/x.txt", "https://example.com/y",
                         NULL};
  CTUI_TEST_ASSERT(show(&fake, "ShowItems", items) &&
                       strcmp(g_shown, "+/home/me/x.txt ") == 0,
                   "ShowItems: selected in its folder, a web URI skipped (%s)",
                   g_shown);
  const char *props[] = {"file:///etc/hosts", NULL};
  CTUI_TEST_ASSERT(show(&fake, "ShowItemProperties", props) &&
                       strcmp(g_shown, "+/etc/hosts ") == 0,
                   "ShowItemProperties: the item, selected");
  const char *many[] = {"/1", "/2", "/3", "/4", "/5",
                        "/6", "/7", "/8", "/9", NULL};

  show(&fake, "ShowFolders", many);
  CTUI_TEST_ASSERT(strstr(g_shown, "/8 ") && !strstr(g_shown, "/9"),
                   "at most %d a call", CTUI_WM_FILEMANAGER_MAX);
  ctui_wm_filemanager_free(&filemanager);
  bus_fake_close(&fake);
}

int main(void) {
  ctui_log_init(E_ALL);
  CTUI_TEST_ASSERT(
      is("file:///home/me/obs%20recs/a.mkv", "/home/me/obs recs/a.mkv"),
      "a file URI, %%20 decoded");
  CTUI_TEST_ASSERT(is("file://localhost/etc/hosts", "/etc/hosts"),
                   "localhost is local");
  CTUI_TEST_ASSERT(is("file:///tmp/%C3%BC", "/tmp/\xc3\xbc"), "UTF-8 bytes");
  CTUI_TEST_ASSERT(is("/plain/path", "/plain/path"), "a plain path");
  CTUI_TEST_ASSERT(is("file:///a/b?x=1#frag", "/a/b"), "no query or fragment");
  CTUI_TEST_ASSERT(is("file:///a%2", "/a%2"), "a cut escape stays as is");
  CTUI_TEST_ASSERT(is("file://host/x", NULL) && is("sftp:///x", NULL) &&
                       is("file:///a%00b", NULL),
                   "remote hosts, other schemes, %%00: none");
  char *path = ctui_wm_uri_from_path("/home/me/obs recs/ü#1.txt");

  CTUI_TEST_ASSERT(!strcmp(path, "file:///home/me/obs%20recs/%C3%BC%231.txt"),
                   "a path as a URI: %s", path);
  CTUI_TEST_ASSERT(is(path, "/home/me/obs recs/ü#1.txt"), "and back");
  free(path);
  test_bus();

  return ctui_test_summary();
}
