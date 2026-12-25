/* The agents' prompts (prompt.c): the queue, answers and cancels, the
 * JSON the popup gets (never a secret); NM's secret agent (nmagent.c):
 * what it asks for which connection, and the answers it refuses; bluez's
 * pairing agent (btagent.c): its prompts, checks and service names;
 * polkit's agent (pkagent.c): the helper's lines, who to authenticate as,
 * its prompt, and the whole of it against tools/polkit_fake.py on a
 * private bus (tests/bus_fake.h); the prompt popup (widgets/promptview.c):
 * loading, typing, answering, wiping, its layout; and "agents" in the config.
 */
/* mkstemp(), mkdtemp(), kill() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "agents/btagent.h"
#include "agents/nmagent.h"
#include "agents/pkagent.h"
#include "agents/prompt.h"
#include "base/config.h"
#include "widgets/promptview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* --- the queue --- */

static struct {
  int calls, changes;
  unsigned id;
  int cancelled;
  char values[4][64];
  int remove; /* the callback removes the prompt */
} g_seen;

static void on_done(CTUI_WM_PROMPTS *prompts, unsigned id,
                    const char *const *values, void *userdata) {
  (void)userdata;
  g_seen.calls++;
  g_seen.id = id;
  g_seen.cancelled = values == NULL;
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);

  for (int i = 0; values && prompt && i < prompt->field_count; i++) {
    snprintf(g_seen.values[i], sizeof g_seen.values[i], "%s", values[i]);
  }

  if (g_seen.remove) {
    ctui_wm_prompts_remove(prompts, id);
  }
}

static void on_changed(CTUI_WM_PROMPTS *prompts, void *userdata) {
  (void)prompts;
  (void)userdata;
  g_seen.changes++;
}

static CTUI_JSON *prompts_json(const CTUI_WM_PROMPTS *prompts) {
  CTUI_BUF buf = {0};
  ctui_wm_prompts_json(prompts, &buf);
  char err[128] = "";
  CTUI_JSON *value = ctui_json_parse(buf.s, err, sizeof err);

  free(buf.s);
  return value;
}

static void test_queue(void) {
  CTUI_WM_PROMPTS prompts;
  ctui_wm_prompts_init(&prompts);
  prompts.changed = on_changed;
  memset(&g_seen, 0, sizeof g_seen);

  CTUI_JSON *value = prompts_json(&prompts);
  CTUI_TEST_ASSERT(value &&
                       ctui_json_get(value, "prompt")->type == CTUI_JSON_NULL,
                   "nothing queued: \"prompt\": null");
  ctui_json_free(value);

  unsigned a = ctui_wm_prompts_add(&prompts, "Wi-Fi password", "Needs one.",
                                   "Connect", on_done, NULL);
  ctui_wm_prompts_field(&prompts, a, "Identity", "me", 0);
  ctui_wm_prompts_field(&prompts, a, "Password", "leaked?", 1);
  unsigned b = ctui_wm_prompts_add(&prompts, "Second", "", NULL, on_done, NULL);

  CTUI_TEST_ASSERT(a && b && a != b && prompts.count == 2 &&
                       g_seen.changes == 4,
                   "prompts queue, each change announced");

  value = prompts_json(&prompts);
  const CTUI_JSON *prompt_json = ctui_json_get(value, "prompt");
  const CTUI_JSON *fields = ctui_json_get(prompt_json, "fields");

  CTUI_TEST_ASSERT(
      ctui_json_uint(ctui_json_get(prompt_json, "id"), 0) == a &&
          strcmp(ctui_json_str(ctui_json_get(prompt_json, "accept"), ""),
                 "Connect") == 0 &&
          ctui_json_num(ctui_json_get(value, "queued"), 0) == 2 && fields &&
          fields->count == 2,
      "the oldest is the one shown, with its fields");
  CTUI_TEST_ASSERT(
      fields && fields->count == 2 &&
          strcmp(ctui_json_str(ctui_json_get(&fields->items[0], "value"), ""),
                 "me") == 0 &&
          strcmp(ctui_json_str(ctui_json_get(&fields->items[1], "value"), "x"),
                 "") == 0 &&
          ctui_json_bool(ctui_json_get(&fields->items[1], "secret"), 0),
      "a plain field's value goes out, a secret one's never");
  ctui_json_free(value);

  const char *vals[] = {"me", "hunter22"};
  CTUI_TEST_ASSERT(!ctui_wm_prompts_answer(&prompts, a, 1, vals, 2) &&
                       !ctui_wm_prompts_answer(&prompts, a, 0, vals, 1) &&
                       g_seen.calls == 0,
                   "an answer for another round or with the wrong count is "
                   "ignored");
  ctui_wm_prompts_set_busy(&prompts, a, 1);
  CTUI_TEST_ASSERT(!ctui_wm_prompts_answer(&prompts, a, 0, vals, 2),
                   "a busy prompt takes no answer");
  ctui_wm_prompts_set_busy(&prompts, a, 0);
  CTUI_TEST_ASSERT(
      ctui_wm_prompts_answer(&prompts, a, 0, vals, 2) && g_seen.calls == 1 &&
          g_seen.id == a && !g_seen.cancelled &&
          strcmp(g_seen.values[1], "hunter22") == 0 && prompts.count == 2,
      "an answer reaches done; the prompt stays until its owner "
      "removes it");

  ctui_wm_prompts_set_error(&prompts, a, "Wrong.");
  ctui_wm_prompts_new_round(&prompts, a);
  value = prompts_json(&prompts);
  prompt_json = ctui_json_get(value, "prompt");
  CTUI_TEST_ASSERT(
      ctui_json_num(ctui_json_get(prompt_json, "round"), 0) == 1 &&
          strcmp(ctui_json_str(ctui_json_get(prompt_json, "error"), ""),
                 "Wrong.") == 0,
      "an error and a new round go out");
  ctui_json_free(value);

  g_seen.remove = 1;
  CTUI_TEST_ASSERT(ctui_wm_prompts_cancel(&prompts, a) && g_seen.cancelled &&
                       prompts.count == 1 && prompts.items[0].id == b,
                   "a cancel reaches done too; removed, the next is shown");
  ctui_wm_prompts_remove(&prompts, b);
  CTUI_TEST_ASSERT(prompts.count == 0 && g_seen.calls == 2,
                   "remove drops a prompt without calling done");
  ctui_wm_prompts_free(&prompts);
}

