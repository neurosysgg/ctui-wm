/* Qobuz's albums and tracks (catalog.h) */
#define _POSIX_C_SOURCE 200809L

#include "catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const CTUI_JSON *get(const CTUI_JSON *j, const char *k) {
  return j && j->type == CTUI_JSON_OBJECT ? ctui_json_get(j, k) : NULL;
}

/* a string, or a number as one (ids come both ways); NULL: neither */
static char *text_of(const CTUI_JSON *v) {
  if (v && v->type == CTUI_JSON_STRING) {
    return strdup(v->string);
  }
  if (v && v->type == CTUI_JSON_NUMBER) {
    char n[32];
    snprintf(n, sizeof n, "%.0f", v->number);
    return strdup(n);
  }
  return NULL;
}

static char *str(const CTUI_JSON *v) {
  char *s = v && v->type == CTUI_JSON_STRING ? strdup(v->string) : NULL;
  return s ? s : strdup("");
}

/* "name" of an object member ({"name": ...}), or "" */
static char *name_of(const CTUI_JSON *j, const char *k) {
  return str(get(get(j, k), "name"));
}

static int num(const CTUI_JSON *v, int dflt) {
  if (v && v->type == CTUI_JSON_STRING) {
    char *end;
    long n = strtol(v->string, &end, 10);
    return *end || n < 0 || n > 1000000 ? dflt : (int)n;
  }
  return ctui_json_int(v, dflt);
}

/* "title (version)", unless the title holds the version already */
static char *titled(const CTUI_JSON *j) {
  const char *t = ctui_json_str(get(j, "title"), "");
  const char *v = ctui_json_str(get(j, "version"), "");
  if (!v[0] || strstr(t, v)) {
    return strdup(t);
  }
  size_t n = strlen(t) + strlen(v) + 4;
  char *s = malloc(n);
  if (s) {
    snprintf(s, n, "%s (%s)", t, v);
  }
  return s;
}

int ctui_wm_qobuz_track_parse(const CTUI_JSON *j,
                              const CTUI_WM_QOBUZ_ALBUM *album,
                              CTUI_WM_QOBUZ_TRACK *t) {
  memset(t, 0, sizeof *t);
  const CTUI_JSON *id = get(j, "id");
  if (id && id->type == CTUI_JSON_STRING) {
    t->id = strtoll(id->string, NULL, 10);
  } else {
    t->id = ctui_json_llong(id, 0);
  }
  t->title = titled(j);
  t->artist = name_of(j, "performer");
  if (t->artist && !t->artist[0] && album && album->artist) {
    free(t->artist);
    t->artist = strdup(album->artist);
  }
  t->composer = name_of(j, "composer");
  t->isrc = str(get(j, "isrc"));
  t->copyright = str(get(j, "copyright"));
  t->number = num(get(j, "track_number"), 1);
  t->disc = num(get(j, "media_number"), 1);
  t->duration = num(get(j, "duration"), 0);
  t->bits = num(get(j, "maximum_bit_depth"), 16);
  t->khz = ctui_json_num(get(j, "maximum_sampling_rate"), 44.1);
  if (!t->title || !t->artist || !t->composer || !t->isrc || !t->copyright) {
    return -1;
  }
  return t->id > 0 ? 0 : -1;
}

void ctui_wm_qobuz_track_free(CTUI_WM_QOBUZ_TRACK *t) {
  free(t->title);
  free(t->artist);
  free(t->composer);
  free(t->isrc);
  free(t->copyright);
  memset(t, 0, sizeof *t);
}

static char *date_of(const CTUI_JSON *j) {
  const char *d = ctui_json_str(get(j, "release_date_original"), "");
  if (strlen(d) >= 4) {
    return strdup(d);
  }
  long long at = ctui_json_llong(get(j, "released_at"), 0);
  char s[16] = "";
  time_t tt = (time_t)at;
  struct tm tm;
  if (at > 0 && gmtime_r(&tt, &tm)) {
    strftime(s, sizeof s, "%Y-%m-%d", &tm);
  }
  return strdup(s);
}

int ctui_wm_qobuz_album_parse(const CTUI_JSON *j, CTUI_WM_QOBUZ_ALBUM *a,
                              char *err, size_t err_cap) {
  memset(a, 0, sizeof *a);
  a->id = text_of(get(j, "id"));
  if (!a->id || !a->id[0]) {
    snprintf(err, err_cap, "an album without an id");
    return -1;
  }
  a->title = titled(j);
  a->artist = name_of(j, "artist");
  a->date = date_of(j);
  a->genre = name_of(j, "genre");
  a->label = name_of(j, "label");
  a->upc = str(get(j, "upc"));
  a->copyright = str(get(j, "copyright"));
  a->cover = str(get(get(j, "image"), "large"));
  a->total = num(get(j, "tracks_count"), 0);
  a->discs = num(get(j, "media_count"), 1);
  if (!a->title || !a->artist || !a->date || !a->genre || !a->label ||
      !a->upc || !a->copyright || !a->cover) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  const CTUI_JSON *items = get(get(j, "tracks"), "items");
  if (items && items->type == CTUI_JSON_ARRAY && items->count > 0) {
    a->t = calloc((size_t)items->count, sizeof *a->t);
    if (!a->t) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }
    for (int i = 0; i < items->count; i++) {
      if (ctui_wm_qobuz_track_parse(&items->items[i], a, &a->t[a->n]) == 0) {
        a->n++;
      } else {
        ctui_wm_qobuz_track_free(&a->t[a->n]);
      }
    }
  }
  return 0;
}

