/* the user's purchases into their music folder (sync.h) */
#define _POSIX_C_SOURCE 200809L

#include "sync.h"

#include "flac.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PART_MAX 120
#define PAGE "50"

/* --- names --- */

void ctui_wm_qobuz_name_part(const char *text, char *out, size_t cap) {
  size_t count = 0;
  size_t max = cap - 1 < PART_MAX ? cap - 1 : PART_MAX;
  const unsigned char *bytes = (const unsigned char *)text;

  for (; *bytes; bytes++) {
    if (*bytes < 0x20 || *bytes == 0x7f) {
      continue;
    }

    if (count == max) {
      break;
    }

    out[count++] = *bytes == '/' ? '-' : (char)*bytes;
  }

  if (*bytes && (*bytes & 0xc0) == 0x80) {
    /* cut inside a character: the whole character goes */
    while (count > 0 && ((unsigned char)out[count - 1] & 0xc0) == 0x80) {
      count--;
    }

    if (count > 0 && ((unsigned char)out[count - 1] & 0xc0) == 0xc0) {
      count--;
    }
  }

  while (count > 0 && (out[count - 1] == ' ' || out[count - 1] == '.')) {
    count--;
  }

  out[count] = '\0';
  if (out[0] == '.') {
    out[0] = '_';
  }

  if (!count) {
    snprintf(out, cap, "_");
  }
}

int ctui_wm_qobuz_track_path(const char *music_dir,
                             const CTUI_WM_QOBUZ_ALBUM *qobuz_album,
                             const CTUI_WM_QOBUZ_TRACK *qobuz_track,
                             const char *ext, char *out, size_t cap) {
  char artist[PART_MAX + 1];
  char album[PART_MAX + 16];
  char title[PART_MAX + 1];
  ctui_wm_qobuz_name_part(qobuz_album->artist[0] ? qobuz_album->artist
                                                 : qobuz_track->artist,
                          artist, sizeof artist);
  char year[8] = "";

  if (strlen(qobuz_album->date) >= 4 && qobuz_album->date[0] >= '0' &&
      qobuz_album->date[0] <= '9') {
    snprintf(year, sizeof year, " (%.4s)", qobuz_album->date);
  }

  char name[PART_MAX + 1];
  ctui_wm_qobuz_name_part(qobuz_album->title, name, sizeof name);
  snprintf(album, sizeof album, "%s%s", name, year);
  ctui_wm_qobuz_name_part(qobuz_track->title, title, sizeof title);
  char num[16];

  if (qobuz_album->discs > 1) {
    snprintf(num, sizeof num, "%d-%02d", qobuz_track->disc,
             qobuz_track->number);
  }

  else {
    snprintf(num, sizeof num, "%02d", qobuz_track->number);
  }

  int written = snprintf(out, cap, "%s/%s/%s/%s %s.%s", music_dir, artist,
                         album, num, title, ext);
  return written > 0 && (size_t)written < cap ? 0 : -1;
}

int ctui_wm_qobuz_tags(const CTUI_WM_QOBUZ_ALBUM *album,
                       const CTUI_WM_QOBUZ_TRACK *qobuz_track, CTUI_BUF *buf,
                       const char **tags, int max) {
  char num[16];
  char disc[16];
  char discs[16];
  char year[8];

  snprintf(num, sizeof num, "%d", qobuz_track->number);
  snprintf(disc, sizeof disc, "%d", qobuz_track->disc);
  snprintf(discs, sizeof discs, "%d", album->discs > 0 ? album->discs : 1);
  snprintf(year, sizeof year, "%.4s", album->date);
  const char *tag_pairs[][2] = {
      {"TITLE", qobuz_track->title},
      {"ARTIST", qobuz_track->artist},
      {"ALBUM", album->title},
      {"ALBUMARTIST", album->artist},
      {"TRACKNUMBER", num},
      {"DISCNUMBER", disc},
      {"DISCTOTAL", discs},
      {"DATE", album->date[0] ? album->date : year},
      {"GENRE", album->genre},
      {"ORGANIZATION", album->label},
      {"COMPOSER", qobuz_track->composer},
      {"ISRC", qobuz_track->isrc},
      {"BARCODE", album->upc},
      {"COPYRIGHT",
       qobuz_track->copyright[0] ? qobuz_track->copyright : album->copyright},
  };
  size_t at[sizeof tag_pairs / sizeof *tag_pairs];
  int count = 0;

  for (size_t i = 0;
       i < sizeof tag_pairs / sizeof *tag_pairs && count < max - 1; i++) {
    if (tag_pairs[i][1] && tag_pairs[i][1][0]) {
      at[count++] = buf->len;
      ctui_buf_printf(buf, "%s=%s", tag_pairs[i][0], tag_pairs[i][1]);
      ctui_buf_add(buf, "", 1); /* each one ends in a NUL */
    }
  }

  if (!buf->s) {
    count = 0;
  }

  for (int i = 0; i < count; i++) {
    tags[i] = buf->s + at[i];
  }

  tags[count] = NULL;
  return count;
}

