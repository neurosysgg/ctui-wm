/* The river window manager: its hub connection, and the supervisor's
 * commands it brings */
/* strdup(): POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "rwm_internal.h"
#include "json/json.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* --- the hub --- */

void ctui_wm_rwm_hub_close(RWM *r) {
  if (r->hub_fd >= 0) {
    close(r->hub_fd);
    r->hub_fd = -1;
    ctui_logf(E_INF, "[CTUI_WM:RIVER] - hub gone\n");
  }
  r->in_len = 0;
  r->hub_retry_at = ctui_wm_rwm_now_ms() + 1000;
  for (int i = 0; i < r->win_count; i++) {
    r->wins[i]->reported = 0;
    r->wins[i]->dirty = 1;
  }
  r->active[0] = '\0';
  r->layer_told = -1; /* told again on the reconnect */
}

void ctui_wm_rwm_hub_send(RWM *r, const char *line) {
  if (r->hub_fd < 0) {
    return;
  }
  size_t n = strlen(line);
  /* short lines on a non-blocking local socket: a full buffer (EAGAIN,
   * or a partial write) means the supervisor stopped reading -- drop the
   * link rather than wait, river can't manage windows while we block.
   * The reconnect sends a reset and everything again */
  if (write(r->hub_fd, line, n) != (ssize_t)n ||
      write(r->hub_fd, "\n", 1) != 1) {
    ctui_wm_rwm_hub_close(r);
  }
}

void ctui_wm_rwm_hub_connect(RWM *r) {
  const char *path = ctui_wm_hub_socket();
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof a.sun_path) {
    return;
  }
  strcpy(a.sun_path, path);
  /* non-blocking: a stuck supervisor (a full backlog) must not stall
   * the WM, not even in connect */
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
    if (fd >= 0) {
      close(fd);
    }
    r->hub_retry_at = ctui_wm_rwm_now_ms() + 1000;
    return;
  }
  r->hub_fd = fd;
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - hub connected\n");
  ctui_wm_rwm_hub_send(r, "{\"hello\":\"wm\"}");
  ctui_wm_rwm_hub_send(r, "{\"ev\":\"reset\"}");
}

WIN *ctui_wm_rwm_win_by_id(RWM *r, const char *id) {
  for (int i = 0; i < r->win_count; i++) {
    if (r->wins[i]->ident && strcmp(r->wins[i]->ident, id) == 0) {
      return r->wins[i];
    }
  }
  return NULL;
}

/* a window's app icon (the supervisor's, filtered): kept for its frame */
static void hub_icon(RWM *r, const CTUI_JSON *msg) {
  WIN *w =
      ctui_wm_rwm_win_by_id(r, ctui_json_str(ctui_json_get(msg, "id"), ""));
  const char *path = ctui_json_str(ctui_json_get(msg, "path"), "");
  if (!w || (w->icon && strcmp(w->icon, path) == 0)) {
    return;
  }
  free(w->icon);
  w->icon = *path ? strdup(path) : NULL;
  river_window_manager_v1_manage_dirty(r->wm);
}

static void hub_message(RWM *r, const char *line) {
  char err[128];
  CTUI_JSON *msg = ctui_json_parse(line, err, sizeof err);
  const char *action = ctui_json_str(ctui_json_get(msg, "wm"), NULL);
  if (action && strcmp(action, "icon") == 0) {
    hub_icon(r, msg);
  } else if (action && r->cmd_count < RWM_HUB_QUEUE) {
    HUBCMD *c = &r->cmds[r->cmd_count++];
    memset(c, 0, sizeof *c);
    snprintf(c->action, sizeof c->action, "%s", action);
    snprintf(c->id, sizeof c->id, "%s",
             ctui_json_str(ctui_json_get(msg, "id"), ""));
    snprintf(c->output, sizeof c->output, "%s",
             ctui_json_str(ctui_json_get(msg, "output"), ""));
    snprintf(c->arg, sizeof c->arg, "%s",
             ctui_json_str(ctui_json_get(msg, "do"), ""));
    c->x = ctui_json_int(ctui_json_get(msg, "x"), 0);
    c->y = ctui_json_int(ctui_json_get(msg, "y"), 0);
    c->w = ctui_json_int(ctui_json_get(msg, "w"), 0);
    c->h = ctui_json_int(ctui_json_get(msg, "h"), 0);
    river_window_manager_v1_manage_dirty(r->wm);
  }
  ctui_json_free(msg);
}

