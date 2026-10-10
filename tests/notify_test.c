/* The notification store (notify.c) without a bus, its JSON as the hub
 * sends it, and the notifications widget (widgets/notelist.c) rendering
 * and hit-testing that JSON; the server on a private bus with the suite as
 * an app (tests/bus_fake.h). A live kitty: the private-bus run on DP-1
 * (see HISTORY.md). */
/* strdup(), mkdtemp(), kill() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "services/notify.h"
#include "widgets/notelist.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"
#include "drawn_fixture.h"

#include <stdlib.h>
#include <string.h>

static int g_changes;
static void count_change(CTUI_WM_NOTIFY *n, void *userdata) {
  (void)n;
  (void)userdata;
  g_changes++;
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

/* the store's JSON, parsed back into a widget model */
static void load(const CTUI_WM_NOTIFY *n, CTUI_WM_NOTELIST *nl) {
  CTUI_BUF b = {0};
  ctui_wm_notify_json(n, &b);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(msg && !strchr(b.s, '\n'),
                   "store JSON parses and is one line");
  ctui_wm_notelist_load(nl, msg);
  ctui_json_free(msg);
  free(b.s);
}

/* --- the server on a private bus, the suite as an app --- */

static char g_signals[1024];

static int on_signal(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)userdata, (void)err;
  unsigned id, reason;
  const char *key;
  size_t len = strlen(g_signals);
  if (sd_bus_message_is_signal(m, NULL, "ActionInvoked") &&
      sd_bus_message_read(m, "us", &id, &key) >= 0) {
    snprintf(g_signals + len, sizeof g_signals - len, "invoked %u %s;", id,
             key);
  } else if (sd_bus_message_read(m, "uu", &id, &reason) >= 0) {
    snprintf(g_signals + len, sizeof g_signals - len, "closed %u %u;", id,
             reason);
  }
  return 0;
}

static int signalled(void *text) { return strstr(g_signals, text) != NULL; }

/* Notify(app, replaces, "", summary, body, actions, hints, -1): the hints
 * are added by fill (NULL: none) */
static unsigned notify(BUS_FAKE *f, unsigned replaces, const char *summary,
                       const char *const *actions,
                       void (*fill)(sd_bus_message *m)) {
  sd_bus_message *m = NULL;
  sd_bus_message_new_method_call(f->client, &m, "org.freedesktop.Notifications",
                                 "/org/freedesktop/Notifications",
                                 "org.freedesktop.Notifications", "Notify");
  sd_bus_message_append(m, "susss", "app", replaces, "dialog-information",
                        summary, "the body");
  sd_bus_message_append_strv(m, (char **)actions);
  sd_bus_message_open_container(m, 'a', "{sv}");
  if (fill) {
    fill(m);
  }
  sd_bus_message_close_container(m);
  sd_bus_message_append(m, "i", -1);
  sd_bus_message *r = bus_fake_call(f, m, 3000);
  unsigned id = 0;
  if (!r || sd_bus_message_read(r, "u", &id) < 0) {
    id = 0;
  }
  sd_bus_message_unref(r);
  return id;
}

static void rich_hints(sd_bus_message *m) {
  static const unsigned char px[16] = {255, 0, 0,   255, 0,   255, 0,   255,
                                       0,   0, 255, 255, 255, 255, 255, 255};
  sd_bus_message_append(m, "{sv}", "urgency", "y", 2);
  sd_bus_message_append(m, "{sv}", "desktop-entry", "s", "org.kde.dolphin");
  sd_bus_message_append(m, "{sv}", "image-path", "s", "/tmp/pic.png");
  sd_bus_message_append(m, "{sv}", "x-kde-origin-name", "s", "skipped");
  sd_bus_message_open_container(m, 'e', "sv");
  sd_bus_message_append(m, "s", "image-data");
  sd_bus_message_open_container(m, 'v', "(iiibiiay)");
  sd_bus_message_open_container(m, 'r', "iiibiiay");
  sd_bus_message_append(m, "iiibii", 2, 2, 8, 1, 8, 4);
  sd_bus_message_append_array(m, 'y', px, sizeof px);
  sd_bus_message_close_container(m);
  sd_bus_message_close_container(m);
  sd_bus_message_close_container(m);
}