/* --- the memo --- */

static int memo_path(const char *dir, char *out, size_t cap) {
  return snprintf(out, cap, "%s/purchases.json", dir) < (int)cap ? 0 : -1;
}

int ctui_wm_qobuz_memo_set(CTUI_WM_QOBUZ_MEMO *memo, long long id,
                           const char *path) {
  for (int i = 0; i < memo->n; i++) {
    if (memo->id[i] == id) {
      char *copy = strdup(path);
      if (!copy) {
        return -1;
      }

      free(memo->path[i]);
      memo->path[i] = copy;
      return 0;
    }
  }

  if (memo->n == memo->cap) {
    int cap = memo->cap ? memo->cap * 2 : 64;
    long long *id2 = realloc(memo->id, sizeof *id2 * (size_t)cap);

    if (!id2) {
      return -1;
    }

    memo->id = id2;
    char **grown_paths = realloc(memo->path, sizeof *grown_paths * (size_t)cap);

    if (!grown_paths) {
      return -1;
    }

    memo->path = grown_paths;
    memo->cap = cap;
  }

  if (!(memo->path[memo->n] = strdup(path))) {
    return -1;
  }

  memo->id[memo->n++] = id;
  return 0;
}

const char *ctui_wm_qobuz_memo_get(const CTUI_WM_QOBUZ_MEMO *memo,
                                   long long id) {
  for (int i = 0; i < memo->n; i++) {
    if (memo->id[i] == id) {
      return memo->path[i];
    }
  }

  return NULL;
}

void ctui_wm_qobuz_memo_free(CTUI_WM_QOBUZ_MEMO *memo) {
  for (int i = 0; i < memo->n; i++) {
    free(memo->path[i]);
  }

  free(memo->id);
  free(memo->path);
  memset(memo, 0, sizeof *memo);
}

int ctui_wm_qobuz_memo_load(const char *dir, CTUI_WM_QOBUZ_MEMO *memo,
                            char *err, size_t err_cap) {
  memset(memo, 0, sizeof *memo);
  char path[4200];

  if (memo_path(dir, path, sizeof path) != 0) {
    snprintf(err, err_cap, "%s: too long", dir);
    return -1;
  }

  char *text = ctui_wm_qobuz_read_file(path, NULL);
  if (!text) {
    if (errno == ENOENT) {
      return 0;
    }

    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    return -1;
  }

  char perr[128];
  CTUI_JSON *json = ctui_json_parse(text, perr, sizeof perr);

  free(text);
  if (!json || json->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: %s", path, json ? "not an object" : perr);
    ctui_json_free(json);
    return -1;
  }

  for (int i = 0; i < json->count; i++) {
    char *end;
    long long id = strtoll(json->keys[i], &end, 10);
    const char *value = ctui_json_str(&json->items[i], NULL);

    if (!*end && id > 0 && value &&
        ctui_wm_qobuz_memo_set(memo, id, value) != 0) {
      snprintf(err, err_cap, "out of memory");
      ctui_json_free(json);
      ctui_wm_qobuz_memo_free(memo);

      return -1;
    }
  }

  ctui_json_free(json);
  return 0;
}

int ctui_wm_qobuz_memo_save(const char *dir, const CTUI_WM_QOBUZ_MEMO *memo,
                            char *err, size_t err_cap) {
  char path[4200];
  if (memo_path(dir, path, sizeof path) != 0 ||
      ctui_wm_qobuz_mkdirs(dir, 0700) != 0) {
    snprintf(err, err_cap, "%s: %s", dir, strerror(errno));
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "{", 1);

  for (int i = 0; i < memo->n; i++) {
    ctui_buf_printf(&buf, "%s\n  \"%lld\": ", i ? "," : "", memo->id[i]);
    ctui_json_quote(&buf, memo->path[i]);
  }

  ctui_buf_add(&buf, "\n}\n", 3);
  int rc = buf.s ? ctui_wm_qobuz_write_file(path, buf.s, buf.len, 0600) : -1;

  if (rc != 0) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
  }

  free(buf.s);
  return rc;
}

