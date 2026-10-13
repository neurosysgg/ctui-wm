/* A page's scripts on quickjs-ng (jsdom.h): the engine, its time budget,
 * the host's nodes as small numbers, and __host's native functions --
 * one each for the host table's calls. The page as scripts see it is
 * prelude.js, run first in every engine. */
#define _POSIX_C_SOURCE 200809L

#include "jsdom.h"

#include "quickjs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* what a script may take: memory, stack */
#define QJS_MEMORY (64u << 20)
#define QJS_STACK (1u << 20)
/* the most matches a selector hands back */
#define QJS_QUERY_MAX 10000

struct CTUI_WM_SCRIPT {
  CTUI_WM_SCRIPT_HOST host;
  JSRuntime *rt;
  JSContext *cx;
  int budget_ms;
  long long deadline; /* ms; 0: no code running */
  int depth;          /* runs, events and timers inside each other */
  int stopped;        /* the budget ran out (the interrupt said so) */
  /* the host's nodes a script has seen, by number - 1 (0 is none in
   * JavaScript), and a hash of them (number, 0 free) */
  CTUI_WM_SCRIPT_NODE *nodes;
  int nnodes, cap;
  int *set;
  int setcap;
};

static long long now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static CTUI_WM_SCRIPT *of(JSContext *cx) { return JS_GetContextOpaque(cx); }

/* --- the host's nodes as numbers --- */

static unsigned hash64(CTUI_WM_SCRIPT_NODE n) {
  n ^= n >> 33;
  n *= 0xff51afd7ed558ccdULL;
  n ^= n >> 33;
  return (unsigned)n;
}

/* the number standing for host node n (0 for none), -1 without memory */
static int num_of(CTUI_WM_SCRIPT *s, CTUI_WM_SCRIPT_NODE n) {
  if (!n) {
    return 0;
  }
  if (s->setcap && s->setcap > 0) {
    for (unsigned i = hash64(n) & (unsigned)(s->setcap - 1);;
         i = (i + 1) & (unsigned)(s->setcap - 1)) {
      int k = s->set[i];
      if (!k) {
        break;
      }
      if (s->nodes[k - 1] == n) {
        return k;
      }
    }
  }
  /* a new one: the table at most half full */
  if ((s->nnodes + 1) * 2 > s->setcap) {
    int cap = s->setcap ? s->setcap * 2 : 256;
    int *set = calloc((size_t)cap, sizeof *set);
    if (!set) {
      return -1;
    }
    for (int k = 1; k <= s->nnodes; k++) {
      unsigned i = hash64(s->nodes[k - 1]) & (unsigned)(cap - 1);
      while (set[i]) {
        i = (i + 1) & (unsigned)(cap - 1);
      }
      set[i] = k;
    }
    free(s->set);
    s->set = set;
    s->setcap = cap;
  }
  if (s->nnodes == s->cap) {
    int cap = s->cap ? s->cap * 2 : 256;
    CTUI_WM_SCRIPT_NODE *x = realloc(s->nodes, sizeof *x * (size_t)cap);
    if (!x) {
      return -1;
    }
    s->nodes = x;
    s->cap = cap;
  }
  s->nodes[s->nnodes++] = n;
  unsigned i = hash64(n) & (unsigned)(s->setcap - 1);
  while (s->set[i]) {
    i = (i + 1) & (unsigned)(s->setcap - 1);
  }
  s->set[i] = s->nnodes;
  return s->nnodes;
}

static JSValue node_val(JSContext *cx, CTUI_WM_SCRIPT_NODE n) {
  int k = num_of(of(cx), n);
  return k < 0 ? JS_ThrowOutOfMemory(cx) : JS_NewInt32(cx, k);
}

/* argument i as a host node (0 for none or a number not handed out) */
static CTUI_WM_SCRIPT_NODE node_arg(JSContext *cx, int argc, JSValueConst *argv,
                                    int i) {
  CTUI_WM_SCRIPT *s = of(cx);
  int32_t k = 0;
  if (i >= argc || JS_ToInt32(cx, &k, argv[i]) != 0 || k <= 0 ||
      k > s->nnodes) {
    return 0;
  }
  return s->nodes[k - 1];
}

