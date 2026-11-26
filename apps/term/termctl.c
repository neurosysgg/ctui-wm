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
static void spawn_all(const CTUI_WM_TERM_CTL *c, CTUI_WM_TERM_PANE **made,
                      int n) {
  for (int i = 0; i < n; i++) {
    if (made[i] && c->spawn) {
      c->spawn(c->ctx, made[i]);
    }
  }
}

static int dir_of(const char *s, CTUI_WM_TERM_DIR *d) {
  /* kitty's names too (the WM sends top / bottom) */
  static const struct {
    const char *name;
    CTUI_WM_TERM_DIR dir;
  } NAMES[] = {{"left", CTUI_WM_TERM_LEFT}, {"right", CTUI_WM_TERM_RIGHT},
               {"up", CTUI_WM_TERM_UP},     {"top", CTUI_WM_TERM_UP},
               {"down", CTUI_WM_TERM_DOWN}, {"bottom", CTUI_WM_TERM_DOWN}};
  for (size_t i = 0; s && i < sizeof NAMES / sizeof *NAMES; i++) {
    if (strcmp(s, NAMES[i].name) == 0) {
      *d = NAMES[i].dir;
      return 0;
    }
  }
  return -1;
}

static int innermost(const CTUI_WM_TERM_MUX *m) {
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(m);
  return t && t->depth ? t->groups[t->depth - 1].id : 0;
}

/* `workspace PANE<TAB>LAYOUT<TAB>DIR<TAB>LINE...` (termctl.h) */
static int workspace(CTUI_WM_TERM_MUX *m, const char *param,
                     const CTUI_WM_TERM_CTL *c, CTUI_BUF *reply) {
  char *buf = strdup(param);
  char *f[2 + 2 * TERM_CTL_MADE_MAX];
  int nf = 0;
  for (char *s = buf, *t; s && nf < (int)(sizeof f / sizeof *f); s = t) {
    t = strchr(s, CTUI_WM_TERM_LAUNCH_SEP);
    if (t) {
      *t++ = '\0';
    }
    f[nf++] = s;
  }
  int pane = nf >= 2 ? atoi(f[0]) : 0;
  CTUI_WM_TERM_PANE *p = pane > 0 ? ctui_wm_term_mux_pane(m, pane, NULL) : NULL;
  if (!p || ctui_wm_term_mux_focus(m, pane) != 0) {
    free(buf);
    return fail(reply, "no such pane");
  }
  CTUI_WM_TERM_PANE *made[TERM_CTL_MADE_MAX];
  int n = ctui_wm_term_mux_preset(m, f[1], made);
  if (n < 0) {
    free(buf);
    return fail(reply, "no such layout");
  }
  for (int i = 0; i < n; i++) {
    const char *dir = 2 + 2 * i < nf ? f[2 + 2 * i] : "";
    const char *line = 3 + 2 * i < nf ? f[3 + 2 * i] : "";
    if (!made[i]) {
      continue;
    }
    if (*dir) {
      free(made[i]->cwd);
      made[i]->cwd = strdup(dir);
    }
    if (*line && c->spawn_line) {
      c->spawn_line(c->ctx, made[i], line);
    } else if (c->spawn) {
      c->spawn(c->ctx, made[i]);
    }
  }
  ctui_wm_term_mux_focus(m, pane);
  free(buf);
  return ok(reply);
}

