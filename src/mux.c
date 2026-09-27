#include "mux.h"

#include "ctui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup(const char *s) {
  if (!s) {
    return NULL;
  }
  size_t n = strlen(s) + 1;
  return memcpy(malloc(n), s, n);
}

const char *const ctui_wm_mux_layouts[] = {"halves", "stack", "55/27.5", "quad",
                                           NULL};

const char *ctui_wm_mux_layout_label(const char *name) {
  static const char *const LABELS[] = {"Halves", "Stack", "Two thirds",
                                       "Quarters"};
  for (int i = 0; name && ctui_wm_mux_layouts[i]; i++) {
    if (strcmp(name, ctui_wm_mux_layouts[i]) == 0) {
      return LABELS[i];
    }
  }
  return "Split";
}

static int json_int(const CTUI_WM_JSON *obj, const char *key) {
  return ctui_wm_json_int(ctui_wm_json_get(obj, key), 0);
}

static int is_strip(const CTUI_WM_JSON *win) {
  const char *v = ctui_wm_json_str(
      ctui_wm_json_get(ctui_wm_json_get(win, "user_vars"), CTUI_WM_STRIP_VAR),
      "");
  return strcmp(v, CTUI_WM_STRIP_VALUE) == 0;
}

static CTUI_WM_MUX_WINDOW *find_window(const CTUI_WM_MUX_TAB *t, int id) {
  for (int i = 0; i < t->window_count; i++) {
    if (t->windows[i].id == id) {
      return &t->windows[i];
    }
  }
  return NULL;
}

/* the window the user was last in: the active one unless that's the
 * strip, else the newest non-strip entry of kitty's focus history (which
 * lists previously active windows, oldest first) */
static int last_real_window(CTUI_WM_MUX_TAB *t, const CTUI_WM_JSON *tab,
                            int active) {
  if (active && active != t->strip) {
    return active;
  }
  const CTUI_WM_JSON *hist = ctui_wm_json_get(tab, "active_window_history");
  for (int i = hist ? hist->count - 1 : -1; i >= 0; i--) {
    int id = ctui_wm_json_int(&hist->items[i], 0);
    CTUI_WM_MUX_WINDOW *w = find_window(t, id);
    if (w && !w->is_strip) {
      return id;
    }
  }
  for (int i = 0; i < t->window_count; i++) {
    if (!t->windows[i].is_strip) {
      return t->windows[i].id;
    }
  }
  return 0;
}

/* --- tab group paths --- */

void ctui_wm_mux_groups_free(CTUI_WM_MUX_GROUP *g, int depth) {
  for (int i = 0; i < depth; i++) {
    free(g[i].name);
  }
  free(g);
}

/* name with %XX undone, n bytes of s */
static char *unescape(const char *s, size_t n) {
  char *out = malloc(n + 1), *o = out;
  for (size_t i = 0; i < n; i++) {
    if (s[i] == '%' && i + 2 < n && isxdigit((unsigned char)s[i + 1]) &&
        isxdigit((unsigned char)s[i + 2])) {
      char hex[3] = {s[i + 1], s[i + 2], '\0'};
      *o++ = (char)strtol(hex, NULL, 16);
      i += 2;
    } else {
      *o++ = s[i];
    }
  }
  *o = '\0';
  return out;
}

int ctui_wm_mux_groups_parse(const char *s, CTUI_WM_MUX_GROUP **out) {
  *out = NULL;
  int depth = 0, cap = 0;
  while (s && *s) {
    const char *end = strchr(s, '/');
    size_t n = end ? (size_t)(end - s) : strlen(s);
    int id, folded, used = 0;
    if (sscanf(s, "%d,%d,%n", &id, &folded, &used) == 2 && used > 0 &&
        (size_t)used <= n && id > 0) {
      if (depth == cap) {
        cap = cap ? cap * 2 : 4;
        *out = realloc(*out, (size_t)cap * sizeof **out);
      }
      (*out)[depth++] =
          (CTUI_WM_MUX_GROUP){.id = id,
                              .folded = folded != 0,
                              .name = unescape(s + used, n - (size_t)used)};
    }
    s = end ? end + 1 : NULL;
  }
  return depth;
}

char *ctui_wm_mux_groups_format(const CTUI_WM_MUX_GROUP *g, int depth) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, "", 0);
  for (int i = 0; i < depth; i++) {
    ctui_wm_buf_printf(&b, "%s%d,%d,", i ? "/" : "", g[i].id,
                       g[i].folded ? 1 : 0);
    for (const char *c = g[i].name ? g[i].name : ""; *c; c++) {
      if (*c == '%' || *c == ',' || *c == '/') {
        ctui_wm_buf_printf(&b, "%%%02X", (unsigned char)*c);
      } else {
        ctui_wm_buf_add(&b, c, 1);
      }
    }
  }
  return b.s ? b.s : dup("");
}

static CTUI_WM_MUX_GROUP *groups_dup(const CTUI_WM_MUX_GROUP *g, int depth) {
  CTUI_WM_MUX_GROUP *out = malloc((size_t)(depth ? depth : 1) * sizeof *out);
  for (int i = 0; i < depth; i++) {
    out[i] = g[i];
    out[i].name = dup(g[i].name ? g[i].name : "");
  }
  return out;
}

static void from_tabs(CTUI_WM_MUX *mux, const CTUI_WM_JSON *tabs);

/* window_id's place in the tab's "groups" (kitty's layout order, which a
 * move_window swap changes; "windows" keeps the order they were made) */
static int group_pos(const CTUI_WM_JSON *tab, int window_id) {
  const CTUI_WM_JSON *groups = ctui_wm_json_get(tab, "groups");
  int pos = 0;
  for (int i = 0;
       groups && groups->type == CTUI_WM_JSON_ARRAY && i < groups->count; i++) {
    const CTUI_WM_JSON *wins = ctui_wm_json_get(&groups->items[i], "windows");
    for (int j = 0; wins && wins->type == CTUI_WM_JSON_ARRAY && j < wins->count;
         j++, pos++) {
      if (ctui_wm_json_int(&wins->items[j], 0) == window_id) {
        return pos;
      }
    }
  }
  return 1 << 20; /* not listed: after the rest, as they came */
}

/* t's windows in layout order, so panes count (super+N, the strip) the way
 * they sit on screen */
static void order_by_groups(CTUI_WM_MUX_TAB *t, const CTUI_WM_JSON *tab) {
  for (int i = 1; i < t->window_count; i++) { /* insertion: stable, few */
    CTUI_WM_MUX_WINDOW w = t->windows[i];
    int p = group_pos(tab, w.id), j = i;
    while (j > 0 && group_pos(tab, t->windows[j - 1].id) > p) {
      t->windows[j] = t->windows[j - 1];
      j--;
    }
    t->windows[j] = w;
  }
}

