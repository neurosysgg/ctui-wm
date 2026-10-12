/* ctui-files' search form and saved searches (notes/files-search.md f5):
 * the form's rows as query text (what it makes parses, and means what
 * the rows say), saved searches in their file and in the side panel. */
#define _GNU_SOURCE

#include "files/complete.h"
#include "files/dir.h"
#include "files/fields.h"
#include "files/formquery.h"
#include "files/places.h"
#include "files/saved.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char g_root[] = "/tmp/ctui-wm-files-form-XXXXXX";

/* q compiles over ff's fields */
static int parses(const CTUI_WM_FILES_FIELDS *ff, const char *q) {
  char err[CTUI_QUERY_ERR_MAX];
  CTUI_QUERY *cq = NULL;
  int ok = ctui_wm_files_filter_compile(q, ff, &cq, err, sizeof err) == 0;
  if (!ok) {
    printf("  (%s: %s)\n", q, err);
  }
  ctui_query_free(cq);
  return ok;
}

/* a file called name matches q (fields.h's fields) */
static int matches(const char *q, const char *name) {
  char err[CTUI_QUERY_ERR_MAX];
  CTUI_QUERY *cq = NULL;
  if (ctui_wm_files_filter_compile(q, NULL, &cq, err, sizeof err) != 0) {
    printf("  (%s: %s)\n", q, err);
    return 0;
  }
  CTUI_WM_FILE f = {.name = (char *)name, .size = 10};
  int m = ctui_query_match(cq, &f);
  ctui_query_free(cq);
  return m;
}

