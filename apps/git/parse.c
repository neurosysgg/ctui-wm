/* ctui-git's readings of git's output: see parse.h */
#define _GNU_SOURCE

#include "parse.h"

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#define US '\x1f'
#define RS '\x1e'

/* splits `text` at each US into at most max fields: the count */
static int fields(char *text, char **out_fields, int max) {
  int count = 0;
  out_fields[count++] = text;

  for (char *cur = text; *cur && count < max; cur++) {
    if (*cur == US) {
      *cur = '\0';
      out_fields[count++] = cur + 1;
    }
  }

  return count;
}

size_t ctui_wm_git_log_parse(const char *buf, size_t len,
                             CTUI_WM_GIT_COMMIT *commit) {
  *commit = (CTUI_WM_GIT_COMMIT){0};
  size_t skip = 0;

  while (skip < len && buf[skip] == '\n') {
    skip++;
  }

  const char *results = memchr(buf + skip, RS, len - skip);
  if (!results) {
    return 0;
  }

  size_t size = results - (buf + skip);
  size_t used = results - buf + 1;
  char *bytes = malloc(size + 1);

  if (!bytes) {
    return used;
  }

  memcpy(bytes, buf + skip, size);
  bytes[size] = '\0';
  char *log_fields[6];

  if (fields(bytes, log_fields, 6) < 6 || !log_fields[0][0]) {
    free(bytes);
    return used;
  }

  commit->rec = bytes;
  commit->hash = log_fields[0];
  commit->author = log_fields[2];
  commit->time = strtoll(log_fields[3], NULL, 10);
  commit->refs = log_fields[4];
  commit->subject = log_fields[5];

  for (char *cur = log_fields[1]; *cur && commit->parent_count < 8;) {
    commit->parents[commit->parent_count++] = cur;
    char *space = strchr(cur, ' ');

    if (!space) {
      break;
    }

    *space = '\0';
    cur = space + 1;
  }

  return used;
}

void ctui_wm_git_commit_free(CTUI_WM_GIT_COMMIT *commit) {
  free(commit->rec);
  *commit = (CTUI_WM_GIT_COMMIT){0};
}

static int prefixed(const char *text, size_t len, const char *pre,
                    size_t *prefix_len) {
  *prefix_len = strlen(pre);
  return len >= *prefix_len && !strncmp(text, pre, *prefix_len);
}

int ctui_wm_git_ref_next(const char **str_at, char *name, size_t cap) {
  for (;;) {
    const char *text = *str_at;
    while (*text == ',' || *text == ' ') {
      text++;
    }

    if (!*text) {
      *str_at = text;
      return 0;
    }

    const char *end = strstr(text, ", ");
    size_t len = end ? (size_t)(end - text) : strlen(text);
    *str_at = text + len;
    int kind = CTUI_WM_GIT_REF_OTHER;
    size_t prefix_len;

    if (prefixed(text, len, "HEAD -> ", &prefix_len)) {
      kind = CTUI_WM_GIT_REF_CURRENT;
      text += prefix_len;
      len -= prefix_len;
    }

    else if (len == 4 && !strncmp(text, "HEAD", 4)) {
      snprintf(name, cap, "HEAD");
      return CTUI_WM_GIT_REF_HEAD;
    }

    else if (prefixed(text, len, "tag: ", &prefix_len)) {
      kind = CTUI_WM_GIT_REF_TAG;
      text += prefix_len;
      len -= prefix_len;
    }

    if (prefixed(text, len, "refs/heads/", &prefix_len)) {
      kind = kind == CTUI_WM_GIT_REF_OTHER ? CTUI_WM_GIT_REF_BRANCH : kind;
    }

    else if (prefixed(text, len, "refs/tags/", &prefix_len)) {
      kind = CTUI_WM_GIT_REF_TAG;
    }

    else if (prefixed(text, len, "refs/remotes/", &prefix_len)) {
      kind = CTUI_WM_GIT_REF_REMOTE;
      if (len >= 5 && !strncmp(text + len - 5, "/HEAD", 5)) {
        continue; /* origin/HEAD: the remote's default, noise here */
      }
    }

    else if (prefixed(text, len, "refs/", &prefix_len)) {
      /* refs/stash and the like: named without refs/ */
    }

    else {
      prefix_len = 0;
    }

    snprintf(name, cap, "%.*s", (int)(len - prefix_len), text + prefix_len);
    return kind;
  }
}