void ctui_wm_rwm_hub_read(RWM *r) {
  if (r->in_cap - r->in_len < 4096) {
    size_t cap = r->in_cap ? r->in_cap * 2 : 8192;
    char *grown = realloc(r->in, cap);
    if (!grown) {
      ctui_wm_rwm_hub_close(r);
      return;
    }
    r->in = grown;
    r->in_cap = cap;
  }
  ssize_t n = read(r->hub_fd, r->in + r->in_len, r->in_cap - r->in_len - 1);
  if (n <= 0) {
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) {
      return;
    }
    ctui_wm_rwm_hub_close(r);
    return;
  }
  r->in_len += (size_t)n;
  char *start = r->in, *nl;
  while ((nl = memchr(start, '\n', r->in_len - (size_t)(start - r->in)))) {
    *nl = '\0';
    hub_message(r, start);
    start = nl + 1;
  }
  r->in_len -= (size_t)(start - r->in);
  memmove(r->in, start, r->in_len);
}

/* tells the hub what changed since the last time */
void ctui_wm_rwm_hub_report(RWM *r, SEAT *seat) {
  if (r->hub_fd < 0) {
    return;
  }
  for (int i = 0; i < r->win_count; i++) {
    WIN *w = r->wins[i];
    if (!w->dirty || !w->ident || w->parent) {
      continue;
    }
    CTUI_BUF b = {0};
    ctui_buf_printf(&b, "{\"ev\":\"window\",\"id\":");
    ctui_json_quote(&b, w->ident);
    ctui_buf_printf(&b, ",\"caption\":");
    ctui_json_quote(&b, w->title ? w->title : "");
    ctui_buf_printf(&b, ",\"class\":");
    ctui_json_quote(&b, w->app_id ? w->app_id : "");
    ctui_buf_printf(&b, ",\"app\":");
    ctui_json_quote(&b, w->app_id ? w->app_id : "");
    ctui_buf_printf(&b, ",\"output\":");
    ctui_json_quote(&b, w->out ? w->out->name : "");
    ctui_buf_printf(&b, ",\"minimized\":%s,\"pid\":%d}",
                    w->minimized ? "true" : "false", w->pid);
    ctui_wm_rwm_hub_send(r, b.s);
    free(b.s);
    w->dirty = 0;
    w->reported = 1;
  }
  int layer = seat && seat->layer_focus;
  if (layer != r->layer_told) {
    ctui_wm_rwm_hub_send(r, layer ? "{\"ev\":\"keyboard\",\"id\":\"layer\"}"
                                  : "{\"ev\":\"keyboard\",\"id\":\"window\"}");
    r->layer_told = layer;
  }
  const char *active = seat && seat->focused && seat->focused->ident
                           ? seat->focused->ident
                           : NULL;
  if (active && strcmp(active, r->active) != 0) {
    CTUI_BUF b = {0};
    ctui_buf_printf(&b, "{\"ev\":\"active\",\"id\":");
    ctui_json_quote(&b, active);
    ctui_buf_printf(&b, "}");
    ctui_wm_rwm_hub_send(r, b.s);
    free(b.s);
    snprintf(r->active, sizeof r->active, "%s", active);
  }
}

void ctui_wm_rwm_hub_removed(RWM *r, WIN *w) {
  if (!w->reported || r->hub_fd < 0) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"ev\":\"remove\",\"id\":");
  ctui_json_quote(&b, w->ident);
  ctui_buf_printf(&b, "}");
  ctui_wm_rwm_hub_send(r, b.s);
  free(b.s);
  if (strcmp(r->active, w->ident) == 0) {
    r->active[0] = '\0';
  }
}

