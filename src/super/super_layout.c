/* the zone layout editor (`ctui-wm layout`): its overlays, the edited
 * layout until it's saved, and the running layout for the backdrops */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "layout.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <sys/stat.h>

/* the screens with a zone up (each once) */
static int layout_screens(const SUPER *sv, const CHILD **out, int max) {
  int n = 0;
  for (int i = 0; i < sv->child_count && n < max; i++) {
    const CHILD *c = &sv->children[i];
    int seen = c->parked;
    for (int k = 0; k < n && !seen; k++) {
      seen = strcmp(out[k]->screen, c->screen) == 0;
    }
    if (!seen) {
      out[n++] = c;
    }
  }
  return n;
}

/* screen's running layout, from the zones as planned */
static void layout_state(const SUPER *sv, const CHILD *any,
                         CTUI_WM_LAYOUT_STATE *st) {
  memset(st, 0, sizeof *st);
  snprintf(st->screen, sizeof st->screen, "%s", any->screen);
  st->w = any->out_w;
  st->h = any->out_h;
  st->scale = any->out_scale > 0 ? any->out_scale : 1;
  st->unsaved = sv->layout_text != NULL;
  for (int i = 0; i < sv->child_count && st->count < CTUI_WM_LAYOUT_MAX_ZONES;
       i++) {
    const CHILD *c = &sv->children[i];
    if (c->cfg->backdrop || strcmp(c->screen, any->screen) != 0) {
      continue;
    }
    CTUI_WM_LZONE *z = &st->zones[st->count++];
    snprintf(z->name, sizeof z->name, "%s", c->zone);
    z->edge = c->cfg->edge;
    z->x = c->rect.x, z->y = c->rect.y, z->w = c->rect.w, z->h = c->rect.h;
  }
}

/* a hub role: KIND:SCREEN, into buf (ROLE_CAP) */
#define ROLE_CAP 96
static char *role(char *buf, const char *kind, const char *screen) {
  snprintf(buf, ROLE_CAP, "%s:%s", kind, screen);
  return buf;
}

void ctui_wm_super_layout_broadcast(SUPER *sv) {
  const CHILD *screens[16] = {0};
  int n = layout_screens(sv, screens, 16);
  CTUI_WM_LAYOUT_STATE *st = &sv->layout_st;
  char r[ROLE_CAP];
  for (int i = 0; i < n; i++) {
    layout_state(sv, screens[i], st);
    CTUI_BUF b = {0};
    ctui_wm_layout_state_write(&b, st);
    ctui_wm_hub_broadcast(sv->hub, role(r, "layout", st->screen), b.s);
    ctui_wm_hub_broadcast(sv->hub, role(r, "backdrop", st->screen), b.s);
    free(b.s);
  }
  ctui_wm_super_nodes_changed(sv, CTUI_WM_SUPER_NODES_ZONES);
}

void ctui_wm_super_layout_hello(SUPER *sv, int client, const char *screen) {
  const CHILD *screens[16] = {0};
  int n = layout_screens(sv, screens, 16);
  CTUI_WM_LAYOUT_STATE *st = &sv->layout_st;
  for (int i = 0; i < n; i++) {
    if (strcmp(screens[i]->screen, screen) == 0) {
      layout_state(sv, screens[i], st);
      CTUI_BUF b = {0};
      ctui_wm_layout_state_write(&b, st);
      ctui_wm_hub_send(sv->hub, client, b.s);
      free(b.s);
    }
  }
}

CTUI_WM_CONFIG *ctui_wm_super_layout_config(SUPER *sv, char *err,
                                            size_t err_cap) {
  if (!sv->layout_text) {
    return ctui_wm_config_load(sv->config_path, err, err_cap);
  }
  CTUI_WM_CONFIG *cfg =
      ctui_wm_config_parse(sv->layout_text, sv->config_path, err, err_cap);
  if (!cfg) {
    /* can't happen (it parsed when it was made): the file, then */
    ctui_logf(E_ERR, "[CTUI_WM:LAYOUT] - the edited layout: %s\n", err);
    free(sv->layout_text);
    sv->layout_text = NULL;
    return ctui_wm_config_load(sv->config_path, err, err_cap);
  }
  return cfg;
}