/* argument i as a string (JS_FreeCString it), NULL for null / undefined */
static const char *str_arg(JSContext *cx, int argc, JSValueConst *argv, int i) {
  if (i >= argc || JS_IsNull(argv[i]) || JS_IsUndefined(argv[i])) {
    return NULL;
  }
  return JS_ToCString(cx, argv[i]);
}

/* a malloc'd string from the host as a value (NULL: null), freed */
static JSValue owned_str(JSContext *cx, char *p) {
  if (!p) {
    return JS_NULL;
  }
  JSValue v = JS_NewString(cx, p);
  free(p);
  return v;
}

static int int_arg(JSContext *cx, int argc, JSValueConst *argv, int i) {
  int32_t v = 0;
  if (i < argc) {
    JS_ToInt32(cx, &v, argv[i]);
  }
  return v;
}

/* the time a dialog waits for the user doesn't count against the budget */
static long long pause_begin(CTUI_WM_SCRIPT *s) {
  (void)s;
  return now_ms();
}
static void pause_end(CTUI_WM_SCRIPT *s, long long at) {
  if (s->deadline) {
    s->deadline += now_ms() - at;
  }
}

/* --- __host --- */

#define H(fn) of(cx)->host.fn
#define HCTX of(cx)->host.ctx

static JSValue h_doc(JSContext *cx, JSValueConst this, int argc,
                     JSValueConst *argv) {
  (void)this, (void)argc, (void)argv;
  return node_val(cx, H(document)(HCTX));
}

static JSValue h_kind(JSContext *cx, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  return JS_NewInt32(cx, n ? H(kind)(HCTX, n) : 0);
}

static JSValue h_name(JSContext *cx, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  return n ? owned_str(cx, H(name)(HCTX, n)) : JS_NULL;
}

static JSValue h_by_id(JSContext *cx, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  const char *id = str_arg(cx, argc, argv, 0);
  CTUI_WM_SCRIPT_NODE n = id ? H(by_id)(HCTX, id) : 0;
  JS_FreeCString(cx, id);
  return node_val(cx, n);
}

static JSValue h_query(JSContext *cx, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE root = node_arg(cx, argc, argv, 0);
  const char *sel = str_arg(cx, argc, argv, 1);
  int max = int_arg(cx, argc, argv, 2);
  max = max > 0 && max < QJS_QUERY_MAX ? max : QJS_QUERY_MAX;
  CTUI_WM_SCRIPT_NODE *out = malloc(sizeof *out * (size_t)max);
  int n = root && sel && out ? H(query)(HCTX, root, sel, out, max) : -1;
  JS_FreeCString(cx, sel);
  if (n < 0) {
    free(out);
    return JS_NULL;
  }
  JSValue a = JS_NewArray(cx);
  for (int i = 0; i < n; i++) {
    JS_SetPropertyUint32(cx, a, (uint32_t)i, node_val(cx, out[i]));
  }
  free(out);
  return a;
}

static JSValue h_rel(JSContext *cx, JSValueConst this, int argc,
                     JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  return node_val(cx, n ? H(rel)(HCTX, n, int_arg(cx, argc, argv, 1)) : 0);
}

static JSValue h_attr(JSContext *cx, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  const char *name = str_arg(cx, argc, argv, 1);
  JSValue v = n && name ? owned_str(cx, H(attr)(HCTX, n, name)) : JS_NULL;
  JS_FreeCString(cx, name);
  return v;
}

static JSValue h_set_attr(JSContext *cx, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  const char *name = str_arg(cx, argc, argv, 1);
  const char *value = str_arg(cx, argc, argv, 2);
  int ok = n && name && H(set_attr)(HCTX, n, name, value) == 0;
  JS_FreeCString(cx, name);
  JS_FreeCString(cx, value);
  return JS_NewBool(cx, ok);
}

static JSValue h_attr_names(JSContext *cx, JSValueConst this, int argc,
                            JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  char *names = n ? H(attr_names)(HCTX, n) : NULL;
  JSValue a = JS_NewArray(cx);
  uint32_t k = 0;
  for (const char *p = names; p && *p; p += strlen(p) + 1) {
    JS_SetPropertyUint32(cx, a, k++, JS_NewString(cx, p));
  }
  free(names);
  return a;
}