void ctui_wm_git_status_sum(const char *buf, size_t len,
                            CTUI_WM_GIT_SUMMARY *summary) {
  *summary = (CTUI_WM_GIT_SUMMARY){0};
  const char *cur = buf;
  const char *end = buf + len;

  while (cur < end) {
    const char *z = memchr(cur, '\0', end - cur);
    size_t size = z ? (size_t)(z - cur) : (size_t)(end - cur);
    const char *next = cur + size + 1;

    if (size > 14 && !strncmp(cur, "# branch.head ", 14)) {
      snprintf(summary->branch, sizeof summary->branch, "%.*s",
               (int)(size - 14), cur + 14);
    }

    else if (size > 18 && !strncmp(cur, "# branch.upstream ", 18)) {
      summary->upstream = 1;
    }

    else if (size > 12 && !strncmp(cur, "# branch.ab ", 12)) {
      sscanf(cur + 12, "+%d -%d", &summary->ahead, &summary->behind);
    }

    else if (size > 4 && (cur[0] == '1' || cur[0] == '2') && cur[1] == ' ') {
      summary->staged += cur[2] != '.';
      summary->unstaged += cur[3] != '.';

      if (cur[0] == '2' && next < end) {
        const char *nul_at = memchr(next, '\0', end - next);
        next = nul_at ? nul_at + 1 : end; /* a rename's original path */
      }
    }

    else if (size > 2 && cur[0] == 'u' && cur[1] == ' ') {
      summary->conflicts++;
    }

    else if (size > 2 && cur[0] == '?' && cur[1] == ' ') {
      summary->untracked++;
    }

    cur = next;
  }
}

/* `cur` (`len` bytes) past its first `field_count` space-separated fields:
 * the rest */
static const char *past_fields(const char *cur, size_t len, int field_count) {
  const char *end = cur + len;
  while (field_count-- > 0) {
    const char *space = memchr(cur, ' ', end - cur);
    if (!space) {
      return NULL;
    }

    cur = space + 1;
  }

  return cur;
}

static char *dup_n(const char *cur, size_t len) {
  char *text = malloc(len + 1);
  if (text) {
    memcpy(text, cur, len);
    text[len] = '\0';
  }

  return text;
}