void ctui_wm_super_layout_forget(SUPER *sv) {
  if (sv->layout_text) {
    ctui_logf(E_INF, "[CTUI_WM:LAYOUT] - reload: the file's layout wins\n");
    free(sv->layout_text);
    sv->layout_text = NULL;
  }
}

static int editing(const SUPER *sv) {
  char r[ROLE_CAP];
  const CHILD *screens[16];
  int n = layout_screens(sv, screens, 16);
  for (int i = 0; i < n; i++) {
    if (ctui_wm_hub_count(sv->hub, role(r, "layout", screens[i]->screen)) > 0) {
      return 1;
    }
  }
  return 0;
}

static void close_editors(SUPER *sv) {
  char r[ROLE_CAP];
  const CHILD *screens[16];
  int n = layout_screens(sv, screens, 16);
  for (int i = 0; i < n; i++) {
    ctui_wm_hub_broadcast(sv->hub, role(r, "layout", screens[i]->screen),
                          "{\"layout_close\":true}");
  }
}

/* the editor on the screen's ctui-host (notes/kittyless.md z6b): a
 * see-through surface over the whole output, its default background at
 * kitty's 0.55. 1 when it started; 0 when the screen has no ctui-host
 * zone running */
static int host_editor(SUPER *sv, const CHILD *c, const char *cfg) {
  const CHILD *at = ctui_wm_super_overlay_host(sv, c->screen);
  if (!at || strcmp(at->screen, c->screen) != 0 || at->host < 0 ||
      !sv->hosts[at->host].ctui) {
    return 0;
  }
  char out[96], cols[32], lines[32];
  snprintf(out, sizeof out, "output-name=%s", c->screen);
  snprintf(cols, sizeof cols, "columns=%dpx", c->out_w);
  snprintf(lines, sizeof lines, "lines=%dpx", c->out_h);
  const char *const panel[] = {out,
                               "layer=overlay",
                               "edge=none",
                               "margin-left=0",
                               "margin-top=0",
                               cols,
                               lines,
                               "focus-policy=exclusive",
                               "opacity=0.55",
                               NULL};
  const char *args[8] = {sv->self_exe, "layout-editor", cfg};
  int n = 3;
  if (sv->verbosity & E_INF) {
    args[n++] = "-v";
  }
  args[n++] = c->screen;
  args[n] = NULL;
  char dir[4096 + 16];
  snprintf(dir, sizeof dir, "%s/layout", sv->state_dir);
  return ctui_wm_super_host_popup(sv, at, args, dir, "ctui-wm-layout", panel);
}

/* one editor per screen: on its ctui-host, else a see-through `kitten
 * panel` of its own over the whole output (a shared kitty's opacity is
 * all its windows'), for as long as the editing lasts */
