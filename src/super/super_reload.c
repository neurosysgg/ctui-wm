/* keeping the zones that didn't change: their signatures, a reload that
 * restarts only the rest (moving a running zone in place), and a re-exec
 * handing the running zones to the new binary. kill/readlink are POSIX,
 * pidfds Linux; not C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "base/hostmsg.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/syscall.h>

/* what decides whether a running zone can stay: how it's started (its
 * whole command line; a shared one's host options too) and what it shows.
 * A backdrop's lines follow the other zones by the hub (the layout
 * broadcast), not by a restart. Equal signatures, equal zone -- across a
 * reload, and across a re-exec, where the new binary compares its own
 * signatures against the ones the old one handed over. A terminal zone's
 * key maps are left out: the zone's own "keys" are in its content
 * anyway, and a new binary's new default keys mustn't end every shell in
 * it (they come with the zone's next start). The same for the __atexit__
 * watcher (ATEXIT_PY): zones older than it keep their helper until their
 * next start. */
int ctui_wm_super_sig_skips(const char *opt) {
  char ax[CTUI_WM_SUPER_PATH_CAP];
  const char *w = ctui_wm_super_atexit_watcher(ax, sizeof ax);
  return strncmp(opt, "map=", 4) == 0 ||
         (strncmp(opt, "watcher=", 8) == 0 && strcmp(opt + 8, w) == 0);
}

static void child_sig(const SUPER *super, const CHILD *child, const HOST *hosts,
                      const CTUI_JSON *look, CTUI_BUF *buf) {
  ARGV built;
  ctui_wm_super_build_argv(super, child, &built);
  ctui_buf_printf(buf, "%s/%s\x1e", child->screen, child->zone);

  for (int i = 0; i < built.argc; i++) {
    if (strcmp(built.argv[i], "-o") == 0 && i + 1 < built.argc &&
        ctui_wm_super_sig_skips(built.argv[i + 1])) {
      i++;
      continue;
    }

    ctui_buf_printf(buf, "%s\x1f", built.argv[i]);
  }

  ctui_buf_add(buf, "\x1e", 1);
  ctui_json_write(buf, child->cfg->content);

  if (child->cfg->padding) {
    /* only when there is one: the zones without keep the signature an
     * older binary handed over */
    ctui_buf_add(buf,
                 "\x1e"
                 "padding",
                 8);
    ctui_json_write(buf, child->cfg->padding);
  }

  /* a zone draws its controls in the config's "look" (widgets/drawn.h),
   * the backdrop its face and lines: a new one restarts them, not the
   * terminal (its shells); only when there is one, as the padding */
  const char *widget =
      ctui_json_str(ctui_json_get(child->cfg->content, "widget"), "");
  if (look && (child->cfg->backdrop || strcmp(widget, "terminal") != 0)) {
    ctui_buf_add(buf,
                 "\x1e"
                 "look",
                 5);
    ctui_json_write(buf, look);
  }

  if (child->host >= 0) {
    ctui_buf_add(buf,
                 "\x1e"
                 "host",
                 5);
    const ARGV *args = &hosts[child->host].opts;

    for (int i = 0; i < args->argc; i++) {
      ctui_buf_printf(buf, "\x1f%s", args->argv[i]);
    }
  }
}

/* the signatures of `count` planned children under a config whose "look" is
 * look, malloc'd (free with sigs_free) */
static char **plan_sigs(const SUPER *super, const CHILD *children, int count,
                        const HOST *hosts, const CTUI_JSON *look) {
  char **sigs = calloc((size_t)(count ? count : 1), sizeof(*sigs));
  for (int i = 0; i < count; i++) {
    CTUI_BUF buf = {0};
    child_sig(super, &children[i], hosts, look, &buf);
    sigs[i] = buf.s;
  }

  return sigs;
}

/* works on a signature an older binary handed over, too (one whose
 * backdrop signatures still carried the other zones' rects: those restart
 * once) */
char *ctui_wm_super_sig_without_maps(const char *sig) {
  char *out = malloc(strlen(sig) + 1);
  char *out_at = out;
  const char *cur = sig;

  while (*cur) {
    int token = cur == sig || cur[-1] == '\x1e' || cur[-1] == '\x1f';
    if (token && strncmp(cur,
                         "-o\x1f"
                         "map=",
                         7) == 0) {
      const char *end = strchr(cur + 3, '\x1f');
      if (end) {
        cur = end + 1;
        continue;
      }
    }

    *out_at++ = *cur++;
  }

  *out_at = '\0';
  return out;
}

