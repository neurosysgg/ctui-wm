#include "mux.h"

#include "ctui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup(const char *text) {
  if (!text) {
    return NULL;
  }

  size_t len = strlen(text) + 1;
  return memcpy(malloc(len), text, len);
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

static int json_int(const CTUI_JSON *obj, const char *key) {
  return ctui_json_int(ctui_json_get(obj, key), 0);
}

static int is_strip(const CTUI_JSON *win) {
  const char *value = ctui_json_str(
      ctui_json_get(ctui_json_get(win, "user_vars"), CTUI_WM_STRIP_VAR), "");
  return strcmp(value, CTUI_WM_STRIP_VALUE) == 0;
}

static CTUI_WM_MUX_WINDOW *find_window(const CTUI_WM_MUX_TAB *tab, int id) {
  for (int i = 0; i < tab->window_count; i++) {
    if (tab->windows[i].id == id) {
      return &tab->windows[i];
    }
  }

  return NULL;
}

/* the window the user was last in: the active one unless that's the
 * strip, else the newest non-strip entry of kitty's focus history (which
 * lists previously active windows, oldest first) */
static int last_real_window(CTUI_WM_MUX_TAB *mux_tab, const CTUI_JSON *tab,
                            int active) {
  if (active && active != mux_tab->strip) {
    return active;
  }

  const CTUI_JSON *hist = ctui_json_get(tab, "active_window_history");
  for (int i = hist ? hist->count - 1 : -1; i >= 0; i--) {
    int id = ctui_json_int(&hist->items[i], 0);
    CTUI_WM_MUX_WINDOW *window = find_window(mux_tab, id);

    if (window && !window->is_strip) {
      return id;
    }
  }

  for (int i = 0; i < mux_tab->window_count; i++) {
    if (!mux_tab->windows[i].is_strip) {
      return mux_tab->windows[i].id;
    }
  }

  return 0;
}

/* --- tab group paths --- */

void ctui_wm_mux_groups_free(CTUI_WM_MUX_GROUP *group, int depth) {
  for (int i = 0; i < depth; i++) {
    free(group[i].name);
  }

  free(group);
}

/* name with %XX undone, `len` bytes of `text` */
static char *unescape(const char *text, size_t len) {
  char *out = malloc(len + 1);
  char *out_at = out;

  for (size_t i = 0; i < len; i++) {
    if (text[i] == '%' && i + 2 < len && isxdigit((unsigned char)text[i + 1]) &&
        isxdigit((unsigned char)text[i + 2])) {
      char hex[3] = {text[i + 1], text[i + 2], '\0'};
      *out_at++ = (char)strtol(hex, NULL, 16);
      i += 2;
    }

    else {
      *out_at++ = text[i];
    }
  }

  *out_at = '\0';
  return out;
}

int ctui_wm_mux_groups_parse(const char *text, CTUI_WM_MUX_GROUP **out) {
  *out = NULL;
  int depth = 0;
  int cap = 0;

  while (text && *text) {
    const char *end = strchr(text, '/');
    size_t len = end ? (size_t)(end - text) : strlen(text);
    int id;
    int folded;
    int used = 0;

    if (sscanf(text, "%d,%d,%n", &id, &folded, &used) == 2 && used > 0 &&
        (size_t)used <= len && id > 0) {
      if (depth == cap) {
        cap = cap ? cap * 2 : 4;
        *out = realloc(*out, (size_t)cap * sizeof **out);
      }

      (*out)[depth++] = (CTUI_WM_MUX_GROUP){
          .id = id,
          .folded = folded != 0,
          .name = unescape(text + used, len - (size_t)used)};
    }

    text = end ? end + 1 : NULL;
  }

  return depth;
}

char *ctui_wm_mux_groups_format(const CTUI_WM_MUX_GROUP *group, int depth) {
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "", 0);

  for (int i = 0; i < depth; i++) {
    ctui_buf_printf(&buf, "%s%d,%d,", i ? "/" : "", group[i].id,
                    group[i].folded ? 1 : 0);
    for (const char *c = group[i].name ? group[i].name : ""; *c; c++) {
      if (*c == '%' || *c == ',' || *c == '/') {
        ctui_buf_printf(&buf, "%%%02X", (unsigned char)*c);
      }

      else {
        ctui_buf_add(&buf, c, 1);
      }
    }
  }

  return buf.s ? buf.s : dup("");
}

static CTUI_WM_MUX_GROUP *groups_dup(const CTUI_WM_MUX_GROUP *group,
                                     int depth) {
  CTUI_WM_MUX_GROUP *out = malloc((size_t)(depth ? depth : 1) * sizeof *out);
  for (int i = 0; i < depth; i++) {
    out[i] = group[i];
    out[i].name = dup(group[i].name ? group[i].name : "");
  }

  return out;
}

static void from_tabs(CTUI_WM_MUX *mux, const CTUI_JSON *tabs);

/* window_id's place in the tab's "groups" (kitty's layout order, which a
 * move_window swap changes; "windows" keeps the order they were made) */
static int group_pos(const CTUI_JSON *tab, int window_id) {
  const CTUI_JSON *groups = ctui_json_get(tab, "groups");
  int pos = 0;

  for (int i = 0;
       groups && groups->type == CTUI_JSON_ARRAY && i < groups->count; i++) {
    const CTUI_JSON *wins = ctui_json_get(&groups->items[i], "windows");
    for (int j = 0; wins && wins->type == CTUI_JSON_ARRAY && j < wins->count;
         j++, pos++) {
      if (ctui_json_int(&wins->items[j], 0) == window_id) {
        return pos;
      }
    }
  }

  return 1 << 20; /* not listed: after the rest, as they came */
}

/* `mux_tab`'s windows in layout order, so panes count (super+N, the strip)
 * the way they sit on screen */
static void order_by_groups(CTUI_WM_MUX_TAB *mux_tab, const CTUI_JSON *tab) {
  for (int i = 1; i < mux_tab->window_count; i++) {
    /* insertion: stable, few */
    CTUI_WM_MUX_WINDOW window = mux_tab->windows[i];
    int group_at = group_pos(tab, window.id);
    int j = i;

    while (j > 0 && group_pos(tab, mux_tab->windows[j - 1].id) > group_at) {
      mux_tab->windows[j] = mux_tab->windows[j - 1];
      j--;
    }

    mux_tab->windows[j] = window;
  }
}

