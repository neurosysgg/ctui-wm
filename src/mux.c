#include "mux.h"

#include "ctui.h"

#include <stdlib.h>
#include <string.h>

static char *dup(const char *s) {
  if (!s) {
    return NULL;
  }
  size_t n = strlen(s) + 1;
  return memcpy(malloc(n), s, n);
}

const char *const ctui_wm_mux_layouts[] = {"halves", "stack", "55/27.5",
                                           "quad", NULL};

static int json_int(const CTUI_WM_JSON *obj, const char *key) {
  return (int)ctui_wm_json_num(ctui_wm_json_get(obj, key), 0);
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
    int id = (int)ctui_wm_json_num(&hist->items[i], 0);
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

static void from_tabs(CTUI_WM_MUX *mux, const CTUI_WM_JSON *tabs);

int ctui_wm_mux_from_ls(CTUI_WM_MUX *mux, CTUI_WM_JSON *ls) {
  memset(mux, 0, sizeof(*mux));
  const CTUI_WM_JSON *tabs =
      ls && ls->type == CTUI_WM_JSON_ARRAY && ls->count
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
  mux->tabs = calloc((size_t)(tabs->count ? tabs->count : 1),
                     sizeof(*mux->tabs));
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
    for (int j = 0; j < n; j++) {
      const CTUI_WM_JSON *win = &wins->items[j];
      CTUI_WM_MUX_WINDOW *w = &t->windows[j];
      w->id = json_int(win, "id");
      w->is_strip = is_strip(win);
      /* kitty flags the active window of every tab while the panel has
       * keyboard focus; only the visible tab's counts */
      w->is_focused =
          t->is_active &&
          ctui_wm_json_bool(ctui_wm_json_get(win, "is_focused"), 0);
      w->lines = json_int(win, "lines");
      w->title = dup(ctui_wm_json_str(ctui_wm_json_get(win, "title"), ""));
      w->cwd = dup(ctui_wm_json_str(ctui_wm_json_get(win, "cwd"), NULL));
      if (ctui_wm_json_bool(ctui_wm_json_get(win, "is_active"), 0)) {
        active = w->id;
      }
      if (w->is_strip) {
        t->strip = w->id;
        const CTUI_WM_JSON *cmd = ctui_wm_json_get(win, "cmdline");
        if (cmd && cmd->type == CTUI_WM_JSON_ARRAY && cmd->count) {
          strip_cmdline = cmd;
        }
      }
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
      mux->strip_argv[i] =
          dup(ctui_wm_json_str(&strip_cmdline->items[i], ""));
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

CTUI_WM_MUX_WINDOW *ctui_wm_mux_window(const CTUI_WM_MUX *mux,
                                       int window_id) {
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

  /* no --var here: the watcher signals tagged strips right away, so the
   * strip tags itself once its SIGUSR1 handler is in place */
  CTUI_WM_LAUNCH spec = {.type = "tab",
                         .env = n ? env : NULL,
                         .args = (const char *const *)mux->strip_argv};
  int rc = ctui_wm_kitty_launch(k, &spec) > 0 ? 0 : -1;
  free(cmd_env.s);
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
