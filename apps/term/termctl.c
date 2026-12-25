/* ctui-term's control verbs (termctl.h) */
/* strndup is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "termctl.h"

#include "core/keyname.h"

#include <stdlib.h>
#include <string.h>

/* a preset makes at most 3 panes, an arrange at most 3 (quad, one pane) */
#define TERM_CTL_MADE_MAX 4

static int fail(CTUI_BUF *reply, const char *why) {
  ctui_buf_printf(reply, "failed: %s", why);
  return CTUI_WM_TERM_CTL_FAILED;
}

static int ok(CTUI_BUF *reply) {
  ctui_buf_printf(reply, "ok");
  return CTUI_WM_TERM_CTL_OK;
}

/* the new panes made started; a pane that won't start goes again */
static void spawn_all(const CTUI_WM_TERM_CTL *ctl, CTUI_WM_TERM_PANE **made,
                      int count) {
  for (int i = 0; i < count; i++) {
    if (made[i] && ctl->spawn) {
      ctl->spawn(ctl->ctx, made[i]);
    }
  }
}

static int dir_of(const char *text, CTUI_WM_TERM_DIR *term_dir) {
  /* kitty's names too (the WM sends top / bottom) */
  static const struct {
    const char *name;
    CTUI_WM_TERM_DIR dir;
  } NAMES[] = {{"left", CTUI_WM_TERM_LEFT}, {"right", CTUI_WM_TERM_RIGHT},
               {"up", CTUI_WM_TERM_UP},     {"top", CTUI_WM_TERM_UP},
               {"down", CTUI_WM_TERM_DOWN}, {"bottom", CTUI_WM_TERM_DOWN}};
  for (size_t i = 0; text && i < sizeof NAMES / sizeof *NAMES; i++) {
    if (strcmp(text, NAMES[i].name) == 0) {
      *term_dir = NAMES[i].dir;
      return 0;
    }
  }

  return -1;
}

static int innermost(const CTUI_WM_TERM_MUX *mux) {
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(mux);
  return tab && tab->depth ? tab->groups[tab->depth - 1].id : 0;
}

/* `workspace PANE<TAB>LAYOUT<TAB>DIR<TAB>LINE...` (termctl.h) */
static int workspace(CTUI_WM_TERM_MUX *mux, const char *param,
                     const CTUI_WM_TERM_CTL *ctl, CTUI_BUF *reply) {
  char *buf = strdup(param);
  char *ctl_fields[2 + 2 * TERM_CTL_MADE_MAX];
  int field_count = 0;

  for (char *text = buf, *title;
       text && field_count < (int)(sizeof ctl_fields / sizeof *ctl_fields);
       text = title) {
    title = strchr(text, CTUI_WM_TERM_LAUNCH_SEP);
    if (title) {
      *title++ = '\0';
    }

    ctl_fields[field_count++] = text;
  }

  int pane = field_count >= 2 ? atoi(ctl_fields[0]) : 0;
  CTUI_WM_TERM_PANE *term_pane =
      pane > 0 ? ctui_wm_term_mux_pane(mux, pane, NULL) : NULL;

  if (!term_pane || ctui_wm_term_mux_focus(mux, pane) != 0) {
    free(buf);
    return fail(reply, "no such pane");
  }

  CTUI_WM_TERM_PANE *made[TERM_CTL_MADE_MAX];
  int count = ctui_wm_term_mux_preset(mux, ctl_fields[1], made);

  if (count < 0) {
    free(buf);
    return fail(reply, "no such layout");
  }

  for (int i = 0; i < count; i++) {
    const char *dir = 2 + 2 * i < field_count ? ctl_fields[2 + 2 * i] : "";
    const char *line = 3 + 2 * i < field_count ? ctl_fields[3 + 2 * i] : "";

    if (!made[i]) {
      continue;
    }

    if (*dir) {
      free(made[i]->cwd);
      made[i]->cwd = strdup(dir);
    }

    if (*line && ctl->spawn_line) {
      ctl->spawn_line(ctl->ctx, made[i], line);
    }

    else if (ctl->spawn) {
      ctl->spawn(ctl->ctx, made[i]);
    }
  }

  ctui_wm_term_mux_focus(mux, pane);
  free(buf);
  return ok(reply);
}