int ctui_wm_mux_from_ls(CTUI_WM_MUX *mux, CTUI_WM_JSON *ls) {
  memset(mux, 0, sizeof(*mux));
  const CTUI_WM_JSON *tabs = ls && ls->type == CTUI_WM_JSON_ARRAY && ls->count
                                 ? ctui_wm_json_get(&ls->items[0], "tabs")
                                 : NULL;
  int ok = tabs && tabs->type == CTUI_WM_JSON_ARRAY;
  if (ok) {
    from_tabs(mux, tabs);
  }
  ctui_wm_json_free(ls);
  return ok ? 0 : -1;
}

static void from_tabs(CTUI_WM_MUX *mux, const CTUI_WM_JSON *tabs) {
  const CTUI_WM_JSON *strip_cmdline = NULL;
  mux->tabs =
      calloc((size_t)(tabs->count ? tabs->count : 1), sizeof(*mux->tabs));
  mux->tab_count = tabs->count;
  for (int i = 0; i < tabs->count; i++) {
    const CTUI_WM_JSON *tab = &tabs->items[i];
    CTUI_WM_MUX_TAB *t = &mux->tabs[i];
    t->id = json_int(tab, "id");
    t->is_active = ctui_wm_json_bool(ctui_wm_json_get(tab, "is_active"), 0);

    const CTUI_WM_JSON *wins = ctui_wm_json_get(tab, "windows");
    int n = wins && wins->type == CTUI_WM_JSON_ARRAY ? wins->count : 0;
    t->windows = calloc((size_t)(n ? n : 1), sizeof(*t->windows));
    t->window_count = n;
    int active = 0;
    const CTUI_WM_JSON *strip_win = NULL;
    int strip_top = 0;
    for (int j = 0; j < n; j++) {
      const CTUI_WM_JSON *win = &wins->items[j];
      CTUI_WM_MUX_WINDOW *w = &t->windows[j];
      w->id = json_int(win, "id");
      w->is_strip = is_strip(win);
      /* kitty flags the active window of every tab while the panel has
       * keyboard focus; only the visible tab's counts */
      w->is_focused = t->is_active &&
                      ctui_wm_json_bool(ctui_wm_json_get(win, "is_focused"), 0);
      mux->focused |= w->is_focused;
      w->lines = json_int(win, "lines");
      w->title = dup(ctui_wm_json_str(ctui_wm_json_get(win, "title"), ""));
      w->cwd = dup(ctui_wm_json_str(ctui_wm_json_get(win, "cwd"), NULL));
      double at = ctui_wm_json_num(ctui_wm_json_get(win, "last_focused_at"), 0);
      if (!w->is_strip && at > t->focused_at) {
        t->focused_at = at;
      }
      if (ctui_wm_json_bool(ctui_wm_json_get(win, "is_active"), 0)) {
        active = w->id;
      }
      if (!w->is_strip) {
        t->panes++;
      }
      if (w->is_strip) {
        /* two strips in a tab (a repair racing the first): the one on
         * top is the tab's, the other closes itself (tabstrip.c) */
        int top = 0;
        ctui_wm_mux_split_of(tab, w->id, &top);
        t->strips++;
        if (!strip_win || (top && !strip_top)) {
          strip_win = win;
          strip_top = top;
          t->strip = w->id;
          t->strip_top = top;
        }
      }
    }
    order_by_groups(t, tab);
    if (strip_win) {
      const CTUI_WM_JSON *win = strip_win;
      const char *panes =
          ctui_wm_json_str(ctui_wm_json_get(ctui_wm_json_get(win, "user_vars"),
                                            CTUI_WM_PANES_VAR),
                           "");
      t->panes_folded = panes[0] == '1';
      const char *comma = strchr(panes, ',');
      const char *name = comma ? strchr(comma + 1, ',') : NULL;
      t->panes_layout =
          comma ? name ? unescape(comma + 1, (size_t)(name - comma - 1))
                       : dup(comma + 1)
                : dup("");
      t->panes_name = dup(name ? name + 1 : "");
      t->depth = ctui_wm_mux_groups_parse(
          ctui_wm_json_str(ctui_wm_json_get(ctui_wm_json_get(win, "user_vars"),
                                            CTUI_WM_GROUP_VAR),
                           ""),
          &t->groups);
      const CTUI_WM_JSON *cmd = ctui_wm_json_get(win, "cmdline");
      if (cmd && cmd->type == CTUI_WM_JSON_ARRAY && cmd->count) {
        strip_cmdline = cmd;
      }
    }
    if (!t->panes_layout) {
      t->panes_layout = dup("");
      t->panes_name = dup("");
    }
    t->last = last_real_window(t, tab, active);
    CTUI_WM_MUX_WINDOW *last = find_window(t, t->last);
    t->title = dup(last ? last->title
                        : ctui_wm_json_str(ctui_wm_json_get(tab, "title"), ""));
  }
  if (strip_cmdline) {
    mux->strip_argv =
        calloc((size_t)strip_cmdline->count + 1, sizeof(*mux->strip_argv));
    for (int i = 0; i < strip_cmdline->count; i++) {
      mux->strip_argv[i] = dup(ctui_wm_json_str(&strip_cmdline->items[i], ""));
    }
  }
}

int ctui_wm_mux_load(CTUI_WM_MUX *mux, const CTUI_WM_KITTY *k) {
  CTUI_WM_JSON *ls = ctui_wm_kitty_ls(k);
  if (!ls) {
    memset(mux, 0, sizeof(*mux));
    return -1;
  }
  return ctui_wm_mux_from_ls(mux, ls);
}

void ctui_wm_mux_free(CTUI_WM_MUX *mux) {
  for (int i = 0; i < mux->tab_count; i++) {
    for (int j = 0; j < mux->tabs[i].window_count; j++) {
      free(mux->tabs[i].windows[j].title);
      free(mux->tabs[i].windows[j].cwd);
    }
    free(mux->tabs[i].windows);
    free(mux->tabs[i].title);
    free(mux->tabs[i].panes_layout);
    free(mux->tabs[i].panes_name);
    ctui_wm_mux_groups_free(mux->tabs[i].groups, mux->tabs[i].depth);
  }
  free(mux->tabs);
  for (int i = 0; mux->strip_argv && mux->strip_argv[i]; i++) {
    free(mux->strip_argv[i]);
  }
  free(mux->strip_argv);
  memset(mux, 0, sizeof(*mux));
}

CTUI_WM_MUX_TAB *ctui_wm_mux_active_tab(const CTUI_WM_MUX *mux) {
  for (int i = 0; i < mux->tab_count; i++) {
    if (mux->tabs[i].is_active) {
      return &mux->tabs[i];
    }
  }
  return NULL;
}

CTUI_WM_MUX_TAB *ctui_wm_mux_tab_of(const CTUI_WM_MUX *mux, int window_id) {
  for (int i = 0; i < mux->tab_count; i++) {
    if (find_window(&mux->tabs[i], window_id)) {
      return &mux->tabs[i];
    }
  }
  return NULL;
}

