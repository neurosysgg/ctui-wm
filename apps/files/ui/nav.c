/* ctui-files: moving around -- tabs, "Go to" with zsh completing the
 * folder, opening the selection, the places */
#define _GNU_SOURCE

#include "files_internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* tabs (Norton Commander style, in principle): each one a folder of its
 * own, the one shown in g_dir; saved on leaving it, loaded on coming back.
 * A row of them under the header once there are two. */
#define TABS_MAX 9
typedef struct {
  char path[PATH_MAX]; /* the folder (an archive's: arc and inner too) */
  char arc[PATH_MAX];
  char inner[PATH_MAX];
  char sel[NAME_MAX + 1]; /* the selected entry */
} FTAB;
static FTAB g_tabs[TABS_MAX];
int g_tab_count = 1, g_tab_cur;
static int g_tab_from[TABS_MAX + 1], g_tab_to[TABS_MAX + 1]; /* [count]: + */

/* --- tabs --- */

/* a tab's name: its folder's (or archive's), "~" for home */
static void tab_label(const FTAB *t, char *out, size_t cap) {
  const char *p = t->arc[0] ? t->arc : t->path;
  if (!strcmp(p, g_home)) {
    snprintf(out, cap, "~");
    return;
  }
  const char *base = strrchr(p, '/');
  snprintf(out, cap, "%s", base && base[1] ? base + 1 : "/");
}

/* the shown folder into t */
static void tab_save(FTAB *t) {
  snprintf(t->path, sizeof t->path, "%s", g_dir.path);
  snprintf(t->arc, sizeof t->arc, "%s", g_arc.file);
  snprintf(t->inner, sizeof t->inner, "%s", g_arc.inner);
  CTUI_WM_FILE *f = ctui_wm_files_ui_selected();
  snprintf(t->sel, sizeof t->sel, "%s", f ? f->name : "");
}

/* t shown (the nearest folder still there, if it went) */
static void tab_show(const FTAB *t) {
  g_dir.filter[0] = '\0';
  if (t->arc[0] && ctui_wm_files_ui_arc_open(t->arc) == 0) {
    if (t->inner[0] &&
        ctui_wm_files_ui_arc_go(t->inner, t->sel[0] ? t->sel : NULL) != 0) {
      ctui_wm_files_ui_arc_go("", NULL);
    }
    return;
  }
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", t->path);
  const char *sel = t->sel[0] ? t->sel : NULL;
  while (ctui_wm_files_ui_go(path, sel) != 0 && strcmp(path, "/")) {
    char *slash = strrchr(path, '/');
    slash[slash == path ? 1 : 0] = '\0';
    sel = NULL;
  }
}

void ctui_wm_files_ui_tab_switch(int i) {
  if (i < 0 || i >= g_tab_count || i == g_tab_cur) {
    return;
  }
  tab_save(&g_tabs[g_tab_cur]);
  g_tab_cur = i;
  tab_show(&g_tabs[i]);
}

/* the panes laid out again: the tab row came or went (ctui lays out on a
 * resize only); in the widgets' order, the frame's and header's first */
static void relayout(void) {
  for (int i = 0; i < g_files_app.count; i++) {
    ctui_widget_init(g_files_app.widgets[i], g_files_app.comp);
  }
}

/* a new tab after this one, on the same folder */
void ctui_wm_files_ui_tab_new(void) {
  if (g_tab_count >= TABS_MAX) {
    ctui_wm_files_ui_status("%d tabs at most", TABS_MAX);
    return;
  }
  tab_save(&g_tabs[g_tab_cur]);
  memmove(&g_tabs[g_tab_cur + 2], &g_tabs[g_tab_cur + 1],
          (size_t)(g_tab_count - g_tab_cur - 1) * sizeof *g_tabs);
  g_tabs[g_tab_cur + 1] = g_tabs[g_tab_cur];
  g_tab_count++;
  g_tab_cur++;
  relayout();
  ctui_wm_files_ui_status("tab %d: ctrl+w closes it, [ ] switch",
                          g_tab_cur + 1);
}

