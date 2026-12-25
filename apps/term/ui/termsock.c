/* ctui-term's control socket: a line of words in (termctl.h's verbs, as
 * `ctui-wm ctl` sends them), a line back ("ok", `ls`'s state, or why
 * not), then the connection closes. Its path is in every pane's
 * environment ($CTUI_WM_TERM_SOCKET), as kitty's $KITTY_LISTEN_ON. The
 * same verbs as a control node, term/ctl, beside term/tabs. */
#define _GNU_SOURCE

#include "term_ui.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

/* how long a client gets to send its line */
#define TERM_SOCK_READ_MS 500
#define TERM_SOCK_LINE_MAX 16384 /* a workspace: four folders and lines */

static int ctl_spawn(void *ctx, CTUI_WM_TERM_PANE *pane) {
  return term_ui_spawn(ctx, pane);
}

static int ctl_spawn_line(void *ctx, CTUI_WM_TERM_PANE *pane,
                          const char *line) {
  return term_ui_spawn_line(ctx, pane, line);
}

static int ctl_spawn_blank(void *ctx, CTUI_WM_TERM_PANE *pane) {
  return term_ui_spawn_blank(ctx, pane);
}

static int ctl_redial(void *ctx, CTUI_WM_TERM_PANE *pane, char *why,
                      size_t cap) {
  return term_ui_redial(ctx, pane, why, cap);
}

static int ctl_ask(void *ctx, const char *what) {
  return term_strip_ask(ctx, what);
}

static int ctl_line(TERM_UI *ui, const char *line, CTUI_BUF *reply) {
  term_ui_cwd_focused(ui); /* new tabs and splits start where it is */
  CTUI_WM_TERM_CTL ctl = {.spawn = ctl_spawn,
                          .spawn_line = ctl_spawn_line,
                          .spawn_blank = ctl_spawn_blank,
                          .redial = ctl_redial,
                          .ask = ctl_ask,
                          .ctx = ui,
                          .area = {0, 0, ui->cols, ui->rows}};
  int rc = ctui_wm_term_ctl(&ui->mux, line, &ctl, reply);

  ctui_logf(E_INF, "[CTUI_WM:TERM] - ctl \"%.*s\": %d @ tick %d\n",
            (int)strcspn(line, "\n"), line, rc, ctui_tick_advance());
  term_ui_changed(ui);
  return rc;
}

int term_ctl_run(TERM_UI *ui, const char *line) {
  CTUI_BUF reply = {0};
  int rc = ctl_line(ui, line, &reply);

  if (rc != CTUI_WM_TERM_CTL_OK) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - \"%s\": %s\n", line,
              reply.s ? reply.s : "");
  }

  free(reply.s);
  return rc;
}

/* the client's line, NUL-ended, into buf; its length, -1 if none came */
static int read_line(int fd, char *buf, size_t cap) {
  size_t len = 0;
  while (len + 1 < cap) {
    struct pollfd poll_fd = {.fd = fd, .events = POLLIN};
    if (poll(&poll_fd, 1, TERM_SOCK_READ_MS) <= 0) {
      break;
    }

    ssize_t got = read(fd, buf + len, cap - 1 - len);
    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got <= 0) {
      break;
    }

    len += (size_t)got;
    if (memchr(buf + len - (size_t)got, '\n', (size_t)got)) {
      break;
    }
  }

  buf[len] = '\0';
  return len ? (int)len : -1;
}

static int on_client(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TERM_UI *ui = self->widget_data;
  (void)event;
  int fd = accept4(ui->listen_fd, NULL, NULL, SOCK_CLOEXEC);

  if (fd < 0) {
    return 0;
  }

  char line[TERM_SOCK_LINE_MAX];
  int redraw = 0;

  if (read_line(fd, line, sizeof line) > 0) {
    CTUI_BUF reply = {0};
    ctl_line(ui, line, &reply);
    ctui_buf_add(&reply, "\n", 1);

    /* a client gone before its reply mustn't SIGPIPE us (the
     * supervisor's move-pane never waits for one) */
    if (send(fd, reply.s, reply.len, MSG_NOSIGNAL) < 0) {
      ctui_logf(E_DBG, "[CTUI_WM:TERM] - a ctl client left early\n");
    }

    free(reply.s);
    redraw = 1;
  }

  close(fd);
  return redraw;
}