int ctui_wm_mux_from_ls(CTUI_WM_MUX *mux, CTUI_JSON *listing) {
  memset(mux, 0, sizeof(*mux));
  const CTUI_JSON *tabs =
      listing && listing->type == CTUI_JSON_ARRAY && listing->count
          ? ctui_json_get(&listing->items[0], "tabs")
          : NULL;
  int ok = tabs && tabs->type == CTUI_JSON_ARRAY;

  if (ok) {
    from_tabs(mux, tabs);
  }

  ctui_json_free(listing);
  return ok ? 0 : -1;
}

static void from_tabs(CTUI_WM_MUX *mux, const CTUI_JSON *tabs) {
  const CTUI_JSON *strip_cmdline = NULL;
  mux->tabs =
      calloc((size_t)(tabs->count ? tabs->count : 1), sizeof(*mux->tabs));
  mux->tab_count = tabs->count;

  for (int i = 0; i < tabs->count; i++) {
    const CTUI_JSON *tab = &tabs->items[i];
    CTUI_WM_MUX_TAB *mux_tab = &mux->tabs[i];

    mux_tab->id = json_int(tab, "id");
    mux_tab->is_active = ctui_json_bool(ctui_json_get(tab, "is_active"), 0);

    const CTUI_JSON *wins = ctui_json_get(tab, "windows");
    int total = wins && wins->type == CTUI_JSON_ARRAY ? wins->count : 0;

    mux_tab->windows =
        calloc((size_t)(total ? total : 1), sizeof(*mux_tab->windows));
    mux_tab->window_count = total;
    int active = 0;
    const CTUI_JSON *strip_win = NULL;
    int strip_top = 0;

    for (int j = 0; j < total; j++) {
      const CTUI_JSON *win = &wins->items[j];
      CTUI_WM_MUX_WINDOW *window = &mux_tab->windows[j];

      window->id = json_int(win, "id");
      window->is_strip = is_strip(win);
      /* kitty flags the active window of every tab while the panel has
       * keyboard focus; only the visible tab's counts */
      window->is_focused = mux_tab->is_active &&
                           ctui_json_bool(ctui_json_get(win, "is_focused"), 0);
      mux->focused |= window->is_focused;
      window->lines = json_int(win, "lines");
      window->title = dup(ctui_json_str(ctui_json_get(win, "title"), ""));
      window->cwd = dup(ctui_json_str(ctui_json_get(win, "cwd"), NULL));
      double at = ctui_json_num(ctui_json_get(win, "last_focused_at"), 0);

      if (!window->is_strip && at > mux_tab->focused_at) {
        mux_tab->focused_at = at;
      }

      if (ctui_json_bool(ctui_json_get(win, "is_active"), 0)) {
        active = window->id;
      }

      if (!window->is_strip) {
        mux_tab->panes++;
      }

      if (window->is_strip) {
        /* two strips in a tab (a repair racing the first): the one on
         * top is the tab's, the other closes itself (tabstrip.c) */
        int top = 0;
        ctui_wm_mux_split_of(tab, window->id, &top);
        mux_tab->strips++;

        if (!strip_win || (top && !strip_top)) {
          strip_win = win;
          strip_top = top;
          mux_tab->strip = window->id;
          mux_tab->strip_top = top;
        }
      }
    }

    order_by_groups(mux_tab, tab);
    if (strip_win) {
      const CTUI_JSON *win = strip_win;
      const char *panes = ctui_json_str(
          ctui_json_get(ctui_json_get(win, "user_vars"), CTUI_WM_PANES_VAR),
          "");
      mux_tab->panes_folded = panes[0] == '1';
      const char *comma = strchr(panes, ',');
      const char *name = comma ? strchr(comma + 1, ',') : NULL;

      mux_tab->panes_layout =
          comma ? name ? unescape(comma + 1, (size_t)(name - comma - 1))
                       : dup(comma + 1)
                : dup("");
      mux_tab->panes_name = dup(name ? name + 1 : "");
      mux_tab->depth = ctui_wm_mux_groups_parse(
          ctui_json_str(
              ctui_json_get(ctui_json_get(win, "user_vars"), CTUI_WM_GROUP_VAR),
              ""),
          &mux_tab->groups);
      const CTUI_JSON *cmd = ctui_json_get(win, "cmdline");

      if (cmd && cmd->type == CTUI_JSON_ARRAY && cmd->count) {
        strip_cmdline = cmd;
      }
    }

    if (!mux_tab->panes_layout) {
      mux_tab->panes_layout = dup("");
      mux_tab->panes_name = dup("");
    }

    mux_tab->last = last_real_window(mux_tab, tab, active);
    CTUI_WM_MUX_WINDOW *last = find_window(mux_tab, mux_tab->last);

    mux_tab->title = dup(last ? last->title
                              : ctui_json_str(ctui_json_get(tab, "title"), ""));
  }

  if (strip_cmdline) {
    mux->strip_argv =
        calloc((size_t)strip_cmdline->count + 1, sizeof(*mux->strip_argv));
    for (int i = 0; i < strip_cmdline->count; i++) {
      mux->strip_argv[i] = dup(ctui_json_str(&strip_cmdline->items[i], ""));
    }
  }
}

int ctui_wm_mux_load(CTUI_WM_MUX *mux, const CTUI_WM_KITTY *kitty) {
  CTUI_JSON *listing = ctui_wm_kitty_ls(kitty);
  if (!listing) {
    memset(mux, 0, sizeof(*mux));
    return -1;
  }

  return ctui_wm_mux_from_ls(mux, listing);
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
  CTUI_WM_MUX_TAB *tab = ctui_wm_mux_tab_of(mux, window_id);
  return tab ? find_window(tab, window_id) : NULL;
}

CTUI_WM_MUX_WINDOW *ctui_wm_mux_focused(const CTUI_WM_MUX *mux) {
  for (int i = 0; i < mux->tab_count; i++) {
    for (int j = 0; j < mux->tabs[i].window_count; j++) {
      if (mux->tabs[i].windows[j].is_focused) {
        return &mux->tabs[i].windows[j];
      }
    }
  }

  CTUI_WM_MUX_TAB *tab = ctui_wm_mux_active_tab(mux);
  return tab ? find_window(tab, tab->last) : NULL;
}

/* --- actions --- */