void ctui_wm_files_ui_tab_close(int i) {
  if (g_tab_count <= 1) {
    ctui_wm_files_ui_status("the last tab: q quits");
    return;
  }
  if (i < 0 || i >= g_tab_count) {
    return;
  }
  int was = g_tab_cur;
  if (i != was) {
    tab_save(&g_tabs[was]);
  }
  memmove(&g_tabs[i], &g_tabs[i + 1],
          (size_t)(g_tab_count - i - 1) * sizeof *g_tabs);
  g_tab_count--;
  relayout();
  if (i == was) { /* the one on its left (or right) comes up */
    g_tab_cur = i > 0 ? i - 1 : 0;
    tab_show(&g_tabs[g_tab_cur]);
  } else if (i < was) {
    g_tab_cur--;
  }
}

/* the tab row: " 1 docs │ 2 ~ │ + ", this one as a bar */
void ctui_wm_files_ui_tabs_draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  tab_save(&g_tabs[g_tab_cur]); /* its folder may have changed */
  int x = 1;
  for (int i = 0; i < g_tab_count; i++) {
    char label[NAME_MAX + 8], name[NAME_MAX + 1];
    tab_label(&g_tabs[i], name, sizeof name);
    snprintf(label, sizeof label, " %d %.24s ", i + 1, name);
    int w = ctui_utf8_width(label);
    if (x + w + 4 >= self->w) {
      break;
    }
    int cur = i == g_tab_cur;
    ctui_widget_puts(self, comp, 1, x, label, cur ? st->sel_fg : st->fg,
                     cur ? st->sel_bg : st->bg);
    g_tab_from[i] = x;
    g_tab_to[i] = x + w;
    x += w;
    ctui_widget_putc(self, comp, 1, x++, 0x2502, st->dim_fg, st->bg);
  }
  g_tab_from[g_tab_count] = x;
  g_tab_to[g_tab_count] = x + 3;
  ctui_widget_puts(self, comp, 1, x, " + ", st->dim_fg, st->bg);
}

/* a click on the tab row: which tab (count = the +), -1 none */
int ctui_wm_files_ui_tab_at(int col) {
  for (int i = 0; i <= g_tab_count; i++) {
    if (col >= g_tab_from[i] && col < g_tab_to[i]) {
      return i;
    }
  }
  return -1;
}

/* --- "Go to" (:), zsh completing the folder --- */

#define GO_ROWS 10 /* candidates shown at once */

/* "Go to" (files_internal.h); no zsh yet (fd 0 is our stdin) */
CTUI_WM_FILES_UI_GO g_go = {.z = {.fd = -1}};

/* the candidates for buf: zsh's once it answered this line, else the
 * launcher's own paths meanwhile; folders only */
static void go_refresh(void) {
  ctui_wm_files_goto_line(g_go.buf, g_dir.path, g_go.line, sizeof g_go.line);
  int zsh = g_go.watch && g_go.z.ready;
  int have = zsh && g_go.z.answered && !strcmp(g_go.z.line, g_go.line);
  if (zsh && !have && (!g_go.z.busy || strcmp(g_go.z.line, g_go.line))) {
    ctui_wm_zcomp_ask(&g_go.z, g_go.line);
  }
  g_go.l.zsh = have;
  g_go.l.now = (long)time(NULL);
  ctui_wm_launcher_complete(&g_go.l, g_go.line);
  if (have) {
    ctui_wm_launcher_add_zsh(&g_go.l, g_go.line, g_go.z.rows);
  }
  g_go.n = 0;
  for (int i = 0; i < g_go.l.cand_count && g_go.n < CTUI_WM_LAUNCHER_MAX; i++) {
    /* a folder, or what zsh completes with a '/' after it (~user) */
    const CTUI_WM_CAND *c = &g_go.l.cands[i];
    size_t il = c->insert ? strlen(c->insert) : 0;
    if (c->is_dir || (il && c->insert[il - 1] == '/')) {
      g_go.idx[g_go.n++] = i;
    }
  }
  if (g_go.sel >= g_go.n) {
    g_go.sel = g_go.n - 1;
  }
}