static void test_form(void) {
  static CTUI_WM_FILES_FIELDS ff;
  ctui_wm_files_fields_init(&ff, ctui_wm_files_meta(), g_root);
  CTUI_TEST_ASSERT(ff.meta != NULL, "meta loaded");
  char q[1024];

  CTUI_WM_FILES_FORM f = {0};
  CTUI_TEST_ASSERT(ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q) == 0 &&
                       !q[0],
                   "an empty form: an empty query");

  int n;
  const char *const *types =
      ctui_wm_files_form_options(CTUI_WM_FILES_FORM_TYPE, &n);
  int audio = -1, folder = -1;
  for (int i = 0; i < n; i++) {
    audio = !strcmp(types[i], "Audio") ? i : audio;
    folder = !strcmp(types[i], "Folder") ? i : folder;
  }
  CTUI_TEST_ASSERT(audio > 0 && folder > 0 && !strcmp(types[0], "Any"),
                   "types: Any first, Audio, Folder");

  const char *kinds[CTUI_WM_FILES_FORM_KIND_MAX];
  int nk = ctui_wm_files_form_kind_fields(audio, 0, &ff.schema, kinds,
                                          CTUI_WM_FILES_FORM_KIND_MAX);
  CTUI_TEST_ASSERT(nk >= 5 && !strcmp(kinds[0], "artist") &&
                       !strcmp(kinds[4], "year"),
                   "audio's fields: artist ... year (%d)", nk);
  CTUI_TEST_ASSERT(
      ctui_wm_files_form_kind_fields(audio, 0, &ctui_wm_files_schema, kinds,
                                     CTUI_WM_FILES_FORM_KIND_MAX) == 0,
      "no kind fields without meta's");
  CTUI_TEST_ASSERT(
      ctui_wm_files_form_kind_fields(folder, 0, &ff.schema, kinds,
                                     CTUI_WM_FILES_FORM_KIND_MAX) == 0,
      "a folder has none");

  /* every row */
  f.type = audio;
  snprintf(f.name, sizeof f.name, "  boards  of ");
  snprintf(f.kind[0], sizeof f.kind[0], " Boards of Canada ");
  snprintf(f.kind[4], sizeof f.kind[4], ">1999");
  f.size = 5;     /* Over 10 MB */
  f.modified = 4; /* This year */
  snprintf(f.also, sizeof f.also, "ext:flac OR ext:mp3");
  CTUI_TEST_ASSERT(ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q) == 0,
                   "built");
  CTUI_TEST_ASSERT(!strcmp(q, "type:audio boards of artist:\"Boards of "
                              "Canada\" year>1999 size>10M age<1y "
                              "(ext:flac OR ext:mp3)"),
                   "every row: %s", q);
  CTUI_TEST_ASSERT(parses(&ff, q), "it parses");

  /* what's syntax in a name is quoted: its words are only words */
  f = (CTUI_WM_FILES_FORM){0};
  snprintf(f.name, sizeof f.name, "re: -x a,b (1)");
  ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q);
  CTUI_TEST_ASSERT(!strcmp(q, "\"re:\" \"-x\" \"a,b\" \"(1)\""), "quoted: %s",
                   q);
  CTUI_TEST_ASSERT(matches(q, "re: -x a,b (1).txt") &&
                       !matches(q, "re -x a b 1.txt"),
                   "the words as they were typed");

  /* a value holding quotes */
  f = (CTUI_WM_FILES_FORM){.type = audio};
  snprintf(f.kind[2], sizeof f.kind[2], "say \"hi\"");
  ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q);
  CTUI_TEST_ASSERT(!strcmp(q, "type:audio title:'say \"hi\"'"),
                   "a \" in it: '...': %s", q);
  CTUI_TEST_ASSERT(parses(&ff, q), "it parses");
  snprintf(f.kind[2], sizeof f.kind[2], "it's \"hi\"");
  ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q);
  CTUI_TEST_ASSERT(!strcmp(q, "type:audio title:\"it's hi\""),
                   "both kinds: the \"s dropped: %s", q);
  CTUI_TEST_ASSERT(parses(&ff, q), "it parses");

  /* ranges and operators as typed; only "also" alone isn't grouped */
  f = (CTUI_WM_FILES_FORM){.type = audio};
  snprintf(f.kind[4], sizeof f.kind[4], "1990..1999");
  snprintf(f.kind[5], sizeof f.kind[5], "<5m");
  ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q);
  CTUI_TEST_ASSERT(!strcmp(q, "type:audio year:1990..1999 length<5m"),
                   "a range, an operator: %s", q);
  CTUI_TEST_ASSERT(parses(&ff, q), "it parses");
  f = (CTUI_WM_FILES_FORM){0};
  snprintf(f.also, sizeof f.also, "a OR b");
  ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q);
  CTUI_TEST_ASSERT(!strcmp(q, "a OR b"), "alone: as typed (%s)", q);
  f.type = folder;
  snprintf(f.also, sizeof f.also, "ORANGE");
  ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q);
  CTUI_TEST_ASSERT(!strcmp(q, "is:dir ORANGE"), "a word with OR in it (%s)", q);

  /* every choice of every row parses */
  int bad = 0;
  for (int which = 0; which < 3; which++) {
    ctui_wm_files_form_options(which, &n);
    for (int i = 0; i < n; i++) {
      f = (CTUI_WM_FILES_FORM){0};
      *(which == CTUI_WM_FILES_FORM_TYPE   ? &f.type
        : which == CTUI_WM_FILES_FORM_SIZE ? &f.size
                                           : &f.modified) = i;
      ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q);
      bad += !parses(&ff, q);
    }
  }
  CTUI_TEST_ASSERT(!bad, "every choice parses (%d didn't)", bad);

  /* "More fields": the rest of the type's, a flag as yes / no */
  CTUI_TEST_ASSERT(
      ctui_wm_files_form_more_count(audio, &ff.schema) >= 10 &&
          ctui_wm_files_form_more_count(folder, &ff.schema) == 0 &&
          ctui_wm_files_form_more_count(audio, &ctui_wm_files_schema) == 0,
      "more: audio's ten and more, none for a folder or "
      "without meta");
  nk = ctui_wm_files_form_kind_fields(audio, 1, &ff.schema, kinds,
                                      CTUI_WM_FILES_FORM_KIND_MAX);
  int bitrate = -1, cover = -1;
  for (int i = 0; i < nk; i++) {
    bitrate = !strcmp(kinds[i], "bitrate") ? i : bitrate;
    cover = !strcmp(kinds[i], "cover") ? i : cover;
  }
  CTUI_TEST_ASSERT(
      bitrate > 5 && cover > bitrate && !strcmp(kinds[0], "artist"),
      "the likeliest first, the rest after (%d %d)", bitrate, cover);
  if (bitrate < 0 || cover < 0) {
    return; /* asserted above */
  }
  f = (CTUI_WM_FILES_FORM){.type = audio, .more = 1};
  snprintf(f.kind[bitrate], sizeof f.kind[bitrate], ">900");
  snprintf(f.kind[cover], sizeof f.kind[cover], "no");
  ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q);
  CTUI_TEST_ASSERT(!strcmp(q, "type:audio bitrate>900 -is:cover"),
                   "a number, a flag's no: %s", q);
  CTUI_TEST_ASSERT(parses(&ff, q), "it parses");
  snprintf(f.kind[cover], sizeof f.kind[cover], "yes");
  f.more = 0;
  ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q);
  CTUI_TEST_ASSERT(!strcmp(q, "type:audio"),
                   "more off: its rows don't count "
                   "(%s)",
                   q);
  f.more = 1;
  ctui_wm_files_form_query(&f, &ff.schema, q, sizeof q);
  CTUI_TEST_ASSERT(!strcmp(q, "type:audio bitrate>900 is:cover"),
                   "a flag's yes: %s", q);

  /* too long for out */
  f = (CTUI_WM_FILES_FORM){0};
  memset(f.also, 'x', sizeof f.also - 1);
  CTUI_TEST_ASSERT(ctui_wm_files_form_query(&f, &ff.schema, q, 64) == -1 &&
                       !q[0],
                   "too long: -1, out empty");
  ctui_wm_files_fields_fini(&ff);
}

