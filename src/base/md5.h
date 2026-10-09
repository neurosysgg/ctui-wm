#ifndef CTUI_WM_MD5_H
#define CTUI_WM_MD5_H

#include <stddef.h>

/* MD5 (RFC 1321) of len bytes as 32 lowercase hex digits: names, not
 * security (the thumbnail cache's file names, Qobuz's request
 * signatures) */
void ctui_wm_md5_hex(const void *data, size_t len, char out[33]);

#endif