static void kde_hints(sd_bus_message *m) {
  /* KNotification's int32 urgency; a resident note */
  sd_bus_message_append(m, "{sv}", "urgency", "i", 0);
  sd_bus_message_append(m, "{sv}", "resident", "b", 1);
}

static void bad_image(sd_bus_message *m) {
  sd_bus_message_open_container(m, 'e', "sv");
  sd_bus_message_append(m, "s", "image-data");
  sd_bus_message_open_container(m, 'v', "(iiibiiay)");
  sd_bus_message_open_container(m, 'r', "iiibiiay");
  sd_bus_message_append(m, "iiibii", 100, 100, 400, 1, 8, 4);
  sd_bus_message_append_array(m, 'y', "short", 5); /* far too few bytes */
  sd_bus_message_close_container(m);
  sd_bus_message_close_container(m);
  sd_bus_message_close_container(m);
}

static void test_bus(void) {
  BUS_FAKE f;
  if (bus_fake_open(&f) != 0 || !bus_fake_client(&f)) {
    bus_fake_close(&f);
    return;
  }
  /* another server (plasmashell) has the name: we queue behind it */
  CTUI_TEST_ASSERT(
      sd_bus_request_name(f.client, "org.freedesktop.Notifications", 0) >= 0,
      "another server first");
  CTUI_WM_NOTIFY n;
  ctui_wm_notify_init(&n);
  CTUI_TEST_ASSERT(ctui_wm_notify_bus(&n, f.bus) == 0, "exported, queued");
  bus_fake_settle(&f, 50);
  sd_bus_release_name(f.client, "org.freedesktop.Notifications");
  bus_fake_settle(&f, 50);
  sd_bus_match_signal(f.client, NULL, NULL, "/org/freedesktop/Notifications",
                      "org.freedesktop.Notifications", NULL, on_signal, NULL);

  const char *actions[] = {"default", "Open", "later", "Later", NULL};
  unsigned id = notify(&f, 0, "Hello", actions, rich_hints);
  const CTUI_WM_NOTE *note = ctui_wm_notify_get(&n, id);
  CTUI_TEST_ASSERT(id && note, "the other one gone: ours to serve (id %u)", id);
  CTUI_TEST_ASSERT(note && note->urgency == 2 && note->action_count == 2 &&
                       strcmp(note->desktop, "org.kde.dolphin") == 0 &&
                       strcmp(note->image, "/tmp/pic.png") == 0 &&
                       note->pixels && note->pixels_w == 2,
                   "its hints: urgency, desktop entry, image path and data");
  unsigned again = notify(&f, id, "Hello again", actions, NULL);
  note = ctui_wm_notify_get(&n, id);
  CTUI_TEST_ASSERT(again == id && note &&
                       strcmp(note->summary, "Hello again") == 0 &&
                       n.count == 1,
                   "replaces_id: updated in place");
  const char *open[] = {"default", "Open", NULL};
  unsigned kde = notify(&f, 0, "KDE", open, kde_hints);
  note = ctui_wm_notify_get(&n, kde);
  CTUI_TEST_ASSERT(note && note->urgency == 0 && note->resident,
                   "an int32 urgency, resident");
  unsigned bad = notify(&f, 0, "Bad image", NULL, bad_image);
  note = ctui_wm_notify_get(&n, bad);
  CTUI_TEST_ASSERT(note && !note->pixels,
                   "image-data shorter than it says: dropped");

  sd_bus_message *r = NULL;
  sd_bus_message *m = NULL;
  sd_bus_message_new_method_call(f.client, &m, "org.freedesktop.Notifications",
                                 "/org/freedesktop/Notifications",
                                 "org.freedesktop.Notifications",
                                 "GetCapabilities");
  r = bus_fake_call(&f, m, 3000);
  char **caps = NULL;
  CTUI_TEST_ASSERT(r && sd_bus_message_read_strv(r, &caps) >= 0 && caps &&
                       strcmp(caps[1], "actions") == 0,
                   "capabilities: actions among them");
  for (char **c = caps; c && *c; c++) {
    free(*c);
  }
  free(caps);
  sd_bus_message_unref(r);
  sd_bus_message_new_method_call(f.client, &m, "org.freedesktop.Notifications",
                                 "/org/freedesktop/Notifications",
                                 "org.freedesktop.Notifications",
                                 "GetServerInformation");
  r = bus_fake_call(&f, m, 3000);
  const char *name = "", *vendor, *version, *spec = "";
  CTUI_TEST_ASSERT(r &&
                       sd_bus_message_read(r, "ssss", &name, &vendor, &version,
                                           &spec) >= 0 &&
                       strcmp(name, "ctui-wm") == 0 && strcmp(spec, "1.2") == 0,
                   "server information");
  sd_bus_message_unref(r);

  char want[64];
  snprintf(want, sizeof want, "invoked %u later;closed %u 2;", id, id);
  CTUI_TEST_ASSERT(ctui_wm_notify_invoke(&n, id, "later") == 0 &&
                       bus_fake_until(&f, signalled, want, 3000),
                   "an action: ActionInvoked, then closed as dismissed (%s)",
                   g_signals);
  g_signals[0] = '\0';
  snprintf(want, sizeof want, "invoked %u default;", kde);
  CTUI_TEST_ASSERT(ctui_wm_notify_invoke(&n, kde, "default") == 0 &&
                       bus_fake_until(&f, signalled, want, 3000) &&
                       ctui_wm_notify_get(&n, kde),
                   "a resident one stays after its action");
  sd_bus_message_new_method_call(f.client, &m, "org.freedesktop.Notifications",
                                 "/org/freedesktop/Notifications",
                                 "org.freedesktop.Notifications",
                                 "CloseNotification");
  sd_bus_message_append(m, "u", kde);
  sd_bus_message_unref(bus_fake_call(&f, m, 3000));
  snprintf(want, sizeof want, "closed %u 3;", kde);
  CTUI_TEST_ASSERT(bus_fake_until(&f, signalled, want, 3000) &&
                       !ctui_wm_notify_get(&n, kde),
                   "CloseNotification: closed by call");
  ctui_wm_notify_free(&n);
  bus_fake_close(&f);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_NOTIFY n;
  ctui_wm_notify_init(&n);
  n.changed = count_change;
  n.timeout_ms = 1000;

  const char *acts[] = {"default", "Open", "later", "Later", NULL};
  CTUI_WM_NOTE_SPEC mail = {.app = "Mail",
                            .summary = "3 new \"messages\"",
                            .body = "line one\nzweite Zeile \xe2\x86\x92 ok",
                            .actions = acts,
                            .urgency = 1,
                            .timeout_ms = -1};
  unsigned a = ctui_wm_notify_add(&n, &mail, 0);
  CTUI_WM_NOTE_SPEC crit = {
      .app = "Battery", .summary = "low", .urgency = 2, .timeout_ms = -1};
  unsigned b = ctui_wm_notify_add(&n, &crit, 0);
  CTUI_TEST_ASSERT(a == 1 && b == 2 && n.count == 2, "ids count up from 1");
  CTUI_TEST_ASSERT(n.notes[0].popup_until == 1000 &&
                       n.notes[1].popup_until == -1,
                   "default timeout from settings, critical pops up for good");
  CTUI_TEST_ASSERT(ctui_wm_notify_next_ms(&n, 400) == 600,
                   "next deadline is the normal one");

  CTUI_WM_NOTE_SPEC upd = mail;
  upd.replaces_id = a;
  upd.summary = "4 new messages";
  CTUI_TEST_ASSERT(ctui_wm_notify_add(&n, &upd, 500) == a && n.count == 2 &&
                       strcmp(n.notes[0].summary, "4 new messages") == 0 &&
                       n.notes[0].popup_until == 1500,
                   "replaces_id updates in place and restarts the popup");

  CTUI_WM_NOTE_SPEC blip = {
      .app = "Vol", .summary = "50%", .transient = 1, .timeout_ms = 200};
  unsigned t = ctui_wm_notify_add(&n, &blip, 500);
  CTUI_TEST_ASSERT(ctui_wm_notify_popups(&n) == 3, "three popped up");
  g_changes = 0;
  CTUI_TEST_ASSERT(ctui_wm_notify_tick(&n, 700) == 1 && n.count == 2 &&
                       g_changes == 1,
                   "a transient note is gone at its timeout");
  CTUI_TEST_ASSERT(ctui_wm_notify_tick(&n, 1500) == 1 && n.count == 2 &&
                       n.notes[0].popup_until == 0 &&
                       ctui_wm_notify_popups(&n) == 1,
                   "a normal one leaves the screen but stays in the history");
  CTUI_TEST_ASSERT(ctui_wm_notify_tick(&n, 99999) == 0 &&
                       ctui_wm_notify_next_ms(&n, 99999) == -1,
                   "critical never times out");
  CTUI_TEST_ASSERT(ctui_wm_notify_close(&n, t, CTUI_WM_CLOSED_BY_CALL) == -1,
                   "closing a vanished id fails");

  CTUI_TEST_ASSERT(ctui_wm_notify_invoke(&n, a, "nope") == -1 && n.count == 2,
                   "unknown action refused");

  /* --- JSON -> the widget, history mode --- */
  CTUI_WM_NOTELIST hist = ctui_wm_notelist_make(0);
  load(&n, &hist);
  CTUI_TEST_ASSERT(hist.count == 2 && hist.notes[0].id == b &&
                       hist.notes[1].id == a,
                   "history has every note, newest first");
  CTUI_TEST_ASSERT(strcmp(hist.notes[1].summary, "4 new messages") == 0 &&
                       strcmp(hist.notes[1].body,
                              "line one\nzweite Zeile \xe2\x86\x92 ok") == 0 &&
                       hist.notes[1].action_count == 2 &&
                       strcmp(hist.notes[1].actions[3], "Later") == 0 &&
                       hist.notes[0].urgency == 2,
                   "strings, newlines, UTF-8 and actions survive the trip");

  int rows = 12, cols = 40;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, &hist, ctui_wm_notelist_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  /* 0 header, 1 rule, 2 "low" (no body, no buttons), 3 rule,
   * 4 "4 new messages", 5-6 body, 7 buttons */
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Notifications (2)") &&
                       ctui_test_row_contains(screen, 0, " clear "),
                   "header with count and clear button");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "low") &&
                       screen->cells[2 * cols].fg == CTUI_COLOR_RED,
                   "critical summary in red");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 4, "4 new messages") &&
                       ctui_test_row_contains(screen, 4, "Mail") &&
                       ctui_test_row_contains(screen, 5, "line one") &&
                       ctui_test_row_contains(screen, 6, "zweite Zeile"),
                   "card: summary + app, body split at the newline");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 7, " Later ") &&
                       !ctui_test_row_contains(screen, 7, "Open"),
                   "buttons for actions, none for \"default\"");

  char cmd[256];
  CTUI_TEST_ASSERT(
      ctui_wm_notelist_click(&hist, 0, cols - 3, 0, cmd, sizeof cmd) &&
          strcmp(cmd, "{\"cmd\":\"clear\"}") == 0,
      "clear button");
  CTUI_TEST_ASSERT(ctui_wm_notelist_click(&hist, 7, 2, 0, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"invoke\",\"id\":1,"
                                   "\"action\":\"later\"}") == 0,
                   "button click invokes its action");
  char tiny[20] = "x";
  ctui_wm_notelist_click(&hist, 7, 2, 0, tiny, sizeof tiny);
  CTUI_TEST_ASSERT(tiny[0] == '\0',
                   "a command that doesn't fit is left out, not cut into "
                   "broken JSON (%s)",
                   tiny);
  CTUI_TEST_ASSERT(ctui_wm_notelist_click(&hist, 5, 20, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"default\""),
                   "card click invokes the default action");
  CTUI_TEST_ASSERT(ctui_wm_notelist_click(&hist, 2, 1, 1, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"dismiss\",\"id\":2}") == 0,
                   "middle click dismisses");
  CTUI_TEST_ASSERT(!ctui_wm_notelist_click(&hist, 2, 1, 0, cmd, sizeof cmd),
                   "history: left on a note without default does nothing");
  CTUI_TEST_ASSERT(!ctui_wm_notelist_click(&hist, 1, 5, 0, cmd, sizeof cmd),
                   "the rule isn't clickable");

  /* in a look: buttons raised under their text, the rules etched */
  drawn_begin();
  ctui_app_render(&app, screen);
  const CTUI_DRAWN_UNDER *u = &hist.under;
  /* clear, rule 1, rule 3, Later */
  CTUI_TEST_ASSERT(
      u->nput == 4 && u->put[0].row == 1 && u->put[0].col == cols - 6 &&
          u->put[1].row == 2 && u->put[1].cols == cols && u->put[3].row == 8 &&
          screen->cells[7 * cols + 1].bg == CTUI_COLOR_DEFAULT &&
          ctui_test_row_contains(screen, 7, " Later ") &&
          !ctui_test_row_contains(screen, 1, "\xe2\x94\x80"),
      "in a look: the buttons raised, the rules etched (%d)", u->nput);
  drawn_end();
  ctui_drawn_under_clear(&hist.under);
  ctui_app_free(&app);
  ctui_screen_free(screen);

  /* --- popup mode --- */
  CTUI_WM_NOTELIST pop = ctui_wm_notelist_make(1);
  load(&n, &pop);
  CTUI_TEST_ASSERT(pop.count == 1 && pop.notes[0].id == b,
                   "popup mode keeps only popped-up notes");
  CTUI_TEST_ASSERT(ctui_wm_notelist_height(&pop, 40) == 1,
                   "popup height: one bare card = one row");
  rows = 1;
  screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET pw =
      ctui_widget_make(0, 0, 0, 0, &pop, ctui_wm_notelist_render, fill_layout);
  CTUI_WIDGET *pwidgets[] = {&pw};
  ctui_app_init(&app, pwidgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_wm_notelist_click(&pop, 0, 0, 0, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"hide\",\"id\":2}") == 0,
                   "popup: left on a note without default just hides it");
  drawn_begin();
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(pop.under.nput == 1 && pop.under.put[0].cols == cols &&
                       screen->cells[0].color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       screen->cells[0].fg_r == 0xff,
                   "a popup card's title row on the accent bar, in "
                   "accent_text");
  drawn_end();
  ctui_drawn_under_clear(&pop.under);
  ctui_app_free(&app);
  ctui_screen_free(screen);

  /* --- invoke / hide / history cap / clear --- */
  CTUI_TEST_ASSERT(ctui_wm_notify_invoke(&n, a, "default") == 0 && n.count == 1,
                   "invoking closes a non-resident note");
  CTUI_WM_NOTE_SPEC res = {.app = "Player",
                           .summary = "Now playing",
                           .actions = acts,
                           .resident = 1,
                           .timeout_ms = 0};
  unsigned r = ctui_wm_notify_add(&n, &res, 0);
  CTUI_TEST_ASSERT(ctui_wm_notify_invoke(&n, r, "later") == 0 && n.count == 2 &&
                       n.notes[1].popup_until == 0,
                   "a resident note survives its action, off screen");
  CTUI_TEST_ASSERT(ctui_wm_notify_hide(&n, b) == 0 && n.count == 2 &&
                       ctui_wm_notify_popups(&n) == 0,
                   "hide keeps the note");

  n.history = 2;
  CTUI_WM_NOTE_SPEC more = {.app = "x", .summary = "third"};
  ctui_wm_notify_add(&n, &more, 0);
  CTUI_TEST_ASSERT(n.count == 2 && n.notes[0].id == r,
                   "past the history cap the oldest off-screen note goes");
  /* M7: a client looping Notify(expire_timeout=0) */
  CTUI_WM_NOTE_SPEC sticky = {
      .app = "spam", .summary = "again", .timeout_ms = 0};
  unsigned last = 0;
  for (int i = 0; i < 100; i++) {
    last = ctui_wm_notify_add(&n, &sticky, 0);
  }
  CTUI_TEST_ASSERT(n.count <= n.history + CTUI_WM_NOTIFY_MAX_SHOWN &&
                       ctui_wm_notify_popups(&n) == CTUI_WM_NOTIFY_MAX_SHOWN &&
                       ctui_wm_notify_get(&n, last)->popup_until != 0,
                   "notes that never time out: the store stays bounded "
                   "(%d), the newest on screen",
                   n.count);
  g_changes = 0;
  ctui_wm_notify_clear(&n);
  CTUI_TEST_ASSERT(n.count == 0 && g_changes == 1, "clear empties, one update");

  ctui_wm_notelist_clear(&hist);
  ctui_wm_notelist_clear(&pop);

  /* --- icons: what a note's icon is made from --- */
  unsigned char big[128 * 64 * 3];
  for (int i = 0; i < 128 * 64; i++) {
    big[i * 3] = 200, big[i * 3 + 1] = 100, big[i * 3 + 2] = 0;
  }
  CTUI_WM_NOTE_SPEC pic = {.app = "Shot",
                           .summary = "saved",
                           .icon = "file:///tmp/a.png",
                           .image = "file:///tmp/b.png",
                           .desktop = "org.kde.spectacle",
                           .data = big,
                           .data_w = 128,
                           .data_h = 64,
                           .data_stride = 128 * 3,
                           .data_channels = 3};
  ctui_wm_notify_add(&n, &pic, 0);
  CTUI_WM_NOTE *pn = &n.notes[n.count - 1];
  CTUI_TEST_ASSERT(strcmp(pn->icon, "/tmp/a.png") == 0 &&
                       strcmp(pn->image, "/tmp/b.png") == 0 &&
                       strcmp(pn->desktop, "org.kde.spectacle") == 0,
                   "file:// URIs become paths, the desktop entry is kept");
  CTUI_TEST_ASSERT(pn->pixels && pn->pixels_w == 64 && pn->pixels_h == 32 &&
                       pn->pixels[0] == 200 && pn->pixels[1] == 100 &&
                       pn->pixels[3] == 255,
                   "image-data scaled to 64 px, aspect kept, RGB made RGBA");
  CTUI_BUF jb = {0};
  ctui_wm_notify_json(&n, &jb);
  CTUI_TEST_ASSERT(!strstr(jb.s, "icon_path"), "no icon_path until resolved");
  free(jb.s);
  pn->icon_path = strdup("/cache/x.png");
  jb = (CTUI_BUF){0};
  ctui_wm_notify_json(&n, &jb);
  CTUI_TEST_ASSERT(strstr(jb.s, "\"icon_path\":\"/cache/x.png\""),
                   "then it goes out with the note");
  free(jb.s);
  CTUI_WM_NOTELIST il = ctui_wm_notelist_make(0);
  load(&n, &il);
  CTUI_TEST_ASSERT(il.count == 1 &&
                       strcmp(il.notes[0].icon, "/cache/x.png") == 0,
                   "and the widget reads it");
  ctui_wm_notelist_clear(&il);

  /* half-transparent pixels don't darken the average */
  unsigned char edge[2 * 1 * 4] = {255, 0, 0, 255, 0, 0, 0, 0};
  int ow, oh;
  unsigned char *one = ctui_wm_notify_scale_rgba(edge, 2, 1, 8, 4, 1, &ow, &oh);
  CTUI_TEST_ASSERT(one && ow == 1 && oh == 1 && one[0] == 255 && one[3] == 127,
                   "scaling weighs colour by alpha (%d %d)", one ? one[0] : -1,
                   one ? one[3] : -1);
  free(one);
  CTUI_TEST_ASSERT(!ctui_wm_notify_scale_rgba(edge, 2, 1, 4, 4, 8, &ow, &oh),
                   "a stride shorter than a row is refused");

  ctui_wm_notify_free(&n);
  test_bus();
  return ctui_test_summary();
}