CTUI_WM_MUX_WINDOW *ctui_wm_mux_window(const CTUI_WM_MUX *mux, int window_id) {
  CTUI_WM_MUX_TAB *t = ctui_wm_mux_tab_of(mux, window_id);
  return t ? find_window(t, window_id) : NULL;
}

CTUI_WM_MUX_WINDOW *ctui_wm_mux_focused(const CTUI_WM_MUX *mux) {
  for (int i = 0; i < mux->tab_count; i++) {
    for (int j = 0; j < mux->tabs[i].window_count; j++) {
      if (mux->tabs[i].windows[j].is_focused) {
        return &mux->tabs[i].windows[j];
      }
    }
  }
  CTUI_WM_MUX_TAB *t = ctui_wm_mux_active_tab(mux);
  return t ? find_window(t, t->last) : NULL;
}

/* --- actions --- */

int ctui_wm_mux_new_tab(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                        const char *cwd, const char *cmd) {
  if (!mux->strip_argv || !mux->strip_argv[0]) {
    ctui_log(E_ERR, "[CTUI_WM:MUX] - new tab: no strip to clone\n");
    return -1;
  }

  if (!cwd) {
    CTUI_WM_MUX_WINDOW *f = ctui_wm_mux_focused(mux);
    cwd = f && !f->is_strip ? f->cwd : NULL;
  }
  /* the strip itself stays in kitty's cwd (it writes ctui.log there); it
   * hands the shell's cwd (and command) on via the environment */
  char cwd_env[4200];
  CTUI_WM_BUF cmd_env = {0};
  const char *env[3] = {NULL};
  int n = 0;
  snprintf(cwd_env, sizeof cwd_env, "CTUI_WM_SHELL_CWD=%s", cwd ? cwd : "");
  if (cwd) {
    env[n++] = cwd_env;
  }
  if (cmd) {
    ctui_wm_buf_printf(&cmd_env, "CTUI_WM_SHELL_CMD=%s", cmd);
    env[n++] = cmd_env.s;
  }

  /* no strip --var here: the watcher signals tagged strips right away, so
   * the strip tags itself once its SIGUSR1 handler is in place. The group
   * var is fine: a new tab joins the active one's groups */
  CTUI_WM_MUX_TAB *at = ctui_wm_mux_active_tab(mux);
  CTUI_WM_BUF group = {0};
  if (at && at->depth) {
    char *path = ctui_wm_mux_groups_format(at->groups, at->depth);
    ctui_wm_buf_printf(&group, "%s=%s", CTUI_WM_GROUP_VAR, path);
    free(path);
  }
  CTUI_WM_LAUNCH spec = {.type = "tab",
                         /* kitty appends tabs; one in a group goes right
                          * after ours, or the group would be split */
                         .location = group.s ? "after" : NULL,
                         .var = group.s,
                         .env = n ? env : NULL,
                         .args = (const char *const *)mux->strip_argv};
  int rc = ctui_wm_kitty_launch(k, &spec) > 0 ? 0 : -1;
  free(cmd_env.s);
  free(group.s);
  return rc;
}

int ctui_wm_mux_repairer(const CTUI_WM_MUX *mux) {
  int id = 0;
  for (int i = 0; i < mux->tab_count; i++) {
    int s = mux->tabs[i].strip;
    if (s && (!id || s < id)) {
      id = s;
    }
  }
  return id;
}

int ctui_wm_mux_add_strip(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                          int tab_id, int next_to) {
  if (!mux->strip_argv || !mux->strip_argv[0]) {
    return -1;
  }
  const char *env[] = {"CTUI_WM_STRIP_REPAIR=1", NULL};
  /* keep_focus off: move_to_screen_edge acts on the tab's active window,
   * and the strip hands focus back once it's in place */
  CTUI_WM_LAUNCH spec = {.tab = tab_id,
                         .location = "hsplit",
                         .next_to = next_to,
                         .env = env,
                         .args = (const char *const *)mux->strip_argv};
  return ctui_wm_kitty_launch(k, &spec);
}

int ctui_wm_mux_focus_tab(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                          int tab_id) {
  for (int i = 0; i < mux->tab_count; i++) {
    const CTUI_WM_MUX_TAB *t = &mux->tabs[i];
    if (t->id != tab_id) {
      continue;
    }
    if (t->last) {
      /* focusing a window switches to its tab as well */
      return ctui_wm_kitty_match(k, "focus-window", "id", t->last, 0);
    }
    return ctui_wm_kitty_match(k, "focus-tab", "id", tab_id, 0);
  }
  return -1;
}

int ctui_wm_mux_pane(const CTUI_WM_MUX_TAB *t, int n) {
  for (int j = 0; t && n > 0 && j < t->window_count; j++) {
    if (!t->windows[j].is_strip && --n == 0) {
      return t->windows[j].id;
    }
  }
  return 0;
}

static int split(const CTUI_WM_KITTY *k, int next_to, const char *location,
                 double bias, const char *cwd) {
  CTUI_WM_LAUNCH spec = {.location = location,
                         .bias = bias,
                         .next_to = next_to,
                         .keep_focus = 1,
                         .cwd = cwd};
  return ctui_wm_kitty_launch(k, &spec);
}

int ctui_wm_mux_layout(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                       const char *name) {
  CTUI_WM_MUX_WINDOW *w = ctui_wm_mux_focused(mux);
  if (!w || w->is_strip) {
    ctui_logf(E_WRN, "[CTUI_WM:MUX] - layout %s: no window to split\n", name);
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:MUX] - layout %s on window %d @ tick %d\n", name,
            w->id, ctui_tick_advance());
  /* bias = the new window's share of the split, in % */
  if (strcmp(name, "halves") == 0) {
    return split(k, w->id, "vsplit", 50, w->cwd) > 0 ? 0 : -1;
  }
  if (strcmp(name, "stack") == 0) {
    return split(k, w->id, "hsplit", 50, w->cwd) > 0 ? 0 : -1;
  }
  if (strcmp(name, "55/27.5") == 0) {
    return split(k, w->id, "vsplit", 100.0 / 3, w->cwd) > 0 ? 0 : -1;
  }
  if (strcmp(name, "quad") == 0) {
    int right = split(k, w->id, "vsplit", 50, w->cwd);
    if (right < 0 || split(k, w->id, "hsplit", 50, w->cwd) < 0 ||
        split(k, right, "hsplit", 50, w->cwd) < 0) {
      return -1;
    }
    return 0;
  }
  ctui_logf(E_WRN, "[CTUI_WM:MUX] - unknown layout \"%s\"\n", name);
  return -1;
}

const char *ctui_wm_mux_panes_label(const CTUI_WM_MUX_TAB *tab) {
  return tab->panes_name && *tab->panes_name
             ? tab->panes_name
             : ctui_wm_mux_layout_label(tab->panes_layout);
}