int term_sock_open(TERM_UI *ui, const char *path) {
  char made[sizeof((struct sockaddr_un *)0)->sun_path];
  ui->listen_fd = -1;

  if (!path) {
    const char *value = getenv("XDG_RUNTIME_DIR");
    if (!value || !*value) {
      return -1;
    }

    snprintf(made, sizeof made, "%s/ctui-wm", value);
    mkdir(made, 0700);

    if (snprintf(made, sizeof made, "%s/ctui-wm/term-%d.sock", value,
                 (int)getpid()) >= (int)sizeof made) {
      return -1;
    }

    path = made;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof addr.sun_path) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - socket path too long: %s\n", path);
    return -1;
  }

  memcpy(addr.sun_path, path, strlen(path) + 1);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

  unlink(path);
  if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
      listen(fd, 8) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - can't listen on %s: %s\n", path,
              strerror(errno));
    if (fd >= 0) {
      close(fd);
    }

    return -1;
  }

  chmod(path, 0600);
  ui->listen_fd = fd;
  ui->sock_path = strdup(path);

  return 0;
}

void term_sock_watch(TERM_UI *ui) {
  if (ui->listen_fd >= 0) {
    ui->listen_watch =
        ctui_io_watch(ui->listen_fd, CTUI_IO_READ, &ui->grid_w, on_client);
  }
}

void term_sock_close(TERM_UI *ui) {
  if (ui->listen_watch) {
    ctui_io_unwatch(ui->listen_watch);
    ui->listen_watch = NULL;
  }

  if (ui->listen_fd >= 0) {
    close(ui->listen_fd);
    ui->listen_fd = -1;
  }

  if (ui->sock_path) {
    unlink(ui->sock_path);
    free(ui->sock_path);
    ui->sock_path = NULL;
  }
}

/* --- the hub, a zone's: where the keyboard is --- */

static int on_hub(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  TERM_UI *ui = conn->userdata;
  if (!msg) {
    /* a supervisor back hears it all again */
    ui->hub_told = -1;
    free(ui->hub_state);
    ui->hub_state = NULL;
  }

  return 0;
}

void term_hub_start(TERM_UI *ui) {
  if (!ui->zone) {
    return;
  }

  ui->hub = (CTUI_WM_HUBCONN){.role = "term",
                              .widget = &ui->overlay_w,
                              .on_message = on_hub,
                              .userdata = ui};
  ui->hub_told = -1;
  ui->hub_dirty = 1;
  ctui_wm_hubconn_start(&ui->hub);
}

void term_hub_dirty(TERM_UI *ui) { ui->hub_dirty = 1; }

/* where the keyboard is: the WM's super+shift+arrow comes to the panes */
static void report_focus(TERM_UI *ui) {
  if (ui->hub_told == ui->focused) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"tab\",\"action\":\"focus\",\"zone\":");
  ctui_json_quote(&buf, ui->zone);
  ctui_buf_printf(&buf, ",\"focused\":%s}", ui->focused ? "true" : "false");

  if (ctui_wm_hubconn_send(&ui->hub, buf.s) == 0) {
    ui->hub_told = ui->focused;
  }

  free(buf.s);
}

/* the tabs and the focus for the window list and Alt+Tab, as the kitty
 * zone's strip says them (tabstrip.c report()) */
