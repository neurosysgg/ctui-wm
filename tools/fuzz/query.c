/* ctui's query engine (query/query.h): ctui-files' filter fields over
 * names, and a schema of every kind over values made from the input.
 * Whatever compiles matches, runs and sorts without a fault; the fields
 * it reads are each a field once; folding is idempotent and stays in its
 * buffer. Parts: the query, then up to 8 records' values (fields split at
 * '\t': a name, a text, a number). */
#include "fuzz.h"

#include "files/fields.h"
#include "query/query.h"

#define NREC 8

typedef struct {
  char *name, *text;
  long long n;
} REC;

static const CTUI_QUERY_FIELD FIELDS[] = {
    {"name", CTUI_QUERY_TEXT, CTUI_QUERY_BARE, 0, 0},
    {"text", CTUI_QUERY_TEXT, CTUI_QUERY_BARE | CTUI_QUERY_EXACT, 3, 0},
    {"num", CTUI_QUERY_NUMBER, 0, 1, 0},
    {"size", CTUI_QUERY_SIZE, 0, 1, 0},
    {"length", CTUI_QUERY_DURATION, 0, 2, 0},
    {"date", CTUI_QUERY_DATE, 0, 1, 0},
    {"age", CTUI_QUERY_AGE, 0, 1, 5},
    {"flag", CTUI_QUERY_FLAG, 0, 0, 0},
};
#define NFIELDS (int)(sizeof FIELDS / sizeof *FIELDS)

static void get(const void *record, int field, CTUI_QUERY_VALUE *value,
                char *buf, size_t cap, void *ctx) {
  (void)ctx;
  const REC *record_at = record;

  if (field == 0) {
    value->s = record_at->name;
  }

  else if (field == 1) {
    snprintf(buf, cap, "%s", record_at->text);
    value->s = buf;
  }

  else {
    value->n = field == 7 ? record_at->n & 1 : record_at->n * field;
    value->has = (record_at->n & 2) == 0;
  }
}

static const CTUI_QUERY_SCHEMA SCHEMA = {FIELDS, NFIELDS, get, NULL};

static void exercise(const CTUI_QUERY *query, const void *recs, size_t stride,
                     int total, int nfields) {
  for (int i = 0; i < total; i++) {
    ctui_query_match(query, (const char *)recs + (size_t)i * stride);
  }

  int *hits = NULL;
  int count = ctui_query_run(query, recs, stride, total, &hits);

  FUZZ_CHECK(count >= 0 && count <= total, "run: %d hits of %d", count, total);
  for (int i = 0; i < count; i++) {
    FUZZ_CHECK(hits[i] >= 0 && hits[i] < total, "run: hit %d is %d", i,
               hits[i]);
  }

  free(hits);
  int field_ids[64];
  int field_count = ctui_query_fields(query, field_ids, 64);

  FUZZ_CHECK(field_count >= 0 && field_count <= nfields, "fields: %d of %d",
             field_count, nfields);
  for (int i = 0; i < field_count; i++) {
    for (int k = 0; k < i; k++) {
      FUZZ_CHECK(field_ids[i] != field_ids[k], "fields: %d twice",
                 field_ids[i]);
    }
  }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  char *part[1 + NREC];
  fuzz_split(data, size, part, 1 + NREC);
  const char *src = part[0];

  char fold[64];
  char again[64];
  size_t len = ctui_query_fold(src, fold, sizeof fold);

  FUZZ_CHECK(len < sizeof fold && fold[len] == '\0', "fold: %zu", len);
  ctui_query_fold(fold, again, sizeof again);
  FUZZ_CHECK(!strcmp(fold, again), "fold isn't idempotent: %s -> %s", fold,
             again);

  REC recs[NREC];
  CTUI_WM_FILE files[NREC];

  for (int i = 0; i < NREC; i++) {
    char *tab = strchr(part[1 + i], '\t');
    char *tab2 = tab ? strchr(tab + 1, '\t') : NULL;

    if (tab) {
      *tab = '\0';
    }

    if (tab2) {
      *tab2 = '\0';
    }

    recs[i] = (REC){part[1 + i], tab ? tab + 1 : "",
                    tab2 ? strtoll(tab2 + 1, NULL, 10) : i * 1000LL};
    files[i] = (CTUI_WM_FILE){.name = part[1 + i],
                              .is_dir = i == 1,
                              .is_link = i == 2,
                              .broken = i == 3,
                              .exec = i == 4,
                              .size = recs[i].n,
                              .mtime = (time_t)(recs[i].n * 1000)};
  }

  char err[CTUI_QUERY_ERR_MAX];
  CTUI_QUERY *query = NULL;

  if (ctui_query_compile(&SCHEMA, src, 1767225600LL, &query, err, sizeof err) ==
      0) {
    exercise(query, recs, sizeof *recs, NREC, NFIELDS);
    ctui_query_free(query);
  }

  else {
    FUZZ_CHECK(!strncmp(err, "col ", 4), "an error without a column: %s", err);
  }

  if (ctui_wm_files_filter_compile(src, NULL, &query, err, sizeof err) == 0) {
    exercise(query, files, sizeof *files, NREC, CTUI_WM_FILES_F_COUNT);
    ctui_query_free(query);
  }

  fuzz_free(part, 1 + NREC);
  return 0;
}
