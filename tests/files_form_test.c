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

/* `query` compiles over `fields`'s fields */
static int parses(const CTUI_WM_FILES_FIELDS *fields, const char *query) {
  char err[CTUI_QUERY_ERR_MAX];
  CTUI_QUERY *compiled = NULL;
  int ok = ctui_wm_files_filter_compile(query, fields, &compiled, err,
                                        sizeof err) == 0;

  if (!ok) {
    printf("  (%s: %s)\n", query, err);
  }

  ctui_query_free(compiled);
  return ok;
}

/* a file called name matches `query` (fields.h's fields) */
static int matches(const char *query, const char *name) {
  char err[CTUI_QUERY_ERR_MAX];
  CTUI_QUERY *compiled = NULL;

  if (ctui_wm_files_filter_compile(query, NULL, &compiled, err, sizeof err) !=
      0) {
    printf("  (%s: %s)\n", query, err);
    return 0;
  }

  CTUI_WM_FILE file = {.name = (char *)name, .size = 10};
  int found = ctui_query_match(compiled, &file);

  ctui_query_free(compiled);
  return found;
}

static void test_form(void) {
  static CTUI_WM_FILES_FIELDS fields;
  ctui_wm_files_fields_init(&fields, ctui_wm_files_meta(), g_root);
  CTUI_TEST_ASSERT(fields.meta != NULL, "meta loaded");
  char query[1024];

  CTUI_WM_FILES_FORM form = {0};
  CTUI_TEST_ASSERT(ctui_wm_files_form_query(&form, &fields.schema, query,
                                            sizeof query) == 0 &&
                       !query[0],
                   "an empty form: an empty query");

  int count;
  const char *const *types =
      ctui_wm_files_form_options(CTUI_WM_FILES_FORM_TYPE, &count);
  int audio = -1;
  int folder = -1;

  for (int i = 0; i < count; i++) {
    audio = !strcmp(types[i], "Audio") ? i : audio;
    folder = !strcmp(types[i], "Folder") ? i : folder;
  }

  CTUI_TEST_ASSERT(audio > 0 && folder > 0 && !strcmp(types[0], "Any"),
                   "types: Any first, Audio, Folder");

  const char *kinds[CTUI_WM_FILES_FORM_KIND_MAX];
  int field_count = ctui_wm_files_form_kind_fields(
      audio, 0, &fields.schema, kinds, CTUI_WM_FILES_FORM_KIND_MAX);

  CTUI_TEST_ASSERT(field_count >= 5 && !strcmp(kinds[0], "artist") &&
                       !strcmp(kinds[4], "year"),
                   "audio's fields: artist ... year (%d)", field_count);
  CTUI_TEST_ASSERT(
      ctui_wm_files_form_kind_fields(audio, 0, &ctui_wm_files_schema, kinds,
                                     CTUI_WM_FILES_FORM_KIND_MAX) == 0,
      "no kind fields without meta's");
  CTUI_TEST_ASSERT(
      ctui_wm_files_form_kind_fields(folder, 0, &fields.schema, kinds,
                                     CTUI_WM_FILES_FORM_KIND_MAX) == 0,
      "a folder has none");

  /* every row */
  form.type = audio;
  snprintf(form.name, sizeof form.name, "  boards  of ");
  snprintf(form.kind[0], sizeof form.kind[0], " Boards of Canada ");
  snprintf(form.kind[4], sizeof form.kind[4], ">1999");
  form.size = 5;     /* Over 10 MB */
  form.modified = 4; /* This year */
  snprintf(form.also, sizeof form.also, "ext:flac OR ext:mp3");
  CTUI_TEST_ASSERT(
      ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query) == 0,
      "built");
  CTUI_TEST_ASSERT(!strcmp(query, "type:audio boards of artist:\"Boards of "
                                  "Canada\" year>1999 size>10M age<1y "
                                  "(ext:flac OR ext:mp3)"),
                   "every row: %s", query);
  CTUI_TEST_ASSERT(parses(&fields, query), "it parses");

  /* what's syntax in a name is quoted: its words are only words */
  form = (CTUI_WM_FILES_FORM){0};
  snprintf(form.name, sizeof form.name, "re: -x a,b (1)");
  ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query);
  CTUI_TEST_ASSERT(!strcmp(query, "\"re:\" \"-x\" \"a,b\" \"(1)\""),
                   "quoted: %s", query);
  CTUI_TEST_ASSERT(matches(query, "re: -x a,b (1).txt") &&
                       !matches(query, "re -x a b 1.txt"),
                   "the words as they were typed");

  /* a value holding quotes */
  form = (CTUI_WM_FILES_FORM){.type = audio};
  snprintf(form.kind[2], sizeof form.kind[2], "say \"hi\"");
  ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query);
  CTUI_TEST_ASSERT(!strcmp(query, "type:audio title:'say \"hi\"'"),
                   "a \" in it: '...': %s", query);
  CTUI_TEST_ASSERT(parses(&fields, query), "it parses");
  snprintf(form.kind[2], sizeof form.kind[2], "it's \"hi\"");
  ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query);
  CTUI_TEST_ASSERT(!strcmp(query, "type:audio title:\"it's hi\""),
                   "both kinds: the \"s dropped: %s", query);
  CTUI_TEST_ASSERT(parses(&fields, query), "it parses");

  /* ranges and operators as typed; only "also" alone isn't grouped */
  form = (CTUI_WM_FILES_FORM){.type = audio};
  snprintf(form.kind[4], sizeof form.kind[4], "1990..1999");
  snprintf(form.kind[5], sizeof form.kind[5], "<5m");
  ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query);
  CTUI_TEST_ASSERT(!strcmp(query, "type:audio year:1990..1999 length<5m"),
                   "a range, an operator: %s", query);
  CTUI_TEST_ASSERT(parses(&fields, query), "it parses");
  form = (CTUI_WM_FILES_FORM){0};
  snprintf(form.also, sizeof form.also, "a OR b");
  ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query);
  CTUI_TEST_ASSERT(!strcmp(query, "a OR b"), "alone: as typed (%s)", query);
  form.type = folder;
  snprintf(form.also, sizeof form.also, "ORANGE");
  ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query);
  CTUI_TEST_ASSERT(!strcmp(query, "is:dir ORANGE"), "a word with OR in it (%s)",
                   query);

  /* every choice of every row parses */
  int bad = 0;
  for (int which = 0; which < 3; which++) {
    ctui_wm_files_form_options(which, &count);
    for (int i = 0; i < count; i++) {
      form = (CTUI_WM_FILES_FORM){0};
      *(which == CTUI_WM_FILES_FORM_TYPE   ? &form.type
        : which == CTUI_WM_FILES_FORM_SIZE ? &form.size
                                           : &form.modified) = i;
      ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query);
      bad += !parses(&fields, query);
    }
  }

  CTUI_TEST_ASSERT(!bad, "every choice parses (%d didn't)", bad);

  /* "More fields": the rest of the type's, a flag as yes / no */
  CTUI_TEST_ASSERT(
      ctui_wm_files_form_more_count(audio, &fields.schema) >= 10 &&
          ctui_wm_files_form_more_count(folder, &fields.schema) == 0 &&
          ctui_wm_files_form_more_count(audio, &ctui_wm_files_schema) == 0,
      "more: audio's ten and more, none for a folder or "
      "without meta");
  field_count = ctui_wm_files_form_kind_fields(audio, 1, &fields.schema, kinds,
                                               CTUI_WM_FILES_FORM_KIND_MAX);
  int bitrate = -1;
  int cover = -1;

  for (int i = 0; i < field_count; i++) {
    bitrate = !strcmp(kinds[i], "bitrate") ? i : bitrate;
    cover = !strcmp(kinds[i], "cover") ? i : cover;
  }

  CTUI_TEST_ASSERT(
      bitrate > 5 && cover > bitrate && !strcmp(kinds[0], "artist"),
      "the likeliest first, the rest after (%d %d)", bitrate, cover);
  if (bitrate < 0 || cover < 0) {
    return; /* asserted above */
  }

  form = (CTUI_WM_FILES_FORM){.type = audio, .more = 1};
  snprintf(form.kind[bitrate], sizeof form.kind[bitrate], ">900");
  snprintf(form.kind[cover], sizeof form.kind[cover], "no");
  ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query);
  CTUI_TEST_ASSERT(!strcmp(query, "type:audio bitrate>900 -is:cover"),
                   "a number, a flag's no: %s", query);
  CTUI_TEST_ASSERT(parses(&fields, query), "it parses");
  snprintf(form.kind[cover], sizeof form.kind[cover], "yes");
  form.more = 0;
  ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query);
  CTUI_TEST_ASSERT(!strcmp(query, "type:audio"),
                   "more off: its rows don't count "
                   "(%s)",
                   query);
  form.more = 1;
  ctui_wm_files_form_query(&form, &fields.schema, query, sizeof query);
  CTUI_TEST_ASSERT(!strcmp(query, "type:audio bitrate>900 is:cover"),
                   "a flag's yes: %s", query);

  /* too long for out */
  form = (CTUI_WM_FILES_FORM){0};
  memset(form.also, 'x', sizeof form.also - 1);
  CTUI_TEST_ASSERT(ctui_wm_files_form_query(&form, &fields.schema, query, 64) ==
                           -1 &&
                       !query[0],
                   "too long: -1, out empty");
  ctui_wm_files_fields_fini(&fields);
}

