/* ctui-files' search (apps/files/search.h): the walk's defaults (dot
 * entries, node_modules / .git, symlinked folders, unreadable folders,
 * breadth first) and the command's formats, limit, sort, fields and exit
 * status. On a scratch tree. Then plugins/meta's fields (loaded as the app
 * loads it) over copies of tests/data/meta: queries on tags, only songs
 * opened, --meta, --fields, the results' columns and the preview's card. */
#define _GNU_SOURCE

#include "files/metacache.h"
#include "files/search.h"

#include "json/json.h"

#include "ctui.h"
#include "ctui_test.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_root[] = "/tmp/ctui-wm-search-XXXXXX";

static void put(const char *rel, size_t size) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/%s", g_root, rel);

  for (char *cur = path + strlen(g_root) + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      mkdir(path, 0755);
      *cur = '/';
    }
  }

  FILE *file = fopen(path, "w");
  for (size_t i = 0; file && i < size; i++) {
    fputc('x', file);
  }

  if (file) {
    fclose(file);
  }
}

/* the command's output (NULs as '|') and its status */
static char g_out[8192], g_err[1024];
static int run(const char *const *args) {
  char *argv[32] = {"--search"};
  int argc = 1;

  for (; args[argc - 1]; argc++) {
    argv[argc] = (char *)args[argc - 1];
  }

  FILE *out = tmpfile();
  FILE *err = tmpfile();

  if (!out || !err) {
    perror("tmpfile");
    exit(1);
  }

  int rc = ctui_wm_files_search_main(argc, argv, out, err);
  size_t len = 0;

  fseek(out, 0, SEEK_SET);
  len = fread(g_out, 1, sizeof g_out - 1, out);
  g_out[len] = '\0';

  for (size_t i = 0; i < len; i++) {
    g_out[i] = g_out[i] ? g_out[i] : '|';
  }

  fseek(err, 0, SEEK_SET);
  len = fread(g_err, 1, sizeof g_err - 1, err);
  g_err[len] = '\0';
  fclose(out);
  fclose(err);

  return rc;
}

/* the output's lines sorted, joined by ' ' (the walk's order within a
 * folder is the filesystem's) */
static const char *sorted(void) {
  static char out[8192];
  char *lines[256];
  int count = 0;
  char copy[8192];

  snprintf(copy, sizeof copy, "%s", g_out);
  for (char *part = strtok(copy, "\n"); part && count < 256;
       part = strtok(NULL, "\n")) {
    lines[count++] = part;
  }

  for (int i = 1; i < count; i++) {
    for (int k = i; k > 0 && strcmp(lines[k], lines[k - 1]) < 0; k--) {
      char *line = lines[k];
      lines[k] = lines[k - 1];
      lines[k - 1] = line;
    }
  }

  out[0] = '\0';
  for (int i = 0; i < count; i++) {
    snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s", i ? " " : "",
             lines[i]);
  }

  return out;
}

static int found(void *ctx, const CTUI_WM_FILE *file) {
  char *order = ctx;
  snprintf(order + strlen(order), 512 - strlen(order), "%s ", file->name);
  return 0;
}

/* copies tests/data/meta/name (from repo) to rel below the scratch root */
static void fixture(const char *repo, const char *name, const char *rel) {
  char cmd[PATH_MAX * 3];
  snprintf(cmd, sizeof cmd,
           "mkdir -p \"$(dirname '%s')\" && cp '%s/tests/data/meta/%s' '%s'",
           rel, repo, name, rel);

  if (system(cmd) != 0) {
    fprintf(stderr, "can't copy %s\n", name);
  }
}