/* text with the cursor at '|': candidate `pick` (by name) applied */
static int complete(const CTUI_QUERY_SCHEMA *schema, const char *typed,
                    const char *pick, char *out, size_t cap, size_t *cursor) {
  char text[256];
  const char *bar = strchr(typed, '|');
  size_t at = (size_t)(bar - typed);
  snprintf(text, sizeof text, "%.*s%s", (int)at, typed, bar + 1);
  CTUI_WM_FILES_COMPLETION c;
  int n = ctui_wm_files_complete(schema, text, at, &c);
  for (int i = 0; i < n; i++) {
    if (!strcmp(schema->fields[c.fields[i]].name, pick)) {
      snprintf(out, cap, "%s", text);
      return ctui_wm_files_complete_apply(schema, &c, i, out, cap, cursor);
    }
  }
  return -1;
}

static void test_complete(void) {
  static CTUI_WM_FILES_FIELDS ff;
  ctui_wm_files_fields_init(&ff, ctui_wm_files_meta(), g_root);
  const CTUI_QUERY_SCHEMA *s = &ff.schema;
  CTUI_WM_FILES_COMPLETION c;
  int n = ctui_wm_files_complete(s, "bit", 3, &c);
  CTUI_TEST_ASSERT(n == 2 && !strcmp(s->fields[c.fields[0]].name, "bitrate") &&
                       !strcmp(s->fields[c.fields[1]].name, "bits") &&
                       c.start == 0 && c.end == 3,
                   "bit: bitrate, bits (%d)", n);
  n = ctui_wm_files_complete(s, "rate", 4, &c);
  CTUI_TEST_ASSERT(n == 2 && !strcmp(s->fields[c.fields[0]].name, "bitrate") &&
                       !strcmp(s->fields[c.fields[1]].name, "samplerate"),
                   "rate: those holding it (%d)", n);
  n = ctui_wm_files_complete(s, "a", 1, &c);
  int starts = 1;
  for (int i = 0; i < n; i++) {
    starts &= strchr(s->fields[c.fields[i]].name, 'a') != NULL;
  }
  CTUI_TEST_ASSERT(n == CTUI_WM_FILES_COMPLETE_MAX && starts &&
                       s->fields[c.fields[0]].name[0] == 'a',
                   "a: at most %d, starting with it first",
                   CTUI_WM_FILES_COMPLETE_MAX);
  CTUI_TEST_ASSERT(ctui_wm_files_complete(s, "artist:bo", 9, &c) == 0 &&
                       ctui_wm_files_complete(s, "size>1", 6, &c) == 0 &&
                       ctui_wm_files_complete(s, "title:\"art", 11, &c) == 0 &&
                       ctui_wm_files_complete(s, "\"art", 4, &c) == 0 &&
                       ctui_wm_files_complete(s, "a ", 2, &c) == 0 &&
                       ctui_wm_files_complete(s, "", 0, &c) == 0 &&
                       ctui_wm_files_complete(s, "zzz", 3, &c) == 0,
                   "nothing: a value, a quote, no word, no such name");
  n = ctui_wm_files_complete(s, "is:", 3, &c);
  int flags = n > 0;
  for (int i = 0; i < n; i++) {
    flags &= s->fields[c.fields[i]].kind == CTUI_QUERY_FLAG;
  }
  CTUI_TEST_ASSERT(flags, "is: the flags only (%d)", n);

  char out[256];
  size_t cur = 0;
  CTUI_TEST_ASSERT(
      complete(s, "ext:flac art|", "artist", out, sizeof out, &cur) == 0 &&
          !strcmp(out, "ext:flac artist:") && cur == 16,
      "a text field: name: (%s %zu)", out, cur);
  CTUI_TEST_ASSERT(complete(s, "bitr|", "bitrate", out, sizeof out, &cur) ==
                           0 &&
                       !strcmp(out, "bitrate") && cur == 7,
                   "a number: the name alone (%s)", out);
  CTUI_TEST_ASSERT(complete(s, "-cov|", "cover", out, sizeof out, &cur) == 0 &&
                       !strcmp(out, "-is:cover ") && cur == 10,
                   "a flag: is:NAME and a space, its NOT kept (%s %zu)", out,
                   cur);
  CTUI_TEST_ASSERT(
      complete(s, "is:ex| a", "exec", out, sizeof out, &cur) == 0 &&
          !strcmp(out, "is:exec a") && cur == 8,
      "after is: the name alone, the space there (%s %zu)", out, cur);
  CTUI_TEST_ASSERT(
      complete(s, "(alb|xx OR x)", "album", out, sizeof out, &cur) == 0 &&
          !strcmp(out, "(album: OR x)") && cur == 7,
      "the whole word replaced, in a group (%s %zu)", out, cur);
  CTUI_TEST_ASSERT(parses(&ff, "ext:flac artist:x bitrate>9 -is:cover is:exec"),
                   "what it writes parses (with values)");
  CTUI_TEST_ASSERT(complete(s, "art|", "artist", out, 6, &cur) == -1,
                   "too long for out: -1");
  ctui_wm_files_fields_fini(&ff);
}

