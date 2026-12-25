/* ctui-mail (PLAN.md "ctui-mail", steps a1-a2): prefs.js parsed,
 * Thunderbird's accounts read from it, a profile found under its root,
 * the OAuth2 provider of a host, and the vault against a real NSS key
 * database made here (with and without a primary password): a server's
 * login found among logins.json's, its secret decrypted. Then IMAP's
 * responses parsed, base64, the OAuth2 refresh's request and replies, and
 * whole sessions against servers forked on 127.0.0.1 (IMAP scripted
 * command by command, a token endpoint): logging in each way, STATUS, a
 * refused XOAUTH2, `check` end to end. Step a3: header text (encoded
 * words), EXAMINE/SEARCH/envelopes/IDLE, and the watcher against a server
 * that pushes new mail mid-IDLE. TLS itself runs live only. */
/* explicit_bzero(), mkdtemp() */
#define _DEFAULT_SOURCE

#include "mail/accounts.h"
#include "mail/b64.h"
#include "mail/check.h"
#include "mail/imap.h"
#include "mail/imapc.h"
#include "mail/mime.h"
#include "mail/oauth.h"
#include "mail/omnija.h"
#include "mail/prefs.h"
#include "mail/vault.h"
#include "mail/watch.h"

#include "keydb.h"
#include "logins.h"
#include "profile.h"

#include "ctui.h"
#include "ctui_test.h"
#include "imap_fake.h"

#include <nss.h>
#include <nssb64.h>
#include <pk11pub.h>
#include <pk11sdr.h>
#include <pthread.h>
#include <secitem.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char g_root[64];
static char g_err[256];

static void write_file(const char *dir, const char *name, const char *text) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  FILE *file = fopen(path, "w");

  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

static void test_prefs(void) {
  CTUI_WM_PREFS prefs;
  const char *text =
      "// Mozilla User Preferences\n"
      "/* a block\n comment */\n"
      "# a hash comment\n"
      "user_pref(\"a.str\", \"x \\\"q\\\" \\\\ \\n \\u00e4 \\x41\");\n"
      "user_pref(\"a.emoji\", \"\\ud83d\\ude00\");\n"
      "user_pref('a.single', 'it''s');\n"
      "user_pref(\"a.int\", -42);\n"
      "user_pref(\"a.bool\", true);  user_pref(\"a.bool\", false);\n"
      "pref(\"a.locked\", 7, locked);\n"
      "user_pref(\"a.bad\" 1);\n"
      "user_pref(\"a.lone\", \"\\udc00\");\n"
      "user_pref(\"a.nul\", \"\\u0000\");\n"
      "nonsense;\n"
      "sticky_pref(\"a.sticky\", \"s\");\n";
  CTUI_TEST_ASSERT(ctui_wm_prefs_parse(text, &prefs) == 0, "prefs.js parsed");
  const char *str = ctui_wm_prefs_get(&prefs, "a.str");

  CTUI_TEST_ASSERT(str && !strcmp(str, "x \"q\" \\ \n \xc3\xa4 A"),
                   "escapes decoded: \\\" \\\\ \\n \\u00e4 \\x41 (%s)",
                   str ? str : "NULL");
  str = ctui_wm_prefs_get(&prefs, "a.emoji");
  CTUI_TEST_ASSERT(str && !strcmp(str, "\xf0\x9f\x98\x80"),
                   "a surrogate pair is one 4-byte character");
  CTUI_TEST_ASSERT(!ctui_wm_prefs_get(&prefs, "a.single"),
                   "'it''s' isn't a string (the statement is skipped)");
  CTUI_TEST_ASSERT(ctui_wm_prefs_int(ctui_wm_prefs_get(&prefs, "a.int"), 0) ==
                       -42,
                   "a negative integer");
  str = ctui_wm_prefs_get(&prefs, "a.bool");
  CTUI_TEST_ASSERT(str && !strcmp(str, "false"), "the last one set wins");
  CTUI_TEST_ASSERT(
      ctui_wm_prefs_int(ctui_wm_prefs_get(&prefs, "a.locked"), 0) == 7,
      "pref() with an attribute");
  CTUI_TEST_ASSERT(!ctui_wm_prefs_get(&prefs, "a.bad") &&
                       !ctui_wm_prefs_get(&prefs, "a.lone") &&
                       !ctui_wm_prefs_get(&prefs, "a.nul"),
                   "no comma, a lone low surrogate, a NUL: skipped");
  str = ctui_wm_prefs_get(&prefs, "a.sticky");
  CTUI_TEST_ASSERT(str && !strcmp(str, "s"), "parsing goes on after bad ones");
  CTUI_TEST_ASSERT(prefs.bad == 5, "the skipped statements counted (%d)",
                   prefs.bad);
  CTUI_TEST_ASSERT(ctui_wm_prefs_int("12x", 3) == 3 &&
                       ctui_wm_prefs_int("99999999999", 3) == 3 &&
                       ctui_wm_prefs_int(NULL, 3) == 3,
                   "not an integer, too big, missing: the fallback");
  ctui_wm_prefs_free(&prefs);

  CTUI_TEST_ASSERT(
      ctui_wm_prefs_parse("user_pref(\"x\", \"unterminated);", &prefs) == 0 &&
          prefs.n == 0 && prefs.bad == 1,
      "an unterminated string: skipped");
  ctui_wm_prefs_free(&prefs);
}

/* shaped like the user's (HISTORY.md session 91), names made up */
static const char *PREFS =
    "user_pref(\"mail.accountmanager.accounts\", "
    "\"account1,account3,account9,account2,account8\");\n"
    "user_pref(\"mail.account.account1.identities\", \"id1\");\n"
    "user_pref(\"mail.account.account1.server\", \"server2\");\n"
    "user_pref(\"mail.account.account2.server\", \"server3\");\n"
    "user_pref(\"mail.account.account3.identities\", \"id2,id5\");\n"
    "user_pref(\"mail.account.account3.server\", \"server5\");\n"
    "user_pref(\"mail.account.account9.identities\", \"id9\");\n"
    "user_pref(\"mail.account.account9.server\", \"server9\");\n"
    "user_pref(\"mail.server.server2.authMethod\", 10);\n"
    "user_pref(\"mail.server.server2.hostname\", \"outlook.office365.com\");\n"
    "user_pref(\"mail.server.server2.name\", \"me@outlook.test\");\n"
    "user_pref(\"mail.server.server2.port\", 993);\n"
    "user_pref(\"mail.server.server2.socketType\", 3);\n"
    "user_pref(\"mail.server.server2.type\", \"imap\");\n"
    "user_pref(\"mail.server.server2.userName\", \"me@outlook.test\");\n"
    "user_pref(\"mail.server.server3.hostname\", \"Local Folders\");\n"
    "user_pref(\"mail.server.server3.type\", \"none\");\n"
    "user_pref(\"mail.server.server5.hostname\", \"imap.example.de\");\n"
    "user_pref(\"mail.server.server5.name\", \"work\");\n"
    "user_pref(\"mail.server.server5.type\", \"imap\");\n"
    "user_pref(\"mail.server.server5.userName\", \"a@example.de\");\n"
    "user_pref(\"mail.server.server9.hostname\", \"pop.example.org\");\n"
    "user_pref(\"mail.server.server9.socketType\", 3);\n"
    "user_pref(\"mail.server.server9.type\", \"pop3\");\n"
    "user_pref(\"mail.identity.id1.fullName\", \"Me\");\n"
    "user_pref(\"mail.identity.id1.smtpServer\", \"smtp1\");\n"
    "user_pref(\"mail.identity.id1.useremail\", \"me@outlook.test\");\n"
    "user_pref(\"mail.identity.id2.useremail\", \"a@example.de\");\n"
    "user_pref(\"mail.identity.id9.useremail\", \"p@example.org\");\n"
    "user_pref(\"mail.identity.id9.smtpServer\", \"smtp9\");\n"
    "user_pref(\"mail.smtpserver.smtp1.authMethod\", 10);\n"
    "user_pref(\"mail.smtpserver.smtp1.hostname\", \"smtp-mail.outlook.com\");\n"
    "user_pref(\"mail.smtpserver.smtp1.port\", 587);\n"
    "user_pref(\"mail.smtpserver.smtp1.try_ssl\", 2);\n"
    "user_pref(\"mail.smtpserver.smtp1.username\", \"me@outlook.test\");\n"
    "user_pref(\"mail.smtpserver.smtp2.hostname\", \"smtp.example.de\");\n"
    "user_pref(\"mail.smtpserver.smtp2.socketType\", 3);\n"
    "user_pref(\"mail.smtpserver.smtp2.try_ssl\", 2);\n"
    "user_pref(\"mail.smtpserver.smtp2.username\", \"a@example.de\");\n"
    "user_pref(\"mail.smtp.defaultserver\", \"smtp2\");\n";

