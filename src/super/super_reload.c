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

static void child_sig(const SUPER *sv, const CHILD *c, const HOST *hosts,
                      const CTUI_JSON *look, CTUI_BUF *b) {
  ARGV a;
  ctui_wm_super_build_argv(sv, c, &a);
  ctui_buf_printf(b, "%s/%s\x1e", c->screen, c->zone);
  for (int i = 0; i < a.argc; i++) {
    if (strcmp(a.argv[i], "-o") == 0 && i + 1 < a.argc &&
        ctui_wm_super_sig_skips(a.argv[i + 1])) {
      i++;
      continue;
    }
    ctui_buf_printf(b, "%s\x1f", a.argv[i]);
  }
  ctui_buf_add(b, "\x1e", 1);
  ctui_json_write(b, c->cfg->content);
  if (c->cfg->padding) {
    /* only when there is one: the zones without keep the signature an
     * older binary handed over */
    ctui_buf_add(b,
                 "\x1e"
                 "padding",
                 8);
    ctui_json_write(b, c->cfg->padding);
  }
  /* a zone draws its controls in the config's "look" (widgets/drawn.h),
   * the backdrop its face and lines: a new one restarts them, not the
   * terminal (its shells); only when there is one, as the padding */
  const char *widget =
      ctui_json_str(ctui_json_get(c->cfg->content, "widget"), "");
  if (look && (c->cfg->backdrop || strcmp(widget, "terminal") != 0)) {
    ctui_buf_add(b,
                 "\x1e"
                 "look",
                 5);
    ctui_json_write(b, look);
  }
  if (c->host >= 0) {
    ctui_buf_add(b,
                 "\x1e"
                 "host",
                 5);
    const ARGV *o = &hosts[c->host].opts;
    for (int i = 0; i < o->argc; i++) {
      ctui_buf_printf(b, "\x1f%s", o->argv[i]);
    }
  }
}

/* the signatures of n planned children under a config whose "look" is
 * look, malloc'd (free with sigs_free) */
static char **plan_sigs(const SUPER *sv, const CHILD *children, int n,
                        const HOST *hosts, const CTUI_JSON *look) {
  char **sigs = calloc((size_t)(n ? n : 1), sizeof(*sigs));
  for (int i = 0; i < n; i++) {
    CTUI_BUF b = {0};
    child_sig(sv, &children[i], hosts, look, &b);
    sigs[i] = b.s;
  }
  return sigs;
}

/* works on a signature an older binary handed over, too (one whose
 * backdrop signatures still carried the other zones' rects: those restart
 * once) */
char *ctui_wm_super_sig_without_maps(const char *sig) {
  char *out = malloc(strlen(sig) + 1), *o = out;
  const char *p = sig;
  while (*p) {
    int token = p == sig || p[-1] == '\x1e' || p[-1] == '\x1f';
    if (token && strncmp(p,
                         "-o\x1f"
                         "map=",
                         7) == 0) {
      const char *end = strchr(p + 3, '\x1f');
      if (end) {
        p = end + 1;
        continue;
      }
    }
    *o++ = *p++;
  }
  *o = '\0';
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
  size_t o = 0;
  const char *p = strchr(sig, '\x1e'); /* the argv: up to the next one */
  const char *end = p ? strchr(p + 1, '\x1e') : NULL;
  if (!p || !end) {
    memcpy(out, sig, len + 1);
    return out;
  }
  p++;
  memcpy(out, sig, (size_t)(p - sig));
  o = (size_t)(p - sig);
  while (p < end) {
    const char *tok_end = memchr(p, '\x1f', (size_t)(end - p));
    tok_end = tok_end ? tok_end : end;
    const char *k = p + (strncmp(p, "--", 2) == 0 ? 2 : 0);
    size_t keep = (size_t)(tok_end - p);
    for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) {
      size_t kl = strlen(keys[i]);
      if ((size_t)(tok_end - k) >= kl && strncmp(k, keys[i], kl) == 0) {
        keep = (size_t)(k - p) + kl;
      }
    }
    memcpy(out + o, p, keep);
    o += keep;
    p = tok_end;
    if (p < end) {
      out[o++] = *p++; /* the \x1f */
    }
  }
  memcpy(out + o, end, len - (size_t)(end - sig) + 1);
  return out;
}

