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
typedef FILES_TAB FTAB;

/* --- tabs --- */

/* a tab's name: its folder's (or archive's), "~" for home */
static void tab_label(FILES_UI *ui, const FTAB *tab, char *out, size_t cap) {
  const char *cur = tab->arc[0] ? tab->arc : tab->path;
  if (!strcmp(cur, ui->home)) {
    snprintf(out, cap, "~");
    return;
  }

  const char *base = strrchr(cur, '/');
  snprintf(out, cap, "%s", base && base[1] ? base + 1 : "/");
}

/* the shown folder into `tab` */
static void tab_save(FILES_UI *ui, FTAB *tab) {
  snprintf(tab->path, sizeof tab->path, "%s", ui->dir.path);
  snprintf(tab->arc, sizeof tab->arc, "%s", ui->arc.file);
  snprintf(tab->inner, sizeof tab->inner, "%s", ui->arc.inner);
  CTUI_WM_FILE *file = ctui_wm_files_ui_selected(ui);

  snprintf(tab->sel, sizeof tab->sel, "%s", file ? file->name : "");
}

/* `tab` shown (the nearest folder still there, if it went) */
static void tab_show(FILES_UI *ui, const FTAB *tab) {
  ui->dir.filter[0] = '\0';
  if (tab->arc[0] && ctui_wm_files_ui_arc_open(ui, tab->arc) == 0) {
    if (tab->inner[0] &&
        ctui_wm_files_ui_arc_go(ui, tab->inner,
                                tab->sel[0] ? tab->sel : NULL) != 0) {
      ctui_wm_files_ui_arc_go(ui, "", NULL);
    }

    return;
  }

  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", tab->path);
  const char *sel = tab->sel[0] ? tab->sel : NULL;

  while (ctui_wm_files_ui_go(ui, path, sel) != 0 && strcmp(path, "/")) {
    char *slash = strrchr(path, '/');
    slash[slash == path ? 1 : 0] = '\0';
    sel = NULL;
  }
}

void ctui_wm_files_ui_tab_switch(FILES_UI *ui, int i) {
  if (i < 0 || i >= ui->tab_count || i == ui->tab_cur) {
    return;
  }

  tab_save(ui, &ui->tabs[ui->tab_cur]);
  ui->tab_cur = i;
  tab_show(ui, &ui->tabs[i]);
}

/* the panes laid out again: the tab row came or went (ctui lays out on a
 * resize only); in the widgets' order, the frame's and header's first */
static void relayout(FILES_UI *ui) {
  for (int i = 0; i < ui->app.count; i++) {
    ctui_widget_init(ui->app.widgets[i], ui->app.comp);
  }
}

/* a new tab after this one, on the same folder */
void ctui_wm_files_ui_tab_new(FILES_UI *ui) {
  if (ui->tab_count >= TABS_MAX) {
    ctui_wm_files_ui_status(ui, "%d tabs at most", TABS_MAX);
    return;
  }

  tab_save(ui, &ui->tabs[ui->tab_cur]);
  memmove(&ui->tabs[ui->tab_cur + 2], &ui->tabs[ui->tab_cur + 1],
          (size_t)(ui->tab_count - ui->tab_cur - 1) * sizeof *ui->tabs);
  ui->tabs[ui->tab_cur + 1] = ui->tabs[ui->tab_cur];
  ui->tab_count++;
  ui->tab_cur++;
  relayout(ui);
  ctui_wm_files_ui_status(ui, "tab %d: ctrl+w closes it, [ ] switch",
                          ui->tab_cur + 1);
}

void ctui_wm_files_ui_tab_close(FILES_UI *ui, int i) {
  if (ui->tab_count <= 1) {
    ctui_wm_files_ui_status(ui, "the last tab: q quits");
    return;
  }

  if (i < 0 || i >= ui->tab_count) {
    return;
  }

  int was = ui->tab_cur;
  if (i != was) {
    tab_save(ui, &ui->tabs[was]);
  }

  memmove(&ui->tabs[i], &ui->tabs[i + 1],
          (size_t)(ui->tab_count - i - 1) * sizeof *ui->tabs);
  ui->tab_count--;
  relayout(ui);

  if (i == was) {
    /* the one on its left (or right) comes up */
    ui->tab_cur = i > 0 ? i - 1 : 0;
    tab_show(ui, &ui->tabs[ui->tab_cur]);
  }

  else if (i < was) {
    ui->tab_cur--;
  }
}