/* the verbs that take nothing or one word, after the line's split */
static int run(CTUI_WM_TERM_MUX *mux, const char *action, const char *param,
               const CTUI_WM_TERM_CTL *ctl, CTUI_BUF *reply) {
  CTUI_WM_TERM_TAB *tab = ctui_wm_term_mux_active(mux);
  CTUI_WM_TERM_PANE *term_pane = ctui_wm_term_mux_focused(mux);
  CTUI_WM_TERM_PANE *made[TERM_CTL_MADE_MAX];
  CTUI_WM_TERM_DIR dir;
  int number = param ? atoi(param) : 0;

  if (strcmp(action, "ls") == 0 && !param) {
    CTUI_WM_MUX view;
    ctui_wm_term_mux_view(mux, &view);
    ctui_wm_mux_summary(&view, reply);
    ctui_wm_mux_free(&view);

    return CTUI_WM_TERM_CTL_OK;
  }

  if (strcmp(action, "launch") == 0 && param) {
    char *folder = strdup(param);
    char *line = folder ? strchr(folder, CTUI_WM_TERM_LAUNCH_SEP) : NULL;

    if (line) {
      *line++ = '\0';
    }

    int rc = -1;
    if (folder && (!line || !*line || ctl->spawn_line)) {
      CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_new_tab(
          mux, *folder ? folder : (term_pane ? term_pane->cwd : NULL));
      rc = !pane           ? -1
           : line && *line ? ctl->spawn_line(ctl->ctx, pane, line)
           : ctl->spawn    ? ctl->spawn(ctl->ctx, pane)
                           : 0;
    }

    free(folder);
    return rc == 0 ? ok(reply) : fail(reply, "it didn't start");
  }

  if (strcmp(action, "workspace") == 0 && param) {
    return workspace(mux, param, ctl, reply);
  }

  if (strcmp(action, "new-tab") == 0 && !param) {
    CTUI_WM_TERM_PANE *pane =
        ctui_wm_term_mux_new_tab(mux, term_pane ? term_pane->cwd : NULL);
    if (ctl->spawn_blank && pane) {
      ctl->spawn_blank(ctl->ctx, pane);
    }

    else {
      spawn_all(ctl, &pane, 1);
    }

    return ok(reply);
  }

  if (strcmp(action, "layout") == 0 && param) {
    number = term_pane ? ctui_wm_term_mux_preset(mux, param, made) : -1;
    if (number < 0) {
      return fail(reply, term_pane ? "no such layout" : "no pane");
    }

    spawn_all(ctl, made, number);
    return ok(reply);
  }

  if (strcmp(action, "arrange") == 0 && param) {
    number = ctui_wm_term_mux_arrange(mux, param, made, TERM_CTL_MADE_MAX);
    if (number < 0) {
      return fail(reply, "no such layout");
    }

    spawn_all(ctl, made,
              number < TERM_CTL_MADE_MAX ? number : TERM_CTL_MADE_MAX);
    return ok(reply);
  }

  if (strcmp(action, "group") == 0 && !param) {
    return ctui_wm_term_mux_group_left(mux) == 0
               ? ok(reply)
               : fail(reply, "no tab on the left");
  }

  if (strcmp(action, "ungroup") == 0 && !param) {
    return ctui_wm_term_mux_ungroup(mux) == 0 ? ok(reply)
                                              : fail(reply, "in no group");
  }

  if (strcmp(action, "fold") == 0 && !param) {
    return ctui_wm_term_mux_fold(mux, innermost(mux), -1) == 0
               ? ok(reply)
               : fail(reply, "in no group");
  }

  if (strcmp(action, "move-group") == 0 && param &&
      (strcmp(param, "left") == 0 || strcmp(param, "right") == 0)) {
    return ctui_wm_term_mux_move_group(mux, innermost(mux),
                                       param[0] == 'l' ? -1 : 1) == 0
               ? ok(reply)
               : fail(reply, "nowhere to move");
  }

  if (strcmp(action, "move-tab") == 0 && tab && param &&
      (strcmp(param, "left") == 0 || strcmp(param, "right") == 0)) {
    return ctui_wm_term_mux_move_tab(mux, tab->id, param[0] == 'l' ? -1 : 1) ==
                   0
               ? ok(reply)
               : fail(reply, "nowhere to move");
  }

  if (strcmp(action, "unsplit") == 0 && !param) {
    return tab && ctui_wm_term_mux_unsplit(mux, tab->id) == 0
               ? ok(reply)
               : fail(reply, "one pane");
  }

  if (strcmp(action, "tab") == 0 && number > 0) {
    /* one past the last tab is no error: the key just does nothing */
    if (number <= mux->tab_count) {
      ctui_wm_term_mux_focus_tab(mux, mux->tabs[number - 1]->id);
    }

    return ok(reply);
  }

  if (strcmp(action, "pane") == 0 && number > 0) {
    CTUI_WM_TERM_PANE *pane = tab ? ctui_wm_term_mux_nth(tab, number) : NULL;
    if (pane) {
      ctui_wm_term_mux_focus(mux, pane->id);
    }

    return ok(reply);
  }

  /* by id, as the supervisor's window list names them (the tabs' state) */
  if (strcmp(action, "tab-id") == 0 && number > 0) {
    return ctui_wm_term_mux_focus_tab(mux, number) == 0
               ? ok(reply)
               : fail(reply, "no such tab");
  }

  if (strcmp(action, "pane-id") == 0 && number > 0) {
    return ctui_wm_term_mux_focus(mux, number) == 0
               ? ok(reply)
               : fail(reply, "no such pane");
  }

  if (strcmp(action, "group-id") == 0 && number > 0) {
    return ctui_wm_term_mux_goto_group(mux, number) == 0
               ? ok(reply)
               : fail(reply, "no such group");
  }

  if (strcmp(action, "focus") == 0 && dir_of(param, &dir) == 0) {
    ctui_wm_term_mux_focus_dir(mux, ctl->area, dir);
    return ok(reply);
  }

  if (strcmp(action, "move-pane") == 0 && dir_of(param, &dir) == 0) {
    return ctui_wm_term_mux_move_pane(mux, ctl->area, dir) == 0
               ? ok(reply)
               : fail(reply, "nothing there");
  }

  if (strcmp(action, "close-pane") == 0 && !param) {
    return term_pane && ctui_wm_term_mux_close(mux, term_pane->id) == 0
               ? ok(reply)
               : fail(reply, "no pane");
  }

  if (strcmp(action, "dial") == 0 && !param) {
    char why[128] = "no dial";
    if (!term_pane) {
      return fail(reply, "no pane");
    }

    return ctl->redial && ctl->redial(ctl->ctx, term_pane, why, sizeof why) == 0
               ? ok(reply)
               : fail(reply, why);
  }

  if (strcmp(action, "rename-group") == 0 && param) {
    return ctui_wm_term_mux_rename_group(mux, innermost(mux), param) == 0
               ? ok(reply)
               : fail(reply, "in no group");
  }

  if (strcmp(action, "rename") == 0 && param) {
    if (!tab) {
      return fail(reply, "no tab");
    }

    ctui_wm_term_mux_rename_tab(tab, param);
    return ok(reply);
  }

  if ((strcmp(action, "arrange-menu") == 0 || strcmp(action, "rename") == 0 ||
       strcmp(action, "rename-group") == 0) &&
      !param) {
    return ctl->ask && ctl->ask(ctl->ctx, action) == 0
               ? ok(reply)
               : fail(reply, "can't ask");
  }

  ctui_buf_printf(reply, "unknown: %s", action);
  return CTUI_WM_TERM_CTL_UNKNOWN;
}