int ctui_wm_mux_set_panes(const CTUI_WM_KITTY *k, const CTUI_WM_MUX_TAB *tab,
                          const char *layout, int folded, const char *name) {
  if (!tab || !tab->strip) {
    return -1;
  }
  if (folded < 0) {
    folded = !tab->panes_folded;
  }
  CTUI_WM_BUF var = {0};
  ctui_wm_buf_printf(&var, "%s=%d,%s,%s", CTUI_WM_PANES_VAR, folded,
                     layout ? layout : tab->panes_layout,
                     name ? name : tab->panes_name);
  int rc = ctui_wm_kitty_set_var(k, tab->strip, var.s);
  free(var.s);
  return rc;
}

int ctui_wm_mux_rename_tab(const CTUI_WM_KITTY *k, const CTUI_WM_MUX_TAB *tab,
                           const char *name) {
  if (!tab) {
    return -1;
  }
  if (tab->panes >= 2) {
    return ctui_wm_mux_set_panes(k, tab, NULL, tab->panes_folded, name);
  }
  if (!tab->last) {
    return -1;
  }
  char match[32];
  snprintf(match, sizeof match, "id:%d", tab->last);
  /* no title: back to the program's own */
  CTUI_WM_KITTY_FIELD f[] = {CTUI_WM_KF_STR("match", match),
                             CTUI_WM_KF_BOOL("temporary", 0),
                             CTUI_WM_KF_STR("title", name)};
  CTUI_WM_JSON *data = NULL;
  int rc = ctui_wm_kitty_send(k, "set-window-title", f, *name ? 3 : 2, &data);
  ctui_wm_json_free(data);
  return rc;
}

const char *ctui_wm_mux_tab_name(const CTUI_WM_MUX_TAB *tab) {
  return tab->panes >= 2 ? ctui_wm_mux_panes_label(tab) : tab->title;
}

/* s cut to CTUI_WM_MUX_SUMMARY_COLS columns, quoted */
static void quote_cut(CTUI_WM_BUF *out, const char *s) {
  size_t n = ctui_utf8_prefix(s, CTUI_WM_MUX_SUMMARY_COLS, NULL);
  char *cut = malloc(n + 1);
  memcpy(cut, s, n);
  cut[n] = '\0';
  ctui_wm_json_quote(out, cut);
  free(cut);
}

void ctui_wm_mux_summary(const CTUI_WM_MUX *mux, CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "[", 1);
  int sent = 0;
  for (int i = 0; i < mux->tab_count; i++) {
    const CTUI_WM_MUX_TAB *t = &mux->tabs[i];
    const CTUI_WM_MUX_TAB *prev = i ? &mux->tabs[i - 1] : NULL;
    /* the groups this tab enters: those it doesn't share with the last */
    int same = 0;
    while (prev && same < t->depth && same < prev->depth &&
           prev->groups[same].id == t->groups[same].id) {
      same++;
    }
    int hidden = 0; /* inside a folded group */
    for (int d = 0; d < t->depth; d++) {
      if (d >= same && !hidden) {
        int count = 0;
        while (i + count < mux->tab_count && mux->tabs[i + count].depth > d &&
               mux->tabs[i + count].groups[d].id == t->groups[d].id) {
          count++;
        }
        ctui_wm_buf_printf(out, "%s{\"group\":%d,\"name\":", sent++ ? "," : "",
                           t->groups[d].id);
        quote_cut(out, t->groups[d].name ? t->groups[d].name : "");
        ctui_wm_buf_printf(out, ",\"depth\":%d,\"folded\":%s,\"count\":%d}", d,
                           t->groups[d].folded ? "true" : "false", count);
      }
      hidden |= t->groups[d].folded;
    }
    if (hidden && !t->is_active) {
      continue;
    }
    ctui_wm_buf_printf(out, "%s{\"tab\":%d,\"title\":", sent++ ? "," : "",
                       t->id);
    quote_cut(out, ctui_wm_mux_tab_name(t));
    ctui_wm_buf_printf(out,
                       ",\"depth\":%d,\"panes\":%d,\"folded\":%s,"
                       "\"active\":%s}",
                       t->depth, t->panes,
                       t->panes >= 2 && t->panes_folded ? "true" : "false",
                       t->is_active ? "true" : "false");
    /* a split tab: its panes below it, as a group's tabs (folded: the one
     * you're in) */
    for (int j = 0; t->panes >= 2 && j < t->window_count; j++) {
      const CTUI_WM_MUX_WINDOW *w = &t->windows[j];
      if (w->is_strip ||
          (t->panes_folded && !(t->is_active && w->id == t->last))) {
        continue;
      }
      ctui_wm_buf_printf(out, ",{\"tab\":%d,\"window\":%d,\"title\":", t->id,
                         w->id);
      quote_cut(out, w->title ? w->title : "");
      ctui_wm_buf_printf(out, ",\"depth\":%d,\"active\":%s}", t->depth + 1,
                         t->is_active && w->id == t->last ? "true" : "false");
    }
  }
  ctui_wm_buf_add(out, "]", 1);
}

/* --- arranging a tab's windows --- */

int ctui_wm_mux_arrange_plan(const char *name, int n, CTUI_WM_MUX_CELL *cells,
                             int cap, double *bias) {
  /* the anchor's cell has no parent */
  static const CTUI_WM_MUX_CELL SIDE[] = {{-1, 0}, {0, 1}};
  static const CTUI_WM_MUX_CELL STACK[] = {{-1, 0}, {0, 0}};
  /* (A|B) with A over C and B over D: quarters */
  static const CTUI_WM_MUX_CELL QUAD[] = {{-1, 0}, {0, 1}, {0, 0}, {1, 0}};
  const CTUI_WM_MUX_CELL *own;
  int count = 2;
  *bias = 0;
  if (strcmp(name, "halves") == 0) {
    own = SIDE;
  } else if (strcmp(name, "stack") == 0) {
    own = STACK;
  } else if (strcmp(name, "55/27.5") == 0) {
    own = SIDE;
    *bias = 200.0 / 3;
  } else if (strcmp(name, "quad") == 0) {
    own = QUAD;
    count = 4;
  } else {
    return -1;
  }
  int total = n > count ? n : count;
  if (total > cap) {
    return -1;
  }
  for (int i = 0; i < total; i++) {
    cells[i] = i < count ? own[i] : (CTUI_WM_MUX_CELL){i - 1, 0};
  }
  return total;
}

static int group_of(const CTUI_WM_JSON *tab, int window_id) {
  const CTUI_WM_JSON *groups = ctui_wm_json_get(tab, "groups");
  for (int i = 0; groups && i < groups->count; i++) {
    const CTUI_WM_JSON *wins = ctui_wm_json_get(&groups->items[i], "windows");
    for (int j = 0; wins && j < wins->count; j++) {
      if (ctui_wm_json_int(&wins->items[j], 0) == window_id) {
        return json_int(&groups->items[i], "id");
      }
    }
  }
  return 0;
}

