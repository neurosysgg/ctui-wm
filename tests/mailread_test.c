/* ctui-mail's reader (PLAN.md "ctui-mail", b1): bodies decoded
 * (quoted-printable, base64, charsets, format=flowed, RFC 2231 values),
 * dates read and shown, folder names (modified UTF-7) and LIST replies in
 * the reader's order, BODYSTRUCTURE's parts (what shows as HTML or plain
 * text, what's an attachment, file names), a message's list line and
 * headers from FETCH, the reader's IMAP commands against a scripted
 * server, and an account's session end to end: folders and their counts,
 * a refused folder, one opened, a push while it IDLEs; b2's header cache:
 * sequence sets, the header cache's files, a folder resynced from what's known
 * (QRESYNC, CONDSTORE, neither, a new UIDVALIDITY). */
#define _DEFAULT_SOURCE

#include "mail/folders.h"
#include "mail/hcache.h"
#include "mail/imapc.h"
#include "mail/mime.h"
#include "mail/msg.h"
#include "mail/parts.h"
#include "mail/remote.h"
#include "mail/session.h"

#include "ctui.h"
#include "ctui_test.h"
#include "imap_fake.h"

#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static char g_err[256];

static char *text_of(const char *enc, const char *charset, int flowed,
                     int delsp, const char *text) {
  CTUI_BUF buf = {0};
  ctui_wm_mail_text(enc, charset, flowed, delsp, text, strlen(text), &buf);
  return buf.s;
}

static void test_bodies(void) {
  CTUI_BUF buf = {0};
  const char *quoted_text =
      "Gr=C3=BC=C3=9Fe, a soft=\r\n break =  \r\nand =3D, =XY =";

  ctui_wm_mail_decode("Quoted-Printable", quoted_text, strlen(quoted_text),
                      &buf);
  CTUI_TEST_ASSERT(buf.s && !strcmp(buf.s, "Grüße, a soft break and =, =XY "),
                   "QP: escapes, soft breaks (with blanks), a stray '=' "
                   "kept: \"%s\"",
                   buf.s ? buf.s : "(null)");
  free(buf.s);
  buf = (CTUI_BUF){0};
  ctui_wm_mail_decode("base64", "aGVs\r\nbG8=", 10, &buf);
  CTUI_TEST_ASSERT(buf.len == 5 && !memcmp(buf.s, "hello", 5),
                   "base64 across lines");
  free(buf.s);
  buf = (CTUI_BUF){0};
  ctui_wm_mail_decode("7bit", "", 0, &buf);
  CTUI_TEST_ASSERT(buf.s && buf.len == 0, "an empty part: an empty string");
  free(buf.s);

  char *text = text_of("quoted-printable", "iso-8859-1", 0, 0,
                       "M=FCller\r\nline two\r\x00nul");
  CTUI_TEST_ASSERT(text && !strcmp(text, "Müller\nline two\n"),
                   "text: latin-1 to UTF-8, CRLF and CR to LF: \"%s\"",
                   text ? text : "(null)");
  free(text);
  const char *flowed_text = "a flowed \nline and \nits end.\n> quoted \n> on\n"
                            ">> two \n> one\n-- \nsig\n";

  text = text_of(NULL, NULL, 1, 0, flowed_text);
  CTUI_TEST_ASSERT(text && !strcmp(text, "a flowed line and its end.\n"
                                         "> quoted on\n"
                                         ">> two \n"
                                         "> one\n"
                                         "-- \n"
                                         "sig\n"),
                   "flowed: joined per quote depth; a depth change ends "
                   "one; \"-- \" stays: \"%s\"",
                   text ? text : "(null)");
  free(text);
  text = text_of(NULL, NULL, 1, 1, "split wo \nrd,  space- \n stuffed\n");
  CTUI_TEST_ASSERT(text && !strcmp(text, "split word,  space-stuffed\n"),
                   "flowed with DelSp: the soft space dropped, stuffing "
                   "gone: \"%s\"",
                   text ? text : "(null)");
  free(text);

  buf = (CTUI_BUF){0};
  const char *ext = "utf-8'de'Gr%C3%BC%C3%9Fe%20a.pdf";

  ctui_wm_mail_ext_value(ext, strlen(ext), &buf);
  CTUI_TEST_ASSERT(buf.s && !strcmp(buf.s, "Grüße a.pdf"),
                   "RFC 2231: charset'lang'percent: \"%s\"",
                   buf.s ? buf.s : "(null)");
  free(buf.s);
  buf = (CTUI_BUF){0};
  ext = "iso-8859-1''%FC";
  ctui_wm_mail_ext_value(ext, strlen(ext), &buf);
  CTUI_TEST_ASSERT(buf.s && !strcmp(buf.s, "ü"), "RFC 2231: latin-1");
  free(buf.s);
}

static void test_dates(void) {
  CTUI_TEST_ASSERT(
      ctui_wm_mail_date("Tue, 29 Sep 2026 10:42:00 +0200 (CEST)") == 1790671320,
      "date: RFC 5322 with a comment");
  CTUI_TEST_ASSERT(ctui_wm_mail_date("29 Sep 26 10:42 GMT") == 1790678520,
                   "date: no weekday, two-digit year, no seconds, GMT");
  CTUI_TEST_ASSERT(ctui_wm_mail_date("29-Sep-2026 10:42:00 +0200") ==
                       1790671320,
                   "date: INTERNALDATE");
  CTUI_TEST_ASSERT(ctui_wm_mail_date("Thu, 1 Oct 2026 00:00:00 -0130") ==
                       1790818200,
                   "date: a negative offset with minutes");
  CTUI_TEST_ASSERT(ctui_wm_mail_date("Mon, 29 Sep 2026 08:00:00 EDT") ==
                       1790668800 + 4 * 3600,
                   "date: an obsolete zone name");
  CTUI_TEST_ASSERT(ctui_wm_mail_date("yesterday") == -1 &&
                       ctui_wm_mail_date("32 Sep 2026 10:00") == -1 &&
                       ctui_wm_mail_date("1 Foo 2026 10:00") == -1 &&
                       ctui_wm_mail_date("1 Sep 2026") == -1 &&
                       ctui_wm_mail_date(NULL) == -1,
                   "date: nonsense -> -1");
  setenv("TZ", "UTC", 1);
  tzset();
  long long now = 1790683200; /* Tue 2026-09-29 12:00 */
  char date_text[32];

  ctui_wm_mail_date_short(1790671320, now, date_text, sizeof date_text);
  CTUI_TEST_ASSERT(!strcmp(date_text, "08:42"), "short: today -> the time (%s)",
                   date_text);
  ctui_wm_mail_date_short(1790503200, now, date_text, sizeof date_text);
  CTUI_TEST_ASSERT(!strcmp(date_text, "Sun 10:00"),
                   "short: this week -> day + time "
                   "(%s)",
                   date_text);
  ctui_wm_mail_date_short(1788253200, now, date_text, sizeof date_text);
  CTUI_TEST_ASSERT(!strcmp(date_text, "Sep 01"),
                   "short: this year -> month day (%s)", date_text);
  ctui_wm_mail_date_short(1767171600, now, date_text, sizeof date_text);
  CTUI_TEST_ASSERT(!strcmp(date_text, "2025-12-31"),
                   "short: before -> the date (%s)", date_text);
  ctui_wm_mail_date_short(-1, now, date_text, sizeof date_text);
  CTUI_TEST_ASSERT(!date_text[0], "short: none -> \"\"");
}

static const char *mutf7(const char *text) {
  static char out[256];
  CTUI_BUF buf = {0};

  ctui_wm_mail_mutf7(text, &buf);
  snprintf(out, sizeof out, "%s", buf.s ? buf.s : "");
  free(buf.s);

  return out;
}

