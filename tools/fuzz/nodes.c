/* Control nodes (notes/nodes.md): what crosses the socket between an app
 * and ctui-nodefs, and what a writer writes into a file. The first byte
 * picks which:
 *   0  the daemon (apps/nodefs): an app's bytes after its hello and a few
 *      pubs, then the second part written into its batch file and a node
 *      (the acks in the input answer them), the app dropped
 *   1  ctui's library (node/nodes.c): the daemon's bytes to an app with
 *      callbacks, over a real socket
 *   2  ctui's value grammar: a type from JSON, a write parsed against it;
 *      what parses must format to text that parses back to the same; the
 *      second part as a key name (core/keyname.h)
 *   3  ctui's ui/ tree (node/ui.c): the daemon's bytes to an app that
 *      publishes it, with a list and an entry writable -- keys, text and
 *      mouse grammars, widget writes -- then its posted events handled and
 *      a wait (answers, the screen, the widgets synced) */
#include "fuzz.h"

#include "nodefs/nodefs.h"

#include "ctui.h"
#include "node/ui.h"
#include "widgets/entry.h"
#include "widgets/list.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static void g_write(void *req, size_t count, void *ctx) {
  (void)req, (void)count, (void)ctx;
}
static void g_err(void *req, int err, void *ctx) {
  (void)req, (void)ctx;
  FUZZ_CHECK(err > 0 && err < 4096, "an errno out of range: %d", err);
}
static void g_buf(void *req, const char *text, size_t len, void *ctx) {
  (void)req, (void)text, (void)len, (void)ctx;
}
static void g_poll(void *poll_handle, void *ctx) {
  (void)poll_handle, (void)ctx;
}
static const NF_GLUE GLUE = {g_write, g_err, g_buf, g_poll, g_poll};

/* every node's text is its type's, canonical */
static void check_tree(const NF_ENTRY *entry) {
  if (entry->kind == NF_NODE && entry->type->kind != CTUI_NODE_TRIGGER) {
    CTUI_NODE_VALUE value;
    if (entry->type->kind != CTUI_NODE_STRING) {
      FUZZ_CHECK(ctui_node_parse(entry->type, entry->text, strlen(entry->text),
                                 NULL, &value) == 0,
                 "a node's text doesn't parse as its type: %s", entry->text);
    }

    else {
      FUZZ_CHECK(
          ctui_node_string_ok(entry->type, entry->text, strlen(entry->text)),
          "a string node's text isn't its type's");
    }
  }

  for (int i = 0; i < entry->nkids; i++) {
    FUZZ_CHECK(entry->kids[i]->parent == entry, "a child's parent is wrong");
    FUZZ_CHECK(i == 0 ||
                   strcmp(entry->kids[i - 1]->name, entry->kids[i]->name) < 0,
               "children out of order");
    check_tree(entry->kids[i]);
  }
}