static int is_leaf(const CTUI_WM_JSON *v, int group) {
  return v && v->type == CTUI_WM_JSON_NUMBER && ctui_wm_json_int(v, 0) == group;
}

/* the pair holding group as a direct child, both children present */
static const CTUI_WM_JSON *pair_of(const CTUI_WM_JSON *pair, int group) {
  if (!pair || pair->type != CTUI_WM_JSON_OBJECT) {
    return NULL;
  }
  const CTUI_WM_JSON *one = ctui_wm_json_get(pair, "one");
  const CTUI_WM_JSON *two = ctui_wm_json_get(pair, "two");
  if ((is_leaf(one, group) || is_leaf(two, group)) && one && two) {
    return pair;
  }
  const CTUI_WM_JSON *in = pair_of(one, group);
  return in ? in : pair_of(two, group);
}

int ctui_wm_mux_split_of(const CTUI_WM_JSON *tab, int window_id, int *top) {
  *top = 0;
  int group = group_of(tab, window_id);
  const CTUI_WM_JSON *root =
      ctui_wm_json_get(ctui_wm_json_get(tab, "layout_state"), "pairs");
  const CTUI_WM_JSON *pair = group ? pair_of(root, group) : NULL;
  if (!pair) {
    return -1;
  }
  int horizontal = ctui_wm_json_bool(ctui_wm_json_get(pair, "horizontal"), 1);
  *top = pair == root && !horizontal &&
         is_leaf(ctui_wm_json_get(pair, "one"), group);
  return horizontal;
}

/* window_id's split in tab tab_id as kitty has it now (see
 * ctui_wm_mux_split_of()); -2 if kitty didn't answer */
static int split_now(const CTUI_WM_KITTY *k, int tab_id, int window_id,
                     int *top) {
  CTUI_WM_JSON *ls = ctui_wm_kitty_ls(k);
  const CTUI_WM_JSON *tabs = ls && ls->type == CTUI_WM_JSON_ARRAY && ls->count
                                 ? ctui_wm_json_get(&ls->items[0], "tabs")
                                 : NULL;
  int rc = -2;
  for (int i = 0; tabs && i < tabs->count; i++) {
    if (json_int(&tabs->items[i], "id") == tab_id) {
      rc = ctui_wm_mux_split_of(&tabs->items[i], window_id, top);
    }
  }
  ctui_wm_json_free(ls);
  return rc;
}

/* moves window_id to tab `target` ("new", "id:N"), the tab on screen
 * staying the one on screen */
static int move_window(const CTUI_WM_KITTY *k, int window_id,
                       const char *target) {
  char match[32];
  snprintf(match, sizeof match, "id:%d", window_id);
  CTUI_WM_KITTY_FIELD f[] = {CTUI_WM_KF_STR("match", match),
                             CTUI_WM_KF_STR("target_tab", target),
                             CTUI_WM_KF_BOOL("stay_in_tab", 1)};
  return ctui_wm_kitty_send(k, "detach-window", f, 3, NULL);
}

/* a layout action on window_id: they act on the tab's active window */
static int layout_do(const CTUI_WM_KITTY *k, int window_id,
                     const char *action) {
  if (ctui_wm_kitty_match(k, "focus-window", "id", window_id, 1) != 0) {
    return -1;
  }
  return ctui_wm_kitty_action(k, window_id, action);
}

#define MUX_ARRANGE_MAX 32

int ctui_wm_mux_arrange(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                        const char *name) {
  CTUI_WM_MUX_TAB *tab = ctui_wm_mux_active_tab(mux);
  CTUI_WM_MUX_WINDOW *anchor = tab ? find_window(tab, tab->last) : NULL;
  CTUI_WM_MUX_WINDOW *f = ctui_wm_mux_focused(mux);
  if (f && !f->is_strip && tab && find_window(tab, f->id)) {
    anchor = f;
  }
  if (!anchor) {
    ctui_logf(E_WRN, "[CTUI_WM:MUX] - arrange %s: no window to arrange\n",
              name);
    return -1;
  }
  int ids[MUX_ARRANGE_MAX], n = 0;
  ids[n++] = anchor->id;
  for (int i = 0; i < tab->window_count && n < MUX_ARRANGE_MAX; i++) {
    const CTUI_WM_MUX_WINDOW *w = &tab->windows[i];
    if (!w->is_strip && w->id != anchor->id) {
      ids[n++] = w->id;
    }
  }
  CTUI_WM_MUX_CELL cells[MUX_ARRANGE_MAX];
  double bias;
  int count = ctui_wm_mux_arrange_plan(name, n, cells, MUX_ARRANGE_MAX, &bias);
  if (count < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MUX] - unknown layout \"%s\"\n", name);
    return -1;
  }
  ctui_logf(E_INF,
            "[CTUI_WM:MUX] - arrange tab %d as %s: %d window(s) @ tick %d\n",
            tab->id, name, n, ctui_tick_advance());

  /* the strip shows the tab as its panes under the layout's name; set
   * first, so the tab changes below have its strip draw it */
  ctui_wm_mux_set_panes(k, tab, name, tab->panes_folded, NULL);

  /* everything but the anchor out of the way: the tab is the strip over
   * the anchor now, whatever the splits were */
  for (int i = 1; i < n; i++) {
    if (move_window(k, ids[i], "new") != 0) {
      return -1;
    }
  }
  char home[32];
  snprintf(home, sizeof home, "id:%d", tab->id);
  for (int i = 1; i < count; i++) {
    int parent = ids[cells[i].parent];
    const char *location = cells[i].horizontal ? "vsplit" : "hsplit";
    if (i >= n) {
      /* a cell with no window for it: a new shell */
      ids[i] = split(k, parent, location, 50, anchor->cwd);
      if (ids[i] < 0) {
        return -1;
      }
      continue;
    }
    /* a window comes back split off the tab's active one, along kitty's
     * default axis ("split_axis", maybe "auto"): turn it if that's wrong */
    int top;
    if (ctui_wm_kitty_match(k, "focus-window", "id", parent, 1) != 0 ||
        move_window(k, ids[i], home) != 0) {
      return -1;
    }
    int horizontal = split_now(k, tab->id, ids[i], &top);
    if (horizontal == -2) {
      return -1;
    }
    if (horizontal != cells[i].horizontal &&
        layout_do(k, ids[i], "layout_action rotate 90") != 0) {
      return -1;
    }
  }
  if (bias > 0) {
    char action[48];
    snprintf(action, sizeof action, "layout_action bias %d", (int)bias);
    layout_do(k, ids[0], action);
  }
  /* the strip stays on top unless it wasn't there to begin with */
  int top = 1;
  if (tab->strip && split_now(k, tab->id, tab->strip, &top) != -2 && !top) {
    layout_do(k, tab->strip, "layout_action move_to_screen_edge top");
  }
  return ctui_wm_kitty_match(k, "focus-window", "id", ids[0], 1);
}