/* text / html read (which 0 / 1) */
static JSValue read_as(JSContext *cx, int argc, JSValueConst *argv, int html) {
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  if (!n) {
    return JS_NULL;
  }
  return owned_str(cx, html ? H(html)(HCTX, n) : H(text)(HCTX, n));
}

static JSValue h_text(JSContext *cx, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  return read_as(cx, argc, argv, 0);
}

static JSValue h_html(JSContext *cx, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  return read_as(cx, argc, argv, 1);
}

static JSValue write_as(JSContext *cx, int argc, JSValueConst *argv, int html) {
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  const char *t = str_arg(cx, argc, argv, 1);
  int ok = n && (html ? H(set_html)(HCTX, n, t ? t : "")
                      : H(set_text)(HCTX, n, t ? t : "")) == 0;
  JS_FreeCString(cx, t);
  return JS_NewBool(cx, ok);
}

static JSValue h_set_text(JSContext *cx, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this;
  return write_as(cx, argc, argv, 0);
}

static JSValue h_set_html(JSContext *cx, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this;
  return write_as(cx, argc, argv, 1);
}

static JSValue h_create(JSContext *cx, JSValueConst this, int argc,
                        JSValueConst *argv) {
  (void)this;
  const char *tag = str_arg(cx, argc, argv, 0);
  CTUI_WM_SCRIPT_NODE n = tag ? H(create)(HCTX, tag) : 0;
  JS_FreeCString(cx, tag);
  return node_val(cx, n);
}

static JSValue h_create_text(JSContext *cx, JSValueConst this, int argc,
                             JSValueConst *argv) {
  (void)this;
  const char *t = str_arg(cx, argc, argv, 0);
  CTUI_WM_SCRIPT_NODE n = H(create_text)(HCTX, t ? t : "");
  JS_FreeCString(cx, t);
  return node_val(cx, n);
}

static JSValue h_insert(JSContext *cx, JSValueConst this, int argc,
                        JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  CTUI_WM_SCRIPT_NODE p = node_arg(cx, argc, argv, 1);
  CTUI_WM_SCRIPT_NODE b = node_arg(cx, argc, argv, 2);
  return JS_NewBool(cx, n && p && H(insert)(HCTX, n, p, b) == 0);
}

static JSValue h_remove(JSContext *cx, JSValueConst this, int argc,
                        JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  return JS_NewBool(cx, n && H(remove)(HCTX, n) == 0);
}

static JSValue h_listen(JSContext *cx, JSValueConst this, int argc,
                        JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  const char *type = str_arg(cx, argc, argv, 1);
  int cookie = int_arg(cx, argc, argv, 2);
  int ok = n && type && H(listen)(HCTX, n, type, cookie) == 0;
  JS_FreeCString(cx, type);
  return JS_NewBool(cx, ok);
}

static JSValue h_unlisten(JSContext *cx, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  const char *type = str_arg(cx, argc, argv, 1);
  if (n && type) {
    H(unlisten)(HCTX, n, type, int_arg(cx, argc, argv, 2));
  }
  JS_FreeCString(cx, type);
  return JS_UNDEFINED;
}

static JSValue h_set_timer(JSContext *cx, JSValueConst this, int argc,
                           JSValueConst *argv) {
  (void)this;
  int ms = int_arg(cx, argc, argv, 0);
  return JS_NewInt32(cx, H(set_timer)(HCTX, ms < 0 ? 0 : ms,
                                      int_arg(cx, argc, argv, 1),
                                      int_arg(cx, argc, argv, 2)));
}

static JSValue h_clear_timer(JSContext *cx, JSValueConst this, int argc,
                             JSValueConst *argv) {
  (void)this;
  H(clear_timer)(HCTX, int_arg(cx, argc, argv, 0));
  return JS_UNDEFINED;
}

static JSValue h_alert(JSContext *cx, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  const char *m = str_arg(cx, argc, argv, 0);
  long long at = pause_begin(of(cx));
  H(alert)(HCTX, m ? m : "");
  pause_end(of(cx), at);
  JS_FreeCString(cx, m);
  return JS_UNDEFINED;
}

