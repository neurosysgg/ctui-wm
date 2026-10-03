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

static char *text_of(const char *enc, const char *cs, int flowed, int delsp,
                     const char *s) {
  CTUI_WM_BUF b = {0};
  ctui_wm_mail_text(enc, cs, flowed, delsp, s, strlen(s), &b);
  return b.s;
}

static void test_bodies(void) {
  CTUI_WM_BUF b = {0};
  const char *qp = "Gr=C3=BC=C3=9Fe, a soft=\r\n break =  \r\nand =3D, =XY =";
  ctui_wm_mail_decode("Quoted-Printable", qp, strlen(qp), &b);
  CTUI_TEST_ASSERT(b.s && !strcmp(b.s, "Grüße, a soft break and =, =XY "),
                   "QP: escapes, soft breaks (with blanks), a stray '=' "
                   "kept: \"%s\"",
                   b.s ? b.s : "(null)");
  free(b.s);
  b = (CTUI_WM_BUF){0};
  ctui_wm_mail_decode("base64", "aGVs\r\nbG8=", 10, &b);
  CTUI_TEST_ASSERT(b.len == 5 && !memcmp(b.s, "hello", 5),
                   "base64 across lines");
  free(b.s);
  b = (CTUI_WM_BUF){0};
  ctui_wm_mail_decode("7bit", "", 0, &b);
  CTUI_TEST_ASSERT(b.s && b.len == 0, "an empty part: an empty string");
  free(b.s);

  char *t = text_of("quoted-printable", "iso-8859-1", 0, 0,
                    "M=FCller\r\nline two\r\x00nul");
  CTUI_TEST_ASSERT(t && !strcmp(t, "Müller\nline two\n"),
                   "text: latin-1 to UTF-8, CRLF and CR to LF: \"%s\"",
                   t ? t : "(null)");
  free(t);
  const char *fl = "a flowed \nline and \nits end.\n> quoted \n> on\n"
                   ">> two \n> one\n-- \nsig\n";
  t = text_of(NULL, NULL, 1, 0, fl);
  CTUI_TEST_ASSERT(t && !strcmp(t, "a flowed line and its end.\n"
                                   "> quoted on\n"
                                   ">> two \n"
                                   "> one\n"
                                   "-- \n"
                                   "sig\n"),
                   "flowed: joined per quote depth; a depth change ends "
                   "one; \"-- \" stays: \"%s\"",
                   t ? t : "(null)");
  free(t);
  t = text_of(NULL, NULL, 1, 1, "split wo \nrd,  space- \n stuffed\n");
  CTUI_TEST_ASSERT(t && !strcmp(t, "split word,  space-stuffed\n"),
                   "flowed with DelSp: the soft space dropped, stuffing "
                   "gone: \"%s\"",
                   t ? t : "(null)");
  free(t);

  b = (CTUI_WM_BUF){0};
  const char *ext = "utf-8'de'Gr%C3%BC%C3%9Fe%20a.pdf";
  ctui_wm_mail_ext_value(ext, strlen(ext), &b);
  CTUI_TEST_ASSERT(b.s && !strcmp(b.s, "Grüße a.pdf"),
                   "RFC 2231: charset'lang'percent: \"%s\"",
                   b.s ? b.s : "(null)");
  free(b.s);
  b = (CTUI_WM_BUF){0};
  ext = "iso-8859-1''%FC";
  ctui_wm_mail_ext_value(ext, strlen(ext), &b);
  CTUI_TEST_ASSERT(b.s && !strcmp(b.s, "ü"), "RFC 2231: latin-1");
  free(b.s);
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
  char d[32];
  ctui_wm_mail_date_short(1790671320, now, d, sizeof d);
  CTUI_TEST_ASSERT(!strcmp(d, "08:42"), "short: today -> the time (%s)", d);
  ctui_wm_mail_date_short(1790503200, now, d, sizeof d);
  CTUI_TEST_ASSERT(!strcmp(d, "Sun 10:00"),
                   "short: this week -> day + time "
                   "(%s)",
                   d);
  ctui_wm_mail_date_short(1788253200, now, d, sizeof d);
  CTUI_TEST_ASSERT(!strcmp(d, "Sep 01"), "short: this year -> month day (%s)",
                   d);
  ctui_wm_mail_date_short(1767171600, now, d, sizeof d);
  CTUI_TEST_ASSERT(!strcmp(d, "2025-12-31"), "short: before -> the date (%s)",
                   d);
  ctui_wm_mail_date_short(-1, now, d, sizeof d);
  CTUI_TEST_ASSERT(!d[0], "short: none -> \"\"");
}

static const char *mutf7(const char *s) {
  static char out[256];
  CTUI_WM_BUF b = {0};
  ctui_wm_mail_mutf7(s, &b);
  snprintf(out, sizeof out, "%s", b.s ? b.s : "");
  free(b.s);
  return out;
}

