/* The launcher's Tier 2: zsh's captured matches as candidates (from
 * canned rows), then a real zsh on a pty against a scratch $HOME (skipped
 * without zsh). The popup's side (async answers, the grace period) is
 * checked live, see HISTORY.md "Phase 6 launcher". */
/* mkdtemp/setenv are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "launcher/launcher.h"
#include "launcher/zcomp.h"

#include "ctui.h"
#include "ctui_test.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[] = "/tmp/ctui-wm-zcomp-XXXXXX";

static int cand_index(const CTUI_WM_LAUNCHER *launcher, const char *label) {
  for (int i = 0; i < launcher->cand_count; i++) {
    if (strcmp(launcher->cands[i].label, label) == 0) {
      return i;
    }
  }

  return -1;
}

static void test_rows(void) {
  CTUI_WM_LAUNCHER launcher;
  ctui_wm_launcher_init(&launcher);
  launcher.zsh = 1;
  ctui_wm_launcher_hist_add(&launcher, 0, "git checkout main", 1000);
  launcher.now = 2000;

  launcher.home = "/";
  ctui_wm_launcher_complete(&launcher, "ls u");
  CTUI_TEST_ASSERT(launcher.arg_mode && launcher.cand_count == 0,
                   "with zsh, no Tier 1 paths for arguments");
  ctui_wm_launcher_complete(&launcher, "git c");
  CTUI_TEST_ASSERT(launcher.cand_count == 1 &&
                       launcher.cands[0].kind == CTUI_WM_CAND_LINE,
                   "(history lines stay)");
  ctui_wm_launcher_add_zsh(&launcher, "git c",
                           "-default-\t1\t\t\tclone\t\t\tclone a repository\n"
                           "-default-\t1\t\t\tcheckout\t\t\t\n"
                           "-default-\t1\t\t\tcheckout\t\t\tswitch branches\n"
                           "-default-\t1\t\t\tCommit\t\t\t\n"
                           "aliases\t1\t\t\tco\t\t\talias for checkout\n");
  CTUI_TEST_ASSERT(launcher.cand_count == 5, "duplicates dropped (%d)",
                   launcher.cand_count);
  CTUI_TEST_ASSERT(strcmp(launcher.cands[0].label, "checkout") == 0 &&
                       strcmp(launcher.cands[1].label, "clone") == 0 &&
                       strcmp(launcher.cands[2].label, "Commit") == 0 &&
                       strcmp(launcher.cands[3].label, "co") == 0 &&
                       launcher.cands[4].kind == CTUI_WM_CAND_LINE,
                   "groups in zsh's order, each sorted, then the history");
  CTUI_TEST_ASSERT(strcmp(launcher.cands[0].detail, "switch branches") == 0,
                   "a duplicate's description is kept");
  CTUI_TEST_ASSERT(strcmp(launcher.cands[1].detail, "clone a repository") ==
                           0 &&
                       strcmp(launcher.cands[1].insert, "git clone ") == 0 &&
                       launcher.cands[1].kind == CTUI_WM_CAND_ARG,
                   "a match replaces the last word, with a space after it");

  ctui_wm_launcher_complete(&launcher, "make ");
  ctui_wm_launcher_add_zsh(&launcher, "make ",
                           "t\t0\t\t\tzeta\t\t\t\n"
                           "t\t0\t\t\talpha\t\t\t\n"
                           "v\t1\t\t\tCC\t\tS==\t\n");
  CTUI_TEST_ASSERT(launcher.cand_count == 3 &&
                       strcmp(launcher.cands[0].label, "zeta") == 0,
                   "a -V group keeps zsh's order");
  CTUI_TEST_ASSERT(strcmp(launcher.cands[2].insert, "make CC=") == 0,
                   "a -S suffix replaces the space (%s)",
                   launcher.cands[2].insert);

  ctui_wm_launcher_complete(&launcher, "ls My");
  ctui_wm_launcher_add_zsh(&launcher, "ls My",
                           "-default-\t1\t\t\tMy\\ Stuff\t\tQd\t\n"
                           "-default-\t1\t\t\tMy file\t\tf\t\n"
                           "-default-\t1\t\t\tmyrun\t\tQx\t\n");
  int dir = cand_index(&launcher, "My Stuff/");
  int file = cand_index(&launcher, "My file");
  int run = cand_index(&launcher, "myrun");

  CTUI_TEST_ASSERT(
      dir >= 0 && strcmp(launcher.cands[dir].insert, "ls My\\ Stuff/") == 0 &&
          launcher.cands[dir].is_dir &&
          strcmp(launcher.cands[dir].detail, "dir") == 0,
      "a quoted dir: as is, with a slash, shown unquoted");
  CTUI_TEST_ASSERT(
      file >= 0 && strcmp(launcher.cands[file].insert, "ls My\\ file ") == 0 &&
          strcmp(launcher.cands[file].detail, "file") == 0,
      "an unquoted match gets escaped");
  CTUI_TEST_ASSERT(run >= 0 && launcher.cands[run].is_exec &&
                       strcmp(launcher.cands[run].detail, "executable") == 0,
                   "executables are told apart");

  ctui_wm_launcher_complete(&launcher, "cd ~/Pro");
  ctui_wm_launcher_add_zsh(&launcher, "cd ~/Pro",
                           "-default-\t1\t\t~/\tProjects\t\tQd\t\n");
  CTUI_TEST_ASSERT(launcher.cand_count == 1 &&
                       strcmp(launcher.cands[0].insert, "cd ~/Projects/") ==
                           0 &&
                       strcmp(launcher.cands[0].label, "Projects/") == 0,
                   "the -p prefix goes in front, the label stays short");
  ctui_wm_launcher_complete(&launcher, "echo $HO");
  ctui_wm_launcher_add_zsh(&launcher, "echo $HO", "p\t1\t$\t\tHOME\t\t\t\n");
  CTUI_TEST_ASSERT(launcher.cand_count == 1 &&
                       strcmp(launcher.cands[0].insert, "echo $HOME ") == 0,
                   "the kept part of the word ($IPREFIX) stays as typed");
  ctui_wm_launcher_complete(&launcher, "git log --pretty=");
  ctui_wm_launcher_add_zsh(
      &launcher, "git log --pretty=",
      "f\t1\t--pretty=\t\tformat\t\tS=:\tspecify own format\nbad row\n");
  CTUI_TEST_ASSERT(
      launcher.cand_count == 1 &&
          strcmp(launcher.cands[0].insert, "git log --pretty=format:") == 0,
      "--opt=value, and a malformed row is skipped");

  char arg[4096];
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(&launcher, "git log --pretty=", 0,
                                           arg,
                                           sizeof arg) == CTUI_WM_RUN_LINE &&
                       strcmp(arg, "git log --pretty=format:") == 0,
                   "Enter on a match runs the completed line");
  char out[4096];

  ctui_wm_launcher_complete(&launcher, "git c");
  ctui_wm_launcher_add_zsh(&launcher, "git c",
                           "-default-\t1\t\t\tcheckout\t\t\t\n"
                           "-default-\t1\t\t\tcheckout-index\t\t\t\n");
  CTUI_TEST_ASSERT(
      ctui_wm_launcher_tab(&launcher, "git c", -1, out, sizeof out) &&
          strcmp(out, "git checkout") == 0,
      "Tab: their common part (%s)", out);
  CTUI_TEST_ASSERT(ctui_wm_launcher_arg_start("  git c") == 4 &&
                       ctui_wm_launcher_arg_start("git") == -1 &&
                       ctui_wm_launcher_arg_start("ls My\\ ") == 3,
                   "arg_start: the last word, after leading blanks");
  ctui_wm_launcher_free(&launcher);
}

static void mkdirf(const char *rel) {
  char path[4200];
  snprintf(path, sizeof path, "%s/%s", g_dir, rel);
  mkdir(path, 0700);
}

static void write_text(const char *rel, const char *text) {
  char path[4200];
  snprintf(path, sizeof path, "%s/%s", g_dir, rel);
  FILE *file = fopen(path, "w");

  if (file) {
    fputs(text, file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
}

static void touch(const char *rel, int mode) {
  char path[4200];
  snprintf(path, sizeof path, "%s/%s", g_dir, rel);
  FILE *file = fopen(path, "w");

  if (file) {
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }

  chmod(path, (mode_t)mode);
}

/* asks z about line, returns the candidates for it in `launcher` */
static int ask(CTUI_WM_ZCOMP *z, CTUI_WM_LAUNCHER *launcher, const char *line) {
  if (ctui_wm_zcomp_ask(z, line) != 0 || ctui_wm_zcomp_wait(z, 5000) != 1) {
    return 0;
  }

  ctui_wm_launcher_complete(launcher, line);
  ctui_wm_launcher_add_zsh(launcher, line, z->rows);
  return z->answered && strcmp(z->line, line) == 0;
}