int ctui_wm_mux_new_tab(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                        const char *cwd, const char *cmd) {
  if (!mux->strip_argv || !mux->strip_argv[0]) {
    ctui_log(E_ERR, "[CTUI_WM:MUX] - new tab: no strip to clone\n");
    return -1;
  }

  if (!cwd) {
    CTUI_WM_MUX_WINDOW *window = ctui_wm_mux_focused(mux);
    cwd = window && !window->is_strip ? window->cwd : NULL;
  }

  /* the strip itself stays in kitty's cwd (it writes ctui.log there); it
   * hands the shell's cwd (and command) on via the environment */
  char cwd_env[4200];
  CTUI_BUF cmd_env = {0};
  const char *env[3] = {NULL};
  int count = 0;

  snprintf(cwd_env, sizeof cwd_env, "CTUI_WM_SHELL_CWD=%s", cwd ? cwd : "");
  if (cwd) {
    env[count++] = cwd_env;
  }

  if (cmd) {
    ctui_buf_printf(&cmd_env, "CTUI_WM_SHELL_CMD=%s", cmd);
    env[count++] = cmd_env.s;
  }

  /* no strip --var here: the watcher signals tagged strips right away, so
   * the strip tags itself once its SIGUSR1 handler is in place. The group
   * var is fine: a new tab joins the active one's groups */
  CTUI_WM_MUX_TAB *at = ctui_wm_mux_active_tab(mux);
  CTUI_BUF group = {0};

  if (at && at->depth) {
    char *path = ctui_wm_mux_groups_format(at->groups, at->depth);
    ctui_buf_printf(&group, "%s=%s", CTUI_WM_GROUP_VAR, path);
    free(path);
  }

  CTUI_WM_LAUNCH spec = {.type = "tab",
                         /* kitty appends tabs; one in a group goes right
                          * after ours, or the group would be split */
                         .location = group.s ? "after" : NULL,
                         .var = group.s,
                         .env = count ? env : NULL,
                         .args = (const char *const *)mux->strip_argv};
  int rc = ctui_wm_kitty_launch(kitty, &spec) > 0 ? 0 : -1;

  free(cmd_env.s);
  free(group.s);
  return rc;
}

int ctui_wm_mux_repairer(const CTUI_WM_MUX *mux) {
  int id = 0;
  for (int i = 0; i < mux->tab_count; i++) {
    int strip_id = mux->tabs[i].strip;
    if (strip_id && (!id || strip_id < id)) {
      id = strip_id;
    }
  }

  return id;
}

int ctui_wm_mux_add_strip(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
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
  return ctui_wm_kitty_launch(kitty, &spec);
}

int ctui_wm_mux_focus_tab(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                          int tab_id) {
  for (int i = 0; i < mux->tab_count; i++) {
    const CTUI_WM_MUX_TAB *tab = &mux->tabs[i];
    if (tab->id != tab_id) {
      continue;
    }

    if (tab->last) {
      /* focusing a window switches to its tab as well */
      return ctui_wm_kitty_match(kitty, "focus-window", "id", tab->last, 0);
    }

    return ctui_wm_kitty_match(kitty, "focus-tab", "id", tab_id, 0);
  }

  return -1;
}

int ctui_wm_mux_pane(const CTUI_WM_MUX_TAB *tab, int nth) {
  for (int j = 0; tab && nth > 0 && j < tab->window_count; j++) {
    if (!tab->windows[j].is_strip && --nth == 0) {
      return tab->windows[j].id;
    }
  }

  return 0;
}

static int split(const CTUI_WM_KITTY *kitty, int next_to, const char *location,
                 double bias, const char *cwd) {
  CTUI_WM_LAUNCH spec = {.location = location,
                         .bias = bias,
                         .next_to = next_to,
                         .keep_focus = 1,
                         .cwd = cwd};
  return ctui_wm_kitty_launch(kitty, &spec);
}