/* --- NM's secret agent --- */

static void test_nm_plan(void) {
  CTUI_WM_NMAGENT_ASK ask;
  CTUI_WM_NMAGENT_CONN wpa = {.id = "Home",
                              .type = "802-11-wireless",
                              .ssid = "HomeNet",
                              .key_mgmt = "wpa-psk"};
  int count = ctui_wm_nmagent_plan(&wpa, "802-11-wireless-security",
                                   CTUI_WM_NMAGENT_ALLOW_INTERACTION, &ask);

  CTUI_TEST_ASSERT(count == 1 && strcmp(ask.keys[0], "psk") == 0 &&
                       strstr(ask.text, "\"HomeNet\"") && !ask.error[0],
                   "WPA-PSK: asks for psk, naming the SSID");
  CTUI_TEST_ASSERT(
      ctui_wm_nmagent_plan(&wpa, "802-11-wireless-security", 0, &ask) == 0,
      "without ALLOW_INTERACTION there's nothing to ask");
  count = ctui_wm_nmagent_plan(
      &wpa, "802-11-wireless-security",
      CTUI_WM_NMAGENT_ALLOW_INTERACTION | CTUI_WM_NMAGENT_REQUEST_NEW, &ask);
  CTUI_TEST_ASSERT(count == 1 && ask.error[0],
                   "REQUEST_NEW: the saved password didn't work");

  CTUI_WM_NMAGENT_CONN wep = wpa;
  wep.key_mgmt = "none";
  count = ctui_wm_nmagent_plan(&wep, "802-11-wireless-security",
                               CTUI_WM_NMAGENT_ALLOW_INTERACTION, &ask);
  CTUI_TEST_ASSERT(count == 1 && strcmp(ask.keys[0], "wep-key0") == 0,
                   "WEP: asks for wep-key0");

  CTUI_WM_NMAGENT_CONN eap = wpa;
  eap.key_mgmt = "wpa-eap";
  eap.eap = "peap";
  CTUI_TEST_ASSERT(ctui_wm_nmagent_plan(&eap, "802-11-wireless-security",
                                        CTUI_WM_NMAGENT_ALLOW_INTERACTION,
                                        &ask) == 0,
                   "WPA-EAP: nothing in the security setting");
  count = ctui_wm_nmagent_plan(&eap, "802-1x",
                               CTUI_WM_NMAGENT_ALLOW_INTERACTION, &ask);
  CTUI_TEST_ASSERT(count == 1 && strcmp(ask.keys[0], "password") == 0 &&
                       strstr(ask.title, "Wi-Fi"),
                   "... but the 802-1x password");
  eap.eap = "tls";
  count = ctui_wm_nmagent_plan(&eap, "802-1x",
                               CTUI_WM_NMAGENT_ALLOW_INTERACTION, &ask);
  CTUI_TEST_ASSERT(count == 1 &&
                       strcmp(ask.keys[0], "private-key-password") == 0,
                   "EAP-TLS: the private key's password");

  CTUI_WM_NMAGENT_CONN vpn = {.id = "Work", .type = "vpn"};
  CTUI_TEST_ASSERT(ctui_wm_nmagent_plan(&vpn, "vpn",
                                        CTUI_WM_NMAGENT_ALLOW_INTERACTION,
                                        &ask) == 0,
                   "VPN secrets are the plugin's: not asked");
  CTUI_WM_NMAGENT_CONN dsl = {.id = "Line", .type = "pppoe"};

  count = ctui_wm_nmagent_plan(&dsl, "pppoe", CTUI_WM_NMAGENT_ALLOW_INTERACTION,
                               &ask);
  CTUI_TEST_ASSERT(count == 1 && strstr(ask.text, "\"Line\""),
                   "PPPoE: a password, naming the connection");

  CTUI_TEST_ASSERT(ctui_wm_nmagent_check(&wpa, "psk", "short") &&
                       ctui_wm_nmagent_check(&wpa, "psk", "") &&
                       !ctui_wm_nmagent_check(&wpa, "psk", "long enough"),
                   "a WPA password needs 8 characters");
  CTUI_WM_NMAGENT_CONN sae = wpa;

  sae.key_mgmt = "sae";
  CTUI_TEST_ASSERT(!ctui_wm_nmagent_check(&sae, "psk", "short"),
                   "... a WPA3 (SAE) one doesn't");
}