char *ctui_wm_super_geo_free(const char *sig) {
  /* box=: the zone command's --box, which a move tells the zone through
   * ctui_wm_super_box_write() */
  static const char *keys[] = {
      "margin-left=", "margin-top=", "margin-right=", "margin-bottom=",
      "columns=",     "lines=",      "box="};
  size_t len = strlen(sig);
  char *out = malloc(len + 1);
  size_t off = 0;
  const char *cur = strchr(sig, '\x1e'); /* the argv: up to the next one */
  const char *end = cur ? strchr(cur + 1, '\x1e') : NULL;

  if (!cur || !end) {
    memcpy(out, sig, len + 1);
    return out;
  }

  cur++;
  memcpy(out, sig, (size_t)(cur - sig));
  off = (size_t)(cur - sig);

  while (cur < end) {
    const char *tok_end = memchr(cur, '\x1f', (size_t)(end - cur));
    tok_end = tok_end ? tok_end : end;
    const char *key = cur + (strncmp(cur, "--", 2) == 0 ? 2 : 0);
    size_t keep = (size_t)(tok_end - cur);

    for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) {
      size_t text_len = strlen(keys[i]);
      if ((size_t)(tok_end - key) >= text_len &&
          strncmp(key, keys[i], text_len) == 0) {
        keep = (size_t)(key - cur) + text_len;
      }
    }

    memcpy(out + off, cur, keep);
    off += keep;
    cur = tok_end;

    if (cur < end) {
      out[off++] = *cur++; /* the \x1f */
    }
  }

  memcpy(out + off, end, len - (size_t)(end - sig) + 1);
  return out;
}

/* kitty's resize-os-window --action=os-panel on `child`'s surface with the
 * panel settings set (all of them, or with incremental only those). 0, or
 * -1 if kitty refused */
