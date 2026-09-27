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

/* splits s at each US into at most max fields: the count */
static int fields(char *s, char **f, int max) {
  int n = 0;
  f[n++] = s;
  for (char *p = s; *p && n < max; p++) {
    if (*p == US) {
      *p = '\0';
      f[n++] = p + 1;
    }
  }
  return n;
}

size_t ctui_wm_git_log_parse(const char *buf, size_t len,
                             CTUI_WM_GIT_COMMIT *c) {
  *c = (CTUI_WM_GIT_COMMIT){0};
  size_t skip = 0;
  while (skip < len && buf[skip] == '\n') {
    skip++;
  }
  const char *rs = memchr(buf + skip, RS, len - skip);
  if (!rs) {
    return 0;
  }
  size_t n = rs - (buf + skip);
  size_t used = rs - buf + 1;
  char *r = malloc(n + 1);
  if (!r) {
    return used;
  }
  memcpy(r, buf + skip, n);
  r[n] = '\0';
  char *f[6];
  if (fields(r, f, 6) < 6 || !f[0][0]) {
    free(r);
    return used;
  }
  c->rec = r;
  c->hash = f[0];
  c->author = f[2];
  c->time = strtoll(f[3], NULL, 10);
  c->refs = f[4];
  c->subject = f[5];
  for (char *p = f[1]; *p && c->parent_count < 8;) {
    c->parents[c->parent_count++] = p;
    char *sp = strchr(p, ' ');
    if (!sp) {
      break;
    }
    *sp = '\0';
    p = sp + 1;
  }
  return used;
}

void ctui_wm_git_commit_free(CTUI_WM_GIT_COMMIT *c) {
  free(c->rec);
  *c = (CTUI_WM_GIT_COMMIT){0};
}

static int prefixed(const char *s, size_t n, const char *pre, size_t *pl) {
  *pl = strlen(pre);
  return n >= *pl && !strncmp(s, pre, *pl);
}

int ctui_wm_git_ref_next(const char **sp, char *name, size_t cap) {
  for (;;) {
    const char *s = *sp;
    while (*s == ',' || *s == ' ') {
      s++;
    }
    if (!*s) {
      *sp = s;
      return 0;
    }
    const char *end = strstr(s, ", ");
    size_t n = end ? (size_t)(end - s) : strlen(s);
    *sp = s + n;
    int kind = CTUI_WM_GIT_REF_OTHER;
    size_t pl;
    if (prefixed(s, n, "HEAD -> ", &pl)) {
      kind = CTUI_WM_GIT_REF_CURRENT;
      s += pl;
      n -= pl;
    } else if (n == 4 && !strncmp(s, "HEAD", 4)) {
      snprintf(name, cap, "HEAD");
      return CTUI_WM_GIT_REF_HEAD;
    } else if (prefixed(s, n, "tag: ", &pl)) {
      kind = CTUI_WM_GIT_REF_TAG;
      s += pl;
      n -= pl;
    }
    if (prefixed(s, n, "refs/heads/", &pl)) {
      kind = kind == CTUI_WM_GIT_REF_OTHER ? CTUI_WM_GIT_REF_BRANCH : kind;
    } else if (prefixed(s, n, "refs/tags/", &pl)) {
      kind = CTUI_WM_GIT_REF_TAG;
    } else if (prefixed(s, n, "refs/remotes/", &pl)) {
      kind = CTUI_WM_GIT_REF_REMOTE;
      if (n >= 5 && !strncmp(s + n - 5, "/HEAD", 5)) {
        continue; /* origin/HEAD: the remote's default, noise here */
      }
    } else if (prefixed(s, n, "refs/", &pl)) {
      /* refs/stash and the like: named without refs/ */
    } else {
      pl = 0;
    }
    snprintf(name, cap, "%.*s", (int)(n - pl), s + pl);
    return kind;
  }
}