/* text with the cursor at '|': candidate `pick` (by name) applied */
static int complete(const CTUI_QUERY_SCHEMA *schema, const char *typed,
                    const char *pick, char *out, size_t cap, size_t *cursor) {
  char text[256];
  const char *bar = strchr(typed, '|');
  size_t at = (size_t)(bar - typed);
  snprintf(text, sizeof text, "%.*s%s", (int)at, typed, bar + 1);
  CTUI_WM_FILES_COMPLETION completion;
  int count = ctui_wm_files_complete(schema, text, at, &completion);

  for (int i = 0; i < count; i++) {
    if (!strcmp(schema->fields[completion.fields[i]].name, pick)) {
      snprintf(out, cap, "%s", text);
      return ctui_wm_files_complete_apply(schema, &completion, i, out, cap,
                                          cursor);
    }
  }

  return -1;
}

static void test_complete(void) {
  static CTUI_WM_FILES_FIELDS files_fields;
  ctui_wm_files_fields_init(&files_fields, ctui_wm_files_meta(), g_root);

  const CTUI_QUERY_SCHEMA *query_schema = &files_fields.schema;
  CTUI_WM_FILES_COMPLETION completion;
  int count = ctui_wm_files_complete(query_schema, "bit", 3, &completion);

  CTUI_TEST_ASSERT(
      count == 2 &&
          !strcmp(query_schema->fields[completion.fields[0]].name, "bitrate") &&
          !strcmp(query_schema->fields[completion.fields[1]].name, "bits") &&
          completion.start == 0 && completion.end == 3,
      "bit: bitrate, bits (%d)", count);
  count = ctui_wm_files_complete(query_schema, "rate", 4, &completion);
  CTUI_TEST_ASSERT(
      count == 2 &&
          !strcmp(query_schema->fields[completion.fields[0]].name, "bitrate") &&
          !strcmp(query_schema->fields[completion.fields[1]].name,
                  "samplerate"),
      "rate: those holding it (%d)", count);
  count = ctui_wm_files_complete(query_schema, "a", 1, &completion);
  int starts = 1;

  for (int i = 0; i < count; i++) {
    starts &=
        strchr(query_schema->fields[completion.fields[i]].name, 'a') != NULL;
  }

  CTUI_TEST_ASSERT(
      count == CTUI_WM_FILES_COMPLETE_MAX && starts &&
          query_schema->fields[completion.fields[0]].name[0] == 'a',
      "a: at most %d, starting with it first", CTUI_WM_FILES_COMPLETE_MAX);
  CTUI_TEST_ASSERT(
      ctui_wm_files_complete(query_schema, "artist:bo", 9, &completion) == 0 &&
          ctui_wm_files_complete(query_schema, "size>1", 6, &completion) == 0 &&
          ctui_wm_files_complete(query_schema, "title:\"art", 11,
                                 &completion) == 0 &&
          ctui_wm_files_complete(query_schema, "\"art", 4, &completion) == 0 &&
          ctui_wm_files_complete(query_schema, "a ", 2, &completion) == 0 &&
          ctui_wm_files_complete(query_schema, "", 0, &completion) == 0 &&
          ctui_wm_files_complete(query_schema, "zzz", 3, &completion) == 0,
      "nothing: a value, a quote, no word, no such name");
  count = ctui_wm_files_complete(query_schema, "is:", 3, &completion);
  int flags = count > 0;

  for (int i = 0; i < count; i++) {
    flags &= query_schema->fields[completion.fields[i]].kind == CTUI_QUERY_FLAG;
  }

  CTUI_TEST_ASSERT(flags, "is: the flags only (%d)", count);

  char out[256];
  size_t cur = 0;

  CTUI_TEST_ASSERT(complete(query_schema, "ext:flac art|", "artist", out,
                            sizeof out, &cur) == 0 &&
                       !strcmp(out, "ext:flac artist:") && cur == 16,
                   "a text field: name: (%s %zu)", out, cur);
  CTUI_TEST_ASSERT(
      complete(query_schema, "bitr|", "bitrate", out, sizeof out, &cur) == 0 &&
          !strcmp(out, "bitrate") && cur == 7,
      "a number: the name alone (%s)", out);
  CTUI_TEST_ASSERT(
      complete(query_schema, "-cov|", "cover", out, sizeof out, &cur) == 0 &&
          !strcmp(out, "-is:cover ") && cur == 10,
      "a flag: is:NAME and a space, its NOT kept (%s %zu)", out, cur);
  CTUI_TEST_ASSERT(
      complete(query_schema, "is:ex| a", "exec", out, sizeof out, &cur) == 0 &&
          !strcmp(out, "is:exec a") && cur == 8,
      "after is: the name alone, the space there (%s %zu)", out, cur);
  CTUI_TEST_ASSERT(complete(query_schema, "(alb|xx OR x)", "album", out,
                            sizeof out, &cur) == 0 &&
                       !strcmp(out, "(album: OR x)") && cur == 7,
                   "the whole word replaced, in a group (%s %zu)", out, cur);
  CTUI_TEST_ASSERT(
      parses(&files_fields, "ext:flac artist:x bitrate>9 -is:cover is:exec"),
      "what it writes parses (with values)");
  CTUI_TEST_ASSERT(complete(query_schema, "art|", "artist", out, 6, &cur) == -1,
                   "too long for out: -1");
  ctui_wm_files_fields_fini(&files_fields);
}