/* kitty's resize-os-window --action=os-panel on c's surface with the
 * panel settings set (all of them, or with incremental only those). 0, or
 * -1 if kitty refused */
static int panel_call(const SUPER *sv, const CHILD *c, const ARGV *set,
                      int incremental) {
  if (c->host >= 0 && sv->hosts[c->host].ctui) {
    /* ctui-host takes the lines on top of what the surface has, either way */
    char name[CTUI_WM_HOSTMSG_NAME], msg[CTUI_WM_HOSTMSG_MAX];
    snprintf(name, sizeof name, "%s/%s", c->screen, c->zone);
    int len = ctui_wm_hostmsg_build(msg, sizeof msg, "set", name,
                                    (const char *const *)set->argv, set->argc);
    return len < 0 ? -1
                   : ctui_wm_super_host_send(&sv->hosts[c->host], msg,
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
  snprintf(match, sizeof match, "var:" CTUI_WM_ZONE_VAR "=%s/%s", c->screen,
           c->zone);
  CTUI_WM_KITTY_FIELD f[4] = {CTUI_WM_KF_STR("action", "os-panel"),
                              CTUI_WM_KF_LIST("os_panel", list)};
  int n = 2;
  if (incremental) {
    f[n++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_BOOL("incremental", 1);
  }
  /* a kitty of its own: its one OS window (kitty dedups by it) */
  f[n++] = c->host >= 0 ? (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_STR("match", match)
                        : (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_BOOL("all", 1);

  CTUI_WM_KITTY k = {0};
  snprintf(k.path, sizeof k.path, "%s", ctui_wm_super_child_socket(sv, c));
  CTUI_JSON *data = NULL;
  int rc = ctui_wm_kitty_send(&k, "resize-os-window", f, n, &data);
  ctui_json_free(data);
  free(list);
  return rc;
}

/* a SIGWINCH to c's zone process, so it reads its new box: kitty sends
 * one only when the cell grid changes, and a bar a few px taller keeps
 * its one row. A shared zone's process is c->pid; a zone of its own is
 * its kitty's one window, kitty's active one */
static void box_nudge(const SUPER *sv, const CHILD *c) {
  if (c->host >= 0 && sv->hosts[c->host].ctui) {
    return; /* the host sends its new grid itself */
  }
  if (c->host >= 0) {
    kill(c->pid, SIGWINCH);
    return;
  }
  const char *sigs[] = {"SIGWINCH", NULL};
  CTUI_WM_KITTY_FIELD f[] = {CTUI_WM_KF_LIST("signals", sigs)};
  CTUI_WM_KITTY k = {0};
  snprintf(k.path, sizeof k.path, "%s", ctui_wm_super_child_socket(sv, c));
  ctui_wm_kitty_send(&k, "signal-child", f, 1, NULL);
}

/* moves a running zone's surface to c's rect in place (the full panel
 * settings), so its shells and tabs live on. 0, or -1 if kitty refused
 * (logged). */
static int move_zone(const SUPER *sv, const CHILD *c) {
  ARGV set;
  ctui_wm_super_panel_settings(c, &set);
  ctui_wm_super_box_write(c);
  int rc = panel_call(sv, c, &set, 0);
  if (rc == 0 &&
      strcmp(ctui_json_str(ctui_json_get(c->cfg->content, "widget"), ""),
             "terminal") != 0) {
    box_nudge(sv, c);
  }
  ctui_logf(rc == 0 ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - %s/%s moved to %dx%d @ %d,%d: %s\n", c->screen,
            c->zone, c->rect.w, c->rect.h, c->rect.x, c->rect.y,
            rc == 0 ? "ok" : "failed");
  return rc;
}

/* gives c's surface the keyboard: an on-demand layer surface gets it only
 * from a click (river has no request for it), and "exclusive" only takes
 * it above the windows -- so for a moment the zone is an exclusive top
 * (or overlay) surface, then back to its own layer, on demand, keeping
 * the focus. The way back waits CTUI_WM_SUPER_UNFLIP_MS
 * (ctui_wm_super_zone_unflip): kitty applies panel changes async, and
 * both in river's same round lost the grab (seen with Alt+Tab's popup
 * closing meanwhile). 0, or -1 if kitty didn't answer */
int ctui_wm_super_focus_zone(SUPER *sv, const CHILD *c) {
  ARGV set;
  ctui_wm_super_argv_reset(&set);
  ctui_wm_super_arg(&set, "layer=%s",
                    strcmp(c->cfg->layer, "overlay") == 0 ? "overlay" : "top");
  ctui_wm_super_arg(&set, "focus-policy=exclusive");
  if (panel_call(sv, c, &set, 1) != 0) {
    return -1;
  }
  sv->children[c - sv->children].unflip_at_ms =
      ctui_wm_super_now_ms() + CTUI_WM_SUPER_UNFLIP_MS;
  return 0;
}

int ctui_wm_super_zone_unflip(const SUPER *sv, const CHILD *c) {
  ARGV set;
  ctui_wm_super_argv_reset(&set);
  ctui_wm_super_arg(&set, "layer=%s", c->cfg->layer);
  ctui_wm_super_arg(&set, "focus-policy=on-demand");
  return panel_call(sv, c, &set, 1);
}

void ctui_wm_super_zone_focus_later(SUPER *sv, const char *name, long in_ms) {
  for (int i = 0; i < sv->child_count; i++) {
    CHILD *c = &sv->children[i];
    size_t n = strlen(c->screen);
    if (!c->parked && strncmp(name, c->screen, n) == 0 && name[n] == '/' &&
        strcmp(name + n + 1, c->zone) == 0) {
      c->focus_at_ms = ctui_wm_super_now_ms() + in_ms;
      c->focus_tries = 0;
    }
  }
}

static void sigs_free(char **sigs, int n) {
  for (int i = 0; i < n; i++) {
    free(sigs[i]);
  }
  free(sigs);
}

enum { PARK_PARK = 1, PARK_ATTACH };

/* ctui-host told a ctui zone's monitor went (its link kept without a
 * surface) or came back (its surface made again, at its settings now) */
static void park(SUPER *sv, const CHILD *c, int what) {
  const HOST *h = &sv->hosts[c->host];
  char msg[CTUI_WM_HOSTMSG_MAX];
  int len = what == PARK_ATTACH
                ? ctui_wm_super_ctui_zone_msg(sv, c, "attach", msg, sizeof msg)
                : snprintf(msg, sizeof msg, "park %s/%s\n", c->screen, c->zone);
  int ok = len > 0 && (size_t)len < sizeof msg &&
           ctui_wm_super_host_send(h, msg, (size_t)len, -1) == 0;
  ctui_logf(ok ? E_INF : E_WRN, "[CTUI_WM:SUPER] - %s/%s %s%s\n", c->screen,
            c->zone, what == PARK_ATTACH ? "attached again" : "parked",
            ok ? "" : ": ctui-host didn't take it");
}

/* a running ctui-host whose binary isn't the one installed now (a new
 * build): told to re-exec, keeping its surfaces (notes/terminal.md
 * "ctui-host re-exec"). After a reload, and after a re-exec of ours has
 * adopted the hosts (session 351: an install re-exec'd the supervisor,
 * which kept the old host, and every popup of the new build was refused
 * as "an app of another build") */
void ctui_wm_super_host_update(SUPER *sv, const HOST *h) {
  if (!h->ctui || h->pid <= 0) {
    return;
  }
  ARGV a;
  ctui_wm_super_build_host_argv(sv, h, &a);
  char proc[64];
  snprintf(proc, sizeof proc, "/proc/%d/exe", (int)h->pid);
  struct stat now, running;
  if (a.overflow || stat(a.argv[0], &now) != 0 || stat(proc, &running) != 0 ||
      (now.st_dev == running.st_dev && now.st_ino == running.st_ino)) {
    return;
  }
  static const char msg[] = "exec host\n";
  int ok = ctui_wm_super_host_send(h, msg, sizeof msg - 1, -1) == 0;
  ctui_logf(ok ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - ctui-host (pid %d) is an older build: %s\n",
            (int)h->pid, ok ? "re-exec asked" : "it didn't take the message");
}

void ctui_wm_super_reload(SUPER *sv) {
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_super_layout_config(sv, err, sizeof err);
  if (!cfg) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - reload failed, keeping the running "
              "config: %s\n",
              err);
    return;
  }
  ctui_wm_super_kitty_warn(sv, cfg);
  CHILD *next;
  HOST *hosts;
  int n = ctui_wm_super_plan_children(sv, cfg, &next);
  int nh = ctui_wm_super_plan_hosts(sv, next, n, &hosts);
  /* a running host with the same options keeps running (and so can the
   * unchanged zones in it) */
  for (int i = 0; i < nh; i++) {
    for (int j = 0; j < sv->host_count; j++) {
      HOST *old = &sv->hosts[j];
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
  char **old_sigs =
      plan_sigs(sv, sv->children, sv->child_count, sv->hosts, sv->cfg->look);
  char **new_sigs = plan_sigs(sv, next, n, hosts, cfg->look);
  int kept = 0;
  /* a ctui zone parked (its monitor gone) or back: what ctui-host is told
   * once the hosts run (PARK_*) */
  int *parking = calloc((size_t)(n > 0 ? n : 1), sizeof(*parking));
  for (int i = 0; i < n; i++) {
    for (int j = 0; j < sv->child_count; j++) {
      CHILD *old = &sv->children[j];
      /* a parked kitty zone lost its surface: it restarts once its screen
       * is back; ctui-host kept a ctui zone's link, its surface made
       * again */
      int ctui = old->host >= 0 && sv->hosts[old->host].ctui;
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
  int *moved = calloc((size_t)(n > 0 ? n : 1), sizeof(*moved));
  int move_count = 0;
  for (int i = 0; i < n; i++) {
    char *geo = ctui_wm_super_geo_free(new_sigs[i]);
    for (int j = 0; j < sv->child_count && !next[i].pid; j++) {
      CHILD *old = &sv->children[j];
      char *old_geo = old->pid > 0 ? ctui_wm_super_geo_free(old_sigs[j]) : NULL;
      int same = old_geo && strcmp(old_geo, geo) == 0;
      free(old_geo);
      int ctui = old->host >= 0 && sv->hosts[old->host].ctui;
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
      } else if (same && !old->parked && !next[i].parked) {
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
  sigs_free(old_sigs, sv->child_count);
  sigs_free(new_sigs, n);
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - reloading config: %d zone(s) unchanged, %d "
            "moved, %d old one(s) stopped\n",
            kept, move_count, sv->child_count - kept - move_count);
  /* stop first: a changed zone's replacement reuses its socket path */
  ctui_wm_super_stop_all(sv);
  ctui_wm_config_free(sv->cfg);
  sv->cfg = cfg;
  sv->children = next;
  sv->child_count = n;
  sv->hosts = hosts;
  sv->host_count = nh;
  for (int i = 0; i < nh; i++) {
    if (!hosts[i].pid) {
      ctui_wm_super_host_spawn(sv, &hosts[i]);
    }
  }
  for (int i = 0; i < n; i++) {
    if (parking[i]) {
      park(sv, &next[i], parking[i]);
    } else if (moved[i]) {
      move_zone(sv, &next[i]);
    } else if (!next[i].pid && !next[i].parked) {
      ctui_wm_super_spawn(sv, &next[i]);
    }
  }
  free(moved);
  free(parking);
  for (int i = 0; i < nh; i++) {
    ctui_wm_super_host_update(sv, &hosts[i]);
  }
  ctui_wm_super_layout_broadcast(sv);
}

const CHILD *ctui_wm_super_find_child(const SUPER *sv, const char *screen,
                                      const char *zone) {
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (c->pid > 0 && !c->parked && strcmp(c->screen, screen) == 0 &&
        strcmp(c->zone, zone) == 0) {
      return c;
    }
  }
  return NULL;
}

/* --- re-exec: handing the running zones to the new binary --- */

void ctui_wm_super_handoff_write(const SUPER *sv, CTUI_BUF *b) {
  char **sigs =
      plan_sigs(sv, sv->children, sv->child_count, sv->hosts, sv->cfg->look);
  ctui_buf_add(b, "{\"hosts\":[", 10);
  for (int i = 0, first = 1; i < sv->host_count; i++) {
    const HOST *h = &sv->hosts[i];
    if (h->pid <= 0) {
      continue;
    }
    ctui_buf_printf(b,
                    "%s{\"pid\":%d,\"ready\":%d,\"started\":%ld,"
                    "\"crashes\":%d,\"opts\":",
                    first ? "" : ",", (int)h->pid, h->ready, h->started_ms,
                    h->crashes);
    ctui_json_quote_list(b, (const char *const *)h->opts.argv);
    ctui_buf_add(b, "}", 1);
    first = 0;
  }
  /* a pidfd past what ctui_wm_super_handoff_fds() keeps open goes over as
   * CTUI_WM_PIDFD_REOPEN, not as a number some other fd may have by then */
  ctui_buf_add(b, "],\"zones\":[", 11);
  for (int i = 0, first = 1, fds = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (c->pid <= 0) {
      continue;
    }
    int pidfd = c->pidfd;
    if (pidfd >= 0 && fds++ >= CTUI_WM_MAX_SHARED) {
      pidfd = CTUI_WM_PIDFD_REOPEN;
    }
    ctui_buf_printf(b,
                    "%s{\"pid\":%d,\"pidfd\":%d,\"started\":%ld,"
                    "\"crashes\":%d,\"parked\":%d,\"sig\":",
                    first ? "" : ",", (int)c->pid, pidfd, c->started_ms,
                    c->crashes, c->parked);
    ctui_json_quote(b, sigs[i]);
    ctui_buf_add(b, "}", 1);
    first = 0;
  }
  ctui_buf_add(b, "],\"known\":[", 11);
  for (int i = 0; i < sv->known_count; i++) {
    const CTUI_WM_OUTPUT *o = &sv->known[i];
    ctui_buf_printf(b, "%s{\"w\":%d,\"h\":%d,\"scale\":%.17g,\"name\":",
                    i ? "," : "", o->width, o->height, o->scale);
    ctui_json_quote(b, o->name);
    ctui_buf_add(b, "}", 1);
  }
  ctui_buf_printf(b, "],\"wm\":%d}", (int)sv->wm_pid);
  sigs_free(sigs, sv->child_count);
}

void ctui_wm_super_handoff_fds(const SUPER *sv, int *fds, int max, int *n) {
  for (int i = 0; i < sv->child_count && *n < max; i++) {
    if (sv->children[i].pid > 0 && sv->children[i].pidfd >= 0) {
      fds[(*n)++] = sv->children[i].pidfd;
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

int ctui_wm_super_adopt_all(SUPER *sv, const CTUI_JSON *handoff) {
  const CTUI_JSON *known = ctui_json_get(handoff, "known");
  for (int i = 0; known && known->type == CTUI_JSON_ARRAY && i < known->count;
       i++) {
    const CTUI_JSON *o = &known->items[i];
    CTUI_WM_OUTPUT out = {.width = ctui_json_int(ctui_json_get(o, "w"), 0),
                          .height = ctui_json_int(ctui_json_get(o, "h"), 0),
                          .scale = ctui_json_num(ctui_json_get(o, "scale"), 1)};
    snprintf(out.name, sizeof out.name, "%s",
             ctui_json_str(ctui_json_get(o, "name"), ""));
    ctui_wm_super_remember_outputs(sv, &out, 1);
  }
  sv->child_count = ctui_wm_super_plan_children(sv, sv->cfg, &sv->children);
  sv->host_count =
      ctui_wm_super_plan_hosts(sv, sv->children, sv->child_count, &sv->hosts);
  const CTUI_JSON *old_hosts = ctui_json_get(handoff, "hosts");
  const CTUI_JSON *old_zones = ctui_json_get(handoff, "zones");
  int nh =
      old_hosts && old_hosts->type == CTUI_JSON_ARRAY ? old_hosts->count : 0;
  int nz =
      old_zones && old_zones->type == CTUI_JSON_ARRAY ? old_zones->count : 0;
  /* what isn't taken over gets stopped, as in a reload */
  HOST *gone_hosts = calloc((size_t)nh + 1, sizeof(*gone_hosts));
  CHILD *gone = calloc((size_t)nz + 1, sizeof(*gone));
  int ngh = 0, ng = 0;

  for (int j = 0; j < nh; j++) {
    const CTUI_JSON *o = &old_hosts->items[j];
    pid_t pid = (pid_t)ctui_json_int(ctui_json_get(o, "pid"), 0);
    const CTUI_JSON *opts = ctui_json_get(o, "opts");
    ARGV a;
    ctui_wm_super_argv_reset(&a);
    for (int k = 0; opts && opts->type == CTUI_JSON_ARRAY && k < opts->count;
         k++) {
      ctui_wm_super_arg(&a, "%s", ctui_json_str(&opts->items[k], ""));
    }
    HOST *h = NULL;
    for (int i = 0; !h && i < sv->host_count; i++) {
      if (!sv->hosts[i].pid &&
          ctui_wm_super_argv_same(&sv->hosts[i].opts, &a)) {
        h = &sv->hosts[i];
      }
    }
    if (!h) {
      h = &gone_hosts[ngh++];
    }
    h->pid = pid;
    h->ready = ctui_json_int(ctui_json_get(o, "ready"), 0);
    h->started_ms = (long)ctui_json_llong(ctui_json_get(o, "started"), 0);
    h->crashes = ctui_json_int(ctui_json_get(o, "crashes"), 0);
  }

  char **sigs =
      plan_sigs(sv, sv->children, sv->child_count, sv->hosts, sv->cfg->look);
  int kept = 0, move_count = 0;
  int *moved = calloc((size_t)sv->child_count + 1, sizeof(*moved));
  CHILD **took = calloc((size_t)nz + 1, sizeof(*took));
  /* first the zones the config still describes the same way, then (as
   * in a reload) the ones that only moved */
  for (int pass = 0; pass < 2; pass++) {
    for (int j = 0; j < nz; j++) {
      const CTUI_JSON *o = &old_zones->items[j];
      char *sig = ctui_wm_super_sig_without_maps(
          ctui_json_str(ctui_json_get(o, "sig"), ""));
      int parked = ctui_json_int(ctui_json_get(o, "parked"), 0);
      char *geo = pass ? ctui_wm_super_geo_free(sig) : NULL;
      for (int i = 0; !took[j] && i < sv->child_count; i++) {
        CHILD *n = &sv->children[i];
        int taken = 0;
        for (int k = 0; k < nz; k++) {
          taken = taken || took[k] == n;
        }
        if (taken) {
          continue;
        }
        char *ngeo = pass ? ctui_wm_super_geo_free(sigs[i]) : NULL;
        int same = pass
                       ? ngeo && strcmp(ngeo, geo) == 0 && !parked && !n->parked
                       : strcmp(sigs[i], sig) == 0;
        free(ngeo);
        /* a shared zone also needs its host taken over; a parked one is
         * kept only while it stays parked (as in a reload) */
        if (same && (n->host < 0 || sv->hosts[n->host].pid > 0) &&
            !(parked && !n->parked)) {
          took[j] = n;
          moved[i] = pass;
          pass ? move_count++ : kept++;
        }
      }
      free(geo);
      free(sig);
    }
  }
  for (int j = 0; j < nz; j++) {
    const CTUI_JSON *o = &old_zones->items[j];
    pid_t pid = (pid_t)ctui_json_int(ctui_json_get(o, "pid"), 0);
    int fd = ctui_json_int(ctui_json_get(o, "pidfd"), -1);
    CHILD *c = took[j];
    if (!c) {
      c = &gone[ng++];
      /* only whether it's ours to wait for */
      c->host = fd >= 0 || fd == CTUI_WM_PIDFD_REOPEN ? 0 : -1;
    }
    c->pid = pid;
    c->pidfd =
        fd >= 0 || fd == CTUI_WM_PIDFD_REOPEN ? adopt_pidfd(fd, pid) : -1;
    c->started_ms = (long)ctui_json_llong(ctui_json_get(o, "started"), 0);
    c->crashes = ctui_json_int(ctui_json_get(o, "crashes"), 0);
    if (c->host >= 0 && c->pidfd < 0) {
      c->pid = 0; /* gone during the exec: respawned below */
    }
  }
  free(took);
  sigs_free(sigs, sv->child_count);
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - re-exec: took over %d of %d zone(s) (%d "
            "moved), stopping %d zone(s) and %d shared kitty(s) the config "
            "dropped\n",
            kept + move_count, sv->child_count, move_count, ng, ngh);
  ctui_wm_super_stop_running(gone, ng, gone_hosts, ngh);
  free(gone);
  free(gone_hosts);

  for (int i = 0; i < sv->host_count; i++) {
    if (!sv->hosts[i].pid) {
      ctui_wm_super_host_spawn(sv, &sv->hosts[i]);
    }
  }
  for (int i = 0; i < sv->child_count; i++) {
    if (moved[i] && sv->children[i].pid > 0) {
      move_zone(sv, &sv->children[i]);
    } else if (!sv->children[i].pid && !sv->children[i].parked) {
      ctui_wm_super_spawn(sv, &sv->children[i]);
    }
  }
  free(moved);
  /* whatever exited while the old binary was handing over */
  ctui_wm_super_reap(sv);
  ctui_wm_super_nodes_changed(sv, CTUI_WM_SUPER_NODES_ZONES);
  /* a host adopted from the old image may be an older build than the one
   * installed with us (an install re-exec'd us): it re-execs too */
  for (int i = 0; i < sv->host_count; i++) {
    ctui_wm_super_host_update(sv, &sv->hosts[i]);
  }
  return sv->child_count;
}

/* whether pid is a `ctui-wm zone` running another binary than ours (self:
 * our own, stat()ed through /proc/self/exe, which follows even a deleted
 * one) */
static int stale_zone(pid_t pid, const struct stat *self) {
  char path[64], cmd[256];
  snprintf(path, sizeof path, "/proc/%d/cmdline", (int)pid);
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  ssize_t n = fd >= 0 ? read(fd, cmd, sizeof cmd - 1) : -1;
  if (fd >= 0) {
    close(fd);
  }
  if (n <= 0) {
    return 0;
  }
  cmd[n] = '\0';
  const char *sub = cmd + strlen(cmd) + 1; /* argv[1] */
  struct stat st;
  snprintf(path, sizeof path, "/proc/%d/exe", (int)pid);
  return sub < cmd + n && strcmp(sub, "zone") == 0 && stat(path, &st) == 0 &&
         (st.st_ino != self->st_ino || st.st_dev != self->st_dev);
}

/* SIGUSR2s every zone process in k's kitty that runs an old binary */
static int upgrade_kitty(const CTUI_WM_KITTY *k, const struct stat *self) {
  CTUI_JSON *ls = ctui_wm_kitty_ls(k);
  int n = 0;
  for (int o = 0; ls && o < ls->count; o++) {
    const CTUI_JSON *tabs = ctui_json_get(&ls->items[o], "tabs");
    for (int t = 0; tabs && t < tabs->count; t++) {
      const CTUI_JSON *wins = ctui_json_get(&tabs->items[t], "windows");
      for (int w = 0; wins && w < wins->count; w++) {
        pid_t pid =
            (pid_t)ctui_json_int(ctui_json_get(&wins->items[w], "pid"), -1);
        if (pid > 0 && stale_zone(pid, self) && kill(pid, SIGUSR2) == 0) {
          n++;
        }
      }
    }
  }
  ctui_json_free(ls);
  return n;
}

void ctui_wm_super_upgrade_zones(SUPER *sv) {
  struct stat self;
  if (stat("/proc/self/exe", &self) != 0) {
    return;
  }
  int n = 0;
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (c->pid <= 0) {
      continue;
    }
    if (c->host >= 0) {
      n += stale_zone(c->pid, &self) && kill(c->pid, SIGUSR2) == 0;
      continue;
    }
    /* a kitty of its own: the zone and, in a terminal zone, every tab's
     * strip are its windows */
    CTUI_WM_KITTY k = {0};
    const char *sock = ctui_wm_zone_socket(c->screen, c->zone);
    if (strlen(sock) < sizeof k.path) {
      snprintf(k.path, sizeof k.path, "%s", sock);
      n += upgrade_kitty(&k, &self);
    }
  }
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - told %d zone process(es) to re-exec\n",
            n);
}

int ctui_wm_super_binary_changed(const SUPER *sv) {
  struct stat running, installed;
  return stat("/proc/self/exe", &running) == 0 &&
         stat(sv->self_exe, &installed) == 0 &&
         (running.st_ino != installed.st_ino ||
          running.st_dev != installed.st_dev);
}