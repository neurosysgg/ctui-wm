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
static int layout_screens(const SUPER *super, const CHILD **out, int max) {
  int count = 0;
  for (int i = 0; i < super->child_count && count < max; i++) {
    const CHILD *child = &super->children[i];
    int seen = child->parked;

    for (int k = 0; k < count && !seen; k++) {
      seen = strcmp(out[k]->screen, child->screen) == 0;
    }

    if (!seen) {
      out[count++] = child;
    }
  }

  return count;
}

/* screen's running layout, from the zones as planned */
static void layout_state(const SUPER *super, const CHILD *any,
                         CTUI_WM_LAYOUT_STATE *st) {
  memset(st, 0, sizeof *st);
  snprintf(st->screen, sizeof st->screen, "%s", any->screen);
  st->w = any->out_w;
  st->h = any->out_h;
  st->scale = any->out_scale > 0 ? any->out_scale : 1;
  st->unsaved = super->layout_text != NULL;

  for (int i = 0;
       i < super->child_count && st->count < CTUI_WM_LAYOUT_MAX_ZONES; i++) {
    const CHILD *child = &super->children[i];
    if (child->cfg->backdrop || strcmp(child->screen, any->screen) != 0) {
      continue;
    }

    CTUI_WM_LZONE *z = &st->zones[st->count++];
    snprintf(z->name, sizeof z->name, "%s", child->zone);
    z->edge = child->cfg->edge;
    z->x = child->rect.x;
    z->y = child->rect.y;
    z->w = child->rect.w;
    z->h = child->rect.h;
  }
}

/* a hub role: KIND:SCREEN, into buf (ROLE_CAP) */
#define ROLE_CAP 96
static char *role(char *buf, const char *kind, const char *screen) {
  snprintf(buf, ROLE_CAP, "%s:%s", kind, screen);
  return buf;
}

void ctui_wm_super_layout_broadcast(SUPER *super) {
  const CHILD *screens[16] = {0};
  int count = layout_screens(super, screens, 16);
  CTUI_WM_LAYOUT_STATE *st = &super->layout_st;
  char rest[ROLE_CAP];

  for (int i = 0; i < count; i++) {
    layout_state(super, screens[i], st);
    CTUI_BUF buf = {0};

    ctui_wm_layout_state_write(&buf, st);
    ctui_wm_hub_broadcast(super->hub, role(rest, "layout", st->screen), buf.s);
    ctui_wm_hub_broadcast(super->hub, role(rest, "backdrop", st->screen),
                          buf.s);
    free(buf.s);
  }

  ctui_wm_super_nodes_changed(super, CTUI_WM_SUPER_NODES_ZONES);
}

void ctui_wm_super_layout_hello(SUPER *super, int client, const char *screen) {
  const CHILD *screens[16] = {0};
  int count = layout_screens(super, screens, 16);
  CTUI_WM_LAYOUT_STATE *st = &super->layout_st;

  for (int i = 0; i < count; i++) {
    if (strcmp(screens[i]->screen, screen) == 0) {
      layout_state(super, screens[i], st);
      CTUI_BUF buf = {0};

      ctui_wm_layout_state_write(&buf, st);
      ctui_wm_hub_send(super->hub, client, buf.s);
      free(buf.s);
    }
  }
}

CTUI_WM_CONFIG *ctui_wm_super_layout_config(SUPER *super, char *err,
                                            size_t err_cap) {
  if (!super->layout_text) {
    return ctui_wm_config_load(super->config_path, err, err_cap);
  }

  CTUI_WM_CONFIG *config = ctui_wm_config_parse(
      super->layout_text, super->config_path, err, err_cap);
  if (!config) {
    /* can't happen (it parsed when it was made): the file, then */
    ctui_logf(E_ERR, "[CTUI_WM:LAYOUT] - the edited layout: %s\n", err);
    free(super->layout_text);
    super->layout_text = NULL;

    return ctui_wm_config_load(super->config_path, err, err_cap);
  }

  return config;
}

void ctui_wm_super_layout_forget(SUPER *super) {
  if (super->layout_text) {
    ctui_logf(E_INF, "[CTUI_WM:LAYOUT] - reload: the file's layout wins\n");
    free(super->layout_text);
    super->layout_text = NULL;
  }
}

static int editing(const SUPER *super) {
  char rest[ROLE_CAP];
  const CHILD *screens[16];
  int count = layout_screens(super, screens, 16);

  for (int i = 0; i < count; i++) {
    if (ctui_wm_hub_count(super->hub,
                          role(rest, "layout", screens[i]->screen)) > 0) {
      return 1;
    }
  }

  return 0;
}