static void test_untrusted(void) {
  char out[16];
  CTUI_TEST_ASSERT(strcmp(ctui_wm_prompt_untrusted("a\nb\tc\x7f"
                                                   "d",
                                                   64, out, sizeof out),
                          "a b c d") == 0,
                   "untrusted: C0 and DEL become spaces");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_prompt_untrusted("a\xc2\x85"
                                                   "b",
                                                   64, out, sizeof out),
                          "a b") == 0,
                   "untrusted: so does a C1 control (NEL)");
  CTUI_TEST_ASSERT(
      strcmp(ctui_wm_prompt_untrusted("abcdefgh", 4, out, sizeof out),
             "abcd\xe2\x80\xa6") == 0 &&
          strcmp(ctui_wm_prompt_untrusted("abcd", 4, out, sizeof out),
                 "abcd") == 0,
      "untrusted: cut past max, with an ellipsis; exactly max "
      "is left alone");
  CTUI_TEST_ASSERT(
      strcmp(ctui_wm_prompt_untrusted("ab\xc3\xa9z", 3, out, sizeof out),
             "ab\xe2\x80\xa6") == 0,
      "untrusted: never half a character");
  CTUI_TEST_ASSERT(
      strcmp(ctui_wm_prompt_untrusted(NULL, 4, out, sizeof out), "") == 0 &&
          strlen(ctui_wm_prompt_untrusted("0123456789abcdefgh", 99, out,
                                          sizeof out)) < sizeof out,
      "untrusted: NULL is empty, and cap bounds max");
}

/* --- bluez's pairing agent --- */

