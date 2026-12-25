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

#define COUNT(array) ((int)(sizeof(array) / sizeof *(array)))

const char *const *ctui_wm_files_form_options(int which, int *count) {
  switch (which) {
  case CTUI_WM_FILES_FORM_TYPE:
    *count = COUNT(TYPES);
    return TYPES;
  case CTUI_WM_FILES_FORM_SIZE:
    *count = COUNT(SIZES);
    return SIZES;
  default:
    *count = COUNT(MODIFIED);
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

/* list's names (len at most) that schema has into out from `count`: the new
 * count */
static int pick(const char *const *list, int list_count,
                const CTUI_QUERY_SCHEMA *schema, const char **out, int count,
                int max) {
  for (int i = 0; i < list_count && list[i]; i++) {
    if (count < max && field_of(schema, list[i])) {
      out[count++] = list[i];
    }
  }

  return count;
}

int ctui_wm_files_form_kind_fields(int type, int more,
                                   const CTUI_QUERY_SCHEMA *schema,
                                   const char **out, int max) {
  if (type < 0 || type >= COUNT(KIND_FIELDS)) {
    return 0;
  }

  int count =
      pick(KIND_FIELDS[type], COUNT(KIND_FIELDS[0]), schema, out, 0, max);
  return more ? pick(MORE_FIELDS[type], COUNT(MORE_FIELDS[0]), schema, out,
                     count, max)
              : count;
}

int ctui_wm_files_form_more_count(int type, const CTUI_QUERY_SCHEMA *schema) {
  const char *names[CTUI_WM_FILES_FORM_KIND_MAX];
  return ctui_wm_files_form_kind_fields(type, 1, schema, names,
                                        CTUI_WM_FILES_FORM_KIND_MAX) -
         ctui_wm_files_form_kind_fields(type, 0, schema, names,
                                        CTUI_WM_FILES_FORM_KIND_MAX);
}

/* `text` without the blanks around it, as [*start, *start + len) */
static size_t trimmed(const char *text, const char **start) {
  while (*text == ' ' || *text == '\t') {
    text++;
  }

  size_t len = strlen(text);
  while (len && (text[len - 1] == ' ' || text[len - 1] == '\t')) {
    len--;
  }

  *start = text;
  return len;
}

/* text[0..len) as one value: bare when nothing in it is syntax, else quoted --
 * with ' when it holds a ", its "s dropped when it holds both (the
 * engine has no escapes) */
static void value(CTUI_BUF *buf, const char *text, size_t len, int bare_word) {
  int plain = len > 0 && !(bare_word && text[0] == '-');
  int has_double = 0;
  int has_single = 0;

  for (size_t i = 0; i < len; i++) {
    char ch = text[i];
    has_double |= ch == '"';
    has_single |= ch == '\'';

    if (ch == ' ' || ch == '\t' || ch == '(' || ch == ')' || ch == '"' ||
        ch == '\'' || (bare_word && strchr(":<>=,", ch))) {
      plain = 0;
    }
  }

  if (plain) {
    ctui_buf_add(buf, text, len);
    return;
  }

  char quote = has_double && !has_single ? '\'' : '"';
  ctui_buf_add(buf, &quote, 1);

  for (size_t i = 0; i < len; i++) {
    if (text[i] != quote) {
      ctui_buf_add(buf, text + i, 1);
    }
  }

  ctui_buf_add(buf, &quote, 1);
}

static void sep(CTUI_BUF *buf) {
  if (buf->len) {
    ctui_buf_add(buf, " ", 1);
  }
}

/* "OR" as a word of its own in `text`: what's typed after the form's terms is
 * then grouped, so the form's terms still hold for all of it */
static int has_or(const char *text, size_t len) {
  for (size_t i = 0; i + 2 <= len; i++) {
    if (text[i] == 'O' && text[i + 1] == 'R' &&
        (i == 0 || text[i - 1] == ' ') &&
        (i + 2 == len || text[i + 2] == ' ')) {
      return 1;
    }
  }

  return 0;
}

int ctui_wm_files_form_query(const CTUI_WM_FILES_FORM *form,
                             const CTUI_QUERY_SCHEMA *schema, char *out,
                             size_t cap) {
  CTUI_BUF buf = {0};
  if (form->type > 0 && form->type < COUNT(TYPE_TERMS)) {
    ctui_buf_add(&buf, TYPE_TERMS[form->type], strlen(TYPE_TERMS[form->type]));
  }

  for (const char *w = form->name; *w;) {
    w += strspn(w, " \t");
    size_t text_len = strcspn(w, " \t");

    if (text_len) {
      sep(&buf);
      value(&buf, w, text_len, 1);
    }

    w += text_len;
  }

  const char *kinds[CTUI_WM_FILES_FORM_KIND_MAX];
  int field_count = ctui_wm_files_form_kind_fields(
      form->type, form->more, schema, kinds, CTUI_WM_FILES_FORM_KIND_MAX);

  for (int i = 0; i < field_count; i++) {
    const char *val;
    size_t val_len = trimmed(form->kind[i], &val);

    if (!val_len) {
      continue;
    }

    sep(&buf);
    const CTUI_QUERY_FIELD *fd = field_of(schema, kinds[i]);

    if (fd && fd->kind == CTUI_QUERY_FLAG) {
      /* "yes" or "no" */
      int is_no = val_len == 2 && !strncmp(val, "no", 2);
      ctui_buf_add(&buf, is_no ? "-is:" : "is:", is_no ? 4 : 3);
      ctui_buf_add(&buf, kinds[i], strlen(kinds[i]));
      continue;
    }

    ctui_buf_add(&buf, kinds[i], strlen(kinds[i]));
    if (strchr("<>=:", val[0])) {
      ctui_buf_add(&buf, val, val_len); /* the operator typed with it */
    }

    else {
      ctui_buf_add(&buf, ":", 1);
      value(&buf, val, val_len, 0);
    }
  }

  if (form->size > 0 && form->size < COUNT(SIZE_TERMS)) {
    sep(&buf);
    ctui_buf_add(&buf, SIZE_TERMS[form->size], strlen(SIZE_TERMS[form->size]));
  }

  if (form->modified > 0 && form->modified < COUNT(MODIFIED_TERMS)) {
    sep(&buf);
    ctui_buf_add(&buf, MODIFIED_TERMS[form->modified],
                 strlen(MODIFIED_TERMS[form->modified]));
  }

  const char *also;
  size_t arg_len = trimmed(form->also, &also);

  if (arg_len) {
    int group = buf.len && has_or(also, arg_len);
    sep(&buf);
    ctui_buf_add(&buf, "(", group);
    ctui_buf_add(&buf, also, arg_len);
    ctui_buf_add(&buf, ")", group);
  }

  ctui_buf_add(&buf, "", 0);
  return ctui_buf_move(&buf, out, cap) ? 0 : -1;
}
