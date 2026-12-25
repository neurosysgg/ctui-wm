/* The file chooser portal's backend (chooser.c) on a private bus
 * (tests/bus_fake.h), the suite playing xdg-desktop-portal: OpenFile's,
 * SaveFile's and SaveFiles' options as a request, the answers as URIs, a
 * cancel, the portal closing a request, a chooser that can't start. */
/* mkdtemp(), kill() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "services/chooser.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"

#include <stdlib.h>
#include <string.h>

#define IFACE "org.freedesktop.impl.portal.FileChooser"
#define HANDLE "/org/freedesktop/portal/desktop/request/1_1/t"

static CTUI_WM_CHOOSER_REQ *g_last;
static int g_starts, g_closes, g_refuse;

static int on_start(CTUI_WM_CHOOSER *ch, CTUI_WM_CHOOSER_REQ *req,
                    void *userdata) {
  (void)ch, (void)userdata;
  g_starts++;
  g_last = req;

  return g_refuse ? -1 : 0;
}

static void on_close(CTUI_WM_CHOOSER *ch, CTUI_WM_CHOOSER_REQ *req,
                     void *userdata) {
  (void)ch, (void)req, (void)userdata;
  g_closes++;
}

static int started(void *arg) { return g_starts == *(int *)arg; }

/* a call of member with the portal's leading arguments; the options are
 * the caller's to append, then close with ctui_close_opts() */
static sd_bus_message *portal_call(BUS_FAKE *fake, const char *member,
                                   const char *handle, const char *title) {
  sd_bus_message *msg = NULL;
  sd_bus_message_new_method_call(fake->client, &msg, CTUI_WM_CHOOSER_NAME,
                                 CTUI_WM_CHOOSER_PATH, IFACE, member);
  sd_bus_message_append(msg, "osss", handle, "org.example.App", "", title);
  sd_bus_message_open_container(msg, 'a', "{sv}");

  return msg;
}

static sd_bus_message *close_opts(sd_bus_message *msg) {
  sd_bus_message_close_container(msg);
  return msg;
}

/* a path as the portal sends it: "ay", NUL-terminated */
static void opt_bytes(sd_bus_message *msg, const char *key, const char *path) {
  sd_bus_message_open_container(msg, 'e', "sv");
  sd_bus_message_append(msg, "s", key);
  sd_bus_message_open_container(msg, 'v', "ay");
  sd_bus_message_append_array(msg, 'y', path, strlen(path) + 1);
  sd_bus_message_close_container(msg);
  sd_bus_message_close_container(msg);
}

/* the reply's response and its uris, joined by ' ' */
static unsigned read_reply(sd_bus_message *reply, char *uris, size_t cap) {
  unsigned response = 99;
  uris[0] = '\0';

  if (!reply || sd_bus_message_is_method_error(reply, NULL) ||
      sd_bus_message_read(reply, "u", &response) < 0 ||
      sd_bus_message_enter_container(reply, 'a', "{sv}") < 0) {
    return response;
  }

  while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
    const char *key;
    sd_bus_message_read(reply, "s", &key);

    if (strcmp(key, "uris") == 0) {
      sd_bus_message_enter_container(reply, 'v', "as");
      sd_bus_message_enter_container(reply, 'a', "s");
      const char *uri;

      while (sd_bus_message_read(reply, "s", &uri) > 0) {
        size_t len = strlen(uris);
        snprintf(uris + len, cap - len, "%s%s", len ? " " : "", uri);
      }

      sd_bus_message_exit_container(reply);
      sd_bus_message_exit_container(reply);
    }

    else {
      sd_bus_message_skip(reply, "v");
    }

    sd_bus_message_exit_container(reply);
  }

  return response;
}