static void test_meta(const char *repo) {
  fixture(repo, "lc.m4a", "lib/LC/lc.m4a");
  fixture(repo, "tagged.opus", "lib/Opus/tagged.opus");
  fixture(repo, "tagged.ape", "lib/ape/tagged.ape");
  fixture(repo, "vorbis.ogg", "lib/vorbis.ogg");
  fixture(repo, "small.jpg", "lib/pics/small.jpg");
  put("lib/readme.txt", 10);
  put("lib/fake.flac", 10); /* not a FLAC: no fields */

  CTUI_TEST_ASSERT(run((const char *[]){"artist:lc", "lib", NULL}) == 0 &&
                       !strcmp(sorted(), "lib/LC/lc.m4a"),
                   "a tag: artist:lc (%s %s)", g_out, g_err);
  CTUI_TEST_ASSERT(run((const char *[]){"year>2020 SORT BY track DESCENDING",
                                        "lib", NULL}) == 0 &&
                       !strcmp(g_out, "lib/LC/lc.m4a\nlib/ape/tagged.ape\n"),
                   "numbers, a sort by a tag (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"is:cover", "lib", NULL}) == 0 &&
                       !strcmp(sorted(), "lib/LC/lc.m4a lib/ape/tagged.ape"),
                   "is:cover (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"width:16 height<10", "lib", NULL}) ==
                           0 &&
                       !strcmp(g_out, "lib/pics/small.jpg\n"),
                   "a picture's size");
  CTUI_TEST_ASSERT(
      run((const char *[]){"--format=json", "codec:opus", "lib", NULL}) == 0 &&
          strstr(g_out, "\"codec\":\"Opus\"") && !strstr(g_out, "\"title\""),
      "json: the fields named (%s)", g_out);
  CTUI_TEST_ASSERT(
      run((const char *[]){"--format=json", "--fields=title,length", "ext:opus",
                           "lib", NULL}) == 0 &&
          strstr(g_out, "\"title\":\"Opus Title\",\"length\":1"),
      "--fields with meta's (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"title:zzz", "lib", NULL}) == 1,
                   "no match: 1");

  /* only what a provider takes is opened */
  CTUI_WM_FILES_FIELDS files_fields;
  const CTUI_WM_META_OPS *meta = ctui_wm_files_meta();

  CTUI_TEST_ASSERT(meta != NULL, "plugins/meta loads");
  if (!meta) {
    return;
  }

  ctui_wm_files_fields_init(&files_fields, meta, "lib");
  CTUI_QUERY *query = NULL;
  char err[CTUI_QUERY_ERR_MAX];

  CTUI_TEST_ASSERT(ctui_query_compile(&files_fields.schema,
                                      "artist:x OR album:y OR title:z", 0,
                                      &query, err, sizeof err) == 0,
                   "compiled over meta's fields (%s)", err);
  if (!query) {
    return;
  }

  CTUI_WM_FILES_WALK w = {.found = found, .ud = (char[512]){0}};
  CTUI_WM_FILES_WALK_STATS st;
  ctui_wm_files_walk("lib", query, &w, &st);
  CTUI_TEST_ASSERT(files_fields.reads == 6,
                   "each song and picture opened once for three fields, the "
                   "text file never (%lld)",
                   files_fields.reads);

  /* the results' columns: a song's companions first */
  int cols[4];
  int col_count = ctui_wm_files_search_columns(&files_fields, query, cols, 4);
  char names[128] = "";

  for (int i = 0; i < col_count; i++) {
    snprintf(names + strlen(names), sizeof names - strlen(names), "%s ",
             files_fields.fields[cols[i]].name);
  }

  CTUI_TEST_ASSERT(!strcmp(names, "artist album length title "), "columns (%s)",
                   names);
  ctui_query_free(query);
  ctui_query_compile(&files_fields.schema, "taken-age<1y iso>100 ext:jpg", 0,
                     &query, err, sizeof err);
  col_count = ctui_wm_files_search_columns(&files_fields, query, cols, 4);
  names[0] = '\0';

  for (int i = 0; i < col_count; i++) {
    snprintf(names + strlen(names), sizeof names - strlen(names), "%s ",
             files_fields.fields[cols[i]].name);
  }

  CTUI_TEST_ASSERT(!strcmp(names, "camera taken iso "), "a photo's (%s)",
                   names);
  ctui_query_free(query);
  int three[3] = {cols[0], cols[1], 0};

  for (int i = CTUI_WM_FILES_F_COUNT; i < files_fields.schema.nfields; i++) {
    if (!strcmp(files_fields.fields[i].name, "length")) {
      three[2] = i;
    }
  }

  char text[256];
  ctui_wm_files_search_cols("{\"path\":\"x\",\"camera\":\"Nikon\\u001fZ\","
                            "\"taken\":0,\"length\":3725}",
                            &files_fields, three, 3, text, sizeof text);
  int two[2] = {cols[0], three[2]};
  char gap[64];

  ctui_wm_files_search_cols("{\"path\":\"x\",\"length\":61}", &files_fields,
                            two, 2, gap, sizeof gap);
  CTUI_TEST_ASSERT(!strcmp(gap, "\x1f"
                                "1:01"),
                   "a value missing first: empty, the rest kept (%s)", gap);
  CTUI_TEST_ASSERT(!strncmp(text,
                            "Nikon Z\x1f"
                            "19",
                            10) &&
                       strstr(text, "\x1f"
                                    "1:02:05"),
                   "texts: a date, a length (%s)", text);

  /* the preview's card */
  CTUI_WM_FILE song = {.name = "LC/lc.m4a"};
  const CTUI_WM_META_REC *rec =
      ctui_wm_files_fields_read(&files_fields, &song, 0);
  char card[384];

  ctui_wm_files_meta_card(&files_fields, rec, card, sizeof card);
  CTUI_TEST_ASSERT(!strcmp(card, "LC Artist \xe2\x80\x93 LC Title\n"
                                 "LC Album (2024) \xc2\xb7 track 4 \xc2\xb7 "
                                 "disc 2\nElectronic\n0:01 \xc2\xb7 AAC 44.1 "
                                 "kHz stereo \xc2\xb7 62 kbit/s"),
                   "a song's card:\n%s", card);
  CTUI_WM_FILE pic = {.name = "pics/small.jpg"};

  rec = ctui_wm_files_fields_read(&files_fields, &pic, 0);
  ctui_wm_files_meta_card(&files_fields, rec, card, sizeof card);
  CTUI_TEST_ASSERT(!strcmp(card, "16 \xc3\x97 8"), "a picture's (%s)", card);
  CTUI_WM_FILE fake = {.name = "fake.flac"};

  CTUI_TEST_ASSERT(!ctui_wm_files_fields_read(&files_fields, &fake, 0),
                   "not what its name says: nothing");
  ctui_wm_files_fields_fini(&files_fields);

  /* --meta and --fields */
  FILE *out = tmpfile();
  FILE *errf = tmpfile();

  if (!out || !errf) {
    perror("tmpfile");
    exit(1);
  }

  char *margv[] = {"--meta", "lib/LC/lc.m4a", "lib/readme.txt", NULL};
  int rc = ctui_wm_files_meta_main(3, margv, out, errf);
  fseek(out, 0, SEEK_SET);
  size_t got = fread(g_out, 1, sizeof g_out - 1, out);

  g_out[got] = '\0';
  CTUI_TEST_ASSERT(rc == 1 && strstr(g_out, "\"kind\":\"audio\"") &&
                       strstr(g_out, "\"cover_mime\":\"image/png\"") &&
                       strstr(g_out, "{\"path\":\"lib/readme.txt\"}"),
                   "--meta: the fields and the cover, 1 for a file without "
                   "(%s)",
                   g_out);
  fclose(out);
  fclose(errf);
  out = tmpfile();

  if (!out) {
    perror("tmpfile");
    exit(1);
  }

  errf = tmpfile();
  if (!errf) {
    perror("tmpfile");
    exit(1);
  }

  ctui_wm_files_fields_main(out, errf);
  fseek(out, 0, SEEK_SET);
  got = fread(g_out, 1, sizeof g_out - 1, out);
  g_out[got] = '\0';
  CTUI_TEST_ASSERT(strstr(g_out, "\nartist ") && strstr(g_out, "\ntaken-age"),
                   "--fields lists meta's");
  CTUI_TEST_ASSERT(ftell(errf) == 0, "--fields: no warning with meta there");
  fclose(out);
  fclose(errf);
}