static int on_go_zsh(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  int r = ctui_wm_zcomp_read(&g_go.z);
  if (r < 0) { /* zsh is gone: the launcher's paths go on alone */
    ctui_io_unwatch(g_go.watch);
    g_go.watch = NULL;
    ctui_wm_zcomp_stop(&g_go.z);
  }
  if (g_go.open) {
    go_refresh(); /* takes the answer, or (once it's ready) asks */
    return 1;
  }
  return 0;
}

void ctui_wm_files_ui_go_open(void) {
  if (!g_go.l_ready) {
    ctui_wm_launcher_init(&g_go.l);
    g_go.l.home = g_home;
    g_go.l_ready = 1;
  }
  if (!g_go.zsh_tried) { /* one zsh for the app's life, in / */
    g_go.zsh_tried = 1;
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%.*s/files-zsh", PATH_MAX - 40,
             ctui_wm_runtime_dir()); /* its rc: the same for every one */
    if (ctui_wm_zcomp_start(&g_go.z, dir, "/") == 0) {
      g_go.watch = ctui_io_watch(g_go.z.fd, CTUI_IO_READ, &g_dlg_w, on_go_zsh);
    }
  }
  g_go.entry = (CTUI_ENTRY){.buf = g_go.buf,
                            .cap = sizeof g_go.buf,
                            .placeholder = "a folder",
                            .style = &g_sh.style};
  char text[PATH_MAX];
  size_t hl = strlen(g_home);
  const char *here = in_archive() ? "" : g_dir.path;
  if (hl > 1 && !strncmp(here, g_home, hl) && (here[hl] == '/' || !here[hl])) {
    snprintf(text, sizeof text, "~%s/", here + hl);
  } else {
    snprintf(text, sizeof text, "%s%s", here, strcmp(here, "/") ? "/" : "");
  }
  ctui_entry_set(&g_go.entry, text);
  g_go.sel = -1;
  g_go.scroll = 0;
  g_go.open = 1;
  go_refresh();
}

/* the box's text: the selected candidate's, else what's typed */
static void go_text(char *out, size_t cap) {
  if (g_go.sel >= 0 && g_go.sel < g_go.n) {
    ctui_wm_files_goto_text(g_go.l.cands[g_go.idx[g_go.sel]].insert, out, cap);
  } else {
    snprintf(out, cap, "%s", g_go.buf);
  }
}

static void go_accept(void) {
  char text[PATH_MAX], path[PATH_MAX];
  go_text(text, sizeof text);
  g_go.open = 0;
  if (ctui_wm_files_goto_resolve(text, in_archive() ? g_home : g_dir.path,
                                 g_home, path, sizeof path) != 0) {
    return;
  }
  struct stat st;
  if (stat(path, &st) != 0) {
    ctui_wm_files_ui_status("%s: %s", text, strerror(errno));
    return;
  }
  g_dir.filter[0] = '\0';
  if (S_ISDIR(st.st_mode)) {
    ctui_wm_files_ui_go(path, NULL);
    return;
  }
  /* a file: its folder, with it selected */
  char *slash = strrchr(path, '/');
  char name[NAME_MAX + 1];
  snprintf(name, sizeof name, "%s", slash + 1);
  slash[slash == path ? 1 : 0] = '\0';
  ctui_wm_files_ui_go(path, name);
}

/* Tab: the selected candidate, else what the candidates have in common
 * (zsh given a moment to answer first, as the launcher does) */
static void go_complete(void) {
  for (int tries = 0; g_go.watch && g_go.z.ready && tries < 25 &&
                      !(g_go.z.answered && !strcmp(g_go.z.line, g_go.line));
       tries++) {
    if (ctui_wm_zcomp_wait(&g_go.z, 20) < 0) {
      break;
    }
  }
  go_refresh();
  char out[PATH_MAX * 2], text[PATH_MAX];
  int sel = g_go.sel >= 0 && g_go.sel < g_go.n ? g_go.idx[g_go.sel] : -1;
  if (ctui_wm_launcher_tab(&g_go.l, g_go.line, sel, out, sizeof out)) {
    ctui_wm_files_goto_text(out, text, sizeof text);
    ctui_entry_set(&g_go.entry, text);
    g_go.sel = -1;
    go_refresh();
  }
}