static int panel_call(const SUPER *super, const CHILD *child, const ARGV *set,
                      int incremental) {
  if (child->host >= 0 && super->hosts[child->host].ctui) {
    /* ctui-host takes the lines on top of what the surface has, either way */
    char name[CTUI_WM_HOSTMSG_NAME];
    char msg[CTUI_WM_HOSTMSG_MAX];
    snprintf(name, sizeof name, "%s/%s", child->screen, child->zone);
    int len = ctui_wm_hostmsg_build(msg, sizeof msg, "set", name,
                                    (const char *const *)set->argv, set->argc);

    return len < 0 ? -1
                   : ctui_wm_super_host_send(&super->hosts[child->host], msg,
                                             (size_t)len, -1);
  }

  const char **list = calloc((size_t)set->argc + 1, sizeof *list);
  if (list == NULL) {
    return -1;
  }

  for (int i = 0; i < set->argc; i++) {
    list[i] = set->argv[i];
  }

  char match[160];
  snprintf(match, sizeof match, "var:" CTUI_WM_ZONE_VAR "=%s/%s", child->screen,
           child->zone);
  CTUI_WM_KITTY_FIELD fields[4] = {CTUI_WM_KF_STR("action", "os-panel"),
                                   CTUI_WM_KF_LIST("os_panel", list)};
  int count = 2;

  if (incremental) {
    fields[count++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_BOOL("incremental", 1);
  }

  /* a kitty of its own: its one OS window (kitty dedups by it) */
  fields[count++] = child->host >= 0
                        ? (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_STR("match", match)
                        : (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_BOOL("all", 1);

  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s",
           ctui_wm_super_child_socket(super, child));
  CTUI_JSON *data = NULL;
  int rc = ctui_wm_kitty_send(&kitty, "resize-os-window", fields, count, &data);

  ctui_json_free(data);
  free(list);
  return rc;
}

/* a SIGWINCH to `child`'s zone process, so it reads its new box: kitty sends
 * one only when the cell grid changes, and a bar a few px taller keeps
 * its one row. A shared zone's process is child->pid; a zone of its own is
 * its kitty's one window, kitty's active one */
static void box_nudge(const SUPER *super, const CHILD *child) {
  if (child->host >= 0 && super->hosts[child->host].ctui) {
    return; /* the host sends its new grid itself */
  }

  if (child->host >= 0) {
    kill(child->pid, SIGWINCH);
    return;
  }

  const char *sigs[] = {"SIGWINCH", NULL};
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_LIST("signals", sigs)};
  CTUI_WM_KITTY kitty = {0};

  snprintf(kitty.path, sizeof kitty.path, "%s",
           ctui_wm_super_child_socket(super, child));
  ctui_wm_kitty_send(&kitty, "signal-child", fields, 1, NULL);
}

/* moves a running zone's surface to `child`'s rect in place (the full panel
 * settings), so its shells and tabs live on. 0, or -1 if kitty refused
 * (logged). */
static int move_zone(const SUPER *super, const CHILD *child) {
  ARGV set;
  ctui_wm_super_panel_settings(child, &set);
  ctui_wm_super_box_write(child);
  int rc = panel_call(super, child, &set, 0);

  if (rc == 0 &&
      strcmp(ctui_json_str(ctui_json_get(child->cfg->content, "widget"), ""),
             "terminal") != 0) {
    box_nudge(super, child);
  }

  ctui_logf(rc == 0 ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - %s/%s moved to %dx%d @ %d,%d: %s\n",
            child->screen, child->zone, child->rect.w, child->rect.h,
            child->rect.x, child->rect.y, rc == 0 ? "ok" : "failed");
  return rc;
}

/* gives `child`'s surface the keyboard: an on-demand layer surface gets it only
 * from a click (river has no request for it), and "exclusive" only takes
 * it above the windows -- so for a moment the zone is an exclusive top
 * (or overlay) surface, then back to its own layer, on demand, keeping
 * the focus. The way back waits CTUI_WM_SUPER_UNFLIP_MS
 * (ctui_wm_super_zone_unflip): kitty applies panel changes async, and
 * both in river's same round lost the grab (seen with Alt+Tab's popup
 * closing meanwhile). 0, or -1 if kitty didn't answer */
int ctui_wm_super_focus_zone(SUPER *super, const CHILD *child) {
  ARGV set;
  ctui_wm_super_argv_reset(&set);
  ctui_wm_super_arg(&set, "layer=%s",
                    strcmp(child->cfg->layer, "overlay") == 0 ? "overlay"
                                                              : "top");
  ctui_wm_super_arg(&set, "focus-policy=exclusive");

  if (panel_call(super, child, &set, 1) != 0) {
    return -1;
  }

  super->children[child - super->children].unflip_at_ms =
      ctui_wm_super_now_ms() + CTUI_WM_SUPER_UNFLIP_MS;
  return 0;
}

int ctui_wm_super_zone_unflip(const SUPER *super, const CHILD *child) {
  ARGV set;
  ctui_wm_super_argv_reset(&set);
  ctui_wm_super_arg(&set, "layer=%s", child->cfg->layer);
  ctui_wm_super_arg(&set, "focus-policy=on-demand");

  return panel_call(super, child, &set, 1);
}

void ctui_wm_super_zone_focus_later(SUPER *super, const char *name,
                                    long in_ms) {
  for (int i = 0; i < super->child_count; i++) {
    CHILD *child = &super->children[i];
    size_t len = strlen(child->screen);

    if (!child->parked && strncmp(name, child->screen, len) == 0 &&
        name[len] == '/' && strcmp(name + len + 1, child->zone) == 0) {
      child->focus_at_ms = ctui_wm_super_now_ms() + in_ms;
      child->focus_tries = 0;
    }
  }
}

static void sigs_free(char **sigs, int count) {
  for (int i = 0; i < count; i++) {
    free(sigs[i]);
  }

  free(sigs);
}

enum { PARK_PARK = 1, PARK_ATTACH };

/* ctui-host told a ctui zone's monitor went (its link kept without a
 * surface) or came back (its surface made again, at its settings now) */
static void park(SUPER *super, const CHILD *child, int what) {
  const HOST *host = &super->hosts[child->host];
  char msg[CTUI_WM_HOSTMSG_MAX];
  int len =
      what == PARK_ATTACH
          ? ctui_wm_super_ctui_zone_msg(super, child, "attach", msg, sizeof msg)
          : snprintf(msg, sizeof msg, "park %s/%s\n", child->screen,
                     child->zone);
  int ok = len > 0 && (size_t)len < sizeof msg &&
           ctui_wm_super_host_send(host, msg, (size_t)len, -1) == 0;

  ctui_logf(ok ? E_INF : E_WRN, "[CTUI_WM:SUPER] - %s/%s %s%s\n", child->screen,
            child->zone, what == PARK_ATTACH ? "attached again" : "parked",
            ok ? "" : ": ctui-host didn't take it");
}

/* a running ctui-host whose binary isn't the one installed now (a new
 * build): told to re-exec, keeping its surfaces (notes/terminal.md
 * "ctui-host re-exec"). After a reload, and after a re-exec of ours has
 * adopted the hosts (session 351: an install re-exec'd the supervisor,
 * which kept the old host, and every popup of the new build was refused
 * as "an app of another build") */
void ctui_wm_super_host_update(SUPER *super, const HOST *host) {
  if (!host->ctui || host->pid <= 0) {
    return;
  }

  ARGV args;
  ctui_wm_super_build_host_argv(super, host, &args);

  char proc[64];
  snprintf(proc, sizeof proc, "/proc/%d/exe", (int)host->pid);
  struct stat now;
  struct stat running;

  if (args.overflow || stat(args.argv[0], &now) != 0 ||
      stat(proc, &running) != 0 ||
      (now.st_dev == running.st_dev && now.st_ino == running.st_ino)) {
    return;
  }

  static const char msg[] = "exec host\n";
  int ok = ctui_wm_super_host_send(host, msg, sizeof msg - 1, -1) == 0;

  ctui_logf(ok ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - ctui-host (pid %d) is an older build: %s\n",
            (int)host->pid,
            ok ? "re-exec asked" : "it didn't take the message");
}

void ctui_wm_super_reload(SUPER *super) {
  char err[512];
  CTUI_WM_CONFIG *config = ctui_wm_super_layout_config(super, err, sizeof err);

  if (!config) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - reload failed, keeping the running "
              "config: %s\n",
              err);
    return;
  }

  ctui_wm_super_kitty_warn(super, config);
  CHILD *next;
  HOST *hosts;
  int count = ctui_wm_super_plan_children(super, config, &next);
  int new_h = ctui_wm_super_plan_hosts(super, next, count, &hosts);

  /* a running host with the same options keeps running (and so can the
   * unchanged zones in it) */
  for (int i = 0; i < new_h; i++) {
    for (int j = 0; j < super->host_count; j++) {
      HOST *old = &super->hosts[j];
      if (old->pid > 0 && ctui_wm_super_argv_same(&old->opts, &hosts[i].opts)) {
        hosts[i].pid = old->pid;
        hosts[i].ready = old->ready;
        hosts[i].started_ms = old->started_ms;
        hosts[i].crashes = old->crashes;
        old->pid = 0;
        break;
      }
    }
  }

  /* a running zone survives untouched iff its signature is unchanged, so
   * editing one zone doesn't kill the shells living in another */
  char **old_sigs = plan_sigs(super, super->children, super->child_count,
                              super->hosts, super->cfg->look);
  char **new_sigs = plan_sigs(super, next, count, hosts, config->look);
  int kept = 0;
  /* a ctui zone parked (its monitor gone) or back: what ctui-host is told
   * once the hosts run (PARK_*) */
  int *parking = calloc((size_t)(count > 0 ? count : 1), sizeof(*parking));

  for (int i = 0; i < count; i++) {
    for (int j = 0; j < super->child_count; j++) {
      CHILD *old = &super->children[j];
      /* a parked kitty zone lost its surface: it restarts once its screen
       * is back; ctui-host kept a ctui zone's link, its surface made
       * again */
      int ctui = old->host >= 0 && super->hosts[old->host].ctui;

      if (old->pid > 0 && strcmp(old_sigs[j], new_sigs[i]) == 0 &&
          !(old->parked && !next[i].parked && !ctui)) {
        if (ctui && old->parked != next[i].parked) {
          parking[i] = next[i].parked ? PARK_PARK : PARK_ATTACH;
        }

        next[i].pid = old->pid;
        next[i].pidfd = old->pidfd;
        next[i].started_ms = old->started_ms;
        next[i].crashes = old->crashes;
        old->pid = 0;
        old->pidfd = -1;
        kept++;
        break;
      }
    }
  }

  /* one that only moved keeps running, moved in place below */
  int *moved = calloc((size_t)(count > 0 ? count : 1), sizeof(*moved));
  int move_count = 0;

  for (int i = 0; i < count; i++) {
    char *geo = ctui_wm_super_geo_free(new_sigs[i]);
    for (int j = 0; j < super->child_count && !next[i].pid; j++) {
      CHILD *old = &super->children[j];
      char *old_geo = old->pid > 0 ? ctui_wm_super_geo_free(old_sigs[j]) : NULL;
      int same = old_geo && strcmp(old_geo, geo) == 0;
      free(old_geo);
      int ctui = old->host >= 0 && super->hosts[old->host].ctui;

      /* a parked ctui zone back at another size: its surface made at it */
      if (same && ctui && old->parked && !next[i].parked) {
        next[i].pid = old->pid;
        next[i].pidfd = old->pidfd;
        next[i].started_ms = old->started_ms;
        next[i].crashes = old->crashes;
        old->pid = 0;
        old->pidfd = -1;
        parking[i] = PARK_ATTACH;
        move_count++;
      }

      else if (same && !old->parked && !next[i].parked) {
        next[i].pid = old->pid;
        next[i].pidfd = old->pidfd;
        next[i].started_ms = old->started_ms;
        next[i].crashes = old->crashes;
        old->pid = 0;
        old->pidfd = -1;
        moved[i] = 1;
        move_count++;
      }
    }

    free(geo);
  }

  sigs_free(old_sigs, super->child_count);
  sigs_free(new_sigs, count);
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - reloading config: %d zone(s) unchanged, %d "
            "moved, %d old one(s) stopped\n",
            kept, move_count, super->child_count - kept - move_count);
  /* stop first: a changed zone's replacement reuses its socket path */
  ctui_wm_super_stop_all(super);
  ctui_wm_config_free(super->cfg);
  super->cfg = config;
  super->children = next;
  super->child_count = count;
  super->hosts = hosts;
  super->host_count = new_h;

  for (int i = 0; i < new_h; i++) {
    if (!hosts[i].pid) {
      ctui_wm_super_host_spawn(super, &hosts[i]);
    }
  }

  for (int i = 0; i < count; i++) {
    if (parking[i]) {
      park(super, &next[i], parking[i]);
    }

    else if (moved[i]) {
      move_zone(super, &next[i]);
    }

    else if (!next[i].pid && !next[i].parked) {
      ctui_wm_super_spawn(super, &next[i]);
    }
  }

  free(moved);
  free(parking);

  for (int i = 0; i < new_h; i++) {
    ctui_wm_super_host_update(super, &hosts[i]);
  }

  ctui_wm_super_layout_broadcast(super);
}