/* f3's kinds: a video and a note, in a library of their own */
static void test_meta_more(const char *repo) {
  fixture(repo, "h264.mp4", "more/clips/h264.mp4");
  fixture(repo, "hevc.mkv", "more/clips/hevc.mkv");
  fixture(repo, "xrefstream.pdf", "more/docs/fixture.pdf");
  FILE *note = system("mkdir -p more/notes") == 0
                   ? fopen("more/notes/cake.md", "w")
                   : NULL;

  if (note) {
    fputs("---\ntitle: Cake\nauthor: Ada\ndate: 2024-03-01\n"
          "tags: [recipe, baking]\ndraft: true\n---\nBody\n",
          note);
    fclose(note);
  }

  CTUI_TEST_ASSERT(run((const char *[]){"vcodec:hevc,av1", "more", NULL}) ==
                           0 &&
                       !strcmp(g_out, "more/clips/hevc.mkv\n"),
                   "a video's codec (%s %s)", g_out, g_err);
  CTUI_TEST_ASSERT(run((const char *[]){"height>=48 length>1", "more", NULL}) ==
                           0 &&
                       !strcmp(g_out, "more/clips/h264.mp4\n"),
                   "a video's size and length (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"tag:recipe fm:\"draft: true\"", "more",
                                        NULL}) == 0 &&
                       !strcmp(g_out, "more/notes/cake.md\n"),
                   "a note's tags and front matter (%s %s)", g_out, g_err);
  CTUI_TEST_ASSERT(
      run((const char *[]){"title:cake OR title:clip", "more", NULL}) == 0 &&
          !strcmp(sorted(), "more/clips/h264.mp4 more/notes/cake.md"),
      "title: shared by kinds (%s)", g_out);

  const CTUI_WM_META_OPS *meta = ctui_wm_files_meta();
  if (!meta) {
    return;
  }

  CTUI_WM_FILES_FIELDS files_fields;
  ctui_wm_files_fields_init(&files_fields, meta, "more");

  CTUI_QUERY *query = NULL;
  char err[CTUI_QUERY_ERR_MAX];
  char names[128] = "";
  int cols[6];
  ctui_query_compile(&files_fields.schema, "fps>24 width>100", 0, &query, err,
                     sizeof err);
  int col_count =
      query ? ctui_wm_files_search_columns(&files_fields, query, cols, 6) : 0;

  for (int i = 0; i < col_count; i++) {
    snprintf(names + strlen(names), sizeof names - strlen(names), "%s ",
             files_fields.fields[cols[i]].name);
  }

  CTUI_TEST_ASSERT(!strcmp(names, "length vcodec height fps width "),
                   "a video's columns; width alone brings no photo's (%s)",
                   names);
  ctui_query_free(query);

  CTUI_WM_FILE clip = {.name = "clips/h264.mp4"};
  char card[384];

  ctui_wm_files_meta_card(&files_fields,
                          ctui_wm_files_fields_read(&files_fields, &clip, 0),
                          card, sizeof card);
  CTUI_TEST_ASSERT(!strcmp(card,
                           "Clip Title (2024)\n0:02 \xc2\xb7 64 \xc3\x97 48 "
                           "\xc2\xb7 H264 25 fps\nClip Artist\n"
                           "sound: AAC 44.1 kHz stereo \xc2\xb7 58 "
                           "kbit/s"),
                   "a video's card:\n%s", card);
  CTUI_WM_FILE doc = {.name = "docs/fixture.pdf"};

  ctui_wm_files_meta_card(&files_fields,
                          ctui_wm_files_fields_read(&files_fields, &doc, 0),
                          card, sizeof card);
  CTUI_TEST_ASSERT(!strcmp(card, "Fixture (two) Pages\nby \xc3\x84"
                                 "da \xf0\x9f\x98\x80 \xc2\xb7 2024-03-01 "
                                 "\xc2\xb7 2 pages\nkeywords: alpha, beta"),
                   "a PDF's card:\n%s", card);
  ctui_query_compile(&files_fields.schema, "pages>10", 0, &query, err,
                     sizeof err);
  names[0] = '\0';
  col_count =
      query ? ctui_wm_files_search_columns(&files_fields, query, cols, 6) : 0;

  for (int i = 0; i < col_count; i++) {
    snprintf(names + strlen(names), sizeof names - strlen(names), "%s ",
             files_fields.fields[cols[i]].name);
  }

  CTUI_TEST_ASSERT(!strcmp(names, "title author pages "),
                   "a PDF's columns (%s)", names);
  ctui_query_free(query);
  CTUI_WM_FILE cake = {.name = "notes/cake.md"};

  ctui_wm_files_meta_card(&files_fields,
                          ctui_wm_files_fields_read(&files_fields, &cake, 0),
                          card, sizeof card);
  CTUI_TEST_ASSERT(!strcmp(card, "Cake\nby Ada \xc2\xb7 2024-03-01\n"
                                 "tags: recipe, baking"),
                   "a note's card:\n%s", card);
  ctui_wm_files_fields_fini(&files_fields);
}