static void open_editors(SUPER *sv) {
  const CHILD *screens[16];
  int n = layout_screens(sv, screens, 16);
  char dir[4096 + 16];
  snprintf(dir, sizeof dir, "%s/layout", sv->state_dir);
  ctui_wm_super_mkdir_p(dir);
  for (int i = 0; i < n; i++) {
    const CHILD *c = screens[i];
    char out[96], cols[32], lines[32], cfg[4096 + 16], sock[4096 + 96];
    snprintf(out, sizeof out, "--output-name=%s", c->screen);
    snprintf(cols, sizeof cols, "--columns=%dpx", c->out_w);
    snprintf(lines, sizeof lines, "--lines=%dpx", c->out_h);
    snprintf(cfg, sizeof cfg, "--config=%s", sv->config_path);
    if (host_editor(sv, c, cfg)) {
      ctui_logf(E_INF, "[CTUI_WM:LAYOUT] - editor on %s's ctui-host\n",
                c->screen);
      continue;
    }
    /* like a zone's: for driving it from outside (tests) */
    snprintf(sock, sizeof sock, "--listen-on=unix:%s/layout-%s.sock",
             sv->runtime_dir, c->screen);
    const char *argv[32] = {"kitten",
                            "panel",
                            "--app-id=ctui-wm-layout",
                            out,
                            "--layer=overlay",
                            "--edge=none",
                            "--margin-left=0",
                            "--margin-top=0",
                            "--margin-right=0",
                            "--margin-bottom=0",
                            cols,
                            lines,
                            "--focus-policy=exclusive",
                            sock,
                            "-o",
                            "allow_remote_control=socket-only",
                            "-o",
                            "background_opacity=0.55",
                            "-o",
                            "auto_reload_config=-1",
                            sv->self_exe,
                            "layout-editor",
                            cfg};
    int argc = 0;
    while (argv[argc]) {
      argc++;
    }
    if (sv->verbosity & E_INF) {
      argv[argc++] = "-v";
    }
    argv[argc++] = c->screen;
    CTUI_WM_SPAWN s = {.argv = argv,
                       .cwd = dir,
                       .in = CTUI_WM_SPAWN_INHERIT,
                       .out = CTUI_WM_SPAWN_INHERIT,
                       .err = CTUI_WM_SPAWN_INHERIT,
                       .flags = CTUI_WM_SPAWN_SESSION};
    CTUI_WM_PROC p;
    pid_t pid = ctui_wm_spawn(&s, &p) == 0 ? p.pid : -1;
    ctui_logf(pid > 0 ? E_INF : E_ERR,
              "[CTUI_WM:LAYOUT] - editor on %s (pid %d)\n", c->screen,
              (int)pid);
  }
  sv->layout_launched_at = ctui_wm_super_now_ms();
}

/* an editor's drag: screen's zones (px) as the new running layout */
static void layout_set(SUPER *sv, const CTUI_JSON *msg) {
  const char *screen = ctui_json_str(ctui_json_get(msg, "screen"), "");
  const CTUI_JSON *zs = ctui_json_get(msg, "zones");
  const CHILD *any = NULL;
  for (int i = 0; i < sv->child_count && !any; i++) {
    if (strcmp(sv->children[i].screen, screen) == 0) {
      any = &sv->children[i];
    }
  }
  if (!any || !zs || zs->type != CTUI_JSON_ARRAY) {
    return;
  }
  CTUI_WM_LZONE zones[CTUI_WM_LAYOUT_MAX_ZONES];
  int n = 0;
  for (int i = 0; i < zs->count && n < CTUI_WM_LAYOUT_MAX_ZONES; i++) {
    const CTUI_JSON *v = &zs->items[i];
    const char *name = ctui_json_str(ctui_json_get(v, "name"), "");
    const CHILD *c = ctui_wm_super_find_child(sv, screen, name);
    int seen = 0;
    for (int j = 0; j < n && !seen; j++) {
      seen = strcmp(zones[j].name, name) == 0;
    }
    if (!c || c->cfg->backdrop || seen) {
      continue;
    }
    CTUI_WM_LZONE *z = &zones[n++];
    snprintf(z->name, sizeof z->name, "%s", name);
    z->edge = c->cfg->edge;
    z->x = ctui_json_int(ctui_json_get(v, "x"), c->rect.x);
    z->y = ctui_json_int(ctui_json_get(v, "y"), c->rect.y);
    z->w = ctui_json_int(ctui_json_get(v, "w"), c->rect.w);
    z->h = ctui_json_int(ctui_json_get(v, "h"), c->rect.h);
  }
  char *base = sv->layout_text ? strdup(sv->layout_text)
                               : ctui_wm_config_read(sv->config_path);
  char err[512];
  char *text = base ? ctui_wm_layout_rewrite(base, screen, zones, n, any->out_w,
                                             any->out_h, err, sizeof err)
                    : NULL;
  if (!base) {
    snprintf(err, sizeof err, "%s: can't read it", sv->config_path);
  }
  CTUI_WM_CONFIG *check =
      text ? ctui_wm_config_parse(text, sv->config_path, err, sizeof err)
           : NULL;
  free(base);
  if (!check) {
    ctui_logf(E_WRN, "[CTUI_WM:LAYOUT] - can't apply the edit: %s\n", err);
    free(text);
    ctui_wm_super_layout_broadcast(sv); /* the editor snaps back */
    return;
  }
  ctui_wm_config_free(check);
  free(sv->layout_text);
  sv->layout_text = text;
  sv->layout_pending = 1;
}