static void test_bt_plan(void) {
  CTUI_WM_BTAGENT_ASK ask;
  ctui_wm_btagent_plan(CTUI_WM_BT_CONFIRM, "Speaker", NULL, 4213, 0, NULL,
                       &ask);
  CTUI_TEST_ASSERT(!ask.label && strstr(ask.text, "\"Speaker\"") &&
                       strstr(ask.text, "004213") &&
                       strcmp(ask.accept, "Pair") == 0,
                   "a passkey to confirm: no field, zero-padded to 6 digits");
  ctui_wm_btagent_plan(CTUI_WM_BT_PIN, "Keyboard", NULL, 0, 0, NULL, &ask);
  CTUI_TEST_ASSERT(ask.label && strcmp(ask.label, "PIN") == 0,
                   "a PIN request has a field");
  ctui_wm_btagent_plan(CTUI_WM_BT_PASSKEY, "Keyboard", NULL, 0, 0, NULL, &ask);
  CTUI_TEST_ASSERT(ask.label && strcmp(ask.label, "Passkey") == 0,
                   "... and a passkey request");
  ctui_wm_btagent_plan(CTUI_WM_BT_DISPLAY_PASSKEY, "Keyboard", NULL, 123456, 3,
                       NULL, &ask);
  CTUI_TEST_ASSERT(!ask.label && strstr(ask.text, "123456") &&
                       strstr(ask.text, "3 of 6") &&
                       strcmp(ask.accept, "OK") == 0,
                   "a passkey to type on the device, with progress");
  ctui_wm_btagent_plan(CTUI_WM_BT_DISPLAY_PIN, "Car", "0000", 0, 0, NULL, &ask);
  CTUI_TEST_ASSERT(strstr(ask.text, "0000"), "a PIN to type on the device");
  ctui_wm_btagent_plan(CTUI_WM_BT_SERVICE, "Phone", NULL, 0, 0,
                       "0000110B-0000-1000-8000-00805F9B34FB", &ask);
  CTUI_TEST_ASSERT(strstr(ask.text, "audio playback") &&
                       strcmp(ask.accept, "Allow") == 0,
                   "a known service by name (any case)");
  ctui_wm_btagent_plan(CTUI_WM_BT_SERVICE, "Phone", NULL, 0, 0,
                       "12345678-1234-1234-1234-123456789abc", &ask);
  CTUI_TEST_ASSERT(strstr(ask.text, "12345678-1234"),
                   "an unknown one by its UUID");
  /* M8: a remote alias with line breaks and a lot of padding tried to
   * push the passkey / the service out of the popup */
  char evil[300];

  snprintf(evil, sizeof evil, "Mouse\n\n\n\n\n\n\n\n\n\n\n\n%0200d", 7);
  ctui_wm_btagent_plan(CTUI_WM_BT_CONFIRM, evil, NULL, 4213, 0, NULL, &ask);
  CTUI_TEST_ASSERT(!strchr(ask.text, '\n') && strlen(ask.text) < 120 &&
                       strstr(ask.text, "004213") < strstr(ask.text, "Mouse"),
                   "bt: a name's line breaks are spaces, it's cut short, and "
                   "the passkey comes first (%s)",
                   ask.text);
  ctui_wm_btagent_plan(CTUI_WM_BT_SERVICE, evil, NULL, 0, 0,
                       "00001124-0000-1000-8000-00805f9b34fb", &ask);
  const char *found = strstr(ask.text, "input");

  CTUI_TEST_ASSERT(found && found < strstr(ask.text, "Mouse") &&
                       !strchr(ask.text, '\n'),
                   "bt: ... and the service before the name (%s)", ask.text);
  CTUI_TEST_ASSERT(
      !ctui_wm_btagent_check(CTUI_WM_BT_PIN, "0000") &&
          ctui_wm_btagent_check(CTUI_WM_BT_PIN, "") &&
          ctui_wm_btagent_check(CTUI_WM_BT_PIN, "12345678901234567"),
      "a PIN has 1 to 16 characters");
  CTUI_TEST_ASSERT(!ctui_wm_btagent_check(CTUI_WM_BT_PASSKEY, "012345") &&
                       ctui_wm_btagent_check(CTUI_WM_BT_PASSKEY, "12a") &&
                       ctui_wm_btagent_check(CTUI_WM_BT_PASSKEY, "1234567"),
                   "a passkey is up to 6 digits");
}

/* --- the popup --- */

static CTUI_JSON *parse(const char *text) {
  char err[128] = "";
  return ctui_json_parse(text, err, sizeof err);
}

static int key(CTUI_WM_PROMPTVIEW *view, CTUI_KEYTYPE type, uint32_t ch,
               CTUI_BUF *out) {
  CTUI_KEYPRESS_EVENT_DATA keypress = {.type = type, .ch = ch};
  return ctui_wm_promptview_key(view, &keypress, out);
}

static void type_text(CTUI_WM_PROMPTVIEW *view, const char *text) {
  CTUI_BUF out = {0};
  for (; *text; text++) {
    key(view, CTUI_KEY_CHAR, (unsigned char)*text, &out);
  }
}

static const char *PROMPT_MSG =
    "{\"prompt\":{\"id\":7,\"round\":0,\"title\":\"Wi-Fi login\","
    "\"text\":\"The Wi-Fi network \\\"Campus\\\" needs your password.\","
    "\"error\":null,\"accept\":\"Connect\",\"busy\":false,\"fields\":["
    "{\"label\":\"Identity\",\"value\":\"me\",\"secret\":false},"
    "{\"label\":\"Password\",\"value\":\"\",\"secret\":true}]},\"queued\":1}";

