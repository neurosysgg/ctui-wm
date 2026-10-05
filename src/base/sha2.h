#ifndef CTUI_WM_SHA2_H
#define CTUI_WM_SHA2_H

#include <stddef.h>

/* SHA-2 (FIPS 180-4) of len bytes, the raw digest into out: a linked
 * script's integrity= hash (Subresource Integrity: sha256 / sha384 /
 * sha512) */
void ctui_wm_sha256(const void *data, size_t len, unsigned char out[32]);
void ctui_wm_sha384(const void *data, size_t len, unsigned char out[48]);
void ctui_wm_sha512(const void *data, size_t len, unsigned char out[64]);

#endif