const CHILD *ctui_wm_super_find_child(const SUPER *super, const char *screen,
                                      const char *zone) {
  for (int i = 0; i < super->child_count; i++) {
    const CHILD *child = &super->children[i];
    if (child->pid > 0 && !child->parked &&
        strcmp(child->screen, screen) == 0 && strcmp(child->zone, zone) == 0) {
      return child;
    }
  }

  return NULL;
}

/* --- re-exec: handing the running zones to the new binary --- */

void ctui_wm_super_handoff_write(const SUPER *super, CTUI_BUF *buf) {
  char **sigs = plan_sigs(super, super->children, super->child_count,
                          super->hosts, super->cfg->look);
  ctui_buf_add(buf, "{\"hosts\":[", 10);

  for (int i = 0, first = 1; i < super->host_count; i++) {
    const HOST *host = &super->hosts[i];
    if (host->pid <= 0) {
      continue;
    }

    ctui_buf_printf(buf,
                    "%s{\"pid\":%d,\"ready\":%d,\"started\":%ld,"
                    "\"crashes\":%d,\"opts\":",
                    first ? "" : ",", (int)host->pid, host->ready,
                    host->started_ms, host->crashes);
    ctui_json_quote_list(buf, (const char *const *)host->opts.argv);
    ctui_buf_add(buf, "}", 1);
    first = 0;
  }

  /* a pidfd past what ctui_wm_super_handoff_fds() keeps open goes over as
   * CTUI_WM_PIDFD_REOPEN, not as a number some other fd may have by then */
  ctui_buf_add(buf, "],\"zones\":[", 11);
  for (int i = 0, first = 1, fds = 0; i < super->child_count; i++) {
    const CHILD *child = &super->children[i];
    if (child->pid <= 0) {
      continue;
    }

    int pidfd = child->pidfd;
    if (pidfd >= 0 && fds++ >= CTUI_WM_MAX_SHARED) {
      pidfd = CTUI_WM_PIDFD_REOPEN;
    }

    ctui_buf_printf(buf,
                    "%s{\"pid\":%d,\"pidfd\":%d,\"started\":%ld,"
                    "\"crashes\":%d,\"parked\":%d,\"sig\":",
                    first ? "" : ",", (int)child->pid, pidfd, child->started_ms,
                    child->crashes, child->parked);
    ctui_json_quote(buf, sigs[i]);
    ctui_buf_add(buf, "}", 1);
    first = 0;
  }

  ctui_buf_add(buf, "],\"known\":[", 11);
  for (int i = 0; i < super->known_count; i++) {
    const CTUI_WM_OUTPUT *output = &super->known[i];
    ctui_buf_printf(buf, "%s{\"w\":%d,\"h\":%d,\"scale\":%.17g,\"name\":",
                    i ? "," : "", output->width, output->height, output->scale);
    ctui_json_quote(buf, output->name);
    ctui_buf_add(buf, "}", 1);
  }

  ctui_buf_printf(buf, "],\"wm\":%d}", (int)super->wm_pid);
  sigs_free(sigs, super->child_count);
}

