/* Qobuz's albums and tracks (catalog.h) */
#define _POSIX_C_SOURCE 200809L

#include "catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const CTUI_JSON *get(const CTUI_JSON *json, const char *key) {
  return json && json->type == CTUI_JSON_OBJECT ? ctui_json_get(json, key)
                                                : NULL;
}

/* a string, or a number as one (ids come both ways); NULL: neither */
static char *text_of(const CTUI_JSON *value) {
  if (value && value->type == CTUI_JSON_STRING) {
    return strdup(value->string);
  }

  if (value && value->type == CTUI_JSON_NUMBER) {
    char name[32];
    snprintf(name, sizeof name, "%.0f", value->number);
    return strdup(name);
  }

  return NULL;
}

static char *str(const CTUI_JSON *value) {
  char *text =
      value && value->type == CTUI_JSON_STRING ? strdup(value->string) : NULL;
  return text ? text : strdup("");
}

/* "name" of an object member ({"name": ...}), or "" */
static char *name_of(const CTUI_JSON *json, const char *key) {
  return str(get(get(json, key), "name"));
}

static int num(const CTUI_JSON *value, int dflt) {
  if (value && value->type == CTUI_JSON_STRING) {
    char *end;
    long number = strtol(value->string, &end, 10);
    return *end || number < 0 || number > 1000000 ? dflt : (int)number;
  }

  return ctui_json_int(value, dflt);
}

/* "title (version)", unless the title holds the version already */
static char *titled(const CTUI_JSON *json) {
  const char *input = ctui_json_str(get(json, "title"), "");
  const char *value = ctui_json_str(get(json, "version"), "");

  if (!value[0] || strstr(input, value)) {
    return strdup(input);
  }

  size_t len = strlen(input) + strlen(value) + 4;
  char *text = malloc(len);

  if (text) {
    snprintf(text, len, "%s (%s)", input, value);
  }

  return text;
}

int ctui_wm_qobuz_track_parse(const CTUI_JSON *json,
                              const CTUI_WM_QOBUZ_ALBUM *album,
                              CTUI_WM_QOBUZ_TRACK *track) {
  memset(track, 0, sizeof *track);
  const CTUI_JSON *id = get(json, "id");

  if (id && id->type == CTUI_JSON_STRING) {
    track->id = strtoll(id->string, NULL, 10);
  }

  else {
    track->id = ctui_json_llong(id, 0);
  }

  track->title = titled(json);
  track->artist = name_of(json, "performer");

  if (track->artist && !track->artist[0] && album && album->artist) {
    free(track->artist);
    track->artist = strdup(album->artist);
  }

  track->composer = name_of(json, "composer");
  track->isrc = str(get(json, "isrc"));
  track->copyright = str(get(json, "copyright"));
  track->number = num(get(json, "track_number"), 1);
  track->disc = num(get(json, "media_number"), 1);
  track->duration = num(get(json, "duration"), 0);
  track->bits = num(get(json, "maximum_bit_depth"), 16);
  track->khz = ctui_json_num(get(json, "maximum_sampling_rate"), 44.1);

  if (!track->title || !track->artist || !track->composer || !track->isrc ||
      !track->copyright) {
    return -1;
  }

  return track->id > 0 ? 0 : -1;
}

void ctui_wm_qobuz_track_free(CTUI_WM_QOBUZ_TRACK *track) {
  free(track->title);
  free(track->artist);
  free(track->composer);
  free(track->isrc);
  free(track->copyright);
  memset(track, 0, sizeof *track);
}

static char *date_of(const CTUI_JSON *json) {
  const char *value = ctui_json_str(get(json, "release_date_original"), "");
  if (strlen(value) >= 4) {
    return strdup(value);
  }

  long long at = ctui_json_llong(get(json, "released_at"), 0);
  char text[16] = "";
  time_t when = (time_t)at;
  struct tm tm;

  if (at > 0 && gmtime_r(&when, &tm)) {
    strftime(text, sizeof text, "%Y-%m-%d", &tm);
  }

  return strdup(text);
}

int ctui_wm_qobuz_album_parse(const CTUI_JSON *json, CTUI_WM_QOBUZ_ALBUM *album,
                              char *err, size_t err_cap) {
  memset(album, 0, sizeof *album);
  album->id = text_of(get(json, "id"));

  if (!album->id || !album->id[0]) {
    snprintf(err, err_cap, "an album without an id");
    return -1;
  }

  album->title = titled(json);
  album->artist = name_of(json, "artist");
  album->date = date_of(json);
  album->genre = name_of(json, "genre");
  album->label = name_of(json, "label");
  album->upc = str(get(json, "upc"));
  album->copyright = str(get(json, "copyright"));
  album->cover = str(get(get(json, "image"), "large"));
  album->total = num(get(json, "tracks_count"), 0);
  album->discs = num(get(json, "media_count"), 1);

  if (!album->title || !album->artist || !album->date || !album->genre ||
      !album->label || !album->upc || !album->copyright || !album->cover) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  const CTUI_JSON *items = get(get(json, "tracks"), "items");
  if (items && items->type == CTUI_JSON_ARRAY && items->count > 0) {
    album->t = calloc((size_t)items->count, sizeof *album->t);
    if (!album->t) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }

    for (int i = 0; i < items->count; i++) {
      if (ctui_wm_qobuz_track_parse(&items->items[i], album,
                                    &album->t[album->n]) == 0) {
        album->n++;
      }

      else {
        ctui_wm_qobuz_track_free(&album->t[album->n]);
      }
    }
  }

  return 0;
}

