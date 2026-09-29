#include "b64.h"

#include <stdlib.h>

static const char ALPHA[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

char *ctui_wm_mail_b64_encode(const void *in, size_t n) {
  const unsigned char *p = in;
  char *out = malloc((n + 2) / 3 * 4 + 1);
  if (!out) {
    return NULL;
  }
  size_t o = 0;
  for (size_t i = 0; i < n; i += 3) {
    unsigned v = (unsigned)p[i] << 16;
    if (i + 1 < n) {
      v |= (unsigned)p[i + 1] << 8;
    }
    if (i + 2 < n) {
      v |= p[i + 2];
    }
    out[o++] = ALPHA[v >> 18 & 63];
    out[o++] = ALPHA[v >> 12 & 63];
    out[o++] = i + 1 < n ? ALPHA[v >> 6 & 63] : '=';
    out[o++] = i + 2 < n ? ALPHA[v & 63] : '=';
  }
  out[o] = '\0';
  return out;
}

static int value(char c) {
  return c >= 'A' && c <= 'Z'   ? c - 'A'
         : c >= 'a' && c <= 'z' ? c - 'a' + 26
         : c >= '0' && c <= '9' ? c - '0' + 52
         : c == '+'             ? 62
         : c == '/'             ? 63
                                : -1;
}

size_t ctui_wm_mail_b64_decode(const char *in, size_t n, unsigned char *out) {
  size_t o = 0;
  unsigned acc = 0;
  int bits = 0;
  for (size_t i = 0; i < n; i++) {
    char c = in[i];
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      continue;
    }
    int v = value(c);
    if (v < 0) {
      break;
    }
    acc = (acc << 6 | (unsigned)v) & 0xffffff;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out[o++] = (unsigned char)(acc >> bits);
    }
  }
  return o;
}
