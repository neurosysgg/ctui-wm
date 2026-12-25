#ifndef CTUI_WM_MAIL_MIME_H
#define CTUI_WM_MAIL_MIME_H

#include "json/buf.h" /* CTUI_BUF */

#include <stddef.h>

/* Internet messages (RFC 5322 / MIME), as ctui-mail reads them: header
 * text, a body part's bytes decoded, dates. The parts themselves come from
 * the server's BODYSTRUCTURE (parts.h), each fetched on its own. */

/* a header value (`text`, `text_len` bytes) as UTF-8 appended to out: folded
 * lines unfolded, RFC 2047 encoded words (=?charset?B|Q?text?=) decoded -- a
 * run of them in one charset joined before converting, so a character split
 * between two still reads, and the space between two encoded words dropped.
 * Raw 8-bit text is taken as UTF-8; the result is always valid UTF-8, with no
 * control characters (a tab or line break becomes a space). */
void ctui_wm_mail_header_text(const char *text, size_t text_len, CTUI_BUF *out);

/* a part's bytes (`text`, `len`) undone from its Content-Transfer-Encoding enc
 * ("base64", "quoted-printable"; anything else, NULL too: as they are)
 * appended to out */
void ctui_wm_mail_decode(const char *enc, const char *text, size_t len,
                         CTUI_BUF *out);

/* a text part's bytes decoded (as above), then from charset (NULL: UTF-8)
 * to UTF-8 appended to out: line ends as LF, NULs dropped; format=flowed
 * (RFC 3676; delsp its DelSp=yes) unflowed -- soft line breaks joined,
 * space-stuffing gone -- so the text wraps to the reader's width */
void ctui_wm_mail_text(const char *enc, const char *charset, int flowed,
                       int delsp, const char *text, size_t text_len,
                       CTUI_BUF *out);

/* RFC 2231's extended value (charset'language'percent-encoded) as UTF-8
 * appended to out; without the two quotes, the value percent-decoded as
 * UTF-8 */
void ctui_wm_mail_ext_value(const char *text, size_t text_len, CTUI_BUF *out);

/* an RFC 5322 date ("Mon, 29 Sep 2026 10:42:00 +0200 (CEST)", with the
 * obsolete forms: two-digit years, zone names, no seconds, no weekday) or
 * IMAP's INTERNALDATE ("29-Sep-2026 10:42:00 +0200"): seconds since the
 * epoch, or -1 */
long long ctui_wm_mail_date(const char *text);

/* `when` (-1: "") for a list, next to now (both epoch seconds; local time):
 * "10:42" today, "Mon 10:42" in the last six days, "Sep 27" this year,
 * "2025-09-27" before */
void ctui_wm_mail_date_short(long long when, long long now, char *out,
                             size_t cap);

#endif