int ctui_wm_mux_layout(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                       const char *name) {
  CTUI_WM_MUX_WINDOW *window = ctui_wm_mux_focused(mux);
  if (!window || window->is_strip) {
    ctui_logf(E_WRN, "[CTUI_WM:MUX] - layout %s: no window to split\n", name);
    return -1;
  }

  ctui_logf(E_INF, "[CTUI_WM:MUX] - layout %s on window %d @ tick %d\n", name,
            window->id, ctui_tick_advance());
  /* bias = the new window's share of the split, in % */
  if (strcmp(name, "halves") == 0) {
    return split(kitty, window->id, "vsplit", 50, window->cwd) > 0 ? 0 : -1;
  }

  if (strcmp(name, "stack") == 0) {
    return split(kitty, window->id, "hsplit", 50, window->cwd) > 0 ? 0 : -1;
  }

  if (strcmp(name, "55/27.5") == 0) {
    return split(kitty, window->id, "vsplit", 100.0 / 3, window->cwd) > 0 ? 0
                                                                          : -1;
  }

  if (strcmp(name, "quad") == 0) {
    int right = split(kitty, window->id, "vsplit", 50, window->cwd);
    if (right < 0 || split(kitty, window->id, "hsplit", 50, window->cwd) < 0 ||
        split(kitty, right, "hsplit", 50, window->cwd) < 0) {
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

int ctui_wm_mux_set_panes(const CTUI_WM_KITTY *kitty,
                          const CTUI_WM_MUX_TAB *tab, const char *layout,
                          int folded, const char *name) {
  if (!tab || !tab->strip) {
    return -1;
  }

  if (folded < 0) {
    folded = !tab->panes_folded;
  }

  CTUI_BUF var = {0};
  ctui_buf_printf(&var, "%s=%d,%s,%s", CTUI_WM_PANES_VAR, folded,
                  layout ? layout : tab->panes_layout,
                  name ? name : tab->panes_name);
  int rc = ctui_wm_kitty_set_var(kitty, tab->strip, var.s);

  free(var.s);
  return rc;
}

int ctui_wm_mux_rename_tab(const CTUI_WM_KITTY *kitty,
                           const CTUI_WM_MUX_TAB *tab, const char *name) {
  if (!tab) {
    return -1;
  }

  if (tab->panes >= 2) {
    return ctui_wm_mux_set_panes(kitty, tab, NULL, tab->panes_folded, name);
  }

  if (!tab->last) {
    return -1;
  }

  char match[32];
  snprintf(match, sizeof match, "id:%d", tab->last);
  /* no title: back to the program's own */
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_STR("match", match),
                                  CTUI_WM_KF_BOOL("temporary", 0),
                                  CTUI_WM_KF_STR("title", name)};
  CTUI_JSON *data = NULL;
  int rc = ctui_wm_kitty_send(kitty, "set-window-title", fields, *name ? 3 : 2,
                              &data);

  ctui_json_free(data);
  return rc;
}

const char *ctui_wm_mux_tab_name(const CTUI_WM_MUX_TAB *tab) {
  return tab->panes >= 2 ? ctui_wm_mux_panes_label(tab) : tab->title;
}

/* `text` cut to CTUI_WM_MUX_SUMMARY_COLS columns, quoted */
static void quote_cut(CTUI_BUF *out, const char *text) {
  size_t len = ctui_utf8_prefix(text, CTUI_WM_MUX_SUMMARY_COLS, NULL);
  char *cut = malloc(len + 1);

  memcpy(cut, text, len);
  cut[len] = '\0';
  ctui_json_quote(out, cut);
  free(cut);
}

void ctui_wm_mux_summary(const CTUI_WM_MUX *mux, CTUI_BUF *out) {
  ctui_buf_add(out, "[", 1);
  int sent = 0;

  for (int i = 0; i < mux->tab_count; i++) {
    const CTUI_WM_MUX_TAB *tab = &mux->tabs[i];
    const CTUI_WM_MUX_TAB *prev = i ? &mux->tabs[i - 1] : NULL;
    /* the groups this tab enters: those it doesn't share with the last */
    int same = 0;

    while (prev && same < tab->depth && same < prev->depth &&
           prev->groups[same].id == tab->groups[same].id) {
      same++;
    }

    int hidden = 0; /* inside a folded group */
    for (int depth = 0; depth < tab->depth; depth++) {
      if (depth >= same && !hidden) {
        int count = 0;
        while (i + count < mux->tab_count &&
               mux->tabs[i + count].depth > depth &&
               mux->tabs[i + count].groups[depth].id == tab->groups[depth].id) {
          count++;
        }

        ctui_buf_printf(out, "%s{\"group\":%d,\"name\":", sent++ ? "," : "",
                        tab->groups[depth].id);
        quote_cut(out, tab->groups[depth].name ? tab->groups[depth].name : "");
        ctui_buf_printf(out, ",\"depth\":%d,\"folded\":%s,\"count\":%d}", depth,
                        tab->groups[depth].folded ? "true" : "false", count);
      }

      hidden |= tab->groups[depth].folded;
    }

    if (hidden && !tab->is_active) {
      continue;
    }

    ctui_buf_printf(out, "%s{\"tab\":%d,\"title\":", sent++ ? "," : "",
                    tab->id);
    quote_cut(out, ctui_wm_mux_tab_name(tab));
    ctui_buf_printf(out,
                    ",\"depth\":%d,\"panes\":%d,\"folded\":%s,"
                    "\"active\":%s}",
                    tab->depth, tab->panes,
                    tab->panes >= 2 && tab->panes_folded ? "true" : "false",
                    tab->is_active ? "true" : "false");

    /* a split tab: its panes below it, as a group's tabs (folded: the one
     * you're in) */
    for (int j = 0; tab->panes >= 2 && j < tab->window_count; j++) {
      const CTUI_WM_MUX_WINDOW *window = &tab->windows[j];
      if (window->is_strip ||
          (tab->panes_folded && !(tab->is_active && window->id == tab->last))) {
        continue;
      }

      ctui_buf_printf(out, ",{\"tab\":%d,\"window\":%d,\"title\":", tab->id,
                      window->id);
      quote_cut(out, window->title ? window->title : "");
      ctui_buf_printf(out, ",\"depth\":%d,\"active\":%s}", tab->depth + 1,
                      tab->is_active && window->id == tab->last ? "true"
                                                                : "false");
    }
  }

  ctui_buf_add(out, "]", 1);
}

/* --- arranging a tab's windows --- */

int ctui_wm_mux_arrange_plan(const char *name, int window_count,
                             CTUI_WM_MUX_CELL *cells, int cap, double *bias) {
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
  }

  else if (strcmp(name, "stack") == 0) {
    own = STACK;
  }

  else if (strcmp(name, "55/27.5") == 0) {
    own = SIDE;
    *bias = 200.0 / 3;
  }

  else if (strcmp(name, "quad") == 0) {
    own = QUAD;
    count = 4;
  }

  else {
    return -1;
  }

  int total = window_count > count ? window_count : count;
  if (total > cap) {
    return -1;
  }

  for (int i = 0; i < total; i++) {
    cells[i] = i < count ? own[i] : (CTUI_WM_MUX_CELL){i - 1, 0};
  }

  return total;
}

static int group_of(const CTUI_JSON *tab, int window_id) {
  const CTUI_JSON *groups = ctui_json_get(tab, "groups");
  for (int i = 0; groups && i < groups->count; i++) {
    const CTUI_JSON *wins = ctui_json_get(&groups->items[i], "windows");
    for (int j = 0; wins && j < wins->count; j++) {
      if (ctui_json_int(&wins->items[j], 0) == window_id) {
        return json_int(&groups->items[i], "id");
      }
    }
  }

  return 0;
}

static int is_leaf(const CTUI_JSON *value, int group) {
  return value && value->type == CTUI_JSON_NUMBER &&
         ctui_json_int(value, 0) == group;
}

/* the pair holding group as a direct child, both children present */
static const CTUI_JSON *pair_of(const CTUI_JSON *pair, int group) {
  if (!pair || pair->type != CTUI_JSON_OBJECT) {
    return NULL;
  }

  const CTUI_JSON *one = ctui_json_get(pair, "one");
  const CTUI_JSON *two = ctui_json_get(pair, "two");

  if ((is_leaf(one, group) || is_leaf(two, group)) && one && two) {
    return pair;
  }

  const CTUI_JSON *in = pair_of(one, group);
  return in ? in : pair_of(two, group);
}

int ctui_wm_mux_split_of(const CTUI_JSON *tab, int window_id, int *top) {
  *top = 0;
  int group = group_of(tab, window_id);
  const CTUI_JSON *root =
      ctui_json_get(ctui_json_get(tab, "layout_state"), "pairs");
  const CTUI_JSON *pair = group ? pair_of(root, group) : NULL;

  if (!pair) {
    return -1;
  }

  int horizontal = ctui_json_bool(ctui_json_get(pair, "horizontal"), 1);
  *top =
      pair == root && !horizontal && is_leaf(ctui_json_get(pair, "one"), group);
  return horizontal;
}

/* window_id's split in tab tab_id as kitty has it now (see
 * ctui_wm_mux_split_of()); -2 if kitty didn't answer */
static int split_now(const CTUI_WM_KITTY *kitty, int tab_id, int window_id,
                     int *top) {
  CTUI_JSON *listing = ctui_wm_kitty_ls(kitty);
  const CTUI_JSON *tabs =
      listing && listing->type == CTUI_JSON_ARRAY && listing->count
          ? ctui_json_get(&listing->items[0], "tabs")
          : NULL;
  int rc = -2;

  for (int i = 0; tabs && i < tabs->count; i++) {
    if (json_int(&tabs->items[i], "id") == tab_id) {
      rc = ctui_wm_mux_split_of(&tabs->items[i], window_id, top);
    }
  }

  ctui_json_free(listing);
  return rc;
}

/* moves window_id to tab `target` ("new", "id:N"), the tab on screen
 * staying the one on screen */
static int move_window(const CTUI_WM_KITTY *kitty, int window_id,
                       const char *target) {
  char match[32];
  snprintf(match, sizeof match, "id:%d", window_id);
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_STR("match", match),
                                  CTUI_WM_KF_STR("target_tab", target),
                                  CTUI_WM_KF_BOOL("stay_in_tab", 1)};

  return ctui_wm_kitty_send(kitty, "detach-window", fields, 3, NULL);
}

