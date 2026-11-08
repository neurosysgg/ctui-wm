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

static void g_write(void *req, size_t count, void *u) {
  (void)req, (void)count, (void)u;
}
static void g_err(void *req, int err, void *u) {
  (void)req, (void)u;
  FUZZ_CHECK(err > 0 && err < 4096, "an errno out of range: %d", err);
}
static void g_buf(void *req, const char *s, size_t len, void *u) {
  (void)req, (void)s, (void)len, (void)u;
}
static void g_poll(void *ph, void *u) { (void)ph, (void)u; }
static const NF_GLUE GLUE = {g_write, g_err, g_buf, g_poll, g_poll};

/* every node's text is its type's, canonical */
static void check_tree(const NF_ENTRY *e) {
  if (e->kind == NF_NODE && e->type->kind != CTUI_NODE_TRIGGER) {
    CTUI_NODE_VALUE v;
    if (e->type->kind != CTUI_NODE_STRING) {
      FUZZ_CHECK(ctui_node_parse(e->type, e->text, strlen(e->text), NULL, &v) ==
                     0,
                 "a node's text doesn't parse as its type: %s", e->text);
    } else {
      FUZZ_CHECK(ctui_node_string_ok(e->type, e->text, strlen(e->text)),
                 "a string node's text isn't its type's");
    }
  }
  for (int i = 0; i < e->nkids; i++) {
    FUZZ_CHECK(e->kids[i]->parent == e, "a child's parent is wrong");
    FUZZ_CHECK(i == 0 || strcmp(e->kids[i - 1]->name, e->kids[i]->name) < 0,
               "children out of order");
    check_tree(e->kids[i]);
  }
}

static void daemon_side(const uint8_t *data, size_t size) {
  NODEFS *fs = nodefs_new(&GLUE, NULL);
  int sv[2];
  if (!fs || socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sv) != 0) {
    nodefs_free(fs);
    return;
  }
  NF_PROC *p = nodefs_proc_add(fs, sv[1], 1234, getuid());
  NF_OPEN *o = NULL;
  static const char HEAD[] =
      "{\"hello\":\"fuzz\",\"v\":1,\"single\":true}\n"
      "{\"pub\":1,\"path\":\"a/level\",\"type\":{\"kind\":\"float\","
      "\"min\":0,\"max\":10,\"def\":1,\"w\":1},\"v\":\"1\"}\n"
      "{\"pub\":2,\"path\":\"a/go\",\"type\":{\"kind\":\"trigger\",\"w\":1}}\n"
      "{\"pub\":3,\"path\":\"mode\",\"type\":{\"kind\":\"enum\",\"labels\":"
      "[\"x\",\"y\"],\"w\":1},\"v\":\"x\"}\n";
  nodefs_proc_input(fs, p, HEAD, sizeof HEAD - 1);
  char *part[2];
  fuzz_split(data, size, part, 2);
  int alive = nodefs_proc_input(fs, p, part[0], strlen(part[0])) == 0;
  if (alive && p->dir) {
    check_tree(fs->root);
    NF_ENTRY *batch = nodefs_lookup(fs, p->dir, "batch");
    if (batch) {
      nodefs_forget(fs, batch, 1);
    }
    if (batch && nodefs_open(fs, batch, O_RDWR, &o) == 0) {
      static int req; /* a request the glue would keep: its address */
      nodefs_write(fs, o, part[1], strlen(part[1]), 0, &req);
      /* the input's acks again, now that something waits */
      nodefs_proc_input(fs, p, part[0], strlen(part[0]));
    }
    char line[64];
    while (read(sv[0], line, sizeof line) > 0) {
    }
  }
  nodefs_proc_remove(fs, p); /* answers what still waits (EIO) */
  if (o) {
    nodefs_release(fs, o);
  }
  close(sv[0]);
  fuzz_free(part, 2);
  nodefs_free(fs);
}