static int list_into(const char *line, CTUI_WM_MAIL_FOLDER *folder) {
  CTUI_WM_IMAP_RESP resp;
  if (ctui_wm_imap_parse(line, strlen(line), &resp, g_err, sizeof g_err) != 0) {
    return 0;
  }

  int ok = ctui_wm_mail_folder_from(&resp, folder);
  ctui_wm_imap_free(&resp);
  return ok;
}

static void test_folders(void) {
  CTUI_TEST_ASSERT(!strcmp(mutf7("Entw&APw-rfe"), "Entwürfe") &&
                       !strcmp(mutf7("A &- B"), "A & B") &&
                       !strcmp(mutf7("&ZeVnLIqe-"), "日本語") &&
                       !strcmp(mutf7("&2D3eAQ-"), "\xf0\x9f\x98\x81"),
                   "modified UTF-7: Latin, &-, CJK, a surrogate pair");
  CTUI_TEST_ASSERT(!strcmp(mutf7("bad&AB"), "bad&AB") &&
                       !strcmp(mutf7("x&2D3-y"), "x&2D3-y") &&
                       !strcmp(mutf7("&AAE-"), "&AAE-"),
                   "modified UTF-7: unclosed, a lone surrogate, a control "
                   "character: kept as they are");
  static const char *const lines[] = {
      "* LIST (\\HasNoChildren) \"/\" \"Zeta\"",
      "* LIST (\\HasNoChildren \\Trash) \"/\" \"Deleted Items\"",
      "* LIST (\\Noselect \\HasChildren) \"/\" \"[Gmail]\"",
      "* LIST (\\HasNoChildren \\Sent) \"/\" \"[Gmail]/Sent Mail\"",
      "* LIST (\\HasNoChildren) \"/\" \"Alpha/Kid\"",
      "* LIST (\\HasChildren) \"/\" \"Alpha\"",
      "* LIST () \"/\" Spam",
      "* LIST (\\HasNoChildren) \"/\" \"Entw&APw-rfe\"",
      "* LIST (\\HasNoChildren) \"/\" inbox",
      "* LIST () NIL \"Flat\"",
  };
  CTUI_WM_MAIL_FOLDER folders[10];
  int count = 0;

  for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
    count += list_into(lines[i], &folders[count]);
  }

  CTUI_WM_MAIL_FOLDER x;
  CTUI_TEST_ASSERT(count == 10 && !list_into("* 3 EXISTS", &x) &&
                       !list_into("* LIST () \"/\" \"\"", &x),
                   "LIST: every reply read, others not (%d)", count);
  ctui_wm_mail_folders_sort(folders, count);
  static const char *const order[] = {"inbox",   "Entw&APw-rfe",
                                      "Spam",    "Deleted Items",
                                      "[Gmail]", "[Gmail]/Sent Mail",
                                      "Alpha",   "Alpha/Kid",
                                      "Flat",    "Zeta"};
  int ordered = 1;

  for (int i = 0; i < count; i++) {
    if (strcmp(folders[i].name, order[i]) != 0) {
      ordered = 0;
      fprintf(stderr, "  %d: %s\n", i, folders[i].name);
    }
  }

  CTUI_TEST_ASSERT(ordered, "folders: INBOX, Drafts, Junk, Trash, then the "
                            "rest by name, each folder's kids after it");
  CTUI_TEST_ASSERT(folders[0].special == CTUI_WM_MAIL_F_INBOX &&
                       !strcmp(folders[0].label, "Inbox"),
                   "INBOX in any case, shown as Inbox");
  CTUI_TEST_ASSERT(folders[1].special == CTUI_WM_MAIL_F_DRAFTS &&
                       !strcmp(folders[1].label, "Entwürfe") &&
                       folders[2].special == CTUI_WM_MAIL_F_JUNK,
                   "known names where the server says nothing");
  CTUI_TEST_ASSERT(
      folders[4].noselect && folders[5].depth == 1 && folders[5].delim == '/' &&
          folders[5].special == CTUI_WM_MAIL_F_SENT &&
          !strcmp(folders[5].label, "Sent Mail") && folders[8].delim == 0,
      "\\Noselect, depth and label under a parent, \\Sent, no "
      "delimiter");
}

static int parts_of(const char *structure, CTUI_WM_MAIL_PARTS *parts) {
  char line[4096];
  snprintf(line, sizeof line, "* 1 FETCH (BODYSTRUCTURE %s)", structure);
  CTUI_WM_IMAP_RESP resp;

  if (ctui_wm_imap_parse(line, strlen(line), &resp, g_err, sizeof g_err) != 0) {
    fprintf(stderr, "  %s\n", g_err);
    return -1;
  }

  int rc = ctui_wm_mail_parts(
      ctui_wm_imap_item(&resp.data.items[2], "BODYSTRUCTURE"), parts);
  ctui_wm_imap_free(&resp);
  return rc;
}