/* a layout action on window_id: they act on the tab's active window */
static int layout_do(const CTUI_WM_KITTY *kitty, int window_id,
                     const char *action) {
  if (ctui_wm_kitty_match(kitty, "focus-window", "id", window_id, 1) != 0) {
    return -1;
  }

  return ctui_wm_kitty_action(kitty, window_id, action);
}

#define MUX_ARRANGE_MAX 32

int ctui_wm_mux_arrange(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                        const char *name) {
  CTUI_WM_MUX_TAB *tab = ctui_wm_mux_active_tab(mux);
  CTUI_WM_MUX_WINDOW *anchor = tab ? find_window(tab, tab->last) : NULL;
  CTUI_WM_MUX_WINDOW *mux_window = ctui_wm_mux_focused(mux);

  if (mux_window && !mux_window->is_strip && tab &&
      find_window(tab, mux_window->id)) {
    anchor = mux_window;
  }

  if (!anchor) {
    ctui_logf(E_WRN, "[CTUI_WM:MUX] - arrange %s: no window to arrange\n",
              name);
    return -1;
  }

  int ids[MUX_ARRANGE_MAX];
  int total = 0;

  ids[total++] = anchor->id;
  for (int i = 0; i < tab->window_count && total < MUX_ARRANGE_MAX; i++) {
    const CTUI_WM_MUX_WINDOW *window = &tab->windows[i];
    if (!window->is_strip && window->id != anchor->id) {
      ids[total++] = window->id;
    }
  }

  CTUI_WM_MUX_CELL cells[MUX_ARRANGE_MAX];
  double bias;
  int count =
      ctui_wm_mux_arrange_plan(name, total, cells, MUX_ARRANGE_MAX, &bias);

  if (count < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MUX] - unknown layout \"%s\"\n", name);
    return -1;
  }

  ctui_logf(E_INF,
            "[CTUI_WM:MUX] - arrange tab %d as %s: %d window(s) @ tick %d\n",
            tab->id, name, total, ctui_tick_advance());

  /* the strip shows the tab as its panes under the layout's name; set
   * first, so the tab changes below have its strip draw it */
  ctui_wm_mux_set_panes(kitty, tab, name, tab->panes_folded, NULL);

  /* everything but the anchor out of the way: the tab is the strip over
   * the anchor now, whatever the splits were */
  for (int i = 1; i < total; i++) {
    if (move_window(kitty, ids[i], "new") != 0) {
      return -1;
    }
  }

  char home[32];
  snprintf(home, sizeof home, "id:%d", tab->id);

  for (int i = 1; i < count; i++) {
    int parent = ids[cells[i].parent];
    const char *location = cells[i].horizontal ? "vsplit" : "hsplit";

    if (i >= total) {
      /* a cell with no window for it: a new shell */
      ids[i] = split(kitty, parent, location, 50, anchor->cwd);
      if (ids[i] < 0) {
        return -1;
      }

      continue;
    }

    /* a window comes back split off the tab's active one, along kitty's
     * default axis ("split_axis", maybe "auto"): turn it if that's wrong */
    int top;
    if (ctui_wm_kitty_match(kitty, "focus-window", "id", parent, 1) != 0 ||
        move_window(kitty, ids[i], home) != 0) {
      return -1;
    }

    int horizontal = split_now(kitty, tab->id, ids[i], &top);
    if (horizontal == -2) {
      return -1;
    }

    if (horizontal != cells[i].horizontal &&
        layout_do(kitty, ids[i], "layout_action rotate 90") != 0) {
      return -1;
    }
  }

  if (bias > 0) {
    char action[48];
    snprintf(action, sizeof action, "layout_action bias %d", (int)bias);
    layout_do(kitty, ids[0], action);
  }

  /* the strip stays on top unless it wasn't there to begin with */
  int top = 1;
  if (tab->strip && split_now(kitty, tab->id, tab->strip, &top) != -2 && !top) {
    layout_do(kitty, tab->strip, "layout_action move_to_screen_edge top");
  }

  return ctui_wm_kitty_match(kitty, "focus-window", "id", ids[0], 1);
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
static void plan_start(const CTUI_WM_MUX *mux, CTUI_WM_MUX_REGROUP *regroup) {
  regroup->count = mux->tab_count;
  regroup->move = 0;
  regroup->paths = calloc((size_t)(regroup->count ? regroup->count : 1),
                          sizeof *regroup->paths);
  regroup->depths = calloc((size_t)(regroup->count ? regroup->count : 1),
                           sizeof *regroup->depths);

  for (int i = 0; i < regroup->count; i++) {
    regroup->paths[i] = groups_dup(mux->tabs[i].groups, mux->tabs[i].depth);
    regroup->depths[i] = mux->tabs[i].depth;
  }
}

/* tab i's path becomes the first depth entries of from */
static void plan_set(CTUI_WM_MUX_REGROUP *regroup, int i,
                     const CTUI_WM_MUX_GROUP *from, int depth) {
  CTUI_WM_MUX_GROUP *group = groups_dup(from, depth);
  ctui_wm_mux_groups_free(regroup->paths[i], regroup->depths[i]);
  regroup->paths[i] = group;
  regroup->depths[i] = depth;
}

