/* ctui-web's cookies (src/web/cookies.c): a reply's Set-Cookie lines
 * taken from a few URLs, a cookies.txt and a decisions file read back,
 * a date read -- then every Cookie header sent fits, ends, and carries no
 * control character (a line break would end the request's headers), and
 * the jar saved reads back the same. The first byte picks what the rest
 * is. */
#define _POSIX_C_SOURCE 200809L

#include "fuzz.h"

#include "web/cookies.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NOW 1800000000LL

static const char *const URLS[] = {
    "https://www.example.com/a/b", "http://example.com/",
    "https://shop.example.com/x/", "https://news.bbc.co.uk/p",
    "http://127.0.0.1:8080/login", "https://alice.github.io/blog/",
    "https://other.example.org/"};
#define NURLS (sizeof URLS / sizeof *URLS)

static void check_headers(CTUI_WM_COOKIES *cookies) {
  char h[512];
  for (size_t i = 0; i < NURLS; i++) {
    size_t len =
        ctui_wm_cookies_header(cookies, URLS[i], NULL, NOW, h, sizeof h);
    FUZZ_CHECK(len < sizeof h && strlen(h) == len, "header length %zu", len);

    for (size_t k = 0; k < len; k++) {
      unsigned char ch = (unsigned char)h[k];
      FUZZ_CHECK(ch >= 0x20 && ch != 0x7f, "a control character in '%s'", h);
    }

    char other[256];
    if (ctui_wm_cookies_url_site(URLS[i], other, sizeof other) == 0) {
      /* another party gets nothing */
      FUZZ_CHECK(!ctui_wm_cookies_header(cookies, URLS[i], "not-this.example",
                                         NOW, h, sizeof h),
                 "a third party's header");
    }
  }
}

static void write_file(const char *path, const uint8_t *data, size_t size) {
  FILE *file = fopen(path, "w");
  if (file) {
    fwrite(data, 1, size, file);
    fclose(file);
  }
}

static char g_dir[64];

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (!g_dir[0]) {
    snprintf(g_dir, sizeof g_dir, "/tmp/fuzz-cookies-%d", (int)getpid());
    mkdir(g_dir, 0700);
  }

  if (size < 1) {
    return 0;
  }

  int mode = data[0] % 3;
  data++;
  size--;
  char sites[128];
  char jar[128];

  snprintf(sites, sizeof sites, "%s/cookie-sites", g_dir);
  snprintf(jar, sizeof jar, "%s/cookies.txt", g_dir);
  const char keep[] = "keep example.com\nkeep bbc.co.uk\nallow 127.0.0.1\n"
                      "keep alice.github.io\n";

  if (mode == 2) {
    write_file(sites, data, size);
  }

  else {
    write_file(sites, (const uint8_t *)keep, sizeof keep - 1);
  }

  if (mode == 1) {
    write_file(jar, data, size);
  }

  else {
    unlink(jar);
  }

  CTUI_WM_COOKIES *cookies = ctui_wm_cookies_new(sites, jar);
  if (!cookies) {
    return 0;
  }

  if (mode == 0) {
    for (size_t i = 0; i < NURLS; i++) {
      ctui_wm_cookies_take(cookies, URLS[i], NULL, (const char *)data, size,
                           NOW);
    }

    char *text = malloc(size + 1);
    if (text) {
      memcpy(text, data, size);
      text[size] = '\0';
      long long when = ctui_wm_cookies_date(text);

      FUZZ_CHECK(when == -1 || when >= -11644473600LL, "date %lld before 1601",
                 when);
      ctui_wm_cookies_set(cookies, URLS[0], NULL, text, NOW);
      free(text);
    }
  }

  check_headers(cookies);
  /* saved and read back: the same headers */
  char before[NURLS][512];
  char after[512];

  for (size_t i = 0; i < NURLS; i++) {
    ctui_wm_cookies_header(cookies, URLS[i], NULL, NOW, before[i],
                           sizeof before[i]);
  }

  ctui_wm_cookies_decide(cookies, "example.com", CTUI_WM_COOKIES_KEEP);
  ctui_wm_cookies_save(cookies);
  ctui_wm_cookies_free(cookies);
  cookies = ctui_wm_cookies_new(sites, jar);

  if (cookies) {
    for (size_t i = 0; i < NURLS; i++) {
      char site[256];
      ctui_wm_cookies_header(cookies, URLS[i], NULL, NOW, after, sizeof after);

      if (ctui_wm_cookies_url_site(URLS[i], site, sizeof site) == 0 &&
          ctui_wm_cookies_policy(cookies, site) == CTUI_WM_COOKIES_KEEP) {
        FUZZ_CHECK(!strcmp(before[i], after), "%s: '%s' saved, '%s' read",
                   URLS[i], before[i], after);
      }
    }

    ctui_wm_cookies_free(cookies);
  }

  return 0;
}