static void test_parts(void) {
  CTUI_WM_MAIL_PARTS parts = {0};
  int rc =
      parts_of("(\"TEXT\" \"PLAIN\" (\"CHARSET\" \"utf-8\" \"FORMAT\" "
               "\"flowed\" \"DelSp\" \"Yes\") NIL NIL \"QUOTED-PRINTABLE\" "
               "120 4 NIL NIL NIL NIL)",
               &parts);

  CTUI_TEST_ASSERT(rc == 0 && parts.n == 1 &&
                       !strcmp(parts.p[0].section, "1") &&
                       !strcmp(parts.p[0].charset, "utf-8") &&
                       parts.p[0].flowed && parts.p[0].delsp &&
                       !strcmp(parts.p[0].encoding, "quoted-printable") &&
                       parts.p[0].size == 120 &&
                       parts.p[0].show ==
                           (CTUI_WM_MAIL_SHOW_PLAIN | CTUI_WM_MAIL_SHOW_HTML) &&
                       !parts.p[0].listed,
                   "one text part: section 1, its parameters, shown either "
                   "way");
  ctui_wm_mail_parts_free(&parts);

  rc = parts_of(
      "(((\"TEXT\" \"PLAIN\" (\"CHARSET\" \"us-ascii\") NIL NIL \"7BIT\" 10 "
      "1 NIL NIL NIL NIL)((\"TEXT\" \"HTML\" (\"CHARSET\" \"utf-8\") NIL NIL "
      "\"BASE64\" 200 3 NIL NIL NIL NIL)(\"IMAGE\" \"PNG\" (\"NAME\" "
      "\"logo.png\") \"<logo@x>\" NIL \"BASE64\" 5000 NIL (\"INLINE\" "
      "(\"FILENAME\" \"logo.png\")) NIL NIL) \"RELATED\" (\"TYPE\" "
      "\"text/html\") NIL NIL NIL) \"ALTERNATIVE\" (\"BOUNDARY\" \"b2\") NIL "
      "NIL NIL)(\"APPLICATION\" \"PDF\" NIL NIL NIL \"BASE64\" 30000 NIL "
      "(\"ATTACHMENT\" (\"FILENAME*\" \"utf-8''Gr%C3%BC%C3%9Fe.pdf\")) NIL "
      "NIL)(\"MESSAGE\" \"RFC822\" NIL NIL NIL \"7BIT\" 500 (NIL \"inner\" NIL "
      "NIL NIL NIL NIL NIL NIL NIL) (\"TEXT\" \"PLAIN\" NIL NIL NIL \"7BIT\" 5 "
      "1 NIL NIL NIL NIL) 20 NIL (\"ATTACHMENT\" (\"FILENAME\" \"fw.eml\")) "
      "NIL NIL) \"MIXED\" (\"BOUNDARY\" \"b1\") NIL NIL NIL)",
      &parts);
  CTUI_TEST_ASSERT(rc == 0 && parts.n == 8, "mixed: 8 parts (%d)", parts.n);

  if (rc == 0 && parts.n == 8) {
    CTUI_TEST_ASSERT(!strcmp(parts.p[1].subtype, "alternative") &&
                         !strcmp(parts.p[2].section, "1.1") &&
                         !strcmp(parts.p[4].section, "1.2.1") &&
                         !strcmp(parts.p[5].section, "1.2.2") &&
                         !strcmp(parts.p[6].section, "2") &&
                         !strcmp(parts.p[7].section, "3"),
                     "mixed: the sections numbered as IMAP does");
    CTUI_TEST_ASSERT(parts.p[2].show == CTUI_WM_MAIL_SHOW_PLAIN &&
                         parts.p[4].show == CTUI_WM_MAIL_SHOW_HTML,
                     "alternative: plain for plain, the related HTML for "
                     "HTML");
    CTUI_TEST_ASSERT(!parts.p[5].listed && !parts.p[5].show,
                     "related: its image is the HTML's, not an attachment");
    CTUI_TEST_ASSERT(!strcmp(parts.p[5].cid, "logo@x") && !parts.p[4].cid[0],
                     "its Content-ID without the brackets: \"%s\"",
                     parts.p[5].cid);
    CTUI_TEST_ASSERT(
        parts.p[6].listed && !strcmp(parts.p[6].name, "Grüße.pdf") &&
            parts.p[6].attachment && parts.p[6].size == 30000,
        "an attachment, its RFC 2231 name: \"%s\"", parts.p[6].name);
    CTUI_TEST_ASSERT(parts.p[7].listed && !strcmp(parts.p[7].name, "fw.eml") &&
                         !strcmp(parts.p[7].type, "message"),
                     "an attached message: listed whole, its disposition "
                     "read past the envelope and body");
  }

  ctui_wm_mail_parts_free(&parts);

  rc = parts_of("(\"APPLICATION\" \"OCTET-STREAM\" NIL NIL NIL \"BASE64\" 10 "
                "NIL (\"ATTACHMENT\" (\"FILENAME*0*\" \"utf-8''a%C3\" "
                "\"FILENAME*1*\" \"%BCb\" \"FILENAME*2\" \".txt\")) NIL NIL)",
                &parts);
  CTUI_TEST_ASSERT(rc == 0 && parts.n == 1 && parts.p[0].listed &&
                       !strcmp(parts.p[0].name, "aüb.txt"),
                   "RFC 2231 pieces, a character split between two: \"%s\"",
                   rc == 0 ? parts.p[0].name : "");
  ctui_wm_mail_parts_free(&parts);

  rc =
      parts_of("((\"TEXT\" \"PLAIN\" NIL NIL NIL \"7BIT\" 1 1 NIL NIL NIL NIL)"
               "(\"TEXT\" \"HTML\" NIL NIL NIL \"7BIT\" 1 1 NIL NIL NIL NIL)"
               "(\"TEXT\" \"CALENDAR\" (\"METHOD\" \"REQUEST\" \"NAME\" "
               "\"=?UTF-8?B?w6RiYy5pY3M=?=\") NIL NIL \"7BIT\" 1 1 NIL NIL NIL "
               "NIL) \"ALTERNATIVE\" NIL NIL NIL NIL)",
               &parts);
  CTUI_TEST_ASSERT(rc == 0 && parts.n == 4 &&
                       parts.p[1].show == CTUI_WM_MAIL_SHOW_PLAIN &&
                       parts.p[2].show == CTUI_WM_MAIL_SHOW_HTML &&
                       parts.p[3].listed && !strcmp(parts.p[3].name, "äbc.ics"),
                   "an invite: its calendar listed, the name's encoded "
                   "word decoded");
  ctui_wm_mail_parts_free(&parts);

  rc = parts_of("((\"TEXT\" \"HTML\" NIL NIL NIL \"7BIT\" 1 1 NIL NIL NIL NIL)"
                "(\"TEXT\" \"PLAIN\" NIL NIL NIL \"7BIT\" 1 1 NIL (\"INLINE\" "
                "NIL) NIL NIL) \"MIXED\" NIL NIL NIL NIL)",
                &parts);
  CTUI_TEST_ASSERT(rc == 0 && parts.n == 3 &&
                       parts.p[1].show ==
                           (CTUI_WM_MAIL_SHOW_PLAIN | CTUI_WM_MAIL_SHOW_HTML) &&
                       parts.p[2].show ==
                           (CTUI_WM_MAIL_SHOW_PLAIN | CTUI_WM_MAIL_SHOW_HTML),
                   "mixed: every inline text part shown, in order");
  ctui_wm_mail_parts_free(&parts);

  /* the fuzzer's find: a long name cut mid-character */
  char structure[1400];
  char long_name[700];
  size_t name_len = 0;

  for (int i = 0; i < 300; i++) {
    name_len += (size_t)snprintf(long_name + name_len,
                                 sizeof long_name - name_len, "\xc3\xa9");
  }

  snprintf(structure, sizeof structure,
           "(\"APPLICATION\" \"PDF\" (\"NAME\" \"x%s\") NIL NIL \"BASE64\" 1 "
           "NIL NIL NIL NIL)",
           long_name);
  rc = parts_of(structure, &parts);
  CTUI_TEST_ASSERT(rc == 0 && strlen(parts.p[0].name) % 2 == 1 &&
                       strlen(parts.p[0].name) > 250,
                   "a long name cut between characters (%zu)",
                   rc == 0 ? strlen(parts.p[0].name) : 0);
  ctui_wm_mail_parts_free(&parts);
  CTUI_TEST_ASSERT(parts_of("NIL", &parts) == -1 &&
                       parts_of("()", &parts) == -1,
                   "not a body structure: -1");
}