void ctui_wm_mux_regroup_free(CTUI_WM_MUX_REGROUP *regroup) {
  for (int i = 0; i < regroup->count; i++) {
    ctui_wm_mux_groups_free(regroup->paths[i], regroup->depths[i]);
  }

  free(regroup->paths);
  free(regroup->depths);
  memset(regroup, 0, sizeof *regroup);
}

static int common_depth(const CTUI_WM_MUX_TAB *a, const CTUI_WM_MUX_TAB *b) {
  int common = 0;
  while (common < a->depth && common < b->depth &&
         a->groups[common].id == b->groups[common].id) {
    common++;
  }

  return common;
}

int ctui_wm_mux_plan_group_left(const CTUI_WM_MUX *mux,
                                CTUI_WM_MUX_REGROUP *regroup) {
  memset(regroup, 0, sizeof *regroup);
  int i = active_index(mux);

  if (i < 1 || !mux->tabs[i].strip || !mux->tabs[i - 1].strip) {
    return -1;
  }

  const CTUI_WM_MUX_TAB *tab = &mux->tabs[i];
  const CTUI_WM_MUX_TAB *mux_tab = &mux->tabs[i - 1];
  int common = common_depth(tab, mux_tab);

  plan_start(mux, regroup);
  if (mux_tab->depth > common) {
    /* the left one is in a group we're not in: join it (its outermost
     * such group; the next call goes one level deeper) */
    plan_set(regroup, i, mux_tab->groups, common + 1);
  }

  else if (tab->depth > common) {
    /* we're first in a group the left one isn't in: it joins ours */
    plan_set(regroup, i - 1, tab->groups, common + 1);
  }

  else {
    /* side by side: a new group around the two */
    int id = 0;
    for (int tab_at = 0; tab_at < mux->tab_count; tab_at++) {
      for (int depth = 0; depth < mux->tabs[tab_at].depth; depth++) {
        id = mux->tabs[tab_at].groups[depth].id > id
                 ? mux->tabs[tab_at].groups[depth].id
                 : id;
      }
    }

    CTUI_WM_MUX_GROUP *group = groups_dup(tab->groups, tab->depth);
    group = realloc(group, (size_t)(tab->depth + 1) * sizeof *group);
    char name[32];

    snprintf(name, sizeof name, "Group %d", id + 1);
    group[tab->depth] = (CTUI_WM_MUX_GROUP){.id = id + 1, .name = dup(name)};
    plan_set(regroup, i, group, tab->depth + 1);
    plan_set(regroup, i - 1, group, tab->depth + 1);
    ctui_wm_mux_groups_free(group, tab->depth + 1);
  }

  return 0;
}

int ctui_wm_mux_plan_ungroup(const CTUI_WM_MUX *mux,
                             CTUI_WM_MUX_REGROUP *regroup) {
  memset(regroup, 0, sizeof *regroup);
  int i = active_index(mux);

  if (i < 0 || !mux->tabs[i].depth || !mux->tabs[i].strip) {
    return -1;
  }

  const CTUI_WM_MUX_TAB *tab = &mux->tabs[i];
  int level = tab->depth - 1;
  int id = tab->groups[level].id;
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

  plan_start(mux, regroup);
  plan_set(regroup, i, tab->groups, level);
  /* out of the middle: past the group's end, so it stays one run */
  regroup->move = i > start && i < end ? end - i : 0;

  return 0;
}

/* every tab with group_id in its path: that entry folded to fold (-1:
 * toggled), taken out (dissolve) or renamed (name) */
static int plan_each(const CTUI_WM_MUX *mux, int group_id,
                     CTUI_WM_MUX_REGROUP *regroup, int fold, int dissolve,
                     const char *name) {
  memset(regroup, 0, sizeof *regroup);
  int found = 0;
  int to = fold;

  plan_start(mux, regroup);
  for (int tab_at = 0; tab_at < regroup->count; tab_at++) {
    for (int depth = 0; depth < regroup->depths[tab_at]; depth++) {
      CTUI_WM_MUX_GROUP *group = &regroup->paths[tab_at][depth];
      if (group->id != group_id) {
        continue;
      }

      if (!found && to < 0) {
        to = !group->folded;
      }

      found = 1;
      if (dissolve) {
        free(group->name);
        memmove(group, group + 1,
                (size_t)(regroup->depths[tab_at] - depth - 1) * sizeof *group);
        regroup->depths[tab_at]--;
      }

      else if (name) {
        free(group->name);
        group->name = dup(name);
      }

      else {
        group->folded = to;
      }

      break;
    }
  }

  if (!found) {
    ctui_wm_mux_regroup_free(regroup);
    return -1;
  }

  return 0;
}

int ctui_wm_mux_plan_fold(const CTUI_WM_MUX *mux, int group_id, int fold,
                          CTUI_WM_MUX_REGROUP *regroup) {
  return plan_each(mux, group_id, regroup, fold, 0, NULL);
}

int ctui_wm_mux_plan_dissolve(const CTUI_WM_MUX *mux, int group_id,
                              CTUI_WM_MUX_REGROUP *regroup) {
  return plan_each(mux, group_id, regroup, 0, 1, NULL);
}

int ctui_wm_mux_plan_rename(const CTUI_WM_MUX *mux, int group_id,
                            const char *name, CTUI_WM_MUX_REGROUP *regroup) {
  memset(regroup, 0, sizeof *regroup);
  if (!name || !*name) {
    return -1;
  }

  return plan_each(mux, group_id, regroup, 0, 0, name);
}

int ctui_wm_mux_innermost_group(const CTUI_WM_MUX *mux) {
  int i = active_index(mux);
  return i >= 0 && mux->tabs[i].depth
             ? mux->tabs[i].groups[mux->tabs[i].depth - 1].id
             : 0;
}

/* tab i's item among its siblings at level (the depth of their parent):
 * the tab alone when that's its depth, else its whole group at level --
 * the run of tabs [*run_from, *run_to] */
static void item_run(const CTUI_WM_MUX *mux, int i, int level, int *run_from,
                     int *run_to) {
  *run_from = *run_to = i;
  if (mux->tabs[i].depth <= level) {
    return;
  }

  int id = mux->tabs[i].groups[level].id;
  while (*run_from > 0 && mux->tabs[*run_from - 1].depth > level &&
         mux->tabs[*run_from - 1].groups[level].id == id) {
    (*run_from)--;
  }

  while (*run_to + 1 < mux->tab_count && mux->tabs[*run_to + 1].depth > level &&
         mux->tabs[*run_to + 1].groups[level].id == id) {
    (*run_to)++;
  }
}