static void test_accounts(void) {
  CTUI_WM_PREFS prefs;
  CTUI_WM_MAIL_ACCOUNT *account = NULL;
  int count = 0;

  ctui_wm_prefs_parse(PREFS, &prefs);
  CTUI_TEST_ASSERT(ctui_wm_mail_accounts(&prefs, &account, &count) == 0 &&
                       count == 3,
                   "3 accounts: Local Folders and a missing one left out "
                   "(%d)",
                   count);

  if (count == 3) {
    CTUI_TEST_ASSERT(!strcmp(account[0].id, "account1") &&
                         !strcmp(account[0].in.type, "imap") &&
                         !strcmp(account[0].in.host, "outlook.office365.com") &&
                         account[0].in.port == 993 &&
                         account[0].in.tls == CTUI_WM_MAIL_TLS_ON &&
                         account[0].in.auth == CTUI_WM_MAIL_AUTH_OAUTH2 &&
                         !strcmp(account[0].in.user, "me@outlook.test") &&
                         !strcmp(account[0].full_name, "Me"),
                     "an OAuth2 IMAP account over TLS");
    CTUI_TEST_ASSERT(!strcmp(account[0].smtp.host, "smtp-mail.outlook.com") &&
                         account[0].smtp.port == 587 &&
                         account[0].smtp.tls == CTUI_WM_MAIL_TLS_STARTTLS &&
                         account[0].smtp.auth == CTUI_WM_MAIL_AUTH_OAUTH2,
                     "its identity's SMTP server: try_ssl 2 = STARTTLS");
    CTUI_TEST_ASSERT(!strcmp(account[1].name, "work") &&
                         account[1].in.port == 143 &&
                         account[1].in.tls == CTUI_WM_MAIL_TLS_NONE &&
                         account[1].in.auth == CTUI_WM_MAIL_AUTH_PASSWORD &&
                         !strcmp(account[1].email, "a@example.de"),
                     "defaults: plain on 143, a password; the first "
                     "identity's address");
    CTUI_TEST_ASSERT(!strcmp(account[1].smtp.host, "smtp.example.de") &&
                         account[1].smtp.tls == CTUI_WM_MAIL_TLS_ON &&
                         account[1].smtp.port == 465,
                     "no smtpServer: the default one; socketType over "
                     "try_ssl, 465 for TLS");
    CTUI_TEST_ASSERT(!strcmp(account[2].in.type, "pop3") &&
                         account[2].in.port == 995 &&
                         !account[2].smtp.type[0] &&
                         !strcmp(account[2].name, "p@example.org"),
                     "a POP3 account listed; an unknown SMTP server is none; "
                     "no name: the address");
  }

  free(account);
  ctui_wm_prefs_free(&prefs);

  ctui_wm_prefs_parse("user_pref(\"x\", 1);", &prefs);
  CTUI_TEST_ASSERT(ctui_wm_mail_accounts(&prefs, &account, &count) == 0 &&
                       count == 0,
                   "no account list: none");
  free(account);
  ctui_wm_prefs_free(&prefs);
  /* the fuzzer's find: accounts split by spaces, the array sized by
   * commas only (a heap overflow) */
  const char *spaced =
      "user_pref(\"mail.accountmanager.accounts\", \"a1 a2  a3\");\n"
      "user_pref(\"mail.account.a1.server\", \"s1\");\n"
      "user_pref(\"mail.account.a2.server\", \"s1\");\n"
      "user_pref(\"mail.account.a3.server\", \"s1\");\n"
      "user_pref(\"mail.server.s1.type\", \"imap\");\n"
      "user_pref(\"mail.server.s1.hostname\", \"h\");\n"
      "user_pref(\"mail.accountmanager.accounts\", \"a1 a2  a3,a4\");\n"
      "user_pref(\"mail.account.a4.server\", \"s2\");\n"
      "user_pref(\"mail.server.s2.type\", \"imap\");\n"
      "user_pref(\"mail.server.s2.hostname\", \"\");\n";
  CTUI_WM_PREFS spaced_prefs;
  CTUI_WM_MAIL_ACCOUNT *spaced_accounts = NULL;
  int spaced_count = 0;

  ctui_wm_prefs_parse(spaced, &spaced_prefs);
  CTUI_TEST_ASSERT(ctui_wm_mail_accounts(&spaced_prefs, &spaced_accounts,
                                         &spaced_count) == 0 &&
                       spaced_count == 3 &&
                       !strcmp(spaced_accounts[2].id, "a3"),
                   "accounts split by spaces: room for each; one with an "
                   "empty host left out (%d)",
                   spaced_count);
  free(spaced_accounts);
  ctui_wm_prefs_free(&spaced_prefs);
}

static void test_oauth(void) {
  const CTUI_WM_MAIL_OAUTH *oauth =
      ctui_wm_mail_oauth_for("outlook.office365.com");
  CTUI_TEST_ASSERT(oauth &&
                       !strcmp(oauth->issuer, "login.microsoftonline.com") &&
                       !oauth->client_secret[0],
                   "Outlook's IMAP host: Microsoft, a public client");
  CTUI_TEST_ASSERT(
      ctui_wm_mail_oauth_for("smtp-mail.outlook.com") == oauth ||
          (ctui_wm_mail_oauth_for("smtp-mail.outlook.com") &&
           !strcmp(ctui_wm_mail_oauth_for("smtp-mail.outlook.com")->issuer,
                   "login.microsoftonline.com")),
      "Outlook's SMTP host: Microsoft");
  oauth = ctui_wm_mail_oauth_for("IMAP.GMAIL.COM");
  CTUI_TEST_ASSERT(oauth && !strcmp(oauth->issuer, "accounts.google.com") &&
                       !strcmp(ctui_wm_mail_oauth_scope(oauth, "smtp"),
                               "https://mail.google.com/"),
                   "Gmail (any case): Google, one scope for both");
  CTUI_TEST_ASSERT(!ctui_wm_mail_oauth_for("notgmail.com") &&
                       !ctui_wm_mail_oauth_for("gmail.com.evil.test") &&
                       !ctui_wm_mail_oauth_for("imap.gmx.net"),
                   "only the domain or a host under it");
  CTUI_TEST_ASSERT(
      ctui_wm_moz_realm_has("https://a/x https://mail.google.com/ z",
                            "https://mail.google.com/") &&
          !ctui_wm_moz_realm_has("https://mail.google.com/x",
                                 "https://mail.google.com/") &&
          !ctui_wm_moz_realm_has("a b", ""),
      "a realm's scopes: whole words only");
}

static void test_profile(void) {
  char dir[128];
  char out[512];
  char sub[512];

  snprintf(dir, sizeof dir, "%s/tb", g_root);
  mkdir(dir, 0700);
  CTUI_TEST_ASSERT(
      ctui_wm_moz_profile(dir, out, sizeof out, g_err, sizeof g_err) != 0 &&
          g_err[0],
      "no ini files: no profile, with why");
  snprintf(sub, sizeof sub, "%s/used.default-release", dir);
  mkdir(sub, 0700);
  snprintf(sub, sizeof sub, "%s/unused.default", dir);
  mkdir(sub, 0700);
  write_file(dir, "profiles.ini",
             "[Profile1]\nName=default\nIsRelative=1\nPath=unused.default\n"
             "Default=1\n\n[Profile0]\nName=default-release\nIsRelative=1\n"
             "Path=used.default-release\n\n[General]\nVersion=2\n");
  CTUI_TEST_ASSERT(
      ctui_wm_moz_profile(dir, out, sizeof out, g_err, sizeof g_err) == 0 &&
          strstr(out, "/unused.default"),
      "profiles.ini alone: the Default=1 profile");
  write_file(dir, "installs.ini",
             "[FDC34C9F024745EB]\nDefault=used.default-release\nLocked=1\n");
  CTUI_TEST_ASSERT(
      ctui_wm_moz_profile(dir, out, sizeof out, g_err, sizeof g_err) == 0 &&
          strstr(out, "/used.default-release"),
      "installs.ini's Default= over profiles.ini's Default=1");
  write_file(dir, "installs.ini", "[X]\nDefault=gone\n");
  CTUI_TEST_ASSERT(
      ctui_wm_moz_profile(dir, out, sizeof out, g_err, sizeof g_err) != 0 &&
          strstr(g_err, "gone"),
      "a profile named that isn't there: refused");
  write_file(dir, "installs.ini", "");
  write_file(dir, "profiles.ini", "[Profile0]\nPath=a\n[Profile1]\nPath=b\n");
  CTUI_TEST_ASSERT(
      ctui_wm_moz_profile(dir, out, sizeof out, g_err, sizeof g_err) != 0,
      "two profiles, none marked: no guess");
  write_file(dir, "profiles.ini",
             "[Install1]\nDefault=/abs/elsewhere\n[Profile0]\nPath=a\n");
  CTUI_TEST_ASSERT(
      ctui_wm_moz_profile(dir, out, sizeof out, g_err, sizeof g_err) != 0 &&
          strstr(g_err, "elsewhere"),
      "profiles.ini's [Install] section before its profiles");
  snprintf(sub, sizeof sub,
           "[Profile0]\nIsRelative=0\nPath=%s/used.default-release\n", dir);
  write_file(dir, "profiles.ini", sub);
  CTUI_TEST_ASSERT(
      ctui_wm_moz_profile(dir, out, sizeof out, g_err, sizeof g_err) == 0 &&
          !strncmp(out, dir, strlen(dir)),
      "the only profile, an absolute path");
}