void ctui_wm_git_status_sum(const char *buf, size_t len,
                            CTUI_WM_GIT_SUMMARY *s) {
  *s = (CTUI_WM_GIT_SUMMARY){0};
  const char *p = buf, *end = buf + len;
  while (p < end) {
    const char *z = memchr(p, '\0', end - p);
    size_t n = z ? (size_t)(z - p) : (size_t)(end - p);
    const char *next = p + n + 1;
    if (n > 14 && !strncmp(p, "# branch.head ", 14)) {
      snprintf(s->branch, sizeof s->branch, "%.*s", (int)(n - 14), p + 14);
    } else if (n > 18 && !strncmp(p, "# branch.upstream ", 18)) {
      s->upstream = 1;
    } else if (n > 12 && !strncmp(p, "# branch.ab ", 12)) {
      sscanf(p + 12, "+%d -%d", &s->ahead, &s->behind);
    } else if (n > 4 && (p[0] == '1' || p[0] == '2') && p[1] == ' ') {
      s->staged += p[2] != '.';
      s->unstaged += p[3] != '.';
      if (p[0] == '2' && next < end) {
        const char *z2 = memchr(next, '\0', end - next);
        next = z2 ? z2 + 1 : end; /* a rename's original path */
      }
    } else if (n > 2 && p[0] == 'u' && p[1] == ' ') {
      s->conflicts++;
    } else if (n > 2 && p[0] == '?' && p[1] == ' ') {
      s->untracked++;
    }
    p = next;
  }
}

/* p (n bytes) past its first k space-separated fields: the rest */
static const char *past_fields(const char *p, size_t n, int k) {
  const char *end = p + n;
  while (k-- > 0) {
    const char *sp = memchr(p, ' ', end - p);
    if (!sp) {
      return NULL;
    }
    p = sp + 1;
  }
  return p;
}

static char *dup_n(const char *p, size_t n) {
  char *s = malloc(n + 1);
  if (s) {
    memcpy(s, p, n);
    s[n] = '\0';
  }
  return s;
}

int ctui_wm_git_status_parse(const char *buf, size_t len,
                             CTUI_WM_GIT_SUMMARY *s, CTUI_WM_GIT_ENTRY **out) {
  ctui_wm_git_status_sum(buf, len, s);
  *out = NULL;
  int count = 0, cap = 0;
  const char *p = buf, *end = buf + len;
  while (p < end) {
    const char *z = memchr(p, '\0', end - p);
    size_t n = z ? (size_t)(z - p) : (size_t)(end - p);
    const char *next = p + n + 1;
    CTUI_WM_GIT_ENTRY e = {0};
    const char *path = NULL;
    if (n > 4 && (p[0] == '1' || p[0] == '2') && p[1] == ' ') {
      /* 1 XY sub mH mI mW hH hI path; 2 ... Xscore path, NUL, orig */
      e.kind = p[0] == '1' ? CTUI_WM_GIT_ST_CHANGED : CTUI_WM_GIT_ST_RENAMED;
      e.x = p[2];
      e.y = p[3];
      path = past_fields(p, n, p[0] == '1' ? 8 : 9);
      if (p[0] == '2' && next < end) {
        const char *z2 = memchr(next, '\0', end - next);
        size_t on = z2 ? (size_t)(z2 - next) : (size_t)(end - next);
        e.orig = dup_n(next, on);
        next += on + 1;
      }
    } else if (n > 4 && p[0] == 'u' && p[1] == ' ') {
      e.kind = CTUI_WM_GIT_ST_CONFLICT; /* u XY sub m1 m2 m3 mW h1 h2 h3 path */
      e.x = p[2];
      e.y = p[3];
      path = past_fields(p, n, 10);
    } else if (n > 2 && p[0] == '?' && p[1] == ' ') {
      e.kind = CTUI_WM_GIT_ST_UNTRACKED;
      e.x = e.y = '?';
      path = p + 2;
    }
    if (path && path < p + n) {
      e.path = dup_n(path, p + n - path);
      if (count == cap) {
        int nc = cap ? cap * 2 : 64;
        CTUI_WM_GIT_ENTRY *ne = realloc(*out, nc * sizeof *ne);
        if (!ne) {
          free(e.path);
          free(e.orig);
          break;
        }
        *out = ne;
        cap = nc;
      }
      (*out)[count++] = e;
    } else {
      free(e.orig);
    }
    p = next;
  }
  return count;
}

