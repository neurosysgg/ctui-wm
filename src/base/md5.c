/* MD5 (md5.h) */
#include "md5.h"

#include <stdint.h>
#include <string.h>

static const uint32_t MD5_K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a,
    0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
    0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
    0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8,
    0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
    0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
    0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92,
    0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
    0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
static const int MD5_R[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

static void md5_block(uint32_t h[4], const unsigned char *bytes) {
  uint32_t w[16];
  for (int i = 0; i < 16; i++) {
    w[i] = (uint32_t)bytes[i * 4] | (uint32_t)bytes[i * 4 + 1] << 8 |
           (uint32_t)bytes[i * 4 + 2] << 16 | (uint32_t)bytes[i * 4 + 3] << 24;
  }

  uint32_t a = h[0];
  uint32_t b = h[1];
  uint32_t c = h[2];
  uint32_t d = h[3];

  for (int i = 0; i < 64; i++) {
    uint32_t flags;
    int g;

    if (i < 16) {
      flags = (b & c) | (~b & d);
      g = i;
    }

    else if (i < 32) {
      flags = (d & b) | (~d & c);
      g = (5 * i + 1) % 16;
    }

    else if (i < 48) {
      flags = b ^ c ^ d;
      g = (3 * i + 5) % 16;
    }

    else {
      flags = c ^ (b | ~d);
      g = (7 * i) % 16;
    }

    uint32_t t = d;
    d = c;
    c = b;
    uint32_t x = a + flags + MD5_K[i] + w[g];

    b = b + (x << MD5_R[i] | x >> (32 - MD5_R[i]));
    a = t;
  }

  h[0] += a;
  h[1] += b;
  h[2] += c;
  h[3] += d;
}

void ctui_wm_md5_hex(const void *data, size_t len, char out[33]) {
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  const unsigned char *bytes = data;
  size_t full = len / 64 * 64;

  for (size_t i = 0; i < full; i += 64) {
    md5_block(h, bytes + i);
  }

  unsigned char tail[128] = {0};
  size_t rest = len - full;

  memcpy(tail, bytes + full, rest);
  tail[rest] = 0x80;
  size_t blocks = rest + 9 <= 64 ? 1 : 2;
  uint64_t bits = (uint64_t)len * 8;

  for (int i = 0; i < 8; i++) {
    tail[blocks * 64 - 8 + i] = (unsigned char)(bits >> (8 * i));
  }

  for (size_t byte_at = 0; byte_at < blocks; byte_at++) {
    md5_block(h, tail + byte_at * 64);
  }

  static const char hex[] = "0123456789abcdef";
  for (int i = 0; i < 16; i++) {
    unsigned char byte = (unsigned char)(h[i / 4] >> (8 * (i % 4)));
    out[i * 2] = hex[byte >> 4];
    out[i * 2 + 1] = hex[byte & 15];
  }

  out[32] = '\0';
}