static void report_state(TERM_UI *ui) {
  if (!ui->hub_dirty && ui->hub_state) {
    return;
  }

  CTUI_WM_MUX view;
  CTUI_BUF buf = {0};

  ctui_wm_term_mux_view(&ui->mux, &view);
  ctui_buf_printf(&buf, "{\"cmd\":\"tab\",\"action\":\"state\",\"zone\":");
  ctui_json_quote(&buf, ui->zone);
  ctui_buf_printf(&buf,
                  ",\"focused\":%s,\"tabs\":", ui->focused ? "true" : "false");
  ctui_wm_mux_summary(&view, &buf);
  ctui_wm_mux_free(&view);
  ctui_buf_add(&buf, "}", 1);

  if (ui->hub_state && strcmp(ui->hub_state, buf.s) == 0) {
    ui->hub_dirty = 0;
    free(buf.s);
    return;
  }

  if (ctui_wm_hubconn_send(&ui->hub, buf.s) != 0) {
    free(buf.s); /* the tick tries again */
    return;
  }

  free(ui->hub_state);
  ui->hub_state = buf.s;
  ui->hub_dirty = 0;
}

void term_hub_report(TERM_UI *ui) {
  if (!ui->zone || !ctui_wm_hubconn_connected(&ui->hub)) {
    return;
  }

  report_focus(ui);
  report_state(ui);
}

void term_hub_free(TERM_UI *ui) {
  free(ui->hub_state);
  ui->hub_state = NULL;
}

/* --- the nodes --- */

static const CTUI_NODE_TYPE TERM_TABS_TYPE = {.kind = CTUI_NODE_STRING};
static const CTUI_NODE_TYPE TERM_CTL_TYPE = {.kind = CTUI_NODE_TRIGGER,
                                             .flags = CTUI_NODE_WRITABLE};

static int on_ctl_node(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                       CTUI_BUF *reply, void *user) {
  TERM_UI *ui = user;
  (void)node;
  term_ui_cwd_focused(ui); /* new tabs and splits start where it is */
  CTUI_WM_TERM_CTL ctl = {.spawn = ctl_spawn,
                          .spawn_line = ctl_spawn_line,
                          .spawn_blank = ctl_spawn_blank,
                          .redial = ctl_redial,
                          .ask = ctl_ask,
                          .ctx = ui,
                          .area = {0, 0, ui->cols, ui->rows}};
  int rc = ctui_wm_term_ctl(&ui->mux, value->s, &ctl, reply);

  term_ui_changed(ui);
  return rc == CTUI_WM_TERM_CTL_OK        ? 0
         : rc == CTUI_WM_TERM_CTL_UNKNOWN ? EINVAL
                                          : EIO;
}

void term_nodes_open(TERM_UI *ui) {
  static const CTUI_NODE_OPS CTL_OPS = {.on_write = on_ctl_node};
  ui->uinodes = ctui_ui_auto(&ui->app, "ctui-term");
  CTUI_NODES *ns = ui->uinodes ? ctui_ui_nodes(ui->uinodes) : NULL;

  if (!ns) {
    return;
  }

  ui->n_tabs = ctui_node_publish(ns, "term/tabs", &TERM_TABS_TYPE, NULL, NULL);
  ctui_node_publish(ns, "term/ctl", &TERM_CTL_TYPE, &CTL_OPS, ui);
  term_nodes_update(ui);
}

void term_nodes_update(TERM_UI *ui) {
  if (!ui->n_tabs) {
    return;
  }

  CTUI_WM_MUX view;
  CTUI_BUF script_text = {0};

  ctui_wm_term_mux_view(&ui->mux, &view);
  ctui_wm_mux_summary(&view, &script_text);
  ctui_wm_mux_free(&view);

  if (script_text.len < CTUI_NODE_TEXT_MAX) {
    ctui_node_set_str(ui->n_tabs, script_text.s);
  }

  free(script_text.s);
}

void term_nodes_close(TERM_UI *ui) {
  ctui_ui_close(ui->uinodes);
  ui->uinodes = NULL;
  ui->n_tabs = NULL;
}
