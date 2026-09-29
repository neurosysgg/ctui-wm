#ifndef CTUI_WM_MAIL_MIME_H
#define CTUI_WM_MAIL_MIME_H

#include "base/json.h" /* CTUI_WM_BUF */

#include <stddef.h>

/* Internet messages (RFC 5322 / MIME), as ctui-mail reads them. For now
 * the header text a notification shows; the bodies (multipart, QP,
 * RFC 2231 parameters) come with the reader (PLAN.md "ctui-mail", b). */

/* a header value (s, n bytes) as UTF-8 appended to out: folded lines
 * unfolded, RFC 2047 encoded words (=?charset?B|Q?text?=) decoded -- a
 * run of them in one charset joined before converting, so a character
 * split between two still reads, and the space between two encoded words
 * dropped. Raw 8-bit text is taken as UTF-8; the result is always valid
 * UTF-8, with no control characters (a tab or line break becomes a
 * space). */
void ctui_wm_mail_header_text(const char *s, size_t n, CTUI_WM_BUF *out);

#endif