int ctui_wm_git_status_parse(const char *buf, size_t len,
                             CTUI_WM_GIT_SUMMARY *summary,
                             CTUI_WM_GIT_ENTRY **out) {
  ctui_wm_git_status_sum(buf, len, summary);
  *out = NULL;
  int count = 0;
  int cap = 0;
  const char *cur = buf;
  const char *end = buf + len;

  while (cur < end) {
    const char *z = memchr(cur, '\0', end - cur);
    size_t size = z ? (size_t)(z - cur) : (size_t)(end - cur);
    const char *next = cur + size + 1;
    CTUI_WM_GIT_ENTRY entry = {0};
    const char *path = NULL;

    if (size > 4 && (cur[0] == '1' || cur[0] == '2') && cur[1] == ' ') {
      /* 1 XY sub mH mI mW hH hI path; 2 ... Xscore path, NUL, orig */
      entry.kind =
          cur[0] == '1' ? CTUI_WM_GIT_ST_CHANGED : CTUI_WM_GIT_ST_RENAMED;
      entry.x = cur[2];
      entry.y = cur[3];
      path = past_fields(cur, size, cur[0] == '1' ? 8 : 9);

      if (cur[0] == '2' && next < end) {
        const char *nul_at = memchr(next, '\0', end - next);
        size_t on = nul_at ? (size_t)(nul_at - next) : (size_t)(end - next);

        entry.orig = dup_n(next, on);
        next += on + 1;
      }
    }

    else if (size > 4 && cur[0] == 'u' && cur[1] == ' ') {
      entry.kind =
          CTUI_WM_GIT_ST_CONFLICT; /* u XY sub m1 m2 m3 mW h1 h2 h3 path */
      entry.x = cur[2];
      entry.y = cur[3];
      path = past_fields(cur, size, 10);
    }

    else if (size > 2 && cur[0] == '?' && cur[1] == ' ') {
      entry.kind = CTUI_WM_GIT_ST_UNTRACKED;
      entry.x = entry.y = '?';
      path = cur + 2;
    }

    if (path && path < cur + size) {
      entry.path = dup_n(path, cur + size - path);
      if (count == cap) {
        int col_count = cap ? cap * 2 : 64;
        CTUI_WM_GIT_ENTRY *grown = realloc(*out, col_count * sizeof *grown);

        if (!grown) {
          free(entry.path);
          free(entry.orig);
          break;
        }

        *out = grown;
        cap = col_count;
      }

      (*out)[count++] = entry;
    }

    else {
      free(entry.orig);
    }

    cur = next;
  }

  return count;
}

void ctui_wm_git_entries_free(CTUI_WM_GIT_ENTRY *entry, int count) {
  for (int i = 0; i < count; i++) {
    free(entry[i].path);
    free(entry[i].orig);
  }

  free(entry);
}

int ctui_wm_git_refs_parse(const char *buf, size_t len, int stash,
                           CTUI_WM_GIT_REF **refs, int *count) {
  static const char *const pre[] = {"refs/heads/", "refs/remotes/",
                                    "refs/tags/"};
  const char *cur = buf;
  const char *end = buf + len;

  while (cur < end) {
    while (cur < end && *cur == '\n') {
      cur++;
    }

    const char *results = memchr(cur, RS, end - cur);
    if (!results) {
      break;
    }

    char *rec = dup_n(cur, results - cur);
    cur = results + 1;

    if (!rec) {
      break;
    }

    char *ref_fields[8];
    int total = fields(rec, ref_fields, 8);
    CTUI_WM_GIT_REF ref = {.rec = rec, .kind = -1};

    if (stash && total == 4) {
      /* stash@{0}, its commit, its time, its message */
      ref = (CTUI_WM_GIT_REF){.rec = rec,
                              .kind = CTUI_WM_GIT_R_STASH,
                              .full = ref_fields[0],
                              .name = ref_fields[0],
                              .hash = ref_fields[1],
                              .upstream = "",
                              .track = "",
                              .subject = ref_fields[3],
                              .time = strtoll(ref_fields[2], NULL, 10)};
    }

    else if (!stash && total == 8 && !ref_fields[6][0]) {
      for (int k = 0; k < 3; k++) {
        size_t text_len = strlen(pre[k]);
        if (!strncmp(ref_fields[0], pre[k], text_len) &&
            ref_fields[0][text_len]) {
          ref.kind = k;
          ref.name = ref_fields[0] + text_len;
        }
      }

      ref.full = ref_fields[0];
      ref.hash = ref_fields[1];
      ref.head = ref_fields[2][0] == '*';
      ref.upstream = ref_fields[3];
      ref.track = ref_fields[4];
      ref.time = strtoll(ref_fields[5], NULL, 10);
      ref.subject = ref_fields[7];
    }

    if (ref.kind < 0) {
      free(rec); /* a symbolic ref, or a line that isn't one */
      continue;
    }

    CTUI_WM_GIT_REF *grown = realloc(*refs, (*count + 1) * sizeof *grown);
    if (!grown) {
      free(rec);
      break;
    }

    *refs = grown;
    (*refs)[(*count)++] = ref;
  }

  return *count;
}