static int list_into(const char *line, CTUI_WM_MAIL_FOLDER *f) {
  CTUI_WM_IMAP_RESP r;
  if (ctui_wm_imap_parse(line, strlen(line), &r, g_err, sizeof g_err) != 0) {
    return 0;
  }
  int ok = ctui_wm_mail_folder_from(&r, f);
  ctui_wm_imap_free(&r);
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
  CTUI_WM_MAIL_FOLDER f[10];
  int n = 0;
  for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
    n += list_into(lines[i], &f[n]);
  }
  CTUI_WM_MAIL_FOLDER x;
  CTUI_TEST_ASSERT(n == 10 && !list_into("* 3 EXISTS", &x) &&
                       !list_into("* LIST () \"/\" \"\"", &x),
                   "LIST: every reply read, others not (%d)", n);
  ctui_wm_mail_folders_sort(f, n);
  static const char *const order[] = {"inbox",   "Entw&APw-rfe",
                                      "Spam",    "Deleted Items",
                                      "[Gmail]", "[Gmail]/Sent Mail",
                                      "Alpha",   "Alpha/Kid",
                                      "Flat",    "Zeta"};
  int ordered = 1;
  for (int i = 0; i < n; i++) {
    if (strcmp(f[i].name, order[i]) != 0) {
      ordered = 0;
      fprintf(stderr, "  %d: %s\n", i, f[i].name);
    }
  }
  CTUI_TEST_ASSERT(ordered, "folders: INBOX, Drafts, Junk, Trash, then the "
                            "rest by name, each folder's kids after it");
  CTUI_TEST_ASSERT(f[0].special == CTUI_WM_MAIL_F_INBOX &&
                       !strcmp(f[0].label, "Inbox"),
                   "INBOX in any case, shown as Inbox");
  CTUI_TEST_ASSERT(f[1].special == CTUI_WM_MAIL_F_DRAFTS &&
                       !strcmp(f[1].label, "Entwürfe") &&
                       f[2].special == CTUI_WM_MAIL_F_JUNK,
                   "known names where the server says nothing");
  CTUI_TEST_ASSERT(f[4].noselect && f[5].depth == 1 && f[5].delim == '/' &&
                       f[5].special == CTUI_WM_MAIL_F_SENT &&
                       !strcmp(f[5].label, "Sent Mail") && f[8].delim == 0,
                   "\\Noselect, depth and label under a parent, \\Sent, no "
                   "delimiter");
}

static int parts_of(const char *bs, CTUI_WM_MAIL_PARTS *ps) {
  char line[4096];
  snprintf(line, sizeof line, "* 1 FETCH (BODYSTRUCTURE %s)", bs);
  CTUI_WM_IMAP_RESP r;
  if (ctui_wm_imap_parse(line, strlen(line), &r, g_err, sizeof g_err) != 0) {
    fprintf(stderr, "  %s\n", g_err);
    return -1;
  }
  int rc = ctui_wm_mail_parts(
      ctui_wm_imap_item(&r.data.items[2], "BODYSTRUCTURE"), ps);
  ctui_wm_imap_free(&r);
  return rc;
}