static void test_zsh(void) {
  if (system("command -v zsh >/dev/null 2>&1") != 0) {
    printf("  (no zsh: skipping the live part)\n");
    return;
  }

  mkdirf("home");
  mkdirf("home/Projects");
  mkdirf("home/My Stuff");
  touch("home/prog.sh", 0755);
  touch("home/notes.txt", 0644);
  touch("home/nasty\rid", 0644);
  char home[4200];
  char rc[4200];
  char cache[4200];

  snprintf(home, sizeof home, "%s/home", g_dir);
  snprintf(rc, sizeof rc, "%s/rc", g_dir);
  snprintf(cache, sizeof cache, "%s/cache", g_dir);
  setenv("HOME", home, 1);
  setenv("XDG_CACHE_HOME", cache, 1);

  /* a completion that takes 5 s: zsh reads $ZDOTDIR/.zshenv before our
   * rc, so an fpath entry there reaches compinit */
  mkdirf("rc");
  mkdirf("fns");
  char fpath_line[4400];

  snprintf(fpath_line, sizeof fpath_line, "fpath=(%s/fns $fpath)\n", g_dir);
  write_text("rc/.zshenv", fpath_line);
  write_text("fns/_slowcmd", "#compdef slowcmd\nsleep 5\ncompadd slowmatch\n");
  /* descriptions as a literal list, one of them a command substitution */
  char desc_fn[4600];

  snprintf(desc_fn, sizeof desc_fn,
           "#compdef desccmd\n"
           "compadd -d '(first\\ desc,$(touch %s/pwned) x)' alpha beta\n",
           g_dir);
  write_text("fns/_desccmd", desc_fn);

  CTUI_WM_ZCOMP z;
  CTUI_TEST_ASSERT(ctui_wm_zcomp_start(&z, rc, home) == 0, "zsh starts");
  CTUI_TEST_ASSERT(ctui_wm_zcomp_ask(&z, "ls ") == -1,
                   "no query before the rc has run");
  CTUI_TEST_ASSERT(ctui_wm_zcomp_wait(&z, 5000) == 1 && z.ready,
                   "the rc runs (compinit and all)");
  struct stat file_info;
  char dump[4400];

  snprintf(dump, sizeof dump, "%s/ctui-wm/zcompdump", cache);
  CTUI_TEST_ASSERT(stat(dump, &file_info) == 0,
                   "compinit's dump is in the cache");

  CTUI_WM_LAUNCHER launcher;
  ctui_wm_launcher_init(&launcher);
  launcher.zsh = 1;
  launcher.home = home;
  CTUI_TEST_ASSERT(ask(&z, &launcher, "ls Pro"), "an answer comes back");
  int dir = cand_index(&launcher, "Projects/");
  int prog = cand_index(&launcher, "prog.sh");

  CTUI_TEST_ASSERT(
      dir >= 0 && strcmp(launcher.cands[dir].insert, "ls Projects/") == 0,
      "a dir, relative to $HOME (%d candidates)", launcher.cand_count);
  CTUI_TEST_ASSERT(prog >= 0 && launcher.cands[prog].is_exec &&
                       strcmp(launcher.cands[prog].insert, "ls prog.sh ") == 0,
                   "case-insensitive, an executable");
  CTUI_TEST_ASSERT(ask(&z, &launcher, "cat My") && launcher.cand_count == 1 &&
                       strcmp(launcher.cands[0].insert, "cat My\\ Stuff/") == 0,
                   "the same zsh answers again; a space gets quoted (%s)",
                   launcher.cand_count ? launcher.cands[0].insert : "none");
  CTUI_TEST_ASSERT(
      ask(&z, &launcher, "echo $HO") && cand_index(&launcher, "HOME") >= 0 &&
          strcmp(launcher.cands[cand_index(&launcher, "HOME")].insert,
                 "echo $HOME ") == 0,
      "parameters");
  CTUI_TEST_ASSERT(ask(&z, &launcher, "setopt autoc") &&
                       cand_index(&launcher, "autocd") >= 0,
                   "a completion function of its own (setopt)");
  CTUI_TEST_ASSERT(
      ask(&z, &launcher, "print -") && cand_index(&launcher, "-n") >= 0 &&
          strstr(launcher.cands[cand_index(&launcher, "-n")].detail, "newline"),
      "options come with their descriptions (%s)",
      cand_index(&launcher, "-n") >= 0
          ? launcher.cands[cand_index(&launcher, "-n")].detail
          : "none");
  char pwned[4300];
  snprintf(pwned, sizeof pwned, "%s/pwned", g_dir);
  int alpha =
      ask(&z, &launcher, "desccmd ") ? cand_index(&launcher, "alpha") : -1;

  CTUI_TEST_ASSERT(
      alpha >= 0 && strcmp(launcher.cands[alpha].detail, "first desc") == 0 &&
          access(pwned, F_OK) != 0,
      "a (...) description list is split, never run (%s)",
      alpha >= 0 ? launcher.cands[alpha].detail : "none");
  CTUI_TEST_ASSERT(ask(&z, &launcher, "cat nothing-like-this") &&
                       launcher.cand_count == 0,
                   "no match: no rows");
  /* zsh quotes it itself ($'\r'); the launcher's own path tier, which
   * escapes with backslashes, drops it (launcher_test.c) */
  CTUI_TEST_ASSERT(ask(&z, &launcher, "cat nas") && launcher.cand_count == 1 &&
                       strcmp(launcher.cands[0].insert, "cat nasty$'\\r'id ") ==
                           0,
                   "a name with a control byte comes $'...'-quoted (%s)",
                   launcher.cand_count ? launcher.cands[0].insert : "none");
  CTUI_TEST_ASSERT(ctui_wm_zcomp_ask(&z, "cat x\rid ") == -1,
                   "a line with a control byte isn't sent to zsh");
  CTUI_TEST_ASSERT(ctui_wm_zcomp_ask(&z, "slowcmd ") == 0 &&
                       ctui_wm_zcomp_wait(&z, 300) == 0,
                   "a slow query keeps zsh busy");
  CTUI_TEST_ASSERT(ctui_wm_zcomp_ask(&z, "cat My") == 0 &&
                       ctui_wm_zcomp_wait(&z, 2000) == 1 &&
                       strcmp(z.line, "cat My") == 0 && strstr(z.rows, "Stuff"),
                   "a new query aborts a running one");
  /* an answer that's in but not read yet doesn't pass for the next */
  CTUI_TEST_ASSERT(ctui_wm_zcomp_ask(&z, "ls N") == 0, "ask");
  usleep(300 * 1000);
  CTUI_TEST_ASSERT(ctui_wm_zcomp_ask(&z, "ls ") == 0, "ask again");
  int answered = ctui_wm_zcomp_wait(&z, 5000) == 1;

  ctui_wm_launcher_complete(&launcher, "ls ");
  ctui_wm_launcher_add_zsh(&launcher, "ls ", z.rows);
  CTUI_TEST_ASSERT(answered && cand_index(&launcher, "notes.txt") >= 0 &&
                       cand_index(&launcher, "My Stuff/") >= 0,
                   "an empty word: everything");
  ctui_wm_launcher_free(&launcher);

  pid_t pid = z.pid;
  ctui_wm_zcomp_stop(&z);
  CTUI_TEST_ASSERT(z.fd < 0 && kill(pid, 0) != 0, "stop ends zsh");
  CTUI_TEST_ASSERT(ctui_wm_zcomp_ask(&z, "ls ") == -1 &&
                       ctui_wm_zcomp_read(&z) == -1,
                   "and it's not asked any more");
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }

  test_rows();
  test_zsh();
  char cmd[4200];

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
  if (system(cmd) != 0) {
    fprintf(stderr, "couldn't remove %s\n", g_dir);
  }

  return ctui_test_summary();
}