static void close_editors(SUPER *super) {
  char rest[ROLE_CAP];
  const CHILD *screens[16];
  int count = layout_screens(super, screens, 16);

  for (int i = 0; i < count; i++) {
    ctui_wm_hub_broadcast(super->hub, role(rest, "layout", screens[i]->screen),
                          "{\"layout_close\":true}");
  }
}

/* the editor on the screen's ctui-host (notes/kittyless.md z6b): a
 * see-through surface over the whole output, its default background at
 * kitty's 0.55. 1 when it started; 0 when the screen has no ctui-host
 * zone running */
static int host_editor(SUPER *super, const CHILD *child, const char *cfg) {
  const CHILD *at = ctui_wm_super_overlay_host(super, child->screen);
  if (!at || strcmp(at->screen, child->screen) != 0 || at->host < 0 ||
      !super->hosts[at->host].ctui) {
    return 0;
  }

  char out[96];
  char cols[32];
  char lines[32];

  snprintf(out, sizeof out, "output-name=%s", child->screen);
  snprintf(cols, sizeof cols, "columns=%dpx", child->out_w);
  snprintf(lines, sizeof lines, "lines=%dpx", child->out_h);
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
  const char *args[8] = {super->self_exe, "layout-editor", cfg};
  int count = 3;

  if (super->verbosity & E_INF) {
    args[count++] = "-v";
  }

  args[count++] = child->screen;
  args[count] = NULL;
  char dir[4096 + 16];

  snprintf(dir, sizeof dir, "%s/layout", super->state_dir);
  return ctui_wm_super_host_popup(super, at, args, dir, "ctui-wm-layout",
                                  panel);
}

/* one editor per screen: on its ctui-host, else a see-through `kitten
 * panel` of its own over the whole output (a shared kitty's opacity is
 * all its windows'), for as long as the editing lasts */
static void open_editors(SUPER *super) {
  const CHILD *screens[16];
  int count = layout_screens(super, screens, 16);
  char dir[4096 + 16];

  snprintf(dir, sizeof dir, "%s/layout", super->state_dir);
  ctui_wm_super_mkdir_p(dir);

  for (int i = 0; i < count; i++) {
    const CHILD *child = screens[i];
    char out[96];
    char cols[32];
    char lines[32];
    char config_path[4096 + 16];
    char sock[4096 + 96];

    snprintf(out, sizeof out, "--output-name=%s", child->screen);
    snprintf(cols, sizeof cols, "--columns=%dpx", child->out_w);
    snprintf(lines, sizeof lines, "--lines=%dpx", child->out_h);
    snprintf(config_path, sizeof config_path, "--config=%s",
             super->config_path);

    if (host_editor(super, child, config_path)) {
      ctui_logf(E_INF, "[CTUI_WM:LAYOUT] - editor on %s's ctui-host\n",
                child->screen);
      continue;
    }

    /* like a zone's: for driving it from outside (tests) */
    snprintf(sock, sizeof sock, "--listen-on=unix:%s/layout-%s.sock",
             super->runtime_dir, child->screen);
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
                            super->self_exe,
                            "layout-editor",
                            config_path};
    int argc = 0;

    while (argv[argc]) {
      argc++;
    }

    if (super->verbosity & E_INF) {
      argv[argc++] = "-v";
    }

    argv[argc++] = child->screen;
    CTUI_WM_SPAWN spawn = {.argv = argv,
                           .cwd = dir,
                           .in = CTUI_WM_SPAWN_INHERIT,
                           .out = CTUI_WM_SPAWN_INHERIT,
                           .err = CTUI_WM_SPAWN_INHERIT,
                           .flags = CTUI_WM_SPAWN_SESSION};
    CTUI_WM_PROC proc;
    pid_t pid = ctui_wm_spawn(&spawn, &proc) == 0 ? proc.pid : -1;

    ctui_logf(pid > 0 ? E_INF : E_ERR,
              "[CTUI_WM:LAYOUT] - editor on %s (pid %d)\n", child->screen,
              (int)pid);
  }

  super->layout_launched_at = ctui_wm_super_now_ms();
}