static void test_pk(void) {
  char line[256];
  const char *text;

  snprintf(line, sizeof line, "PAM_PROMPT_ECHO_OFF Password: ");
  CTUI_TEST_ASSERT(ctui_wm_pkagent_line(line, &text) == CTUI_WM_PK_ECHO_OFF &&
                       strcmp(text, "Password: ") == 0,
                   "pk: a hidden question");
  snprintf(line, sizeof line, "PAM_PROMPT_ECHO_ON Login:");
  CTUI_TEST_ASSERT(ctui_wm_pkagent_line(line, &text) == CTUI_WM_PK_ECHO_ON &&
                       strcmp(text, "Login:") == 0,
                   "pk: a plain one");
  /* g_strescape(): UTF-8 as octal, quotes and backslashes escaped */
  snprintf(
      line, sizeof line,
      "PAM_ERROR_MSG Konto gesperrt \\342\\200\\224 \\\"10 min\\\"\\t\\\\");
  CTUI_TEST_ASSERT(
      ctui_wm_pkagent_line(line, &text) == CTUI_WM_PK_ERROR &&
          strcmp(text, "Konto gesperrt \xe2\x80\x94 \"10 min\"\t\\") == 0,
      "pk: an error, unescaped (octal UTF-8, \\\" \\t \\\\)");
  snprintf(line, sizeof line, "PAM_TEXT_INFO Touch the key\\nnow");
  CTUI_TEST_ASSERT(ctui_wm_pkagent_line(line, &text) == CTUI_WM_PK_INFO &&
                       strcmp(text, "Touch the key\nnow") == 0,
                   "pk: info with an escaped line break");
  snprintf(line, sizeof line, "SUCCESS");
  CTUI_TEST_ASSERT(ctui_wm_pkagent_line(line, &text) == CTUI_WM_PK_SUCCESS,
                   "pk: SUCCESS");
  snprintf(line, sizeof line, "FAILURE");
  CTUI_TEST_ASSERT(ctui_wm_pkagent_line(line, &text) == CTUI_WM_PK_FAILURE,
                   "pk: FAILURE");
  snprintf(line, sizeof line, "PAM_PROMPT_ECHO_OFFPassword");
  CTUI_TEST_ASSERT(ctui_wm_pkagent_line(line, &text) == CTUI_WM_PK_UNKNOWN,
                   "pk: a prefix without its space is unknown");
  snprintf(line, sizeof line, "a\\101\\7x\\");
  ctui_wm_pkagent_unescape(line);
  CTUI_TEST_ASSERT(strcmp(line, "aA\ax") == 0,
                   "pk: short octals; a trailing backslash ends it");

  uint32_t uids[] = {0, 1000, 1001};
  CTUI_TEST_ASSERT(ctui_wm_pkagent_pick(uids, 3, 1000) == 1,
                   "pk: the logged-in user when offered");
  CTUI_TEST_ASSERT(ctui_wm_pkagent_pick(uids, 3, 1002) == 0 &&
                       ctui_wm_pkagent_pick(uids, 0, 1000) == -1,
                   "pk: else the first; none: -1");

  char label[64];
  ctui_wm_pkagent_label("Password: ", label, sizeof label);
  CTUI_TEST_ASSERT(strcmp(label, "Password") == 0, "pk: label trimmed");
  ctui_wm_pkagent_label("  : ", label, sizeof label);
  CTUI_TEST_ASSERT(strcmp(label, "Password") == 0, "pk: empty -> Password");

  CTUI_WM_PKAGENT_ASK ask;
  ctui_wm_pkagent_plan("Authentication is required to restart 'x'.",
                       "org.freedesktop.systemd1.manage-units",
                       "systemctl (pid 42)", "neuro", 0, &ask);
  CTUI_TEST_ASSERT(strstr(ask.text, "restart 'x'") &&
                       strstr(ask.text, "Asked by: systemctl (pid 42)") &&
                       strstr(ask.text, "Action: org.freedesktop.systemd1") &&
                       !strstr(ask.text, "neuro") &&
                       strcmp(ask.accept, "Authenticate") == 0,
                   "pk: message, asker, action; own password not named");
  ctui_wm_pkagent_plan("Run it?", "org.x.act",
                       "/bin/sh -c x\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n",
                       "neuro", 0, &ask);
  CTUI_TEST_ASSERT(strstr(ask.text, "Action: org.x.act") <
                           strstr(ask.text, "Asked by") &&
                       !strstr(ask.text, "x\n"),
                   "pk: the action before the asker, whose command line "
                   "stays one line");
  ctui_wm_pkagent_plan("", "a.b", NULL, "root", 1, &ask);
  CTUI_TEST_ASSERT(strstr(ask.text, "needs your password") &&
                       !strstr(ask.text, "Asked by") &&
                       strstr(ask.text, "root's"),
                   "pk: no message, no asker; another user's password");
}