static JSValue h_confirm(JSContext *cx, JSValueConst this, int argc,
                         JSValueConst *argv) {
  (void)this;
  const char *m = str_arg(cx, argc, argv, 0);
  long long at = pause_begin(of(cx));
  int yes = H(confirm)(HCTX, m ? m : "");
  pause_end(of(cx), at);
  JS_FreeCString(cx, m);
  return JS_NewBool(cx, yes);
}

static JSValue h_prompt(JSContext *cx, JSValueConst this, int argc,
                        JSValueConst *argv) {
  (void)this;
  const char *m = str_arg(cx, argc, argv, 0);
  const char *def = str_arg(cx, argc, argv, 1);
  long long at = pause_begin(of(cx));
  char *r = H(prompt)(HCTX, m ? m : "", def ? def : "");
  pause_end(of(cx), at);
  JS_FreeCString(cx, m);
  JS_FreeCString(cx, def);
  return owned_str(cx, r);
}

static JSValue h_store_get(JSContext *cx, JSValueConst this, int argc,
                           JSValueConst *argv) {
  (void)this;
  const char *k = str_arg(cx, argc, argv, 0);
  JSValue v = k ? owned_str(cx, H(store_get)(HCTX, k)) : JS_NULL;
  JS_FreeCString(cx, k);
  return v;
}

static JSValue h_store_set(JSContext *cx, JSValueConst this, int argc,
                           JSValueConst *argv) {
  (void)this;
  const char *k = str_arg(cx, argc, argv, 0);
  const char *v = str_arg(cx, argc, argv, 1);
  if (k) {
    H(store_set)(HCTX, k, v);
  }
  JS_FreeCString(cx, k);
  JS_FreeCString(cx, v);
  return JS_UNDEFINED;
}

static JSValue h_log(JSContext *cx, JSValueConst this, int argc,
                     JSValueConst *argv) {
  (void)this;
  const char *m = str_arg(cx, argc, argv, 1);
  H(log)(HCTX, int_arg(cx, argc, argv, 0), m ? m : "");
  JS_FreeCString(cx, m);
  return JS_UNDEFINED;
}

static JSValue h_go(JSContext *cx, JSValueConst this, int argc,
                    JSValueConst *argv) {
  (void)this;
  const char *u = str_arg(cx, argc, argv, 0);
  if (u && H(go)) {
    H(go)(HCTX, u);
  }
  JS_FreeCString(cx, u);
  return JS_UNDEFINED;
}

static JSValue h_open(JSContext *cx, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  const char *u = str_arg(cx, argc, argv, 0);
  if (u && H(open)) {
    H(open)(HCTX, u);
  } else if (u && H(go)) {
    H(go)(HCTX, u);
  }
  JS_FreeCString(cx, u);
  return JS_UNDEFINED;
}

static JSValue h_address(JSContext *cx, JSValueConst this, int argc,
                         JSValueConst *argv) {
  (void)this, (void)argc, (void)argv;
  char *u = H(address) ? H(address)(HCTX) : NULL;
  JSValue v = JS_NewString(cx, u ? u : "");
  free(u);
  return v;
}

static JSValue h_current(JSContext *cx, JSValueConst this, int argc,
                         JSValueConst *argv) {
  (void)this, (void)argc, (void)argv;
  return node_val(cx, H(current) ? H(current)(HCTX) : 0);
}

/* request(method, url, headers, body, cookie): 0 sent, -1 refused */
static JSValue h_request(JSContext *cx, JSValueConst this, int argc,
                         JSValueConst *argv) {
  (void)this;
  const char *m = str_arg(cx, argc, argv, 0);
  const char *u = str_arg(cx, argc, argv, 1);
  const char *h = str_arg(cx, argc, argv, 2);
  size_t n = 0;
  const char *b = argc > 3 && JS_IsString(argv[3])
                      ? JS_ToCStringLen(cx, &n, argv[3])
                      : NULL;
  int r = u && H(request)
              ? H(request)(HCTX, m, u, h, b, n, int_arg(cx, argc, argv, 4))
              : -1;
  JS_FreeCString(cx, m);
  JS_FreeCString(cx, u);
  JS_FreeCString(cx, h);
  JS_FreeCString(cx, b);
  return JS_NewInt32(cx, r);
}

static JSValue h_abort(JSContext *cx, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  if (H(abort)) {
    H(abort)(HCTX, int_arg(cx, argc, argv, 0));
  }
  return JS_UNDEFINED;
}