/* an editor's drag: screen's zones (px) as the new running layout */
static void layout_set(SUPER *super, const CTUI_JSON *msg) {
  const char *screen = ctui_json_str(ctui_json_get(msg, "screen"), "");
  const CTUI_JSON *zones_json = ctui_json_get(msg, "zones");
  const CHILD *any = NULL;

  for (int i = 0; i < super->child_count && !any; i++) {
    if (strcmp(super->children[i].screen, screen) == 0) {
      any = &super->children[i];
    }
  }

  if (!any || !zones_json || zones_json->type != CTUI_JSON_ARRAY) {
    return;
  }

  CTUI_WM_LZONE zones[CTUI_WM_LAYOUT_MAX_ZONES];
  int total = 0;

  for (int i = 0; i < zones_json->count && total < CTUI_WM_LAYOUT_MAX_ZONES;
       i++) {
    const CTUI_JSON *value = &zones_json->items[i];
    const char *name = ctui_json_str(ctui_json_get(value, "name"), "");
    const CHILD *child = ctui_wm_super_find_child(super, screen, name);
    int seen = 0;

    for (int j = 0; j < total && !seen; j++) {
      seen = strcmp(zones[j].name, name) == 0;
    }

    if (!child || child->cfg->backdrop || seen) {
      continue;
    }

    CTUI_WM_LZONE *z = &zones[total++];
    snprintf(z->name, sizeof z->name, "%s", name);
    z->edge = child->cfg->edge;
    z->x = ctui_json_int(ctui_json_get(value, "x"), child->rect.x);
    z->y = ctui_json_int(ctui_json_get(value, "y"), child->rect.y);
    z->w = ctui_json_int(ctui_json_get(value, "w"), child->rect.w);
    z->h = ctui_json_int(ctui_json_get(value, "h"), child->rect.h);
  }

  char *base = super->layout_text ? strdup(super->layout_text)
                                  : ctui_wm_config_read(super->config_path);
  char err[512];
  char *text =
      base ? ctui_wm_layout_rewrite(base, screen, zones, total, any->out_w,
                                    any->out_h, err, sizeof err)
           : NULL;

  if (!base) {
    snprintf(err, sizeof err, "%s: can't read it", super->config_path);
  }

  CTUI_WM_CONFIG *check =
      text ? ctui_wm_config_parse(text, super->config_path, err, sizeof err)
           : NULL;
  free(base);

  if (!check) {
    ctui_logf(E_WRN, "[CTUI_WM:LAYOUT] - can't apply the edit: %s\n", err);
    free(text);
    ctui_wm_super_layout_broadcast(super); /* the editor snaps back */

    return;
  }

  ctui_wm_config_free(check);
  free(super->layout_text);
  super->layout_text = text;
  super->layout_pending = 1;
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
static int layout_save(SUPER *super) {
  if (!super->layout_text) {
    return 0;
  }

  char real[PATH_MAX];
  char tmp[PATH_MAX + 16];
  char bak[PATH_MAX + 16];

  if (!realpath(super->config_path, real)) {
    snprintf(real, sizeof real, "%s", super->config_path);
  }

  snprintf(tmp, sizeof tmp, "%s.tmp", real);
  snprintf(bak, sizeof bak, "%s.bak", real);
  char *old = ctui_wm_config_read(real);
  /* both keep the config's mode (a 0600 one stays private), and the new
   * one is on disk before it replaces the old */
  struct stat file_info;
  mode_t mode = stat(real, &file_info) == 0 ? file_info.st_mode & 07777 : 0644;
  int ok = write_file(tmp, super->layout_text, mode) == 0;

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
  free(super->layout_text);
  super->layout_text = NULL;
  /* river's window manager reads the zones marked "windows" from the file */
  ctui_wm_super_wm_reload(super);
  ctui_wm_super_layout_broadcast(super); /* not unsaved any more */

  return 0;
}

void ctui_wm_super_layout_command(SUPER *super, int client,
                                  const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "toggle");
  int up = editing(super);
  long now = ctui_wm_super_now_ms();
  int launching = !up && super->layout_launched_at &&
                  now - super->layout_launched_at < 3000;

  ctui_logf(E_INF, "[CTUI_WM:LAYOUT] - %s%s\n", action,
            up          ? " (editing)"
            : launching ? " (starting)"
                        : "");
  if (strcmp(action, "set") == 0) {
    layout_set(super, msg);
  }

  else if (strcmp(action, "save") == 0) {
    layout_save(super);
    close_editors(super);
  }

  else if (strcmp(action, "revert") == 0) {
    if (super->layout_text) {
      ctui_wm_super_layout_forget(super);
      super->layout_pending = 1;
    }

    close_editors(super);
  }

  else if (strcmp(action, "close") == 0 ||
           (strcmp(action, "toggle") == 0 && up)) {
    close_editors(super); /* an unsaved layout keeps running */
  }

  else if ((strcmp(action, "edit") == 0 || strcmp(action, "toggle") == 0) &&
           !up && !launching) {
    open_editors(super);
  }
}
