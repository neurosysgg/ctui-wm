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

void ctui_wm_rwm_hub_close(RWM *rwm) {
  if (rwm->hub_fd >= 0) {
    close(rwm->hub_fd);
    rwm->hub_fd = -1;
    ctui_logf(E_INF, "[CTUI_WM:RIVER] - hub gone\n");
  }

  rwm->in_len = 0;
  rwm->hub_retry_at = ctui_wm_rwm_now_ms() + 1000;

  for (int i = 0; i < rwm->win_count; i++) {
    rwm->wins[i]->reported = 0;
    rwm->wins[i]->dirty = 1;
  }

  rwm->active[0] = '\0';
  rwm->layer_told = -1; /* told again on the reconnect */
}

void ctui_wm_rwm_hub_send(RWM *rwm, const char *line) {
  if (rwm->hub_fd < 0) {
    return;
  }

  size_t len = strlen(line);
  /* short lines on a non-blocking local socket: a full buffer (EAGAIN,
   * or a partial write) means the supervisor stopped reading -- drop the
   * link rather than wait, river can't manage windows while we block.
   * The reconnect sends a reset and everything again */
  if (write(rwm->hub_fd, line, len) != (ssize_t)len ||
      write(rwm->hub_fd, "\n", 1) != 1) {
    ctui_wm_rwm_hub_close(rwm);
  }
}

void ctui_wm_rwm_hub_connect(RWM *rwm) {
  const char *path = ctui_wm_hub_socket();
  struct sockaddr_un addr = {.sun_family = AF_UNIX};

  if (strlen(path) >= sizeof addr.sun_path) {
    return;
  }

  strcpy(addr.sun_path, path);
  /* non-blocking: a stuck supervisor (a full backlog) must not stall
   * the WM, not even in connect */
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

  if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    if (fd >= 0) {
      close(fd);
    }

    rwm->hub_retry_at = ctui_wm_rwm_now_ms() + 1000;
    return;
  }

  rwm->hub_fd = fd;
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - hub connected\n");
  ctui_wm_rwm_hub_send(rwm, "{\"hello\":\"wm\"}");
  ctui_wm_rwm_hub_send(rwm, "{\"ev\":\"reset\"}");
}

WIN *ctui_wm_rwm_win_by_id(RWM *rwm, const char *id) {
  for (int i = 0; i < rwm->win_count; i++) {
    if (rwm->wins[i]->ident && strcmp(rwm->wins[i]->ident, id) == 0) {
      return rwm->wins[i];
    }
  }

  return NULL;
}

/* a window's app icon (the supervisor's, filtered): kept for its frame */
static void hub_icon(RWM *rwm, const CTUI_JSON *msg) {
  WIN *win =
      ctui_wm_rwm_win_by_id(rwm, ctui_json_str(ctui_json_get(msg, "id"), ""));
  const char *path = ctui_json_str(ctui_json_get(msg, "path"), "");

  if (!win || (win->icon && strcmp(win->icon, path) == 0)) {
    return;
  }

  free(win->icon);
  win->icon = *path ? strdup(path) : NULL;
  river_window_manager_v1_manage_dirty(rwm->wm);
}

static void hub_message(RWM *rwm, const char *line) {
  char err[128];
  CTUI_JSON *msg = ctui_json_parse(line, err, sizeof err);
  const char *action = ctui_json_str(ctui_json_get(msg, "wm"), NULL);

  if (action && strcmp(action, "icon") == 0) {
    hub_icon(rwm, msg);
  }

  else if (action && rwm->cmd_count < RWM_HUB_QUEUE) {
    HUBCMD *cmd = &rwm->cmds[rwm->cmd_count++];
    memset(cmd, 0, sizeof *cmd);
    snprintf(cmd->action, sizeof cmd->action, "%s", action);
    snprintf(cmd->id, sizeof cmd->id, "%s",
             ctui_json_str(ctui_json_get(msg, "id"), ""));
    snprintf(cmd->output, sizeof cmd->output, "%s",
             ctui_json_str(ctui_json_get(msg, "output"), ""));
    snprintf(cmd->arg, sizeof cmd->arg, "%s",
             ctui_json_str(ctui_json_get(msg, "do"), ""));
    cmd->x = ctui_json_int(ctui_json_get(msg, "x"), 0);
    cmd->y = ctui_json_int(ctui_json_get(msg, "y"), 0);
    cmd->w = ctui_json_int(ctui_json_get(msg, "w"), 0);
    cmd->h = ctui_json_int(ctui_json_get(msg, "h"), 0);
    river_window_manager_v1_manage_dirty(rwm->wm);
  }

  ctui_json_free(msg);
}