int ctui_wm_files_ui_go_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  switch (kp->type) {
  case CTUI_KEY_ESC:
    g_go.open = 0;
    return 1;
  case CTUI_KEY_ENTER:
    go_accept();
    return 1;
  case CTUI_KEY_TAB:
    go_complete();
    return 1;
  case CTUI_KEY_UP:
    g_go.sel = g_go.sel < 0 ? g_go.n - 1 : g_go.sel - 1;
    return 1;
  case CTUI_KEY_DOWN:
    g_go.sel = g_go.sel + 1 < g_go.n ? g_go.sel + 1 : -1;
    return 1;
  default:
    if (ctui_entry_key(&g_go.entry, kp)) {
      g_go.sel = -1;
      go_refresh();
    }
    return 1;
  }
}

/* the box: over the list, the path on top, folders below */
void ctui_wm_files_ui_go_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  int w = self->w - 4 < 72 ? self->w - 4 : 72;
  int rows = g_go.n < GO_ROWS ? g_go.n : GO_ROWS;
  int h = 3 + (rows ? rows + 1 : 0);
  if (w < 20 || h + 2 > self->h) {
    return;
  }
  int x = (self->w - w) / 2, y = 2;
  if (g_go.sel >= 0 && g_go.sel < g_go.scroll) {
    g_go.scroll = g_go.sel;
  } else if (g_go.sel >= g_go.scroll + rows) {
    g_go.scroll = g_go.sel - rows + 1;
  }
  if (g_go.scroll > g_go.n - rows) {
    g_go.scroll = g_go.n - rows > 0 ? g_go.n - rows : 0;
  }
  for (int r = 0; r < h; r++) {
    for (int c = 0; c < w; c++) {
      uint32_t ch = ' ';
      if (r == 0 || r == h - 1 || (rows && r == 2)) {
        ch = c == 0       ? (r == 0       ? 0x256d
                             : r == h - 1 ? 0x2570
                                          : 0x251c)
             : c == w - 1 ? (r == 0       ? 0x256e
                             : r == h - 1 ? 0x256f
                                          : 0x2524)
                          : 0x2500;
      } else if (c == 0 || c == w - 1) {
        ch = 0x2502;
      }
      ctui_widget_putc(self, comp, y + r, x + c, ch, st->dim_fg, st->bg);
    }
  }
  ctui_widget_puts(self, comp, y, x + 2, " Go to ", st->title_fg, st->bg);
  ctui_entry_draw(self, comp, y + 1, x + 2, w - 4, &g_go.entry, g_go.sel < 0);
  for (int i = 0; i < rows; i++) {
    int k = g_go.scroll + i;
    const CTUI_WM_CAND *c = &g_go.l.cands[g_go.idx[k]];
    int sel = k == g_go.sel;
    for (int cc = 1; sel && cc < w - 1; cc++) {
      ctui_widget_putc(self, comp, y + 3 + i, x + cc, ' ', st->sel_fg,
                       st->sel_bg);
    }
    ctui_widget_puts_cut(self, comp, y + 3 + i, x + 2, c->label, w - 4,
                         sel ? st->sel_fg : st->fg, sel ? st->sel_bg : st->bg);
  }
  const char *hint =
      " tab complete \xc2\xb7 \xe2\x86\x91\xe2\x86\x93 pick \xc2\xb7 "
      "enter go \xc2\xb7 esc cancel ";
  int hw = ctui_utf8_width(hint);
  if (hw + 4 < w) {
    ctui_widget_puts(self, comp, y + h - 1, x + w - hw - 2, hint, st->dim_fg,
                     st->bg);
  }
}

/* --- opening --- */

