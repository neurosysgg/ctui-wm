/* ctui's record reader (json/record.h) and ctui-files' fields cache over
 * it (apps/files/metacache.c). The input as one object: what the reader
 * takes, json.c's parser takes too, with the same strings and integers
 * (json.c is laxer -- comments, trailing commas -- so not the other way;
 * a number past a double's json.c refuses and the reader clamps);
 * every string is NUL-terminated in the arena. Then the input as a cache
 * file (after a good header): opened, a few paths looked up, closed. */
#include "fuzz.h"

#include "files/metacache.h"
#include "json/json.h"
#include "json/record.h"

#include <fcntl.h>
#include <stddef.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
  const char *path, *artist;
  long long size;
  double gain;
  int on, has_size, has_gain, has_on;
} REC;

static const CTUI_JSON_REC_FIELD FIELDS[] = {
    {"path", CTUI_JSON_REC_STR, offsetof(REC, path), -1},
    {"artist", CTUI_JSON_REC_STR, offsetof(REC, artist), -1},
    {"size", CTUI_JSON_REC_LLONG, offsetof(REC, size), offsetof(REC, has_size)},
    {"gain", CTUI_JSON_REC_DOUBLE, offsetof(REC, gain),
     offsetof(REC, has_gain)},
    {"on", CTUI_JSON_REC_BOOL, offsetof(REC, on), offsetof(REC, has_on)},
};

/* a meta of every kind, for the cache's table */
static const CTUI_QUERY_FIELD META_FIELDS[] = {
    {"title", CTUI_QUERY_TEXT, 0, 10, 0},
    {"year", CTUI_QUERY_NUMBER, 0, 10, 0},
    {"size2", CTUI_QUERY_SIZE, 0, 10, 0},
    {"length", CTUI_QUERY_DURATION, 0, 10, 0},
    {"taken", CTUI_QUERY_DATE, 0, 10, 0},
    {"cover", CTUI_QUERY_FLAG, 0, 10, 0},
};
static const CTUI_WM_META_OPS META = {
    .fields = META_FIELDS, .nfields = 6, .version = 7};

static int same_str(const char *a, const CTUI_JSON *value) {
  const char *b = ctui_json_str(value, NULL);
  return (!a && !b) || (a && b && !strcmp(a, b));
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static CTUI_JSON_REC *recorder;
  if (!recorder) {
    recorder = ctui_json_rec_new(FIELDS, (int)(sizeof FIELDS / sizeof *FIELDS));
  }

  CTUI_JSON_ARENA array = {0};
  REC record = {0};
  int rc =
      ctui_json_rec_read(recorder, (const char *)data, size, &record, &array);

  if (rc == 0 && !memchr(data, '\0', size)) {
    char *text = malloc(size + 1);
    memcpy(text, data, size);
    text[size] = '\0';
    char err[128];
    CTUI_JSON *json = ctui_json_parse(text, err, sizeof err);
    /* past a double's range json.c refuses, the reader clamps */
    FUZZ_CHECK((json && json->type == CTUI_JSON_OBJECT) ||
                   (!json && strstr(err, "out of range")),
               "the reader took what json.c refuses (%s)", err);
    const CTUI_JSON *path = ctui_json_get(json, "path");
    const CTUI_JSON *artist = ctui_json_get(json, "artist");
    /* json.c keeps a duplicate key's first; ours the last: only compare
     * keys that come once */
    int once = 1;

    for (int i = 0; json && i < json->count; i++) {
      for (int k = i + 1; k < json->count; k++) {
        once &= strcmp(json->keys[i], json->keys[k]) != 0;
      }
    }

    if (once && path && path->type == CTUI_JSON_STRING) {
      FUZZ_CHECK(same_str(record.path, path), "path differs");
    }

    if (once && artist && artist->type == CTUI_JSON_STRING) {
      FUZZ_CHECK(same_str(record.artist, artist), "artist differs");
    }

    const CTUI_JSON *size_json = ctui_json_get(json, "size");
    if (once && size_json && size_json->type == CTUI_JSON_NUMBER &&
        size_json->number > -1e15 && size_json->number < 1e15 &&
        size_json->number == (double)(long long)size_json->number) {
      FUZZ_CHECK(record.has_size && record.size == (long long)size_json->number,
                 "size %lld vs %f", record.size, size_json->number);
    }

    ctui_json_free(json);
    free(text);
  }

  if (rc == 0 && record.path) {
    FUZZ_CHECK(strlen(record.path) <= size, "a string longer than the input");
  }

  ctui_json_arena_free(&array);

  /* as a cache: a header, then the input's lines */
  const char *file = "fuzz-meta.ndjson";
  int fd = open(file, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

  if (fd < 0) {
    return 0;
  }

  static const char HEAD[] =
      "{\"ctui-files-meta\":1,\"version\":7,\"fields\":6}\n";
  if (write(fd, HEAD, sizeof HEAD - 1) < 0 || write(fd, data, size) < 0) {
    close(fd);
    return 0;
  }

  close(fd);
  CTUI_WM_FILES_CACHE *cache = ctui_wm_files_cache_open(&META, file);

  if (cache) {
    static const char *const PATHS[] = {"/x", "/a/b.flac", "", "/"};
    struct stat file_info = {0};

    for (size_t i = 0; i < sizeof PATHS / sizeof *PATHS; i++) {
      for (long long seconds = 0; seconds < 3; seconds++) {
        file_info.st_size = seconds;
        const CTUI_WM_META_REC *meta_rec;

        if (ctui_wm_files_cache_get(cache, PATHS[i], &file_info, &meta_rec) &&
            meta_rec) {
          for (int field_at = 0; field_at < 6; field_at++) {
            if (META_FIELDS[field_at].kind == CTUI_QUERY_TEXT &&
                meta_rec->v[field_at].has) {
              FUZZ_CHECK(meta_rec->v[field_at].s != NULL,
                         "a text field with no string");
            }
          }
        }
      }
    }

    /* never compacted here: closed with its counts as they are */
    ctui_wm_files_cache_close(cache);
  }

  return 0;
}