static JSValue h_cookie_get(JSContext *cx, JSValueConst this, int argc,
                            JSValueConst *argv) {
  (void)this, (void)argc, (void)argv;
  char *c = H(cookie_get) ? H(cookie_get)(HCTX) : NULL;
  JSValue v = JS_NewString(cx, c ? c : "");
  free(c);
  return v;
}

static JSValue h_cookie_set(JSContext *cx, JSValueConst this, int argc,
                            JSValueConst *argv) {
  (void)this;
  const char *v = str_arg(cx, argc, argv, 0);
  if (v && H(cookie_set)) {
    H(cookie_set)(HCTX, v);
  }
  JS_FreeCString(cx, v);
  return JS_UNDEFINED;
}

static JSValue h_set_address(JSContext *cx, JSValueConst this, int argc,
                             JSValueConst *argv) {
  (void)this;
  const char *u = str_arg(cx, argc, argv, 0);
  int r = u && H(set_address) ? H(set_address)(HCTX, u) : -1;
  JS_FreeCString(cx, u);
  return JS_NewInt32(cx, r);
}

static JSValue h_viewport(JSContext *cx, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this, (void)argc, (void)argv;
  int w = 640, h = 400;
  if (H(viewport)) {
    H(viewport)(HCTX, &w, &h);
  }
  JSValue a = JS_NewArray(cx);
  JS_SetPropertyUint32(cx, a, 0, JS_NewInt32(cx, w));
  JS_SetPropertyUint32(cx, a, 1, JS_NewInt32(cx, h));
  return a;
}

static JSValue h_media(JSContext *cx, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  const char *q = str_arg(cx, argc, argv, 0);
  int r = q && H(media) ? H(media)(HCTX, q) : 0;
  JS_FreeCString(cx, q);
  return JS_NewBool(cx, r);
}

static JSValue h_computed(JSContext *cx, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  return n && H(computed) ? owned_str(cx, H(computed)(HCTX, n)) : JS_NULL;
}

static JSValue h_copy(JSContext *cx, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  const char *t = str_arg(cx, argc, argv, 0);
  int r = t && H(copy) ? H(copy)(HCTX, t) : -1;
  JS_FreeCString(cx, t);
  return JS_NewInt32(cx, r);
}

/* a synchronous request's wait: the app's time, not the script's */
static JSValue h_wait(JSContext *cx, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  if (!H(wait)) {
    return JS_NewInt32(cx, -1);
  }
  long long at = pause_begin(of(cx));
  int r = H(wait)(HCTX, int_arg(cx, argc, argv, 0), int_arg(cx, argc, argv, 1));
  pause_end(of(cx), at);
  return JS_NewInt32(cx, r);
}

static JSValue h_post(JSContext *cx, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  const char *u = str_arg(cx, argc, argv, 0);
  const char *t = str_arg(cx, argc, argv, 1);
  size_t n = 0;
  const char *b = argc > 2 && JS_IsString(argv[2])
                      ? JS_ToCStringLen(cx, &n, argv[2])
                      : NULL;
  if (u && H(post)) {
    H(post)(HCTX, u, t, b ? b : "", b ? n : 0);
  }
  JS_FreeCString(cx, u);
  JS_FreeCString(cx, t);
  JS_FreeCString(cx, b);
  return JS_UNDEFINED;
}

static JSValue h_history(JSContext *cx, JSValueConst this, int argc,
                         JSValueConst *argv) {
  (void)this;
  if (H(history)) {
    H(history)(HCTX, int_arg(cx, argc, argv, 0));
  }
  return JS_UNDEFINED;
}

/* load(node, src, cookie): 0 on its way, -1 refused */
static JSValue h_load(JSContext *cx, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  const char *u = str_arg(cx, argc, argv, 1);
  int r =
      n && u && H(load) ? H(load)(HCTX, n, u, int_arg(cx, argc, argv, 2)) : -1;
  JS_FreeCString(cx, u);
  return JS_NewInt32(cx, r);
}

static JSValue h_focus(JSContext *cx, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE n = node_arg(cx, argc, argv, 0);
  if (n && H(focus)) {
    H(focus)(HCTX, n);
  }
  return JS_UNDEFINED;
}