/* tab j sits in the same parent as a group at level whose first tab is
 * `group_id`: the same path above level */
static int same_parent(const CTUI_WM_MUX *mux, int j, int group_id, int level) {
  if (mux->tabs[j].depth < level) {
    return 0;
  }

  for (int depth = 0; depth < level; depth++) {
    if (mux->tabs[j].groups[depth].id != mux->tabs[group_id].groups[depth].id) {
      return 0;
    }
  }

  return 1;
}

/* the item at [`run_from`, `run_to`] (a tab at level, or a group at level)
 * moved past its neighbour in the same parent: the two runs */
static int plan_move_run(const CTUI_WM_MUX *mux, int run_from, int run_to,
                         int level, int dir, int *a0, int *a1, int *b1) {
  int ns;
  int new_count;
  int count = dir < 0 ? run_from - 1 : run_to + 1;

  if (!dir || count < 0 || count >= mux->tab_count ||
      !same_parent(mux, count, run_from, level)) {
    return -1; /* first (last) in its parent: nowhere to go */
  }

  item_run(mux, count, level, &ns, &new_count);
  *a0 = dir < 0 ? ns : run_from;
  *a1 = dir < 0 ? run_from : ns;
  *b1 = (dir < 0 ? run_to : new_count) + 1;

  return 0;
}

int ctui_wm_mux_plan_move_group(const CTUI_WM_MUX *mux, int group_id, int dir,
                                int *a0, int *a1, int *b1) {
  int group_at = -1;
  int level = -1;

  for (int tab_at = 0; group_at < 0 && tab_at < mux->tab_count; tab_at++) {
    for (int depth = 0; depth < mux->tabs[tab_at].depth; depth++) {
      if (mux->tabs[tab_at].groups[depth].id == group_id) {
        group_at = tab_at;
        level = depth;
        break;
      }
    }
  }

  if (group_at < 0 || !dir) {
    return -1;
  }

  int group_from;
  int group_to;
  item_run(mux, group_at, level, &group_from, &group_to);

  return plan_move_run(mux, group_from, group_to, level, dir, a0, a1, b1);
}

int ctui_wm_mux_regroup_apply(const CTUI_WM_KITTY *kitty,
                              const CTUI_WM_MUX *mux,
                              const CTUI_WM_MUX_REGROUP *regroup) {
  int rc = 0;
  for (int i = 0; i < regroup->count && i < mux->tab_count; i++) {
    const CTUI_WM_MUX_TAB *tab = &mux->tabs[i];
    char *was = ctui_wm_mux_groups_format(tab->groups, tab->depth);
    char *now =
        ctui_wm_mux_groups_format(regroup->paths[i], regroup->depths[i]);

    if (strcmp(was, now) != 0 && tab->strip) {
      CTUI_BUF var = {0};
      ctui_buf_printf(&var, "%s=%s", CTUI_WM_GROUP_VAR, now);
      rc |= ctui_wm_kitty_set_var(kitty, tab->strip, var.s);
      free(var.s);
    }

    free(was);
    free(now);
  }

  int i = active_index(mux);
  for (int move_at = 0; move_at < regroup->move && i >= 0 && mux->tabs[i].last;
       move_at++) {
    rc |= ctui_wm_kitty_action(kitty, mux->tabs[i].last, "move_tab_forward");
  }

  return rc ? -1 : 0;
}

static int plan_apply(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                      CTUI_WM_MUX_REGROUP *regroup, int planned) {
  if (planned != 0) {
    return -1;
  }

  int rc = ctui_wm_mux_regroup_apply(kitty, mux, regroup);
  ctui_wm_mux_regroup_free(regroup);
  return rc;
}

int ctui_wm_mux_group_left(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux) {
  CTUI_WM_MUX_REGROUP regroup = {0};
  return plan_apply(kitty, mux, &regroup,
                    ctui_wm_mux_plan_group_left(mux, &regroup));
}

int ctui_wm_mux_ungroup(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux) {
  CTUI_WM_MUX_REGROUP regroup = {0};
  return plan_apply(kitty, mux, &regroup,
                    ctui_wm_mux_plan_ungroup(mux, &regroup));
}

int ctui_wm_mux_fold(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                     int group_id, int fold) {
  CTUI_WM_MUX_REGROUP regroup = {0};
  return plan_apply(kitty, mux, &regroup,
                    ctui_wm_mux_plan_fold(mux, group_id, fold, &regroup));
}

int ctui_wm_mux_dissolve(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                         int group_id) {
  CTUI_WM_MUX_REGROUP regroup = {0};
  return plan_apply(kitty, mux, &regroup,
                    ctui_wm_mux_plan_dissolve(mux, group_id, &regroup));
}

int ctui_wm_mux_rename(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                       int group_id, const char *name) {
  CTUI_WM_MUX_REGROUP regroup = {0};
  return plan_apply(kitty, mux, &regroup,
                    ctui_wm_mux_plan_rename(mux, group_id, name, &regroup));
}

/* moves `tab` `by` places (negative: left); kitty only moves the active
 * tab, so it's switched to first */