static int on_write(CTUI_NODE *n, const CTUI_NODE_VALUE *v, CTUI_BUF *reply,
                    void *user) {
  (void)user;
  if (v->s) {
    FUZZ_CHECK(v->s[v->len] == '\0', "a callback's text isn't terminated");
    ctui_buf_printf(reply, "%zu", v->len);
    if (v->len == 1) {
      ctui_node_remove(n); /* in its own callback */
    }
  }
  return v->len == 2 ? EBUSY : 0;
}

static int on_check(CTUI_NODE *n, const CTUI_NODE_VALUE *v, void *user) {
  (void)n, (void)v, (void)user;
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
  static int lfd = -1;
  if (lfd < 0) {
    snprintf(path, sizeof g_sock_path, "/tmp/ctui-fuzz-nodes-%d.sock",
             (int)getpid());
    unlink(path);
    atexit(unlink_sock);
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    memcpy(addr.sun_path, path, strlen(path) + 1);
    lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (lfd < 0) {
      return -1;
    }
    if (bind(lfd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
        listen(lfd, 4) != 0) {
      close(lfd);
      lfd = -1; /* accept() would wait for ever */
      return -1;
    }
    setenv("CTUI_NODES_SOCK", path, 1);
  }
  return lfd;
}

/* data written to fd in chunks, ns dispatching each */
static void feed(int fd, CTUI_NODES *ns, const uint8_t *data, size_t size) {
  fcntl(fd, F_SETFL, O_NONBLOCK);
  size_t at = 0;
  while (at < size && ctui_nodes_fd(ns) >= 0) {
    size_t n = size - at < 4096 ? size - at : 4096;
    ssize_t w = write(fd, data + at, n);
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
  int lfd = listener();
  if (lfd < 0) {
    return;
  }
  static const CTUI_NODE_TYPE F = {
      CTUI_NODE_FLOAT,   NULL, 0, 10, 1, CTUI_NODE_LINEAR, NULL, 0,
      CTUI_NODE_WRITABLE};
  static const CTUI_NODE_TYPE T = {
      CTUI_NODE_TRIGGER, NULL, 1, 0, 0, CTUI_NODE_LINEAR, NULL, 0,
      CTUI_NODE_WRITABLE};
  static const CTUI_NODE_TYPE S = {
      CTUI_NODE_STRING,  NULL, 1, 0, 0, CTUI_NODE_LINEAR, NULL, 8,
      CTUI_NODE_WRITABLE};
  CTUI_NODES *ns = ctui_nodes_open("fuzz", 0);
  ctui_node_publish(ns, "a/level", &F, &OPS, NULL);
  ctui_node_publish(ns, "a/go", &T, &OPS, NULL);
  ctui_node_publish(ns, "s", &S, &OPS, NULL);
  int fd = accept(lfd, NULL, NULL);
  if (fd >= 0) {
    feed(fd, ns, data, size);
    close(fd);
  }
  ctui_nodes_close(ns);
}

/* the list and the entry the ui side names, drawn by its widget */
static CTUI_LIST *ui_list;
static CTUI_ENTRY *ui_entry;

static void ui_render(CTUI_WIDGET *w, CTUI_COMPOSITOR *comp) {
  ctui_widget_puts(w, comp, 0, 0, "fuzz \xe5\xae\xbd", CTUI_COLOR_WHITE,
                   CTUI_COLOR_DEFAULT);
  ctui_widget_drawn(w, "list", ui_list, 0, 1, w->w, 3);
  ctui_entry_draw(w, comp, 3, 0, w->w, ui_entry, 1);
}

static int ui_changed(void *obj, void *user) {
  (void)obj, (void)user;
  return 0;
}

static int ui_none(void *ctx, CTUI_EVENT *ev, int readable) {
  (void)ctx, (void)ev, (void)readable;
  return 0;
}

static void ui_side(const uint8_t *data, size_t size) {
  int lfd = listener();
  if (lfd < 0) {
    return;
  }
  static const CTUI_INPUT_SOURCE NONE = {-1, ui_none, NULL};
  CTUI_WIDGET w = ctui_widget_make(0, 1, 20, 4, NULL, ui_render, NULL);
  CTUI_WIDGET *ws[] = {&w};
  CTUI_APP app;
  if (ctui_app_init(&app, ws, 1, 6, 20) != 0) {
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
  int fd = accept(lfd, NULL, NULL);
  if (fd >= 0 && screen) {
    ctui_input_set_source(&NONE);
    /* a frame drawn and waited after: the widgets' nodes are there */
    ctui_app_render(&app, screen);
    CTUI_EVENT first;
    ctui_input_loop(&first, 1);
    feed(fd, ns, data, size);
    CTUI_EVENT ev;
    int spins = 0;
    while (ctui_input_posted() && spins++ < CTUI_INPUT_POST_MAX * 2) {
      ctui_input_loop(&ev, 0);
      ctui_handle_event(&ev);
    }
    ctui_input_loop(&ev, 1); /* the wait: answers, the screen synced */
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
  CTUI_JSON *j = ctui_json_parse(part[0], err, sizeof err);
  CTUI_NODE_TYPE *t = ctui_node_type_from_json(j);
  if (t) {
    FUZZ_CHECK(ctui_node_type_ok(t), "from_json gave an unusable type");
    CTUI_BUF b = {0};
    ctui_node_type_json(t, &b);
    CTUI_JSON *again = ctui_json_parse(b.s, err, sizeof err);
    CTUI_NODE_TYPE *t2 = ctui_node_type_from_json(again);
    FUZZ_CHECK(t2 != NULL, "a type's JSON doesn't read back: %s", b.s);
    CTUI_NODE_VALUE cur = {.i = 3, .f = 0.5, .b = 1, .e = 0}, v;
    size_t len = strlen(part[1]);
    if (ctui_node_parse(t, part[1], len, &cur, &v) == 0 &&
        t->kind != CTUI_NODE_TRIGGER) {
      CTUI_BUF text = {0};
      ctui_node_format(t, &v, &text);
      CTUI_NODE_VALUE back;
      if (t->kind == CTUI_NODE_STRING) {
        FUZZ_CHECK(ctui_node_string_ok(t, text.s, text.len),
                   "a parsed string isn't the type's");
      } else {
        FUZZ_CHECK(ctui_node_parse(t, text.s, text.len, NULL, &back) == 0,
                   "formatted text doesn't parse: %s", text.s);
        CTUI_BUF text2 = {0};
        ctui_node_format(t, &back, &text2);
        FUZZ_CHECK(strcmp(text.s, text2.s) == 0,
                   "formatting isn't stable: %s vs %s", text.s, text2.s);
        free(text2.s);
      }
      free(text.s);
    }
    free(t2);
    ctui_json_free(again);
    free(b.s);
  }
  CTUI_NODE_VALUE v;
  static const CTUI_NODE_TYPE ANY[] = {
      {CTUI_NODE_INT, NULL, 1, 0, 0, CTUI_NODE_LINEAR, NULL, 0, 0},
      {CTUI_NODE_FLOAT, NULL, -1, 1, 0, CTUI_NODE_LINEAR, NULL, 0,
       CTUI_NODE_CLAMP},
  };
  for (size_t i = 0; i < sizeof ANY / sizeof *ANY; i++) {
    ctui_node_parse(&ANY[i], part[1], strlen(part[1]),
                    &(CTUI_NODE_VALUE){.i = INT64_MAX, .f = 1}, &v);
  }
  ctui_node_path_ok(part[1]);
  CTUI_KEYPRESS_EVENT_DATA k;
  if (ctui_key_parse(part[1], strlen(part[1]), &k) == 0) {
    FUZZ_CHECK(k.type != CTUI_KEY_NONE &&
                   (k.type != CTUI_KEY_CHAR || k.ch <= 0x10FFFF),
               "a key parsed to nothing");
  }
  free(t);
  ctui_json_free(j);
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