static void test_msg(void) {
  const char *line =
      "* 12 FETCH (UID 99 FLAGS (\\Seen \\Flagged $Forwarded) INTERNALDATE "
      "\"29-Sep-2026 10:42:00 +0200\" RFC822.SIZE 2048 ENVELOPE (\"Tue, 29 "
      "Sep 2026 08:00:00 +0000\" \"=?UTF-8?Q?Gr=C3=BC=C3=9Fe?=\" ((\"Anna "
      "Berg\" NIL \"anna\" \"x.de\")) ((\"Anna Berg\" NIL \"anna\" \"x.de\")) "
      "((\"Anna Berg\" NIL \"anna\" \"x.de\")) ((\"Bob\" NIL \"bob\" "
      "\"y.de\")(NIL NIL \"carl\" \"z.de\")) ((\"Dora\" NIL \"d\" \"w.de\")) "
      "NIL NIL \"<id@x>\") BODYSTRUCTURE (\"TEXT\" \"PLAIN\" NIL NIL NIL "
      "\"7BIT\" 3 1 NIL NIL NIL NIL))";
  CTUI_WM_IMAP_RESP resp;
  int ok =
      ctui_wm_imap_parse(line, strlen(line), &resp, g_err, sizeof g_err) == 0;

  CTUI_TEST_ASSERT(ok, "a FETCH parses");
  if (!ok) {
    return;
  }

  const CTUI_WM_IMAP_VAL *item = &resp.data.items[2];
  CTUI_WM_MAIL_SUMMARY summary;
  CTUI_TEST_ASSERT(
      ctui_wm_mail_summary(12, item, &summary) && summary.seq == 12 &&
          summary.uid == 99 &&
          summary.flags == (CTUI_WM_MAIL_SEEN | CTUI_WM_MAIL_FLAGGED |
                            CTUI_WM_MAIL_FORWARDED) &&
          summary.date == 1790668800 && summary.size == 2048 &&
          !strcmp(summary.from, "Anna Berg") && !strcmp(summary.to, "Bob +1") &&
          !strcmp(summary.subject, "Grüße"),
      "summary: flags, the Date header's time, names, \"+1\", "
      "the subject decoded");

  CTUI_WM_MAIL_HEAD h;
  CTUI_TEST_ASSERT(ctui_wm_mail_head(item, &h) == 0 && h.uid == 99 &&
                       !strcmp(h.from, "Anna Berg <anna@x.de>") &&
                       !strcmp(h.to, "Bob <bob@y.de>, carl@z.de") &&
                       !strcmp(h.cc, "Dora <d@w.de>") && !h.reply_to[0] &&
                       !strcmp(h.message_id, "<id@x>") && h.parts.n == 1,
                   "head: addresses in full, a Reply-To that's the sender "
                   "left out");
  ctui_wm_mail_head_free(&h);
  ctui_wm_imap_free(&resp);

  line = "* 1 FETCH (UID 5 ENVELOPE (\"bad date\" NIL ((NIL NIL \"x\" "
         "\"y\")) NIL NIL ((NIL NIL \"undisclosed-recipients\" NIL)(NIL NIL "
         "NIL NIL)) NIL NIL NIL NIL) INTERNALDATE \"01-Sep-2026 09:00:00 "
         "+0000\")";
  ctui_wm_imap_parse(line, strlen(line), &resp, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(ctui_wm_mail_summary(1, &resp.data.items[2], &summary) &&
                       summary.date == 1788253200 &&
                       !strcmp(summary.from, "x@y") && !summary.to[0] &&
                       !summary.subject[0] && summary.size == -1 &&
                       !summary.flags,
                   "summary: a bad Date -> INTERNALDATE; a group only -> no "
                   "recipient");
  CTUI_TEST_ASSERT(!ctui_wm_mail_summary(1, &(CTUI_WM_IMAP_VAL){0}, &summary) &&
                       ctui_wm_mail_head(&resp.data.items[2], &h) == -1,
                   "no ENVELOPE / no BODYSTRUCTURE: refused");
  ctui_wm_imap_free(&resp);
  /* long names cut at a character's start (the fuzzer's find: the "To"
   * was cut mid-character) */
  char big[4096];
  char name[256];
  size_t text_len = 0;

  for (int i = 0; i < 100; i++) {
    text_len +=
        (size_t)snprintf(name + text_len, sizeof name - text_len, "\xc3\xa9");
  }

  snprintf(big, sizeof big,
           "* 1 FETCH (UID 5 ENVELOPE (NIL \"%s%s%s\" ((\"%s\" NIL \"x\" "
           "\"y\")) NIL NIL ((\"%s\" NIL \"b\" \"y\")) NIL NIL NIL NIL))",
           name, name, name, name, name);
  ctui_wm_imap_parse(big, strlen(big), &resp, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(
      ctui_wm_mail_summary(1, &resp.data.items[2], &summary) &&
          strlen(summary.to) % 2 == 0 && strlen(summary.to) >= 120 &&
          strlen(summary.from) % 2 == 0 && strlen(summary.subject) % 2 == 0 &&
          strlen(summary.subject) >= 250,
      "summary: long names and subjects cut between characters "
      "(%zu, %zu, %zu)",
      strlen(summary.to), strlen(summary.from), strlen(summary.subject));
  ctui_wm_imap_free(&resp);
  char size[16];

  ctui_wm_mail_size(999, size, sizeof size);
  CTUI_TEST_ASSERT(!strcmp(size, "999 B"), "size: bytes");
  ctui_wm_mail_size(1234567, size, sizeof size);
  CTUI_TEST_ASSERT(!strcmp(size, "1.2 MB"), "size: MB");
}

#define ENV1                                                                   \
  "ENVELOPE (\"Tue, 29 Sep 2026 08:00:00 +0000\" \"hi\" ((\"Ann\" NIL \"a\" "  \
  "\"x.de\")) NIL NIL ((NIL NIL \"b\" \"y.de\")) NIL NIL NIL NIL)"

static void on_sum(const CTUI_WM_MAIL_SUMMARY *summary, void *ctx) {
  CTUI_WM_MAIL_SUMMARY *out = ctx;
  if (summary->seq >= 1 && summary->seq <= 3) {
    out[summary->seq - 1] = *summary;
  }
}

static int g_pushes; /* untagged FETCHes that weren't the command's */

static void on_other(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                     void *ctx) {
  (void)imap;
  (void)ctx;

  if (resp->data.n >= 2 && ctui_wm_imap_is(&resp->data.items[1], "FETCH")) {
    g_pushes++;
  }
}

static void test_imapc_reader(void) {
  int port;
  const STEP steps[] = {
      {"LIST \"\" \"*\" RETURN (SPECIAL-USE)",
       "* LIST (\\HasNoChildren) \"/\" \"Sent\"\r\n* LIST () \"/\" INBOX\r\n"
       "* LIST () \"/\" INBOX\r\n$ OK\r\n"},
      {"SELECT INBOX",
       "* 3 EXISTS\r\n* OK [UIDVALIDITY 9] v\r\n$ OK [READ-WRITE] ok\r\n"},
      {"UID FETCH 10,30 (UID FLAGS ENVELOPE INTERNALDATE RFC822.SIZE)",
       "* 3 FETCH (UID 30 FLAGS () " ENV1 " RFC822.SIZE 10)\r\n"
       "* 2 FETCH (FLAGS (\\Seen))\r\n"
       "* 1 FETCH (UID 10 FLAGS (\\Seen) " ENV1 ")\r\n$ OK\r\n"},
      {"UID FETCH 30 (UID ENVELOPE INTERNALDATE BODYSTRUCTURE)",
       "* 3 FETCH (UID 30 " ENV1
       " BODYSTRUCTURE (\"TEXT\" \"PLAIN\" NIL NIL NIL \"7BIT\" 5 1 NIL NIL "
       "NIL NIL))\r\n$ OK\r\n"},
      {"UID FETCH 31 (UID ENVELOPE INTERNALDATE BODYSTRUCTURE)", "$ OK\r\n"},
      {"UID FETCH 30 (UID BODY.PEEK[1]<0.100> BODY.PEEK[2]<0.100>)",
       "* 3 FETCH (UID 30 BODY[1]<0> {7}\r\nhel\r\nlo BODY[2]<0> NIL)\r\n"
       "$ OK\r\n"},
      {"UID STORE 30 +FLAGS.SILENT (\\Seen)", "$ OK\r\n"},
      {"UID STORE 30 -FLAGS.SILENT (\\Seen \\Flagged)", "$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  pid_t pid = imap_server("* OK [CAPABILITY IMAP4rev1 SPECIAL-USE] hi", steps,
                          (int)(sizeof steps / sizeof *steps), &port);
  CTUI_WM_IMAPC imapc;

  if (ctui_wm_imapc_open(&imapc, "127.0.0.1", port, CTUI_WM_MAIL_TLS_NONE, 5000,
                         g_err, sizeof g_err) != 0) {
    CTUI_TEST_ASSERT(0, "open (%s)", g_err);
    server_status(pid);
    return;
  }

  imapc.untagged = on_other;
  CTUI_WM_MAIL_FOLDER *folder;
  int count;
  CTUI_TEST_ASSERT(
      ctui_wm_imapc_list(&imapc, &folder, &count, g_err, sizeof g_err) == 0 &&
          count == 2 && folder[0].special == CTUI_WM_MAIL_F_INBOX &&
          folder[1].special == CTUI_WM_MAIL_F_SENT,
      "LIST with SPECIAL-USE: sorted, a folder listed twice "
      "once (%d)",
      count);
  free(folder);
  CTUI_WM_IMAPC_STATUS st;
  CTUI_TEST_ASSERT(
      ctui_wm_imapc_select(&imapc, "INBOX", &st, g_err, sizeof g_err) == 0 &&
          st.messages == 3 && st.uidvalidity == 9,
      "SELECT");

  CTUI_WM_MAIL_SUMMARY sums[3] = {0};
  CTUI_TEST_ASSERT(ctui_wm_imapc_summaries(&imapc, "10 30", on_sum, sums, g_err,
                                           sizeof g_err) == -1,
                   "summaries: a set that isn't one refused before sending");
  int rc = ctui_wm_imapc_summaries(&imapc, "10,30", on_sum, sums, g_err,
                                   sizeof g_err);
  CTUI_TEST_ASSERT(rc == 0 && sums[2].uid == 30 && sums[0].uid == 10 &&
                       !sums[1].uid && g_pushes == 1 && sums[2].size == 10 &&
                       !strcmp(sums[2].from, "Ann") &&
                       !strcmp(sums[2].to, "b@y.de"),
                   "summaries: two lines, a flag change passed on");
  CTUI_WM_MAIL_HEAD h;
  CTUI_TEST_ASSERT(
      ctui_wm_imapc_head(&imapc, 30, &h, g_err, sizeof g_err) == 0 &&
          h.uid == 30 && h.parts.n == 1 && !strcmp(h.subject, "hi"),
      "head: envelope and structure");
  ctui_wm_mail_head_free(&h);
  CTUI_TEST_ASSERT(ctui_wm_imapc_head(&imapc, 31, &h, g_err, sizeof g_err) ==
                           -1 &&
                       strstr(g_err, "no such message"),
                   "head: a message gone -> said so");
  const char *secs[] = {"1", "2"};
  CTUI_BUF out[2] = {{0}};

  rc = ctui_wm_imapc_sections(&imapc, 30, secs, 2, 100, out, g_err,
                              sizeof g_err);
  CTUI_TEST_ASSERT(rc == 0 && out[0].len == 7 &&
                       !memcmp(out[0].s, "hel\r\nlo", 7) && out[1].s &&
                       out[1].len == 0,
                   "sections: a literal and a NIL, partial fetches");
  free(out[0].s);
  free(out[1].s);
  const char *bad[] = {"1 BODY"};

  CTUI_TEST_ASSERT(ctui_wm_imapc_sections(&imapc, 30, bad, 1, 0, out, g_err,
                                          sizeof g_err) == -1,
                   "sections: a bad section refused before sending");
  CTUI_TEST_ASSERT(
      ctui_wm_imapc_store(&imapc, 30, 1, "\\Seen", g_err, sizeof g_err) == 0 &&
          ctui_wm_imapc_store(&imapc, 30, 0, "\\Seen \\Flagged", g_err,
                              sizeof g_err) == 0 &&
          ctui_wm_imapc_store(&imapc, 30, 1, "x) (y", g_err, sizeof g_err) ==
              -1,
      "STORE: add, take off; a list's parens refused");
  ctui_wm_imapc_close(&imapc);
  CTUI_TEST_ASSERT(server_status(pid) == 0,
                   "the server got every command as expected");
}

/* --- a session end to end --- */

typedef struct {
  pthread_mutex_t lock;
  CTUI_WM_MAIL_EV ev[16];
  int n;
  CTUI_WM_MAIL_SESSION *s;
} GOT;

static void on_ev(CTUI_WM_MAIL_EV *event, void *ctx) {
  GOT *reply = ctx;
  pthread_mutex_lock(&reply->lock);

  if (reply->n < 16) {
    reply->ev[reply->n] = *event;
    /* the lists: only their first item kept */
    reply->ev[reply->n].folders = NULL;
    reply->ev[reply->n].sums = NULL;
    reply->ev[reply->n].uids = NULL;
    reply->n++;
  }

  pthread_mutex_unlock(&reply->lock);
  if (event->kind == CTUI_WM_MAIL_EV_CHANGED) {
    ctui_wm_mail_session_stop(reply->s);
  }

  ctui_wm_mail_ev_free(event);
  free(event);
}

static void test_session(void) {
  int port;
  const STEP steps[] = {
      {"LOGIN a@example.de secret", "$ OK in\r\n"},
      {"LIST \"\" \"*\"",
       "* LIST () \"/\" INBOX\r\n* LIST () \"/\" Archive\r\n$ OK\r\n"},
      {"SELECT Nope", "$ NO [NONEXISTENT] no such folder\r\n"},
      {"SELECT INBOX", "* 3 EXISTS\r\n* OK [UIDVALIDITY 9] v\r\n$ OK\r\n"},
      {"UID SEARCH ALL", "* SEARCH 10 20 30\r\n$ OK\r\n"},
      {"UID SEARCH UNSEEN", "* SEARCH 30\r\n$ OK\r\n"},
      {"STATUS Archive", "* STATUS Archive (MESSAGES 7 UNSEEN 2 UIDNEXT 8 "
                         "UIDVALIDITY 1)\r\n$ OK\r\n"},
      {"IDLE", "+ idling\r\n~* 4 EXISTS\r\n"},
      {"DONE", "$ OK\r\n"},
      /* the CHANGED stops it (on_ev): no more IDLE */
      {"LOGOUT", "$ OK\r\n"},
  };
  pid_t pid = imap_server("* OK [CAPABILITY IMAP4rev1 IDLE] hi", steps,
                          (int)(sizeof steps / sizeof *steps), &port);
  CTUI_WM_MAIL_ACCOUNT mail_account = {0};

  snprintf(mail_account.id, sizeof mail_account.id, "account1");
  snprintf(mail_account.in.type, sizeof mail_account.in.type, "imap");
  snprintf(mail_account.in.host, sizeof mail_account.in.host, "127.0.0.1");
  snprintf(mail_account.in.user, sizeof mail_account.in.user, "a@example.de");
  mail_account.in.port = port;
  mail_account.in.tls = CTUI_WM_MAIL_TLS_NONE;
  mail_account.in.auth = CTUI_WM_MAIL_AUTH_PASSWORD;
  CTUI_WM_MAIL_SESSION session = {
      .a = &mail_account, .index = 1, .secret = "secret", .timeout_ms = 5000};
  GOT reply = {.lock = PTHREAD_MUTEX_INITIALIZER, .s = &session};

  session.report = on_ev;
  session.ud = &reply;
  CTUI_TEST_ASSERT(ctui_wm_mail_session_init(&session) == 0, "session: init");
  CTUI_WM_MAIL_REQ request = {.kind = CTUI_WM_MAIL_REQ_FOLDERS, .id = 1};

  ctui_wm_mail_session_ask(&session, &request);
  request = (CTUI_WM_MAIL_REQ){.kind = CTUI_WM_MAIL_REQ_OPEN, .id = 2};
  snprintf(request.mailbox, sizeof request.mailbox, "Nope");
  ctui_wm_mail_session_ask(&session, &request);
  request.id = 3;
  snprintf(request.mailbox, sizeof request.mailbox, "INBOX");
  ctui_wm_mail_session_ask(&session, &request);
  pthread_t thread;
  pthread_create(&thread, NULL, ctui_wm_mail_session_run, &session);
  pthread_join(thread, NULL);
  CTUI_TEST_ASSERT(server_status(pid) == 0,
                   "session: login, LIST, a refused SELECT, SELECT, SEARCH, "
                   "STATUS of the other folder, IDLE, the push, quit");
  static const int kinds[] = {CTUI_WM_MAIL_EV_STATE,  CTUI_WM_MAIL_EV_FOLDERS,
                              CTUI_WM_MAIL_EV_ERROR,  CTUI_WM_MAIL_EV_OPENED,
                              CTUI_WM_MAIL_EV_STATUS, CTUI_WM_MAIL_EV_CHANGED};
  int ok = reply.n == 6;

  for (int i = 0; ok && i < 6; i++) {
    ok = reply.ev[i].kind == kinds[i] && reply.ev[i].account == 1;
  }

  CTUI_TEST_ASSERT(ok,
                   "session: online, folders, the error, opened, the "
                   "other's counts, the change (%d events)",
                   reply.n);
  if (ok) {
    CTUI_TEST_ASSERT(reply.ev[0].online && reply.ev[1].n == 2 &&
                         reply.ev[1].id == 1,
                     "session: online; two folders, the request's id");
    CTUI_TEST_ASSERT(reply.ev[2].req == CTUI_WM_MAIL_REQ_OPEN &&
                         reply.ev[2].id == 2 &&
                         strstr(reply.ev[2].err, "no such folder") &&
                         !strcmp(reply.ev[2].mailbox, "Nope"),
                     "session: a refused folder -> ERROR, the connection "
                     "kept");
    CTUI_TEST_ASSERT(reply.ev[3].id == 3 && reply.ev[3].messages == 3 &&
                         reply.ev[3].unseen == 1 &&
                         reply.ev[3].uidvalidity == 9 &&
                         !reply.ev[3].reopened && reply.ev[3].nuids == 3 &&
                         reply.ev[3].fresh,
                     "session: INBOX opened: count, unseen, UIDVALIDITY, "
                     "its UIDs (nothing known: fresh)");
    CTUI_TEST_ASSERT(!strcmp(reply.ev[4].mailbox, "Archive") &&
                         reply.ev[4].messages == 7 && reply.ev[4].unseen == 2,
                     "session: the other folder's counts, asked while idle");
    CTUI_TEST_ASSERT(reply.ev[5].messages == 4 && !reply.ev[5].expunged &&
                         !strcmp(reply.ev[5].mailbox, "INBOX"),
                     "session: mail pushed mid-IDLE -> CHANGED, 4 now");
  }

  ctui_wm_mail_session_free(&session);
}

/* --- b2: the header cache --- */

static int uids_are(const unsigned *number, int count, const unsigned *want,
                    int new_w) {
  if (count != new_w) {
    return 0;
  }

  for (int i = 0; i < count; i++) {
    if (number[i] != want[i]) {
      return 0;
    }
  }

  return 1;
}

static void test_sets(void) {
  unsigned *number;
  int count;
  static const unsigned want1[] = {1, 2, 3, 4, 5, 7};

  CTUI_TEST_ASSERT(
      ctui_wm_imap_set_parse("7,1:3,5:4,2", 100, &number, &count) == 0 &&
          uids_are(number, count, want1, 6),
      "set: ranges either way round, sorted, each once");
  free(number);
  CTUI_TEST_ASSERT(ctui_wm_imap_set_parse("", 100, &number, &count) == 0 &&
                       !number && !count,
                   "set: empty");
  const char *bad[] = {"0",  "*", "1:*", "1,",         ",1", "1,,2",
                       "1:", "a", "1 2", "4294967296", "1:5"};
  int ok = 1;

  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    int limit = i + 1 == sizeof bad / sizeof *bad ? 4 : 100;
    if (ctui_wm_imap_set_parse(bad[i], limit, &number, &count) != -1) {
      ok = 0;
      free(number);
    }
  }

  CTUI_TEST_ASSERT(ok, "set: 0, '*', stray commas, junk, past 2^32 and "
                       "past the limit refused");
  CTUI_TEST_ASSERT(ctui_wm_imap_set_parse("4294967295", 5, &number, &count) ==
                           0 &&
                       count == 1 && number[0] == 4294967295u,
                   "set: the biggest UID");
  free(number);
  static const unsigned want2[] = {1, 2, 3, 5, 7, 8};
  CTUI_BUF buf = {0};

  ctui_wm_imap_set_of(&buf, want2, 6);
  CTUI_TEST_ASSERT(buf.s && !strcmp(buf.s, "1:3,5,7:8"),
                   "set: written as runs");
  free(buf.s);
}

static CTUI_WM_MAIL_SUMMARY sum(unsigned uid, unsigned flags,
                                const char *subject) {
  CTUI_WM_MAIL_SUMMARY summary = {
      .uid = uid, .flags = flags, .date = 1700000000, .size = 1234};
  snprintf(summary.from, sizeof summary.from, "Ann \t Example");
  snprintf(summary.to, sizeof summary.to, "b@y.de");
  snprintf(summary.subject, sizeof summary.subject, "%s", subject);

  return summary;
}

static int rm_tree(const char *dir) {
  DIR *folder = opendir(dir);
  if (!folder) {
    return -1;
  }

  struct dirent *entry;
  while ((entry = readdir(folder))) {
    if (entry->d_name[0] == '.') {
      continue;
    }

    char path[4200];
    snprintf(path, sizeof path, "%s/%s", dir, entry->d_name);

    if (entry->d_type == DT_DIR) {
      rm_tree(path);
    }

    else {
      unlink(path);
    }
  }

  closedir(folder);
  return rmdir(dir);
}

static void test_store(void) {
  static unsigned uids[] = {3, 4, 5, 9};
  CTUI_WM_MAIL_SUMMARY sums[2] = {sum(4, CTUI_WM_MAIL_SEEN, "hi\nthere"),
                                  sum(9, 0, "Grüße")};
  CTUI_WM_MAIL_BOX b = {9, 120, 10, uids, 4, sums, 2};
  CTUI_BUF buf = {0};

  ctui_wm_mail_hcache_box_format("Entw&APw-rfe", &b, &buf);
  CTUI_TEST_ASSERT(buf.s && strstr(buf.s, "uids 3:5,9\n") &&
                       strstr(buf.s, "\thi there\n") &&
                       strstr(buf.s, "Ann   Example"),
                   "header cache: UIDs as a set, control bytes as spaces");
  CTUI_WM_MAIL_BOX box;
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_box_parse(buf.s, buf.len, "Entw&APw-rfe", &box) ==
              0 &&
          box.validity == 9 && box.modseq == 120 && box.uidnext == 10 &&
          uids_are(box.uids, box.n, uids, 4) && box.nsums == 2 &&
          box.sums[0].uid == 4 && box.sums[0].flags == CTUI_WM_MAIL_SEEN &&
          box.sums[1].date == 1700000000 && box.sums[1].size == 1234 &&
          !strcmp(box.sums[1].subject, "Grüße") &&
          !strcmp(box.sums[1].to, "b@y.de"),
      "header cache: a folder read back as written");
  ctui_wm_mail_box_free(&box);
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_box_parse(buf.s, buf.len, "INBOX", &box) == -1 &&
          !box.uids,
      "header cache: another mailbox's file is a miss");
  free(buf.s);
  const char *messy = "ctui-mail-box 1\nmailbox INBOX\nvalidity 7\n"
                      "m 5 0 1 2\ta\tb\tlater\n"
                      "m 0 0 1 2\ta\tb\tuid 0\n"
                      "m 3 0 1\ta\tb\tshort\n"
                      "m 4 0 1 2\ta\tb\n"
                      "m 2 1 -5 2\ta\tb\tearly\n"
                      "m 5 0 1 2\ta\tb\tagain\n"
                      "uids 2:5\nwhat is this\nmodseq x";

  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_box_parse(messy, strlen(messy), "INBOX", &box) == 0 &&
          box.validity == 7 && box.modseq == -1 && box.n == 4 &&
          box.nsums == 2 && box.sums[0].uid == 2 && box.sums[0].date == -1 &&
          box.sums[1].uid == 5,
      "header cache: bad lines skipped, lines sorted by UID and once each");
  ctui_wm_mail_box_free(&box);
  CTUI_TEST_ASSERT(ctui_wm_mail_hcache_box_parse("ctui-mail-box 2\n", 16,
                                                 "INBOX", &box) == -1,
                   "header cache: another format version is a miss");

  CTUI_WM_MAIL_FOLDER folders[3] = {{.name = "INBOX",
                                     .label = "Inbox",
                                     .delim = '/',
                                     .special = CTUI_WM_MAIL_F_INBOX,
                                     .messages = 12,
                                     .unseen = 3},
                                    {.name = "Lists",
                                     .label = "Lists",
                                     .delim = '/',
                                     .noselect = 1,
                                     .messages = -1,
                                     .unseen = -1},
                                    {.name = "Lists/c",
                                     .label = "c",
                                     .delim = '/',
                                     .depth = 1,
                                     .messages = 2,
                                     .unseen = 0}};
  char base[] = "/tmp/ctui-mail-hcache-XXXXXX";

  if (!mkdtemp(base)) {
    CTUI_TEST_ASSERT(0, "header cache: a scratch folder");
    return;
  }

  setenv("XDG_CACHE_HOME", base, 1);
  CTUI_WM_MAIL_ACCOUNT a = {0};

  snprintf(a.in.user, sizeof a.in.user, "me/x");
  snprintf(a.in.host, sizeof a.in.host, "imap.example.de");
  char dir[1024];
  char want[1100];

  snprintf(want, sizeof want, "%s/ctui-mail/me_x@imap.example.de", base);
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_dir(&a, dir, sizeof dir) == 0 && !strcmp(dir, want),
      "header cache: an account's folder, '/' made safe (%s)", dir);
  CTUI_WM_MAIL_FOLDER *loaded;
  int line;
  CTUI_TEST_ASSERT(ctui_wm_mail_hcache_folders_load(dir, &loaded, &line) == 0,
                   "header cache: no folders file yet");
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_folders_save(dir, folders, 3) == 0 &&
          ctui_wm_mail_hcache_folders_load(dir, &loaded, &line) == 1 &&
          line == 3 && !strcmp(loaded[2].name, "Lists/c") &&
          loaded[2].depth == 1 && loaded[2].delim == '/' &&
          loaded[1].noselect && loaded[1].messages == -1 &&
          loaded[0].special == CTUI_WM_MAIL_F_INBOX && loaded[0].unseen == 3,
      "header cache: folders saved (folder made) and read back");
  free(loaded);
  CTUI_TEST_ASSERT(ctui_wm_mail_hcache_box_save(dir, "INBOX", &b) == 0 &&
                       ctui_wm_mail_hcache_box_save(dir, "Lists/c", &b) == 0 &&
                       ctui_wm_mail_hcache_box_save(dir, "Gone", &b) == 0 &&
                       ctui_wm_mail_hcache_box_load(dir, "INBOX", &box) == 1 &&
                       box.nsums == 2 && box.n == 4,
                   "header cache: a folder saved and loaded");
  ctui_wm_mail_box_free(&box);
  struct stat file_info;
  char path[1200];

  snprintf(path, sizeof path, "%s/folders", dir);
  CTUI_TEST_ASSERT(
      stat(path, &file_info) == 0 && (file_info.st_mode & 0777) == 0600 &&
          stat(dir, &file_info) == 0 && (file_info.st_mode & 0777) == 0700,
      "header cache: files 0600 in a 0700 folder");
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_prune(dir, folders, 3) == 1 &&
          ctui_wm_mail_hcache_box_load(dir, "Gone", &box) == 0 &&
          ctui_wm_mail_hcache_box_load(dir, "Lists/c", &box) == 1,
      "header cache: a folder no longer listed pruned, the rest kept");
  ctui_wm_mail_box_free(&box);
  unsetenv("XDG_CACHE_HOME");
  CTUI_TEST_ASSERT(rm_tree(base) == 0,
                   "header cache: the scratch folder removed");
}