void ctui_wm_super_handoff_fds(const SUPER *super, int *fds, int max,
                               int *count) {
  for (int i = 0; i < super->child_count && *count < max; i++) {
    if (super->children[i].pid > 0 && super->children[i].pidfd >= 0) {
      fds[(*count)++] = super->children[i].pidfd;
    }
  }
}

/* a pidfd handed over for pid, or a fresh one if it didn't make it */
static int adopt_pidfd(int fd, pid_t pid) {
  if (fd >= 0 && fcntl(fd, F_SETFD, FD_CLOEXEC) == 0) {
    return fd;
  }

  return (int)syscall(SYS_pidfd_open, pid, 0);
}

int ctui_wm_super_adopt_all(SUPER *super, const CTUI_JSON *handoff) {
  const CTUI_JSON *known = ctui_json_get(handoff, "known");
  for (int i = 0; known && known->type == CTUI_JSON_ARRAY && i < known->count;
       i++) {
    const CTUI_JSON *object = &known->items[i];
    CTUI_WM_OUTPUT out = {
        .width = ctui_json_int(ctui_json_get(object, "w"), 0),
        .height = ctui_json_int(ctui_json_get(object, "h"), 0),
        .scale = ctui_json_num(ctui_json_get(object, "scale"), 1)};

    snprintf(out.name, sizeof out.name, "%s",
             ctui_json_str(ctui_json_get(object, "name"), ""));
    ctui_wm_super_remember_outputs(super, &out, 1);
  }

  super->child_count =
      ctui_wm_super_plan_children(super, super->cfg, &super->children);
  super->host_count = ctui_wm_super_plan_hosts(
      super, super->children, super->child_count, &super->hosts);
  const CTUI_JSON *old_hosts = ctui_json_get(handoff, "hosts");
  const CTUI_JSON *old_zones = ctui_json_get(handoff, "zones");
  int new_h =
      old_hosts && old_hosts->type == CTUI_JSON_ARRAY ? old_hosts->count : 0;
  int zone_count =
      old_zones && old_zones->type == CTUI_JSON_ARRAY ? old_zones->count : 0;
  /* what isn't taken over gets stopped, as in a reload */
  HOST *gone_hosts = calloc((size_t)new_h + 1, sizeof(*gone_hosts));
  CHILD *gone = calloc((size_t)zone_count + 1, sizeof(*gone));
  int ngh = 0;
  int group_count = 0;

  for (int j = 0; j < new_h; j++) {
    const CTUI_JSON *object = &old_hosts->items[j];
    pid_t pid = (pid_t)ctui_json_int(ctui_json_get(object, "pid"), 0);
    const CTUI_JSON *opts = ctui_json_get(object, "opts");
    ARGV args;
    ctui_wm_super_argv_reset(&args);

    for (int k = 0; opts && opts->type == CTUI_JSON_ARRAY && k < opts->count;
         k++) {
      ctui_wm_super_arg(&args, "%s", ctui_json_str(&opts->items[k], ""));
    }

    HOST *host = NULL;
    for (int i = 0; !host && i < super->host_count; i++) {
      if (!super->hosts[i].pid &&
          ctui_wm_super_argv_same(&super->hosts[i].opts, &args)) {
        host = &super->hosts[i];
      }
    }

    if (!host) {
      host = &gone_hosts[ngh++];
    }

    host->pid = pid;
    host->ready = ctui_json_int(ctui_json_get(object, "ready"), 0);
    host->started_ms =
        (long)ctui_json_llong(ctui_json_get(object, "started"), 0);
    host->crashes = ctui_json_int(ctui_json_get(object, "crashes"), 0);
  }

  char **sigs = plan_sigs(super, super->children, super->child_count,
                          super->hosts, super->cfg->look);
  int kept = 0;
  int move_count = 0;
  int *moved = calloc((size_t)super->child_count + 1, sizeof(*moved));
  CHILD **took = calloc((size_t)zone_count + 1, sizeof(*took));

  /* first the zones the config still describes the same way, then (as
   * in a reload) the ones that only moved */
  for (int pass = 0; pass < 2; pass++) {
    for (int j = 0; j < zone_count; j++) {
      const CTUI_JSON *object = &old_zones->items[j];
      char *sig = ctui_wm_super_sig_without_maps(
          ctui_json_str(ctui_json_get(object, "sig"), ""));
      int parked = ctui_json_int(ctui_json_get(object, "parked"), 0);
      char *geo = pass ? ctui_wm_super_geo_free(sig) : NULL;

      for (int i = 0; !took[j] && i < super->child_count; i++) {
        CHILD *child = &super->children[i];
        int taken = 0;

        for (int k = 0; k < zone_count; k++) {
          taken = taken || took[k] == child;
        }

        if (taken) {
          continue;
        }

        char *ngeo = pass ? ctui_wm_super_geo_free(sigs[i]) : NULL;
        int same =
            pass ? ngeo && strcmp(ngeo, geo) == 0 && !parked && !child->parked
                 : strcmp(sigs[i], sig) == 0;

        free(ngeo);
        /* a shared zone also needs its host taken over; a parked one is
         * kept only while it stays parked (as in a reload) */
        if (same && (child->host < 0 || super->hosts[child->host].pid > 0) &&
            !(parked && !child->parked)) {
          took[j] = child;
          moved[i] = pass;
          pass ? move_count++ : kept++;
        }
      }

      free(geo);
      free(sig);
    }
  }

  for (int j = 0; j < zone_count; j++) {
    const CTUI_JSON *object = &old_zones->items[j];
    pid_t pid = (pid_t)ctui_json_int(ctui_json_get(object, "pid"), 0);
    int fd = ctui_json_int(ctui_json_get(object, "pidfd"), -1);
    CHILD *child = took[j];

    if (!child) {
      child = &gone[group_count++];
      /* only whether it's ours to wait for */
      child->host = fd >= 0 || fd == CTUI_WM_PIDFD_REOPEN ? 0 : -1;
    }

    child->pid = pid;
    child->pidfd =
        fd >= 0 || fd == CTUI_WM_PIDFD_REOPEN ? adopt_pidfd(fd, pid) : -1;
    child->started_ms =
        (long)ctui_json_llong(ctui_json_get(object, "started"), 0);
    child->crashes = ctui_json_int(ctui_json_get(object, "crashes"), 0);

    if (child->host >= 0 && child->pidfd < 0) {
      child->pid = 0; /* gone during the exec: respawned below */
    }
  }

  free(took);
  sigs_free(sigs, super->child_count);
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - re-exec: took over %d of %d zone(s) (%d "
            "moved), stopping %d zone(s) and %d shared kitty(s) the config "
            "dropped\n",
            kept + move_count, super->child_count, move_count, group_count,
            ngh);
  ctui_wm_super_stop_running(gone, group_count, gone_hosts, ngh);
  free(gone);
  free(gone_hosts);

  for (int i = 0; i < super->host_count; i++) {
    if (!super->hosts[i].pid) {
      ctui_wm_super_host_spawn(super, &super->hosts[i]);
    }
  }

  for (int i = 0; i < super->child_count; i++) {
    if (moved[i] && super->children[i].pid > 0) {
      move_zone(super, &super->children[i]);
    }

    else if (!super->children[i].pid && !super->children[i].parked) {
      ctui_wm_super_spawn(super, &super->children[i]);
    }
  }

  free(moved);
  /* whatever exited while the old binary was handing over */
  ctui_wm_super_reap(super);
  ctui_wm_super_nodes_changed(super, CTUI_WM_SUPER_NODES_ZONES);

  /* a host adopted from the old image may be an older build than the one
   * installed with us (an install re-exec'd us): it re-execs too */
  for (int i = 0; i < super->host_count; i++) {
    ctui_wm_super_host_update(super, &super->hosts[i]);
  }

  return super->child_count;
}

