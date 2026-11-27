#ifndef CTUI_WM_MAIL_OMNIJA_H
#define CTUI_WM_MAIL_OMNIJA_H

#include <stddef.h>

/* Thunderbird's own files, read where it's installed: omni.ja (a zip) holds
 * its OAuth2 providers' module, whose client ids ctui-mail refreshes
 * Thunderbird's tokens with (oauth.h). We don't ship those ids; they come
 * from the Thunderbird the profile last ran with. */

/* zip's member called name (stored or deflated), as a new NUL-terminated
 * buffer of *out_len bytes; NULL when it's missing, broken or bigger than
 * max. zip is the whole archive (pure: fuzzable as is) */
char *ctui_wm_mail_zip_member(const unsigned char *zip, size_t len,
                              const char *name, size_t max, size_t *out_len);

/* the install a profile last ran with: compatibility.ini's LastAppDir (else
 * LastPlatformDir) into out: 0, or -1 */
int ctui_wm_mail_tb_appdir(const char *profile, char *out, size_t cap);

/* APPDIR/omni.ja's member name (mapped, not read whole): a new string, or
 * NULL with why in err */
char *ctui_wm_mail_omni_member(const char *appdir, const char *name, char *err,
                               size_t err_cap);

#endif
