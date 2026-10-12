/* ctui-files: the search form's rows as query text (formquery.h) */
#include "formquery.h"

#include "json/buf.h"

#include <stdlib.h>
#include <string.h>

static const char *const TYPES[] = {
    "Any",  "Audio",    "Image",   "Video",  "Text",
    "Code", "Document", "Archive", "Folder", "Font",
};
static const char *const TYPE_TERMS[] = {
    "",           "type:audio",
    "type:image", "type:video",
    "type:text",  "type:code",
    "type:doc",   "type:archive",
    "is:dir",     "ext:ttf,otf,ttc,woff,woff2",
};
/* a type's own fields, the likeliest first */
static const char *const KIND_FIELDS[][6] = {
    {NULL},
    {"artist", "album", "title", "genre", "year", "length"},
    {"camera", "lens", "taken", "width", "height"},
    {"title", "length", "vcodec", "height"},
    {"title", "author", "tag"},
    {NULL},
    {"title", "author", "pages", "tag"},
    {NULL},
    {NULL},
    {"family", "style", "weight"},
};
/* and the rest ("More fields") */
static const char *const MORE_FIELDS[][12] = {
    {NULL},
    {"albumartist", "composer", "date", "track", "disc", "codec", "bitrate",
     "samplerate", "channels", "bits", "cover"},
    {"iso", "taken-age"},
    {"width", "fps", "codec", "bitrate", "year"},
    {"date", "fm"},
    {NULL},
    {"date", "year"},
    {NULL},
    {NULL},
    {"glyphs", "variable"},
};

static const char *const SIZES[] = {
    "Any",       "Empty",      "Under 100 KB", "Under 1 MB",
    "Over 1 MB", "Over 10 MB", "Over 100 MB",  "Over 1 GB",
};
static const char *const SIZE_TERMS[] = {
    "",        "is:empty", "size<100K", "size<1M",
    "size>1M", "size>10M", "size>100M", "size>1G",
};

static const char *const MODIFIED[] = {
    "Any time",   "Today",     "This week",
    "This month", "This year", "Over a year ago",
};
static const char *const MODIFIED_TERMS[] = {
    "", "age<1d", "age<7d", "age<1mo", "age<1y", "age>1y",
};

#define COUNT(a) ((int)(sizeof(a) / sizeof *(a)))

const char *const *ctui_wm_files_form_options(int which, int *n) {
  switch (which) {
  case CTUI_WM_FILES_FORM_TYPE:
    *n = COUNT(TYPES);
    return TYPES;
  case CTUI_WM_FILES_FORM_SIZE:
    *n = COUNT(SIZES);
    return SIZES;
  default:
    *n = COUNT(MODIFIED);
    return MODIFIED;
  }
}

/* schema's field called name, or NULL */
static const CTUI_QUERY_FIELD *field_of(const CTUI_QUERY_SCHEMA *schema,
                                        const char *name) {
  for (int i = 0; schema && i < schema->nfields; i++) {
    if (!strcmp(schema->fields[i].name, name)) {
      return &schema->fields[i];
    }
  }
  return NULL;
}

/* list's names (len at most) that schema has into out from n: the new
 * count */
static int pick(const char *const *list, int len,
                const CTUI_QUERY_SCHEMA *schema, const char **out, int n,
                int max) {
  for (int i = 0; i < len && list[i]; i++) {
    if (n < max && field_of(schema, list[i])) {
      out[n++] = list[i];
    }
  }
  return n;
}

int ctui_wm_files_form_kind_fields(int type, int more,
                                   const CTUI_QUERY_SCHEMA *schema,
                                   const char **out, int max) {
  if (type < 0 || type >= COUNT(KIND_FIELDS)) {
    return 0;
  }
  int n = pick(KIND_FIELDS[type], COUNT(KIND_FIELDS[0]), schema, out, 0, max);
  return more ? pick(MORE_FIELDS[type], COUNT(MORE_FIELDS[0]), schema, out, n,
                     max)
              : n;
}

int ctui_wm_files_form_more_count(int type, const CTUI_QUERY_SCHEMA *schema) {
  const char *names[CTUI_WM_FILES_FORM_KIND_MAX];
  return ctui_wm_files_form_kind_fields(type, 1, schema, names,
                                        CTUI_WM_FILES_FORM_KIND_MAX) -
         ctui_wm_files_form_kind_fields(type, 0, schema, names,
                                        CTUI_WM_FILES_FORM_KIND_MAX);
}