static void test_view_input(void) {
  CTUI_WM_PROMPTVIEW view = ctui_wm_promptview_make();
  CTUI_JSON *member = parse(PROMPT_MSG);

  CTUI_TEST_ASSERT(ctui_wm_promptview_load(&view, member) && view.have &&
                       view.field_count == 2 &&
                       strcmp(view.fields[0].input, "me") == 0,
                   "a prompt loads; a plain field starts with its value");
  ctui_json_free(member);

  CTUI_BUF out = {0};
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_ENTER, 0, &out) ==
                           CTUI_WM_PROMPTVIEW_REDRAW &&
                       view.focus == 1 && !out.s,
                   "Enter on the first field goes to the next");
  type_text(&view, "hunter2x");
  key(&view, CTUI_KEY_CHAR, 0x7f, &out);
  CTUI_TEST_ASSERT(strcmp(view.fields[1].input, "hunter2") == 0,
                   "typing and backspace edit the focused field");

  int what = key(&view, CTUI_KEY_ENTER, 0, &out);
  CTUI_JSON *ans = out.s ? parse(out.s) : NULL;
  const CTUI_JSON *vals = ctui_json_get(ans, "values");

  CTUI_TEST_ASSERT(
      (what & CTUI_WM_PROMPTVIEW_SEND) && ans &&
          strcmp(ctui_json_str(ctui_json_get(ans, "action"), ""), "answer") ==
              0 &&
          ctui_json_num(ctui_json_get(ans, "id"), 0) == 7 && vals &&
          vals->count == 2 &&
          strcmp(ctui_json_str(&vals->items[1], ""), "hunter2") == 0,
      "Enter on the last field answers with every field");
  CTUI_TEST_ASSERT(out.cap == 16384,
                   "the answer sits in one buffer that never grew");
  ctui_json_free(ans);
  ctui_wm_promptview_wipe_buf(&out);
  CTUI_TEST_ASSERT(!view.fields[1].input[0] && !view.fields[0].input[0] &&
                       view.sent,
                   "sending wipes what was typed");
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_CHAR, 'x', &out) == 0,
                   "once sent, typing waits for the supervisor");

  /* the same prompt comes back with an error in a new round */
  member =
      parse("{\"prompt\":{\"id\":7,\"round\":1,\"title\":\"t\",\"text\":\"\","
            "\"error\":\"Wrong.\",\"accept\":\"OK\",\"busy\":false,"
            "\"fields\":[{\"label\":\"Password\",\"secret\":true}]}}");
  ctui_wm_promptview_load(&view, member);
  ctui_json_free(member);
  CTUI_TEST_ASSERT(!view.sent && view.focus == 0 && view.field_count == 1 &&
                       strcmp(view.error, "Wrong.") == 0,
                   "a new round starts over, showing the error");
  type_text(&view, "abc");
  what = key(&view, CTUI_KEY_ESC, 0, &out);
  ans = out.s ? parse(out.s) : NULL;
  CTUI_TEST_ASSERT((what & CTUI_WM_PROMPTVIEW_SEND) && ans &&
                       strcmp(ctui_json_str(ctui_json_get(ans, "action"), ""),
                              "cancel") == 0 &&
                       !strstr(out.s, "abc") && !view.fields[0].input[0],
                   "Esc cancels, sending nothing typed, and wipes it");
  ctui_json_free(ans);
  ctui_wm_promptview_wipe_buf(&out);

  member = parse("{\"prompt\":null,\"queued\":0}");
  CTUI_TEST_ASSERT(ctui_wm_promptview_load(&view, member) && !view.have,
                   "\"prompt\": null: nothing left (the popup closes)");
  ctui_json_free(member);
  member = parse("{\"network\":{}}");
  CTUI_TEST_ASSERT(!ctui_wm_promptview_load(&view, member),
                   "another service's message isn't a prompt");
  ctui_json_free(member);
}

static CTUI_SCREEN *render(CTUI_WIDGET *widget, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  widget->x = widget->y = 0;
  widget->w = cols;
  widget->h = rows;
  CTUI_WIDGET *widgets[] = {widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static void test_view_render(void) {
  CTUI_WM_PROMPTVIEW view = ctui_wm_promptview_make();
  CTUI_JSON *member = parse(PROMPT_MSG);

  ctui_wm_promptview_load(&view, member);
  ctui_json_free(member);
  /* "The Wi-Fi network "Campus" needs your password." wraps at 30 */
  int h = ctui_wm_promptview_height(&view, 30);

  CTUI_TEST_ASSERT(h == 1 + 2 + 1 + 2 + 1 + 1,
                   "height: title, 2 text lines, blank, 2 fields, blank, "
                   "buttons (%d)",
                   h);

  view.focus = 1;
  type_text(&view, "secret");
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 30, h, &view, ctui_wm_promptview_render, NULL);
  CTUI_SCREEN *screen = render(&widget, h, 30);

  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "Wi-Fi login") &&
          ctui_test_row_contains(screen, 1, "The Wi-Fi network \"Campus\"") &&
          ctui_test_row_contains(screen, 2, "needs your password."),
      "title, then the text wrapped at a blank");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 4, "Identity  me") &&
                       ctui_test_row_contains(screen, 5,
                                              "\xe2\x80\xa2\xe2\x80\xa2"
                                              "\xe2\x80\xa2\xe2\x80\xa2"
                                              "\xe2\x80\xa2\xe2\x80\xa2") &&
                       !ctui_test_row_contains(screen, 5, "secret"),
                   "fields under aligned labels; the secret as dots");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 7, " Connect ") &&
                       ctui_test_row_contains(screen, 7, " Cancel ") &&
                       view.button_row == 7,
                   "the buttons at the bottom");
  ctui_screen_free(screen);

  CTUI_BUF out = {0};
  key(&view, CTUI_KEY_CHAR, 0x12, &out); /* ctrl+r */
  screen = render(&widget, h, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 5, "secret"),
                   "ctrl+r shows the secret");
  ctui_screen_free(screen);

  CTUI_TEST_ASSERT(ctui_wm_promptview_click(&view, 4, 12, &out) ==
                           CTUI_WM_PROMPTVIEW_REDRAW &&
                       view.focus == 0,
                   "a click on a field focuses it");
  int what = ctui_wm_promptview_click(&view, 7, view.cancel_from + 1, &out);

  CTUI_TEST_ASSERT((what & CTUI_WM_PROMPTVIEW_SEND) && out.s &&
                       strstr(out.s, "\"cancel\""),
                   "a click on Cancel cancels");
  ctui_wm_promptview_wipe_buf(&out);
  ctui_wm_promptview_wipe(&view);
}