static void test_parts(void) {
  CTUI_WM_MAIL_PARTS ps;
  int rc =
      parts_of("(\"TEXT\" \"PLAIN\" (\"CHARSET\" \"utf-8\" \"FORMAT\" "
               "\"flowed\" \"DelSp\" \"Yes\") NIL NIL \"QUOTED-PRINTABLE\" "
               "120 4 NIL NIL NIL NIL)",
               &ps);
  CTUI_TEST_ASSERT(
      rc == 0 && ps.n == 1 && !strcmp(ps.p[0].section, "1") &&
          !strcmp(ps.p[0].charset, "utf-8") && ps.p[0].flowed &&
          ps.p[0].delsp && !strcmp(ps.p[0].encoding, "quoted-printable") &&
          ps.p[0].size == 120 &&
          ps.p[0].show == (CTUI_WM_MAIL_SHOW_PLAIN | CTUI_WM_MAIL_SHOW_HTML) &&
          !ps.p[0].listed,
      "one text part: section 1, its parameters, shown either "
      "way");
  ctui_wm_mail_parts_free(&ps);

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
      &ps);
  CTUI_TEST_ASSERT(rc == 0 && ps.n == 8, "mixed: 8 parts (%d)", ps.n);
  if (rc == 0 && ps.n == 8) {
    CTUI_TEST_ASSERT(!strcmp(ps.p[1].subtype, "alternative") &&
                         !strcmp(ps.p[2].section, "1.1") &&
                         !strcmp(ps.p[4].section, "1.2.1") &&
                         !strcmp(ps.p[5].section, "1.2.2") &&
                         !strcmp(ps.p[6].section, "2") &&
                         !strcmp(ps.p[7].section, "3"),
                     "mixed: the sections numbered as IMAP does");
    CTUI_TEST_ASSERT(ps.p[2].show == CTUI_WM_MAIL_SHOW_PLAIN &&
                         ps.p[4].show == CTUI_WM_MAIL_SHOW_HTML,
                     "alternative: plain for plain, the related HTML for "
                     "HTML");
    CTUI_TEST_ASSERT(!ps.p[5].listed && !ps.p[5].show,
                     "related: its image is the HTML's, not an attachment");
    CTUI_TEST_ASSERT(!strcmp(ps.p[5].cid, "logo@x") && !ps.p[4].cid[0],
                     "its Content-ID without the brackets: \"%s\"",
                     ps.p[5].cid);
    CTUI_TEST_ASSERT(ps.p[6].listed && !strcmp(ps.p[6].name, "Grüße.pdf") &&
                         ps.p[6].attachment && ps.p[6].size == 30000,
                     "an attachment, its RFC 2231 name: \"%s\"", ps.p[6].name);
    CTUI_TEST_ASSERT(ps.p[7].listed && !strcmp(ps.p[7].name, "fw.eml") &&
                         !strcmp(ps.p[7].type, "message"),
                     "an attached message: listed whole, its disposition "
                     "read past the envelope and body");
  }
  ctui_wm_mail_parts_free(&ps);

  rc = parts_of("(\"APPLICATION\" \"OCTET-STREAM\" NIL NIL NIL \"BASE64\" 10 "
                "NIL (\"ATTACHMENT\" (\"FILENAME*0*\" \"utf-8''a%C3\" "
                "\"FILENAME*1*\" \"%BCb\" \"FILENAME*2\" \".txt\")) NIL NIL)",
                &ps);
  CTUI_TEST_ASSERT(rc == 0 && ps.n == 1 && ps.p[0].listed &&
                       !strcmp(ps.p[0].name, "aüb.txt"),
                   "RFC 2231 pieces, a character split between two: \"%s\"",
                   rc == 0 ? ps.p[0].name : "");
  ctui_wm_mail_parts_free(&ps);

  rc =
      parts_of("((\"TEXT\" \"PLAIN\" NIL NIL NIL \"7BIT\" 1 1 NIL NIL NIL NIL)"
               "(\"TEXT\" \"HTML\" NIL NIL NIL \"7BIT\" 1 1 NIL NIL NIL NIL)"
               "(\"TEXT\" \"CALENDAR\" (\"METHOD\" \"REQUEST\" \"NAME\" "
               "\"=?UTF-8?B?w6RiYy5pY3M=?=\") NIL NIL \"7BIT\" 1 1 NIL NIL NIL "
               "NIL) \"ALTERNATIVE\" NIL NIL NIL NIL)",
               &ps);
  CTUI_TEST_ASSERT(rc == 0 && ps.n == 4 &&
                       ps.p[1].show == CTUI_WM_MAIL_SHOW_PLAIN &&
                       ps.p[2].show == CTUI_WM_MAIL_SHOW_HTML &&
                       ps.p[3].listed && !strcmp(ps.p[3].name, "äbc.ics"),
                   "an invite: its calendar listed, the name's encoded "
                   "word decoded");
  ctui_wm_mail_parts_free(&ps);

  rc = parts_of("((\"TEXT\" \"HTML\" NIL NIL NIL \"7BIT\" 1 1 NIL NIL NIL NIL)"
                "(\"TEXT\" \"PLAIN\" NIL NIL NIL \"7BIT\" 1 1 NIL (\"INLINE\" "
                "NIL) NIL NIL) \"MIXED\" NIL NIL NIL NIL)",
                &ps);
  CTUI_TEST_ASSERT(
      rc == 0 && ps.n == 3 &&
          ps.p[1].show == (CTUI_WM_MAIL_SHOW_PLAIN | CTUI_WM_MAIL_SHOW_HTML) &&
          ps.p[2].show == (CTUI_WM_MAIL_SHOW_PLAIN | CTUI_WM_MAIL_SHOW_HTML),
      "mixed: every inline text part shown, in order");
  ctui_wm_mail_parts_free(&ps);

  /* the fuzzer's find: a long name cut mid-character */
  char bs[1400], nm[700];
  size_t k = 0;
  for (int i = 0; i < 300; i++) {
    k += (size_t)snprintf(nm + k, sizeof nm - k, "\xc3\xa9");
  }
  snprintf(bs, sizeof bs,
           "(\"APPLICATION\" \"PDF\" (\"NAME\" \"x%s\") NIL NIL \"BASE64\" 1 "
           "NIL NIL NIL NIL)",
           nm);
  rc = parts_of(bs, &ps);
  CTUI_TEST_ASSERT(rc == 0 && strlen(ps.p[0].name) % 2 == 1 &&
                       strlen(ps.p[0].name) > 250,
                   "a long name cut between characters (%zu)",
                   rc == 0 ? strlen(ps.p[0].name) : 0);
  ctui_wm_mail_parts_free(&ps);
  CTUI_TEST_ASSERT(parts_of("NIL", &ps) == -1 && parts_of("()", &ps) == -1,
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
  CTUI_WM_IMAP_RESP r;
  int ok = ctui_wm_imap_parse(line, strlen(line), &r, g_err, sizeof g_err) == 0;
  CTUI_TEST_ASSERT(ok, "a FETCH parses");
  if (!ok) {
    return;
  }
  const CTUI_WM_IMAP_VAL *l = &r.data.items[2];
  CTUI_WM_MAIL_SUMMARY m;
  CTUI_TEST_ASSERT(ctui_wm_mail_summary(12, l, &m) && m.seq == 12 &&
                       m.uid == 99 &&
                       m.flags == (CTUI_WM_MAIL_SEEN | CTUI_WM_MAIL_FLAGGED |
                                   CTUI_WM_MAIL_FORWARDED) &&
                       m.date == 1790668800 && m.size == 2048 &&
                       !strcmp(m.from, "Anna Berg") &&
                       !strcmp(m.to, "Bob +1") && !strcmp(m.subject, "Grüße"),
                   "summary: flags, the Date header's time, names, \"+1\", "
                   "the subject decoded");
  CTUI_WM_MAIL_HEAD h;
  CTUI_TEST_ASSERT(ctui_wm_mail_head(l, &h) == 0 && h.uid == 99 &&
                       !strcmp(h.from, "Anna Berg <anna@x.de>") &&
                       !strcmp(h.to, "Bob <bob@y.de>, carl@z.de") &&
                       !strcmp(h.cc, "Dora <d@w.de>") && !h.reply_to[0] &&
                       !strcmp(h.message_id, "<id@x>") && h.parts.n == 1,
                   "head: addresses in full, a Reply-To that's the sender "
                   "left out");
  ctui_wm_mail_head_free(&h);
  ctui_wm_imap_free(&r);

  line = "* 1 FETCH (UID 5 ENVELOPE (\"bad date\" NIL ((NIL NIL \"x\" "
         "\"y\")) NIL NIL ((NIL NIL \"undisclosed-recipients\" NIL)(NIL NIL "
         "NIL NIL)) NIL NIL NIL NIL) INTERNALDATE \"01-Sep-2026 09:00:00 "
         "+0000\")";
  ctui_wm_imap_parse(line, strlen(line), &r, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(ctui_wm_mail_summary(1, &r.data.items[2], &m) &&
                       m.date == 1788253200 && !strcmp(m.from, "x@y") &&
                       !m.to[0] && !m.subject[0] && m.size == -1 && !m.flags,
                   "summary: a bad Date -> INTERNALDATE; a group only -> no "
                   "recipient");
  CTUI_TEST_ASSERT(!ctui_wm_mail_summary(1, &(CTUI_WM_IMAP_VAL){0}, &m) &&
                       ctui_wm_mail_head(&r.data.items[2], &h) == -1,
                   "no ENVELOPE / no BODYSTRUCTURE: refused");
  ctui_wm_imap_free(&r);
  /* long names cut at a character's start (the fuzzer's find: the "To"
   * was cut mid-character) */
  char big[4096], name[256];
  size_t k = 0;
  for (int i = 0; i < 100; i++) {
    k += (size_t)snprintf(name + k, sizeof name - k, "\xc3\xa9");
  }
  snprintf(big, sizeof big,
           "* 1 FETCH (UID 5 ENVELOPE (NIL \"%s%s%s\" ((\"%s\" NIL \"x\" "
           "\"y\")) NIL NIL ((\"%s\" NIL \"b\" \"y\")) NIL NIL NIL NIL))",
           name, name, name, name, name);
  ctui_wm_imap_parse(big, strlen(big), &r, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(ctui_wm_mail_summary(1, &r.data.items[2], &m) &&
                       strlen(m.to) % 2 == 0 && strlen(m.to) >= 120 &&
                       strlen(m.from) % 2 == 0 && strlen(m.subject) % 2 == 0 &&
                       strlen(m.subject) >= 250,
                   "summary: long names and subjects cut between characters "
                   "(%zu, %zu, %zu)",
                   strlen(m.to), strlen(m.from), strlen(m.subject));
  ctui_wm_imap_free(&r);
  char size[16];
  ctui_wm_mail_size(999, size, sizeof size);
  CTUI_TEST_ASSERT(!strcmp(size, "999 B"), "size: bytes");
  ctui_wm_mail_size(1234567, size, sizeof size);
  CTUI_TEST_ASSERT(!strcmp(size, "1.2 MB"), "size: MB");
}

#define ENV1                                                                   \
  "ENVELOPE (\"Tue, 29 Sep 2026 08:00:00 +0000\" \"hi\" ((\"Ann\" NIL \"a\" "  \
  "\"x.de\")) NIL NIL ((NIL NIL \"b\" \"y.de\")) NIL NIL NIL NIL)"

static void on_sum(const CTUI_WM_MAIL_SUMMARY *m, void *ud) {
  CTUI_WM_MAIL_SUMMARY *out = ud;
  if (m->seq >= 1 && m->seq <= 3) {
    out[m->seq - 1] = *m;
  }
}

static int g_pushes; /* untagged FETCHes that weren't the command's */

static void on_other(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r, void *ud) {
  (void)s;
  (void)ud;
  if (r->data.n >= 2 && ctui_wm_imap_is(&r->data.items[1], "FETCH")) {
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
  CTUI_WM_IMAPC c;
  if (ctui_wm_imapc_open(&c, "127.0.0.1", port, CTUI_WM_MAIL_TLS_NONE, 5000,
                         g_err, sizeof g_err) != 0) {
    CTUI_TEST_ASSERT(0, "open (%s)", g_err);
    server_status(pid);
    return;
  }
  c.untagged = on_other;
  CTUI_WM_MAIL_FOLDER *f;
  int n;
  CTUI_TEST_ASSERT(ctui_wm_imapc_list(&c, &f, &n, g_err, sizeof g_err) == 0 &&
                       n == 2 && f[0].special == CTUI_WM_MAIL_F_INBOX &&
                       f[1].special == CTUI_WM_MAIL_F_SENT,
                   "LIST with SPECIAL-USE: sorted, a folder listed twice "
                   "once (%d)",
                   n);
  free(f);
  CTUI_WM_IMAPC_STATUS st;
  CTUI_TEST_ASSERT(
      ctui_wm_imapc_select(&c, "INBOX", &st, g_err, sizeof g_err) == 0 &&
          st.messages == 3 && st.uidvalidity == 9,
      "SELECT");
  CTUI_WM_MAIL_SUMMARY sums[3] = {0};
  CTUI_TEST_ASSERT(ctui_wm_imapc_summaries(&c, "10 30", on_sum, sums, g_err,
                                           sizeof g_err) == -1,
                   "summaries: a set that isn't one refused before sending");
  int rc =
      ctui_wm_imapc_summaries(&c, "10,30", on_sum, sums, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(rc == 0 && sums[2].uid == 30 && sums[0].uid == 10 &&
                       !sums[1].uid && g_pushes == 1 && sums[2].size == 10 &&
                       !strcmp(sums[2].from, "Ann") &&
                       !strcmp(sums[2].to, "b@y.de"),
                   "summaries: two lines, a flag change passed on");
  CTUI_WM_MAIL_HEAD h;
  CTUI_TEST_ASSERT(ctui_wm_imapc_head(&c, 30, &h, g_err, sizeof g_err) == 0 &&
                       h.uid == 30 && h.parts.n == 1 &&
                       !strcmp(h.subject, "hi"),
                   "head: envelope and structure");
  ctui_wm_mail_head_free(&h);
  CTUI_TEST_ASSERT(ctui_wm_imapc_head(&c, 31, &h, g_err, sizeof g_err) == -1 &&
                       strstr(g_err, "no such message"),
                   "head: a message gone -> said so");
  const char *secs[] = {"1", "2"};
  CTUI_WM_BUF out[2] = {{0}};
  rc = ctui_wm_imapc_sections(&c, 30, secs, 2, 100, out, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(rc == 0 && out[0].len == 7 &&
                       !memcmp(out[0].s, "hel\r\nlo", 7) && out[1].s &&
                       out[1].len == 0,
                   "sections: a literal and a NIL, partial fetches");
  free(out[0].s);
  free(out[1].s);
  const char *bad[] = {"1 BODY"};
  CTUI_TEST_ASSERT(
      ctui_wm_imapc_sections(&c, 30, bad, 1, 0, out, g_err, sizeof g_err) == -1,
      "sections: a bad section refused before sending");
  CTUI_TEST_ASSERT(
      ctui_wm_imapc_store(&c, 30, 1, "\\Seen", g_err, sizeof g_err) == 0 &&
          ctui_wm_imapc_store(&c, 30, 0, "\\Seen \\Flagged", g_err,
                              sizeof g_err) == 0 &&
          ctui_wm_imapc_store(&c, 30, 1, "x) (y", g_err, sizeof g_err) == -1,
      "STORE: add, take off; a list's parens refused");
  ctui_wm_imapc_close(&c);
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

static void on_ev(CTUI_WM_MAIL_EV *e, void *ud) {
  GOT *g = ud;
  pthread_mutex_lock(&g->lock);
  if (g->n < 16) {
    g->ev[g->n] = *e;
    /* the lists: only their first item kept */
    g->ev[g->n].folders = NULL;
    g->ev[g->n].sums = NULL;
    g->ev[g->n].uids = NULL;
    g->n++;
  }
  pthread_mutex_unlock(&g->lock);
  if (e->kind == CTUI_WM_MAIL_EV_CHANGED) {
    ctui_wm_mail_session_stop(g->s);
  }
  ctui_wm_mail_ev_free(e);
  free(e);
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
  CTUI_WM_MAIL_ACCOUNT a = {0};
  snprintf(a.id, sizeof a.id, "account1");
  snprintf(a.in.type, sizeof a.in.type, "imap");
  snprintf(a.in.host, sizeof a.in.host, "127.0.0.1");
  snprintf(a.in.user, sizeof a.in.user, "a@example.de");
  a.in.port = port;
  a.in.tls = CTUI_WM_MAIL_TLS_NONE;
  a.in.auth = CTUI_WM_MAIL_AUTH_PASSWORD;
  CTUI_WM_MAIL_SESSION s = {
      .a = &a, .index = 1, .secret = "secret", .timeout_ms = 5000};
  GOT g = {.lock = PTHREAD_MUTEX_INITIALIZER, .s = &s};
  s.report = on_ev;
  s.ud = &g;
  CTUI_TEST_ASSERT(ctui_wm_mail_session_init(&s) == 0, "session: init");
  CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_FOLDERS, .id = 1};
  ctui_wm_mail_session_ask(&s, &q);
  q = (CTUI_WM_MAIL_REQ){.kind = CTUI_WM_MAIL_REQ_OPEN, .id = 2};
  snprintf(q.mailbox, sizeof q.mailbox, "Nope");
  ctui_wm_mail_session_ask(&s, &q);
  q.id = 3;
  snprintf(q.mailbox, sizeof q.mailbox, "INBOX");
  ctui_wm_mail_session_ask(&s, &q);
  pthread_t th;
  pthread_create(&th, NULL, ctui_wm_mail_session_run, &s);
  pthread_join(th, NULL);
  CTUI_TEST_ASSERT(server_status(pid) == 0,
                   "session: login, LIST, a refused SELECT, SELECT, SEARCH, "
                   "STATUS of the other folder, IDLE, the push, quit");
  static const int kinds[] = {CTUI_WM_MAIL_EV_STATE,  CTUI_WM_MAIL_EV_FOLDERS,
                              CTUI_WM_MAIL_EV_ERROR,  CTUI_WM_MAIL_EV_OPENED,
                              CTUI_WM_MAIL_EV_STATUS, CTUI_WM_MAIL_EV_CHANGED};
  int ok = g.n == 6;
  for (int i = 0; ok && i < 6; i++) {
    ok = g.ev[i].kind == kinds[i] && g.ev[i].account == 1;
  }
  CTUI_TEST_ASSERT(ok,
                   "session: online, folders, the error, opened, the "
                   "other's counts, the change (%d events)",
                   g.n);
  if (ok) {
    CTUI_TEST_ASSERT(g.ev[0].online && g.ev[1].n == 2 && g.ev[1].id == 1,
                     "session: online; two folders, the request's id");
    CTUI_TEST_ASSERT(g.ev[2].req == CTUI_WM_MAIL_REQ_OPEN && g.ev[2].id == 2 &&
                         strstr(g.ev[2].err, "no such folder") &&
                         !strcmp(g.ev[2].mailbox, "Nope"),
                     "session: a refused folder -> ERROR, the connection "
                     "kept");
    CTUI_TEST_ASSERT(g.ev[3].id == 3 && g.ev[3].messages == 3 &&
                         g.ev[3].unseen == 1 && g.ev[3].uidvalidity == 9 &&
                         !g.ev[3].reopened && g.ev[3].nuids == 3 &&
                         g.ev[3].fresh,
                     "session: INBOX opened: count, unseen, UIDVALIDITY, "
                     "its UIDs (nothing known: fresh)");
    CTUI_TEST_ASSERT(!strcmp(g.ev[4].mailbox, "Archive") &&
                         g.ev[4].messages == 7 && g.ev[4].unseen == 2,
                     "session: the other folder's counts, asked while idle");
    CTUI_TEST_ASSERT(g.ev[5].messages == 4 && !g.ev[5].expunged &&
                         !strcmp(g.ev[5].mailbox, "INBOX"),
                     "session: mail pushed mid-IDLE -> CHANGED, 4 now");
  }
  ctui_wm_mail_session_free(&s);
}

/* --- b2: the header cache --- */

static int uids_are(const unsigned *u, int n, const unsigned *want, int nw) {
  if (n != nw) {
    return 0;
  }
  for (int i = 0; i < n; i++) {
    if (u[i] != want[i]) {
      return 0;
    }
  }
  return 1;
}

static void test_sets(void) {
  unsigned *u;
  int n;
  static const unsigned w1[] = {1, 2, 3, 4, 5, 7};
  CTUI_TEST_ASSERT(ctui_wm_imap_set_parse("7,1:3,5:4,2", 100, &u, &n) == 0 &&
                       uids_are(u, n, w1, 6),
                   "set: ranges either way round, sorted, each once");
  free(u);
  CTUI_TEST_ASSERT(ctui_wm_imap_set_parse("", 100, &u, &n) == 0 && !u && !n,
                   "set: empty");
  const char *bad[] = {"0",  "*", "1:*", "1,",         ",1", "1,,2",
                       "1:", "a", "1 2", "4294967296", "1:5"};
  int ok = 1;
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    int limit = i + 1 == sizeof bad / sizeof *bad ? 4 : 100;
    if (ctui_wm_imap_set_parse(bad[i], limit, &u, &n) != -1) {
      ok = 0;
      free(u);
    }
  }
  CTUI_TEST_ASSERT(ok, "set: 0, '*', stray commas, junk, past 2^32 and "
                       "past the limit refused");
  CTUI_TEST_ASSERT(ctui_wm_imap_set_parse("4294967295", 5, &u, &n) == 0 &&
                       n == 1 && u[0] == 4294967295u,
                   "set: the biggest UID");
  free(u);
  static const unsigned w2[] = {1, 2, 3, 5, 7, 8};
  CTUI_WM_BUF b = {0};
  ctui_wm_imap_set_of(&b, w2, 6);
  CTUI_TEST_ASSERT(b.s && !strcmp(b.s, "1:3,5,7:8"), "set: written as runs");
  free(b.s);
}

static CTUI_WM_MAIL_SUMMARY sum(unsigned uid, unsigned flags,
                                const char *subject) {
  CTUI_WM_MAIL_SUMMARY m = {
      .uid = uid, .flags = flags, .date = 1700000000, .size = 1234};
  snprintf(m.from, sizeof m.from, "Ann \t Example");
  snprintf(m.to, sizeof m.to, "b@y.de");
  snprintf(m.subject, sizeof m.subject, "%s", subject);
  return m;
}

static int rm_tree(const char *dir) {
  DIR *d = opendir(dir);
  if (!d) {
    return -1;
  }
  struct dirent *e;
  while ((e = readdir(d))) {
    if (e->d_name[0] == '.') {
      continue;
    }
    char p[4200];
    snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
    if (e->d_type == DT_DIR) {
      rm_tree(p);
    } else {
      unlink(p);
    }
  }
  closedir(d);
  return rmdir(dir);
}

static void test_store(void) {
  static unsigned uids[] = {3, 4, 5, 9};
  CTUI_WM_MAIL_SUMMARY sums[2] = {sum(4, CTUI_WM_MAIL_SEEN, "hi\nthere"),
                                  sum(9, 0, "Grüße")};
  CTUI_WM_MAIL_BOX b = {9, 120, 10, uids, 4, sums, 2};
  CTUI_WM_BUF t = {0};
  ctui_wm_mail_hcache_box_format("Entw&APw-rfe", &b, &t);
  CTUI_TEST_ASSERT(t.s && strstr(t.s, "uids 3:5,9\n") &&
                       strstr(t.s, "\thi there\n") &&
                       strstr(t.s, "Ann   Example"),
                   "header cache: UIDs as a set, control bytes as spaces");
  CTUI_WM_MAIL_BOX r;
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_box_parse(t.s, t.len, "Entw&APw-rfe", &r) == 0 &&
          r.validity == 9 && r.modseq == 120 && r.uidnext == 10 &&
          uids_are(r.uids, r.n, uids, 4) && r.nsums == 2 &&
          r.sums[0].uid == 4 && r.sums[0].flags == CTUI_WM_MAIL_SEEN &&
          r.sums[1].date == 1700000000 && r.sums[1].size == 1234 &&
          !strcmp(r.sums[1].subject, "Grüße") &&
          !strcmp(r.sums[1].to, "b@y.de"),
      "header cache: a folder read back as written");
  ctui_wm_mail_box_free(&r);
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_box_parse(t.s, t.len, "INBOX", &r) == -1 && !r.uids,
      "header cache: another mailbox's file is a miss");
  free(t.s);
  const char *messy = "ctui-mail-box 1\nmailbox INBOX\nvalidity 7\n"
                      "m 5 0 1 2\ta\tb\tlater\n"
                      "m 0 0 1 2\ta\tb\tuid 0\n"
                      "m 3 0 1\ta\tb\tshort\n"
                      "m 4 0 1 2\ta\tb\n"
                      "m 2 1 -5 2\ta\tb\tearly\n"
                      "m 5 0 1 2\ta\tb\tagain\n"
                      "uids 2:5\nwhat is this\nmodseq x";
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_box_parse(messy, strlen(messy), "INBOX", &r) == 0 &&
          r.validity == 7 && r.modseq == -1 && r.n == 4 && r.nsums == 2 &&
          r.sums[0].uid == 2 && r.sums[0].date == -1 && r.sums[1].uid == 5,
      "header cache: bad lines skipped, lines sorted by UID and once each");
  ctui_wm_mail_box_free(&r);
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_box_parse("ctui-mail-box 2\n", 16, "INBOX", &r) == -1,
      "header cache: another format version is a miss");

  CTUI_WM_MAIL_FOLDER f[3] = {{.name = "INBOX",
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
  char dir[1024], want[1100];
  snprintf(want, sizeof want, "%s/ctui-mail/me_x@imap.example.de", base);
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_dir(&a, dir, sizeof dir) == 0 && !strcmp(dir, want),
      "header cache: an account's folder, '/' made safe (%s)", dir);
  CTUI_WM_MAIL_FOLDER *lf;
  int ln;
  CTUI_TEST_ASSERT(ctui_wm_mail_hcache_folders_load(dir, &lf, &ln) == 0,
                   "header cache: no folders file yet");
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_folders_save(dir, f, 3) == 0 &&
          ctui_wm_mail_hcache_folders_load(dir, &lf, &ln) == 1 && ln == 3 &&
          !strcmp(lf[2].name, "Lists/c") && lf[2].depth == 1 &&
          lf[2].delim == '/' && lf[1].noselect && lf[1].messages == -1 &&
          lf[0].special == CTUI_WM_MAIL_F_INBOX && lf[0].unseen == 3,
      "header cache: folders saved (folder made) and read back");
  free(lf);
  CTUI_TEST_ASSERT(ctui_wm_mail_hcache_box_save(dir, "INBOX", &b) == 0 &&
                       ctui_wm_mail_hcache_box_save(dir, "Lists/c", &b) == 0 &&
                       ctui_wm_mail_hcache_box_save(dir, "Gone", &b) == 0 &&
                       ctui_wm_mail_hcache_box_load(dir, "INBOX", &r) == 1 &&
                       r.nsums == 2 && r.n == 4,
                   "header cache: a folder saved and loaded");
  ctui_wm_mail_box_free(&r);
  struct stat st;
  char path[1200];
  snprintf(path, sizeof path, "%s/folders", dir);
  CTUI_TEST_ASSERT(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600 &&
                       stat(dir, &st) == 0 && (st.st_mode & 0777) == 0700,
                   "header cache: files 0600 in a 0700 folder");
  CTUI_TEST_ASSERT(
      ctui_wm_mail_hcache_prune(dir, f, 3) == 1 &&
          ctui_wm_mail_hcache_box_load(dir, "Gone", &r) == 0 &&
          ctui_wm_mail_hcache_box_load(dir, "Lists/c", &r) == 1,
      "header cache: a folder no longer listed pruned, the rest kept");
  ctui_wm_mail_box_free(&r);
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

static void on_one(CTUI_WM_MAIL_EV *e, void *ud) {
  ONE *o = ud;
  if (e->kind == CTUI_WM_MAIL_EV_OPENED || e->kind == CTUI_WM_MAIL_EV_ERROR) {
    if (!o->have) {
      o->got = *e;
      o->have = 1;
      free(e);
    } else {
      ctui_wm_mail_ev_free(e);
      free(e);
    }
    ctui_wm_mail_session_stop(o->s);
    return;
  }
  ctui_wm_mail_ev_free(e);
  free(e);
}

static int open_one(const char *greet, const STEP *steps, int n,
                    const CTUI_WM_MAIL_REQ *req, CTUI_WM_MAIL_EV *out) {
  int port;
  pid_t pid = imap_server(greet, steps, n, &port);
  CTUI_WM_MAIL_ACCOUNT a = {0};
  snprintf(a.id, sizeof a.id, "account1");
  snprintf(a.in.type, sizeof a.in.type, "imap");
  snprintf(a.in.host, sizeof a.in.host, "127.0.0.1");
  snprintf(a.in.user, sizeof a.in.user, "a@example.de");
  a.in.port = port;
  a.in.auth = CTUI_WM_MAIL_AUTH_PASSWORD;
  CTUI_WM_MAIL_SESSION s = {
      .a = &a, .secret = "secret", .timeout_ms = 5000, .report = on_one};
  ONE o = {.s = &s};
  s.ud = &o;
  ctui_wm_mail_session_init(&s);
  CTUI_WM_MAIL_REQ q = *req;
  if (req->uids) {
    q.uids = malloc((size_t)req->nuids * sizeof *q.uids);
    memcpy(q.uids, req->uids, (size_t)req->nuids * sizeof *q.uids);
  }
  q.set = req->set ? strdup(req->set) : NULL;
  ctui_wm_mail_session_ask(&s, &q);
  pthread_t th;
  pthread_create(&th, NULL, ctui_wm_mail_session_run, &s);
  pthread_join(th, NULL);
  ctui_wm_mail_session_free(&s);
  *out = o.got;
  return server_status(pid);
}

/* e's flag updates hold uid with flags */
static int has_flags(const CTUI_WM_MAIL_EV *e, unsigned uid, unsigned flags) {
  for (int i = 0; i < e->n; i++) {
    if (e->sums[i].uid == uid && e->sums[i].flags == flags) {
      return 1;
    }
  }
  return 0;
}

static void test_resync(void) {
  static unsigned known[] = {10, 20, 30};
  CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_OPEN,
                        .validity = 9,
                        .modseq = 100,
                        .uidnext = 31,
                        .uids = known,
                        .nuids = 3,
                        .set = "10:30"};
  snprintf(q.mailbox, sizeof q.mailbox, "INBOX");
  CTUI_WM_MAIL_EV e;

  /* QRESYNC (and ESEARCH): what went and changed comes with the SELECT */
  const STEP qr[] = {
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
                    qr, 6, &q, &e);
  CTUI_TEST_ASSERT(st == 0 && e.kind == CTUI_WM_MAIL_EV_OPENED && !e.fresh &&
                       uids_are(e.uids, e.nuids, w_qr, 3) && e.modseq == 120 &&
                       e.uidnext == 41 && e.unseen == 2 &&
                       has_flags(&e, 10, CTUI_WM_MAIL_SEEN),
                   "resync, QRESYNC: one gone, one new, a flag changed, no "
                   "search of everything (server %d, %d UIDs)",
                   st, e.nuids);
  ctui_wm_mail_ev_free(&e);

  /* CONDSTORE only: CHANGEDSINCE; the count doesn't add up (one went):
   * every UID asked */
  const STEP cs[] = {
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
  st = open_one("* OK [CAPABILITY IMAP4rev1 CONDSTORE] hi", cs, 7, &q, &e);
  CTUI_TEST_ASSERT(st == 0 && !e.fresh && uids_are(e.uids, e.nuids, w_cs, 4) &&
                       e.modseq == 130 && e.n == 1 &&
                       has_flags(&e, 30, CTUI_WM_MAIL_FLAGGED),
                   "resync, CONDSTORE: changed flags only, an expunge found "
                   "by the count (server %d)",
                   st);
  ctui_wm_mail_ev_free(&e);

  /* neither: the known lines' flags; nothing new ("31:*" names the last) */
  const STEP pl[] = {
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
  st = open_one("* OK [CAPABILITY IMAP4rev1] hi", pl, 6, &q, &e);
  CTUI_TEST_ASSERT(st == 0 && !e.fresh && uids_are(e.uids, e.nuids, known, 3) &&
                       e.n == 3 && e.modseq == -1 &&
                       has_flags(&e, 20, CTUI_WM_MAIL_SEEN),
                   "resync, plain: every known line's flags, no new ones "
                   "(server %d)",
                   st);
  ctui_wm_mail_ev_free(&e);

  /* a new UIDVALIDITY: what was known goes */
  const STEP nv[] = {
      {"LOGIN", "$ OK\r\n"},
      {"SELECT INBOX", "* 2 EXISTS\r\n* OK [UIDVALIDITY 11] v\r\n$ OK\r\n"},
      {"UID SEARCH ALL", "* SEARCH 1 2\r\n$ OK\r\n"},
      {"UID SEARCH UNSEEN", "* SEARCH\r\n$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  st = open_one("* OK [CAPABILITY IMAP4rev1] hi", nv, 5, &q, &e);
  CTUI_TEST_ASSERT(st == 0 && e.fresh && e.nuids == 2 && e.uids[1] == 2 &&
                       e.n == 0 && e.uidvalidity == 11 && e.unseen == 0,
                   "resync: a new UIDVALIDITY -> fresh, every UID asked "
                   "(server %d)",
                   st);
  ctui_wm_mail_ev_free(&e);
}

/* remote content: the senders said yes to (remote.h) */
static void test_remote(void) {
  char a[320];
  CTUI_TEST_ASSERT(ctui_wm_mail_remote_addr("Ann Example <Ann@Example.COM>", a,
                                            sizeof a) == 0 &&
                       !strcmp(a, "ann@example.com"),
                   "a named address: the one in <>, lower case (%s)", a);
  CTUI_TEST_ASSERT(ctui_wm_mail_remote_addr(" bob@x.test , Carl <c@y.test>", a,
                                            sizeof a) == 0 &&
                       !strcmp(a, "bob@x.test"),
                   "a bare one first in a list: it alone (%s)", a);
  CTUI_TEST_ASSERT(
      ctui_wm_mail_remote_addr("Doe, Jo <Jo@z.test>", a, sizeof a) == 0 &&
          !strcmp(a, "jo@z.test") &&
          ctui_wm_mail_remote_addr("Shop <info@shop.test>, x@y", a, sizeof a) ==
              0 &&
          !strcmp(a, "info@shop.test") &&
          ctui_wm_mail_remote_addr("nobody", a, sizeof a) == -1 &&
          ctui_wm_mail_remote_addr("<@x>", a, sizeof a) == -1 &&
          ctui_wm_mail_remote_addr("a b@c", a, sizeof a) == -1 &&
          ctui_wm_mail_remote_addr("", a, sizeof a) == -1,
      "a comma in a name doesn't end it; no @, nothing before it, a blank "
      "inside: none");
  char dir[] = "/tmp/ctui-remote-XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "scratch dir");
  char path[256];
  snprintf(path, sizeof path, "%s/sub/remote", dir);
  CTUI_WM_MAIL_REMOTE r;
  CTUI_TEST_ASSERT(ctui_wm_mail_remote_load(&r, path) == 0 && r.n == 0 &&
                       !ctui_wm_mail_remote_has(&r, "Ann <ann@example.com>"),
                   "no file yet: nobody");
  CTUI_TEST_ASSERT(
      ctui_wm_mail_remote_add(&r, "Ann <ANN@example.com>") == 0 &&
          ctui_wm_mail_remote_add(&r, "ann@example.com") == 0 && r.n == 1 &&
          ctui_wm_mail_remote_add(&r, "no address") == -1 &&
          ctui_wm_mail_remote_has(&r, "Someone Else <ann@EXAMPLE.com>") &&
          !ctui_wm_mail_remote_has(&r, "bob@x.test"),
      "said yes to: by address, whatever the name or case, once");
  ctui_wm_mail_remote_free(&r);
  struct stat st;
  CTUI_TEST_ASSERT(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600 &&
                       ctui_wm_mail_remote_load(&r, path) == 0 && r.n == 1 &&
                       ctui_wm_mail_remote_has(&r, "ann@example.com"),
                   "kept: the file (0600, its folder made) read back");
  ctui_wm_mail_remote_free(&r);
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
