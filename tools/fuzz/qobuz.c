/* ctui-qobuz's readers of what Qobuz sends (apps/qobuz): the first byte
 * picks one. 0: a reply's JSON read as every kind of reply (an album, a
 * purchases page of both types, a file, a user, the sign-in's), each
 * either refused or with all its strings there; 1: a FLAC file's head
 * retagged -- the result a well-formed head (STREAMINFO first, one
 * comment, padding last), and the same fed in pieces as whole; 2: a
 * pasted sign-in address's code, a name made a path component (no '/',
 * no control characters, no leading dot, at most 120 bytes). */
#include "fuzz.h"

#include "qobuz/account.h"
#include "qobuz/api.h"
#include "qobuz/catalog.h"
#include "qobuz/flac.h"
#include "qobuz/sync.h"

static void album_ok(const CTUI_WM_QOBUZ_ALBUM *a) {
  FUZZ_CHECK(a->id && a->id[0] && a->title && a->artist && a->date &&
                 a->genre && a->label && a->upc && a->copyright && a->cover,
             "an album read with a string missing");
  for (int i = 0; i < a->n; i++) {
    const CTUI_WM_QOBUZ_TRACK *t = &a->t[i];
    FUZZ_CHECK(t->id > 0 && t->title && t->artist && t->composer && t->isrc &&
                   t->copyright,
               "track %d read with no id or a string missing", i);
  }
}

static void reply(const char *text, size_t size) {
  char err[256];
  int code;
  CTUI_JSON *j = ctui_wm_qobuz_reply(200, text, &code, err, sizeof err);
  FUZZ_CHECK(!j || code == 200, "a reply taken with code %d", code);
  if (!j) {
    return;
  }
  (void)size;
  CTUI_WM_QOBUZ_ALBUM a;
  if (ctui_wm_qobuz_album_parse(j, &a, err, sizeof err) == 0) {
    album_ok(&a);
  }
  ctui_wm_qobuz_album_free(&a);
  static const char *const types[] = {"albums", "tracks"};
  for (int k = 0; k < 2; k++) {
    CTUI_WM_QOBUZ_ALBUMS l = {0};
    int total;
    int got =
        ctui_wm_qobuz_purchases_parse(j, types[k], &l, &total, err, sizeof err);
    FUZZ_CHECK(got < 0 || got == l.n, "%d purchases said, %d kept", got, l.n);
    for (int i = 0; i < l.n; i++) {
      album_ok(&l.a[i]);
      FUZZ_CHECK(k == 0 || l.a[i].n == 1, "a bought track's album holds %d",
                 l.a[i].n);
    }
    ctui_wm_qobuz_albums_free(&l);
  }
  CTUI_WM_QOBUZ_FILE f;
  if (ctui_wm_qobuz_file_parse(j, &f, err, sizeof err) == 0) {
    FUZZ_CHECK(f.url && (!strncmp(f.url, "https://", 8) ||
                         !strncmp(f.url, "http://", 7)),
               "a file's URL not a web address");
  }
  ctui_wm_qobuz_file_free(&f);
  CTUI_WM_QOBUZ q;
  ctui_wm_qobuz_init(&q, NULL);
  CTUI_WM_QOBUZ_USER u;
  if (ctui_wm_qobuz_user_parse(j, &q, &u, err, sizeof err) == 0) {
    FUZZ_CHECK(u.user_id > 0, "a user without an id");
  }
  long long id;
  if (ctui_wm_qobuz_oauth_parse(j, &q, &id, err, sizeof err) == 0) {
    FUZZ_CHECK(id > 0 && q.token[0], "a sign-in without its token or user");
    for (const char *c = q.token; *c; c++) {
      FUZZ_CHECK(*c > ' ' && *c <= '~', "a token with byte %02x in it",
                 (unsigned char)*c);
    }
  }
  ctui_json_free(j);
}

static int collect(void *ctx, const char *buf, size_t n) {
  ctui_buf_add(ctx, buf, n);
  return 0;
}

