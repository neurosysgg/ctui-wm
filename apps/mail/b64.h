#ifndef CTUI_WM_MAIL_B64_H
#define CTUI_WM_MAIL_B64_H

#include <stddef.h>

/* RFC 4648 base64: SASL's (AUTHENTICATE), MIME's bodies and encoded
 * words. */

/* `len` bytes of in encoded (padded) into a new string, or NULL */
char *ctui_wm_mail_b64_encode(const void *in, size_t len);
/* in decoded into out (room for 3/4 of in's length): how many bytes;
 * whitespace skipped, padding optional, anything else stops it (the
 * bytes before are kept) */
size_t ctui_wm_mail_b64_decode(const char *in, size_t len, unsigned char *out);

#endif
