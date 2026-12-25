/* mime.h: a target's type (URL schemes, directories, globs2 with its
 * weights, case and ties, the text sniff), its default app through the
 * mime-apps spec's files, and the command that opens it -- all against
 * XDG directories of the test's own. */
/* mkdtemp/setenv are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "xdg/mime.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char g_dir[] = "/tmp/ctui-wm-mime-XXXXXX";

/* writes text to g_dir/rel, making its directories */
static void put(const char *rel, const char *text) {
  char path[4200];
  snprintf(path, sizeof path, "%s/%s", g_dir, rel);

  for (char *cur = path + strlen(g_dir) + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      mkdir(path, 0700);
      *cur = '/';
    }
  }

  FILE *file = fopen(path, "w");
  fputs(text, file);
  fclose(file);
}

static const char *at(const char *rel) {
  static char path[4200];
  snprintf(path, sizeof path, "%s/%s", g_dir, rel);
  return path;
}

static const char *type_of(const char *target) {
  static char type[256];
  if (ctui_wm_mime_type(target, type, sizeof type) != 0) {
    return "(none)";
  }

  return type;
}

static const char *app_for(const CTUI_WM_APPS *apps, const char *type) {
  const CTUI_WM_APP *app = ctui_wm_mime_default(apps, type);
  return app ? app->id : "(none)";
}

/* what opening target runs, as one line */
static const char *opens(const CTUI_WM_APPS *apps, const char *target) {
  static char line[4200];
  const CTUI_WM_APP *app = NULL;
  char **argv = ctui_wm_mime_open_argv(apps, target, &app);

  line[0] = '\0';
  for (int i = 0; argv && argv[i]; i++) {
    snprintf(line + strlen(line), sizeof line - strlen(line), "%s%s",
             i ? " " : "", argv[i]);
  }

  ctui_wm_apps_argv_free(argv);
  return argv ? line : "(none)";
}

static void setup(void) {
  char buf[4200];
  snprintf(buf, sizeof buf, "%s/data", g_dir);
  setenv("XDG_DATA_HOME", buf, 1);
  snprintf(buf, sizeof buf, "%s/sys", g_dir);
  setenv("XDG_DATA_DIRS", buf, 1);
  snprintf(buf, sizeof buf, "%s/cfg", g_dir);
  setenv("XDG_CONFIG_HOME", buf, 1);
  snprintf(buf, sizeof buf, "%s/etc", g_dir);
  setenv("XDG_CONFIG_DIRS", buf, 1);
  setenv("XDG_CURRENT_DESKTOP", "Test", 1);

  /* the system's database, and a user one listing apng first (as the
   * user's own ~/.local/share/mime does) */
  put("sys/mime/globs2", "# comment\n"
                         "0:model/materialx:__NOGLOBS__\n"
                         "50:text/x-c++src:*.C:cs\n"
                         "50:text/x-c++src:*.C\n"
                         "50:image/png:*.png\n"
                         "50:text/x-csrc:*.c:cs\n"
                         "50:text/x-csrc:*.c\n"
                         "50:application/x-compressed-tar:*.tar.gz\n"
                         "40:application/gzip:*.gz\n"
                         "40:image/apng:*.png\n"
                         "50:text/x-makefile:Makefile\n"
                         "50:text/markdown:*.md\n"
                         "50:application/x-shellscript:*.sh\n");
  put("data/mime/globs2", "50:image/apng:*.png\n");
  /* the icons: one of its own, generic ones (one type in both) */
  put("sys/mime/icons", "text/x-makefile:make-icon\n");
  put("sys/mime/generic-icons",
      "text/x-makefile:text-x-script\n"
      "application/x-compressed-tar:package-x-generic\n");
  put("sys/mime/subclasses", "image/apng image/png\n"
                             "text/markdown text/plain\n"
                             "application/x-compressed-tar application/gzip\n");

  static const char *const entries[][2] = {
      {"files.desktop", "Exec=files --new-window %U\n"},
      {"editor.desktop", "Exec=editor -b %f\nMimeType=text/x-csrc;\n"},
      {"vim.desktop", "Exec=vim %F\nTerminal=true\n"},
      {"viewer.desktop", "Exec=viewer\n"},
      {"browser.desktop", "Exec=\"/opt/web browser\" %u --x %U\n"},
      {"archiver.desktop", "Exec=archiver %f\n"},
      {"mail.desktop", "Exec=mail %u\n"},
      /* a field code inside quotes, which the spec forbids */
      {"shell.desktop", "Exec=sh -c \"tool %f\"\n"
                        "MimeType=application/x-shellscript;\n"},
  };
  for (size_t i = 0; i < sizeof entries / sizeof entries[0]; i++) {
    char rel[256];
    char text[1024];

    snprintf(rel, sizeof rel, "sys/applications/%s", entries[i][0]);
    snprintf(text, sizeof text,
             "[Desktop Entry]\nType=Application\nName=%s\n%s", entries[i][0],
             entries[i][1]);
    put(rel, text);
  }

  /* the desktop's own list outranks the plain one; "gone" isn't installed */
  put("cfg/test-mimeapps.list",
      "[Default Applications]\n"
      "inode/directory=gone.desktop;files.desktop;\n");
  put("cfg/mimeapps.list", "[Default Applications]\n"
                           "inode/directory=viewer.desktop\n"
                           "x-scheme-handler/https=browser.desktop\n"
                           "\n"
                           "[Added Associations]\n"
                           "image/png=gone.desktop;viewer.desktop;\n"
                           "\n"
                           "[Removed Associations]\n"
                           "application/gzip=mail.desktop;\n");
  put("sys/applications/mimeapps.list",
      "[Default Applications]\ntext/plain=vim.desktop;\n");
  /* the cache's first entry for gzip was removed by the user's list */
  put("sys/applications/mimeinfo.cache",
      "[MIME Cache]\napplication/gzip=mail.desktop;archiver.desktop;\n"
      "x-scheme-handler/mailto=mail.desktop;\n");

  put("files/pic.png", "\x89PNG");
  put("files/Main.C", "int main;");
  put("files/main.c", "int main;");
  put("files/notes", "just words, caf\xc3\xa9\n");
  put("files/blob", "");
  FILE *file = fopen(at("files/blob"), "w");

  fwrite("a\0b", 1, 3, file); /* a NUL: not text */
  fclose(file);
  put("files/x.tar.gz", "");
  put("files/Makefile", "all:");
  put("files/a b.md", "# hi");
  put("files/$(boom).sh", "");
}