void ctui_wm_git_entries_free(CTUI_WM_GIT_ENTRY *e, int n) {
  for (int i = 0; i < n; i++) {
    free(e[i].path);
    free(e[i].orig);
  }
  free(e);
}

int ctui_wm_git_refs_parse(const char *buf, size_t len, int stash,
                           CTUI_WM_GIT_REF **refs, int *count) {
  static const char *const pre[] = {"refs/heads/", "refs/remotes/",
                                    "refs/tags/"};
  const char *p = buf, *end = buf + len;
  while (p < end) {
    while (p < end && *p == '\n') {
      p++;
    }
    const char *rs = memchr(p, RS, end - p);
    if (!rs) {
      break;
    }
    char *rec = dup_n(p, rs - p);
    p = rs + 1;
    if (!rec) {
      break;
    }
    char *f[8];
    int n = fields(rec, f, 8);
    CTUI_WM_GIT_REF r = {.rec = rec, .kind = -1};
    if (stash && n == 4) {
      /* stash@{0}, its commit, its time, its message */
      r = (CTUI_WM_GIT_REF){.rec = rec,
                            .kind = CTUI_WM_GIT_R_STASH,
                            .full = f[0],
                            .name = f[0],
                            .hash = f[1],
                            .upstream = "",
                            .track = "",
                            .subject = f[3],
                            .time = strtoll(f[2], NULL, 10)};
    } else if (!stash && n == 8 && !f[6][0]) {
      for (int k = 0; k < 3; k++) {
        size_t pl = strlen(pre[k]);
        if (!strncmp(f[0], pre[k], pl) && f[0][pl]) {
          r.kind = k;
          r.name = f[0] + pl;
        }
      }
      r.full = f[0];
      r.hash = f[1];
      r.head = f[2][0] == '*';
      r.upstream = f[3];
      r.track = f[4];
      r.time = strtoll(f[5], NULL, 10);
      r.subject = f[7];
    }
    if (r.kind < 0) {
      free(rec); /* a symbolic ref, or a line that isn't one */
      continue;
    }
    CTUI_WM_GIT_REF *nr = realloc(*refs, (*count + 1) * sizeof *nr);
    if (!nr) {
      free(rec);
      break;
    }
    *refs = nr;
    (*refs)[(*count)++] = r;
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

static void line_add(CTUI_WM_GIT_VIEW *v, size_t start, int len, int kind) {
  if (v->line_count == v->line_cap) {
    int cap = v->line_cap ? v->line_cap * 2 : 256;
    CTUI_WM_GIT_LINE *l = realloc(v->lines, cap * sizeof *l);
    if (!l) {
      return;
    }
    v->lines = l;
    v->line_cap = cap;
  }
  v->lines[v->line_count++] = (CTUI_WM_GIT_LINE){
      .start = start, .len = len, .kind = kind, .hl_from = -1, .hl_to = -1};
}

static void text_line(CTUI_WM_GIT_VIEW *v, int kind, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
static void text_line(CTUI_WM_GIT_VIEW *v, int kind, const char *fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  n = n < 0 ? 0 : n >= (int)sizeof buf ? (int)sizeof buf - 1 : n;
  size_t at = v->text.len;
  ctui_wm_buf_add(&v->text, buf, n);
  ctui_wm_buf_add(&v->text, "\n", 1);
  line_add(v, at, n, kind);
}

static void when(long long t, char *out, size_t cap) {
  time_t tt = (time_t)t;
  struct tm tm;
  if (!localtime_r(&tt, &tm) || !strftime(out, cap, "%Y-%m-%d %H:%M", &tm)) {
    snprintf(out, cap, "?");
  }
}

/* the path in "diff --git a/P b/P" when both halves are the same */
static void git_line_path(const char *s, int n, char *out, size_t cap) {
  s += 11; /* "diff --git " */
  n -= 11;
  int pl = (n - 5) / 2;
  if (pl > 0 && n == 2 * pl + 5 && !strncmp(s, "a/", 2) &&
      !strncmp(s + 2 + pl, " b/", 3) && !strncmp(s + 2, s + 5 + pl, pl)) {
    snprintf(out, cap, "%.*s", pl, s + 2);
  } else {
    snprintf(out, cap, "%.*s", n, s);
  }
}

static int starts(const char *s, int n, const char *pre) {
  int pl = (int)strlen(pre);
  return n >= pl && !strncmp(s, pre, pl);
}

/* the patch's lines, kinds and files; offsets relative to patch */
static void patch_scan(CTUI_WM_GIT_VIEW *v, const char *patch, size_t len,
                       size_t base) {
  int in_hunk = 0;
  CTUI_WM_GIT_FILE *f = NULL;
  for (size_t at = 0; at < len;) {
    const char *s = patch + at;
    const char *nl = memchr(s, '\n', len - at);
    int n = nl ? (int)(nl - s) : (int)(len - at);
    int kind = CTUI_WM_GIT_L_FILE;
    if (starts(s, n, "diff --git ")) {
      in_hunk = 0;
      CTUI_WM_GIT_FILE *fs =
          realloc(v->files, (v->file_count + 1) * sizeof *fs);
      if (fs) {
        v->files = fs;
        f = &v->files[v->file_count++];
        *f = (CTUI_WM_GIT_FILE){.status = 'M', .line = v->line_count};
        git_line_path(s, n, f->path, sizeof f->path);
      }
    } else if (starts(s, n, "@@")) {
      in_hunk = 1;
      kind = CTUI_WM_GIT_L_HUNK;
    } else if (in_hunk && n > 0 && s[0] == '+') {
      kind = CTUI_WM_GIT_L_ADD;
      if (f) {
        f->adds++;
      }
    } else if (in_hunk && n > 0 && s[0] == '-') {
      kind = CTUI_WM_GIT_L_DEL;
      if (f) {
        f->dels++;
      }
    } else if (in_hunk && n > 0 && s[0] == '\\') {
      kind = CTUI_WM_GIT_L_NOTE;
    } else if (in_hunk) {
      kind = CTUI_WM_GIT_L_CTX;
    } else if (f && starts(s, n, "new file mode")) {
      f->status = 'A';
    } else if (f && starts(s, n, "deleted file mode")) {
      f->status = 'D';
    } else if (f && starts(s, n, "rename to ")) {
      f->status = 'R';
      snprintf(f->path, sizeof f->path, "%.*s", n - 10, s + 10);
    } else if (f && starts(s, n, "+++ b/")) {
      snprintf(f->path, sizeof f->path, "%.*s", n - 6, s + 6);
    } else if (f && (starts(s, n, "Binary files ") ||
                     starts(s, n, "GIT binary patch"))) {
      kind = CTUI_WM_GIT_L_NOTE;
      f->status = f->status == 'M' ? 'B' : f->status;
    }
    line_add(v, base + at, n, kind);
    at += n + (nl ? 1 : 0);
  }
}

/* the changed middle of a -/+ pair (common prefix and suffix left out) */
static void pair(CTUI_WM_GIT_VIEW *v, CTUI_WM_GIT_LINE *d,
                 CTUI_WM_GIT_LINE *a) {
  const char *ds = v->text.s + d->start + 1, *as = v->text.s + a->start + 1;
  int dn = d->len - 1, an = a->len - 1;
  int pre = 0;
  while (pre < dn && pre < an && ds[pre] == as[pre]) {
    pre++;
  }
  while (pre > 0 && (ds[pre] & 0xc0) == 0x80) {
    pre--; /* not inside a glyph */
  }
  int suf = 0;
  while (suf < dn - pre && suf < an - pre &&
         ds[dn - 1 - suf] == as[an - 1 - suf]) {
    suf++;
  }
  while (suf > 0 && (ds[dn - suf] & 0xc0) == 0x80) {
    suf--;
  }
  if (pre + suf == 0) {
    return; /* nothing in common: the whole line is the change */
  }
  d->hl_from = a->hl_from = 1 + pre;
  d->hl_to = 1 + dn - suf;
  a->hl_to = 1 + an - suf;
}

static void pairs(CTUI_WM_GIT_VIEW *v) {
  for (int i = 0; i < v->line_count;) {
    if (v->lines[i].kind != CTUI_WM_GIT_L_DEL) {
      i++;
      continue;
    }
    int j = i;
    while (j < v->line_count && v->lines[j].kind == CTUI_WM_GIT_L_DEL) {
      j++;
    }
    int k = j;
    while (k < v->line_count && v->lines[k].kind == CTUI_WM_GIT_L_ADD) {
      k++;
    }
    if (j - i == k - j) {
      for (int t = 0; t < j - i; t++) {
        pair(v, &v->lines[i + t], &v->lines[j + t]);
      }
    }
    i = k > j ? k : j;
  }
}

int ctui_wm_git_view_build(CTUI_WM_GIT_VIEW *v, const char *buf, size_t len) {
  int cut = v->cut;
  ctui_wm_git_view_free(v);
  v->cut = cut;
  const char *rs = memchr(buf, RS, len);
  if (!rs) {
    return -1;
  }
  size_t hn = rs - buf;
  char *h = malloc(hn + 1);
  if (!h) {
    return -1;
  }
  memcpy(h, buf, hn);
  h[hn] = '\0';
  char *f[10];
  if (fields(h, f, 10) < 10) {
    free(h);
    return -1;
  }
  snprintf(v->hash, sizeof v->hash, "%s", f[0]);
  char date[32];
  text_line(v, CTUI_WM_GIT_L_TITLE, "commit %s", f[0]);
  if (f[1][0]) {
    text_line(v, CTUI_WM_GIT_L_META, "%s %s",
              strchr(f[1], ' ') ? "Merge: " : "Parent:", f[1]);
  }
  when(strtoll(f[4], NULL, 10), date, sizeof date);
  text_line(v, CTUI_WM_GIT_L_META, "Author: %s <%s>  %s", f[2], f[3], date);
  if (strcmp(f[2], f[5]) || strcmp(f[3], f[6]) || strcmp(f[4], f[7])) {
    when(strtoll(f[7], NULL, 10), date, sizeof date);
    text_line(v, CTUI_WM_GIT_L_META, "Commit: %s <%s>  %s", f[5], f[6],
              date);
  }
  if (f[8][0]) {
    char refs[512] = "", name[256];
    const char *p = f[8];
    int kind;
    while ((kind = ctui_wm_git_ref_next(&p, name, sizeof name))) {
      size_t l = strlen(refs);
      snprintf(refs + l, sizeof refs - l, "%s%s%s", l ? ", " : "",
               kind == CTUI_WM_GIT_REF_TAG ? "tag " : "", name);
    }
    if (refs[0]) {
      text_line(v, CTUI_WM_GIT_L_META, "Refs:   %s", refs);
    }
  }
  text_line(v, CTUI_WM_GIT_L_TEXT, "%s", "");
  char *msg = f[9];
  size_t ml = strlen(msg);
  while (ml && (msg[ml - 1] == '\n' || msg[ml - 1] == ' ')) {
    msg[--ml] = '\0';
  }
  int first = 1;
  for (char *p = msg; p && *p;) {
    char *nl = strchr(p, '\n');
    int n = nl ? (int)(nl - p) : (int)strlen(p);
    text_line(v, first ? CTUI_WM_GIT_L_TITLE : CTUI_WM_GIT_L_TEXT, "    %.*s",
              n, p);
    first = 0;
    p = nl ? nl + 1 : NULL;
  }
  free(h);

  const char *patch = rs + 1;
  size_t plen = len - (patch - buf);
  while (plen && *patch == '\n') {
    patch++;
    plen--;
  }
  /* the patch's lines first, into a view of their own: the list of files
   * goes before them */
  CTUI_WM_GIT_VIEW p = {0};
  patch_scan(&p, patch, plen, 0);
  v->files = p.files;
  v->file_count = p.file_count;
  if (v->file_count) {
    text_line(v, CTUI_WM_GIT_L_TEXT, "%s", "");
  }
  for (int i = 0; i < v->file_count; i++) {
    CTUI_WM_GIT_FILE *fl = &v->files[i];
    if (fl->status == 'B') {
      text_line(v, CTUI_WM_GIT_L_STAT, " %c %s  (binary)", fl->status,
                fl->path);
    } else {
      text_line(v, CTUI_WM_GIT_L_STAT, " %c %s  +%d -%d", fl->status,
                fl->path, fl->adds, fl->dels);
    }
  }
  if (v->file_count || v->cut) {
    text_line(v, CTUI_WM_GIT_L_TEXT, "%s", "");
  }
  size_t base = v->text.len;
  int line0 = v->line_count;
  ctui_wm_buf_add(&v->text, patch, plen);
  for (int i = 0; i < p.line_count; i++) {
    CTUI_WM_GIT_LINE *l = &p.lines[i];
    line_add(v, base + l->start, l->len, l->kind);
  }
  free(p.lines);
  for (int i = 0; i < v->file_count; i++) {
    v->files[i].line += line0;
  }
  if (v->cut) {
    text_line(v, CTUI_WM_GIT_L_NOTE, "%s",
              "(the rest is cut: too big to show here)");
  }
  pairs(v);
  return 0;
}

void ctui_wm_git_view_patch(CTUI_WM_GIT_VIEW *v, const char *buf,
                            size_t len) {
  ctui_wm_git_view_free(v);
  ctui_wm_buf_add(&v->text, buf, len);
  patch_scan(v, v->text.s ? v->text.s : "", len, 0);
  pairs(v);
}

int ctui_wm_git_hunk_at(const CTUI_WM_GIT_VIEW *v, int line, int *from,
                        int *to) {
  if (line < 0 || line >= v->line_count) {
    return -1;
  }
  int k = v->lines[line].kind;
  if (k != CTUI_WM_GIT_L_HUNK && k != CTUI_WM_GIT_L_ADD &&
      k != CTUI_WM_GIT_L_DEL && k != CTUI_WM_GIT_L_CTX &&
      k != CTUI_WM_GIT_L_NOTE) {
    return -1;
  }
  int f = line;
  while (f >= 0 && v->lines[f].kind != CTUI_WM_GIT_L_HUNK) {
    if (v->lines[f].kind == CTUI_WM_GIT_L_FILE) {
      return -1; /* a binary file's note */
    }
    f--;
  }
  if (f < 0) {
    return -1;
  }
  int t = f + 1;
  while (t < v->line_count && v->lines[t].kind != CTUI_WM_GIT_L_HUNK &&
         v->lines[t].kind != CTUI_WM_GIT_L_FILE) {
    t++;
  }
  *from = f;
  *to = t;
  return 0;
}

int ctui_wm_git_hunk_patch(const CTUI_WM_GIT_VIEW *v, int line,
                           CTUI_WM_BUF *out) {
  int from, to;
  if (ctui_wm_git_hunk_at(v, line, &from, &to) != 0) {
    return -1;
  }
  int head = -1;
  for (int i = 0; i < v->file_count && v->files[i].line < from; i++) {
    head = v->files[i].line;
  }
  if (head < 0) {
    return -1;
  }
  int first_hunk = head + 1;
  while (first_hunk < from &&
         v->lines[first_hunk].kind != CTUI_WM_GIT_L_HUNK) {
    first_hunk++;
  }
  for (int pass = 0; pass < 2; pass++) {
    int a = pass ? from : head, b = pass ? to : first_hunk;
    for (int i = a; i < b; i++) {
      ctui_wm_buf_add(out, v->text.s + v->lines[i].start, v->lines[i].len);
      ctui_wm_buf_add(out, "\n", 1);
    }
  }
  return 0;
}

void ctui_wm_git_view_free(CTUI_WM_GIT_VIEW *v) {
  free(v->text.s);
  free(v->lines);
  free(v->files);
  *v = (CTUI_WM_GIT_VIEW){0};
}

/* --- the repos under a directory --- */

static int is_repo(const char *dir) {
  char p[4096];
  struct stat st;
  snprintf(p, sizeof p, "%s/.git", dir);
  return stat(p, &st) == 0;
}

static void repo_add(const char *path, char ***paths, int *count, int *cap) {
  if (*count == *cap) {
    int c = *cap ? *cap * 2 : 16;
    char **p = realloc(*paths, c * sizeof *p);
    if (!p) {
      return;
    }
    *paths = p;
    *cap = c;
  }
  char *d = strdup(path);
  if (d) {
    (*paths)[(*count)++] = d;
  }
}

static void scan_in(const char *dir, int depth, char ***paths, int *count,
                    int *cap) {
  DIR *d = opendir(dir);
  if (!d) {
    return;
  }
  struct dirent *e;
  while ((e = readdir(d))) {
    if (e->d_name[0] == '.') {
      continue;
    }
    char p[4096];
    snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
    int isdir = e->d_type == DT_DIR;
    if (e->d_type == DT_UNKNOWN) {
      struct stat st;
      isdir = lstat(p, &st) == 0 && S_ISDIR(st.st_mode);
    }
    if (!isdir) {
      continue; /* links too: no loops */
    }
    if (is_repo(p)) {
      repo_add(p, paths, count, cap);
    } else if (depth > 1) {
      scan_in(p, depth - 1, paths, count, cap);
    }
  }
  closedir(d);
}

int ctui_wm_git_scan(const char *dir, int depth, char ***paths, int *count,
                     int *cap) {
  int before = *count;
  if (is_repo(dir)) {
    repo_add(dir, paths, count, cap);
  } else {
    scan_in(dir, depth, paths, count, cap);
  }
  return *count - before;
}

int ctui_wm_git_submodules(const char *repo, char ***paths, int *count,
                           int *cap) {
  char p[4096];
  snprintf(p, sizeof p, "%s/.gitmodules", repo);
  FILE *f = fopen(p, "r");
  if (!f) {
    return 0;
  }
  int before = *count;
  char line[4096];
  /* `path = sub/dir` lines (git config syntax: any case, spaces around,
   * the value maybe quoted) */
  while (fgets(line, sizeof line, f)) {
    char *s = line;
    while (*s == ' ' || *s == '\t') {
      s++;
    }
    if (strncasecmp(s, "path", 4) != 0) {
      continue;
    }
    s += 4;
    while (*s == ' ' || *s == '\t') {
      s++;
    }
    if (*s++ != '=') {
      continue;
    }
    while (*s == ' ' || *s == '\t') {
      s++;
    }
    size_t n = strcspn(s, "\r\n");
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
      n--;
    }
    if (n >= 2 && s[0] == '"' && s[n - 1] == '"') {
      s++;
      n -= 2;
    }
    while (n && s[n - 1] == '/') {
      n--;
    }
    if (!n || s[0] == '/' || strstr(s, "..")) {
      continue; /* outside the repo: not a submodule of it */
    }
    snprintf(p, sizeof p, "%s/%.*s", repo, (int)n, s);
    if (is_repo(p)) {
      repo_add(p, paths, count, cap);
    }
  }
  fclose(f);
  return *count - before;
}

void ctui_wm_git_age(long long t, long long now, char *out, size_t cap) {
  long long d = now - t;
  if (d < 60) {
    snprintf(out, cap, "now");
  } else if (d < 3600) {
    snprintf(out, cap, "%lld min", d / 60);
  } else if (d < 86400) {
    snprintf(out, cap, "%lld h", d / 3600);
  } else if (d < 14 * 86400) {
    snprintf(out, cap, "%lld d", d / 86400);
  } else if (d < 61 * 86400) {
    snprintf(out, cap, "%lld w", d / (7 * 86400));
  } else if (d < 730 * 86400) {
    snprintf(out, cap, "%lld mo", d / (30 * 86400));
  } else {
    snprintf(out, cap, "%lld y", d / (365 * 86400));
  }
}