int ctui_wm_term_ctl(CTUI_WM_TERM_MUX *mux, const char *line,
                     const CTUI_WM_TERM_CTL *ctl, CTUI_BUF *reply) {
  while (*line == ' ' || *line == '\t') {
    line++;
  }

  size_t len = strcspn(line, "\r\n");
  const char *found = memchr(line, ' ', len);
  size_t alen = found ? (size_t)(found - line) : len;
  char *action = strndup(line, alen);
  char *param = NULL;

  if (found) {
    /* the rest is one parameter (a name may hold spaces), trimmed */
    const char *cur = found;
    while (cur < line + len && *cur == ' ') {
      cur++;
    }

    size_t plen = (size_t)(line + len - cur);
    while (plen && cur[plen - 1] == ' ') {
      plen--;
    }

    param = plen ? strndup(cur, plen) : NULL;
  }

  int rc = CTUI_WM_TERM_CTL_UNKNOWN;
  if (*action) {
    rc = run(mux, action, param, ctl, reply);
  }

  else {
    ctui_buf_printf(reply, "unknown: (nothing)");
  }

  free(action);
  free(param);
  return rc;
}

/* --- a zone's keys --- */

static int same_key(const CTUI_KEYPRESS_EVENT_DATA *a,
                    const CTUI_KEYPRESS_EVENT_DATA *b) {
  return a->type == b->type && a->ch == b->ch && a->mods == b->mods;
}

int ctui_wm_term_keys_add(CTUI_WM_TERM_KEYS *term_keys, const char *spec) {
  size_t len = strcspn(spec, " ");
  CTUI_KEYPRESS_EVENT_DATA data;

  if (ctui_key_parse(spec, len, &data) != 0) {
    return -1;
  }

  const char *line = spec + len;
  while (*line == ' ') {
    line++;
  }

  for (int i = 0; i < term_keys->count; i++) {
    if (same_key(&term_keys->keys[i].key, &data)) {
      free(term_keys->keys[i].line);
      term_keys->keys[i] = term_keys->keys[--term_keys->count];
      break;
    }
  }

  if (!*line) {
    return 0; /* unbound */
  }

  CTUI_WM_TERM_KEY *grown =
      realloc(term_keys->keys, (size_t)(term_keys->count + 1) * sizeof *grown);
  char *copy = strdup(line);

  if (!grown || !copy) {
    free(copy);
    if (grown) {
      term_keys->keys = grown;
    }

    return -1;
  }

  term_keys->keys = grown;
  term_keys->keys[term_keys->count++] =
      (CTUI_WM_TERM_KEY){.key = data, .line = copy};
  return 0;
}

const char *ctui_wm_term_keys_find(const CTUI_WM_TERM_KEYS *term_keys,
                                   const CTUI_KEYPRESS_EVENT_DATA *data) {
  for (int i = 0; i < term_keys->count; i++) {
    if (same_key(&term_keys->keys[i].key, data)) {
      return term_keys->keys[i].line;
    }
  }

  return NULL;
}

void ctui_wm_term_keys_free(CTUI_WM_TERM_KEYS *term_keys) {
  for (int i = 0; i < term_keys->count; i++) {
    free(term_keys->keys[i].line);
  }

  free(term_keys->keys);
  term_keys->keys = NULL;
  term_keys->count = 0;
}