/* `text` encrypted with the open database's SDR key, base64 without line
 * breaks, into a new string */
static char *sdr_encrypt(const char *text) {
  SECItem keyid = {siBuffer, NULL, 0};
  SECItem in = {siBuffer, (unsigned char *)text, (unsigned)strlen(text)};
  SECItem out = {siBuffer, NULL, 0};

  if (PK11SDR_Encrypt(&keyid, &in, &out, NULL) != SECSuccess) {
    return NULL;
  }

  char *buf = NSSBase64_EncodeItem(NULL, NULL, 0, &out);
  SECITEM_FreeItem(&out, PR_FALSE);

  if (!buf) {
    return NULL;
  }

  char *bytes = malloc(strlen(buf) + 1);
  size_t off = 0;

  for (const char *c = buf; *c; c++) {
    if (*c != '\r' && *c != '\n') {
      bytes[off++] = *c;
    }
  }

  bytes[off] = '\0';
  PORT_Free(buf);
  return bytes;
}

/* a profile in dir: a key database (primary `password`, "" for none)
 * and a logins.json with the logins below. 0, or -1 */
static int make_profile(const char *dir, const char *password) {
  char spec[256];
  snprintf(spec, sizeof spec, "sql:%s", dir);
  NSSInitContext *ctx = NSS_InitContext(spec, "", "", "", NULL,
                                        NSS_INIT_NOMODDB | NSS_INIT_NOROOTINIT);

  if (!ctx) {
    return -1;
  }

  PK11SlotInfo *slot = PK11_GetInternalKeySlot();
  int rc = -1;

  if (slot && PK11_InitPin(slot, NULL, password) == SECSuccess &&
      PK11_CheckUserPassword(slot, password) == SECSuccess) {
    /* origin, realm, user, password */
    const char *logins[][4] = {
        {"oauth://login.microsoftonline.com",
         "https://outlook.office.com/IMAP.AccessAsUser.All "
         "https://outlook.office.com/SMTP.Send offline_access",
         "me@outlook.test", "refresh-token-1"},
        {"oauth://login.microsoftonline.com", "https://graph.microsoft.com/x",
         "me@outlook.test", "wrong-scope"},
        {"imap://imap.example.de", "imap://imap.example.de", "b@example.de",
         "pw-of-b"},
        {"imap://imap.example.de", "imap://imap.example.de", "a@example.de",
         "pw-of-a"},
        {"smtp://smtp.example.de", "smtp://smtp.example.de", "a@example.de",
         "smtp-pw-of-a"},
    };
    char json[8192];
    size_t written = (size_t)snprintf(
        json, sizeof json, "{\"nextId\":6,\"version\":3,\"logins\":[");

    rc = 0;
    for (size_t i = 0; i < sizeof logins / sizeof *logins; i++) {
      char *url = sdr_encrypt(logins[i][2]);
      char *cur = sdr_encrypt(logins[i][3]);

      if (!url || !cur) {
        rc = -1;
      }

      else {
        written += (size_t)snprintf(
            json + written, sizeof json - written,
            "%s{\"id\":%zu,\"hostname\":\"%s\",\"httpRealm\":\"%s\","
            "\"formSubmitURL\":null,\"encryptedUsername\":\"%s\","
            "\"encryptedPassword\":\"%s\",\"encType\":1}",
            i ? "," : "", i + 1, logins[i][0], logins[i][1], url, cur);
      }

      free(url);
      free(cur);
    }

    snprintf(json + written, sizeof json - written,
             ",{\"id\":9,\"hostname\":\"https://x\"}]}");
    write_file(dir, "logins.json", json);
  }

  if (slot) {
    PK11_FreeSlot(slot);
  }

  NSS_ShutdownContext(ctx);
  return rc;
}

static const CTUI_WM_MOZ_OPS OPS = {
    .open = ctui_wm_moz_keydb_open,
    .unlock = ctui_wm_moz_keydb_unlock,
    .decrypt = ctui_wm_moz_keydb_decrypt,
    .close = ctui_wm_moz_keydb_close,
};

static void check_secret(const CTUI_WM_MAIL_VAULT *vault,
                         const CTUI_WM_MAIL_SERVER *server, const char *want,
                         const char *what) {
  int i = ctui_wm_mail_vault_find(vault, server);
  char *secret =
      i >= 0 ? ctui_wm_mail_vault_secret(vault, i, g_err, sizeof g_err) : NULL;

  CTUI_TEST_ASSERT(secret && !strcmp(secret, want), "%s", what);
  if (secret) {
    explicit_bzero(secret, strlen(secret));
    free(secret);
  }
}

static void test_vault(void) {
  char dir[128];
  snprintf(dir, sizeof dir, "%s/plain", g_root);
  mkdir(dir, 0700);
  CTUI_TEST_ASSERT(make_profile(dir, "") == 0,
                   "a profile without a primary password made");
  CTUI_WM_PREFS prefs;
  CTUI_WM_MAIL_ACCOUNT *account = NULL;
  int count = 0;

  ctui_wm_prefs_parse(PREFS, &prefs);
  ctui_wm_mail_accounts(&prefs, &account, &count);
  ctui_wm_prefs_free(&prefs);

  CTUI_WM_MAIL_VAULT vault;
  CTUI_TEST_ASSERT(ctui_wm_mail_vault_open(&vault, &OPS, dir, NULL, g_err,
                                           sizeof g_err) == 0 &&
                       vault.n == 5,
                   "opened without a password; the entry without its "
                   "encrypted fields left out");

  if (count == 3 && vault.n == 5) {
    check_secret(&vault, &account[0].in, "refresh-token-1",
                 "OAuth2 IMAP: the token granted its scope, not the "
                 "other one of the same user");
    check_secret(&vault, &account[0].smtp, "refresh-token-1",
                 "OAuth2 SMTP: the same token (it has SMTP.Send)");
    check_secret(&vault, &account[1].in, "pw-of-a",
                 "a password: same host, told apart by the user");
    CTUI_WM_MAIL_SERVER server = account[1].smtp;

    snprintf(server.user, sizeof server.user, "a@example.de");
    check_secret(&vault, &server, "smtp-pw-of-a",
                 "an SMTP password: smtp://HOST");
    snprintf(server.user, sizeof server.user, "nobody@example.de");
    CTUI_TEST_ASSERT(ctui_wm_mail_vault_find(&vault, &server) < 0,
                     "another user: nothing");
    CTUI_TEST_ASSERT(ctui_wm_mail_vault_find(&vault, &account[2].in) < 0,
                     "a server with no saved login: nothing");
  }

  ctui_wm_mail_vault_close(&vault);

  snprintf(dir, sizeof dir, "%s/locked", g_root);
  mkdir(dir, 0700);
  CTUI_TEST_ASSERT(make_profile(dir, "sesame") == 0,
                   "a profile with a primary password made");
  CTUI_TEST_ASSERT(ctui_wm_mail_vault_open(&vault, &OPS, dir, NULL, g_err,
                                           sizeof g_err) == 1,
                   "without the password: asks for it");
  CTUI_TEST_ASSERT(ctui_wm_mail_vault_open(&vault, &OPS, dir, "wrong", g_err,
                                           sizeof g_err) == -1 &&
                       strstr(g_err, "wrong"),
                   "a wrong password: refused");
  CTUI_TEST_ASSERT(ctui_wm_mail_vault_open(&vault, &OPS, dir, "sesame", g_err,
                                           sizeof g_err) == 0,
                   "the right one: open");

  if (count == 3 && vault.n == 5) {
    check_secret(&vault, &account[1].in, "pw-of-a", "decrypted once unlocked");
  }

  ctui_wm_mail_vault_close(&vault);

  CTUI_TEST_ASSERT(ctui_wm_mail_vault_open(&vault, &OPS, g_root, NULL, g_err,
                                           sizeof g_err) == -1 &&
                       strstr(g_err, "key4.db"),
                   "no key database: refused, with why");
  CTUI_TEST_ASSERT(!ctui_wm_moz_keydb_decrypt("AAAA", g_err, sizeof g_err),
                   "nothing open: no decrypting");
  free(account);
}