static const JSCFunctionListEntry HOST[] = {
    JS_CFUNC_DEF("doc", 0, h_doc),
    JS_CFUNC_DEF("kind", 1, h_kind),
    JS_CFUNC_DEF("name", 1, h_name),
    JS_CFUNC_DEF("byId", 1, h_by_id),
    JS_CFUNC_DEF("query", 3, h_query),
    JS_CFUNC_DEF("rel", 2, h_rel),
    JS_CFUNC_DEF("attr", 2, h_attr),
    JS_CFUNC_DEF("setAttr", 3, h_set_attr),
    JS_CFUNC_DEF("attrNames", 1, h_attr_names),
    JS_CFUNC_DEF("text", 1, h_text),
    JS_CFUNC_DEF("setText", 2, h_set_text),
    JS_CFUNC_DEF("html", 1, h_html),
    JS_CFUNC_DEF("setHtml", 2, h_set_html),
    JS_CFUNC_DEF("create", 1, h_create),
    JS_CFUNC_DEF("createText", 1, h_create_text),
    JS_CFUNC_DEF("insert", 3, h_insert),
    JS_CFUNC_DEF("remove", 1, h_remove),
    JS_CFUNC_DEF("listen", 3, h_listen),
    JS_CFUNC_DEF("unlisten", 3, h_unlisten),
    JS_CFUNC_DEF("setTimer", 3, h_set_timer),
    JS_CFUNC_DEF("clearTimer", 1, h_clear_timer),
    JS_CFUNC_DEF("alert", 1, h_alert),
    JS_CFUNC_DEF("confirm", 1, h_confirm),
    JS_CFUNC_DEF("prompt", 2, h_prompt),
    JS_CFUNC_DEF("storeGet", 1, h_store_get),
    JS_CFUNC_DEF("storeSet", 2, h_store_set),
    JS_CFUNC_DEF("log", 2, h_log),
    JS_CFUNC_DEF("go", 1, h_go),
    JS_CFUNC_DEF("address", 0, h_address),
    JS_CFUNC_DEF("current", 0, h_current),
    JS_CFUNC_DEF("request", 5, h_request),
    JS_CFUNC_DEF("abort", 1, h_abort),
    JS_CFUNC_DEF("cookieGet", 0, h_cookie_get),
    JS_CFUNC_DEF("cookieSet", 1, h_cookie_set),
    JS_CFUNC_DEF("setAddress", 1, h_set_address),
    JS_CFUNC_DEF("viewport", 0, h_viewport),
    JS_CFUNC_DEF("media", 1, h_media),
    JS_CFUNC_DEF("computed", 1, h_computed),
    JS_CFUNC_DEF("copy", 1, h_copy),
    JS_CFUNC_DEF("wait", 2, h_wait),
    JS_CFUNC_DEF("post", 3, h_post),
    JS_CFUNC_DEF("history", 1, h_history),
    JS_CFUNC_DEF("load", 3, h_load),
    JS_CFUNC_DEF("focus", 1, h_focus),
    JS_CFUNC_DEF("open", 1, h_open),
    /* the browser the requests say this is (plugin.h) */
    JS_PROP_STRING_DEF("agent", CTUI_WM_HTTP_BROWSER, 0),
};

/* --- running code --- */

static int interrupt(JSRuntime *rt, void *opaque) {
  (void)rt;
  CTUI_WM_SCRIPT *s = opaque;
  if (s->deadline && now_ms() > s->deadline) {
    s->stopped = 1;
    return 1;
  }
  return 0;
}

/* the exception pending, told to the host as an error (name: where) */
static void report(CTUI_WM_SCRIPT *s, const char *name) {
  JSValue e = JS_GetException(s->cx);
  const char *msg = JS_ToCString(s->cx, e);
  JSValue st =
      JS_IsObject(e) ? JS_GetPropertyStr(s->cx, e, "stack") : JS_UNDEFINED;
  const char *stack = JS_IsUndefined(st) ? NULL : JS_ToCString(s->cx, st);
  char buf[1024];
  if (s->stopped) {
    snprintf(buf, sizeof buf, "%s: stopped after %d ms (too long)", name,
             s->budget_ms);
  } else {
    snprintf(buf, sizeof buf, "%s: %s%s%s", name, msg ? msg : "an error",
             stack && *stack ? "\n" : "", stack ? stack : "");
  }
  s->host.log(s->host.ctx, CTUI_WM_SCRIPT_ERROR, buf);
  JS_FreeCString(s->cx, msg);
  JS_FreeCString(s->cx, stack);
  JS_FreeValue(s->cx, st);
  JS_FreeValue(s->cx, e);
}