static void daemon_side(const uint8_t *data, size_t size) {
  NODEFS *nodefs = nodefs_new(&GLUE, NULL);
  int pair[2];

  if (!nodefs ||
      socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair) != 0) {
    nodefs_free(nodefs);
    return;
  }

  NF_PROC *proc = nodefs_proc_add(nodefs, pair[1], 1234, getuid());
  NF_OPEN *opened = NULL;
  static const char HEAD[] =
      "{\"hello\":\"fuzz\",\"v\":1,\"single\":true}\n"
      "{\"pub\":1,\"path\":\"a/level\",\"type\":{\"kind\":\"float\","
      "\"min\":0,\"max\":10,\"def\":1,\"w\":1},\"v\":\"1\"}\n"
      "{\"pub\":2,\"path\":\"a/go\",\"type\":{\"kind\":\"trigger\",\"w\":1}}\n"
      "{\"pub\":3,\"path\":\"mode\",\"type\":{\"kind\":\"enum\",\"labels\":"
      "[\"x\",\"y\"],\"w\":1},\"v\":\"x\"}\n";
  nodefs_proc_input(nodefs, proc, HEAD, sizeof HEAD - 1);
  char *part[2];
  fuzz_split(data, size, part, 2);
  int alive = nodefs_proc_input(nodefs, proc, part[0], strlen(part[0])) == 0;

  if (alive && proc->dir) {
    check_tree(nodefs->root);
    NF_ENTRY *batch = nodefs_lookup(nodefs, proc->dir, "batch");

    if (batch) {
      nodefs_forget(nodefs, batch, 1);
    }

    if (batch && nodefs_open(nodefs, batch, O_RDWR, &opened) == 0) {
      static int req; /* a request the glue would keep: its address */
      nodefs_write(nodefs, opened, part[1], strlen(part[1]), 0, &req);
      /* the input's acks again, now that something waits */
      nodefs_proc_input(nodefs, proc, part[0], strlen(part[0]));
    }

    char line[64];
    while (read(pair[0], line, sizeof line) > 0) {
    }
  }

  nodefs_proc_remove(nodefs, proc); /* answers what still waits (EIO) */
  if (opened) {
    nodefs_release(nodefs, opened);
  }

  close(pair[0]);
  fuzz_free(part, 2);
  nodefs_free(nodefs);
}

static int on_write(CTUI_NODE *node, const CTUI_NODE_VALUE *value,
                    CTUI_BUF *reply, void *user) {
  (void)user;
  if (value->s) {
    FUZZ_CHECK(value->s[value->len] == '\0',
               "a callback's text isn't terminated");
    ctui_buf_printf(reply, "%zu", value->len);

    if (value->len == 1) {
      ctui_node_remove(node); /* in its own callback */
    }
  }

  return value->len == 2 ? EBUSY : 0;
}

static int on_check(CTUI_NODE *node, const CTUI_NODE_VALUE *value, void *user) {
  (void)node, (void)value, (void)user;
  return 0;
}

static const CTUI_NODE_OPS OPS = {on_write, on_check};

static char g_sock_path[108];

/* every fuzzing process makes a socket of its own: gone with it (/tmp is
 * RAM here) */
static void unlink_sock(void) { unlink(g_sock_path); }

/* the listening socket, made once per process: -1 when it couldn't be */
static int listener(void) {
  char *path = g_sock_path;
  static int listen_fd = -1;

  if (listen_fd < 0) {
    snprintf(path, sizeof g_sock_path, "/tmp/ctui-fuzz-nodes-%d.sock",
             (int)getpid());
    unlink(path);
    atexit(unlink_sock);
    struct sockaddr_un addr = {.sun_family = AF_UNIX};

    memcpy(addr.sun_path, path, strlen(path) + 1);
    listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (listen_fd < 0) {
      return -1;
    }

    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
        listen(listen_fd, 4) != 0) {
      close(listen_fd);
      listen_fd = -1; /* accept() would wait for ever */
      return -1;
    }

    setenv("CTUI_NODES_SOCK", path, 1);
  }

  return listen_fd;
}

/* data written to fd in chunks, ns dispatching each */
static void feed(int fd, CTUI_NODES *ns, const uint8_t *data, size_t size) {
  fcntl(fd, F_SETFL, O_NONBLOCK);
  size_t at = 0;

  while (at < size && ctui_nodes_fd(ns) >= 0) {
    size_t len = size - at < 4096 ? size - at : 4096;
    ssize_t w = write(fd, data + at, len);

    if (w <= 0) {
      break;
    }

    at += (size_t)w;
    ctui_nodes_dispatch(ns);
    char sink[8192];

    while (read(fd, sink, sizeof sink) > 0) {
    }
  }
}