/* the verbs that take nothing or one word, after the line's split */
static int run(CTUI_WM_TERM_MUX *m, const char *action, const char *param,
               const CTUI_WM_TERM_CTL *c, CTUI_BUF *reply) {
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(m);
  CTUI_WM_TERM_PANE *f = ctui_wm_term_mux_focused(m);
  CTUI_WM_TERM_PANE *made[TERM_CTL_MADE_MAX];
  CTUI_WM_TERM_DIR dir;
  int n = param ? atoi(param) : 0;
  if (strcmp(action, "ls") == 0 && !param) {
    CTUI_WM_MUX v;
    ctui_wm_term_mux_view(m, &v);
    ctui_wm_mux_summary(&v, reply);
    ctui_wm_mux_free(&v);
    return CTUI_WM_TERM_CTL_OK;
  }
  if (strcmp(action, "launch") == 0 && param) {
    char *folder = strdup(param);
    char *line = folder ? strchr(folder, CTUI_WM_TERM_LAUNCH_SEP) : NULL;
    if (line) {
      *line++ = '\0';
    }
    int rc = -1;
    if (folder && (!line || !*line || c->spawn_line)) {
      CTUI_WM_TERM_PANE *p =
          ctui_wm_term_mux_new_tab(m, *folder ? folder : (f ? f->cwd : NULL));
      rc = !p              ? -1
           : line && *line ? c->spawn_line(c->ctx, p, line)
           : c->spawn      ? c->spawn(c->ctx, p)
                           : 0;
    }
    free(folder);
    return rc == 0 ? ok(reply) : fail(reply, "it didn't start");
  }
  if (strcmp(action, "workspace") == 0 && param) {
    return workspace(m, param, c, reply);
  }
  if (strcmp(action, "new-tab") == 0 && !param) {
    CTUI_WM_TERM_PANE *p = ctui_wm_term_mux_new_tab(m, f ? f->cwd : NULL);
    if (c->spawn_blank && p) {
      c->spawn_blank(c->ctx, p);
    } else {
      spawn_all(c, &p, 1);
    }
    return ok(reply);
  }
  if (strcmp(action, "layout") == 0 && param) {
    n = f ? ctui_wm_term_mux_preset(m, param, made) : -1;
    if (n < 0) {
      return fail(reply, f ? "no such layout" : "no pane");
    }
    spawn_all(c, made, n);
    return ok(reply);
  }
  if (strcmp(action, "arrange") == 0 && param) {
    n = ctui_wm_term_mux_arrange(m, param, made, TERM_CTL_MADE_MAX);
    if (n < 0) {
      return fail(reply, "no such layout");
    }
    spawn_all(c, made, n < TERM_CTL_MADE_MAX ? n : TERM_CTL_MADE_MAX);
    return ok(reply);
  }
  if (strcmp(action, "group") == 0 && !param) {
    return ctui_wm_term_mux_group_left(m) == 0
               ? ok(reply)
               : fail(reply, "no tab on the left");
  }
  if (strcmp(action, "ungroup") == 0 && !param) {
    return ctui_wm_term_mux_ungroup(m) == 0 ? ok(reply)
                                            : fail(reply, "in no group");
  }
  if (strcmp(action, "fold") == 0 && !param) {
    return ctui_wm_term_mux_fold(m, innermost(m), -1) == 0
               ? ok(reply)
               : fail(reply, "in no group");
  }
  if (strcmp(action, "move-group") == 0 && param &&
      (strcmp(param, "left") == 0 || strcmp(param, "right") == 0)) {
    return ctui_wm_term_mux_move_group(m, innermost(m),
                                       param[0] == 'l' ? -1 : 1) == 0
               ? ok(reply)
               : fail(reply, "nowhere to move");
  }
  if (strcmp(action, "move-tab") == 0 && t && param &&
      (strcmp(param, "left") == 0 || strcmp(param, "right") == 0)) {
    return ctui_wm_term_mux_move_tab(m, t->id, param[0] == 'l' ? -1 : 1) == 0
               ? ok(reply)
               : fail(reply, "nowhere to move");
  }
  if (strcmp(action, "unsplit") == 0 && !param) {
    return t && ctui_wm_term_mux_unsplit(m, t->id) == 0
               ? ok(reply)
               : fail(reply, "one pane");
  }
  if (strcmp(action, "tab") == 0 && n > 0) {
    /* one past the last tab is no error: the key just does nothing */
    if (n <= m->tab_count) {
      ctui_wm_term_mux_focus_tab(m, m->tabs[n - 1]->id);
    }
    return ok(reply);
  }
  if (strcmp(action, "pane") == 0 && n > 0) {
    CTUI_WM_TERM_PANE *p = t ? ctui_wm_term_mux_nth(t, n) : NULL;
    if (p) {
      ctui_wm_term_mux_focus(m, p->id);
    }
    return ok(reply);
  }
  /* by id, as the supervisor's window list names them (the tabs' state) */
  if (strcmp(action, "tab-id") == 0 && n > 0) {
    return ctui_wm_term_mux_focus_tab(m, n) == 0 ? ok(reply)
                                                 : fail(reply, "no such tab");
  }
  if (strcmp(action, "pane-id") == 0 && n > 0) {
    return ctui_wm_term_mux_focus(m, n) == 0 ? ok(reply)
                                             : fail(reply, "no such pane");
  }
  if (strcmp(action, "group-id") == 0 && n > 0) {
    return ctui_wm_term_mux_goto_group(m, n) == 0
               ? ok(reply)
               : fail(reply, "no such group");
  }
  if (strcmp(action, "focus") == 0 && dir_of(param, &dir) == 0) {
    ctui_wm_term_mux_focus_dir(m, c->area, dir);
    return ok(reply);
  }
  if (strcmp(action, "move-pane") == 0 && dir_of(param, &dir) == 0) {
    return ctui_wm_term_mux_move_pane(m, c->area, dir) == 0
               ? ok(reply)
               : fail(reply, "nothing there");
  }
  if (strcmp(action, "close-pane") == 0 && !param) {
    return f && ctui_wm_term_mux_close(m, f->id) == 0 ? ok(reply)
                                                      : fail(reply, "no pane");
  }
  if (strcmp(action, "dial") == 0 && !param) {
    char why[128] = "no dial";
    if (!f) {
      return fail(reply, "no pane");
    }
    return c->redial && c->redial(c->ctx, f, why, sizeof why) == 0
               ? ok(reply)
               : fail(reply, why);
  }
  if (strcmp(action, "rename-group") == 0 && param) {
    return ctui_wm_term_mux_rename_group(m, innermost(m), param) == 0
               ? ok(reply)
               : fail(reply, "in no group");
  }
  if (strcmp(action, "rename") == 0 && param) {
    if (!t) {
      return fail(reply, "no tab");
    }
    ctui_wm_term_mux_rename_tab(t, param);
    return ok(reply);
  }
  if ((strcmp(action, "arrange-menu") == 0 || strcmp(action, "rename") == 0 ||
       strcmp(action, "rename-group") == 0) &&
      !param) {
    return c->ask && c->ask(c->ctx, action) == 0 ? ok(reply)
                                                 : fail(reply, "can't ask");
  }
  ctui_buf_printf(reply, "unknown: %s", action);
  return CTUI_WM_TERM_CTL_UNKNOWN;
}