void ctui_wm_git_refs_free(CTUI_WM_GIT_REF *refs, int count) {
  for (int i = 0; i < count; i++) {
    free(refs[i].rec);
  }

  free(refs);
}

/* --- a commit's view --- */

static void line_add(CTUI_WM_GIT_VIEW *view, size_t start, int len, int kind) {
  if (view->line_count == view->line_cap) {
    int cap = view->line_cap ? view->line_cap * 2 : 256;
    CTUI_WM_GIT_LINE *line = realloc(view->lines, cap * sizeof *line);

    if (!line) {
      return;
    }

    view->lines = line;
    view->line_cap = cap;
  }

  view->lines[view->line_count++] = (CTUI_WM_GIT_LINE){
      .start = start, .len = len, .kind = kind, .hl_from = -1, .hl_to = -1};
}

static void text_line(CTUI_WM_GIT_VIEW *view, int kind, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
static void text_line(CTUI_WM_GIT_VIEW *view, int kind, const char *fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  int written = vsnprintf(buf, sizeof buf, fmt, ap);

  va_end(ap);
  written = written < 0                  ? 0
            : written >= (int)sizeof buf ? (int)sizeof buf - 1
                                         : written;
  size_t at = view->text.len;

  ctui_buf_add(&view->text, buf, written);
  ctui_buf_add(&view->text, "\n", 1);
  line_add(view, at, written, kind);
}

static void when(long long at_time, char *out, size_t cap) {
  time_t when = (time_t)at_time;
  struct tm tm;

  if (!localtime_r(&when, &tm) || !strftime(out, cap, "%Y-%m-%d %H:%M", &tm)) {
    snprintf(out, cap, "?");
  }
}

/* the path in "diff --git a/P b/P" when both halves are the same */
static void git_line_path(const char *text, int len, char *out, size_t cap) {
  text += 11; /* "diff --git " */
  len -= 11;
  int path_len = (len - 5) / 2;

  if (path_len > 0 && len == 2 * path_len + 5 && !strncmp(text, "a/", 2) &&
      !strncmp(text + 2 + path_len, " b/", 3) &&
      !strncmp(text + 2, text + 5 + path_len, path_len)) {
    snprintf(out, cap, "%.*s", path_len, text + 2);
  }

  else {
    snprintf(out, cap, "%.*s", len, text);
  }
}

static int starts(const char *text, int len, const char *pre) {
  int text_len = (int)strlen(pre);
  return len >= text_len && !strncmp(text, pre, text_len);
}

/* the patch's lines, kinds and files; offsets relative to patch */
static void patch_scan(CTUI_WM_GIT_VIEW *view, const char *patch, size_t len,
                       size_t base) {
  int in_hunk = 0;
  CTUI_WM_GIT_FILE *file = NULL;

  for (size_t at = 0; at < len;) {
    const char *text = patch + at;
    const char *newline = memchr(text, '\n', len - at);
    int count = newline ? (int)(newline - text) : (int)(len - at);
    int kind = CTUI_WM_GIT_L_FILE;

    if (starts(text, count, "diff --git ")) {
      in_hunk = 0;
      CTUI_WM_GIT_FILE *grown =
          realloc(view->files, (view->file_count + 1) * sizeof *grown);

      if (grown) {
        view->files = grown;
        file = &view->files[view->file_count++];
        *file = (CTUI_WM_GIT_FILE){.status = 'M', .line = view->line_count};
        git_line_path(text, count, file->path, sizeof file->path);
      }
    }

    else if (starts(text, count, "@@")) {
      in_hunk = 1;
      kind = CTUI_WM_GIT_L_HUNK;
    }

    else if (in_hunk && count > 0 && text[0] == '+') {
      kind = CTUI_WM_GIT_L_ADD;
      if (file) {
        file->adds++;
      }
    }

    else if (in_hunk && count > 0 && text[0] == '-') {
      kind = CTUI_WM_GIT_L_DEL;
      if (file) {
        file->dels++;
      }
    }

    else if (in_hunk && count > 0 && text[0] == '\\') {
      kind = CTUI_WM_GIT_L_NOTE;
    }

    else if (in_hunk) {
      kind = CTUI_WM_GIT_L_CTX;
    }

    else if (file && starts(text, count, "new file mode")) {
      file->status = 'A';
    }

    else if (file && starts(text, count, "deleted file mode")) {
      file->status = 'D';
    }

    else if (file && starts(text, count, "rename to ")) {
      file->status = 'R';
      snprintf(file->path, sizeof file->path, "%.*s", count - 10, text + 10);
    }

    else if (file && starts(text, count, "+++ b/")) {
      snprintf(file->path, sizeof file->path, "%.*s", count - 6, text + 6);
    }

    else if (file && (starts(text, count, "Binary files ") ||
                      starts(text, count, "GIT binary patch"))) {
      kind = CTUI_WM_GIT_L_NOTE;
      file->status = file->status == 'M' ? 'B' : file->status;
    }

    line_add(view, base + at, count, kind);
    at += count + (newline ? 1 : 0);
  }
}

/* the changed middle of a -/+ pair (common prefix and suffix left out) */
static void pair(CTUI_WM_GIT_VIEW *view, CTUI_WM_GIT_LINE *line,
                 CTUI_WM_GIT_LINE *git_line) {
  const char *del_text = view->text.s + line->start + 1;
  const char *add_text = view->text.s + git_line->start + 1;
  int del_len = line->len - 1;
  int add_len = git_line->len - 1;
  int pre = 0;

  while (pre < del_len && pre < add_len && del_text[pre] == add_text[pre]) {
    pre++;
  }

  while (pre > 0 && (del_text[pre] & 0xc0) == 0x80) {
    pre--; /* not inside a glyph */
  }

  int suf = 0;
  while (suf < del_len - pre && suf < add_len - pre &&
         del_text[del_len - 1 - suf] == add_text[add_len - 1 - suf]) {
    suf++;
  }

  while (suf > 0 && (del_text[del_len - suf] & 0xc0) == 0x80) {
    suf--;
  }

  if (pre + suf == 0) {
    return; /* nothing in common: the whole line is the change */
  }

  line->hl_from = git_line->hl_from = 1 + pre;
  line->hl_to = 1 + del_len - suf;
  git_line->hl_to = 1 + add_len - suf;
}

static void pairs(CTUI_WM_GIT_VIEW *view) {
  for (int i = 0; i < view->line_count;) {
    if (view->lines[i].kind != CTUI_WM_GIT_L_DEL) {
      i++;
      continue;
    }

    int j = i;
    while (j < view->line_count && view->lines[j].kind == CTUI_WM_GIT_L_DEL) {
      j++;
    }

    int slot = j;
    while (slot < view->line_count &&
           view->lines[slot].kind == CTUI_WM_GIT_L_ADD) {
      slot++;
    }

    if (j - i == slot - j) {
      for (int pair_at = 0; pair_at < j - i; pair_at++) {
        pair(view, &view->lines[i + pair_at], &view->lines[j + pair_at]);
      }
    }

    i = slot > j ? slot : j;
  }
}

int ctui_wm_git_view_build(CTUI_WM_GIT_VIEW *view, const char *buf,
                           size_t len) {
  int cut = view->cut;
  ctui_wm_git_view_free(view);
  view->cut = cut;
  const char *results = memchr(buf, RS, len);

  if (!results) {
    return -1;
  }

  size_t head_len = results - buf;
  char *h = malloc(head_len + 1);

  if (!h) {
    return -1;
  }

  memcpy(h, buf, head_len);
  h[head_len] = '\0';
  char *head_fields[10];

  if (fields(h, head_fields, 10) < 10) {
    free(h);
    return -1;
  }

  snprintf(view->hash, sizeof view->hash, "%s", head_fields[0]);
  char date[32];

  text_line(view, CTUI_WM_GIT_L_TITLE, "commit %s", head_fields[0]);
  if (head_fields[1][0]) {
    text_line(
        view, CTUI_WM_GIT_L_META, "%s %s",
        strchr(head_fields[1], ' ') ? "Merge: " : "Parent:", head_fields[1]);
  }

  when(strtoll(head_fields[4], NULL, 10), date, sizeof date);
  text_line(view, CTUI_WM_GIT_L_META, "Author: %s <%s>  %s", head_fields[2],
            head_fields[3], date);

  if (strcmp(head_fields[2], head_fields[5]) ||
      strcmp(head_fields[3], head_fields[6]) ||
      strcmp(head_fields[4], head_fields[7])) {
    when(strtoll(head_fields[7], NULL, 10), date, sizeof date);
    text_line(view, CTUI_WM_GIT_L_META, "Commit: %s <%s>  %s", head_fields[5],
              head_fields[6], date);
  }

  if (head_fields[8][0]) {
    char refs[512] = "";
    char name[256];
    const char *cur = head_fields[8];
    int kind;

    while ((kind = ctui_wm_git_ref_next(&cur, name, sizeof name))) {
      size_t text_len = strlen(refs);
      snprintf(refs + text_len, sizeof refs - text_len, "%s%s%s",
               text_len ? ", " : "", kind == CTUI_WM_GIT_REF_TAG ? "tag " : "",
               name);
    }

    if (refs[0]) {
      text_line(view, CTUI_WM_GIT_L_META, "Refs:   %s", refs);
    }
  }

  text_line(view, CTUI_WM_GIT_L_TEXT, "%s", "");
  char *msg = head_fields[9];
  size_t match_len = strlen(msg);

  while (match_len &&
         (msg[match_len - 1] == '\n' || msg[match_len - 1] == ' ')) {
    msg[--match_len] = '\0';
  }

  int first = 1;
  for (char *at = msg; at && *at;) {
    char *newline = strchr(at, '\n');
    int count = newline ? (int)(newline - at) : (int)strlen(at);

    text_line(view, first ? CTUI_WM_GIT_L_TITLE : CTUI_WM_GIT_L_TEXT,
              "    %.*s", count, at);
    first = 0;
    at = newline ? newline + 1 : NULL;
  }

  free(h);

  const char *patch = results + 1;
  size_t plen = len - (patch - buf);

  while (plen && *patch == '\n') {
    patch++;
    plen--;
  }

  /* the patch's lines first, into a view of their own: the list of files
   * goes before them */
  CTUI_WM_GIT_VIEW git_view = {0};
  patch_scan(&git_view, patch, plen, 0);
  view->files = git_view.files;
  view->file_count = git_view.file_count;

  if (view->file_count) {
    text_line(view, CTUI_WM_GIT_L_TEXT, "%s", "");
  }

  for (int i = 0; i < view->file_count; i++) {
    CTUI_WM_GIT_FILE *file = &view->files[i];
    if (file->status == 'B') {
      text_line(view, CTUI_WM_GIT_L_STAT, " %c %s  (binary)", file->status,
                file->path);
    }

    else {
      text_line(view, CTUI_WM_GIT_L_STAT, " %c %s  +%d -%d", file->status,
                file->path, file->adds, file->dels);
    }
  }

  if (view->file_count || view->cut) {
    text_line(view, CTUI_WM_GIT_L_TEXT, "%s", "");
  }

  size_t base = view->text.len;
  int line0 = view->line_count;

  ctui_buf_add(&view->text, patch, plen);
  for (int i = 0; i < git_view.line_count; i++) {
    CTUI_WM_GIT_LINE *git_line = &git_view.lines[i];
    line_add(view, base + git_line->start, git_line->len, git_line->kind);
  }

  free(git_view.lines);
  for (int i = 0; i < view->file_count; i++) {
    view->files[i].line += line0;
  }

  if (view->cut) {
    text_line(view, CTUI_WM_GIT_L_NOTE, "%s",
              "(the rest is cut: too big to show here)");
  }

  pairs(view);
  return 0;
}

void ctui_wm_git_view_patch(CTUI_WM_GIT_VIEW *view, const char *buf,
                            size_t len) {
  ctui_wm_git_view_free(view);
  ctui_buf_add(&view->text, buf, len);
  patch_scan(view, view->text.s ? view->text.s : "", len, 0);
  pairs(view);
}

int ctui_wm_git_hunk_at(const CTUI_WM_GIT_VIEW *view, int line, int *from,
                        int *to) {
  if (line < 0 || line >= view->line_count) {
    return -1;
  }

  int line_kind = view->lines[line].kind;
  if (line_kind != CTUI_WM_GIT_L_HUNK && line_kind != CTUI_WM_GIT_L_ADD &&
      line_kind != CTUI_WM_GIT_L_DEL && line_kind != CTUI_WM_GIT_L_CTX &&
      line_kind != CTUI_WM_GIT_L_NOTE) {
    return -1;
  }

  int hunk_from = line;
  while (hunk_from >= 0 && view->lines[hunk_from].kind != CTUI_WM_GIT_L_HUNK) {
    if (view->lines[hunk_from].kind == CTUI_WM_GIT_L_FILE) {
      return -1; /* a binary file's note */
    }

    hunk_from--;
  }

  if (hunk_from < 0) {
    return -1;
  }

  int hunk_to = hunk_from + 1;
  while (hunk_to < view->line_count &&
         view->lines[hunk_to].kind != CTUI_WM_GIT_L_HUNK &&
         view->lines[hunk_to].kind != CTUI_WM_GIT_L_FILE) {
    hunk_to++;
  }

  *from = hunk_from;
  *to = hunk_to;
  return 0;
}

int ctui_wm_git_hunk_patch(const CTUI_WM_GIT_VIEW *view, int line,
                           CTUI_BUF *out) {
  int from;
  int to;

  if (ctui_wm_git_hunk_at(view, line, &from, &to) != 0) {
    return -1;
  }

  int head = -1;
  for (int i = 0; i < view->file_count && view->files[i].line < from; i++) {
    head = view->files[i].line;
  }

  if (head < 0) {
    return -1;
  }

  int first_hunk = head + 1;
  while (first_hunk < from &&
         view->lines[first_hunk].kind != CTUI_WM_GIT_L_HUNK) {
    first_hunk++;
  }

  for (int pass = 0; pass < 2; pass++) {
    int line_from = pass ? from : head;
    int line_to = pass ? to : first_hunk;

    for (int i = line_from; i < line_to; i++) {
      ctui_buf_add(out, view->text.s + view->lines[i].start,
                   view->lines[i].len);
      ctui_buf_add(out, "\n", 1);
    }
  }

  return 0;
}

void ctui_wm_git_view_free(CTUI_WM_GIT_VIEW *view) {
  free(view->text.s);
  free(view->lines);
  free(view->files);
  *view = (CTUI_WM_GIT_VIEW){0};
}

/* --- the repos under a directory --- */

static int is_repo(const char *dir) {
  char path[4096];
  struct stat file_info;

  snprintf(path, sizeof path, "%s/.git", dir);
  return stat(path, &file_info) == 0;
}

static void repo_add(const char *path, char ***paths, int *count, int *cap) {
  if (*count == *cap) {
    int new_cap = *cap ? *cap * 2 : 16;
    char **cur_at = realloc(*paths, new_cap * sizeof *cur_at);

    if (!cur_at) {
      return;
    }

    *paths = cur_at;
    *cap = new_cap;
  }

  char *copy = strdup(path);
  if (copy) {
    (*paths)[(*count)++] = copy;
  }
}

static void scan_in(const char *dir, int depth, char ***paths, int *count,
                    int *cap) {
  DIR *folder = opendir(dir);
  if (!folder) {
    return;
  }

  struct dirent *entry;
  while ((entry = readdir(folder))) {
    if (entry->d_name[0] == '.') {
      continue;
    }

    char path[4096];
    snprintf(path, sizeof path, "%s/%s", dir, entry->d_name);
    int isdir = entry->d_type == DT_DIR;

    if (entry->d_type == DT_UNKNOWN) {
      struct stat file_info;
      isdir = lstat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode);
    }

    if (!isdir) {
      continue; /* links too: no loops */
    }

    if (is_repo(path)) {
      repo_add(path, paths, count, cap);
    }

    else if (depth > 1) {
      scan_in(path, depth - 1, paths, count, cap);
    }
  }

  closedir(folder);
}