/* one OPEN on a scripted server; its OPENED kept whole in *out: 0, or the
 * server's status */
typedef struct {
  CTUI_WM_MAIL_SESSION *s;
  CTUI_WM_MAIL_EV got;
  int have;
} ONE;

static void on_one(CTUI_WM_MAIL_EV *event, void *ctx) {
  ONE *one = ctx;
  if (event->kind == CTUI_WM_MAIL_EV_OPENED ||
      event->kind == CTUI_WM_MAIL_EV_ERROR) {
    if (!one->have) {
      one->got = *event;
      one->have = 1;
      free(event);
    }

    else {
      ctui_wm_mail_ev_free(event);
      free(event);
    }

    ctui_wm_mail_session_stop(one->s);
    return;
  }

  ctui_wm_mail_ev_free(event);
  free(event);
}

static int open_one(const char *greet, const STEP *steps, int count,
                    const CTUI_WM_MAIL_REQ *req, CTUI_WM_MAIL_EV *out) {
  int port;
  pid_t pid = imap_server(greet, steps, count, &port);
  CTUI_WM_MAIL_ACCOUNT account = {0};

  snprintf(account.id, sizeof account.id, "account1");
  snprintf(account.in.type, sizeof account.in.type, "imap");
  snprintf(account.in.host, sizeof account.in.host, "127.0.0.1");
  snprintf(account.in.user, sizeof account.in.user, "a@example.de");
  account.in.port = port;
  account.in.auth = CTUI_WM_MAIL_AUTH_PASSWORD;
  CTUI_WM_MAIL_SESSION session = {
      .a = &account, .secret = "secret", .timeout_ms = 5000, .report = on_one};
  ONE one = {.s = &session};

  session.ud = &one;
  ctui_wm_mail_session_init(&session);
  CTUI_WM_MAIL_REQ request = *req;

  if (req->uids) {
    request.uids = malloc((size_t)req->nuids * sizeof *request.uids);
    memcpy(request.uids, req->uids, (size_t)req->nuids * sizeof *request.uids);
  }

  request.set = req->set ? strdup(req->set) : NULL;
  ctui_wm_mail_session_ask(&session, &request);
  pthread_t thread;
  pthread_create(&thread, NULL, ctui_wm_mail_session_run, &session);
  pthread_join(thread, NULL);
  ctui_wm_mail_session_free(&session);
  *out = one.got;

  return server_status(pid);
}