static void test_type(void) {
  CTUI_TEST_ASSERT(
      strcmp(type_of("HTTPS://x.org/a"), "x-scheme-handler/https") == 0,
      "a URL: its scheme, lowercased (%s)", type_of("HTTPS://x"));
  CTUI_TEST_ASSERT(strcmp(type_of("mailto:a@b.c"), "x-scheme-handler/mailto") ==
                       0,
                   "mailto: has no //");
  CTUI_TEST_ASSERT(strcmp(type_of(at("files")), "inode/directory") == 0,
                   "a directory");
  CTUI_TEST_ASSERT(strcmp(type_of(at("files/pic.png")), "image/png") == 0,
                   "a tie at the same weight: the parent over its subclass "
                   "(%s)",
                   type_of(at("files/pic.png")));
  CTUI_TEST_ASSERT(strcmp(type_of(at("files/Main.C")), "text/x-c++src") == 0 &&
                       strcmp(type_of(at("files/main.c")), "text/x-csrc") == 0,
                   "a match with the case beats one without (%s)",
                   type_of(at("files/main.c")));
  CTUI_TEST_ASSERT(strcmp(type_of(at("files/x.tar.gz")),
                          "application/x-compressed-tar") == 0,
                   "the heavier glob wins");
  CTUI_TEST_ASSERT(strcmp(type_of(at("files/Makefile")), "text/x-makefile") ==
                       0,
                   "a literal name");
  CTUI_TEST_ASSERT(
      strcmp(type_of(at("files/notes")), "text/plain") == 0 &&
          strcmp(type_of(at("files/blob")), "application/octet-stream") == 0,
      "no glob: UTF-8 text or not");
  char url[4400];

  snprintf(url, sizeof url, "file://%s/files/a%%20b.md", g_dir);
  CTUI_TEST_ASSERT(strcmp(type_of(url), "text/markdown") == 0,
                   "a file: URL is its (decoded) path (%s)", type_of(url));
  CTUI_TEST_ASSERT(strcmp(type_of(at("files/nope")), "(none)") == 0,
                   "a missing path has none");
}