/* --- the purchases --- */

int ctui_wm_qobuz_purchases(const CTUI_WM_QOBUZ *qobuz,
                            CTUI_WM_QOBUZ_ALBUMS *albums, char *err,
                            size_t err_cap) {
  static const char *const types[] = {"albums", "tracks"};
  for (int k = 0; k < 2; k++) {
    int offset = 0;
    int total = 0;
    int got;

    do {
      char off[16];
      snprintf(off, sizeof off, "%d", offset);
      CTUI_WM_QOBUZ_PARAM params[] = {
          {"type", types[k]}, {"limit", PAGE}, {"offset", off}};
      CTUI_JSON *json = ctui_wm_qobuz_get(qobuz, "purchase/getUserPurchases",
                                          params, 3, 0, NULL, err, err_cap);

      got = json ? ctui_wm_qobuz_purchases_parse(json, types[k], albums, &total,
                                                 err, err_cap)
                 : -1;
      ctui_json_free(json);

      if (got < 0) {
        return -1;
      }

      offset += got;
    } while (got > 0 && offset < total);
  }

  return 0;
}

/* --- downloading --- */

typedef struct {
  const CTUI_WM_QOBUZ_SYNC *s;
  int fd, flac;
  CTUI_WM_QOBUZ_FLAC f;
  size_t got, total;
  char err[256];
} DL;

static int write_all(void *ctx, const char *buf, size_t len) {
  DL *download = ctx;
  while (len) {
    ssize_t w = write(download->fd, buf, len);
    if (w < 0 && errno == EINTR) {
      continue;
    }

    if (w <= 0) {
      snprintf(download->err, sizeof download->err, "writing: %s",
               strerror(errno));
      return -1;
    }

    buf += w;
    len -= (size_t)w;
  }

  return 0;
}

static int dl_head(void *ctx, const CSERVE_HTTP_REPLY *reply) {
  DL *download = ctx;
  if (reply->status != 200) {
    snprintf(download->err, sizeof download->err, "the file: HTTP %d",
             reply->status);
    return 1;
  }

  char len[32];
  if (download->s->q->net->header(reply, "Content-Length", len, sizeof len)) {
    download->total = (size_t)strtoull(len, NULL, 10);
  }

  return 0;
}

static int dl_body(void *ctx, const char *buf, size_t len) {
  DL *download = ctx;
  if (download->flac) {
    if (ctui_wm_qobuz_flac_feed(&download->f, buf, len, download->err,
                                sizeof download->err) != 0) {
      return 1;
    }
  }

  else if (write_all(download, buf, len) != 0) {
    return 1;
  }

  download->got += len;
  if (download->s->progress) {
    download->s->progress(download->s->ctx, download->got, download->total);
  }

  return 0;
}