/* code about to run: the budget starts (an outer run's goes on) */
static void enter(CTUI_WM_SCRIPT *s) {
  if (s->depth++ == 0) {
    s->stopped = 0;
    s->deadline = now_ms() + s->budget_ms;
  }
}

/* code done: the promises it settled run too, within the same budget */
static void leave(CTUI_WM_SCRIPT *s) {
  if (s->depth == 1) {
    JSContext *pcx;
    int r;
    while ((r = JS_ExecutePendingJob(s->rt, &pcx)) != 0) {
      if (r < 0) {
        report(s, "a promise");
        if (s->stopped) {
          break;
        }
      }
    }
    s->deadline = 0;
  }
  s->depth--;
}

/* a global function prelude.js defines, called with argv: its value
 * (JS_FreeValue it), JS_EXCEPTION reported */
static JSValue call(CTUI_WM_SCRIPT *s, const char *fn, int argc,
                    JSValueConst *argv) {
  JSValue g = JS_GetGlobalObject(s->cx);
  JSValue f = JS_GetPropertyStr(s->cx, g, fn);
  JSValue r =
      JS_IsFunction(s->cx, f) ? JS_Call(s->cx, f, g, argc, argv) : JS_UNDEFINED;
  if (JS_IsException(r)) {
    report(s, fn);
  }
  JS_FreeValue(s->cx, f);
  JS_FreeValue(s->cx, g);
  return r;
}

static const char PRELUDE[] =
#include "qjs_prelude.h"
    ;

CTUI_WM_SCRIPT *ctui_wm_qjs_open(const CTUI_WM_SCRIPT_HOST *host,
                                 int budget_ms) {
  CTUI_WM_SCRIPT *s = calloc(1, sizeof *s);
  if (!s) {
    return NULL;
  }
  s->host = *host;
  s->budget_ms = budget_ms > 0 ? budget_ms : 1000;
  s->rt = JS_NewRuntime();
  s->cx = s->rt ? JS_NewContext(s->rt) : NULL;
  if (!s->cx) {
    ctui_wm_qjs_close(s);
    return NULL;
  }
  JS_SetMemoryLimit(s->rt, QJS_MEMORY);
  JS_SetMaxStackSize(s->rt, QJS_STACK);
  JS_SetInterruptHandler(s->rt, interrupt, s);
  JS_SetContextOpaque(s->cx, s);
  JSValue g = JS_GetGlobalObject(s->cx);
  JSValue h = JS_NewObject(s->cx);
  JS_SetPropertyFunctionList(s->cx, h, HOST, sizeof HOST / sizeof *HOST);
  JS_SetPropertyStr(s->cx, g, "__host", h);
  JS_FreeValue(s->cx, g);
  if (ctui_wm_qjs_run(s, PRELUDE, sizeof PRELUDE - 1, "prelude.js") != 0) {
    ctui_wm_qjs_close(s);
    return NULL;
  }
  return s;
}

int ctui_wm_qjs_run(CTUI_WM_SCRIPT *s, const char *src, size_t n,
                    const char *name) {
  /* the engine wants its input NUL-terminated */
  char *copy = malloc(n + 1);
  if (!copy) {
    return -1;
  }
  memcpy(copy, src, n);
  copy[n] = '\0';
  enter(s);
  JSValue r =
      JS_Eval(s->cx, copy, n, name ? name : "<script>", JS_EVAL_TYPE_GLOBAL);
  free(copy);
  int rc = 0;
  if (JS_IsException(r)) {
    report(s, name ? name : "<script>");
    rc = -1;
  }
  JS_FreeValue(s->cx, r);
  leave(s);
  return rc;
}