static void test_imap_parse(void) {
  CTUI_WM_IMAP_RESP resp;
  const char *greeting =
      "* OK [CAPABILITY IMAP4rev1 SASL-IR AUTH=PLAIN] Ready.";

  CTUI_TEST_ASSERT(ctui_wm_imap_parse(greeting, strlen(greeting), &resp, g_err,
                                      sizeof g_err) == 0 &&
                       !strcmp(resp.tag, "*") && !strcmp(resp.status, "OK") &&
                       resp.code.n == 4 &&
                       ctui_wm_imap_is(&resp.code.items[3], "auth=plain") &&
                       !strcmp(resp.text, "Ready."),
                   "a greeting: status, [code] as a list, text");
  ctui_wm_imap_free(&resp);

  const char *fetch_line =
      "* 12 FETCH (UID 345 FLAGS (\\Seen $Junk) "
      "BODY[HEADER.FIELDS (FROM SUBJECT)] {15}\r\n"
      "From: a\r\n\0x\r\n\r\n ENVELOPE (NIL \"q \\\"x\\\" \\\\\"))";
  size_t file_len =
      strlen(fetch_line) + 1 + strlen(fetch_line + strlen(fetch_line) + 1);

  CTUI_TEST_ASSERT(ctui_wm_imap_parse(fetch_line, file_len, &resp, g_err,
                                      sizeof g_err) == 0 &&
                       !resp.status[0] && resp.data.n == 3 &&
                       ctui_wm_imap_num(&resp.data.items[0]) == 12 &&
                       ctui_wm_imap_is(&resp.data.items[1], "FETCH"),
                   "a FETCH: number, name, its list (%s)", g_err);
  if (resp.data.n == 3) {
    const CTUI_WM_IMAP_VAL *item = &resp.data.items[2];
    const CTUI_WM_IMAP_VAL *h =
        ctui_wm_imap_item(item, "BODY[HEADER.FIELDS (FROM SUBJECT)]");
    const CTUI_WM_IMAP_VAL *fl2 = ctui_wm_imap_item(item, "FLAGS");
    const CTUI_WM_IMAP_VAL *env = ctui_wm_imap_item(item, "ENVELOPE");

    CTUI_TEST_ASSERT(ctui_wm_imap_num(ctui_wm_imap_item(item, "uid")) == 345,
                     "an item by name, any case");
    CTUI_TEST_ASSERT(fl2 && fl2->kind == CTUI_WM_IMAP_LIST && fl2->n == 2 &&
                         ctui_wm_imap_is(&fl2->items[0], "\\Seen"),
                     "flags: a list of atoms");
    CTUI_TEST_ASSERT(h && h->kind == CTUI_WM_IMAP_STRING && h->len == 15 &&
                         h->s[9] == '\0' && !memcmp(h->s + 10, "x\r\n\r\n", 5),
                     "a section name with spaces in its brackets; a literal "
                     "with a NUL, counted");
    CTUI_TEST_ASSERT(env && env->n == 2 &&
                         env->items[0].kind == CTUI_WM_IMAP_NIL &&
                         !strcmp(env->items[1].s, "q \"x\" \\"),
                     "NIL, a quoted string's escapes");
  }

  ctui_wm_imap_free(&resp);

  const char *text = "a1 OK done";
  CTUI_TEST_ASSERT(
      ctui_wm_imap_parse(text, strlen(text), &resp, g_err, sizeof g_err) == 0 &&
          resp.code.kind == CTUI_WM_IMAP_LIST && !resp.code.n &&
          resp.data.kind == CTUI_WM_IMAP_LIST && !resp.data.n,
      "no code, no data: empty lists (fuzz-found: they were "
      "text-less atoms)");
  ctui_wm_imap_free(&resp);
  text = "a7 NO [AUTHENTICATIONFAILED] Invalid (credentials";
  CTUI_TEST_ASSERT(
      ctui_wm_imap_parse(text, strlen(text), &resp, g_err, sizeof g_err) == 0 &&
          !strcmp(resp.tag, "a7") && !strcmp(resp.status, "NO") &&
          !strcmp(resp.text, "Invalid (credentials"),
      "a tagged NO: its text as it is (a paren in it)");
  ctui_wm_imap_free(&resp);
  text = "+ eyJzdGF0dXMiOiI0MDAifQ==";
  CTUI_TEST_ASSERT(
      ctui_wm_imap_parse(text, strlen(text), &resp, g_err, sizeof g_err) == 0 &&
          !strcmp(resp.tag, "+") &&
          !strcmp(resp.text, "eyJzdGF0dXMiOiI0MDAifQ=="),
      "a continuation: its text");
  ctui_wm_imap_free(&resp);
  text = "* STATUS \"Sent Items\" (MESSAGES 231 UNSEEN 0 UIDNEXT 44292)";
  CTUI_TEST_ASSERT(
      ctui_wm_imap_parse(text, strlen(text), &resp, g_err, sizeof g_err) == 0 &&
          resp.data.n == 3 &&
          !strcmp(ctui_wm_imap_str(&resp.data.items[1]), "Sent Items") &&
          ctui_wm_imap_num(ctui_wm_imap_item(&resp.data.items[2], "UIDNEXT")) ==
              44292,
      "a STATUS: its mailbox and counts");
  ctui_wm_imap_free(&resp);

  char nested[80] = "* ";
  memset(nested + 2, '(', 35);
  memset(nested + 37, ')', 35);
  nested[72] = '\0';
  const char *bad[] = {"",
                       "* 1 FETCH (UID 1",
                       "* 1 FETCH (BODY[] {5}\r\nabc)",
                       "* 1 FETCH ({x}\r\n)",
                       "* 1 FETCH (\"open",
                       "* 1 FETCH (BODY[HEADER x)",
                       nested,
                       " OK"};

  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    g_err[0] = '\0';
    CTUI_TEST_ASSERT(ctui_wm_imap_parse(bad[i], strlen(bad[i]), &resp, g_err,
                                        sizeof g_err) != 0 &&
                         g_err[0],
                     "refused, with why: %.24s", bad[i]);
  }

  /* fuzz-found: a '[' deep in a response looked for its ']' past the end */
  char deep[] = "* 1 FETCH (UID 1 BODY[";
  char *heap = malloc(sizeof deep - 1);

  memcpy(heap, deep, sizeof deep - 1);
  CTUI_TEST_ASSERT(ctui_wm_imap_parse(heap, sizeof deep - 1, &resp, g_err,
                                      sizeof g_err) != 0,
                   "a '[' without its ']' at the end: refused, nothing read "
                   "past it (SAN=1)");
  free(heap);
  CTUI_TEST_ASSERT(ctui_wm_imap_literal("* 1 FETCH (BODY[] {123}", 23) == 123 &&
                       ctui_wm_imap_literal("a1 APPEND x {5+}", 16) == 5 &&
                       ctui_wm_imap_literal("* OK {}", 7) == -1 &&
                       ctui_wm_imap_literal("}", 1) == -1,
                   "a line ending in a literal's count");
  CTUI_BUF buf = {0};

  CTUI_TEST_ASSERT(ctui_wm_imap_quote(&buf, "INBOX") == 0 &&
                       ctui_wm_imap_quote(&buf, " a\"b\\") == 0 &&
                       ctui_wm_imap_quote(&buf, "nil") == 0 &&
                       ctui_wm_imap_quote(&buf, "") == 0 &&
                       !strcmp(buf.s, "INBOX\" a\\\"b\\\\\"\"nil\"\"\""),
                   "quoting: an atom as it is, the rest quoted (%s)",
                   buf.s ? buf.s : "");
  CTUI_TEST_ASSERT(ctui_wm_imap_quote(&buf, "a\r\nb") != 0 &&
                       ctui_wm_imap_quote(&buf, "\xc3\xa4") != 0,
                   "a line break or 8-bit: needs a literal");
  free(buf.s);
}

static void test_b64(void) {
  char *end = ctui_wm_mail_b64_encode("\0user\0pw", 8);
  CTUI_TEST_ASSERT(end && !strcmp(end, "AHVzZXIAcHc="), "encoded, padded (%s)",
                   end ? end : "NULL");
  unsigned char out[16];
  size_t len = ctui_wm_mail_b64_decode("AHVz ZXIA\r\ncHc", 14, out);

  CTUI_TEST_ASSERT(len == 8 && !memcmp(out, "\0user\0pw", 8),
                   "decoded: whitespace skipped, padding optional");
  len = ctui_wm_mail_b64_decode("YWJj*ZGVm", 9, out);
  CTUI_TEST_ASSERT(len == 3 && !memcmp(out, "abc", 3), "a stray byte stops it");
  free(end);
}