/* the fields cache (metacache.h): kept, used, stale, restarted, compacted */
static void test_cache(const char *repo) {
  fixture(repo, "lc.m4a", "cached/lc.m4a");
  fixture(repo, "tagged.opus", "cached/tagged.opus");
  char path[PATH_MAX];

  CTUI_TEST_ASSERT(ctui_wm_files_cache_path(path, sizeof path) == 0 &&
                       strstr(path, "/.cache/ctui-files/meta.ndjson"),
                   "under XDG_CACHE_HOME (%s)", path);
  unlink(path);
  CTUI_TEST_ASSERT(run((const char *[]){"artist:lc", "cached", NULL}) == 0 &&
                       !strcmp(g_out, "cached/lc.m4a\n"),
                   "a search: as before (%s)", g_err);
  FILE *file = fopen(path, "r");
  char head[256] = "";
  char line[1024] = "";
  int lines = 0;

  while (file && fgets(line, sizeof line, file)) {
    if (!lines++) {
      snprintf(head, sizeof head, "%s", line);
    }
  }

  if (file) {
    fclose(file);
  }

  CTUI_TEST_ASSERT(lines == 3 && strstr(head, "\"ctui-files-meta\":1"),
                   "it kept a line per file it read, after a header (%d)",
                   lines);

  /* the song's bytes changed, its size and time not: the cache says */
  struct stat file_info;
  stat("cached/lc.m4a", &file_info);

  FILE *w = fopen("cached/lc.m4a", "r+");
  if (w) {
    fputs("garbage!", w);
    fclose(w);
  }

  struct timespec times[2] = {file_info.st_atim, file_info.st_mtim};
  utimensat(AT_FDCWD, "cached/lc.m4a", times, 0);
  CTUI_TEST_ASSERT(run((const char *[]){"artist:lc", "cached", NULL}) == 0 &&
                       !strcmp(g_out, "cached/lc.m4a\n"),
                   "the same size and mtime: from the cache, not opened");
  CTUI_TEST_ASSERT(
      run((const char *[]){"--no-cache", "artist:lc", "cached", NULL}) == 1,
      "--no-cache: the file read (garbage now)");
  times[1].tv_nsec = (times[1].tv_nsec + 1) % 1000000000;
  utimensat(AT_FDCWD, "cached/lc.m4a", times, 0);
  CTUI_TEST_ASSERT(run((const char *[]){"artist:lc", "cached", NULL}) == 1,
                   "a nanosecond newer: read again");
  CTUI_TEST_ASSERT(
      run((const char *[]){"artist:lc OR codec:opus", "cached", NULL}) == 0 &&
          !strcmp(g_out, "cached/tagged.opus\n"),
      "what it couldn't read is kept too: no fields (%s)", g_out);

  /* another version of meta's readers: started afresh */
  const CTUI_WM_META_OPS *meta = ctui_wm_files_meta();
  if (!meta) {
    return;
  }

  CTUI_WM_META_OPS other = *meta;
  other.version = meta->version + 1;
  CTUI_WM_FILES_CACHE *cache = ctui_wm_files_cache_open(&other, path);
  CTUI_WM_FILES_CACHE_STATS stats;
  ctui_wm_files_cache_stats(cache, &stats);
  CTUI_TEST_ASSERT(cache && stats.lines == 0,
                   "a version mismatch: emptied (%lld)", stats.lines);
  ctui_wm_files_cache_close(cache);

  /* superseded lines compacted on close, a gone file's dropped */
  cache = ctui_wm_files_cache_open(meta, path);
  stat("cached/tagged.opus", &file_info);

  for (int i = 0; cache && i < 3000; i++) {
    ctui_wm_files_cache_put(cache, "cached/tagged.opus", &file_info, NULL);
  }

  struct stat gone = file_info;
  put("cached/brief.flac", 3);
  stat("cached/brief.flac", &gone);
  ctui_wm_files_cache_put(cache, "cached/brief.flac", &gone, NULL);
  ctui_wm_files_cache_close(cache);
  unlink("cached/brief.flac");
  cache = ctui_wm_files_cache_open(meta, path); /* 3001 lines for 2 files */

  for (int i = 0; cache && i < 1100; i++) {
    ctui_wm_files_cache_put(cache, "cached/tagged.opus", &file_info, NULL);
  }

  ctui_wm_files_cache_close(cache);
  cache = ctui_wm_files_cache_open(meta, path);
  ctui_wm_files_cache_stats(cache, &stats);
  const CTUI_WM_META_REC *rec = NULL;
  int hit = cache ? ctui_wm_files_cache_get(cache, "cached/tagged.opus",
                                            &file_info, &rec)
                  : 0;

  CTUI_TEST_ASSERT(cache && stats.lines == 1 && hit == 1 && !rec,
                   "compacted: one line, the gone file's dropped (%lld)",
                   stats.lines);
  ctui_wm_files_cache_close(cache);

  /* a cut-short last line (a write under way) and junk lines: skipped */
  file = fopen(path, "a");
  if (file) {
    fputs("not json\n{\"path\":\"/x\"}\n{\"path\":\"/y\",\"size\":1,", file);
    fclose(file);
  }

  cache = ctui_wm_files_cache_open(meta, path);
  ctui_wm_files_cache_stats(cache, &stats);
  CTUI_TEST_ASSERT(cache && stats.lines == 1,
                   "junk and a cut line skipped (%lld)", stats.lines);
  stat("cached/lc.m4a", &file_info);
  ctui_wm_files_cache_put(cache, "cached/lc.m4a", &file_info, NULL);
  ctui_wm_files_cache_close(cache);
  cache = ctui_wm_files_cache_open(meta, path);
  ctui_wm_files_cache_stats(cache, &stats);
  hit = cache
            ? ctui_wm_files_cache_get(cache, "cached/lc.m4a", &file_info, &rec)
            : 0;
  CTUI_TEST_ASSERT(cache && stats.lines == 2 && hit == 1,
                   "the cut line ended first: the next one whole (%lld)",
                   stats.lines);
  ctui_wm_files_cache_close(cache);
}