int ctui_wm_qjs_hear(CTUI_WM_SCRIPT *s, int cookie, const char *type,
                     CTUI_WM_SCRIPT_NODE target, CTUI_WM_SCRIPT_NODE current,
                     const char *key) {
  enter(s);
  JSValue argv[5] = {JS_NewInt32(s->cx, cookie), JS_NewString(s->cx, type),
                     node_val(s->cx, target), node_val(s->cx, current),
                     key ? JS_NewString(s->cx, key) : JS_NULL};
  JSValue r = call(s, "__hear", 5, argv);
  int32_t out = 0;
  if (!JS_IsException(r)) {
    JS_ToInt32(s->cx, &out, r);
  }
  JS_FreeValue(s->cx, r);
  for (int i = 0; i < 5; i++) {
    JS_FreeValue(s->cx, argv[i]);
  }
  leave(s);
  return out & (CTUI_WM_SCRIPT_CANCEL | CTUI_WM_SCRIPT_STOP);
}

int ctui_wm_qjs_hear_ev(CTUI_WM_SCRIPT *s, int cookie,
                        const CTUI_WM_SCRIPT_EVENT *ev) {
  enter(s);
  JSValue argv[10] = {JS_NewInt32(s->cx, cookie),
                      JS_NewString(s->cx, ev->type),
                      node_val(s->cx, ev->target),
                      node_val(s->cx, ev->current),
                      ev->key ? JS_NewString(s->cx, ev->key) : JS_NULL,
                      JS_NewInt32(s->cx, (int32_t)ev->mods),
                      JS_NewInt32(s->cx, ev->button),
                      JS_NewInt32(s->cx, ev->x),
                      JS_NewInt32(s->cx, ev->y),
                      JS_NewUint32(s->cx, ev->serial)};
  JSValue r = call(s, "__hear", 10, argv);
  int32_t out = 0;
  if (!JS_IsException(r)) {
    JS_ToInt32(s->cx, &out, r);
  }
  JS_FreeValue(s->cx, r);
  for (int i = 0; i < 10; i++) {
    JS_FreeValue(s->cx, argv[i]);
  }
  leave(s);
  return out & (CTUI_WM_SCRIPT_CANCEL | CTUI_WM_SCRIPT_STOP);
}

void ctui_wm_qjs_timer(CTUI_WM_SCRIPT *s, int cookie) {
  enter(s);
  JSValue c = JS_NewInt32(s->cx, cookie);
  JS_FreeValue(s->cx, call(s, "__timer", 1, &c));
  leave(s);
}

void ctui_wm_qjs_reply(CTUI_WM_SCRIPT *s, int cookie,
                       const CTUI_WM_SCRIPT_REPLY *r) {
  enter(s);
  JSValue argv[7] = {JS_NewInt32(s->cx, cookie),
                     JS_NewInt32(s->cx, r->status),
                     JS_NewString(s->cx, r->type ? r->type : ""),
                     JS_NewStringLen(s->cx, r->body ? r->body : "", r->n),
                     JS_NewString(s->cx, r->url ? r->url : ""),
                     JS_NewString(s->cx, r->err ? r->err : ""),
                     r->headers ? JS_NewString(s->cx, r->headers) : JS_NULL};
  JS_FreeValue(s->cx, call(s, "__answer", 7, argv));
  for (int i = 0; i < 7; i++) {
    JS_FreeValue(s->cx, argv[i]);
  }
  leave(s);
}

void ctui_wm_qjs_answer(CTUI_WM_SCRIPT *s, int cookie, int status,
                        const char *type, const char *body, size_t n,
                        const char *url, const char *err) {
  CTUI_WM_SCRIPT_REPLY r = {.status = status,
                            .type = type,
                            .body = body,
                            .n = n,
                            .url = url,
                            .err = err};
  ctui_wm_qjs_reply(s, cookie, &r);
}

void ctui_wm_qjs_close(CTUI_WM_SCRIPT *s) {
  if (!s) {
    return;
  }
  if (s->cx) {
    JS_FreeContext(s->cx);
  }
  if (s->rt) {
    JS_FreeRuntime(s->rt);
  }
  free(s->nodes);
  free(s->set);
  free(s);
}

size_t ctui_wm_qjs_memory(CTUI_WM_SCRIPT *s) {
  JSMemoryUsage m;
  JS_ComputeMemoryUsage(s->rt, &m);
  return m.malloc_size > 0 ? (size_t)m.malloc_size : 0;
}