/* --- servers on 127.0.0.1, one connection each --- */

static void test_imapc(void) {
  int port;
  CTUI_WM_IMAPC imapc;
  CTUI_WM_IMAPC_STATUS st;
  /* PLAIN with SASL-IR, a STATUS with an unrelated untagged EXISTS, LOGOUT */
  const STEP plain[] = {
      {"AUTHENTICATE PLAIN AGFAZXhhbXBsZS5kZQBzZWNyZXQ=",
       "$ OK [CAPABILITY IMAP4rev1 IDLE] Logged in\r\n"},
      {"STATUS INBOX (MESSAGES UNSEEN UIDNEXT UIDVALIDITY)",
       "* 3 EXISTS\r\n* STATUS INBOX (MESSAGES 17 UNSEEN 4 UIDNEXT 90 "
       "UIDVALIDITY 7)\r\n$ OK done\r\n"},
      {"LOGOUT", "* BYE bye\r\n$ OK\r\n"},
  };
  pid_t pid = imap_server(
      "* OK [CAPABILITY IMAP4rev1 SASL-IR AUTH=PLAIN AUTH=LOGIN] hi", plain, 3,
      &port);
  int ok = ctui_wm_imapc_open(&imapc, "127.0.0.1", port, CTUI_WM_MAIL_TLS_NONE,
                              5000, g_err, sizeof g_err) == 0;

  CTUI_TEST_ASSERT(ok && ctui_wm_imapc_has(&imapc, "sasl-ir") &&
                       ctui_wm_imapc_has(&imapc, "AUTH=PLAIN") &&
                       !ctui_wm_imapc_has(&imapc, "AUTH"),
                   "open: the greeting's capabilities, whole words (%s)",
                   g_err);
  if (ok) {
    CTUI_TEST_ASSERT(ctui_wm_imapc_login(&imapc, CTUI_WM_MAIL_AUTH_PASSWORD,
                                         "a@example.de", "secret", g_err,
                                         sizeof g_err) == 0 &&
                         ctui_wm_imapc_has(&imapc, "IDLE"),
                     "a password: AUTHENTICATE PLAIN in one line; the OK's "
                     "capabilities taken (%s)",
                     g_err);
    CTUI_TEST_ASSERT(
        ctui_wm_imapc_status(&imapc, "INBOX", &st, g_err, sizeof g_err) == 0 &&
            st.messages == 17 && st.unseen == 4 && st.uidnext == 90 &&
            st.uidvalidity == 7,
        "STATUS: its counts, past another untagged response");
    ctui_wm_imapc_close(&imapc);
  }

  CTUI_TEST_ASSERT(server_status(pid) == 0,
                   "the server got every command as expected");

  /* no SASL-IR: XOAUTH2 after a "+"; refused: its JSON "+" answered with
   * an empty line, then NO */
  const STEP oauth[] = {
      {"CAPABILITY", "* CAPABILITY IMAP4rev1 AUTH=XOAUTH2\r\n$ OK\r\n"},
      {"AUTHENTICATE XOAUTH2", "+ \r\n"},
      {"dXNlcj1tZUBvdXRsb29rLnRlc3QBYXV0aD1CZWFyZXIgdG9rMQEB",
       "+ eyJzdGF0dXMiOiI0MDAifQ==\r\n"},
      {"", "$ NO AUTHENTICATE failed.\r\n"},
      {"LOGOUT", "* BYE\r\n$ OK\r\n"},
  };
  pid = imap_server("* OK hi", oauth, 5, &port);
  ok = ctui_wm_imapc_open(&imapc, "127.0.0.1", port, CTUI_WM_MAIL_TLS_NONE,
                          5000, g_err, sizeof g_err) == 0;
  CTUI_TEST_ASSERT(ok, "open: no capabilities in the greeting, so asked");

  if (ok) {
    g_err[0] = '\0';
    CTUI_TEST_ASSERT(ctui_wm_imapc_login(&imapc, CTUI_WM_MAIL_AUTH_OAUTH2,
                                         "me@outlook.test", "tok1", g_err,
                                         sizeof g_err) != 0 &&
                         strstr(g_err, "AUTHENTICATE failed"),
                     "a refused token: the server's words (%s)", g_err);
    ctui_wm_imapc_close(&imapc);
  }

  CTUI_TEST_ASSERT(server_status(pid) == 0,
                   "XOAUTH2 without SASL-IR, then the error answered");

  /* no AUTH=PLAIN: LOGIN, quoted */
  const STEP login[] = {
      {"LOGIN a@example.de \"p w\\\"x\"", "$ OK [CAPABILITY IMAP4rev1] ok\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  pid = imap_server("* OK [CAPABILITY IMAP4rev1] hi", login, 2, &port);
  ok = ctui_wm_imapc_open(&imapc, "127.0.0.1", port, CTUI_WM_MAIL_TLS_NONE,
                          5000, g_err, sizeof g_err) == 0;

  if (ok) {
    CTUI_TEST_ASSERT(ctui_wm_imapc_login(&imapc, CTUI_WM_MAIL_AUTH_PASSWORD,
                                         "a@example.de", "p w\"x", g_err,
                                         sizeof g_err) == 0,
                     "no AUTH=PLAIN: LOGIN with the password quoted");
    ctui_wm_imapc_close(&imapc);
  }

  CTUI_TEST_ASSERT(server_status(pid) == 0, "LOGIN as expected");

  /* a literal across lines; a BYE mid-command */
  const STEP lit[] = {
      {"CAPABILITY", "* CAPABILITY IMAP4rev1\r\n$ OK\r\n"},
      {"NOOP", "* 1 FETCH (BODY[] {7}\r\nab\r\ncd FLAGS ())\r\n"
               "* BYE shutting down\r\n"},
  };
  pid = imap_server("* OK hi", lit, 2, &port);
  ok = ctui_wm_imapc_open(&imapc, "127.0.0.1", port, CTUI_WM_MAIL_TLS_NONE,
                          5000, g_err, sizeof g_err) == 0;

  if (ok) {
    CTUI_TEST_ASSERT(ctui_wm_imapc_cmd(&imapc, g_err, sizeof g_err, "NOOP") !=
                             0 &&
                         strstr(g_err, "hung up"),
                     "a literal read whole, then a BYE ends the command");
    ctui_wm_imapc_close(&imapc);
  }

  server_status(pid);

  CTUI_TEST_ASSERT(ctui_wm_imapc_open(&imapc, "127.0.0.1", 1,
                                      CTUI_WM_MAIL_TLS_NONE, 2000, g_err,
                                      sizeof g_err) != 0 &&
                       g_err[0],
                   "nothing listening: refused, with why");
}

static void test_header_text(void) {
  static const struct {
    const char *in, *want, *what;
  } cases[] = {
      {"plain  words\r\n\tfolded", "plain words folded", "unfolded"},
      {"=?UTF-8?B?R3LDvMOfZQ==?=", "Grüße", "B"},
      {"=?iso-8859-1?q?M=FCnchen_Stadt?=", "München Stadt", "Q, latin-1"},
      {"=?UTF-8?Q?a?= =?UTF-8?Q?b?=", "ab", "space between two words dropped"},
      {"Re: =?utf-8?b?w6Q=?= x", "Re: ä x", "raw text around a word"},
      {"=?UTF-8?B?w6A=?==?UTF-8?B?4oKs?=", "à€", "adjacent, no space"},
      {"=?UTF-8?B?4g==?= =?UTF-8?B?gqw=?=", "€", "a character split in two"},
      {"=?UTF-8*de?Q?Hallo?=", "Hallo", "RFC 2231 language"},
      {"=?UTF-8?X?nope?= =?bad", "=?UTF-8?X?nope?= =?bad", "not words"},
      {"=?UTF-8?Q?bell=07esc=1B[31m?=", "bell esc [31m", "controls: spaces"},
      {"=?UTF-8?B?wp8=?=x", "x", "a C1 control dropped"},
      {"", "", "empty"},
  };
  for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
    CTUI_BUF buf = {0};
    ctui_wm_mail_header_text(cases[i].in, strlen(cases[i].in), &buf);
    const char *got = buf.s ? buf.s : "";

    CTUI_TEST_ASSERT(!strcmp(got, cases[i].want),
                     "header text, %s: \"%s\" (want \"%s\")", cases[i].what,
                     got, cases[i].want);
    free(buf.s);
  }
}

static void test_imapc_mailbox(void) {
  int port;
  CTUI_WM_IMAPC imapc;
  const STEP steps[] = {
      {"CAPABILITY", "* CAPABILITY IMAP4rev1 IDLE\r\n$ OK\r\n"},
      {"EXAMINE INBOX",
       "* 12 EXISTS\r\n* 0 RECENT\r\n* OK [UIDVALIDITY 7] v\r\n"
       "* OK [UIDNEXT 55] n\r\n$ OK [READ-ONLY] done\r\n"},
      {"UID SEARCH UNSEEN", "* SEARCH 50 3 41\r\n$ OK\r\n"},
      {"UID FETCH 50,41 (UID ENVELOPE)",
       "* 11 FETCH (UID 50 ENVELOPE (\"d\" \"=?UTF-8?Q?Gr=C3=BC=C3=9Fe?=\" "
       "((\"=?UTF-8?B?SsO8cmdlbg==?=\" NIL \"j\" \"example.de\")) NIL NIL "
       "NIL NIL NIL NIL \"<m@x>\"))\r\n"
       "* 9 FETCH (ENVELOPE (NIL NIL ((NIL NIL \"bob\" \"b.test\")) NIL NIL NIL "
       "NIL NIL NIL NIL) UID 41)\r\n$ OK\r\n"},
      {"IDLE", "+ idling\r\n* OK Still here\r\n~* 13 EXISTS\r\n"},
      {"DONE", "* 1 EXPUNGE\r\n$ OK IDLE done\r\n"},
      {"IDLE", "+ idling\r\n"},
      {"DONE", "$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  int n_steps = (int)(sizeof steps / sizeof *steps);
  pid_t pid = imap_server("* OK hi", steps, n_steps, &port);

  if (ctui_wm_imapc_open(&imapc, "127.0.0.1", port, CTUI_WM_MAIL_TLS_NONE, 5000,
                         g_err, sizeof g_err) != 0) {
    CTUI_TEST_ASSERT(0, "open (%s)", g_err);
    server_status(pid);
    return;
  }

  CTUI_WM_IMAPC_STATUS st;
  CTUI_TEST_ASSERT(
      ctui_wm_imapc_examine(&imapc, "INBOX", &st, g_err, sizeof g_err) == 0 &&
          st.messages == 12 && st.uidnext == 55 && st.uidvalidity == 7 &&
          st.unseen == -1,
      "EXAMINE: EXISTS, UIDNEXT and UIDVALIDITY from its responses");

  unsigned *uids;
  int count;
  CTUI_TEST_ASSERT(ctui_wm_imapc_search(&imapc, "UNSEEN", &uids, &count, g_err,
                                        sizeof g_err) == 0 &&
                       count == 3 && uids[0] == 3 && uids[1] == 41 &&
                       uids[2] == 50,
                   "UID SEARCH: the UIDs, sorted");
  free(uids);
  CTUI_WM_IMAPC_ENVELOPE env[2];
  int got = 0;
  unsigned want[] = {50, 41};
  int ok = ctui_wm_imapc_envelopes(&imapc, want, 2, env, &got, g_err,
                                   sizeof g_err) == 0 &&
           got == 2;

  CTUI_TEST_ASSERT(ok && env[0].uid == 50 && !strcmp(env[0].from, "Jürgen") &&
                       !strcmp(env[0].subject, "Grüße"),
                   "envelopes: the sender's name and subject decoded");
  CTUI_TEST_ASSERT(ok && env[1].uid == 41 &&
                       !strcmp(env[1].from, "bob@b.test") && !env[1].subject[0],
                   "envelopes: no name -> the address; UID after ENVELOPE");
  CTUI_TEST_ASSERT(ctui_wm_imapc_idle_begin(&imapc, g_err, sizeof g_err) == 0,
                   "IDLE: the server's + taken");
  long started = cserve_net_now();
  int rc =
      ctui_wm_imapc_idle_wait(&imapc, -1, started + 3000, g_err, sizeof g_err);

  CTUI_TEST_ASSERT(rc == 1 && cserve_net_now() - started >= 150,
                   "IDLE: the keepalive skipped, the pushed EXISTS wakes it");
  CTUI_TEST_ASSERT(ctui_wm_imapc_idle_done(&imapc, g_err, sizeof g_err) == 0,
                   "DONE: read up to IDLE's OK, past an EXPUNGE");
  int pfd[2];

  CTUI_TEST_ASSERT(pipe(pfd) == 0, "a pipe");
  ctui_wm_imapc_idle_begin(&imapc, g_err, sizeof g_err);
  started = cserve_net_now();
  rc = ctui_wm_imapc_idle_wait(&imapc, pfd[0], started + 150, g_err,
                               sizeof g_err);
  CTUI_TEST_ASSERT(rc == 0 && cserve_net_now() - started >= 150,
                   "IDLE: nothing until the time's up -> 0");
  (void)!write(pfd[1], "c", 1);
  rc = ctui_wm_imapc_idle_wait(&imapc, pfd[0], cserve_net_now() + 3000, g_err,
                               sizeof g_err);
  CTUI_TEST_ASSERT(rc == 2, "IDLE: the wake fd -> 2");
  close(pfd[0]);
  close(pfd[1]);
  /* close ends the IDLE itself, then LOGOUT */
  ctui_wm_imapc_close(&imapc);
  CTUI_TEST_ASSERT(server_status(pid) == 0,
                   "the server got every command as expected");
}

/* --- the watcher --- */

typedef struct {
  CTUI_WM_MAIL_WATCH *w;
  CTUI_WM_MAIL_WATCH_EVENT ev[16];
  int n;
  int quit_on; /* poke 'q' at this event kind */
} WATCHED;

static void on_watch(const CTUI_WM_MAIL_WATCH_EVENT *event, void *ctx) {
  WATCHED *watched = ctx;
  if (watched->n < 16) {
    watched->ev[watched->n++] = *event;
  }

  if (event->kind == watched->quit_on) {
    ctui_wm_mail_watch_poke(watched->w, 'q');
  }
}

static void watch_account(CTUI_WM_MAIL_ACCOUNT *account, int port) {
  memset(account, 0, sizeof *account);
  snprintf(account->id, sizeof account->id, "account1");
  snprintf(account->in.type, sizeof account->in.type, "imap");
  snprintf(account->in.host, sizeof account->in.host, "127.0.0.1");
  snprintf(account->in.user, sizeof account->in.user, "a@example.de");
  account->in.port = port;
  account->in.tls = CTUI_WM_MAIL_TLS_NONE;
  account->in.auth = CTUI_WM_MAIL_AUTH_PASSWORD;
}

static void test_watch(void) {
  int port;
  /* the first look: 2 unseen, nothing new; then 11 pushed mid-IDLE */
  const STEP steps[] = {
      {"LOGIN a@example.de secret", "$ OK [CAPABILITY IMAP4rev1 IDLE] in\r\n"},
      {"EXAMINE INBOX", "* 3 EXISTS\r\n* OK [UIDVALIDITY 7] v\r\n"
                        "* OK [UIDNEXT 11] n\r\n$ OK\r\n"},
      {"UID SEARCH UNSEEN", "* SEARCH 8 10\r\n$ OK\r\n"},
      {"IDLE", "+ idling\r\n~* 4 EXISTS\r\n"},
      {"DONE", "$ OK\r\n"},
      {"UID SEARCH UNSEEN", "* SEARCH 8 10 11\r\n$ OK\r\n"},
      {"UID FETCH 11 (UID ENVELOPE)",
       "* 4 FETCH (UID 11 ENVELOPE (NIL \"hello\" ((\"Ann\" NIL \"a\" "
       "\"x.de\")) NIL NIL NIL NIL NIL NIL NIL))\r\n$ OK\r\n"},
      {"IDLE", "+ idling\r\n"},
      {"DONE", "$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  pid_t pid = imap_server("* OK [CAPABILITY IMAP4rev1] hi", steps,
                          (int)(sizeof steps / sizeof *steps), &port);
  CTUI_WM_MAIL_ACCOUNT mail_account;
  watch_account(&mail_account, port);

  CTUI_WM_MAIL_WATCH w = {
      .a = &mail_account, .index = 2, .secret = "secret", .timeout_ms = 5000};
  WATCHED watched = {.w = &w, .quit_on = CTUI_WM_MAIL_WATCH_NEW};

  w.report = on_watch;
  w.ud = &watched;
  CTUI_TEST_ASSERT(ctui_wm_mail_watch_init(&w) == 0, "watch: init");
  ctui_wm_mail_watch_run(&w);
  CTUI_TEST_ASSERT(server_status(pid) == 0,
                   "watch: login, EXAMINE, SEARCH, IDLE, the push, SEARCH, "
                   "FETCH, IDLE, quit");
  CTUI_TEST_ASSERT(watched.n == 4, "watch: 4 events (%d)", watched.n);

  if (watched.n == 4) {
    CTUI_TEST_ASSERT(watched.ev[0].kind == CTUI_WM_MAIL_WATCH_COUNTS &&
                         watched.ev[0].unseen == 2 &&
                         watched.ev[0].messages == 3 && watched.ev[0].idle &&
                         watched.ev[0].account == 2,
                     "watch: the first look's counts, nothing new");
    CTUI_TEST_ASSERT(watched.ev[1].kind == CTUI_WM_MAIL_WATCH_COUNTS &&
                         watched.ev[1].unseen == 3 &&
                         watched.ev[1].messages == 4,
                     "watch: after the push, EXISTS counted");
    CTUI_TEST_ASSERT(watched.ev[2].kind == CTUI_WM_MAIL_WATCH_NEW &&
                         watched.ev[2].fresh == 1 &&
                         watched.ev[2].n_mail == 1 &&
                         watched.ev[2].mail[0].uid == 11 &&
                         !strcmp(watched.ev[2].mail[0].from, "Ann") &&
                         !strcmp(watched.ev[2].mail[0].subject, "hello"),
                     "watch: the new one's sender and subject");
    CTUI_TEST_ASSERT(watched.ev[3].kind == CTUI_WM_MAIL_WATCH_STOPPED,
                     "watch: stopped after the poke");
  }

  ctui_wm_mail_watch_free(&w);

  /* refused, then nothing listening: errors with a doubling backoff, until
   * the poke */
  const STEP refuse[] = {
      {"LOGIN a@example.de secret", "$ NO [AUTHENTICATIONFAILED] nope\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  pid = imap_server("* OK [CAPABILITY IMAP4rev1] hi", refuse, 2, &port);
  watch_account(&mail_account, port);
  w = (CTUI_WM_MAIL_WATCH){.a = &mail_account,
                           .secret = "secret",
                           .timeout_ms = 2000,
                           .backoff_ms = 100,
                           .backoff_max_ms = 150};
  watched = (WATCHED){.w = &w, .quit_on = -1};
  w.report = on_watch;
  w.ud = &watched;
  ctui_wm_mail_watch_init(&w);
  pthread_t thread;
  pthread_create(&thread, NULL, ctui_wm_mail_watch_run, &w);
  usleep(600000);
  ctui_wm_mail_watch_poke(&w, 'q');
  pthread_join(thread, NULL);
  server_status(pid);
  CTUI_TEST_ASSERT(
      watched.n >= 4 && watched.ev[0].kind == CTUI_WM_MAIL_WATCH_ERROR &&
          strstr(watched.ev[0].err, "nope") && watched.ev[0].retry_ms == 100 &&
          watched.ev[1].kind == CTUI_WM_MAIL_WATCH_ERROR &&
          watched.ev[1].retry_ms == 150 && watched.ev[2].retry_ms == 150,
      "watch: the server's why, retried after 100, 150, 150 ms");
  CTUI_TEST_ASSERT(watched.n > 0 && watched.ev[watched.n - 1].kind ==
                                        CTUI_WM_MAIL_WATCH_STOPPED,
                   "watch: a poke ends the backoff at once");
  ctui_wm_mail_watch_free(&w);
}

/* a token endpoint: one POST read, checked for want in its body, reply
 * sent. Exit status 0 if the body had it */
static pid_t token_server(const char *want, const char *reply, int *port) {
  int listen_fd = listener(port);
  if (listen_fd < 0) {
    return -1;
  }

  pid_t pid = fork();
  if (pid != 0) {
    close(listen_fd);
    return pid;
  }

  alarm(10);
  int fd = accept(listen_fd, NULL, NULL);
  char line[4096];
  size_t len = 0;

  while (read_line(fd, line, sizeof line) == 0 && line[0]) {
    if (!strncasecmp(line, "Content-Length:", 15)) {
      len = (size_t)atol(line + 15);
    }
  }

  char body[4096] = "";
  size_t got = 0;

  while (got < len && got + 1 < sizeof body) {
    ssize_t got_len = read(fd, body + got, len - got);
    if (got_len <= 0) {
      break;
    }

    got += (size_t)got_len;
  }

  body[got] = '\0';
  dprintf(fd,
          "HTTP/1.1 %s\r\nContent-Type: application/json\r\n"
          "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
          strstr(reply, "error") ? "400 Bad Request" : "200 OK", strlen(reply),
          reply);
  close(fd);
  _exit(strstr(body, want) ? 0 : 1);
}

/* made up, shaped like Thunderbird's OAuth2Providers.sys.mjs (its ids are
 * never in this repo: oauth.h) */
static const char MJS[] =
    "/**\n * @property {string} [clientSecret] - \"Secret\" { not here\n */\n"
    "var kHostnames = new Map([\n"
    "  [\"imap.gmail.com\", { issuer: \"accounts.google.com\" }],\n"
    "]);\n"
    "var kIssuers = new Map([\n"
    "  [\n    \"accounts.google.com\",\n    {\n"
    "      name: \"accounts.google.com\",\n      builtIn: true,\n"
    "      clientId:\n        \"g-id.apps.example\",\n"
    "      clientSecret: \"g-secret\", // a comment } with a brace\n"
    "      authorizationEndpoint: `https://g.example/auth`,\n"
    "    },\n  ],\n"
    "  [\n    \"o2.mail.ru\",\n    { name: \"o2.mail.ru\", clientId: \"x\", "
    "clientSecret: \"y\" },\n  ],\n"
    "  [\n    \"login.microsoftonline.com\",\n    {\n"
    "      name: \"login.microsoftonline.com\",\n"
    "      clientId: \"ms-id\", // Application (client) ID\n"
    "      tokenEndpoint: `https://login.example/token`,\n    },\n  ],\n"
    "]);\n";

/* a zip of one member, deflated (ctui's zlib compressor, its frame
 * cut) or stored: a new buffer, its length into *len */
static unsigned char *one_member_zip(const char *name, const char *text,
                                     int deflated, size_t *len) {
  size_t text_len = strlen(text);
  size_t nl = strlen(name);
  size_t zip_len = 0;
  unsigned char *z = deflated
                         ? ctui_deflate_compress((const unsigned char *)text,
                                                 text_len, &zip_len)
                         : NULL;
  const unsigned char *data = deflated ? z + 2 : (const unsigned char *)text;
  size_t dir_len = deflated ? zip_len - 6 : text_len;
  unsigned char *out = calloc(1, 30 + nl + dir_len + 46 + nl + 22);
  unsigned char *bytes = out;
#define W16(value)                                                             \
  (bytes[0] = (unsigned char)(value),                                          \
   bytes[1] = (unsigned char)((value) >> 8), bytes += 2)
#define W32(value) (W16((value) & 0xffff), W16((unsigned)(value) >> 16))
  W32(0x04034b50);
  W16(20);
  W16(0);
  W16(deflated ? 8 : 0);
  W32(0);
  W32(0);
  W32(dir_len);
  W32(text_len);
  W16(nl);
  W16(0);
  memcpy(bytes, name, nl);
  bytes += nl;
  memcpy(bytes, data, dir_len);
  bytes += dir_len;
  size_t code_len = (size_t)(bytes - out);

  W32(0x02014b50);
  W16(20);
  W16(20);
  W16(0);
  W16(deflated ? 8 : 0);
  W32(0);
  W32(0);
  W32(dir_len);
  W32(text_len);
  W16(nl);
  W16(0);
  W16(0);
  W16(0);
  W16(0);
  W32(0);
  W32(0);
  memcpy(bytes, name, nl);
  bytes += nl;
  size_t cds = (size_t)(bytes - out) - code_len;

  W32(0x06054b50);
  W16(0);
  W16(0);
  W16(1);
  W16(1);
  W32(cds);
  W32(code_len);
  W16(0);
#undef W32
#undef W16
  free(z);
  *len = (size_t)(bytes - out);

  return out;
}

static void test_oauth_clients(void) {
  const CTUI_WM_MAIL_OAUTH *oauth = ctui_wm_mail_oauth_for("imap.gmail.com");
  const CTUI_WM_MAIL_OAUTH *ms =
      ctui_wm_mail_oauth_for("outlook.office365.com");

  CTUI_TEST_ASSERT(ctui_wm_mail_oauth_clients(MJS) >= 2 &&
                       !strcmp(oauth->client_id, "g-id.apps.example") &&
                       !strcmp(oauth->client_secret, "g-secret") &&
                       !strcmp(ms->client_id, "ms-id") && !ms->client_secret[0],
                   "the module's ids: Google's id and secret (across a line, "
                   "past a comment's brace), Microsoft's id, no secret");
  CTUI_TEST_ASSERT(ctui_wm_mail_oauth_clients("var x = { name: \"other\" };") ==
                           0 &&
                       !oauth->client_id[0] && !ms->client_id[0],
                   "a module without them: every id cleared");
  char *form = ctui_wm_mail_oauth_form(ms, "r", "");
  char *access = NULL;
  char err[256] = "";
  int exp;
  int rot;
  CTUI_TEST_ASSERT(ctui_wm_mail_oauth_refresh(ms, "r", "s", 100, &access, &exp,
                                              &rot, err, sizeof err) == -1 &&
                       strstr(err, "no client id"),
                   "no id read: refreshing says so, nothing sent (%s)", err);
  free(form);

  /* omni.ja: a zip, the module stored (as Thunderbird ships it) or deflated */
  for (int domain_at = 0; domain_at < 2; domain_at++) {
    size_t zip_len;
    size_t got;
    unsigned char *z = one_member_zip("modules/OAuth2Providers.sys.mjs", MJS,
                                      domain_at, &zip_len);
    char *text = ctui_wm_mail_zip_member(
        z, zip_len, "modules/OAuth2Providers.sys.mjs", 1 << 20, &got);

    CTUI_TEST_ASSERT(text && got == strlen(MJS) && !strcmp(text, MJS),
                     "zip member read back (%s)",
                     domain_at ? "deflated" : "stored");
    free(text);
    CTUI_TEST_ASSERT(
        !ctui_wm_mail_zip_member(z, zip_len, "modules/other", 1 << 20, &got) &&
            !ctui_wm_mail_zip_member(z, zip_len,
                                     "modules/OAuth2Providers."
                                     "sys.mjs",
                                     16, &got) &&
            !ctui_wm_mail_zip_member(z, zip_len - 1,
                                     "modules/OAuth2Providers."
                                     "sys.mjs",
                                     1 << 20, &got),
        "missing, too big, cut short: NULL (%d)", domain_at);

    if (domain_at == 0) {
      char dir[128];
      char path[200];
      char prof[128];

      snprintf(dir, sizeof dir, "%s/tbapp", g_root);
      snprintf(prof, sizeof prof, "%s/tbprof", g_root);
      mkdir(dir, 0700);
      mkdir(prof, 0700);
      snprintf(path, sizeof path, "%s/omni.ja", dir);
      FILE *file = fopen(path, "wb");

      CTUI_TEST_ASSERT(file && fwrite(z, 1, zip_len, file) == zip_len,
                       "omni.ja written");
      if (file) {
        fclose(file);
      }

      snprintf(path, sizeof path, "%s/compatibility.ini", prof);
      file = fopen(path, "w");
      CTUI_TEST_ASSERT(file != NULL, "compatibility.ini written");

      if (file) {
        fprintf(file, "[Compatibility]\nLastVersion=1.0\nLastAppDir=%s\n", dir);
        fclose(file);
      }

      CTUI_TEST_ASSERT(ctui_wm_mail_oauth_load(prof, err, sizeof err) == 0 &&
                           !strcmp(ms->client_id, "ms-id"),
                       "a profile's install: its omni.ja's ids (%s)", err);
      snprintf(path, sizeof path, "%s/gone", g_root);
      CTUI_TEST_ASSERT(ctui_wm_mail_oauth_load(path, err, sizeof err) == -1 &&
                           strstr(err, "compatibility.ini"),
                       "no compatibility.ini: says so");
    }

    free(z);
  }
}

static void test_oauth_refresh(void) {
  const CTUI_WM_MAIL_OAUTH *ms =
      ctui_wm_mail_oauth_for("outlook.office365.com");
  ctui_wm_mail_oauth_clients(MJS);
  char *form = ctui_wm_mail_oauth_form(ms, "r+/=1", "a b");

  CTUI_TEST_ASSERT(form &&
                       !strcmp(form, "grant_type=refresh_token&client_id="
                                     "ms-id&"
                                     "refresh_token=r%2B%2F%3D1&scope=a%20b"),
                   "the refresh request, form-encoded; no secret for a "
                   "public client");
  free(form);

  char *access;
  int exp;
  int rot;
  CTUI_TEST_ASSERT(ctui_wm_mail_oauth_reply(
                       200,
                       "{\"access_token\":\"A\",\"expires_in\":3599,"
                       "\"refresh_token\":\"R2\",\"token_type\":\"Bearer\"}",
                       "R1", &access, &exp, &rot, g_err, sizeof g_err) == 0 &&
                       !strcmp(access, "A") && exp == 3599 && rot,
                   "a token, its lifetime, a new refresh token noticed");
  free(access);
  CTUI_TEST_ASSERT(ctui_wm_mail_oauth_reply(200, "{\"access_token\":\"A\"}",
                                            "R1", &access, &exp, &rot, g_err,
                                            sizeof g_err) == 0 &&
                       exp == 3600 && !rot,
                   "Google's way: no new refresh token; no lifetime: an hour");
  free(access);
  CTUI_TEST_ASSERT(
      ctui_wm_mail_oauth_reply(400,
                               "{\"error\":\"invalid_grant\",\"error_"
                               "description\":\"AADSTS70000: gone.\\r\\nTrace "
                               "ID: 1\"}",
                               "R1", &access, &exp, &rot, g_err,
                               sizeof g_err) != 0 &&
          !access &&
          !strcmp(g_err, "HTTP 400, invalid_grant: AADSTS70000: gone."),
      "an error: its code and first line (%s)", g_err);
  CTUI_TEST_ASSERT(ctui_wm_mail_oauth_reply(502, "<html>", "R1", &access, &exp,
                                            &rot, g_err, sizeof g_err) != 0 &&
                       strstr(g_err, "502"),
                   "not JSON: the status");

  /* end to end: a token from the endpoint, used for XOAUTH2 */
  int tport;
  int iport;
  char url[128];
  pid_t tpid =
      token_server("refresh_token=R1&scope=s1",
                   "{\"access_token\":\"AT\",\"expires_in\":60}", &tport);
  snprintf(url, sizeof url, "http://127.0.0.1:%d/token", tport);
  CTUI_WM_MAIL_OAUTH local = {"127.0.0.1", "local", url, "cid",
                              NULL,        "s1",    "s1"};
  const STEP steps[] = {
      /* user=u\1auth=Bearer AT\1\1 */
      {"AUTHENTICATE XOAUTH2 dXNlcj11AWF1dGg9QmVhcmVyIEFUAQE=",
       "$ OK [CAPABILITY IMAP4rev1] ok\r\n"},
      {"STATUS INBOX", "* STATUS INBOX (MESSAGES 5 UNSEEN 2)\r\n$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  pid_t ipid = imap_server(
      "* OK [CAPABILITY IMAP4rev1 SASL-IR AUTH=XOAUTH2] hi", steps, 3, &iport);
  CTUI_WM_MAIL_ACCOUNT account = {.id = "account1"};
  account.in = (CTUI_WM_MAIL_SERVER){.type = "imap",
                                     .host = "127.0.0.1",
                                     .port = iport,
                                     .tls = CTUI_WM_MAIL_TLS_NONE,
                                     .auth = CTUI_WM_MAIL_AUTH_OAUTH2,
                                     .user = "u"};
  CTUI_WM_MAIL_CHECK out;
  ctui_wm_mail_check(&account, "R1", "s1", &local, 5000, &out);
  CTUI_TEST_ASSERT(out.ok && out.refreshed && !out.rotated && out.unseen == 2 &&
                       out.messages == 5,
                   "check: token refreshed, XOAUTH2 with it, INBOX counted "
                   "(%s)",
                   out.err);
  CTUI_TEST_ASSERT(server_status(tpid) == 0 && server_status(ipid) == 0,
                   "both servers got what they should");

  tpid = token_server("", "{\"error\":\"invalid_grant\"}", &tport);
  snprintf(url, sizeof url, "http://127.0.0.1:%d/token", tport);
  ctui_wm_mail_check(&account, "R1", "s1", &local, 5000, &out);
  CTUI_TEST_ASSERT(!out.ok && !out.refreshed &&
                       strstr(out.err, "invalid_grant"),
                   "a refused refresh: no login tried, the provider's why");
  server_status(tpid);
}

int main(void) {
  ctui_log_init(E_ERR);
  snprintf(g_root, sizeof g_root, "/tmp/ctui-wm-mail-test-XXXXXX");
  CTUI_TEST_ASSERT(mkdtemp(g_root) != NULL, "scratch dir");
  test_prefs();
  test_accounts();
  test_oauth();
  test_profile();
  test_vault();
  test_imap_parse();
  test_b64();
  test_imapc();
  test_header_text();
  test_imapc_mailbox();
  test_watch();
  test_oauth_clients();
  test_oauth_refresh();
  char cmd[128];

  snprintf(cmd, sizeof cmd, "rm -rf %s", g_root);
  (void)!system(cmd);
  return ctui_test_summary();
}