static void test_saved(void) {
  char cfg[PATH_MAX + 16], path[PATH_MAX];
  snprintf(cfg, sizeof cfg, "%s/config", g_root);
  setenv("XDG_CONFIG_HOME", cfg, 1);
  CTUI_TEST_ASSERT(ctui_wm_files_saved_path(path, sizeof path) == 0 &&
                       strstr(path, "/config/ctui-files/searches.json"),
                   "the path: %s", path);

  CTUI_WM_FILES_SAVED s;
  ctui_wm_files_saved_load(&s, path);
  CTUI_TEST_ASSERT(s.count == 0, "none yet");
  const char *home = "/home/me";
  CTUI_TEST_ASSERT(ctui_wm_files_saved_put(&s, "Boards", "artist:boards",
                                           "/home/me/Music", home) == 0 &&
                       !strcmp(s.items[0].in, "~/Music"),
                   "under home: ~/...");
  CTUI_TEST_ASSERT(ctui_wm_files_saved_put(&s, "Big \"ones\" ünï", "size>1G",
                                           "/home/me", home) == 1 &&
                       !strcmp(s.items[1].in, "~"),
                   "home itself: ~");
  CTUI_TEST_ASSERT(
      ctui_wm_files_saved_put(&s, "Root", "is:empty", "/home/meh", home) == 2 &&
          !strcmp(s.items[2].in, "/home/meh"),
      "not under home: as it is");
  CTUI_TEST_ASSERT(ctui_wm_files_saved_put(&s, "Boards",
                                           "artist:boards year>2000",
                                           "/home/me/Music", home) == 0 &&
                       s.count == 3,
                   "the same name: changed in place");
  CTUI_TEST_ASSERT(ctui_wm_files_saved_put(&s, "", "x", "/", home) == -1 &&
                       ctui_wm_files_saved_put(&s, "x", "", "/", home) == -1,
                   "no name or no query: refused");

  char err[256] = "";
  CTUI_TEST_ASSERT(ctui_wm_files_saved_write(&s, path, err, sizeof err) == 0,
                   "written (%s)", err);
  CTUI_WM_FILES_SAVED back;
  ctui_wm_files_saved_load(&back, path);
  CTUI_TEST_ASSERT(
      back.count == 3 &&
          !strcmp(back.items[0].query, "artist:boards year>2000") &&
          !strcmp(back.items[1].name, "Big \"ones\" ünï") &&
          !strcmp(back.items[2].in, "/home/meh"),
      "read back the same");
  FILE *fp = fopen(path, "r");
  char text[1024] = "";
  if (fp) {
    text[fread(text, 1, sizeof text - 1, fp)] = '\0';
    fclose(fp);
  }
  CTUI_TEST_ASSERT(strstr(text, "ünï") != NULL, "its UTF-8 kept: %s", text);

  char dir[PATH_MAX];
  ctui_wm_files_saved_dir(&back.items[0], home, dir, sizeof dir);
  CTUI_TEST_ASSERT(!strcmp(dir, "/home/me/Music"), "~ is home again: %s", dir);
  ctui_wm_files_saved_dir(&back.items[2], home, dir, sizeof dir);
  CTUI_TEST_ASSERT(!strcmp(dir, "/home/meh"), "the rest as it is");

  ctui_wm_files_saved_remove(&back, 1);
  CTUI_TEST_ASSERT(back.count == 2 && !strcmp(back.items[1].name, "Root"),
                   "removed, the rest moved up");

  /* by hand: duplicates, missing parts, the wrong shape */
  fp = fopen(path, "w");
  if (fp) {
    fputs("// mine\n[{\"name\": \"a\", \"query\": \"x\"},\n"
          " {\"name\": \"a\", \"query\": \"y\"},\n"
          " {\"name\": \"b\"}, 5,\n"
          " {\"name\": \"c\", \"query\": \"z\", \"in\": \"\"},]\n",
          fp);
    fclose(fp);
  }
  ctui_wm_files_saved_load(&back, path);
  CTUI_TEST_ASSERT(
      back.count == 2 && !strcmp(back.items[0].query, "x") &&
          !strcmp(back.items[0].in, "~") && !strcmp(back.items[1].name, "c") &&
          !strcmp(back.items[1].in, "~"),
      "the first of a name, the broken left out, in ~ (%d)", back.count);
  fp = fopen(path, "w");
  if (fp) {
    fputs("{\"name\": \"a\"", fp);
    fclose(fp);
  }
  ctui_wm_files_saved_load(&back, path);
  CTUI_TEST_ASSERT(back.count == 0, "a broken file: none");

  /* in the side panel */
  CTUI_WM_FILES_PLACES pl = {0};
  snprintf(pl.items[0].label, sizeof pl.items[0].label, "Places");
  snprintf(pl.items[1].label, sizeof pl.items[1].label, "Home");
  snprintf(pl.items[1].path, sizeof pl.items[1].path, "/home/me");
  pl.count = 2;
  ctui_wm_files_places_searches(&pl, &s);
  CTUI_TEST_ASSERT(
      pl.count == 6 && !strcmp(pl.items[2].label, "Searches") &&
          !pl.items[2].path[0] && !pl.items[2].search &&
          pl.items[3].search == 1 && !strcmp(pl.items[3].label, "Boards") &&
          !strcmp(pl.items[3].path, "~/Music") && pl.items[5].search == 3,
      "a heading, then each (%d)", pl.count);
  ctui_wm_files_saved_remove(&s, 0);
  ctui_wm_files_places_searches(&pl, &s);
  CTUI_TEST_ASSERT(pl.count == 5 && pl.items[3].search == 1 &&
                       !strcmp(pl.items[3].label, "Big \"ones\" ünï"),
                   "again: the group replaced (%d)", pl.count);
  s.count = 0;
  ctui_wm_files_places_searches(&pl, &s);
  CTUI_TEST_ASSERT(pl.count == 2, "none: no group (%d)", pl.count);
}

int main(void) {
  ctui_log_init(E_ALL);
  char repo[PATH_MAX];
  if (!getcwd(repo, sizeof repo)) {
    return 1;
  }
  char plugins[PATH_MAX + 16];
  snprintf(plugins, sizeof plugins, "%s/plugins", repo);
  setenv("CTUI_WM_PLUGIN_PATH", plugins, 1);
  if (!mkdtemp(g_root) || chdir(g_root) != 0) {
    perror("mkdtemp");
    return 1;
  }
  test_form();
  test_complete();
  test_saved();
  char rm[PATH_MAX + 16];
  snprintf(rm, sizeof rm, "rm -rf %s", g_root);
  if (system(rm) != 0) {
    perror("rm");
  }
  return ctui_test_summary();
}