void ctui_wm_qobuz_album_free(CTUI_WM_QOBUZ_ALBUM *a) {
  free(a->id);
  free(a->title);
  free(a->artist);
  free(a->date);
  free(a->genre);
  free(a->label);
  free(a->upc);
  free(a->copyright);
  free(a->cover);
  for (int i = 0; i < a->n; i++) {
    ctui_wm_qobuz_track_free(&a->t[i]);
  }
  free(a->t);
  memset(a, 0, sizeof *a);
}

static CTUI_WM_QOBUZ_ALBUM *push(CTUI_WM_QOBUZ_ALBUMS *l) {
  if (l->n == l->cap) {
    int cap = l->cap ? l->cap * 2 : 16;
    CTUI_WM_QOBUZ_ALBUM *a = realloc(l->a, sizeof *a * (size_t)cap);
    if (!a) {
      return NULL;
    }
    l->a = a;
    l->cap = cap;
  }
  return &l->a[l->n];
}

int ctui_wm_qobuz_purchases_parse(const CTUI_JSON *j, const char *type,
                                  CTUI_WM_QOBUZ_ALBUMS *l, int *total,
                                  char *err, size_t err_cap) {
  const CTUI_JSON *page = get(j, type);
  const CTUI_JSON *items = get(page, "items");
  *total = num(get(page, "total"), 0);
  if (!items || items->type != CTUI_JSON_ARRAY) {
    snprintf(err, err_cap, "no %s in the purchases' reply", type);
    return -1;
  }
  int tracks = !strcmp(type, "tracks"), got = 0;
  for (int i = 0; i < items->count; i++) {
    const CTUI_JSON *it = &items->items[i];
    CTUI_WM_QOBUZ_ALBUM *a = push(l);
    if (!a) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }
    char why[128];
    if (ctui_wm_qobuz_album_parse(tracks ? get(it, "album") : it, a, why,
                                  sizeof why) != 0) {
      ctui_wm_qobuz_album_free(a);
      continue;
    }
    if (tracks) {
      /* the track as its album's only one */
      for (int k = 0; k < a->n; k++) {
        ctui_wm_qobuz_track_free(&a->t[k]);
      }
      free(a->t);
      a->n = 0;
      a->t = calloc(1, sizeof *a->t);
      if (!a->t || ctui_wm_qobuz_track_parse(it, a, &a->t[0]) != 0) {
        if (a->t) {
          ctui_wm_qobuz_track_free(&a->t[0]);
        }
        ctui_wm_qobuz_album_free(a);
        continue;
      }
      a->n = 1;
    }
    l->n++;
    got++;
  }
  return got;
}

void ctui_wm_qobuz_albums_free(CTUI_WM_QOBUZ_ALBUMS *l) {
  for (int i = 0; i < l->n; i++) {
    ctui_wm_qobuz_album_free(&l->a[i]);
  }
  free(l->a);
  memset(l, 0, sizeof *l);
}

int ctui_wm_qobuz_file_parse(const CTUI_JSON *j, CTUI_WM_QOBUZ_FILE *f,
                             char *err, size_t err_cap) {
  memset(f, 0, sizeof *f);
  const char *url = ctui_json_str(get(j, "url"), "");
  if (ctui_json_bool(get(j, "sample"), 0)) {
    snprintf(err, err_cap,
             "only a 30 s sample (not bought, or no "
             "subscription)");
    return -1;
  }
  if (!url[0]) {
    snprintf(err, err_cap,
             get(j, "url_template") ? "only in segments (not handled yet)"
                                    : "no file");
    return -1;
  }
  if (strncmp(url, "https://", 8) && strncmp(url, "http://", 7)) {
    snprintf(err, err_cap, "not a web address");
    return -1;
  }
  f->url = strdup(url);
  f->format = num(get(j, "format_id"), 0);
  f->bits = num(get(j, "bit_depth"), 16);
  f->khz = ctui_json_num(get(j, "sampling_rate"), 44.1);
  snprintf(f->mime, sizeof f->mime, "%s",
           ctui_json_str(get(j, "mime_type"), ""));
  if (!f->url) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  return 0;
}

void ctui_wm_qobuz_file_free(CTUI_WM_QOBUZ_FILE *f) {
  free(f->url);
  memset(f, 0, sizeof *f);
}