/* text into path, created or truncated with mode, then fsync'd; 0 or -1 */
static int write_file(const char *path, const char *text, mode_t mode) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
  if (fd < 0) {
    return -1;
  }
  size_t len = strlen(text);
  int ok = fchmod(fd, mode) == 0;
  while (ok && len) {
    ssize_t w = write(fd, text, len);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    ok = w > 0;
    if (ok) {
      text += w;
      len -= (size_t)w;
    }
  }
  ok = ok && fsync(fd) == 0;
  ok = close(fd) == 0 && ok;
  return ok ? 0 : -1;
}

/* the edited layout into the config file, the old one kept as .bak.
 * Written through a symlink (dotfiles) rather than replacing it */
static int layout_save(SUPER *sv) {
  if (!sv->layout_text) {
    return 0;
  }
  char real[PATH_MAX], tmp[PATH_MAX + 16], bak[PATH_MAX + 16];
  if (!realpath(sv->config_path, real)) {
    snprintf(real, sizeof real, "%s", sv->config_path);
  }
  snprintf(tmp, sizeof tmp, "%s.tmp", real);
  snprintf(bak, sizeof bak, "%s.bak", real);
  char *old = ctui_wm_config_read(real);
  /* both keep the config's mode (a 0600 one stays private), and the new
   * one is on disk before it replaces the old */
  struct stat st;
  mode_t mode = stat(real, &st) == 0 ? st.st_mode & 07777 : 0644;
  int ok = write_file(tmp, sv->layout_text, mode) == 0;
  if (ok && old) {
    write_file(bak, old, mode);
  }
  ok = ok && rename(tmp, real) == 0;
  free(old);
  if (!ok) {
    ctui_logf(E_ERR, "[CTUI_WM:LAYOUT] - can't write %s: %s\n", real,
              strerror(errno));
    unlink(tmp);
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:LAYOUT] - saved to %s (the old one: %s)\n", real,
            bak);
  free(sv->layout_text);
  sv->layout_text = NULL;
  /* river's window manager reads the zones marked "windows" from the file */
  ctui_wm_super_wm_reload(sv);
  ctui_wm_super_layout_broadcast(sv); /* not unsaved any more */
  return 0;
}

void ctui_wm_super_layout_command(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "toggle");
  int up = editing(sv);
  long now = ctui_wm_super_now_ms();
  int launching =
      !up && sv->layout_launched_at && now - sv->layout_launched_at < 3000;
  ctui_logf(E_INF, "[CTUI_WM:LAYOUT] - %s%s\n", action,
            up          ? " (editing)"
            : launching ? " (starting)"
                        : "");
  if (strcmp(action, "set") == 0) {
    layout_set(sv, msg);
  } else if (strcmp(action, "save") == 0) {
    layout_save(sv);
    close_editors(sv);
  } else if (strcmp(action, "revert") == 0) {
    if (sv->layout_text) {
      ctui_wm_super_layout_forget(sv);
      sv->layout_pending = 1;
    }
    close_editors(sv);
  } else if (strcmp(action, "close") == 0 ||
             (strcmp(action, "toggle") == 0 && up)) {
    close_editors(sv); /* an unsaved layout keeps running */
  } else if ((strcmp(action, "edit") == 0 || strcmp(action, "toggle") == 0) &&
             !up && !launching) {
    open_editors(sv);
  }
}
