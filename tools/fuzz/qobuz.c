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

static void album_ok(const CTUI_WM_QOBUZ_ALBUM *album) {
  FUZZ_CHECK(album->id && album->id[0] && album->title && album->artist &&
                 album->date && album->genre && album->label && album->upc &&
                 album->copyright && album->cover,
             "an album read with a string missing");
  for (int i = 0; i < album->n; i++) {
    const CTUI_WM_QOBUZ_TRACK *track = &album->t[i];
    FUZZ_CHECK(track->id > 0 && track->title && track->artist &&
                   track->composer && track->isrc && track->copyright,
               "track %d read with no id or a string missing", i);
  }
}

static void reply(const char *text, size_t size) {
  char err[256];
  int code;
  CTUI_JSON *json = ctui_wm_qobuz_reply(200, text, &code, err, sizeof err);

  FUZZ_CHECK(!json || code == 200, "a reply taken with code %d", code);
  if (!json) {
    return;
  }

  (void)size;
  CTUI_WM_QOBUZ_ALBUM album;

  if (ctui_wm_qobuz_album_parse(json, &album, err, sizeof err) == 0) {
    album_ok(&album);
  }

  ctui_wm_qobuz_album_free(&album);
  static const char *const types[] = {"albums", "tracks"};

  for (int k = 0; k < 2; k++) {
    CTUI_WM_QOBUZ_ALBUMS albums = {0};
    int total;
    int got = ctui_wm_qobuz_purchases_parse(json, types[k], &albums, &total,
                                            err, sizeof err);

    FUZZ_CHECK(got < 0 || got == albums.n, "%d purchases said, %d kept", got,
               albums.n);
    for (int i = 0; i < albums.n; i++) {
      album_ok(&albums.a[i]);
      FUZZ_CHECK(k == 0 || albums.a[i].n == 1,
                 "a bought track's album holds %d", albums.a[i].n);
    }

    ctui_wm_qobuz_albums_free(&albums);
  }

  CTUI_WM_QOBUZ_FILE file;
  if (ctui_wm_qobuz_file_parse(json, &file, err, sizeof err) == 0) {
    FUZZ_CHECK(file.url && (!strncmp(file.url, "https://", 8) ||
                            !strncmp(file.url, "http://", 7)),
               "a file's URL not a web address");
  }

  ctui_wm_qobuz_file_free(&file);
  CTUI_WM_QOBUZ qobuz;
  ctui_wm_qobuz_init(&qobuz, NULL);

  CTUI_WM_QOBUZ_USER user;
  if (ctui_wm_qobuz_user_parse(json, &qobuz, &user, err, sizeof err) == 0) {
    FUZZ_CHECK(user.user_id > 0, "a user without an id");
  }

  long long id;
  if (ctui_wm_qobuz_oauth_parse(json, &qobuz, &id, err, sizeof err) == 0) {
    FUZZ_CHECK(id > 0 && qobuz.token[0], "a sign-in without its token or user");
    for (const char *c = qobuz.token; *c; c++) {
      FUZZ_CHECK(*c > ' ' && *c <= '~', "a token with byte %02x in it",
                 (unsigned char)*c);
    }
  }

  ctui_json_free(json);
}

static int collect(void *ctx, const char *buf, size_t len) {
  ctui_buf_add(ctx, buf, len);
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
    const unsigned char *out_bytes = (const unsigned char *)out.s;
    FUZZ_CHECK(out.len >= 4 && !memcmp(out_bytes, "fLaC", 4),
               "not FLAC written");
    size_t at = 4;
    int last = 0;
    int count = 0;
    int comments = 0;
    int padding_last = 0;

    while (!last) {
      FUZZ_CHECK(at + 4 <= out.len, "the written head cut short");
      last = out_bytes[at] & 0x80;
      int type = out_bytes[at] & 0x7f;
      size_t len = (size_t)out_bytes[at + 1] << 16 |
                   (size_t)out_bytes[at + 2] << 8 | out_bytes[at + 3];

      FUZZ_CHECK(count || type == 0, "STREAMINFO not first");
      FUZZ_CHECK(at + 4 + len <= out.len, "a written block past the end");
      comments += type == 4;
      padding_last = last && type == 1;
      at += 4 + len;
      count++;
    }

    FUZZ_CHECK(at == out.len && comments == 1 && padding_last,
               "written: %zu of %zu, %d comments, padding last %d", at, out.len,
               comments, padding_last);
  }

  /* in pieces: the same bytes out */
  CTUI_BUF whole = {0};
  CTUI_BUF pieces = {0};
  CTUI_WM_QOBUZ_FLAC qobuz_flac = {.tags = tags, .out = collect, .ctx = &whole};
  int a = ctui_wm_qobuz_flac_feed(&qobuz_flac, (const char *)data, size, err,
                                  sizeof err);
  ctui_wm_qobuz_flac_free(&qobuz_flac);
  CTUI_WM_QOBUZ_FLAC flac_job = {.tags = tags, .out = collect, .ctx = &pieces};
  int b = 0;

  for (size_t i = 0; i < size && b == 0; i += piece) {
    b = ctui_wm_qobuz_flac_feed(&flac_job, (const char *)data + i,
                                size - i < piece ? size - i : piece, err,
                                sizeof err);
  }

  ctui_wm_qobuz_flac_free(&flac_job);
  FUZZ_CHECK(a == b && whole.len == pieces.len &&
                 (!whole.len || !memcmp(whole.s, pieces.s, whole.len)),
             "fed in pieces of %zu: %d/%d, %zu vs %zu bytes", piece, a, b,
             whole.len, pieces.len);
  free(out.s);
  free(whole.s);
  free(pieces.s);
}

static void names(const char *text) {
  char code[256];
  if (ctui_wm_qobuz_code(text, code, sizeof code) == 0) {
    FUZZ_CHECK(code[0], "an empty code");
    for (const char *c = code; *c; c++) {
      FUZZ_CHECK((unsigned char)*c >= ' ' && *c != 0x7f,
                 "a code with byte %02x", (unsigned char)*c);
    }
  }

  char name[256];
  ctui_wm_qobuz_name_part(text, name, sizeof name);
  size_t len = strlen(name);

  FUZZ_CHECK(len > 0 && len <= 120 && name[0] != '.' && !strchr(name, '/') &&
                 name[len - 1] != ' ' && (len == 1 || name[len - 1] != '.'),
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