void ctui_wm_qobuz_album_free(CTUI_WM_QOBUZ_ALBUM *album) {
  free(album->id);
  free(album->title);
  free(album->artist);
  free(album->date);
  free(album->genre);
  free(album->label);
  free(album->upc);
  free(album->copyright);
  free(album->cover);

  for (int i = 0; i < album->n; i++) {
    ctui_wm_qobuz_track_free(&album->t[i]);
  }

  free(album->t);
  memset(album, 0, sizeof *album);
}

static CTUI_WM_QOBUZ_ALBUM *push(CTUI_WM_QOBUZ_ALBUMS *albums) {
  if (albums->n == albums->cap) {
    int cap = albums->cap ? albums->cap * 2 : 16;
    CTUI_WM_QOBUZ_ALBUM *album =
        realloc(albums->a, sizeof *album * (size_t)cap);

    if (!album) {
      return NULL;
    }

    albums->a = album;
    albums->cap = cap;
  }

  return &albums->a[albums->n];
}

int ctui_wm_qobuz_purchases_parse(const CTUI_JSON *json, const char *type,
                                  CTUI_WM_QOBUZ_ALBUMS *albums, int *total,
                                  char *err, size_t err_cap) {
  const CTUI_JSON *page = get(json, type);
  const CTUI_JSON *items = get(page, "items");

  *total = num(get(page, "total"), 0);
  if (!items || items->type != CTUI_JSON_ARRAY) {
    snprintf(err, err_cap, "no %s in the purchases' reply", type);
    return -1;
  }

  int tracks = !strcmp(type, "tracks");
  int got = 0;

  for (int i = 0; i < items->count; i++) {
    const CTUI_JSON *item = &items->items[i];
    CTUI_WM_QOBUZ_ALBUM *album = push(albums);

    if (!album) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }

    char why[128];
    if (ctui_wm_qobuz_album_parse(tracks ? get(item, "album") : item, album,
                                  why, sizeof why) != 0) {
      ctui_wm_qobuz_album_free(album);
      continue;
    }

    if (tracks) {
      /* the track as its album's only one */
      for (int k = 0; k < album->n; k++) {
        ctui_wm_qobuz_track_free(&album->t[k]);
      }

      free(album->t);
      album->n = 0;
      album->t = calloc(1, sizeof *album->t);

      if (!album->t ||
          ctui_wm_qobuz_track_parse(item, album, &album->t[0]) != 0) {
        if (album->t) {
          ctui_wm_qobuz_track_free(&album->t[0]);
        }

        ctui_wm_qobuz_album_free(album);
        continue;
      }

      album->n = 1;
    }

    albums->n++;
    got++;
  }

  return got;
}

void ctui_wm_qobuz_albums_free(CTUI_WM_QOBUZ_ALBUMS *albums) {
  for (int i = 0; i < albums->n; i++) {
    ctui_wm_qobuz_album_free(&albums->a[i]);
  }

  free(albums->a);
  memset(albums, 0, sizeof *albums);
}

int ctui_wm_qobuz_file_parse(const CTUI_JSON *json, CTUI_WM_QOBUZ_FILE *file,
                             char *err, size_t err_cap) {
  memset(file, 0, sizeof *file);
  const char *url = ctui_json_str(get(json, "url"), "");

  if (ctui_json_bool(get(json, "sample"), 0)) {
    snprintf(err, err_cap,
             "only a 30 s sample (not bought, or no "
             "subscription)");
    return -1;
  }

  if (!url[0]) {
    snprintf(err, err_cap,
             get(json, "url_template") ? "only in segments (not handled yet)"
                                       : "no file");
    return -1;
  }

  if (strncmp(url, "https://", 8) && strncmp(url, "http://", 7)) {
    snprintf(err, err_cap, "not a web address");
    return -1;
  }

  file->url = strdup(url);
  file->format = num(get(json, "format_id"), 0);
  file->bits = num(get(json, "bit_depth"), 16);
  file->khz = ctui_json_num(get(json, "sampling_rate"), 44.1);
  snprintf(file->mime, sizeof file->mime, "%s",
           ctui_json_str(get(json, "mime_type"), ""));

  if (!file->url) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  return 0;
}

void ctui_wm_qobuz_file_free(CTUI_WM_QOBUZ_FILE *file) {
  free(file->url);
  memset(file, 0, sizeof *file);
}
