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

void ctui_wm_qobuz_name_part(const char *s, char *out, size_t cap) {
  size_t n = 0, max = cap - 1 < PART_MAX ? cap - 1 : PART_MAX;
  const unsigned char *c = (const unsigned char *)s;
  for (; *c; c++) {
    if (*c < 0x20 || *c == 0x7f) {
      continue;
    }
    if (n == max) {
      break;
    }
    out[n++] = *c == '/' ? '-' : (char)*c;
  }
  if (*c && (*c & 0xc0) == 0x80) {
    /* cut inside a character: the whole character goes */
    while (n > 0 && ((unsigned char)out[n - 1] & 0xc0) == 0x80) {
      n--;
    }
    if (n > 0 && ((unsigned char)out[n - 1] & 0xc0) == 0xc0) {
      n--;
    }
  }
  while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '.')) {
    n--;
  }
  out[n] = '\0';
  if (out[0] == '.') {
    out[0] = '_';
  }
  if (!n) {
    snprintf(out, cap, "_");
  }
}

int ctui_wm_qobuz_track_path(const char *music_dir,
                             const CTUI_WM_QOBUZ_ALBUM *a,
                             const CTUI_WM_QOBUZ_TRACK *t, const char *ext,
                             char *out, size_t cap) {
  char artist[PART_MAX + 1], album[PART_MAX + 16], title[PART_MAX + 1];
  ctui_wm_qobuz_name_part(a->artist[0] ? a->artist : t->artist, artist,
                          sizeof artist);
  char year[8] = "";
  if (strlen(a->date) >= 4 && a->date[0] >= '0' && a->date[0] <= '9') {
    snprintf(year, sizeof year, " (%.4s)", a->date);
  }
  char name[PART_MAX + 1];
  ctui_wm_qobuz_name_part(a->title, name, sizeof name);
  snprintf(album, sizeof album, "%s%s", name, year);
  ctui_wm_qobuz_name_part(t->title, title, sizeof title);
  char num[16];
  if (a->discs > 1) {
    snprintf(num, sizeof num, "%d-%02d", t->disc, t->number);
  } else {
    snprintf(num, sizeof num, "%02d", t->number);
  }
  int n = snprintf(out, cap, "%s/%s/%s/%s %s.%s", music_dir, artist, album, num,
                   title, ext);
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

int ctui_wm_qobuz_tags(const CTUI_WM_QOBUZ_ALBUM *a,
                       const CTUI_WM_QOBUZ_TRACK *t, CTUI_BUF *b,
                       const char **tags, int max) {
  char num[16], disc[16], discs[16], year[8];
  snprintf(num, sizeof num, "%d", t->number);
  snprintf(disc, sizeof disc, "%d", t->disc);
  snprintf(discs, sizeof discs, "%d", a->discs > 0 ? a->discs : 1);
  snprintf(year, sizeof year, "%.4s", a->date);
  const char *kv[][2] = {
      {"TITLE", t->title},
      {"ARTIST", t->artist},
      {"ALBUM", a->title},
      {"ALBUMARTIST", a->artist},
      {"TRACKNUMBER", num},
      {"DISCNUMBER", disc},
      {"DISCTOTAL", discs},
      {"DATE", a->date[0] ? a->date : year},
      {"GENRE", a->genre},
      {"ORGANIZATION", a->label},
      {"COMPOSER", t->composer},
      {"ISRC", t->isrc},
      {"BARCODE", a->upc},
      {"COPYRIGHT", t->copyright[0] ? t->copyright : a->copyright},
  };
  size_t at[sizeof kv / sizeof *kv];
  int n = 0;
  for (size_t i = 0; i < sizeof kv / sizeof *kv && n < max - 1; i++) {
    if (kv[i][1] && kv[i][1][0]) {
      at[n++] = b->len;
      ctui_buf_printf(b, "%s=%s", kv[i][0], kv[i][1]);
      ctui_buf_add(b, "", 1); /* each one ends in a NUL */
    }
  }
  if (!b->s) {
    n = 0;
  }
  for (int i = 0; i < n; i++) {
    tags[i] = b->s + at[i];
  }
  tags[n] = NULL;
  return n;
}

/* --- the memo --- */

static int memo_path(const char *dir, char *out, size_t cap) {
  return snprintf(out, cap, "%s/purchases.json", dir) < (int)cap ? 0 : -1;
}

int ctui_wm_qobuz_memo_set(CTUI_WM_QOBUZ_MEMO *m, long long id,
                           const char *path) {
  for (int i = 0; i < m->n; i++) {
    if (m->id[i] == id) {
      char *p = strdup(path);
      if (!p) {
        return -1;
      }
      free(m->path[i]);
      m->path[i] = p;
      return 0;
    }
  }
  if (m->n == m->cap) {
    int cap = m->cap ? m->cap * 2 : 64;
    long long *id2 = realloc(m->id, sizeof *id2 * (size_t)cap);
    if (!id2) {
      return -1;
    }
    m->id = id2;
    char **p2 = realloc(m->path, sizeof *p2 * (size_t)cap);
    if (!p2) {
      return -1;
    }
    m->path = p2;
    m->cap = cap;
  }
  if (!(m->path[m->n] = strdup(path))) {
    return -1;
  }
  m->id[m->n++] = id;
  return 0;
}

const char *ctui_wm_qobuz_memo_get(const CTUI_WM_QOBUZ_MEMO *m, long long id) {
  for (int i = 0; i < m->n; i++) {
    if (m->id[i] == id) {
      return m->path[i];
    }
  }
  return NULL;
}

void ctui_wm_qobuz_memo_free(CTUI_WM_QOBUZ_MEMO *m) {
  for (int i = 0; i < m->n; i++) {
    free(m->path[i]);
  }
  free(m->id);
  free(m->path);
  memset(m, 0, sizeof *m);
}

int ctui_wm_qobuz_memo_load(const char *dir, CTUI_WM_QOBUZ_MEMO *m, char *err,
                            size_t err_cap) {
  memset(m, 0, sizeof *m);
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
  CTUI_JSON *j = ctui_json_parse(text, perr, sizeof perr);
  free(text);
  if (!j || j->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: %s", path, j ? "not an object" : perr);
    ctui_json_free(j);
    return -1;
  }
  for (int i = 0; i < j->count; i++) {
    char *end;
    long long id = strtoll(j->keys[i], &end, 10);
    const char *p = ctui_json_str(&j->items[i], NULL);
    if (!*end && id > 0 && p && ctui_wm_qobuz_memo_set(m, id, p) != 0) {
      snprintf(err, err_cap, "out of memory");
      ctui_json_free(j);
      ctui_wm_qobuz_memo_free(m);
      return -1;
    }
  }
  ctui_json_free(j);
  return 0;
}

int ctui_wm_qobuz_memo_save(const char *dir, const CTUI_WM_QOBUZ_MEMO *m,
                            char *err, size_t err_cap) {
  char path[4200];
  if (memo_path(dir, path, sizeof path) != 0 ||
      ctui_wm_qobuz_mkdirs(dir, 0700) != 0) {
    snprintf(err, err_cap, "%s: %s", dir, strerror(errno));
    return -1;
  }
  CTUI_BUF b = {0};
  ctui_buf_add(&b, "{", 1);
  for (int i = 0; i < m->n; i++) {
    ctui_buf_printf(&b, "%s\n  \"%lld\": ", i ? "," : "", m->id[i]);
    ctui_json_quote(&b, m->path[i]);
  }
  ctui_buf_add(&b, "\n}\n", 3);
  int rc = b.s ? ctui_wm_qobuz_write_file(path, b.s, b.len, 0600) : -1;
  if (rc != 0) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
  }
  free(b.s);
  return rc;
}