/* --- the supervisor's commands, run in the manage sequence --- */

void ctui_wm_rwm_hub_commands(RWM *r, SEAT *seat) {
  for (int i = 0; i < r->cmd_count; i++) {
    HUBCMD *c = &r->cmds[i];
    if (strcmp(c->action, "terminal") == 0) {
      snprintf(r->term, sizeof r->term, "%s", c->id);
      if (c->x && !r->term_focused) {
        r->term_seq = ++r->focus_seq;
      }
      r->term_focused = c->x && c->id[0];
      ctui_logf(E_DBG, "[CTUI_WM:RIVER] - terminal \"%s\"%s\n", r->term,
                r->term_focused ? ", focused" : "");
      continue;
    }
    if (strcmp(c->action, "panes") == 0) {
      r->panes_focused = c->x != 0;
      continue;
    }
    if (strcmp(c->action, "exit") == 0) {
      /* the session menu's Log out */
      river_window_manager_v1_exit_session(r->wm);
      continue;
    }
    if (strcmp(c->action, "do") == 0) {
      /* a key action from elsewhere (the window menu, `ctui-wm window`):
       * on window id, focused first, else on the focused window */
      CTUI_WM_RWM_KEY k = {0};
      WIN *on = c->id[0] ? ctui_wm_rwm_win_by_id(r, c->id) : NULL;
      if (!seat || ctui_wm_rwm_action_parse(c->arg, &k) != 0 ||
          (c->id[0] && (!on || on->closed))) {
        ctui_logf(E_WRN, "[CTUI_WM:RIVER] - can't do \"%s\" on %s\n", c->arg,
                  c->id[0] ? c->id : "the focused window");
        continue;
      }
      if (on) {
        on->minimized = 0;
        ctui_wm_rwm_seat_focus(seat, on);
      }
      ctui_wm_rwm_seat_action(seat, &k);
      continue;
    }
    WIN *w = ctui_wm_rwm_win_by_id(r, c->id);
    if (!w || w->closed) {
      continue;
    }
    /* the terminal zone having the keyboard: the window only looks
     * active to us, so a taskbar click brings it back, not away */
    int is_focused =
        seat && seat->focused == w && !w->minimized && !r->term_focused;
    if (strcmp(c->action, "activate") == 0 ||
        (strcmp(c->action, "toggle") == 0 && !is_focused)) {
      w->minimized = 0;
      w->dirty = 1;
      if (seat) {
        ctui_wm_rwm_seat_focus(seat, w);
      }
    } else if (strcmp(c->action, "minimize") == 0 ||
               strcmp(c->action, "toggle") == 0) {
      w->minimized = 1;
      w->dirty = 1;
      if (seat && seat->focused == w) {
        seat->focused = NULL;
      }
    } else if (strcmp(c->action, "close") == 0) {
      river_window_v1_close(w->obj);
    } else if (strcmp(c->action, "place") == 0 && c->w > 0 && c->h > 0) {
      OUT *out = NULL;
      for (int k = 0; k < r->out_count; k++) {
        if (!r->outs[k]->removed && strcmp(r->outs[k]->name, c->output) == 0) {
          out = r->outs[k];
        }
      }
      if (!out) {
        continue;
      }
      ctui_wm_rwm_win_exit_fullscreen(r, w);
      w->out = out;
      w->box =
          (CTUI_WM_RWM_BOX){out->box.x + c->x, out->box.y + c->y, c->w, c->h};
      w->center = 0;
      ctui_wm_rwm_win_float(r, w);
      w->minimized = 0;
      w->dirty = 1;
      if (seat) {
        ctui_wm_rwm_seat_focus(seat, w);
      }
    }
  }
  r->cmd_count = 0;
}