/* the tab row: " 1 docs │ 2 ~ │ + ", this one as a bar; in the look 95's
 * tabs on the face, + a button */
void ctui_wm_files_ui_tabs_draw(FILES_UI *ui, CTUI_WIDGET *self,
                                CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  tab_save(ui, &ui->tabs[ui->tab_cur]); /* its folder may have changed */
  int look = ctui_wm_appshell_bar(self, 1, 0, self->w);
  int x = 1;

  for (int i = 0; i < ui->tab_count; i++) {
    char label[NAME_MAX + 8];
    char name[NAME_MAX + 1];

    tab_label(ui, &ui->tabs[i], name, sizeof name);
    snprintf(label, sizeof label, " %d %.24s ", i + 1, name);
    int w = ctui_utf8_width(label);

    if (x + w + 4 >= self->w) {
      break;
    }

    int cur = i == ui->tab_cur;
    if (look && ctui_wm_appshell_sheet_tab(self, 1, x, w + 1, cur,
                                           ui->tab_hover == i + 1)) {
      ctui_widget_puts(self, comp, 1, x, label, style->fg, style->bg);
    }

    else {
      ctui_widget_puts(self, comp, 1, x, label, cur ? style->sel_fg : style->fg,
                       cur ? style->sel_bg : style->bg);
    }

    ui->tab_from[i] = x;
    ui->tab_to[i] = x + w;
    x += w;
    ctui_widget_putc(self, comp, 1, x++, look ? ' ' : 0x2502, style->dim_fg,
                     style->bg);
  }

  ui->tab_from[ui->tab_count] = x;
  ui->tab_to[ui->tab_count] = x + 3;
  CTUI_CONTROL plus = {.kind = CTUI_CONTROL_BUTTON};
  int button = look && ctui_wm_appshell_control(&ui->sh, self, comp, 1, x, 3,
                                                &plus, style->bg);

  ctui_widget_puts(self, comp, 1, x, " + ", button ? style->fg : style->dim_fg,
                   style->bg);
}

/* a click on the tab row: which tab (count = the +), -1 none */
int ctui_wm_files_ui_tab_at(FILES_UI *ui, int col) {
  for (int i = 0; i <= ui->tab_count; i++) {
    if (col >= ui->tab_from[i] && col < ui->tab_to[i]) {
      return i;
    }
  }

  return -1;
}

/* --- "Go to" (:), zsh completing the folder --- */

#define GO_ROWS 10 /* candidates shown at once */

/* "Go to" (files_internal.h); no zsh yet (fd 0 is our stdin) */

/* the candidates for buf: zsh's once it answered this line, else the
 * launcher's own paths meanwhile; folders only */
static void go_refresh(FILES_UI *ui) {
  ctui_wm_files_goto_line(ui->go.buf, ui->dir.path, ui->go.line,
                          sizeof ui->go.line);
  int zsh = ui->go.watch && ui->go.z.ready;
  int have = zsh && ui->go.z.answered && !strcmp(ui->go.z.line, ui->go.line);

  if (zsh && !have && (!ui->go.z.busy || strcmp(ui->go.z.line, ui->go.line))) {
    ctui_wm_zcomp_ask(&ui->go.z, ui->go.line);
  }

  ui->go.l.zsh = have;
  ui->go.l.now = (long)time(NULL);
  ctui_wm_launcher_complete(&ui->go.l, ui->go.line);

  if (have) {
    ctui_wm_launcher_add_zsh(&ui->go.l, ui->go.line, ui->go.z.rows);
  }

  ui->go.n = 0;
  for (int i = 0; i < ui->go.l.cand_count && ui->go.n < CTUI_WM_LAUNCHER_MAX;
       i++) {
    /* a folder, or what zsh completes with a '/' after it (~user) */
    const CTUI_WM_CAND *cand = &ui->go.l.cands[i];
    size_t len = cand->insert ? strlen(cand->insert) : 0;

    if (cand->is_dir || (len && cand->insert[len - 1] == '/')) {
      ui->go.idx[ui->go.n++] = i;
    }
  }

  if (ui->go.sel >= ui->go.n) {
    ui->go.sel = ui->go.n - 1;
  }
}