int main(void) {
  ctui_log_init(E_ALL);
  char repo[PATH_MAX];

  if (!getcwd(repo, sizeof repo)) {
    return 1;
  }

  /* before any query that doesn't parse: meta is looked for once */
  char plugins[PATH_MAX + 16];
  snprintf(plugins, sizeof plugins, "%s/plugins", repo);
  setenv("CTUI_WM_PLUGIN_PATH", plugins, 1);

  if (!mkdtemp(g_root) || chdir(g_root) != 0) {
    perror("mkdtemp");
    return 1;
  }

  /* the fields cache: never the real one */
  char cache_home[PATH_MAX + 16];
  snprintf(cache_home, sizeof cache_home, "%s/.cache", g_root);
  setenv("XDG_CACHE_HOME", cache_home, 1);
  put("top.flac", 2000);
  put("a/song.flac", 50);
  put("a/b/deep.FLAC", 0);
  put("a/b/c/deeper.flac", 10);
  put("a/notes.md", 5);
  put(".hidden/x.flac", 1);
  put("a/.dot.flac", 1);
  put("node_modules/pkg/y.flac", 1);
  put(".git/objects/z.flac", 1);
  put("locked/secret.flac", 1);
  put("re: odd \"name\".txt", 1);
  CTUI_TEST_ASSERT(symlink("a", "link-to-a") == 0, "a link to a folder");
  chmod("locked", 0);

  /* the walk */
  char order[512] = "";
  CTUI_WM_FILES_WALK w = {.found = found, .ud = order};
  CTUI_WM_FILES_WALK_STATS st;
  CTUI_TEST_ASSERT(ctui_wm_files_walk(".", NULL, &w, &st) == 0, "walked");
  CTUI_TEST_ASSERT(
      strstr(order, "a/b/c/deeper.flac") > strstr(order, "a/b/deep.FLAC") &&
          strstr(order, "a/b/deep.FLAC") > strstr(order, "top.flac"),
      "breadth first: nearer before deeper (%s)", order);
  CTUI_TEST_ASSERT(!strstr(order, "x.flac") && !strstr(order, "dot.flac") &&
                       !strstr(order, "y.flac") && !strstr(order, "z.flac"),
                   "no dot entries, node_modules or .git (%s)", order);
  CTUI_TEST_ASSERT(strstr(order, "link-to-a ") && !strstr(order, "link-to-a/"),
                   "a symlinked folder: found, not followed");

  if (geteuid() != 0) {
    CTUI_TEST_ASSERT(st.denied == 1 && strstr(order, "locked "),
                     "an unreadable folder: counted (%lld), not an error",
                     st.denied);
  }

  /* the command */
  CTUI_TEST_ASSERT(run((const char *[]){"ext:flac", NULL}) == 0 &&
                       !strcmp(sorted(), "a/b/c/deeper.flac a/b/deep.FLAC "
                                         "a/song.flac top.flac"),
                   "paths from the start, a line each (%s)", sorted());
  CTUI_TEST_ASSERT(run((const char *[]){"--hidden", "ext:flac", NULL}) == 0 &&
                       strstr(g_out, ".hidden/x.flac") &&
                       strstr(g_out, "a/.dot.flac") && !strstr(g_out, "y.flac"),
                   "--hidden: dot entries too, still no node_modules");
  CTUI_TEST_ASSERT(run((const char *[]){"y", "node_modules", NULL}) == 0 &&
                       !strcmp(g_out, "node_modules/pkg/y.flac\n"),
                   "inside node_modules: searched, the DIR as given (%s)",
                   g_out);
  CTUI_TEST_ASSERT(
      run((const char *[]){"--format=paths0", "deep", "a/", NULL}) == 0 &&
          !strcmp(g_out, "a/b/deep.FLAC|a/b/c/deeper.flac|"),
      "paths0, a DIR with its slash (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"--sort=-size", "ext:flac", NULL}) ==
                           0 &&
                       !strcmp(g_out, "top.flac\na/song.flac\na/b/c/deeper."
                                      "flac\na/b/deep.FLAC\n"),
                   "--sort: largest first (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"--sort=depth,name", "--limit=2",
                                        "ext:flac", NULL}) == 0 &&
                       !strcmp(g_out, "top.flac\na/song.flac\n"),
                   "sorted, then the limit (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"--limit=1", "ext:flac", NULL}) == 0 &&
                       strchr(g_out, '\n') == g_out + strlen(g_out) - 1,
                   "--limit=1: one");
  CTUI_TEST_ASSERT(run((const char *[]){"in:b depth:3", NULL}) == 0 &&
                       !strcmp(sorted(), "a/b/c a/b/deep.FLAC") &&
                       run((const char *[]){"in:b", NULL}) == 0 &&
                       !strcmp(sorted(), "a/b/c a/b/c/deeper.flac "
                                         "a/b/deep.FLAC"),
                   "in: and depth: (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"re: odd", NULL}) == 2 &&
                       strstr(g_err, "col 1: no field \"re\""),
                   "a bad query: 2, the column (%s)", g_err);
  CTUI_TEST_ASSERT(run((const char *[]){"\"re: odd\"", NULL}) == 0,
                   "quoted, it's the name");
  CTUI_TEST_ASSERT(run((const char *[]){"--format=json", "--fields=type,depth",
                                        "\"re: odd\"", NULL}) == 0,
                   "json");
  char *newline = strchr(g_out, '\n');

  if (newline) {
    *newline = '\0';
  }

  char jerr[128];
  CTUI_JSON *json = ctui_json_parse(g_out, jerr, sizeof jerr);

  CTUI_TEST_ASSERT(
      json &&
          !strcmp(ctui_json_str(ctui_json_get(json, "path"), ""),
                  "re: odd \"name\".txt") &&
          ctui_json_llong(ctui_json_get(json, "size"), -1) == 1 &&
          !strcmp(ctui_json_str(ctui_json_get(json, "mime"), ""),
                  "text/plain") &&
          !strcmp(ctui_json_str(ctui_json_get(json, "type"), "?"), "text") &&
          ctui_json_int(ctui_json_get(json, "depth"), 0) == 1 &&
          !ctui_json_get(json, "dir"),
      "a JSON line: escaped path, size, mime, --fields (%s)", g_out);
  ctui_json_free(json);
  CTUI_TEST_ASSERT(run((const char *[]){"--format=json", "--progress", "is:dir",
                                        "a", NULL}) == 0 &&
                       strstr(g_out, "\"path\":\"a/b\"") &&
                       strstr(g_out, "\"dir\":true") &&
                       strstr(g_out, "{\"progress\":{\"folders\":3,\"found\":2,"
                                     "\"denied\":0}}"),
                   "--progress: the counts, last (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"", "a/b/c", NULL}) == 0 &&
                       !strcmp(g_out, "a/b/c/deeper.flac\n"),
                   "an empty query: everything (it crashed: %s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"nothing-like-it", NULL}) == 1 &&
                       !g_out[0],
                   "nothing: 1");
  CTUI_TEST_ASSERT(run((const char *[]){"x", "/nonexistent-dir", NULL}) == 2 &&
                       strstr(g_err, "/nonexistent-dir"),
                   "a missing folder: 2 (%s)", g_err);
  CTUI_TEST_ASSERT(run((const char *[]){"--fields=nope", "x", NULL}) == 2 &&
                       run((const char *[]){"--sort=-", "x", NULL}) == 2 &&
                       run((const char *[]){"--bogus", "x", NULL}) == 2 &&
                       run((const char *[]){NULL}) == 2,
                   "bad options: 2");

  /* the results pane's side: its child's argv and lines, the listing */
  const char *argv[12];
  char limit[32];
  ctui_wm_files_search_argv("/bin/ctui-files", "ext:flac", "/m", 1, 500,
                            "--fields=artist", limit, sizeof limit, argv);
  char joined[256] = "";

  for (int i = 0; argv[i]; i++) {
    snprintf(joined + strlen(joined), sizeof joined - strlen(joined), "%s ",
             argv[i]);
  }

  CTUI_TEST_ASSERT(!strcmp(joined, "/bin/ctui-files --search --format=json "
                                   "--progress --limit=500 --hidden "
                                   "--fields=artist -- ext:flac /m "),
                   "the child's argv (%s)", joined);
  CTUI_WM_FILE file;
  char name[64];
  CTUI_WM_FILES_WALK_STATS walk_stats = {0};

  CTUI_TEST_ASSERT(ctui_wm_files_search_line(
                       "{\"path\":\"/m/a b/x.flac\",\"size\":7,"
                       "\"mtime\":9,\"mode\":33188,\"link\":true}",
                       "/m", &file, name, sizeof name, &walk_stats) == 1 &&
                       !strcmp(file.name, "a b/x.flac") && file.size == 7 &&
                       file.mtime == 9 && file.is_link && !file.is_dir,
                   "a result: its path from the root, the flags");
  CTUI_TEST_ASSERT(ctui_wm_files_search_line("{\"path\":\"/x\",\"dir\":true}",
                                             "/", &file, name, sizeof name,
                                             &walk_stats) == 1 &&
                       !strcmp(file.name, "x") && file.is_dir,
                   "from the root folder");
  CTUI_TEST_ASSERT(ctui_wm_files_search_line(
                       "{\"progress\":{\"folders\":4,\"found\":2,"
                       "\"denied\":1}}",
                       "/m", &file, name, sizeof name, &walk_stats) == 2 &&
                       walk_stats.folders == 4 && walk_stats.found == 2 &&
                       walk_stats.denied == 1,
                   "a progress line");
  CTUI_TEST_ASSERT(
      !ctui_wm_files_search_line("{\"path\":\"/mm/x\"}", "/m", &file, name,
                                 sizeof name, &walk_stats) &&
          !ctui_wm_files_search_line("{\"path\":\"/m\"}", "/m", &file, name,
                                     sizeof name, &walk_stats) &&
          !ctui_wm_files_search_line("ctui-files: col 1: oops", "/m", &file,
                                     name, sizeof name, &walk_stats) &&
          !ctui_wm_files_search_line(
              "{\"path\":\"/m/a-long-long-name-past-"
              "the-buffer-of-sixty-four-bytes-and-then-some-more-x.flac\"}",
              "/m", &file, name, sizeof name, &walk_stats),
      "outside the root, the root itself, not JSON, too long: none");
  CTUI_WM_FILES_DIR dir = {.results = 1};
  static const char *const NAMES[] = {"b/z.flac", "a/z.flac", "c/a.flac",
                                      "a10/m.flac", "a2/m.flac"};

  for (int i = 0; i < 5; i++) {
    CTUI_TEST_ASSERT(
        ctui_wm_files_add(
            &dir, &(CTUI_WM_FILE){.name = (char *)NAMES[i], .size = i}) == 0,
        "added");
  }

  ctui_wm_files_view(&dir);
  char seen[256] = "";

  for (int i = 0; i < dir.shown_count; i++) {
    snprintf(seen + strlen(seen), sizeof seen - strlen(seen), "%s ",
             ctui_wm_files_at(&dir, i)->name);
  }

  CTUI_TEST_ASSERT(!strcmp(seen, "c/a.flac a2/m.flac a10/m.flac a/z.flac "
                                 "b/z.flac "),
                   "results by name: the last part, then the folder (%s)",
                   seen);
  dir.sort = CTUI_WM_FILES_BY_FOLDER;
  ctui_wm_files_view(&dir);
  seen[0] = '\0';

  for (int i = 0; i < dir.shown_count; i++) {
    snprintf(seen + strlen(seen), sizeof seen - strlen(seen), "%s ",
             ctui_wm_files_at(&dir, i)->name);
  }

  CTUI_TEST_ASSERT(!strcmp(seen, "a/z.flac a2/m.flac a10/m.flac b/z.flac "
                                 "c/a.flac "),
                   "by folder, naturally (%s)", seen);
  ctui_wm_files_free(&dir);

  /* a search's own columns: by one of them, naturally, none last */
  dir = (CTUI_WM_FILES_DIR){.results = 1};
  static const char *const COLS[][2] = {{"a.flac", "Boards\x1f"
                                                   "10:05"},
                                        {"b.flac", "\x1f"
                                                   "9:59"},
                                        {"c.flac", "Autechre\x1f"},
                                        {"d.flac", NULL}};

  for (int i = 0; i < 4; i++) {
    ctui_wm_files_add(&dir, &(CTUI_WM_FILE){.name = (char *)COLS[i][0],
                                            .cols = (char *)COLS[i][1]});
  }

  dir.sort = CTUI_WM_FILES_BY_COLUMN;
  for (int k = 0; k < 4; k++) {
    dir.sort_column = k / 2;
    dir.desc = k % 2;
    ctui_wm_files_view(&dir);
    seen[0] = '\0';

    for (int i = 0; i < dir.shown_count; i++) {
      snprintf(seen + strlen(seen), sizeof seen - strlen(seen), "%c",
               ctui_wm_files_at(&dir, i)->name[0]);
    }

    static const char *const WANT[] = {"cabd", "acbd", "bacd", "abcd"};
    CTUI_TEST_ASSERT(!strcmp(seen, WANT[k]), "by column %d%s: %s (want %s)",
                     k / 2, k % 2 ? " descending" : "", seen, WANT[k]);
  }

  ctui_wm_files_free(&dir);

  test_meta(repo);
  test_meta_more(repo);
  test_cache(repo);

  chmod("locked", 0755);
  char remove_cmd[600];

  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf '%s'", g_root);
  CTUI_TEST_ASSERT(system(remove_cmd) == 0, "cleaned up");
  ctui_log_shutdown();

  return ctui_test_summary();
}