/* --- the config --- */

static CTUI_WM_CONFIG *load(const char *json, char *err, size_t cap) {
  char path[] = "/tmp/ctui-wm-agents-test-XXXXXX";
  int fd = mkstemp(path);

  if (fd < 0) {
    return NULL;
  }

  (void)!write(fd, json, strlen(json));
  close(fd);
  CTUI_WM_CONFIG *config = ctui_wm_config_load(path, err, cap);

  unlink(path);
  return config;
}

static void test_config(void) {
  char err[256] = "";
  const char *screens =
      "\"screens\": {\"DP-1\": {\"zones\": {\"a\": {\"rect\": {\"x\": 0, "
      "\"y\": 0, \"w\": \"100%\", \"h\": \"30px\"}, \"content\": "
      "{\"widget\": \"clock\"}}}}}";
  char json[768];
  snprintf(json, sizeof json, "{%s}", screens);
  CTUI_WM_CONFIG *config = load(json, err, sizeof err);

  CTUI_TEST_ASSERT(config && !config->agents.network &&
                       config->agents.lines == 8 &&
                       config->agents.width.value == 520,
                   "no \"agents\": every agent off");
  ctui_wm_config_free(config);

  snprintf(json, sizeof json,
           "{\"agents\": {\"network\": true, \"screen\": \"DP-1\", "
           "\"width\": \"40%%\"}, %s}",
           screens);
  config = load(json, err, sizeof err);
  CTUI_TEST_ASSERT(config && config->agents.network &&
                       !config->agents.bluetooth && !config->agents.polkit &&
                       strcmp(config->agents.screen, "DP-1") == 0 &&
                       config->agents.width.percent,
                   "\"network\": true turns NM's agent on");
  ctui_wm_config_free(config);

  snprintf(json, sizeof json, "{\"agents\": {\"screen\": \"HDMI-9\"}, %s}",
           screens);
  config = load(json, err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "HDMI-9"),
                   "a screen that isn't configured is an error");
  ctui_wm_config_free(config);
}

/* polkit's agent on a private bus against tools/polkit_fake.py: polkitd's
 * BeginAuthentication asked through a prompt, the password handed to the
 * (fake) helper over its socket */
static CTUI_WM_PKAGENT *g_pkagent;
static CTUI_WM_PROMPTS *g_pk_prompts;

/* the agent's helper connections served along with the bus */
static void pk_serve(void) {
  struct pollfd pfds[CTUI_WM_PKAGENT_MAX];
  int count = ctui_wm_pkagent_prepare(g_pkagent, pfds, CTUI_WM_PKAGENT_MAX);

  if (count > 0 && poll(pfds, (nfds_t)count, 0) > 0) {
    ctui_wm_pkagent_dispatch(g_pkagent, pfds, count);
  }
}

static int pk_registered(void *arg) {
  (void)arg;
  pk_serve();
  return g_pkagent->registered;
}

/* a prompt that takes an answer (not busy with the helper) */
static int pk_asking(void *arg) {
  (void)arg;
  pk_serve();
  return g_pk_prompts->count > 0 && !g_pk_prompts->items[0].busy &&
         g_pk_prompts->items[0].field_count == 1;
}

static int pk_error(void *arg) {
  pk_serve();
  return pk_asking(NULL) && g_pk_prompts->items[0].error &&
         strstr(g_pk_prompts->items[0].error, arg);
}

static int pk_gone(void *arg) {
  (void)arg;
  pk_serve();
  return g_pk_prompts->count == 0;
}

static int pk_logged(BUS_FAKE *fake, const char *text) {
  for (long end = bus_fake_now_ms() + 3000; bus_fake_now_ms() < end;) {
    if (strstr(bus_fake_log(fake, "polkit"), text)) {
      return 1;
    }

    pk_serve();
    bus_fake_pump(fake, 10);
  }

  return 0;
}