int ctui_wm_git_scan(const char *dir, int depth, char ***paths, int *count,
                     int *cap) {
  int before = *count;
  if (is_repo(dir)) {
    repo_add(dir, paths, count, cap);
  }

  else {
    scan_in(dir, depth, paths, count, cap);
  }

  return *count - before;
}

int ctui_wm_git_submodules(const char *repo, char ***paths, int *count,
                           int *cap) {
  char path[4096];
  snprintf(path, sizeof path, "%s/.gitmodules", repo);
  FILE *file = fopen(path, "r");

  if (!file) {
    return 0;
  }

  int before = *count;
  char line[4096];

  /* `path = sub/dir` lines (git config syntax: any case, spaces around,
   * the value maybe quoted) */
  while (fgets(line, sizeof line, file)) {
    char *text = line;
    while (*text == ' ' || *text == '\t') {
      text++;
    }

    if (strncasecmp(text, "path", 4) != 0) {
      continue;
    }

    text += 4;
    while (*text == ' ' || *text == '\t') {
      text++;
    }

    if (*text++ != '=') {
      continue;
    }

    while (*text == ' ' || *text == '\t') {
      text++;
    }

    size_t len = strcspn(text, "\r\n");
    while (len && (text[len - 1] == ' ' || text[len - 1] == '\t')) {
      len--;
    }

    if (len >= 2 && text[0] == '"' && text[len - 1] == '"') {
      text++;
      len -= 2;
    }

    while (len && text[len - 1] == '/') {
      len--;
    }

    if (!len || text[0] == '/' || strstr(text, "..")) {
      continue; /* outside the repo: not a submodule of it */
    }

    snprintf(path, sizeof path, "%s/%.*s", repo, (int)len, text);
    if (is_repo(path)) {
      repo_add(path, paths, count, cap);
    }
  }

  fclose(file);
  return *count - before;
}

void ctui_wm_git_age(long long at_time, long long now, char *out, size_t cap) {
  long long delta = now - at_time;
  if (delta < 60) {
    snprintf(out, cap, "now");
  }

  else if (delta < 3600) {
    snprintf(out, cap, "%lld min", delta / 60);
  }

  else if (delta < 86400) {
    snprintf(out, cap, "%lld h", delta / 3600);
  }

  else if (delta < 14 * 86400) {
    snprintf(out, cap, "%lld d", delta / 86400);
  }

  else if (delta < 61 * 86400) {
    snprintf(out, cap, "%lld w", delta / (7 * 86400));
  }

  else if (delta < 730 * 86400) {
    snprintf(out, cap, "%lld mo", delta / (30 * 86400));
  }

  else {
    snprintf(out, cap, "%lld y", delta / (365 * 86400));
  }
}