static void flac(const uint8_t *data, size_t size) {
  if (size < 1) {
    return;
  }
  size_t piece = (size_t)data[0] % 17 + 1;
  data++;
  size--;
  const char *tags[] = {"TITLE=t", "ARTIST=", "ISRC=X", NULL};
  CTUI_BUF out = {0};
  char err[256];
  long end = ctui_wm_qobuz_flac_retag(data, size, tags, &out, err, sizeof err);
  FUZZ_CHECK(end <= (long)size, "the head's end past the input");
  if (end > 0) {
    const unsigned char *o = (const unsigned char *)out.s;
    FUZZ_CHECK(out.len >= 4 && !memcmp(o, "fLaC", 4), "not FLAC written");
    size_t at = 4;
    int last = 0, n = 0, comments = 0, padding_last = 0;
    while (!last) {
      FUZZ_CHECK(at + 4 <= out.len, "the written head cut short");
      last = o[at] & 0x80;
      int type = o[at] & 0x7f;
      size_t len = (size_t)o[at + 1] << 16 | (size_t)o[at + 2] << 8 | o[at + 3];
      FUZZ_CHECK(n || type == 0, "STREAMINFO not first");
      FUZZ_CHECK(at + 4 + len <= out.len, "a written block past the end");
      comments += type == 4;
      padding_last = last && type == 1;
      at += 4 + len;
      n++;
    }
    FUZZ_CHECK(at == out.len && comments == 1 && padding_last,
               "written: %zu of %zu, %d comments, padding last %d", at, out.len,
               comments, padding_last);
  }
  /* in pieces: the same bytes out */
  CTUI_BUF whole = {0}, pieces = {0};
  CTUI_WM_QOBUZ_FLAC f = {.tags = tags, .out = collect, .ctx = &whole};
  int a =
      ctui_wm_qobuz_flac_feed(&f, (const char *)data, size, err, sizeof err);
  ctui_wm_qobuz_flac_free(&f);
  CTUI_WM_QOBUZ_FLAC g = {.tags = tags, .out = collect, .ctx = &pieces};
  int b = 0;
  for (size_t i = 0; i < size && b == 0; i += piece) {
    b = ctui_wm_qobuz_flac_feed(&g, (const char *)data + i,
                                size - i < piece ? size - i : piece, err,
                                sizeof err);
  }
  ctui_wm_qobuz_flac_free(&g);
  FUZZ_CHECK(a == b && whole.len == pieces.len &&
                 (!whole.len || !memcmp(whole.s, pieces.s, whole.len)),
             "fed in pieces of %zu: %d/%d, %zu vs %zu bytes", piece, a, b,
             whole.len, pieces.len);
  free(out.s);
  free(whole.s);
  free(pieces.s);
}

static void names(const char *s) {
  char code[256];
  if (ctui_wm_qobuz_code(s, code, sizeof code) == 0) {
    FUZZ_CHECK(code[0], "an empty code");
    for (const char *c = code; *c; c++) {
      FUZZ_CHECK((unsigned char)*c >= ' ' && *c != 0x7f,
                 "a code with byte %02x", (unsigned char)*c);
    }
  }
  char name[256];
  ctui_wm_qobuz_name_part(s, name, sizeof name);
  size_t n = strlen(name);
  FUZZ_CHECK(n > 0 && n <= 120 && name[0] != '.' && !strchr(name, '/') &&
                 name[n - 1] != ' ' && (n == 1 || name[n - 1] != '.'),
             "a name made \"%s\"", name);
  for (const char *c = name; *c; c++) {
    FUZZ_CHECK((unsigned char)*c >= 0x20 && *c != 0x7f, "a name with byte %02x",
               (unsigned char)*c);
  }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 1) {
    return 0;
  }
  char *text = malloc(size);
  if (!text) {
    return 0;
  }
  memcpy(text, data + 1, size - 1);
  text[size - 1] = '\0';
  switch (data[0] % 3) {
  case 0:
    reply(text, size - 1);
    break;
  case 1:
    flac(data + 1, size - 1);
    break;
  default:
    names(text);
    break;
  }
  free(text);
  return 0;
}
