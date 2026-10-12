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

static const CTUI_JSON_REC_FIELD F[] = {
    {"path", CTUI_JSON_REC_STR, offsetof(REC, path), -1},
    {"artist", CTUI_JSON_REC_STR, offsetof(REC, artist), -1},
    {"size", CTUI_JSON_REC_LLONG, offsetof(REC, size), offsetof(REC, has_size)},
    {"gain", CTUI_JSON_REC_DOUBLE, offsetof(REC, gain),
     offsetof(REC, has_gain)},
    {"on", CTUI_JSON_REC_BOOL, offsetof(REC, on), offsetof(REC, has_on)},
};

/* a meta of every kind, for the cache's table */
static const CTUI_QUERY_FIELD MF[] = {
    {"title", CTUI_QUERY_TEXT, 0, 10, 0},
    {"year", CTUI_QUERY_NUMBER, 0, 10, 0},
    {"size2", CTUI_QUERY_SIZE, 0, 10, 0},
    {"length", CTUI_QUERY_DURATION, 0, 10, 0},
    {"taken", CTUI_QUERY_DATE, 0, 10, 0},
    {"cover", CTUI_QUERY_FLAG, 0, 10, 0},
};
static const CTUI_WM_META_OPS META = {.fields = MF, .nfields = 6, .version = 7};

static int same_str(const char *a, const CTUI_JSON *v) {
  const char *b = ctui_json_str(v, NULL);
  return (!a && !b) || (a && b && !strcmp(a, b));
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static CTUI_JSON_REC *r;
  if (!r) {
    r = ctui_json_rec_new(F, (int)(sizeof F / sizeof *F));
  }
  CTUI_JSON_ARENA a = {0};
  REC rec = {0};
  int rc = ctui_json_rec_read(r, (const char *)data, size, &rec, &a);
  if (rc == 0 && !memchr(data, '\0', size)) {
    char *text = malloc(size + 1);
    memcpy(text, data, size);
    text[size] = '\0';
    char err[128];
    CTUI_JSON *j = ctui_json_parse(text, err, sizeof err);
    /* past a double's range json.c refuses, the reader clamps */
    FUZZ_CHECK((j && j->type == CTUI_JSON_OBJECT) ||
                   (!j && strstr(err, "out of range")),
               "the reader took what json.c refuses (%s)", err);
    const CTUI_JSON *path = ctui_json_get(j, "path");
    const CTUI_JSON *artist = ctui_json_get(j, "artist");
    /* json.c keeps a duplicate key's first; ours the last: only compare
     * keys that come once */
    int once = 1;
    for (int i = 0; j && i < j->count; i++) {
      for (int k = i + 1; k < j->count; k++) {
        once &= strcmp(j->keys[i], j->keys[k]) != 0;
      }
    }
    if (once && path && path->type == CTUI_JSON_STRING) {
      FUZZ_CHECK(same_str(rec.path, path), "path differs");
    }
    if (once && artist && artist->type == CTUI_JSON_STRING) {
      FUZZ_CHECK(same_str(rec.artist, artist), "artist differs");
    }
    const CTUI_JSON *sz = ctui_json_get(j, "size");
    if (once && sz && sz->type == CTUI_JSON_NUMBER && sz->number > -1e15 &&
        sz->number < 1e15 && sz->number == (double)(long long)sz->number) {
      FUZZ_CHECK(rec.has_size && rec.size == (long long)sz->number,
                 "size %lld vs %f", rec.size, sz->number);
    }
    ctui_json_free(j);
    free(text);
  }
  if (rc == 0 && rec.path) {
    FUZZ_CHECK(strlen(rec.path) <= size, "a string longer than the input");
  }
  ctui_json_arena_free(&a);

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
  CTUI_WM_FILES_CACHE *c = ctui_wm_files_cache_open(&META, file);
  if (c) {
    static const char *const PATHS[] = {"/x", "/a/b.flac", "", "/"};
    struct stat st = {0};
    for (size_t i = 0; i < sizeof PATHS / sizeof *PATHS; i++) {
      for (long long s = 0; s < 3; s++) {
        st.st_size = s;
        const CTUI_WM_META_REC *m;
        if (ctui_wm_files_cache_get(c, PATHS[i], &st, &m) && m) {
          for (int f = 0; f < 6; f++) {
            if (MF[f].kind == CTUI_QUERY_TEXT && m->v[f].has) {
              FUZZ_CHECK(m->v[f].s != NULL, "a text field with no string");
            }
          }
        }
      }
    }
    /* never compacted here: closed with its counts as they are */
    ctui_wm_files_cache_close(c);
  }
  return 0;
}