void ctui_wm_files_ui_open_selected(void) {
  CTUI_WM_FILE *f = ctui_wm_files_ui_selected();
  if (!f) {
    return;
  }
  char path[PATH_MAX];
  if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0) {
    return;
  }
  if (in_archive()) {
    char member[PATH_MAX];
    ctui_wm_files_ui_arc_member(f->name, member, sizeof member);
    if (f->is_dir) {
      g_dir.filter[0] = '\0';
      ctui_wm_files_ui_arc_go(member, NULL);
      return;
    }
    char *one[] = {member};
    char **out = ctui_wm_files_ui_arc_extract(one, 1);
    if (!out) {
      return;
    }
    snprintf(path, sizeof path, "%s", out[0]);
    free(out[0]);
    free(out);
  } else if (f->is_dir) {
    g_dir.filter[0] = '\0';
    ctui_wm_files_ui_go(path, NULL);
    return;
  } else if (!g_choose && ctui_wm_files_arc_name(f->name) &&
             ctui_wm_files_ui_arc_open(path) == 0) {
    return;
  }
  ctui_wm_files_dnd_enable(&g_dnd, 0); /* a program may get the terminal */
  ctui_wm_files_ui_status(
      "%s %s",
      ctui_wm_appshell_open(&g_sh, path) == 0 ? "opened" : "can't open",
      f->name);
  ctui_wm_files_dnd_enable(&g_dnd, g_dnd_ok);
}

void ctui_wm_files_ui_edit_selected(void) {
  CTUI_WM_FILE *f = ctui_wm_files_ui_selected();
  if (!f || f->is_dir) {
    return;
  }
  char path[PATH_MAX];
  if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0) {
    return;
  }
  const char *ed = getenv("VISUAL");
  if (!ed || !*ed) {
    ed = getenv("EDITOR");
  }
  char *const argv[] = {(char *)(ed && *ed ? ed : "vi"), path, NULL};
  ctui_wm_files_dnd_enable(&g_dnd, 0);
  int rc = ctui_wm_appshell_terminal(&g_sh, g_dir.path, argv);
  ctui_wm_files_dnd_enable(&g_dnd, g_dnd_ok);
  ctui_wm_files_ui_status("%s%s %s", rc == 0 ? "" : "can't run ", argv[0],
                          f->name);
}

/* dir or a directory above it has a .git (a repo's or a worktree's) */
static int in_git_repo(const char *dir) {
  char p[PATH_MAX];
  snprintf(p, sizeof p, "%s", dir);
  for (;;) {
    char g[PATH_MAX + 8];
    struct stat st;
    int root = !strcmp(p, "/");
    snprintf(g, sizeof g, "%s/.git", root ? "" : p);
    if (lstat(g, &st) == 0) {
      return 1;
    }
    char *slash = strrchr(p, '/');
    if (root || !slash) {
      return 0;
    }
    slash[slash == p ? 1 : 0] = '\0';
  }
}

/* g: ctui-git on the selected folder, else the one shown (its repo) */
void ctui_wm_files_ui_git_here(void) {
  if (in_archive() || ctui_wm_files_ui_in_trash()) {
    ctui_wm_files_ui_status("not a folder on disk");
    return;
  }
  CTUI_WM_FILE *f = ctui_wm_files_ui_selected();
  char path[PATH_MAX];
  if (!f || !f->is_dir ||
      ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0 ||
      !in_git_repo(path)) {
    snprintf(path, sizeof path, "%s", g_dir.path);
  }
  if (!in_git_repo(path)) {
    ctui_wm_files_ui_status("not in a git repo");
    return;
  }
  char *const argv[] = {"ctui-git", path, NULL};
  ctui_wm_files_dnd_enable(&g_dnd, 0);
  int rc = ctui_wm_appshell_terminal(&g_sh, path, argv);
  ctui_wm_files_dnd_enable(&g_dnd, g_dnd_ok);
  if (rc != 0) {
    ctui_wm_files_ui_status("can't run ctui-git");
  }
}

void ctui_wm_files_ui_go_place(int i) {
  if (i >= 0 && i < g_places.count && g_places.items[i].path[0]) {
    g_dir.filter[0] = '\0';
    if (ctui_wm_files_ui_go(g_places.items[i].path, NULL) == 0) {
      g_focus = FOCUS_TABLE;
    }
  }
}