/* --- tab groups: planning and applying --- */

static int active_index(const CTUI_WM_MUX *mux) {
  for (int i = 0; i < mux->tab_count; i++) {
    if (mux->tabs[i].is_active) {
      return i;
    }
  }
  return -1;
}

/* a plan that changes nothing yet: every tab's path copied */
static void plan_start(const CTUI_WM_MUX *mux, CTUI_WM_MUX_REGROUP *r) {
  r->count = mux->tab_count;
  r->move = 0;
  r->paths = calloc((size_t)(r->count ? r->count : 1), sizeof *r->paths);
  r->depths = calloc((size_t)(r->count ? r->count : 1), sizeof *r->depths);
  for (int i = 0; i < r->count; i++) {
    r->paths[i] = groups_dup(mux->tabs[i].groups, mux->tabs[i].depth);
    r->depths[i] = mux->tabs[i].depth;
  }
}

/* tab i's path becomes the first depth entries of from */
static void plan_set(CTUI_WM_MUX_REGROUP *r, int i,
                     const CTUI_WM_MUX_GROUP *from, int depth) {
  CTUI_WM_MUX_GROUP *g = groups_dup(from, depth);
  ctui_wm_mux_groups_free(r->paths[i], r->depths[i]);
  r->paths[i] = g;
  r->depths[i] = depth;
}

void ctui_wm_mux_regroup_free(CTUI_WM_MUX_REGROUP *r) {
  for (int i = 0; i < r->count; i++) {
    ctui_wm_mux_groups_free(r->paths[i], r->depths[i]);
  }
  free(r->paths);
  free(r->depths);
  memset(r, 0, sizeof *r);
}

static int common_depth(const CTUI_WM_MUX_TAB *a, const CTUI_WM_MUX_TAB *b) {
  int c = 0;
  while (c < a->depth && c < b->depth && a->groups[c].id == b->groups[c].id) {
    c++;
  }
  return c;
}

int ctui_wm_mux_plan_group_left(const CTUI_WM_MUX *mux,
                                CTUI_WM_MUX_REGROUP *r) {
  memset(r, 0, sizeof *r);
  int i = active_index(mux);
  if (i < 1 || !mux->tabs[i].strip || !mux->tabs[i - 1].strip) {
    return -1;
  }
  const CTUI_WM_MUX_TAB *a = &mux->tabs[i], *l = &mux->tabs[i - 1];
  int c = common_depth(a, l);
  plan_start(mux, r);
  if (l->depth > c) {
    /* the left one is in a group we're not in: join it (its outermost
     * such group; the next call goes one level deeper) */
    plan_set(r, i, l->groups, c + 1);
  } else if (a->depth > c) {
    /* we're first in a group the left one isn't in: it joins ours */
    plan_set(r, i - 1, a->groups, c + 1);
  } else {
    /* side by side: a new group around the two */
    int id = 0;
    for (int t = 0; t < mux->tab_count; t++) {
      for (int d = 0; d < mux->tabs[t].depth; d++) {
        id = mux->tabs[t].groups[d].id > id ? mux->tabs[t].groups[d].id : id;
      }
    }
    CTUI_WM_MUX_GROUP *g = groups_dup(a->groups, a->depth);
    g = realloc(g, (size_t)(a->depth + 1) * sizeof *g);
    char name[32];
    snprintf(name, sizeof name, "Group %d", id + 1);
    g[a->depth] = (CTUI_WM_MUX_GROUP){.id = id + 1, .name = dup(name)};
    plan_set(r, i, g, a->depth + 1);
    plan_set(r, i - 1, g, a->depth + 1);
    ctui_wm_mux_groups_free(g, a->depth + 1);
  }
  return 0;
}

int ctui_wm_mux_plan_ungroup(const CTUI_WM_MUX *mux, CTUI_WM_MUX_REGROUP *r) {
  memset(r, 0, sizeof *r);
  int i = active_index(mux);
  if (i < 0 || !mux->tabs[i].depth || !mux->tabs[i].strip) {
    return -1;
  }
  const CTUI_WM_MUX_TAB *a = &mux->tabs[i];
  int level = a->depth - 1, id = a->groups[level].id;
  /* the run of the group around us */
  int end = i;
  while (end + 1 < mux->tab_count && mux->tabs[end + 1].depth > level &&
         mux->tabs[end + 1].groups[level].id == id) {
    end++;
  }
  int start = i;
  while (start > 0 && mux->tabs[start - 1].depth > level &&
         mux->tabs[start - 1].groups[level].id == id) {
    start--;
  }
  plan_start(mux, r);
  plan_set(r, i, a->groups, level);
  /* out of the middle: past the group's end, so it stays one run */
  r->move = i > start && i < end ? end - i : 0;
  return 0;
}

/* every tab with group_id in its path: that entry folded to fold (-1:
 * toggled), taken out (dissolve) or renamed (name) */
static int plan_each(const CTUI_WM_MUX *mux, int group_id,
                     CTUI_WM_MUX_REGROUP *r, int fold, int dissolve,
                     const char *name) {
  memset(r, 0, sizeof *r);
  int found = 0, to = fold;
  plan_start(mux, r);
  for (int t = 0; t < r->count; t++) {
    for (int d = 0; d < r->depths[t]; d++) {
      CTUI_WM_MUX_GROUP *g = &r->paths[t][d];
      if (g->id != group_id) {
        continue;
      }
      if (!found && to < 0) {
        to = !g->folded;
      }
      found = 1;
      if (dissolve) {
        free(g->name);
        memmove(g, g + 1, (size_t)(r->depths[t] - d - 1) * sizeof *g);
        r->depths[t]--;
      } else if (name) {
        free(g->name);
        g->name = dup(name);
      } else {
        g->folded = to;
      }
      break;
    }
  }
  if (!found) {
    ctui_wm_mux_regroup_free(r);
    return -1;
  }
  return 0;
}

int ctui_wm_mux_plan_fold(const CTUI_WM_MUX *mux, int group_id, int fold,
                          CTUI_WM_MUX_REGROUP *r) {
  return plan_each(mux, group_id, r, fold, 0, NULL);
}

int ctui_wm_mux_plan_dissolve(const CTUI_WM_MUX *mux, int group_id,
                              CTUI_WM_MUX_REGROUP *r) {
  return plan_each(mux, group_id, r, 0, 1, NULL);
}

int ctui_wm_mux_plan_rename(const CTUI_WM_MUX *mux, int group_id,
                            const char *name, CTUI_WM_MUX_REGROUP *r) {
  memset(r, 0, sizeof *r);
  if (!name || !*name) {
    return -1;
  }
  return plan_each(mux, group_id, r, 0, 0, name);
}