static void say(const CTUI_WM_QOBUZ_SYNC *sync, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void say(const CTUI_WM_QOBUZ_SYNC *sync, const char *fmt, ...) {
  if (!sync->say) {
    return;
  }

  char line[4400];
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  sync->say(sync->ctx, line);
}

/* the parent directory of path made */
static int mkparent(const char *path) {
  char dir[4200];
  snprintf(dir, sizeof dir, "%s", path);
  char *slash = strrchr(dir, '/');

  if (!slash || slash == dir) {
    return 0;
  }

  *slash = '\0';
  return ctui_wm_qobuz_mkdirs(dir, 0755);
}

/* url's body into path through path.part (tags: a FLAC's, NULL: as it
 * comes): 0, or -1 with why in err */
static int download(const CTUI_WM_QOBUZ_SYNC *sync, const char *url,
                    const char *path, const char *const *tags, char *err,
                    size_t err_cap) {
  char part[4200];
  if (snprintf(part, sizeof part, "%s.part", path) >= (int)sizeof part ||
      mkparent(path) != 0) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    return -1;
  }

  DL download_ctx = {.s = sync, .flac = tags != NULL};
  download_ctx.fd = open(part, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

  if (download_ctx.fd < 0) {
    snprintf(err, err_cap, "%s: %s", part, strerror(errno));
    return -1;
  }

  download_ctx.f.tags = tags;
  download_ctx.f.out = write_all;
  download_ctx.f.ctx = &download_ctx;
  CSERVE_HTTP_REQ req = {.url = url,
                         .timeout_ms =
                             sync->q->timeout_ms ? sync->q->timeout_ms : 30000};
  CSERVE_HTTP_SINK sink = {
      .head = dl_head, .body = dl_body, .ctx = &download_ctx};
  CSERVE_HTTP_REPLY reply = {0};
  char nerr[256] = "";
  int rc = sync->q->net->http_stream(&req, &sink, &reply, nerr, sizeof nerr);

  free(reply.body);
  if (rc != 0 || download_ctx.err[0]) {
    /* never the URL: it is signed */
    snprintf(err, err_cap, "%s", download_ctx.err[0] ? download_ctx.err : nerr);
    rc = -1;
  }

  else if (download_ctx.flac &&
           ctui_wm_qobuz_flac_end(&download_ctx.f, err, err_cap) != 0) {
    rc = -1;
  }

  else if (download_ctx.total && download_ctx.got != download_ctx.total) {
    snprintf(err, err_cap, "the file ended early");
    rc = -1;
  }

  ctui_wm_qobuz_flac_free(&download_ctx.f);
  if (rc == 0 && (fsync(download_ctx.fd) != 0 || close(download_ctx.fd) != 0)) {
    snprintf(err, err_cap, "%s: %s", part, strerror(errno));
    unlink(part);
    return -1;
  }

  if (rc != 0) {
    close(download_ctx.fd);
    unlink(part);
    return -1;
  }

  if (rename(part, path) != 0) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    unlink(part);
    return -1;
  }

  return 0;
}

static int exists(const char *path) {
  struct stat file_info;
  return stat(path, &file_info) == 0;
}

/* a's cover as cover.jpg beside track_path, if it isn't there yet */
static void cover(const CTUI_WM_QOBUZ_SYNC *sync,
                  const CTUI_WM_QOBUZ_ALBUM *album, const char *track_path) {
  char path[4200];
  snprintf(path, sizeof path, "%s", track_path);
  char *slash = strrchr(path, '/');

  if (!album->cover[0] || !slash ||
      (size_t)(slash - path) + sizeof "/cover.jpg" > sizeof path) {
    return;
  }

  strcpy(slash, "/cover.jpg");
  if (exists(path)) {
    return;
  }

  char err[256];
  if (download(sync, album->cover, path, NULL, err, sizeof err) != 0) {
    say(sync, "! %s: %s", path, err);
  }
}

/* track `qobuz_track` of a: 0 fetched or there, 1 failed (said), -1 can't go
 * on */