static void test_default(const CTUI_WM_APPS *apps) {
  CTUI_TEST_ASSERT(strcmp(app_for(apps, "inode/directory"), "files.desktop") ==
                       0,
                   "the desktop's list first, uninstalled ones skipped (%s)",
                   app_for(apps, "inode/directory"));
  CTUI_TEST_ASSERT(strcmp(app_for(apps, "text/plain"), "vim.desktop") == 0,
                   "a default from a data dir's list");
  CTUI_TEST_ASSERT(strcmp(app_for(apps, "image/png"), "viewer.desktop") == 0,
                   "an added association");
  CTUI_TEST_ASSERT(
      strcmp(app_for(apps, "application/gzip"), "archiver.desktop") == 0,
      "a removed association hides the cache's entry");
  CTUI_TEST_ASSERT(
      strcmp(app_for(apps, "x-scheme-handler/mailto"), "mail.desktop") == 0,
      "mimeinfo.cache");
  CTUI_TEST_ASSERT(strcmp(app_for(apps, "text/x-csrc"), "editor.desktop") == 0,
                   "an entry's own MimeType=");
  CTUI_TEST_ASSERT(strcmp(app_for(apps, "image/apng"), "viewer.desktop") == 0 &&
                       strcmp(app_for(apps, "application/x-compressed-tar"),
                              "archiver.desktop") == 0,
                   "else the parent's (subclasses)");
  CTUI_TEST_ASSERT(strcmp(app_for(apps, "text/x-makefile"), "vim.desktop") == 0,
                   "any text/ type falls back to text/plain");
  CTUI_TEST_ASSERT(strcmp(app_for(apps, "video/mp4"), "(none)") == 0,
                   "nothing for an unknown type");
}

static void test_open(const CTUI_WM_APPS *apps) {
  char want[4400];
  snprintf(want, sizeof want, "files --new-window %s/files", g_dir);
  CTUI_TEST_ASSERT(strcmp(opens(apps, at("files")), want) == 0,
                   "%%U filled (%s)", opens(apps, at("files")));
  snprintf(want, sizeof want, "viewer %s/files/pic.png", g_dir);
  CTUI_TEST_ASSERT(strcmp(opens(apps, at("files/pic.png")), want) == 0,
                   "no field code: the target goes last");
  CTUI_TEST_ASSERT(strcmp(opens(apps, "https://x.org/?a=b c"),
                          "/opt/web browser https://x.org/?a=b c --x") == 0,
                   "only the first code takes it, as one word (%s)",
                   opens(apps, "https://x.org/?a=b c"));
  char url[4400];

  snprintf(url, sizeof url, "file://localhost%s/files/main.c", g_dir);
  snprintf(want, sizeof want, "editor -b %s/files/main.c", g_dir);
  CTUI_TEST_ASSERT(strcmp(opens(apps, url), want) == 0,
                   "a file: URL is passed as its path (%s)", opens(apps, url));
  snprintf(want, sizeof want, "sh -c tool  %s/files/$(boom).sh", g_dir);
  CTUI_TEST_ASSERT(strcmp(opens(apps, at("files/$(boom).sh")), want) == 0,
                   "not inside quotes: the target is an argument of its own, "
                   "never part of a shell's script (%s)",
                   opens(apps, at("files/$(boom).sh")));
  CTUI_TEST_ASSERT(strcmp(opens(apps, "ftp://x"), "xdg-open ftp://x") == 0,
                   "no app: xdg-open");
  CTUI_TEST_ASSERT(strcmp(opens(apps, at("files/nope")), "(none)") == 0,
                   "a missing path: nothing");
  CTUI_TEST_ASSERT(strcmp(opens(apps, "file://elsewhere/x"),
                          "xdg-open file://elsewhere/x") == 0,
                   "another host's file: URL is just a URL");
}