/* whether pid is a `ctui-wm zone` running another binary than ours (self:
 * our own, stat()ed through /proc/self/exe, which follows even a deleted
 * one) */
static int stale_zone(pid_t pid, const struct stat *self) {
  char path[64];
  char cmd[256];
  snprintf(path, sizeof path, "/proc/%d/cmdline", (int)pid);
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  ssize_t got = fd >= 0 ? read(fd, cmd, sizeof cmd - 1) : -1;

  if (fd >= 0) {
    close(fd);
  }

  if (got <= 0) {
    return 0;
  }

  cmd[got] = '\0';
  const char *sub = cmd + strlen(cmd) + 1; /* argv[1] */
  struct stat file_info;

  snprintf(path, sizeof path, "/proc/%d/exe", (int)pid);
  return sub < cmd + got && strcmp(sub, "zone") == 0 &&
         stat(path, &file_info) == 0 &&
         (file_info.st_ino != self->st_ino || file_info.st_dev != self->st_dev);
}

/* SIGUSR2s every zone process in `kitty`'s kitty that runs an old binary */
static int upgrade_kitty(const CTUI_WM_KITTY *kitty, const struct stat *self) {
  CTUI_JSON *listing = ctui_wm_kitty_ls(kitty);
  int total = 0;

  for (int out_at = 0; listing && out_at < listing->count; out_at++) {
    const CTUI_JSON *tabs = ctui_json_get(&listing->items[out_at], "tabs");
    for (int tab_at = 0; tabs && tab_at < tabs->count; tab_at++) {
      const CTUI_JSON *wins = ctui_json_get(&tabs->items[tab_at], "windows");
      for (int w = 0; wins && w < wins->count; w++) {
        pid_t pid =
            (pid_t)ctui_json_int(ctui_json_get(&wins->items[w], "pid"), -1);
        if (pid > 0 && stale_zone(pid, self) && kill(pid, SIGUSR2) == 0) {
          total++;
        }
      }
    }
  }

  ctui_json_free(listing);
  return total;
}