/* `event`'s flag updates hold uid with flags */
static int has_flags(const CTUI_WM_MAIL_EV *event, unsigned uid,
                     unsigned flags) {
  for (int i = 0; i < event->n; i++) {
    if (event->sums[i].uid == uid && event->sums[i].flags == flags) {
      return 1;
    }
  }

  return 0;
}

static void test_resync(void) {
  static unsigned known[] = {10, 20, 30};
  CTUI_WM_MAIL_REQ request = {.kind = CTUI_WM_MAIL_REQ_OPEN,
                              .validity = 9,
                              .modseq = 100,
                              .uidnext = 31,
                              .uids = known,
                              .nuids = 3,
                              .set = "10:30"};
  snprintf(request.mailbox, sizeof request.mailbox, "INBOX");
  CTUI_WM_MAIL_EV event;

  /* QRESYNC (and ESEARCH): what went and changed comes with the SELECT */
  const STEP qresync_steps[] = {
      {"LOGIN", "$ OK\r\n"},
      {"ENABLE QRESYNC", "* ENABLED QRESYNC\r\n$ OK\r\n"},
      {"SELECT INBOX (QRESYNC (9 100))",
       "* OK [UIDVALIDITY 9] v\r\n* OK [UIDNEXT 41] n\r\n"
       "* OK [HIGHESTMODSEQ 120] m\r\n* 3 EXISTS\r\n"
       "* VANISHED (EARLIER) 20:22\r\n"
       "* 1 FETCH (UID 10 FLAGS (\\Seen) MODSEQ (110))\r\n"
       "* 3 FETCH (UID 40 FLAGS () MODSEQ (115))\r\n$ OK\r\n"},
      {"UID SEARCH RETURN (ALL) UID 31:*",
       "* ESEARCH (TAG \"$\") UID ALL 40\r\n$ OK\r\n"},
      {"UID SEARCH RETURN (ALL) UNSEEN",
       "* ESEARCH (TAG \"$\") UID ALL 30,40\r\n$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  static const unsigned w_qr[] = {10, 30, 40};
  int st = open_one("* OK [CAPABILITY IMAP4rev1 QRESYNC CONDSTORE ESEARCH] hi",
                    qresync_steps, 6, &request, &event);

  CTUI_TEST_ASSERT(
      st == 0 && event.kind == CTUI_WM_MAIL_EV_OPENED && !event.fresh &&
          uids_are(event.uids, event.nuids, w_qr, 3) && event.modseq == 120 &&
          event.uidnext == 41 && event.unseen == 2 &&
          has_flags(&event, 10, CTUI_WM_MAIL_SEEN),
      "resync, QRESYNC: one gone, one new, a flag changed, no "
      "search of everything (server %d, %d UIDs)",
      st, event.nuids);
  ctui_wm_mail_ev_free(&event);

  /* CONDSTORE only: CHANGEDSINCE; the count doesn't add up (one went):
   * every UID asked */
  const STEP condstore_steps[] = {
      {"LOGIN", "$ OK\r\n"},
      {"SELECT INBOX (CONDSTORE)",
       "* 4 EXISTS\r\n* OK [UIDVALIDITY 9] v\r\n* OK [UIDNEXT 42] n\r\n"
       "* OK [HIGHESTMODSEQ 130] m\r\n$ OK\r\n"},
      {"UID FETCH 10:30 (UID FLAGS) (CHANGEDSINCE 100)",
       "* 3 FETCH (UID 30 FLAGS (\\Flagged) MODSEQ (125))\r\n$ OK\r\n"},
      {"UID SEARCH UID 31:*", "* SEARCH 40 41\r\n$ OK\r\n"},
      {"UID SEARCH ALL", "* SEARCH 10 30 40 41\r\n$ OK\r\n"},
      {"UID SEARCH UNSEEN", "* SEARCH 41\r\n$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  static const unsigned w_cs[] = {10, 30, 40, 41};

  st = open_one("* OK [CAPABILITY IMAP4rev1 CONDSTORE] hi", condstore_steps, 7,
                &request, &event);
  CTUI_TEST_ASSERT(st == 0 && !event.fresh &&
                       uids_are(event.uids, event.nuids, w_cs, 4) &&
                       event.modseq == 130 && event.n == 1 &&
                       has_flags(&event, 30, CTUI_WM_MAIL_FLAGGED),
                   "resync, CONDSTORE: changed flags only, an expunge found "
                   "by the count (server %d)",
                   st);
  ctui_wm_mail_ev_free(&event);

  /* neither: the known lines' flags; nothing new ("31:*" names the last) */
  const STEP plain_steps[] = {
      {"LOGIN", "$ OK\r\n"},
      {"SELECT INBOX", "* 3 EXISTS\r\n* OK [UIDVALIDITY 9] v\r\n"
                       "* OK [UIDNEXT 35] n\r\n$ OK\r\n"},
      {"UID FETCH 10:30 (UID FLAGS)",
       "* 1 FETCH (UID 10 FLAGS ())\r\n* 2 FETCH (UID 20 FLAGS (\\Seen))\r\n"
       "* 3 FETCH (UID 30 FLAGS ())\r\n$ OK\r\n"},
      {"UID SEARCH UID 31:*", "* SEARCH 30\r\n$ OK\r\n"},
      {"UID SEARCH UNSEEN", "* SEARCH 10 30\r\n$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  st = open_one("* OK [CAPABILITY IMAP4rev1] hi", plain_steps, 6, &request,
                &event);
  CTUI_TEST_ASSERT(st == 0 && !event.fresh &&
                       uids_are(event.uids, event.nuids, known, 3) &&
                       event.n == 3 && event.modseq == -1 &&
                       has_flags(&event, 20, CTUI_WM_MAIL_SEEN),
                   "resync, plain: every known line's flags, no new ones "
                   "(server %d)",
                   st);
  ctui_wm_mail_ev_free(&event);

  /* a new UIDVALIDITY: what was known goes */
  const STEP new_validity_steps[] = {
      {"LOGIN", "$ OK\r\n"},
      {"SELECT INBOX", "* 2 EXISTS\r\n* OK [UIDVALIDITY 11] v\r\n$ OK\r\n"},
      {"UID SEARCH ALL", "* SEARCH 1 2\r\n$ OK\r\n"},
      {"UID SEARCH UNSEEN", "* SEARCH\r\n$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  st = open_one("* OK [CAPABILITY IMAP4rev1] hi", new_validity_steps, 5,
                &request, &event);
  CTUI_TEST_ASSERT(st == 0 && event.fresh && event.nuids == 2 &&
                       event.uids[1] == 2 && event.n == 0 &&
                       event.uidvalidity == 11 && event.unseen == 0,
                   "resync: a new UIDVALIDITY -> fresh, every UID asked "
                   "(server %d)",
                   st);
  ctui_wm_mail_ev_free(&event);
}

/* remote content: the senders said yes to (remote.h) */
static void test_remote(void) {
  char addr_text[320];
  CTUI_TEST_ASSERT(ctui_wm_mail_remote_addr("Ann Example <Ann@Example.COM>",
                                            addr_text, sizeof addr_text) == 0 &&
                       !strcmp(addr_text, "ann@example.com"),
                   "a named address: the one in <>, lower case (%s)",
                   addr_text);
  CTUI_TEST_ASSERT(ctui_wm_mail_remote_addr(" bob@x.test , Carl <c@y.test>",
                                            addr_text, sizeof addr_text) == 0 &&
                       !strcmp(addr_text, "bob@x.test"),
                   "a bare one first in a list: it alone (%s)", addr_text);
  CTUI_TEST_ASSERT(
      ctui_wm_mail_remote_addr("Doe, Jo <Jo@z.test>", addr_text,
                               sizeof addr_text) == 0 &&
          !strcmp(addr_text, "jo@z.test") &&
          ctui_wm_mail_remote_addr("Shop <info@shop.test>, x@y", addr_text,
                                   sizeof addr_text) == 0 &&
          !strcmp(addr_text, "info@shop.test") &&
          ctui_wm_mail_remote_addr("nobody", addr_text, sizeof addr_text) ==
              -1 &&
          ctui_wm_mail_remote_addr("<@x>", addr_text, sizeof addr_text) == -1 &&
          ctui_wm_mail_remote_addr("a b@c", addr_text, sizeof addr_text) ==
              -1 &&
          ctui_wm_mail_remote_addr("", addr_text, sizeof addr_text) == -1,
      "a comma in a name doesn't end it; no @, nothing before it, a blank "
      "inside: none");
  char dir[] = "/tmp/ctui-remote-XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "scratch dir");
  char path[256];
  snprintf(path, sizeof path, "%s/sub/remote", dir);
  CTUI_WM_MAIL_REMOTE remote;
  CTUI_TEST_ASSERT(
      ctui_wm_mail_remote_load(&remote, path) == 0 && remote.n == 0 &&
          !ctui_wm_mail_remote_has(&remote, "Ann <ann@example.com>"),
      "no file yet: nobody");
  CTUI_TEST_ASSERT(
      ctui_wm_mail_remote_add(&remote, "Ann <ANN@example.com>") == 0 &&
          ctui_wm_mail_remote_add(&remote, "ann@example.com") == 0 &&
          remote.n == 1 &&
          ctui_wm_mail_remote_add(&remote, "no address") == -1 &&
          ctui_wm_mail_remote_has(&remote, "Someone Else <ann@EXAMPLE.com>") &&
          !ctui_wm_mail_remote_has(&remote, "bob@x.test"),
      "said yes to: by address, whatever the name or case, once");
  ctui_wm_mail_remote_free(&remote);
  struct stat file_info;
  CTUI_TEST_ASSERT(
      stat(path, &file_info) == 0 && (file_info.st_mode & 0777) == 0600 &&
          ctui_wm_mail_remote_load(&remote, path) == 0 && remote.n == 1 &&
          ctui_wm_mail_remote_has(&remote, "ann@example.com"),
      "kept: the file (0600, its folder made) read back");
  ctui_wm_mail_remote_free(&remote);
  unlink(path);
  snprintf(path, sizeof path, "%s/sub", dir);
  rmdir(path);
  rmdir(dir);
}

int main(void) {
  ctui_log_init(E_ERR);
  test_bodies();
  test_dates();
  test_folders();
  test_parts();
  test_remote();
  test_msg();
  test_imapc_reader();
  test_session();
  test_sets();
  test_store();
  test_resync();

  return ctui_test_summary();
}
