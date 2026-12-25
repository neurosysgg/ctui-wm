/* ctui-files' index reader (apps/files/fileindex.c): the input cut at NULs
 * into the sections' values -- dirs, files, a dense column, a sparse one,
 * an id list -- and laid out as an index around them (a header whose
 * offsets fit, its counts from the input's first part), then every
 * section asked for and every path built; then the input whole as the
 * file, its header from the fuzzer too. Nothing may read past a section,
 * and a path never outgrows its buffer. The input as a change file too. */
#include "fuzz.h"

#include "files/fileindex.h"

#include <limits.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static void read_all(const char *path) {
  char err[256];
  CTUI_WM_FILES_INDEX *index = ctui_wm_files_index_open(path, err, sizeof err);

  if (!index) {
    return;
  }

  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(index, &in);

  if (ctui_wm_files_index_tables(index) == 0) {
    char text[PATH_MAX];
    for (int i = 0; i < in.files; i++) {
      size_t size =
          ctui_wm_files_index_path_of(index, -1, i, text, sizeof text);
      FUZZ_CHECK(size < sizeof text &&
                     strlen(text) == (size ? size : strlen(text)),
                 "a path's length");
      size_t len;
      const char *name = ctui_wm_files_index_name(index, i, &len);

      FUZZ_CHECK(name && len > 0 && !memchr(name, '\0', len), "a file's name");
    }

    for (int i = 0; i < in.dirs; i++) {
      const CTUI_WM_FILES_IX_DIR *dir = ctui_wm_files_index_dir(index, i);
      FUZZ_CHECK(dir && dir->parent < i, "a folder after its parent");
      ctui_wm_files_index_path_of(index, i, -1, text, sizeof text);
    }
  }

  for (int i = 0; ctui_wm_files_index_section_name(index, i); i++) {
    const char *name = ctui_wm_files_index_section_name(index, i);
    CTUI_WM_FILES_IX_SPARSE sparse;
    const int *ids;

    if (!strcmp(name, "col.size")) {
      ctui_wm_files_index_dense(index, name);
    }

    else if (!strcmp(name, "meta.none")) {
      int count = ctui_wm_files_index_ids(index, name, &ids);
      for (int k = 1; k < count; k++) {
        FUZZ_CHECK(ids[k - 1] < ids[k] && ids[k] < in.files, "ids ascending");
      }
    }

    else if (!strcmp(name, "col.title") &&
             ctui_wm_files_index_sparse(index, name, &sparse) == 0) {
      for (int k = 0; k < sparse.n; k++) {
        FUZZ_CHECK(sparse.ids[k] < in.files && (sparse.num || sparse.str[k]),
                   "a sparse value");
      }
    }
  }

  ctui_wm_files_index_close(index);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  enum { N = 6 };
  char *part[N];
  fuzz_split(data, size, part, N);
  static const char *const NAMES[] = {"dirs", "files", "col.size", "col.title",
                                      "meta.none"};
  int dirs = part[0][0] ? (unsigned char)part[0][0] % 16 : 0;
  int files = part[0][0] && part[0][1] ? (unsigned char)part[0][1] % 32 : 0;
  /* the header W wide, then ,"name":VALUE\n for each */
  enum { W = 512 };
  char head[W];
  int at = W;
  int written = snprintf(head, sizeof head,
                         "{\"ctui-files-index\":1,\"count\":{\"dirs\":%d,"
                         "\"files\":%d},\"at\":{",
                         dirs, files);

  for (int i = 0; i < 5; i++) {
    at += (int)strlen(NAMES[i]) + 4;
    written += snprintf(head + written, sizeof head - (size_t)written,
                        "%s\"%s\":[%d,%zu]", i ? "," : "", NAMES[i], at,
                        strlen(part[i + 1]));
    at += (int)strlen(part[i + 1]) + 1;
  }

  snprintf(head + written, sizeof head - (size_t)written, "}");
  /* a file per process: -fork's workers share the folder, and one cutting
   * the file under another's map is a SIGBUS (the real index is replaced
   * by a rename, never cut) */
  char file[64];
  snprintf(file, sizeof file, "fuzz-index.%ld.json", (long)getpid());
  FILE *stream = fopen(file, "w");

  if (stream) {
    fprintf(stream, "%-*s\n", W - 1, head);
    for (int i = 0; i < 5; i++) {
      fprintf(stream, ",\"%s\":%s\n", NAMES[i], part[i + 1]);
    }

    fputs("}\n", stream);
    fclose(stream);
    read_all(file);
  }

  for (int i = 0; i < N; i++) {
    free(part[i]);
  }

  /* the input as the change file beside it: read, a folder noted */
  char changes[96];
  snprintf(changes, sizeof changes, "fuzz-%ld/index.changes", (long)getpid());
  char folder[64];

  snprintf(folder, sizeof folder, "fuzz-%ld", (long)getpid());
  mkdir(folder, 0755);
  stream = fopen(changes, "w");

  if (stream) {
    fwrite(data, 1, size, stream);
    fclose(stream);
    char index[96];
    snprintf(index, sizeof index, "%s/index.json", folder);
    CTUI_WM_FILES_IX_CHANGES *ix_changes =
        ctui_wm_files_index_changes_open(index);
    int before = ctui_wm_files_index_changes_count(ix_changes);
    static const CTUI_WM_FILES_IX_ENTRY ENTRIES[] = {{"x", 1, 2, 0100644, 0}};
    static const char *const GONE[] = {"y"};
    CTUI_WM_FILES_IX_NOTE note = {0, 1, 1, ENTRIES, GONE};

    ctui_wm_files_index_changes_note(ix_changes, "/a", 1, &note);
    FUZZ_CHECK(ctui_wm_files_index_changes_count(ix_changes) <= before + 1,
               "one folder noted counts once");
    const CTUI_WM_FILES_IX_NOTE *got =
        ctui_wm_files_index_changes_get(ix_changes, "/a", 1);

    FUZZ_CHECK(got && got->nadd >= 0 && got->ngone >= 0, "a note read back");
    for (int i = 0; got && i < got->nadd; i++) {
      FUZZ_CHECK(got->add[i].name && got->add[i].name[0] &&
                     !strchr(got->add[i].name, '/'),
                 "a noted entry's name");
    }

    ctui_wm_files_index_changes_close(ix_changes);
  }

  /* the input as the file itself */
  stream = fopen(file, "w");
  if (stream) {
    fwrite(data, 1, size, stream);
    fclose(stream);
    read_all(file);
    static char roots[8][PATH_MAX];
    int new_row = ctui_wm_files_index_roots(file, roots, 8);

    for (int r = 0; r < new_row; r++) {
      FUZZ_CHECK(roots[r][0] == '/' && strlen(roots[r]) < PATH_MAX,
                 "a root read off the first line");
    }
  }

  return 0;
}
