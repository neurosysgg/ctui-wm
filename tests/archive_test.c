/* plugins/archive/arcread.c: listing an archive and taking parts of it out
 * (libarchive), on a scratch tar.gz made by python's tarfile -- with a
 * folder only implied by the paths in it, a link, and a hostile "../"
 * entry that must never land outside the destination. */
#define _GNU_SOURCE
#include "arcread.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_root[256];

static int exists(const char *rel) {
  char p[512];
  struct stat st;
  snprintf(p, sizeof p, "%s/%s", g_root, rel);
  return lstat(p, &st) == 0;
}

static const CTUI_WM_ARCHIVE_ENTRY *find(const CTUI_WM_ARCHIVE_ENTRY *e,
                                         int n, const char *path) {
  for (int i = 0; i < n; i++) {
    if (!strcmp(e[i].path, path)) {
      return &e[i];
    }
  }
  return NULL;
}

int main(void) {
  ctui_log_init(E_ERR);
  snprintf(g_root, sizeof g_root, "/tmp/ctui-wm-archive-test-XXXXXX");
  CTUI_TEST_ASSERT(mkdtemp(g_root) != NULL, "scratch dir");
  char cmd[2048];
  snprintf(cmd, sizeof cmd,
           "cd '%s' && python3 - <<'EOF'\n"
           "import tarfile, io, time\n"
           "t = tarfile.open('a.tar.gz', 'w:gz')\n"
           "def add(name, data=b'', kind=tarfile.REGTYPE, link=''):\n"
           "    i = tarfile.TarInfo(name); i.type = kind; i.mtime = 1700000000\n"
           "    i.size = len(data) if kind == tarfile.REGTYPE else 0\n"
           "    i.linkname = link; i.mode = 0o644 if kind != tarfile.DIRTYPE else 0o755\n"
           "    t.addfile(i, io.BytesIO(data) if kind == tarfile.REGTYPE else None)\n"
           "add('./docs', kind=tarfile.DIRTYPE)\n"
           "add('./docs/readme.txt', b'hello archive\\n')\n"
           "add('src/deep/main.c', b'int main;\\n')\n"
           "add('link', kind=tarfile.SYMTYPE, link='docs/readme.txt')\n"
           "add('../evil.txt', b'nope')\n"
           "t.close()\n"
           "EOF",
           g_root);
  CTUI_TEST_ASSERT(system(cmd) == 0, "the archive made");

  char arc[512], err[256] = "";
  snprintf(arc, sizeof arc, "%s/a.tar.gz", g_root);
  CTUI_WM_ARCHIVE_ENTRY *e;
  int n;
  CTUI_TEST_ASSERT(ctui_wm_archive_list(arc, &e, &n, err, sizeof err) == 0,
                   "listed (%s)", err);
  const CTUI_WM_ARCHIVE_ENTRY *docs = find(e, n, "docs");
  const CTUI_WM_ARCHIVE_ENTRY *readme = find(e, n, "docs/readme.txt");
  const CTUI_WM_ARCHIVE_ENTRY *main_c = find(e, n, "src/deep/main.c");
  const CTUI_WM_ARCHIVE_ENTRY *link = find(e, n, "link");
  CTUI_TEST_ASSERT(n == 4 && docs && docs->is_dir && readme &&
                       readme->size == 14 && readme->mtime == 1700000000 &&
                       main_c && !find(e, n, "src") && link && link->is_link,
                   "paths tidied, sizes, times, folders and links; an implied "
                   "folder isn't an entry; the ../ one left out (%d)",
                   n);
  ctui_wm_archive_list_free(e, n);

  char dest[512];
  snprintf(dest, sizeof dest, "%s/out", g_root);
  mkdir(dest, 0755);
  const char *one[] = {"docs"};
  CTUI_TEST_ASSERT(ctui_wm_archive_extract(arc, one, 1, dest, err,
                                           sizeof err) == 0 &&
                       exists("out/docs/readme.txt") &&
                       !exists("out/src") && !exists("out/link"),
                   "a folder brings what's below it, nothing else (%s)", err);
  const char *two[] = {"src/deep/main.c", "../evil.txt"};
  CTUI_TEST_ASSERT(ctui_wm_archive_extract(arc, two, 2, dest, err,
                                           sizeof err) == 0 &&
                       exists("out/src/deep/main.c") && !exists("evil.txt") &&
                       !exists("out/../evil.txt"),
                   "a file keeps its path inside; the hostile one never "
                   "lands (%s)",
                   err);
  const char *none[] = {"nothing/here"};
  CTUI_TEST_ASSERT(ctui_wm_archive_extract(arc, none, 1, dest, err,
                                           sizeof err) == -1 &&
                       strstr(err, "not in the archive"),
                   "asking for what isn't there: an error");
  snprintf(cmd, sizeof cmd, "%s/plain.txt", g_root);
  FILE *f = fopen(cmd, "w");
  fputs("just text\n", f);
  fclose(f);
  CTUI_TEST_ASSERT(ctui_wm_archive_list(cmd, &e, &n, err, sizeof err) == -1 &&
                       err[0],
                   "not an archive: -1 and why (%s)", err);

  char t[64];
  CTUI_TEST_ASSERT(!strcmp(ctui_wm_archive_tidy("./a//b/", t, sizeof t), "a/b") &&
                       !ctui_wm_archive_tidy("./", t, sizeof t) &&
                       !ctui_wm_archive_tidy("a/../b", t, sizeof t) &&
                       !strcmp(ctui_wm_archive_tidy("/abs/x", t, sizeof t),
                               "abs/x"),
                   "tidy: dots and slashes, nothing, climbing, absolute");

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_root);
  CTUI_TEST_ASSERT(system(cmd) == 0, "cleaned up");
  ctui_log_shutdown();
  return ctui_test_summary();
}