/* a name's type and the icons for a type (ctui-files' icons) */
static void test_icons(void) {
  char type[256] = "stale";
  CTUI_TEST_ASSERT(ctui_wm_mime_type_of_name("x.tar.gz", type, sizeof type) ==
                           0 &&
                       !strcmp(type, "application/x-compressed-tar"),
                   "by name: the longest glob (%s)", type);
  CTUI_TEST_ASSERT(
      ctui_wm_mime_type_of_name("nothing-here", type, sizeof type) == -1 &&
          !type[0],
      "by name: no glob, nothing (no look inside)");
  char icons[4][64];
  int count = ctui_wm_mime_icons("text/x-makefile", icons, 4);

  CTUI_TEST_ASSERT(count == 3 && !strcmp(icons[0], "make-icon") &&
                       !strcmp(icons[1], "text-x-makefile") &&
                       !strcmp(icons[2], "text-x-script"),
                   "icons: its own, the type's, its generic one (%d: %s %s %s)",
                   count, icons[0], count > 1 ? icons[1] : "",
                   count > 2 ? icons[2] : "");
  count = ctui_wm_mime_icons("image/png", icons, 4);
  CTUI_TEST_ASSERT(count == 2 && !strcmp(icons[0], "image-png") &&
                       !strcmp(icons[1], "image-x-generic"),
                   "icons: none listed: the type's, media-x-generic");
  count = ctui_wm_mime_icons("application/x-compressed-tar", icons, 1);
  CTUI_TEST_ASSERT(count == 1 &&
                       !strcmp(icons[0], "application-x-compressed-tar"),
                   "icons: no more than asked for");
}

static void add_glob_to(const char *glob, void *ctx) {
  char *out = ctx;
  snprintf(out + strlen(out), 256 - strlen(out), " %s", glob);
}

/* globs2 is read once and kept: other data dirs are read again, and each
 * table (suffixes, plain names, the rest by fnmatch) answers */
static void test_reread(void) {
  char type[256];
  put("sys2/mime/globs2", "50:image/x-other:*.png\n"
                          "50:text/x-makefile:Makefile\n"
                          "50:application/x-trash:*~\n"
                          "30:text/x-readme:README*\n"
                          "50:text/x-a:*.ä\n");
  const char *saved = getenv("XDG_DATA_DIRS");
  char keep[4200];

  snprintf(keep, sizeof keep, "%s", saved ? saved : "");
  setenv("XDG_DATA_DIRS", at("sys2"), 1);
  CTUI_TEST_ASSERT(ctui_wm_mime_type_of_name("x.PNG", type, sizeof type) == 0 &&
                       !strcmp(type, "image/apng"),
                   "the user's data dir still first (%s)", type);
  setenv("XDG_DATA_HOME", at("none"), 1);
  CTUI_TEST_ASSERT(ctui_wm_mime_type_of_name("x.PNG", type, sizeof type) == 0 &&
                       !strcmp(type, "image/x-other"),
                   "other dirs: read again (%s)", type);
  CTUI_TEST_ASSERT(ctui_wm_mime_type_of_name("makefile", type, sizeof type) ==
                           0 &&
                       !strcmp(type, "text/x-makefile"),
                   "a plain name, any case (%s)", type);
  CTUI_TEST_ASSERT(ctui_wm_mime_type_of_name("x.png~", type, sizeof type) ==
                           0 &&
                       !strcmp(type, "application/x-trash"),
                   "a glob of the rest (%s)", type);
  CTUI_TEST_ASSERT(ctui_wm_mime_type_of_name("README.md", type, sizeof type) ==
                           0 &&
                       !strcmp(type, "text/x-readme"),
                   "the rest's glob when no suffix matches (%s)", type);
  CTUI_TEST_ASSERT(ctui_wm_mime_type_of_name("y.ä", type, sizeof type) == 0 &&
                       !strcmp(type, "text/x-a"),
                   "a suffix beyond ASCII, by fnmatch (%s)", type);
  char globs[256] = "";

  ctui_wm_mime_globs_of("text/*", add_glob_to, globs);
  CTUI_TEST_ASSERT(!strcmp(globs, " Makefile README* *.ä"),
                   "the globs for a type pattern, in order (%s)", globs);
  char buf[4200];

  snprintf(buf, sizeof buf, "%s/data", g_dir);
  setenv("XDG_DATA_HOME", buf, 1);
  setenv("XDG_DATA_DIRS", keep, 1);
  CTUI_TEST_ASSERT(ctui_wm_mime_type_of_name("x.c", type, sizeof type) == 0 &&
                       !strcmp(type, "text/x-csrc"),
                   "back: read again (%s)", type);
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }

  setup();
  CTUI_WM_APPS apps = {0};

  ctui_wm_apps_scan(&apps, NULL);
  test_type();
  test_default(&apps);
  test_open(&apps);
  test_icons();
  test_reread();
  ctui_wm_apps_free(&apps);

  char cmd[4200];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);

  if (system(cmd) != 0) {
    perror("rm");
  }

  ctui_log_shutdown();
  return ctui_test_summary();
}