void ctui_wm_rwm_hub_read(RWM *rwm) {
  if (rwm->in_cap - rwm->in_len < 4096) {
    size_t cap = rwm->in_cap ? rwm->in_cap * 2 : 8192;
    char *grown = realloc(rwm->in, cap);

    if (!grown) {
      ctui_wm_rwm_hub_close(rwm);
      return;
    }

    rwm->in = grown;
    rwm->in_cap = cap;
  }

  ssize_t got =
      read(rwm->hub_fd, rwm->in + rwm->in_len, rwm->in_cap - rwm->in_len - 1);
  if (got <= 0) {
    if (got < 0 && (errno == EINTR || errno == EAGAIN)) {
      return;
    }

    ctui_wm_rwm_hub_close(rwm);
    return;
  }

  rwm->in_len += (size_t)got;
  char *start = rwm->in;
  char *newline;

  while ((newline =
              memchr(start, '\n', rwm->in_len - (size_t)(start - rwm->in)))) {
    *newline = '\0';
    hub_message(rwm, start);
    start = newline + 1;
  }

  rwm->in_len -= (size_t)(start - rwm->in);
  memmove(rwm->in, start, rwm->in_len);
}

/* tells the hub what changed since the last time */
void ctui_wm_rwm_hub_report(RWM *rwm, SEAT *seat) {
  if (rwm->hub_fd < 0) {
    return;
  }

  for (int i = 0; i < rwm->win_count; i++) {
    WIN *win = rwm->wins[i];
    if (!win->dirty || !win->ident || win->parent) {
      continue;
    }

    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf, "{\"ev\":\"window\",\"id\":");
    ctui_json_quote(&buf, win->ident);
    ctui_buf_printf(&buf, ",\"caption\":");
    ctui_json_quote(&buf, win->title ? win->title : "");
    ctui_buf_printf(&buf, ",\"class\":");
    ctui_json_quote(&buf, win->app_id ? win->app_id : "");
    ctui_buf_printf(&buf, ",\"app\":");
    ctui_json_quote(&buf, win->app_id ? win->app_id : "");
    ctui_buf_printf(&buf, ",\"output\":");
    ctui_json_quote(&buf, win->out ? win->out->name : "");
    ctui_buf_printf(&buf, ",\"minimized\":%s,\"pid\":%d}",
                    win->minimized ? "true" : "false", win->pid);
    ctui_wm_rwm_hub_send(rwm, buf.s);
    free(buf.s);
    win->dirty = 0;
    win->reported = 1;
  }

  int layer = seat && seat->layer_focus;
  if (layer != rwm->layer_told) {
    ctui_wm_rwm_hub_send(rwm, layer
                                  ? "{\"ev\":\"keyboard\",\"id\":\"layer\"}"
                                  : "{\"ev\":\"keyboard\",\"id\":\"window\"}");
    rwm->layer_told = layer;
  }

  const char *active = seat && seat->focused && seat->focused->ident
                           ? seat->focused->ident
                           : NULL;
  if (active && strcmp(active, rwm->active) != 0) {
    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf, "{\"ev\":\"active\",\"id\":");
    ctui_json_quote(&buf, active);
    ctui_buf_printf(&buf, "}");
    ctui_wm_rwm_hub_send(rwm, buf.s);
    free(buf.s);
    snprintf(rwm->active, sizeof rwm->active, "%s", active);
  }
}

void ctui_wm_rwm_hub_removed(RWM *rwm, WIN *win) {
  if (!win->reported || rwm->hub_fd < 0) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"ev\":\"remove\",\"id\":");
  ctui_json_quote(&buf, win->ident);
  ctui_buf_printf(&buf, "}");
  ctui_wm_rwm_hub_send(rwm, buf.s);
  free(buf.s);

  if (strcmp(rwm->active, win->ident) == 0) {
    rwm->active[0] = '\0';
  }
}