static int track(const CTUI_WM_QOBUZ_SYNC *sync,
                 const CTUI_WM_QOBUZ_ALBUM *album,
                 const CTUI_WM_QOBUZ_TRACK *qobuz_track,
                 CTUI_WM_QOBUZ_MEMO *memo, CTUI_WM_QOBUZ_SYNCED *synced,
                 char *err, size_t err_cap) {
  const char *done = ctui_wm_qobuz_memo_get(memo, qobuz_track->id);
  if (done && exists(done)) {
    return 0;
  }

  char flac[4096];
  char mp3[4096];

  if (ctui_wm_qobuz_track_path(sync->c->music_dir, album, qobuz_track, "flac",
                               flac, sizeof flac) != 0 ||
      ctui_wm_qobuz_track_path(sync->c->music_dir, album, qobuz_track, "mp3",
                               mp3, sizeof mp3) != 0) {
    say(sync, "! %s - %s: its path is too long", album->artist,
        qobuz_track->title);
    synced->failed++;
    return 1;
  }

  const char *want = sync->c->format == 5 ? mp3 : flac;
  const char *there = exists(flac) ? flac : exists(mp3) ? mp3 : NULL;

  if (there) {
    say(sync, "= %s (there)", there);
    synced->there++;

    if (!sync->dry &&
        (ctui_wm_qobuz_memo_set(memo, qobuz_track->id, there) != 0 ||
         ctui_wm_qobuz_memo_save(sync->dir, memo, err, err_cap) != 0)) {
      return -1;
    }

    return 0;
  }

  if (sync->dry) {
    say(sync, "+ %s", want);
    synced->fetched++;
    return 0;
  }

  char id[32];
  char fmt[8];

  snprintf(id, sizeof id, "%lld", qobuz_track->id);
  snprintf(fmt, sizeof fmt, "%d", sync->c->format);
  CTUI_WM_QOBUZ_PARAM params[] = {
      {"format_id", fmt}, {"intent", "download"}, {"track_id", id}};
  int code;
  char why[256];
  CTUI_JSON *json = ctui_wm_qobuz_get_signed(sync->q, "track/getFileUrl",
                                             params, 3, &code, why, sizeof why);
  CTUI_WM_QOBUZ_FILE file = {0};
  int rc = json ? ctui_wm_qobuz_file_parse(json, &file, why, sizeof why) : -1;

  ctui_json_free(json);
  if (rc != 0) {
    ctui_wm_qobuz_file_free(&file);
    if (code == 401) {
      snprintf(err, err_cap, "the token was refused (ctui-qobuz login)");
      return -1;
    }

    say(sync, "! %s: %s", want, why);
    synced->failed++;
    return 1;
  }

  int is_mp3 = file.format == 5 || !strcmp(file.mime, "audio/mpeg");
  const char *path = is_mp3 ? mp3 : flac;
  CTUI_BUF table_buf = {0};
  const char *tags[24];

  ctui_wm_qobuz_tags(album, qobuz_track, &table_buf, tags, 24);
  say(sync, "+ %s (%d bit, %g kHz)", path, file.bits, file.khz);
  /* MP3s as they come (their ID3 tags are the shop's) */
  rc = download(sync, file.url, path, is_mp3 ? NULL : tags, why, sizeof why);
  ctui_wm_qobuz_file_free(&file);
  free(table_buf.s);

  if (rc != 0) {
    say(sync, "! %s: %s", path, why);
    synced->failed++;
    return 1;
  }

  synced->fetched++;
  cover(sync, album, path);

  if (ctui_wm_qobuz_memo_set(memo, qobuz_track->id, path) != 0 ||
      ctui_wm_qobuz_memo_save(sync->dir, memo, err, err_cap) != 0) {
    return -1;
  }

  return 0;
}

int ctui_wm_qobuz_sync(const CTUI_WM_QOBUZ_SYNC *sync,
                       CTUI_WM_QOBUZ_ALBUMS *albums,
                       CTUI_WM_QOBUZ_SYNCED *synced, char *err,
                       size_t err_cap) {
  memset(synced, 0, sizeof *synced);
  CTUI_WM_QOBUZ_MEMO memo;

  if (ctui_wm_qobuz_memo_load(sync->dir, &memo, err, err_cap) != 0) {
    ctui_wm_qobuz_memo_free(&memo);
    return -1;
  }

  int rc = 0;
  for (int i = 0; i < albums->n && rc == 0; i++) {
    CTUI_WM_QOBUZ_ALBUM *album = &albums->a[i];
    if (!album->n) {
      /* an album bought whole: its tracks */
      CTUI_WM_QOBUZ_PARAM params[] = {{"album_id", album->id}};
      char why[256];
      int code;
      CTUI_JSON *json = ctui_wm_qobuz_get(sync->q, "album/get", params, 1, 0,
                                          &code, why, sizeof why);
      CTUI_WM_QOBUZ_ALBUM full;
      int ok =
          json && ctui_wm_qobuz_album_parse(json, &full, why, sizeof why) == 0;

      ctui_json_free(json);
      if (!ok) {
        if (json) {
          ctui_wm_qobuz_album_free(&full);
        }

        if (code == 401) {
          snprintf(err, err_cap, "the token was refused (ctui-qobuz login)");
          rc = -1;
          break;
        }

        say(sync, "! %s - %s: %s", album->artist, album->title, why);
        synced->failed++;
        continue;
      }

      ctui_wm_qobuz_album_free(album);
      *album = full;
    }

    for (int k = 0; k < album->n && rc == 0; k++) {
      if (track(sync, album, &album->t[k], &memo, synced, err, err_cap) < 0) {
        rc = -1;
      }
    }
  }

  ctui_wm_qobuz_memo_free(&memo);
  return rc;
}