static void test_saved(void) {
  char config_path[PATH_MAX + 16];
  char path[PATH_MAX];

  snprintf(config_path, sizeof config_path, "%s/config", g_root);
  setenv("XDG_CONFIG_HOME", config_path, 1);
  CTUI_TEST_ASSERT(ctui_wm_files_saved_path(path, sizeof path) == 0 &&
                       strstr(path, "/config/ctui-files/searches.json"),
                   "the path: %s", path);

  CTUI_WM_FILES_SAVED saved;
  ctui_wm_files_saved_load(&saved, path);
  CTUI_TEST_ASSERT(saved.count == 0, "none yet");
  const char *home = "/home/me";

  CTUI_TEST_ASSERT(ctui_wm_files_saved_put(&saved, "Boards", "artist:boards",
                                           "/home/me/Music", home) == 0 &&
                       !strcmp(saved.items[0].in, "~/Music"),
                   "under home: ~/...");
  CTUI_TEST_ASSERT(ctui_wm_files_saved_put(&saved, "Big \"ones\" ünï",
                                           "size>1G", "/home/me", home) == 1 &&
                       !strcmp(saved.items[1].in, "~"),
                   "home itself: ~");
  CTUI_TEST_ASSERT(ctui_wm_files_saved_put(&saved, "Root", "is:empty",
                                           "/home/meh", home) == 2 &&
                       !strcmp(saved.items[2].in, "/home/meh"),
                   "not under home: as it is");
  CTUI_TEST_ASSERT(ctui_wm_files_saved_put(&saved, "Boards",
                                           "artist:boards year>2000",
                                           "/home/me/Music", home) == 0 &&
                       saved.count == 3,
                   "the same name: changed in place");
  CTUI_TEST_ASSERT(ctui_wm_files_saved_put(&saved, "", "x", "/", home) == -1 &&
                       ctui_wm_files_saved_put(&saved, "x", "", "/", home) ==
                           -1,
                   "no name or no query: refused");

  char err[256] = "";
  CTUI_TEST_ASSERT(ctui_wm_files_saved_write(&saved, path, err, sizeof err) ==
                       0,
                   "written (%s)", err);
  CTUI_WM_FILES_SAVED back;
  ctui_wm_files_saved_load(&back, path);
  CTUI_TEST_ASSERT(
      back.count == 3 &&
          !strcmp(back.items[0].query, "artist:boards year>2000") &&
          !strcmp(back.items[1].name, "Big \"ones\" ünï") &&
          !strcmp(back.items[2].in, "/home/meh"),
      "read back the same");
  FILE *file = fopen(path, "r");
  char text[1024] = "";

  if (file) {
    text[fread(text, 1, sizeof text - 1, file)] = '\0';
    fclose(file);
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
  file = fopen(path, "w");
  if (file) {
    fputs("// mine\n[{\"name\": \"a\", \"query\": \"x\"},\n"
          " {\"name\": \"a\", \"query\": \"y\"},\n"
          " {\"name\": \"b\"}, 5,\n"
          " {\"name\": \"c\", \"query\": \"z\", \"in\": \"\"},]\n",
          file);
    fclose(file);
  }

  ctui_wm_files_saved_load(&back, path);
  CTUI_TEST_ASSERT(
      back.count == 2 && !strcmp(back.items[0].query, "x") &&
          !strcmp(back.items[0].in, "~") && !strcmp(back.items[1].name, "c") &&
          !strcmp(back.items[1].in, "~"),
      "the first of a name, the broken left out, in ~ (%d)", back.count);
  file = fopen(path, "w");

  if (file) {
    fputs("{\"name\": \"a\"", file);
    fclose(file);
  }

  ctui_wm_files_saved_load(&back, path);
  CTUI_TEST_ASSERT(back.count == 0, "a broken file: none");

  /* in the side panel */
  CTUI_WM_FILES_PLACES places = {0};
  snprintf(places.items[0].label, sizeof places.items[0].label, "Places");
  snprintf(places.items[1].label, sizeof places.items[1].label, "Home");
  snprintf(places.items[1].path, sizeof places.items[1].path, "/home/me");
  places.count = 2;
  ctui_wm_files_places_searches(&places, &saved);
  CTUI_TEST_ASSERT(places.count == 6 &&
                       !strcmp(places.items[2].label, "Searches") &&
                       !places.items[2].path[0] && !places.items[2].search &&
                       places.items[3].search == 1 &&
                       !strcmp(places.items[3].label, "Boards") &&
                       !strcmp(places.items[3].path, "~/Music") &&
                       places.items[5].search == 3,
                   "a heading, then each (%d)", places.count);
  ctui_wm_files_saved_remove(&saved, 0);
  ctui_wm_files_places_searches(&places, &saved);
  CTUI_TEST_ASSERT(places.count == 5 && places.items[3].search == 1 &&
                       !strcmp(places.items[3].label, "Big \"ones\" ünï"),
                   "again: the group replaced (%d)", places.count);
  saved.count = 0;
  ctui_wm_files_places_searches(&places, &saved);
  CTUI_TEST_ASSERT(places.count == 2, "none: no group (%d)", places.count);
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
  char remove_cmd[PATH_MAX + 16];

  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf %s", g_root);
  if (system(remove_cmd) != 0) {
    perror("rm");
  }

  return ctui_test_summary();
}
