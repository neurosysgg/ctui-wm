/* ctui-files: field names completed in a query (complete.h) */
#include "complete.h"

#include <string.h>

static int separator(char ch) {
  return ch == ' ' || ch == '\t' || ch == '(' || ch == ')';
}

/* the cursor sits inside a quote: an odd count of either kind before it */
static int quoted(const char *text, size_t cursor) {
  char open = 0;
  for (size_t i = 0; i < cursor; i++) {
    if (open ? text[i] == open : text[i] == '"' || text[i] == '\'') {
      open = open ? 0 : text[i];
    }
  }

  return open != 0;
}

static char lower(char ch) { return ch >= 'A' && ch <= 'Z' ? ch + 32 : ch; }

/* name starts with cur[0..text_len) (0), holds it further in (1), or neither
 * (-1); any case */
static int matches(const char *name, const char *cur, size_t text_len) {
  size_t len = strlen(name);
  for (size_t at = 0; at + text_len <= len; at++) {
    size_t slot = 0;
    while (slot < text_len && lower(cur[slot]) == name[at + slot]) {
      slot++;
    }

    if (slot == text_len) {
      return at ? 1 : 0;
    }
  }

  return -1;
}

int ctui_wm_files_complete(const CTUI_QUERY_SCHEMA *schema, const char *text,
                           size_t cursor,
                           CTUI_WM_FILES_COMPLETION *completion) {
  completion->n = 0;
  completion->flags_only = 0;
  size_t len = strlen(text);

  if (cursor > len || quoted(text, cursor)) {
    return 0;
  }

  size_t word_start = cursor;
  size_t word_end = cursor;

  while (word_start > 0 && !separator(text[word_start - 1])) {
    word_start--;
  }

  while (word_end < len && !separator(text[word_end])) {
    word_end++;
  }

  if (text[word_start] == '-' && word_start < cursor) {
    word_start++; /* a NOT: what follows is the word */
  }

  const char *cur = text + word_start;
  size_t part_len = cursor - word_start;

  if (part_len >= 3 && !strncmp(cur, "is:", 3)) {
    completion->flags_only = 1;
    cur += 3;
    part_len -= 3;
    word_start += 3;
  }

  for (size_t i = 0; i < part_len; i++) {
    if (strchr(":<>=,\"'", cur[i])) {
      return 0; /* it has its operator: a value is being typed */
    }
  }

  if (!part_len && !completion->flags_only) {
    return 0;
  }

  completion->start = word_start;
  completion->end = word_end;

  /* starting with it, then holding it */
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0;
         i < schema->nfields && completion->n < CTUI_WM_FILES_COMPLETE_MAX;
         i++) {
      const CTUI_QUERY_FIELD *field = &schema->fields[i];
      if ((!completion->flags_only || field->kind == CTUI_QUERY_FLAG) &&
          matches(field->name, cur, part_len) == pass) {
        completion->fields[completion->n++] = i;
      }
    }
  }

  return completion->n;
}

int ctui_wm_files_complete_apply(const CTUI_QUERY_SCHEMA *schema,
                                 const CTUI_WM_FILES_COMPLETION *completion,
                                 int i, char *text, size_t cap,
                                 size_t *cursor) {
  if (i < 0 || i >= completion->n) {
    return -1;
  }

  const CTUI_QUERY_FIELD *field = &schema->fields[completion->fields[i]];
  int flag = field->kind == CTUI_QUERY_FLAG;
  const char *pre = flag && !completion->flags_only ? "is:" : "";
  const char *post = field->kind == CTUI_QUERY_TEXT ? ":" : "";
  size_t len = strlen(text);
  int space = flag && (completion->end == len || text[completion->end] != ' ');
  size_t add = strlen(pre) + strlen(field->name) + strlen(post) + (size_t)space;

  if (len - (completion->end - completion->start) + add + 1 > cap) {
    return -1;
  }

  memmove(text + completion->start + add, text + completion->end,
          len - completion->end + 1);
  char *out = text + completion->start;

  memcpy(out, pre, strlen(pre));
  out += strlen(pre);
  memcpy(out, field->name, strlen(field->name));
  out += strlen(field->name);
  memcpy(out, post, strlen(post));
  out += strlen(post);

  if (space) {
    *out++ = ' ';
  }

  *cursor = completion->start + add + (flag && !space ? 1 : 0);
  return 0;
}