int ctui_wm_mux_innermost_group(const CTUI_WM_MUX *mux) {
  int i = active_index(mux);
  return i >= 0 && mux->tabs[i].depth
             ? mux->tabs[i].groups[mux->tabs[i].depth - 1].id
             : 0;
}

/* tab i's item among its siblings at level (the depth of their parent):
 * the tab alone when that's its depth, else its whole group at level --
 * the run of tabs [*s, *e] */
static void item_run(const CTUI_WM_MUX *mux, int i, int level, int *s, int *e) {
  *s = *e = i;
  if (mux->tabs[i].depth <= level) {
    return;
  }
  int id = mux->tabs[i].groups[level].id;
  while (*s > 0 && mux->tabs[*s - 1].depth > level &&
         mux->tabs[*s - 1].groups[level].id == id) {
    (*s)--;
  }
  while (*e + 1 < mux->tab_count && mux->tabs[*e + 1].depth > level &&
         mux->tabs[*e + 1].groups[level].id == id) {
    (*e)++;
  }
}

/* tab j sits in the same parent as a group at level whose first tab is
 * g: the same path above level */
static int same_parent(const CTUI_WM_MUX *mux, int j, int g, int level) {
  if (mux->tabs[j].depth < level) {
    return 0;
  }
  for (int d = 0; d < level; d++) {
    if (mux->tabs[j].groups[d].id != mux->tabs[g].groups[d].id) {
      return 0;
    }
  }
  return 1;
}

/* the item at [s, e] (a tab at level, or a group at level) moved past
 * its neighbour in the same parent: the two runs */
static int plan_move_run(const CTUI_WM_MUX *mux, int s, int e, int level,
                         int dir, int *a0, int *a1, int *b1) {
  int ns, ne;
  int n = dir < 0 ? s - 1 : e + 1;
  if (!dir || n < 0 || n >= mux->tab_count || !same_parent(mux, n, s, level)) {
    return -1; /* first (last) in its parent: nowhere to go */
  }
  item_run(mux, n, level, &ns, &ne);
  *a0 = dir < 0 ? ns : s;
  *a1 = dir < 0 ? s : ns;
  *b1 = (dir < 0 ? e : ne) + 1;
  return 0;
}

int ctui_wm_mux_plan_move_group(const CTUI_WM_MUX *mux, int group_id, int dir,
                                int *a0, int *a1, int *b1) {
  int g = -1, level = -1;
  for (int t = 0; g < 0 && t < mux->tab_count; t++) {
    for (int d = 0; d < mux->tabs[t].depth; d++) {
      if (mux->tabs[t].groups[d].id == group_id) {
        g = t;
        level = d;
        break;
      }
    }
  }
  if (g < 0 || !dir) {
    return -1;
  }
  int gs, ge;
  item_run(mux, g, level, &gs, &ge);
  return plan_move_run(mux, gs, ge, level, dir, a0, a1, b1);
}

int ctui_wm_mux_regroup_apply(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                              const CTUI_WM_MUX_REGROUP *r) {
  int rc = 0;
  for (int i = 0; i < r->count && i < mux->tab_count; i++) {
    const CTUI_WM_MUX_TAB *t = &mux->tabs[i];
    char *was = ctui_wm_mux_groups_format(t->groups, t->depth);
    char *now = ctui_wm_mux_groups_format(r->paths[i], r->depths[i]);
    if (strcmp(was, now) != 0 && t->strip) {
      CTUI_WM_BUF var = {0};
      ctui_wm_buf_printf(&var, "%s=%s", CTUI_WM_GROUP_VAR, now);
      rc |= ctui_wm_kitty_set_var(k, t->strip, var.s);
      free(var.s);
    }
    free(was);
    free(now);
  }
  int i = active_index(mux);
  for (int m = 0; m < r->move && i >= 0 && mux->tabs[i].last; m++) {
    rc |= ctui_wm_kitty_action(k, mux->tabs[i].last, "move_tab_forward");
  }
  return rc ? -1 : 0;
}

static int plan_apply(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                      CTUI_WM_MUX_REGROUP *r, int planned) {
  if (planned != 0) {
    return -1;
  }
  int rc = ctui_wm_mux_regroup_apply(k, mux, r);
  ctui_wm_mux_regroup_free(r);
  return rc;
}

int ctui_wm_mux_group_left(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux) {
  CTUI_WM_MUX_REGROUP r;
  return plan_apply(k, mux, &r, ctui_wm_mux_plan_group_left(mux, &r));
}

int ctui_wm_mux_ungroup(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux) {
  CTUI_WM_MUX_REGROUP r;
  return plan_apply(k, mux, &r, ctui_wm_mux_plan_ungroup(mux, &r));
}

int ctui_wm_mux_fold(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                     int group_id, int fold) {
  CTUI_WM_MUX_REGROUP r;
  return plan_apply(k, mux, &r, ctui_wm_mux_plan_fold(mux, group_id, fold, &r));
}

int ctui_wm_mux_dissolve(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                         int group_id) {
  CTUI_WM_MUX_REGROUP r;
  return plan_apply(k, mux, &r, ctui_wm_mux_plan_dissolve(mux, group_id, &r));
}

int ctui_wm_mux_rename(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                       int group_id, const char *name) {
  CTUI_WM_MUX_REGROUP r;
  return plan_apply(k, mux, &r,
                    ctui_wm_mux_plan_rename(mux, group_id, name, &r));
}

/* moves tab t `by` places (negative: left); kitty only moves the active
 * tab, so it's switched to first */
static int move_tab_by(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                       const CTUI_WM_MUX_TAB *t, int by) {
  int w = t->last ? t->last : t->strip;
  int rc = ctui_wm_mux_focus_tab(k, mux, t->id);
  for (int m = 0; m < (by < 0 ? -by : by) && w; m++) {
    rc |= ctui_wm_kitty_action(
        k, w, by < 0 ? "move_tab_backward" : "move_tab_forward");
  }
  return rc;
}

int ctui_wm_mux_plan_move_tab(const CTUI_WM_MUX *mux, int tab_id, int dir,
                              int *a0, int *a1, int *b1) {
  for (int i = 0; i < mux->tab_count; i++) {
    if (mux->tabs[i].id == tab_id) {
      return plan_move_run(mux, i, i, mux->tabs[i].depth, dir, a0, a1, b1);
    }
  }
  return -1;
}

/* swaps the neighbouring runs [a0, a1) and [a1, b1) in kitty */
static int move_runs(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux, int a0,
                     int a1, int b1);

int ctui_wm_mux_move_tab(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                         int tab_id, int dir) {
  int a0, a1, b1;
  if (ctui_wm_mux_plan_move_tab(mux, tab_id, dir, &a0, &a1, &b1) != 0) {
    return -1;
  }
  return move_runs(k, mux, a0, a1, b1);
}