/* --- the purchases --- */

int ctui_wm_qobuz_purchases(const CTUI_WM_QOBUZ *q, CTUI_WM_QOBUZ_ALBUMS *l,
                            char *err, size_t err_cap) {
  static const char *const types[] = {"albums", "tracks"};
  for (int k = 0; k < 2; k++) {
    int offset = 0, total = 0, got;
    do {
      char off[16];
      snprintf(off, sizeof off, "%d", offset);
      CTUI_WM_QOBUZ_PARAM p[] = {
          {"type", types[k]}, {"limit", PAGE}, {"offset", off}};
      CTUI_JSON *j = ctui_wm_qobuz_get(q, "purchase/getUserPurchases", p, 3, 0,
                                       NULL, err, err_cap);
      got = j ? ctui_wm_qobuz_purchases_parse(j, types[k], l, &total, err,
                                              err_cap)
              : -1;
      ctui_json_free(j);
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

static int write_all(void *ctx, const char *buf, size_t n) {
  DL *d = ctx;
  while (n) {
    ssize_t w = write(d->fd, buf, n);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w <= 0) {
      snprintf(d->err, sizeof d->err, "writing: %s", strerror(errno));
      return -1;
    }
    buf += w;
    n -= (size_t)w;
  }
  return 0;
}

static int dl_head(void *ctx, const CTUI_WM_HTTP_REPLY *rep) {
  DL *d = ctx;
  if (rep->status != 200) {
    snprintf(d->err, sizeof d->err, "the file: HTTP %d", rep->status);
    return 1;
  }
  char len[32];
  if (d->s->q->net->header(rep, "Content-Length", len, sizeof len)) {
    d->total = (size_t)strtoull(len, NULL, 10);
  }
  return 0;
}

static int dl_body(void *ctx, const char *buf, size_t n) {
  DL *d = ctx;
  if (d->flac) {
    if (ctui_wm_qobuz_flac_feed(&d->f, buf, n, d->err, sizeof d->err) != 0) {
      return 1;
    }
  } else if (write_all(d, buf, n) != 0) {
    return 1;
  }
  d->got += n;
  if (d->s->progress) {
    d->s->progress(d->s->ctx, d->got, d->total);
  }
  return 0;
}

static void say(const CTUI_WM_QOBUZ_SYNC *s, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void say(const CTUI_WM_QOBUZ_SYNC *s, const char *fmt, ...) {
  if (!s->say) {
    return;
  }
  char line[4400];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  s->say(s->ctx, line);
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
static int download(const CTUI_WM_QOBUZ_SYNC *s, const char *url,
                    const char *path, const char *const *tags, char *err,
                    size_t err_cap) {
  char part[4200];
  if (snprintf(part, sizeof part, "%s.part", path) >= (int)sizeof part ||
      mkparent(path) != 0) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    return -1;
  }
  DL d = {.s = s, .flac = tags != NULL};
  d.fd = open(part, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (d.fd < 0) {
    snprintf(err, err_cap, "%s: %s", part, strerror(errno));
    return -1;
  }
  d.f.tags = tags;
  d.f.out = write_all;
  d.f.ctx = &d;
  CTUI_WM_HTTP_REQ req = {
      .url = url, .timeout_ms = s->q->timeout_ms ? s->q->timeout_ms : 30000};
  CTUI_WM_HTTP_SINK sink = {.head = dl_head, .body = dl_body, .ctx = &d};
  CTUI_WM_HTTP_REPLY rep = {0};
  char nerr[256] = "";
  int rc = s->q->net->http_stream(&req, &sink, &rep, nerr, sizeof nerr);
  free(rep.body);
  if (rc != 0 || d.err[0]) {
    /* never the URL: it is signed */
    snprintf(err, err_cap, "%s", d.err[0] ? d.err : nerr);
    rc = -1;
  } else if (d.flac && ctui_wm_qobuz_flac_end(&d.f, err, err_cap) != 0) {
    rc = -1;
  } else if (d.total && d.got != d.total) {
    snprintf(err, err_cap, "the file ended early");
    rc = -1;
  }
  ctui_wm_qobuz_flac_free(&d.f);
  if (rc == 0 && (fsync(d.fd) != 0 || close(d.fd) != 0)) {
    snprintf(err, err_cap, "%s: %s", part, strerror(errno));
    unlink(part);
    return -1;
  }
  if (rc != 0) {
    close(d.fd);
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
  struct stat st;
  return stat(path, &st) == 0;
}

/* a's cover as cover.jpg beside track_path, if it isn't there yet */
static void cover(const CTUI_WM_QOBUZ_SYNC *s, const CTUI_WM_QOBUZ_ALBUM *a,
                  const char *track_path) {
  char path[4200];
  snprintf(path, sizeof path, "%s", track_path);
  char *slash = strrchr(path, '/');
  if (!a->cover[0] || !slash ||
      (size_t)(slash - path) + sizeof "/cover.jpg" > sizeof path) {
    return;
  }
  strcpy(slash, "/cover.jpg");
  if (exists(path)) {
    return;
  }
  char err[256];
  if (download(s, a->cover, path, NULL, err, sizeof err) != 0) {
    say(s, "! %s: %s", path, err);
  }
}

/* track t of a: 0 fetched or there, 1 failed (said), -1 can't go on */
static int track(const CTUI_WM_QOBUZ_SYNC *s, const CTUI_WM_QOBUZ_ALBUM *a,
                 const CTUI_WM_QOBUZ_TRACK *t, CTUI_WM_QOBUZ_MEMO *m,
                 CTUI_WM_QOBUZ_SYNCED *r, char *err, size_t err_cap) {
  const char *done = ctui_wm_qobuz_memo_get(m, t->id);
  if (done && exists(done)) {
    return 0;
  }
  char flac[4096], mp3[4096];
  if (ctui_wm_qobuz_track_path(s->c->music_dir, a, t, "flac", flac,
                               sizeof flac) != 0 ||
      ctui_wm_qobuz_track_path(s->c->music_dir, a, t, "mp3", mp3, sizeof mp3) !=
          0) {
    say(s, "! %s - %s: its path is too long", a->artist, t->title);
    r->failed++;
    return 1;
  }
  const char *want = s->c->format == 5 ? mp3 : flac;
  const char *there = exists(flac) ? flac : exists(mp3) ? mp3 : NULL;
  if (there) {
    say(s, "= %s (there)", there);
    r->there++;
    if (!s->dry && (ctui_wm_qobuz_memo_set(m, t->id, there) != 0 ||
                    ctui_wm_qobuz_memo_save(s->dir, m, err, err_cap) != 0)) {
      return -1;
    }
    return 0;
  }
  if (s->dry) {
    say(s, "+ %s", want);
    r->fetched++;
    return 0;
  }
  char id[32], fmt[8];
  snprintf(id, sizeof id, "%lld", t->id);
  snprintf(fmt, sizeof fmt, "%d", s->c->format);
  CTUI_WM_QOBUZ_PARAM p[] = {
      {"format_id", fmt}, {"intent", "download"}, {"track_id", id}};
  int code;
  char why[256];
  CTUI_JSON *j = ctui_wm_qobuz_get_signed(s->q, "track/getFileUrl", p, 3, &code,
                                          why, sizeof why);
  CTUI_WM_QOBUZ_FILE f = {0};
  int rc = j ? ctui_wm_qobuz_file_parse(j, &f, why, sizeof why) : -1;
  ctui_json_free(j);
  if (rc != 0) {
    ctui_wm_qobuz_file_free(&f);
    if (code == 401) {
      snprintf(err, err_cap, "the token was refused (ctui-qobuz login)");
      return -1;
    }
    say(s, "! %s: %s", want, why);
    r->failed++;
    return 1;
  }
  int is_mp3 = f.format == 5 || !strcmp(f.mime, "audio/mpeg");
  const char *path = is_mp3 ? mp3 : flac;
  CTUI_BUF tb = {0};
  const char *tags[24];
  ctui_wm_qobuz_tags(a, t, &tb, tags, 24);
  say(s, "+ %s (%d bit, %g kHz)", path, f.bits, f.khz);
  /* MP3s as they come (their ID3 tags are the shop's) */
  rc = download(s, f.url, path, is_mp3 ? NULL : tags, why, sizeof why);
  ctui_wm_qobuz_file_free(&f);
  free(tb.s);
  if (rc != 0) {
    say(s, "! %s: %s", path, why);
    r->failed++;
    return 1;
  }
  r->fetched++;
  cover(s, a, path);
  if (ctui_wm_qobuz_memo_set(m, t->id, path) != 0 ||
      ctui_wm_qobuz_memo_save(s->dir, m, err, err_cap) != 0) {
    return -1;
  }
  return 0;
}

int ctui_wm_qobuz_sync(const CTUI_WM_QOBUZ_SYNC *s, CTUI_WM_QOBUZ_ALBUMS *l,
                       CTUI_WM_QOBUZ_SYNCED *r, char *err, size_t err_cap) {
  memset(r, 0, sizeof *r);
  CTUI_WM_QOBUZ_MEMO m;
  if (ctui_wm_qobuz_memo_load(s->dir, &m, err, err_cap) != 0) {
    ctui_wm_qobuz_memo_free(&m);
    return -1;
  }
  int rc = 0;
  for (int i = 0; i < l->n && rc == 0; i++) {
    CTUI_WM_QOBUZ_ALBUM *a = &l->a[i];
    if (!a->n) {
      /* an album bought whole: its tracks */
      CTUI_WM_QOBUZ_PARAM p[] = {{"album_id", a->id}};
      char why[256];
      int code;
      CTUI_JSON *j =
          ctui_wm_qobuz_get(s->q, "album/get", p, 1, 0, &code, why, sizeof why);
      CTUI_WM_QOBUZ_ALBUM full;
      int ok = j && ctui_wm_qobuz_album_parse(j, &full, why, sizeof why) == 0;
      ctui_json_free(j);
      if (!ok) {
        if (j) {
          ctui_wm_qobuz_album_free(&full);
        }
        if (code == 401) {
          snprintf(err, err_cap, "the token was refused (ctui-qobuz login)");
          rc = -1;
          break;
        }
        say(s, "! %s - %s: %s", a->artist, a->title, why);
        r->failed++;
        continue;
      }
      ctui_wm_qobuz_album_free(a);
      *a = full;
    }
    for (int k = 0; k < a->n && rc == 0; k++) {
      if (track(s, a, &a->t[k], &m, r, err, err_cap) < 0) {
        rc = -1;
      }
    }
  }
  ctui_wm_qobuz_memo_free(&m);
  return rc;
}