/* --- the supervisor's commands, run in the manage sequence --- */

void ctui_wm_rwm_hub_commands(RWM *rwm, SEAT *seat) {
  for (int i = 0; i < rwm->cmd_count; i++) {
    HUBCMD *cmd = &rwm->cmds[i];
    if (strcmp(cmd->action, "terminal") == 0) {
      snprintf(rwm->term, sizeof rwm->term, "%s", cmd->id);
      if (cmd->x && !rwm->term_focused) {
        rwm->term_seq = ++rwm->focus_seq;
      }

      rwm->term_focused = cmd->x && cmd->id[0];
      ctui_logf(E_DBG, "[CTUI_WM:RIVER] - terminal \"%s\"%s\n", rwm->term,
                rwm->term_focused ? ", focused" : "");
      continue;
    }

    if (strcmp(cmd->action, "panes") == 0) {
      rwm->panes_focused = cmd->x != 0;
      continue;
    }

    if (strcmp(cmd->action, "exit") == 0) {
      /* the session menu's Log out */
      river_window_manager_v1_exit_session(rwm->wm);
      continue;
    }

    if (strcmp(cmd->action, "do") == 0) {
      /* a key action from elsewhere (the window menu, `ctui-wm window`):
       * on window id, focused first, else on the focused window */
      CTUI_WM_RWM_KEY key = {0};
      WIN *on = cmd->id[0] ? ctui_wm_rwm_win_by_id(rwm, cmd->id) : NULL;

      if (!seat || ctui_wm_rwm_action_parse(cmd->arg, &key) != 0 ||
          (cmd->id[0] && (!on || on->closed))) {
        ctui_logf(E_WRN, "[CTUI_WM:RIVER] - can't do \"%s\" on %s\n", cmd->arg,
                  cmd->id[0] ? cmd->id : "the focused window");
        continue;
      }

      if (on) {
        on->minimized = 0;
        ctui_wm_rwm_seat_focus(seat, on);
      }

      ctui_wm_rwm_seat_action(seat, &key);
      continue;
    }

    WIN *win = ctui_wm_rwm_win_by_id(rwm, cmd->id);
    if (!win || win->closed) {
      continue;
    }

    /* the terminal zone having the keyboard: the window only looks
     * active to us, so a taskbar click brings it back, not away */
    int is_focused =
        seat && seat->focused == win && !win->minimized && !rwm->term_focused;
    if (strcmp(cmd->action, "activate") == 0 ||
        (strcmp(cmd->action, "toggle") == 0 && !is_focused)) {
      win->minimized = 0;
      win->dirty = 1;

      if (seat) {
        ctui_wm_rwm_seat_focus(seat, win);
      }
    }

    else if (strcmp(cmd->action, "minimize") == 0 ||
             strcmp(cmd->action, "toggle") == 0) {
      win->minimized = 1;
      win->dirty = 1;

      if (seat && seat->focused == win) {
        seat->focused = NULL;
      }
    }

    else if (strcmp(cmd->action, "close") == 0) {
      river_window_v1_close(win->obj);
    }

    else if (strcmp(cmd->action, "place") == 0 && cmd->w > 0 && cmd->h > 0) {
      OUT *out = NULL;
      for (int k = 0; k < rwm->out_count; k++) {
        if (!rwm->outs[k]->removed &&
            strcmp(rwm->outs[k]->name, cmd->output) == 0) {
          out = rwm->outs[k];
        }
      }

      if (!out) {
        continue;
      }

      ctui_wm_rwm_win_exit_fullscreen(rwm, win);
      win->out = out;
      win->box = (CTUI_WM_RWM_BOX){out->box.x + cmd->x, out->box.y + cmd->y,
                                   cmd->w, cmd->h};
      win->center = 0;
      ctui_wm_rwm_win_float(rwm, win);
      win->minimized = 0;
      win->dirty = 1;

      if (seat) {
        ctui_wm_rwm_seat_focus(seat, win);
      }
    }
  }

  rwm->cmd_count = 0;
}