static void pk_answer(const char *password) {
  const char *values[] = {password};
  ctui_wm_prompts_answer(g_pk_prompts, g_pk_prompts->items[0].id,
                         g_pk_prompts->items[0].round, values, 1);
}

static void test_pk_bus(void) {
  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0) {
    return;
  }

  char sock[128];
  snprintf(sock, sizeof sock, "%s/helper.sock", fake.dir);
  setenv("CTUI_WM_POLKIT_HELPER", sock, 1);
  CTUI_TEST_ASSERT(bus_fake_run(&fake, "polkit", "org.freedesktop.PolicyKit1",
                                sock, NULL) == 0,
                   "the fake polkitd is up");
  CTUI_WM_PROMPTS prompts;
  ctui_wm_prompts_init(&prompts);

  CTUI_WM_PKAGENT agent = {0};
  g_pkagent = &agent;
  g_pk_prompts = &prompts;
  /* polkit's subject is our login session: none in a container or a
   * chroot (musl-check), and then the agent doesn't start */
  char *session = NULL;
  int in_session = ctui_wm_bus_login_session(fake.bus, &session) >= 0;

  free(session);
  CTUI_TEST_ASSERT((ctui_wm_pkagent_start(&agent, fake.bus, &prompts) == 0) ==
                       in_session,
                   "the agent exported (in a login session: %d)", in_session);

  if (!in_session || !bus_fake_until(&fake, pk_registered, NULL, 3000)) {
    /* polkit's subject is our login session: none here (a container) */
    printf("  -- no login session: polkit's agent not registered, "
           "skipped\n");
    ctui_wm_pkagent_stop(&agent);
    ctui_wm_prompts_free(&prompts);
    bus_fake_close(&fake);

    return;
  }

  CTUI_TEST_ASSERT(pk_logged(&fake, "RegisterAuthenticationAgent unix-session"),
                   "registered for our session");

  bus_fake_signal(&fake, "polkit", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, pk_asking, NULL, 3000) &&
                       prompts.items[0].fields[0].secret &&
                       strstr(prompts.items[0].text, "test ctui-wm"),
                   "polkitd asks: a password prompt with its message (%s)",
                   prompts.count ? prompts.items[0].text : "");
  pk_answer("wrong");
  CTUI_TEST_ASSERT(pk_logged(&fake, "helper: wrong password (5 chars)") &&
                       bus_fake_until(&fake, pk_asking, NULL, 3000) &&
                       prompts.items[0].error,
                   "a wrong password: the helper said no, asked again");
  CTUI_TEST_ASSERT(!strstr(bus_fake_log(&fake, "polkit"), "wrong\n"),
                   "the password itself never printed");
  pk_answer("locked");
  CTUI_TEST_ASSERT(
      bus_fake_until(&fake, pk_error, "locked", 3000),
      "PAM's own error shown (%s)",
      prompts.count && prompts.items[0].error ? prompts.items[0].error : "");
  pk_answer("hunter2");
  CTUI_TEST_ASSERT(pk_logged(&fake, "helper: right password") &&
                       pk_logged(&fake, "authorized") &&
                       bus_fake_until(&fake, pk_gone, NULL, 3000),
                   "the right one: authorized, the prompt gone");

  bus_fake_signal(&fake, "polkit", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, pk_asking, NULL, 3000), "asked again");
  ctui_wm_prompts_cancel(&prompts, prompts.items[0].id);
  CTUI_TEST_ASSERT(pk_logged(&fake, "dismissed"),
                   "the user cancelled: polkitd hears it was dismissed");

  bus_fake_signal(&fake, "polkit", SIGHUP);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, pk_asking, NULL, 3000) &&
                       strstr(prompts.items[0].text, "root"),
                   "as root, a UTF-8 message (%s)",
                   prompts.count ? prompts.items[0].text : "");
  bus_fake_signal(&fake, "polkit", SIGUSR2);
  CTUI_TEST_ASSERT(pk_logged(&fake, "CancelAuthentication") &&
                       bus_fake_until(&fake, pk_gone, NULL, 3000),
                   "polkitd cancelled: the prompt gone");

  bus_fake_signal(&fake, "polkit", SIGTERM);
  bus_fake_settle(&fake, 100);
  CTUI_TEST_ASSERT(!agent.owner && !agent.registered,
                   "polkitd gone: the agent waits for it");
  ctui_wm_pkagent_stop(&agent);
  ctui_wm_prompts_free(&prompts);
  unsetenv("CTUI_WM_POLKIT_HELPER");
  bus_fake_close(&fake);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_queue();
  test_nm_plan();
  test_untrusted();
  test_bt_plan();
  test_pk();
  test_pk_bus();
  test_view_input();
  test_view_render();
  test_config();

  return ctui_test_summary();
}