static int move_tab_by(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                       const CTUI_WM_MUX_TAB *tab, int by) {
  int w = tab->last ? tab->last : tab->strip;
  int rc = ctui_wm_mux_focus_tab(kitty, mux, tab->id);

  for (int move_at = 0; move_at < (by < 0 ? -by : by) && w; move_at++) {
    rc |= ctui_wm_kitty_action(
        kitty, w, by < 0 ? "move_tab_backward" : "move_tab_forward");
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
static int move_runs(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux, int a0,
                     int a1, int b1);

int ctui_wm_mux_move_tab(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                         int tab_id, int dir) {
  int a0;
  int a1;
  int b1;

  if (ctui_wm_mux_plan_move_tab(mux, tab_id, dir, &a0, &a1, &b1) != 0) {
    return -1;
  }

  return move_runs(kitty, mux, a0, a1, b1);
}

int ctui_wm_mux_move_group(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                           int group_id, int dir) {
  int a0;
  int a1;
  int b1;

  if (ctui_wm_mux_plan_move_group(mux, group_id, dir, &a0, &a1, &b1) != 0) {
    return -1;
  }

  return move_runs(kitty, mux, a0, a1, b1);
}

static int move_runs(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux, int a0,
                     int a1, int b1) {
  /* the two neighbouring runs swap: the smaller one steps across the
   * other a tab at a time (as many moves either way, fewer switches) */
  int count_a = a1 - a0;
  int count_b = b1 - a1;
  int rc = 0;

  if (count_b <= count_a) {
    for (int j = 0; j < count_b; j++) {
      /* leftmost first, each back by `count_a` */
      rc |= move_tab_by(kitty, mux, &mux->tabs[a1 + j], -count_a);
    }
  }

  else {
    for (int j = count_a - 1; j >= 0; j--) {
      /* rightmost first, on by `count_b` */
      rc |= move_tab_by(kitty, mux, &mux->tabs[a0 + j], count_b);
    }
  }

  const CTUI_WM_MUX_TAB *was = ctui_wm_mux_active_tab(mux);
  if (was) {
    rc |= ctui_wm_mux_focus_tab(kitty, mux, was->id);
  }

  return rc ? -1 : 0;
}

/* --- groups and split tabs alike --- */

const CTUI_WM_MUX_TAB *ctui_wm_mux_group_target(const CTUI_WM_MUX *mux,
                                                int group_id) {
  const CTUI_WM_MUX_TAB *best = NULL;
  for (int i = 0; i < mux->tab_count; i++) {
    const CTUI_WM_MUX_TAB *tab = &mux->tabs[i];
    int in = 0;

    for (int depth = 0; depth < tab->depth; depth++) {
      in |= tab->groups[depth].id == group_id;
    }

    if (in && (!best || tab->focused_at > best->focused_at)) {
      best = tab;
    }
  }

  return best;
}

int ctui_wm_mux_unsplit(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                        int tab_id) {
  const CTUI_WM_MUX_TAB *tab = NULL;
  for (int i = 0; i < mux->tab_count; i++) {
    tab = mux->tabs[i].id == tab_id ? &mux->tabs[i] : tab;
  }

  if (!tab || tab->panes < 2 || !mux->strip_argv || !mux->strip_argv[0]) {
    return -1;
  }

  CTUI_BUF group = {0};
  if (tab->depth) {
    char *path = ctui_wm_mux_groups_format(tab->groups, tab->depth);
    ctui_buf_printf(&group, "%s=%s", CTUI_WM_GROUP_VAR, path);
    free(path);
  }

  const char *env[] = {CTUI_WM_STRIP_ADOPT "=1", NULL};
  int rc = 0;
  int first = ctui_wm_mux_pane(tab, 1);

  /* the last pane first: each new tab lands right after ours, so they
   * end up in the panes' order */
  for (int j = tab->window_count - 1; j >= 0; j--) {
    const CTUI_WM_MUX_WINDOW *window = &tab->windows[j];
    if (window->is_strip || window->id == first) {
      continue;
    }

    /* the new tab goes right after the active one: ours. It's switched
     * to: a moved window lands beside the strip, and the layout action
     * putting the strip back on top only works in the tab on screen */
    if (ctui_wm_mux_focus_tab(kitty, mux, tab_id) != 0) {
      rc = -1;
      break;
    }

    CTUI_WM_LAUNCH spec = {.type = "tab",
                           .location = "after",
                           .var = group.s,
                           .env = env,
                           .args = (const char *const *)mux->strip_argv};
    int strip = ctui_wm_kitty_launch(kitty, &spec);
    CTUI_WM_MUX now;

    if (strip <= 0 || ctui_wm_mux_load(&now, kitty) != 0) {
      rc = -1;
      continue;
    }

    const CTUI_WM_MUX_TAB *into = ctui_wm_mux_tab_of(&now, strip);
    char target[32];

    snprintf(target, sizeof target, "id:%d", into ? into->id : 0);
    if (!into || move_window(kitty, window->id, target) != 0 ||
        layout_do(kitty, strip, "layout_action move_to_screen_edge top") != 0) {
      rc = -1;
    }

    ctui_wm_mux_free(&now);
  }

  free(group.s);
  rc |= ctui_wm_mux_focus_tab(kitty, mux, tab_id);
  return rc ? -1 : 0;
}

/* in the pair tree under node: whether group is there, and whether it's
 * on the tree's top edge (in the first child of every stack on the way) */
static int find_top(const CTUI_JSON *node, int group, int *top) {
  if (is_leaf(node, group)) {
    *top = 1;
    return 1;
  }

  if (!node || node->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  int stacked = !ctui_json_bool(ctui_json_get(node, "horizontal"), 1);
  if (find_top(ctui_json_get(node, "one"), group, top)) {
    return 1;
  }

  if (find_top(ctui_json_get(node, "two"), group, top)) {
    *top &= !stacked;
    return 1;
  }

  return 0;
}

int ctui_wm_mux_at_top(const CTUI_JSON *tab, int window_id) {
  int group = group_of(tab, window_id);
  const CTUI_JSON *root =
      ctui_json_get(ctui_json_get(tab, "layout_state"), "pairs");
  /* the root is the strip over the rest: the panes' top is the rest's */
  const CTUI_JSON *rest = ctui_json_get(root, "two");
  int top = 0;

  return group && find_top(rest, group, &top) && top;
}

int ctui_wm_mux_move_pane(const CTUI_WM_KITTY *kitty, const char *dir) {
  CTUI_JSON *listing = ctui_wm_kitty_ls(kitty);
  const CTUI_JSON *tabs =
      listing && listing->type == CTUI_JSON_ARRAY && listing->count
          ? ctui_json_get(&listing->items[0], "tabs")
          : NULL;
  int rc = -1;

  for (int i = 0; tabs && i < tabs->count; i++) {
    const CTUI_JSON *tab = &tabs->items[i];
    if (!ctui_json_bool(ctui_json_get(tab, "is_active"), 0)) {
      continue;
    }

    const CTUI_JSON *wins = ctui_json_get(tab, "windows");
    for (int j = 0; wins && j < wins->count; j++) {
      const CTUI_JSON *w = &wins->items[j];
      int id = json_int(w, "id");

      if (!ctui_json_bool(ctui_json_get(w, "is_active"), 0) || is_strip(w) ||
          (strcmp(dir, "top") == 0 && ctui_wm_mux_at_top(tab, id))) {
        continue;
      }

      char action[32];
      snprintf(action, sizeof action, "move_window %s", dir);
      rc = ctui_wm_kitty_action(kitty, id, action);
    }
  }

  ctui_json_free(listing);
  return rc;
}
