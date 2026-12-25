#ifndef CTUI_WM_CHARSET_H
#define CTUI_WM_CHARSET_H

#include "json/buf.h"

#include <stddef.h>

/* Text from outside in any charset, as UTF-8: pages and feeds
 * (windows-1252, latin-1, ...), mail headers and bodies (RFC 2047's
 * charsets). iconv does the work (glibc's and musl's both know the
 * common ones); what can't be read becomes U+FFFD, so the result is
 * always valid UTF-8. */

/* text[0..text_len) in charset (a name as a label gives it, any case; NULL or
 * "" = UTF-8) appended to out as UTF-8: 0, or -1 if the charset is unknown
 * (out gets the bytes read as UTF-8 then). Latin-1 and ASCII labels read as
 * windows-1252, as browsers do: what's labelled so mostly is. */
int ctui_wm_charset_utf8(const char *charset, const char *text, size_t text_len,
                         CTUI_BUF *out);

/* the other way: UTF-8 s[0..text_len) in charset (a label as above; NULL or ""
 * = UTF-8, copied) appended to out, a character charset has no room for
 * as '?' (a search sent to a site that wants its own charset): 0, or -1
 * if the charset is unknown (out gets `text` as it is then) */
int ctui_wm_charset_from_utf8(const char *charset, const char *text,
                              size_t text_len, CTUI_BUF *out);

/* the charset a Content-Type value names (`text/html; charset="x"`) into
 * out: 1, or 0 if it names none */
int ctui_wm_charset_of_type(const char *type, char *out, size_t cap);

/* the charset a document says it's in, from its start: a byte order
 * mark, <?xml ... encoding="x"?>, <meta charset="x"> or <meta
 * http-equiv=Content-Type content="...; charset=x">: 1, or 0 */
int ctui_wm_charset_sniff(const char *text, size_t len, char *out, size_t cap);

#endif