int ctui_wm_term_ctl(CTUI_WM_TERM_MUX *m, const char *line,
                     const CTUI_WM_TERM_CTL *c, CTUI_BUF *reply) {
  while (*line == ' ' || *line == '\t') {
    line++;
  }
  size_t len = strcspn(line, "\r\n");
  const char *sp = memchr(line, ' ', len);
  size_t alen = sp ? (size_t)(sp - line) : len;
  char *action = strndup(line, alen);
  char *param = NULL;
  if (sp) {
    /* the rest is one parameter (a name may hold spaces), trimmed */
    const char *p = sp;
    while (p < line + len && *p == ' ') {
      p++;
    }
    size_t plen = (size_t)(line + len - p);
    while (plen && p[plen - 1] == ' ') {
      plen--;
    }
    param = plen ? strndup(p, plen) : NULL;
  }
  int rc = CTUI_WM_TERM_CTL_UNKNOWN;
  if (*action) {
    rc = run(m, action, param, c, reply);
  } else {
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

int ctui_wm_term_keys_add(CTUI_WM_TERM_KEYS *ks, const char *spec) {
  size_t n = strcspn(spec, " ");
  CTUI_KEYPRESS_EVENT_DATA k;
  if (ctui_key_parse(spec, n, &k) != 0) {
    return -1;
  }
  const char *line = spec + n;
  while (*line == ' ') {
    line++;
  }
  for (int i = 0; i < ks->count; i++) {
    if (same_key(&ks->keys[i].key, &k)) {
      free(ks->keys[i].line);
      ks->keys[i] = ks->keys[--ks->count];
      break;
    }
  }
  if (!*line) {
    return 0; /* unbound */
  }
  CTUI_WM_TERM_KEY *grown =
      realloc(ks->keys, (size_t)(ks->count + 1) * sizeof *grown);
  char *copy = strdup(line);
  if (!grown || !copy) {
    free(copy);
    if (grown) {
      ks->keys = grown;
    }
    return -1;
  }
  ks->keys = grown;
  ks->keys[ks->count++] = (CTUI_WM_TERM_KEY){.key = k, .line = copy};
  return 0;
}

const char *ctui_wm_term_keys_find(const CTUI_WM_TERM_KEYS *ks,
                                   const CTUI_KEYPRESS_EVENT_DATA *k) {
  for (int i = 0; i < ks->count; i++) {
    if (same_key(&ks->keys[i].key, k)) {
      return ks->keys[i].line;
    }
  }
  return NULL;
}

void ctui_wm_term_keys_free(CTUI_WM_TERM_KEYS *ks) {
  for (int i = 0; i < ks->count; i++) {
    free(ks->keys[i].line);
  }
  free(ks->keys);
  ks->keys = NULL;
  ks->count = 0;
}