static int on_go_zsh(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FILES_UI *ui = FILES_UI_OF(self, dlg_w);
  (void)event;
  int rc = ctui_wm_zcomp_read(&ui->go.z);

  if (rc < 0) {
    /* zsh is gone: the launcher's paths go on alone */
    ctui_io_unwatch(ui->go.watch);
    ui->go.watch = NULL;
    ctui_wm_zcomp_stop(&ui->go.z);
  }

  if (ui->go.open) {
    go_refresh(ui); /* takes the answer, or (once it's ready) asks */
    return 1;
  }

  return 0;
}

void ctui_wm_files_ui_go_open(FILES_UI *ui) {
  if (!ui->go.l_ready) {
    ctui_wm_launcher_init(&ui->go.l);
    ui->go.l.home = ui->home;
    ui->go.l_ready = 1;
  }

  if (!ui->go.zsh_tried) {
    /* one zsh for the app's life, in / */
    ui->go.zsh_tried = 1;
    char dir[PATH_MAX];

    snprintf(dir, sizeof dir, "%.*s/files-zsh", PATH_MAX - 40,
             ctui_wm_runtime_dir()); /* its rc: the same for every one */
    if (ctui_wm_zcomp_start(&ui->go.z, dir, "/") == 0) {
      ui->go.watch =
          ctui_io_watch(ui->go.z.fd, CTUI_IO_READ, &ui->dlg_w, on_go_zsh);
    }
  }

  ui->go.entry = (CTUI_ENTRY){.buf = ui->go.buf,
                              .cap = sizeof ui->go.buf,
                              .placeholder = "a folder",
                              .style = &ui->sh.style};
  char text[PATH_MAX];
  size_t len = strlen(ui->home);
  const char *here = in_archive(ui) ? "" : ui->dir.path;

  if (len > 1 && !strncmp(here, ui->home, len) &&
      (here[len] == '/' || !here[len])) {
    snprintf(text, sizeof text, "~%s/", here + len);
  }

  else {
    snprintf(text, sizeof text, "%s%s", here, strcmp(here, "/") ? "/" : "");
  }

  ctui_entry_set(&ui->go.entry, text);
  ui->go.sel = -1;
  ui->go.scroll = 0;
  ui->go.open = 1;
  go_refresh(ui);
}

/* the box's text: the selected candidate's, else what's typed */
static void go_text(FILES_UI *ui, char *out, size_t cap) {
  if (ui->go.sel >= 0 && ui->go.sel < ui->go.n) {
    ctui_wm_files_goto_text(ui->go.l.cands[ui->go.idx[ui->go.sel]].insert, out,
                            cap);
  }

  else {
    snprintf(out, cap, "%s", ui->go.buf);
  }
}

static void go_accept(FILES_UI *ui) {
  char text[PATH_MAX];
  char path[PATH_MAX];

  go_text(ui, text, sizeof text);
  ui->go.open = 0;

  if (ctui_wm_files_goto_resolve(text, in_archive(ui) ? ui->home : ui->dir.path,
                                 ui->home, path, sizeof path) != 0) {
    return;
  }

  struct stat file_info;
  if (stat(path, &file_info) != 0) {
    ctui_wm_files_ui_status(ui, "%s: %s", text, strerror(errno));
    return;
  }

  ui->dir.filter[0] = '\0';
  if (S_ISDIR(file_info.st_mode)) {
    ctui_wm_files_ui_go(ui, path, NULL);
    return;
  }

  /* a file: its folder, with it selected */
  char *slash = strrchr(path, '/');
  char name[NAME_MAX + 1];

  snprintf(name, sizeof name, "%s", slash + 1);
  slash[slash == path ? 1 : 0] = '\0';
  ctui_wm_files_ui_go(ui, path, name);
}

/* Tab: the selected candidate, else what the candidates have in common
 * (zsh given a moment to answer first, as the launcher does) */