int main(void) {
  ctui_log_init(E_ALL);
  BUS_FAKE fake;

  if (bus_fake_open(&fake) != 0 || !bus_fake_client(&fake)) {
    bus_fake_close(&fake);
    return ctui_test_summary();
  }

  CTUI_WM_CHOOSER ch = {.start = on_start, .close = on_close};
  CTUI_TEST_ASSERT(ctui_wm_chooser_bus(&ch, fake.bus) == 0, "exported");
  bus_fake_settle(&fake, 50);
  char uris[1024];
  int want = 1;

  /* OpenFile: its options read, two files picked */
  sd_bus_message *msg = portal_call(&fake, "OpenFile", HANDLE "1", "Pick some");
  sd_bus_message_append(msg, "{sv}", "multiple", "b", 1);
  sd_bus_message_append(msg, "{sv}", "accept_label", "s", "_Use");
  opt_bytes(msg, "current_folder", "/tmp/start");
  sd_bus_message_open_container(msg, 'e', "sv");
  sd_bus_message_append(msg, "s", "filters");
  sd_bus_message_open_container(msg, 'v', "a(sa(us))");
  sd_bus_message_append(msg, "a(sa(us))", 2, "Images", 2, 0, "*.png", 1,
                        "image/jpeg", "Text\tfiles", 1, 0, "*.t\txt");
  sd_bus_message_close_container(msg);
  sd_bus_message_close_container(msg);
  sd_bus_message_open_container(msg, 'e', "sv");
  sd_bus_message_append(msg, "s", "current_filter");
  sd_bus_message_open_container(msg, 'v', "(sa(us))");
  sd_bus_message_append(msg, "(sa(us))", "Images", 1, 0, "*.png");
  sd_bus_message_close_container(msg);
  sd_bus_message_close_container(msg);
  sd_bus_message_append(msg, "{sv}", "choices", "i", 7); /* not ours: skipped */
  sd_bus_message *reply;
  sd_bus_slot *call = bus_fake_send(&fake, close_opts(msg), &reply);

  CTUI_TEST_ASSERT(bus_fake_until(&fake, started, &want, 3000) && g_last &&
                       g_last->kind == CTUI_WM_CHOOSER_OPEN,
                   "OpenFile: a request handed over");
  if (!g_last) {
    bus_fake_close(&fake);
    return ctui_test_summary();
  }

  CTUI_TEST_ASSERT(g_last->multiple && !g_last->directory &&
                       strcmp(g_last->title, "Pick some") == 0 &&
                       strcmp(g_last->app_id, "org.example.App") == 0 &&
                       strcmp(g_last->accept, "_Use") == 0 &&
                       strcmp(g_last->folder, "/tmp/start") == 0,
                   "its options: multiple, title, app, accept label, folder");
  CTUI_TEST_ASSERT(
      g_last->nfilters == 2 &&
          strcmp(g_last->filters[0], "Images\tglob:*.png\tmime:image/jpeg") ==
              0 &&
          strcmp(g_last->filters[1], "Text files\tglob:*.t xt") == 0 &&
          g_last->current_filter == 0,
      "the filters, tabs blanked; the current one found (%s | %s)",
      g_last->nfilters > 0 ? g_last->filters[0] : "",
      g_last->nfilters > 1 ? g_last->filters[1] : "");
  const char *picked[] = {"/tmp/a b.png", "/tmp/c%.png"};

  ctui_wm_chooser_answer(&ch, g_last->id, picked, 2);
  bus_fake_until(&fake, bus_fake_replied, &reply, 3000);
  CTUI_TEST_ASSERT(read_reply(reply, uris, sizeof uris) == 0 &&
                       strcmp(uris, "file:///tmp/a%20b.png "
                                    "file:///tmp/c%25.png") == 0 &&
                       ch.count == 0,
                   "answered: their URIs, escaped (%s)", uris);
  sd_bus_message_unref(reply);
  sd_bus_slot_unref(call);

  /* SaveFile: a suggested name, then cancelled */
  msg = portal_call(&fake, "SaveFile", HANDLE "2", "Save as");
  sd_bus_message_append(msg, "{sv}", "current_name", "s", "report.pdf");
  opt_bytes(msg, "current_file", "/home/u/old.pdf");
  call = bus_fake_send(&fake, close_opts(msg), &reply);
  want = 2;
  CTUI_TEST_ASSERT(bus_fake_until(&fake, started, &want, 3000) &&
                       g_last->kind == CTUI_WM_CHOOSER_SAVE &&
                       strcmp(g_last->name, "report.pdf") == 0 &&
                       strcmp(g_last->file, "/home/u/old.pdf") == 0,
                   "SaveFile: its name and file");
  ctui_wm_chooser_answer(&ch, g_last->id, NULL, 0);
  bus_fake_until(&fake, bus_fake_replied, &reply, 3000);
  CTUI_TEST_ASSERT(read_reply(reply, uris, sizeof uris) ==
                           CTUI_WM_CHOOSER_CANCELLED &&
                       !uris[0],
                   "nothing picked: cancelled");
  sd_bus_message_unref(reply);
  sd_bus_slot_unref(call);

  /* SaveFiles: the names go into the folder picked */
  msg = portal_call(&fake, "SaveFiles", HANDLE "3", "Save all");
  sd_bus_message_open_container(msg, 'e', "sv");
  sd_bus_message_append(msg, "s", "files");
  sd_bus_message_open_container(msg, 'v', "aay");
  sd_bus_message_open_container(msg, 'a', "ay");
  sd_bus_message_append_array(msg, 'y', "/x/one.txt", 11);
  sd_bus_message_append_array(msg, 'y', "two.txt", 8);
  sd_bus_message_close_container(msg);
  sd_bus_message_close_container(msg);
  sd_bus_message_close_container(msg);
  call = bus_fake_send(&fake, close_opts(msg), &reply);
  want = 3;
  CTUI_TEST_ASSERT(bus_fake_until(&fake, started, &want, 3000) &&
                       g_last->kind == CTUI_WM_CHOOSER_SAVE_FILES &&
                       g_last->nfiles == 2 &&
                       strcmp(g_last->files[0], "one.txt") == 0,
                   "SaveFiles: the names, without their folders");
  const char *folder[] = {"/home/u/out"};

  ctui_wm_chooser_answer(&ch, g_last->id, folder, 1);
  bus_fake_until(&fake, bus_fake_replied, &reply, 3000);
  CTUI_TEST_ASSERT(read_reply(reply, uris, sizeof uris) == 0 &&
                       strcmp(uris, "file:///home/u/out/one.txt "
                                    "file:///home/u/out/two.txt") == 0,
                   "answered: each in the folder (%s)", uris);
  sd_bus_message_unref(reply);
  sd_bus_slot_unref(call);

  /* the portal closes a request (the app went away) */
  msg = portal_call(&fake, "OpenFile", HANDLE "4", "Gone soon");
  call = bus_fake_send(&fake, close_opts(msg), &reply);
  want = 4;
  bus_fake_until(&fake, started, &want, 3000);
  sd_bus_message *close = NULL;
  sd_bus_message_new_method_call(
      fake.client, &close, CTUI_WM_CHOOSER_NAME, HANDLE "4",
      "org.freedesktop.impl.portal.Request", "Close");
  sd_bus_message *closed = bus_fake_call(&fake, close, 3000);

  CTUI_TEST_ASSERT(closed && !sd_bus_message_is_method_error(closed, NULL) &&
                       g_closes == 1 && ch.count == 1,
                   "Request.Close: the chooser told, the request kept");
  sd_bus_message_unref(closed);
  ctui_wm_chooser_reap(&ch);
  bus_fake_until(&fake, bus_fake_replied, &reply, 3000);
  CTUI_TEST_ASSERT(read_reply(reply, uris, sizeof uris) ==
                           CTUI_WM_CHOOSER_ENDED &&
                       ch.count == 0,
                   "reaped: ended");
  sd_bus_message_unref(reply);
  sd_bus_slot_unref(call);

  /* a chooser that can't start: ended at once */
  g_refuse = 1;
  msg = portal_call(&fake, "OpenFile", HANDLE "5", "No");
  reply = bus_fake_call(&fake, close_opts(msg), 3000);
  CTUI_TEST_ASSERT(read_reply(reply, uris, sizeof uris) ==
                           CTUI_WM_CHOOSER_ENDED &&
                       ch.count == 0,
                   "start refused: ended");
  sd_bus_message_unref(reply);
  g_refuse = 0;

  /* an option of the wrong type: skipped like an unknown one */
  sd_bus_message_new_method_call(fake.client, &msg, CTUI_WM_CHOOSER_NAME,
                                 CTUI_WM_CHOOSER_PATH, IFACE, "OpenFile");
  sd_bus_message_append(msg, "osss", HANDLE "6", "x", "", "t");
  sd_bus_message_append(msg, "a{sv}", 1, "multiple", "s", "yes");
  call = bus_fake_send(&fake, msg, &reply);
  want = 6;
  CTUI_TEST_ASSERT(bus_fake_until(&fake, started, &want, 3000) &&
                       !g_last->multiple,
                   "a mistyped option: ignored");
  ctui_wm_chooser_cancel(&ch, g_last->id, CTUI_WM_CHOOSER_ENDED);
  bus_fake_until(&fake, bus_fake_replied, &reply, 3000);
  sd_bus_message_unref(reply);
  sd_bus_slot_unref(call);

  /* the supervisor stopping: what's open ends */
  msg = portal_call(&fake, "OpenFile", HANDLE "7", "Pending");
  call = bus_fake_send(&fake, close_opts(msg), &reply);
  want = 7;
  bus_fake_until(&fake, started, &want, 3000);
  ctui_wm_chooser_free(&ch);
  bus_fake_until(&fake, bus_fake_replied, &reply, 3000);
  CTUI_TEST_ASSERT(read_reply(reply, uris, sizeof uris) ==
                       CTUI_WM_CHOOSER_ENDED,
                   "freed: a pending request ended");
  sd_bus_message_unref(reply);
  sd_bus_slot_unref(call);

  bus_fake_close(&fake);
  return ctui_test_summary();
}
