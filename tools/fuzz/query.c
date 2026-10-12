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

static void get(const void *record, int field, CTUI_QUERY_VALUE *v, char *buf,
                size_t cap, void *ud) {
  (void)ud;
  const REC *r = record;
  if (field == 0) {
    v->s = r->name;
  } else if (field == 1) {
    snprintf(buf, cap, "%s", r->text);
    v->s = buf;
  } else {
    v->n = field == 7 ? r->n & 1 : r->n * field;
    v->has = (r->n & 2) == 0;
  }
}

static const CTUI_QUERY_SCHEMA SCHEMA = {FIELDS, NFIELDS, get, NULL};

static void exercise(const CTUI_QUERY *q, const void *recs, size_t stride,
                     int n, int nfields) {
  for (int i = 0; i < n; i++) {
    ctui_query_match(q, (const char *)recs + (size_t)i * stride);
  }
  int *hits = NULL;
  int count = ctui_query_run(q, recs, stride, n, &hits);
  FUZZ_CHECK(count >= 0 && count <= n, "run: %d hits of %d", count, n);
  for (int i = 0; i < count; i++) {
    FUZZ_CHECK(hits[i] >= 0 && hits[i] < n, "run: hit %d is %d", i, hits[i]);
  }
  free(hits);
  int f[64];
  int nf = ctui_query_fields(q, f, 64);
  FUZZ_CHECK(nf >= 0 && nf <= nfields, "fields: %d of %d", nf, nfields);
  for (int i = 0; i < nf; i++) {
    for (int k = 0; k < i; k++) {
      FUZZ_CHECK(f[i] != f[k], "fields: %d twice", f[i]);
    }
  }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  char *part[1 + NREC];
  fuzz_split(data, size, part, 1 + NREC);
  const char *src = part[0];

  char fold[64], again[64];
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
  CTUI_QUERY *q = NULL;
  if (ctui_query_compile(&SCHEMA, src, 1767225600LL, &q, err, sizeof err) ==
      0) {
    exercise(q, recs, sizeof *recs, NREC, NFIELDS);
    ctui_query_free(q);
  } else {
    FUZZ_CHECK(!strncmp(err, "col ", 4), "an error without a column: %s", err);
  }
  if (ctui_wm_files_filter_compile(src, NULL, &q, err, sizeof err) == 0) {
    exercise(q, files, sizeof *files, NREC, CTUI_WM_FILES_F_COUNT);
    ctui_query_free(q);
  }
  fuzz_free(part, 1 + NREC);
  return 0;
}