/* s without the blanks around it, as [*start, *start + len) */
static size_t trimmed(const char *s, const char **start) {
  while (*s == ' ' || *s == '\t') {
    s++;
  }
  size_t n = strlen(s);
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
    n--;
  }
  *start = s;
  return n;
}

/* s[0..n) as one value: bare when nothing in it is syntax, else quoted --
 * with ' when it holds a ", its "s dropped when it holds both (the
 * engine has no escapes) */
static void value(CTUI_BUF *b, const char *s, size_t n, int bare_word) {
  int plain = n > 0 && !(bare_word && s[0] == '-');
  int dq = 0, sq = 0;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    dq |= c == '"';
    sq |= c == '\'';
    if (c == ' ' || c == '\t' || c == '(' || c == ')' || c == '"' ||
        c == '\'' || (bare_word && strchr(":<>=,", c))) {
      plain = 0;
    }
  }
  if (plain) {
    ctui_buf_add(b, s, n);
    return;
  }
  char q = dq && !sq ? '\'' : '"';
  ctui_buf_add(b, &q, 1);
  for (size_t i = 0; i < n; i++) {
    if (s[i] != q) {
      ctui_buf_add(b, s + i, 1);
    }
  }
  ctui_buf_add(b, &q, 1);
}

static void sep(CTUI_BUF *b) {
  if (b->len) {
    ctui_buf_add(b, " ", 1);
  }
}

/* "OR" as a word of its own in s: what's typed after the form's terms is
 * then grouped, so the form's terms still hold for all of it */
static int has_or(const char *s, size_t n) {
  for (size_t i = 0; i + 2 <= n; i++) {
    if (s[i] == 'O' && s[i + 1] == 'R' && (i == 0 || s[i - 1] == ' ') &&
        (i + 2 == n || s[i + 2] == ' ')) {
      return 1;
    }
  }
  return 0;
}

int ctui_wm_files_form_query(const CTUI_WM_FILES_FORM *f,
                             const CTUI_QUERY_SCHEMA *schema, char *out,
                             size_t cap) {
  CTUI_BUF b = {0};
  if (f->type > 0 && f->type < COUNT(TYPE_TERMS)) {
    ctui_buf_add(&b, TYPE_TERMS[f->type], strlen(TYPE_TERMS[f->type]));
  }
  for (const char *w = f->name; *w;) {
    w += strspn(w, " \t");
    size_t n = strcspn(w, " \t");
    if (n) {
      sep(&b);
      value(&b, w, n, 1);
    }
    w += n;
  }
  const char *kinds[CTUI_WM_FILES_FORM_KIND_MAX];
  int nk = ctui_wm_files_form_kind_fields(f->type, f->more, schema, kinds,
                                          CTUI_WM_FILES_FORM_KIND_MAX);
  for (int i = 0; i < nk; i++) {
    const char *v;
    size_t n = trimmed(f->kind[i], &v);
    if (!n) {
      continue;
    }
    sep(&b);
    const CTUI_QUERY_FIELD *fd = field_of(schema, kinds[i]);
    if (fd && fd->kind == CTUI_QUERY_FLAG) { /* "yes" or "no" */
      int no = n == 2 && !strncmp(v, "no", 2);
      ctui_buf_add(&b, no ? "-is:" : "is:", no ? 4 : 3);
      ctui_buf_add(&b, kinds[i], strlen(kinds[i]));
      continue;
    }
    ctui_buf_add(&b, kinds[i], strlen(kinds[i]));
    if (strchr("<>=:", v[0])) {
      ctui_buf_add(&b, v, n); /* the operator typed with it */
    } else {
      ctui_buf_add(&b, ":", 1);
      value(&b, v, n, 0);
    }
  }
  if (f->size > 0 && f->size < COUNT(SIZE_TERMS)) {
    sep(&b);
    ctui_buf_add(&b, SIZE_TERMS[f->size], strlen(SIZE_TERMS[f->size]));
  }
  if (f->modified > 0 && f->modified < COUNT(MODIFIED_TERMS)) {
    sep(&b);
    ctui_buf_add(&b, MODIFIED_TERMS[f->modified],
                 strlen(MODIFIED_TERMS[f->modified]));
  }
  const char *also;
  size_t an = trimmed(f->also, &also);
  if (an) {
    int group = b.len && has_or(also, an);
    sep(&b);
    ctui_buf_add(&b, "(", group);
    ctui_buf_add(&b, also, an);
    ctui_buf_add(&b, ")", group);
  }
  ctui_buf_add(&b, "", 0);
  return ctui_buf_move(&b, out, cap) ? 0 : -1;
}