void ctui_wm_super_upgrade_zones(SUPER *super) {
  struct stat self;
  if (stat("/proc/self/exe", &self) != 0) {
    return;
  }

  int count = 0;
  for (int i = 0; i < super->child_count; i++) {
    const CHILD *child = &super->children[i];
    if (child->pid <= 0) {
      continue;
    }

    if (child->host >= 0) {
      count += stale_zone(child->pid, &self) && kill(child->pid, SIGUSR2) == 0;
      continue;
    }

    /* a kitty of its own: the zone and, in a terminal zone, every tab's
     * strip are its windows */
    CTUI_WM_KITTY kitty = {0};
    const char *sock = ctui_wm_zone_socket(child->screen, child->zone);

    if (strlen(sock) < sizeof kitty.path) {
      snprintf(kitty.path, sizeof kitty.path, "%s", sock);
      count += upgrade_kitty(&kitty, &self);
    }
  }

  ctui_logf(E_INF, "[CTUI_WM:SUPER] - told %d zone process(es) to re-exec\n",
            count);
}

int ctui_wm_super_binary_changed(const SUPER *super) {
  struct stat running;
  struct stat installed;
  return stat("/proc/self/exe", &running) == 0 &&
         stat(super->self_exe, &installed) == 0 &&
         (running.st_ino != installed.st_ino ||
          running.st_dev != installed.st_dev);
}