static void library_side(const uint8_t *data, size_t size) {
  int listen_fd = listener();
  if (listen_fd < 0) {
    return;
  }

  static const CTUI_NODE_TYPE type = {
      CTUI_NODE_FLOAT,   NULL, 0, 10, 1, CTUI_NODE_LINEAR, NULL, 0,
      CTUI_NODE_WRITABLE};
  static const CTUI_NODE_TYPE node_type = {
      CTUI_NODE_TRIGGER, NULL, 1, 0, 0, CTUI_NODE_LINEAR, NULL, 0,
      CTUI_NODE_WRITABLE};
  static const CTUI_NODE_TYPE STRING_TYPE = {
      CTUI_NODE_STRING,  NULL, 1, 0, 0, CTUI_NODE_LINEAR, NULL, 8,
      CTUI_NODE_WRITABLE};
  CTUI_NODES *ns = ctui_nodes_open("fuzz", 0);

  ctui_node_publish(ns, "a/level", &type, &OPS, NULL);
  ctui_node_publish(ns, "a/go", &node_type, &OPS, NULL);
  ctui_node_publish(ns, "s", &STRING_TYPE, &OPS, NULL);
  int fd = accept(listen_fd, NULL, NULL);

  if (fd >= 0) {
    feed(fd, ns, data, size);
    close(fd);
  }

  ctui_nodes_close(ns);
}

/* the list and the entry the ui side names, drawn by its widget */
static CTUI_LIST *ui_list;
static CTUI_ENTRY *ui_entry;

static void ui_render(CTUI_WIDGET *widget, CTUI_COMPOSITOR *comp) {
  ctui_widget_puts(widget, comp, 0, 0, "fuzz \xe5\xae\xbd", CTUI_COLOR_WHITE,
                   CTUI_COLOR_DEFAULT);
  ctui_widget_drawn(widget, "list", ui_list, 0, 1, widget->w, 3);
  ctui_entry_draw(widget, comp, 3, 0, widget->w, ui_entry, 1);
}

static int ui_changed(void *obj, void *user) {
  (void)obj, (void)user;
  return 0;
}

static int ui_none(void *ctx, CTUI_EVENT *event, int readable) {
  (void)ctx, (void)event, (void)readable;
  return 0;
}

static void ui_side(const uint8_t *data, size_t size) {
  int listen_fd = listener();
  if (listen_fd < 0) {
    return;
  }

  static const CTUI_INPUT_SOURCE NONE = {-1, ui_none, NULL};
  CTUI_WIDGET widget = ctui_widget_make(0, 1, 20, 4, NULL, ui_render, NULL);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;

  if (ctui_app_init(&app, widgets, 1, 6, 20) != 0) {
    return;
  }

  static CTUI_LIST_ITEM items[] = {{"a", 0}, {"b", 1}, {"c", 0}};
  CTUI_LIST list = {items, 3, 0, 0};
  char text[16] = "";
  CTUI_ENTRY entry = {.buf = text, .cap = sizeof text};
  CTUI_NODES *ns = ctui_nodes_open("fuzz-ui", 0);
  CTUI_UI *ui = ctui_ui_open(ns, &app);

  ctui_ui_name(ui, &list, "list", CTUI_UI_RDWR, ui_changed, NULL);
  ctui_ui_name(ui, &entry, "entry", CTUI_UI_RDWR, ui_changed, NULL);
  ui_list = &list;
  ui_entry = &entry;
  CTUI_SCREEN *screen = ctui_screen_create(6, 20);
  int fd = accept(listen_fd, NULL, NULL);

  if (fd >= 0 && screen) {
    ctui_input_set_source(&NONE);
    /* a frame drawn and waited after: the widgets' nodes are there */
    ctui_app_render(&app, screen);
    CTUI_EVENT first;
    ctui_input_loop(&first, 1);
    feed(fd, ns, data, size);
    CTUI_EVENT event;
    int spins = 0;

    while (ctui_input_posted() && spins++ < CTUI_INPUT_POST_MAX * 2) {
      ctui_input_loop(&event, 0);
      ctui_handle_event(&event);
    }

    ctui_input_loop(&event, 1); /* the wait: answers, the screen synced */
    FUZZ_CHECK(ctui_input_posted() == 0, "posted events left");
    FUZZ_CHECK(list.selected >= 0 && list.selected < list.count,
               "a written selection out of range: %d", list.selected);
    FUZZ_CHECK(strlen(text) < sizeof text, "an entry past its buffer");
    ctui_input_set_source(NULL);
  }

  if (fd >= 0) {
    close(fd);
  }

  ctui_screen_free(screen);
  ctui_ui_close(ui);
  ctui_nodes_close(ns);
  ctui_app_free(&app);
}