static void go_complete(FILES_UI *ui) {
  for (int tries = 0;
       ui->go.watch && ui->go.z.ready && tries < 25 &&
       !(ui->go.z.answered && !strcmp(ui->go.z.line, ui->go.line));
       tries++) {
    if (ctui_wm_zcomp_wait(&ui->go.z, 20) < 0) {
      break;
    }
  }

  go_refresh(ui);
  char out[PATH_MAX * 2];
  char text[PATH_MAX];
  int sel =
      ui->go.sel >= 0 && ui->go.sel < ui->go.n ? ui->go.idx[ui->go.sel] : -1;

  if (ctui_wm_launcher_tab(&ui->go.l, ui->go.line, sel, out, sizeof out)) {
    ctui_wm_files_goto_text(out, text, sizeof text);
    ctui_entry_set(&ui->go.entry, text);
    ui->go.sel = -1;
    go_refresh(ui);
  }
}

int ctui_wm_files_ui_go_key(FILES_UI *ui,
                            const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  switch (keypress->type) {
  case CTUI_KEY_ESC:
    ui->go.open = 0;
    return 1;
  case CTUI_KEY_ENTER:
    go_accept(ui);
    return 1;
  case CTUI_KEY_TAB:
    go_complete(ui);
    return 1;
  case CTUI_KEY_UP:
    ui->go.sel = ui->go.sel < 0 ? ui->go.n - 1 : ui->go.sel - 1;
    return 1;
  case CTUI_KEY_DOWN:
    ui->go.sel = ui->go.sel + 1 < ui->go.n ? ui->go.sel + 1 : -1;
    return 1;
  default:
    if (ctui_entry_key(&ui->go.entry, keypress)) {
      ui->go.sel = -1;
      go_refresh(ui);
    }

    return 1;
  }
}

/* the box: over the list, the path on top, folders below (in the look a
 * window, the folders in a list box), the keys at the bottom */
void ctui_wm_files_ui_go_render(FILES_UI *ui, CTUI_WIDGET *self,
                                CTUI_COMPOSITOR *comp) {
  int w = self->w - 4 < 72 ? self->w - 4 : 72;
  int rows = ui->go.n < GO_ROWS ? ui->go.n : GO_ROWS;
  int h = 4 + (rows ? rows + 1 : 0);

  if (w < 20 || h + 2 > self->h) {
    return;
  }

  int x = (self->w - w) / 2;
  int y = 2;

  if (ui->go.sel >= 0 && ui->go.sel < ui->go.scroll) {
    ui->go.scroll = ui->go.sel;
  }

  else if (ui->go.sel >= ui->go.scroll + rows) {
    ui->go.scroll = ui->go.sel - rows + 1;
  }

  if (ui->go.scroll > ui->go.n - rows) {
    ui->go.scroll = ui->go.n - rows > 0 ? ui->go.n - rows : 0;
  }

  ctui_wm_appshell_box(&ui->sh, self, comp, y, x, w, h, "Go to",
                       "tab complete \xc2\xb7 \xe2\x86\x91\xe2\x86\x93 "
                       "pick \xc2\xb7 enter go \xc2\xb7 esc cancel");
  ctui_entry_draw(self, comp, y + 1, x + 2, w - 4, &ui->go.entry,
                  ui->go.sel < 0);
  int boxed = rows && ctui_wm_appshell_listbox(self, y + 3, x + 1, w - 2, rows);

  for (int i = 0; i < rows; i++) {
    int slot = ui->go.scroll + i;
    const CTUI_WM_CAND *cand = &ui->go.l.cands[ui->go.idx[slot]];

    ctui_wm_appshell_list_row(&ui->sh, self, comp, y + 3 + i, x + 1 + boxed,
                              w - 2 - 2 * boxed, cand->label,
                              slot == ui->go.sel);
  }
}

/* --- opening --- */

