#include "b64.h"

#include <stdlib.h>

static const char ALPHA[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

char *ctui_wm_mail_b64_encode(const void *in, size_t len) {
  const unsigned char *bytes = in;
  char *out = malloc((len + 2) / 3 * 4 + 1);

  if (!out) {
    return NULL;
  }

  size_t off = 0;
  for (size_t i = 0; i < len; i += 3) {
    unsigned number = (unsigned)bytes[i] << 16;
    if (i + 1 < len) {
      number |= (unsigned)bytes[i + 1] << 8;
    }

    if (i + 2 < len) {
      number |= bytes[i + 2];
    }

    out[off++] = ALPHA[number >> 18 & 63];
    out[off++] = ALPHA[number >> 12 & 63];
    out[off++] = i + 1 < len ? ALPHA[number >> 6 & 63] : '=';
    out[off++] = i + 2 < len ? ALPHA[number & 63] : '=';
  }

  out[off] = '\0';
  return out;
}

static int value(char ch) {
  return ch >= 'A' && ch <= 'Z'   ? ch - 'A'
         : ch >= 'a' && ch <= 'z' ? ch - 'a' + 26
         : ch >= '0' && ch <= '9' ? ch - '0' + 52
         : ch == '+'              ? 62
         : ch == '/'              ? 63
                                  : -1;
}

size_t ctui_wm_mail_b64_decode(const char *in, size_t len, unsigned char *out) {
  size_t off = 0;
  unsigned acc = 0;
  int bits = 0;

  for (size_t i = 0; i < len; i++) {
    char ch = in[i];
    if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
      continue;
    }

    int number = value(ch);
    if (number < 0) {
      break;
    }

    acc = (acc << 6 | (unsigned)number) & 0xffffff;
    bits += 6;

    if (bits >= 8) {
      bits -= 8;
      out[off++] = (unsigned char)(acc >> bits);
    }
  }

  return off;
}