static void grammar(const uint8_t *data, size_t size) {
  char *part[2];
  fuzz_split(data, size, part, 2);
  char err[64];
  CTUI_JSON *json = ctui_json_parse(part[0], err, sizeof err);
  CTUI_NODE_TYPE *node_type = ctui_node_type_from_json(json);

  if (node_type) {
    FUZZ_CHECK(ctui_node_type_ok(node_type), "from_json gave an unusable type");
    CTUI_BUF buf = {0};
    ctui_node_type_json(node_type, &buf);
    CTUI_JSON *again = ctui_json_parse(buf.s, err, sizeof err);
    CTUI_NODE_TYPE *second_type = ctui_node_type_from_json(again);
    FUZZ_CHECK(second_type != NULL, "a type's JSON doesn't read back: %s",
               buf.s);
    CTUI_NODE_VALUE cur = {.i = 3, .f = 0.5, .b = 1, .e = 0};
    CTUI_NODE_VALUE value;
    size_t len = strlen(part[1]);

    if (ctui_node_parse(node_type, part[1], len, &cur, &value) == 0 &&
        node_type->kind != CTUI_NODE_TRIGGER) {
      CTUI_BUF text = {0};
      ctui_node_format(node_type, &value, &text);
      CTUI_NODE_VALUE back;

      if (node_type->kind == CTUI_NODE_STRING) {
        FUZZ_CHECK(ctui_node_string_ok(node_type, text.s, text.len),
                   "a parsed string isn't the type's");
      }

      else {
        FUZZ_CHECK(ctui_node_parse(node_type, text.s, text.len, NULL, &back) ==
                       0,
                   "formatted text doesn't parse: %s", text.s);
        CTUI_BUF text2 = {0};

        ctui_node_format(node_type, &back, &text2);
        FUZZ_CHECK(strcmp(text.s, text2.s) == 0,
                   "formatting isn't stable: %s vs %s", text.s, text2.s);
        free(text2.s);
      }

      free(text.s);
    }

    free(second_type);
    ctui_json_free(again);
    free(buf.s);
  }

  CTUI_NODE_VALUE value;
  static const CTUI_NODE_TYPE ANY[] = {
      {CTUI_NODE_INT, NULL, 1, 0, 0, CTUI_NODE_LINEAR, NULL, 0, 0},
      {CTUI_NODE_FLOAT, NULL, -1, 1, 0, CTUI_NODE_LINEAR, NULL, 0,
       CTUI_NODE_CLAMP},
  };

  for (size_t i = 0; i < sizeof ANY / sizeof *ANY; i++) {
    ctui_node_parse(&ANY[i], part[1], strlen(part[1]),
                    &(CTUI_NODE_VALUE){.i = INT64_MAX, .f = 1}, &value);
  }

  ctui_node_path_ok(part[1]);
  CTUI_KEYPRESS_EVENT_DATA event_data;

  if (ctui_key_parse(part[1], strlen(part[1]), &event_data) == 0) {
    FUZZ_CHECK(
        event_data.type != CTUI_KEY_NONE &&
            (event_data.type != CTUI_KEY_CHAR || event_data.ch <= 0x10FFFF),
        "a key parsed to nothing");
  }

  free(node_type);
  ctui_json_free(json);
  fuzz_free(part, 2);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size == 0) {
    return 0;
  }

  switch (data[0] % 4) {
  case 0:
    daemon_side(data + 1, size - 1);
    break;
  case 1:
    library_side(data + 1, size - 1);
    break;
  case 3:
    ui_side(data + 1, size - 1);
    break;
  default:
    grammar(data + 1, size - 1);
  }

  return 0;
}