void ctui_wm_files_ui_open_selected(FILES_UI *ui) {
  CTUI_WM_FILE *file = ctui_wm_files_ui_selected(ui);
  if (!file) {
    return;
  }

  char path[PATH_MAX];
  if (ctui_wm_files_join(&ui->dir, file->name, path, sizeof path) != 0) {
    return;
  }

  if (in_archive(ui)) {
    char member[PATH_MAX];
    ctui_wm_files_ui_arc_member(ui, file->name, member, sizeof member);

    if (file->is_dir) {
      ui->dir.filter[0] = '\0';
      ctui_wm_files_ui_arc_go(ui, member, NULL);
      return;
    }

    char *one[] = {member};
    char **out = ctui_wm_files_ui_arc_extract(ui, one, 1);

    if (!out) {
      return;
    }

    snprintf(path, sizeof path, "%s", out[0]);
    free(out[0]);
    free(out);
  }

  else if (file->is_dir) {
    ui->dir.filter[0] = '\0';
    ctui_wm_files_ui_go(ui, path, NULL);
    return;
  }

  else if (!ui->choose && ctui_wm_files_arc_name(file->name) &&
           ctui_wm_files_ui_arc_open(ui, path) == 0) {
    return;
  }

  ctui_wm_files_dnd_enable(&ui->dnd, 0); /* a program may get the terminal */
  ctui_wm_files_ui_status(
      ui, "%s %s",
      ctui_wm_appshell_open(&ui->sh, path) == 0 ? "opened" : "can't open",
      file->name);
  ctui_wm_files_dnd_enable(&ui->dnd, ui->dnd_ok);
}

void ctui_wm_files_ui_edit_selected(FILES_UI *ui) {
  CTUI_WM_FILE *file = ctui_wm_files_ui_selected(ui);
  if (!file || file->is_dir) {
    return;
  }

  char path[PATH_MAX];
  if (ctui_wm_files_join(&ui->dir, file->name, path, sizeof path) != 0) {
    return;
  }

  const char *value = getenv("VISUAL");
  if (!value || !*value) {
    value = getenv("EDITOR");
  }

  char *const argv[] = {(char *)(value && *value ? value : "vi"), path, NULL};
  ctui_wm_files_dnd_enable(&ui->dnd, 0);
  int rc = ctui_wm_appshell_terminal(&ui->sh, ui->dir.path, argv);

  ctui_wm_files_dnd_enable(&ui->dnd, ui->dnd_ok);
  ctui_wm_files_ui_status(ui, "%s%s %s", rc == 0 ? "" : "can't run ", argv[0],
                          file->name);
}

/* dir or a directory above it has a .git (a repo's or a worktree's) */
static int in_git_repo(const char *dir) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", dir);

  for (;;) {
    char file_path[PATH_MAX + 8];
    struct stat file_info;
    int root = !strcmp(path, "/");

    snprintf(file_path, sizeof file_path, "%s/.git", root ? "" : path);
    if (lstat(file_path, &file_info) == 0) {
      return 1;
    }

    char *slash = strrchr(path, '/');
    if (root || !slash) {
      return 0;
    }

    slash[slash == path ? 1 : 0] = '\0';
  }
}

/* g: ctui-git on the selected folder, else the one shown (its repo) */
void ctui_wm_files_ui_git_here(FILES_UI *ui) {
  if (in_archive(ui) || ctui_wm_files_ui_in_trash(ui)) {
    ctui_wm_files_ui_status(ui, "not a folder on disk");
    return;
  }

  CTUI_WM_FILE *file = ctui_wm_files_ui_selected(ui);
  char path[PATH_MAX];

  if (!file || !file->is_dir ||
      ctui_wm_files_join(&ui->dir, file->name, path, sizeof path) != 0 ||
      !in_git_repo(path)) {
    snprintf(path, sizeof path, "%s", ui->dir.path);
  }

  if (!in_git_repo(path)) {
    ctui_wm_files_ui_status(ui, "not in a git repo");
    return;
  }

  char *const argv[] = {"ctui-git", path, NULL};
  ctui_wm_files_dnd_enable(&ui->dnd, 0);
  int rc = ctui_wm_appshell_terminal(&ui->sh, path, argv);

  ctui_wm_files_dnd_enable(&ui->dnd, ui->dnd_ok);
  if (rc != 0) {
    ctui_wm_files_ui_status(ui, "can't run ctui-git");
  }
}

void ctui_wm_files_ui_go_place(FILES_UI *ui, int i) {
  if (i >= 0 && i < ui->places.count && ui->places.items[i].search) {
    ctui_wm_files_ui_saved_run(ui, ui->places.items[i].search - 1);
    return;
  }

  if (i >= 0 && i < ui->places.count && ui->places.items[i].path[0]) {
    ui->dir.filter[0] = '\0';
    if (ctui_wm_files_ui_go(ui, ui->places.items[i].path, NULL) == 0) {
      ui->focus = FOCUS_TABLE;
    }
  }
}