int ctui_wm_mux_move_group(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                           int group_id, int dir) {
  int a0, a1, b1;
  if (ctui_wm_mux_plan_move_group(mux, group_id, dir, &a0, &a1, &b1) != 0) {
    return -1;
  }
  return move_runs(k, mux, a0, a1, b1);
}

static int move_runs(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux, int a0,
                     int a1, int b1) {
  /* the two neighbouring runs swap: the smaller one steps across the
   * other a tab at a time (as many moves either way, fewer switches) */
  int la = a1 - a0, lb = b1 - a1, rc = 0;
  if (lb <= la) {
    for (int j = 0; j < lb; j++) { /* leftmost first, each back by la */
      rc |= move_tab_by(k, mux, &mux->tabs[a1 + j], -la);
    }
  } else {
    for (int j = la - 1; j >= 0; j--) { /* rightmost first, on by lb */
      rc |= move_tab_by(k, mux, &mux->tabs[a0 + j], lb);
    }
  }
  const CTUI_WM_MUX_TAB *was = ctui_wm_mux_active_tab(mux);
  if (was) {
    rc |= ctui_wm_mux_focus_tab(k, mux, was->id);
  }
  return rc ? -1 : 0;
}

/* --- groups and split tabs alike --- */

const CTUI_WM_MUX_TAB *ctui_wm_mux_group_target(const CTUI_WM_MUX *mux,
                                                int group_id) {
  const CTUI_WM_MUX_TAB *best = NULL;
  for (int i = 0; i < mux->tab_count; i++) {
    const CTUI_WM_MUX_TAB *t = &mux->tabs[i];
    int in = 0;
    for (int d = 0; d < t->depth; d++) {
      in |= t->groups[d].id == group_id;
    }
    if (in && (!best || t->focused_at > best->focused_at)) {
      best = t;
    }
  }
  return best;
}

int ctui_wm_mux_unsplit(const CTUI_WM_KITTY *k, const CTUI_WM_MUX *mux,
                        int tab_id) {
  const CTUI_WM_MUX_TAB *t = NULL;
  for (int i = 0; i < mux->tab_count; i++) {
    t = mux->tabs[i].id == tab_id ? &mux->tabs[i] : t;
  }
  if (!t || t->panes < 2 || !mux->strip_argv || !mux->strip_argv[0]) {
    return -1;
  }
  CTUI_WM_BUF group = {0};
  if (t->depth) {
    char *path = ctui_wm_mux_groups_format(t->groups, t->depth);
    ctui_wm_buf_printf(&group, "%s=%s", CTUI_WM_GROUP_VAR, path);
    free(path);
  }
  const char *env[] = {CTUI_WM_STRIP_ADOPT "=1", NULL};
  int rc = 0, first = ctui_wm_mux_pane(t, 1);
  /* the last pane first: each new tab lands right after ours, so they
   * end up in the panes' order */
  for (int j = t->window_count - 1; j >= 0; j--) {
    const CTUI_WM_MUX_WINDOW *w = &t->windows[j];
    if (w->is_strip || w->id == first) {
      continue;
    }
    /* the new tab goes right after the active one: ours. It's switched
     * to: a moved window lands beside the strip, and the layout action
     * putting the strip back on top only works in the tab on screen */
    if (ctui_wm_mux_focus_tab(k, mux, tab_id) != 0) {
      rc = -1;
      break;
    }
    CTUI_WM_LAUNCH spec = {.type = "tab",
                           .location = "after",
                           .var = group.s,
                           .env = env,
                           .args = (const char *const *)mux->strip_argv};
    int strip = ctui_wm_kitty_launch(k, &spec);
    CTUI_WM_MUX now;
    if (strip <= 0 || ctui_wm_mux_load(&now, k) != 0) {
      rc = -1;
      continue;
    }
    const CTUI_WM_MUX_TAB *into = ctui_wm_mux_tab_of(&now, strip);
    char target[32];
    snprintf(target, sizeof target, "id:%d", into ? into->id : 0);
    if (!into || move_window(k, w->id, target) != 0 ||
        layout_do(k, strip, "layout_action move_to_screen_edge top") != 0) {
      rc = -1;
    }
    ctui_wm_mux_free(&now);
  }
  free(group.s);
  rc |= ctui_wm_mux_focus_tab(k, mux, tab_id);
  return rc ? -1 : 0;
}

/* in the pair tree under node: whether group is there, and whether it's
 * on the tree's top edge (in the first child of every stack on the way) */
static int find_top(const CTUI_WM_JSON *node, int group, int *top) {
  if (is_leaf(node, group)) {
    *top = 1;
    return 1;
  }
  if (!node || node->type != CTUI_WM_JSON_OBJECT) {
    return 0;
  }
  int stacked = !ctui_wm_json_bool(ctui_wm_json_get(node, "horizontal"), 1);
  if (find_top(ctui_wm_json_get(node, "one"), group, top)) {
    return 1;
  }
  if (find_top(ctui_wm_json_get(node, "two"), group, top)) {
    *top &= !stacked;
    return 1;
  }
  return 0;
}

int ctui_wm_mux_at_top(const CTUI_WM_JSON *tab, int window_id) {
  int group = group_of(tab, window_id);
  const CTUI_WM_JSON *root =
      ctui_wm_json_get(ctui_wm_json_get(tab, "layout_state"), "pairs");
  /* the root is the strip over the rest: the panes' top is the rest's */
  const CTUI_WM_JSON *rest = ctui_wm_json_get(root, "two");
  int top = 0;
  return group && find_top(rest, group, &top) && top;
}

int ctui_wm_mux_move_pane(const CTUI_WM_KITTY *k, const char *dir) {
  CTUI_WM_JSON *ls = ctui_wm_kitty_ls(k);
  const CTUI_WM_JSON *tabs = ls && ls->type == CTUI_WM_JSON_ARRAY && ls->count
                                 ? ctui_wm_json_get(&ls->items[0], "tabs")
                                 : NULL;
  int rc = -1;
  for (int i = 0; tabs && i < tabs->count; i++) {
    const CTUI_WM_JSON *tab = &tabs->items[i];
    if (!ctui_wm_json_bool(ctui_wm_json_get(tab, "is_active"), 0)) {
      continue;
    }
    const CTUI_WM_JSON *wins = ctui_wm_json_get(tab, "windows");
    for (int j = 0; wins && j < wins->count; j++) {
      const CTUI_WM_JSON *w = &wins->items[j];
      int id = json_int(w, "id");
      if (!ctui_wm_json_bool(ctui_wm_json_get(w, "is_active"), 0) ||
          is_strip(w) ||
          (strcmp(dir, "top") == 0 && ctui_wm_mux_at_top(tab, id))) {
        continue;
      }
      char action[32];
      snprintf(action, sizeof action, "move_window %s", dir);
      rc = ctui_wm_kitty_action(k, id, action);
    }
  }
  ctui_wm_json_free(ls);
  return rc;
}
