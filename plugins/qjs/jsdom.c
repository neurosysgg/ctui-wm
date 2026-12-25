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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static CTUI_WM_SCRIPT *of(JSContext *js) { return JS_GetContextOpaque(js); }

/* --- the host's nodes as numbers --- */

static unsigned hash64(CTUI_WM_SCRIPT_NODE node) {
  node ^= node >> 33;
  node *= 0xff51afd7ed558ccdULL;
  node ^= node >> 33;

  return (unsigned)node;
}

/* the number standing for host `node` (0 for none), -1 without memory */
static int num_of(CTUI_WM_SCRIPT *script, CTUI_WM_SCRIPT_NODE node) {
  if (!node) {
    return 0;
  }

  if (script->setcap && script->setcap > 0) {
    for (unsigned i = hash64(node) & (unsigned)(script->setcap - 1);;
         i = (i + 1) & (unsigned)(script->setcap - 1)) {
      int number = script->set[i];
      if (!number) {
        break;
      }

      if (script->nodes[number - 1] == node) {
        return number;
      }
    }
  }

  /* a new one: the table at most half full */
  if ((script->nnodes + 1) * 2 > script->setcap) {
    int cap = script->setcap ? script->setcap * 2 : 256;
    int *set = calloc((size_t)cap, sizeof *set);

    if (!set) {
      return -1;
    }

    for (int number = 1; number <= script->nnodes; number++) {
      unsigned i = hash64(script->nodes[number - 1]) & (unsigned)(cap - 1);
      while (set[i]) {
        i = (i + 1) & (unsigned)(cap - 1);
      }

      set[i] = number;
    }

    free(script->set);
    script->set = set;
    script->setcap = cap;
  }

  if (script->nnodes == script->cap) {
    int cap = script->cap ? script->cap * 2 : 256;
    CTUI_WM_SCRIPT_NODE *x = realloc(script->nodes, sizeof *x * (size_t)cap);

    if (!x) {
      return -1;
    }

    script->nodes = x;
    script->cap = cap;
  }

  script->nodes[script->nnodes++] = node;
  unsigned i = hash64(node) & (unsigned)(script->setcap - 1);

  while (script->set[i]) {
    i = (i + 1) & (unsigned)(script->setcap - 1);
  }

  script->set[i] = script->nnodes;
  return script->nnodes;
}

static JSValue node_val(JSContext *js, CTUI_WM_SCRIPT_NODE node) {
  int number = num_of(of(js), node);
  return number < 0 ? JS_ThrowOutOfMemory(js) : JS_NewInt32(js, number);
}

/* argument i as a host node (0 for none or a number not handed out) */
static CTUI_WM_SCRIPT_NODE node_arg(JSContext *js, int argc, JSValueConst *argv,
                                    int i) {
  CTUI_WM_SCRIPT *script = of(js);
  int32_t number = 0;

  if (i >= argc || JS_ToInt32(js, &number, argv[i]) != 0 || number <= 0 ||
      number > script->nnodes) {
    return 0;
  }

  return script->nodes[number - 1];
}

/* argument i as a string (JS_FreeCString it), NULL for null / undefined */
static const char *str_arg(JSContext *js, int argc, JSValueConst *argv, int i) {
  if (i >= argc || JS_IsNull(argv[i]) || JS_IsUndefined(argv[i])) {
    return NULL;
  }

  return JS_ToCString(js, argv[i]);
}

/* a malloc'd string from the host as a value (NULL: null), freed */
static JSValue owned_str(JSContext *js, char *cur) {
  if (!cur) {
    return JS_NULL;
  }

  JSValue value = JS_NewString(js, cur);
  free(cur);
  return value;
}

static int int_arg(JSContext *js, int argc, JSValueConst *argv, int i) {
  int32_t value = 0;
  if (i < argc) {
    JS_ToInt32(js, &value, argv[i]);
  }

  return value;
}

/* the time a dialog waits for the user doesn't count against the budget */
static long long pause_begin(CTUI_WM_SCRIPT *script) {
  (void)script;
  return now_ms();
}
static void pause_end(CTUI_WM_SCRIPT *script, long long at) {
  if (script->deadline) {
    script->deadline += now_ms() - at;
  }
}

/* --- __host --- */

#define H(fn) of(js)->host.fn
#define HCTX of(js)->host.ctx

static JSValue h_doc(JSContext *js, JSValueConst this, int argc,
                     JSValueConst *argv) {
  (void)this, (void)argc, (void)argv;
  return node_val(js, H(document)(HCTX));
}

static JSValue h_kind(JSContext *js, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  return JS_NewInt32(js, node ? H(kind)(HCTX, node) : 0);
}

static JSValue h_name(JSContext *js, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  return node ? owned_str(js, H(name)(HCTX, node)) : JS_NULL;
}

static JSValue h_by_id(JSContext *js, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  const char *id = str_arg(js, argc, argv, 0);
  CTUI_WM_SCRIPT_NODE node = id ? H(by_id)(HCTX, id) : 0;

  JS_FreeCString(js, id);
  return node_val(js, node);
}

static JSValue h_query(JSContext *js, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE root = node_arg(js, argc, argv, 0);
  const char *sel = str_arg(js, argc, argv, 1);
  int max = int_arg(js, argc, argv, 2);
  max = max > 0 && max < QJS_QUERY_MAX ? max : QJS_QUERY_MAX;
  CTUI_WM_SCRIPT_NODE *out = malloc(sizeof *out * (size_t)max);
  int count = root && sel && out ? H(query)(HCTX, root, sel, out, max) : -1;

  JS_FreeCString(js, sel);
  if (count < 0) {
    free(out);
    return JS_NULL;
  }

  JSValue value = JS_NewArray(js);
  for (int i = 0; i < count; i++) {
    JS_SetPropertyUint32(js, value, (uint32_t)i, node_val(js, out[i]));
  }

  free(out);
  return value;
}

static JSValue h_rel(JSContext *js, JSValueConst this, int argc,
                     JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  return node_val(js,
                  node ? H(rel)(HCTX, node, int_arg(js, argc, argv, 1)) : 0);
}

static JSValue h_attr(JSContext *js, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  const char *name = str_arg(js, argc, argv, 1);
  JSValue value =
      node && name ? owned_str(js, H(attr)(HCTX, node, name)) : JS_NULL;

  JS_FreeCString(js, name);
  return value;
}

static JSValue h_set_attr(JSContext *js, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  const char *name = str_arg(js, argc, argv, 1);
  const char *value = str_arg(js, argc, argv, 2);
  int ok = node && name && H(set_attr)(HCTX, node, name, value) == 0;

  JS_FreeCString(js, name);
  JS_FreeCString(js, value);
  return JS_NewBool(js, ok);
}

static JSValue h_attr_names(JSContext *js, JSValueConst this, int argc,
                            JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  char *names = node ? H(attr_names)(HCTX, node) : NULL;
  JSValue value = JS_NewArray(js);
  uint32_t count_at = 0;

  for (const char *cur = names; cur && *cur; cur += strlen(cur) + 1) {
    JS_SetPropertyUint32(js, value, count_at++, JS_NewString(js, cur));
  }

  free(names);
  return value;
}

/* text / html read (which 0 / 1) */
static JSValue read_as(JSContext *js, int argc, JSValueConst *argv, int html) {
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  if (!node) {
    return JS_NULL;
  }

  return owned_str(js, html ? H(html)(HCTX, node) : H(text)(HCTX, node));
}

static JSValue h_text(JSContext *js, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  return read_as(js, argc, argv, 0);
}

static JSValue h_html(JSContext *js, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  return read_as(js, argc, argv, 1);
}

static JSValue write_as(JSContext *js, int argc, JSValueConst *argv, int html) {
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  const char *text = str_arg(js, argc, argv, 1);
  int ok = node && (html ? H(set_html)(HCTX, node, text ? text : "")
                         : H(set_text)(HCTX, node, text ? text : "")) == 0;

  JS_FreeCString(js, text);
  return JS_NewBool(js, ok);
}

static JSValue h_set_text(JSContext *js, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this;
  return write_as(js, argc, argv, 0);
}

static JSValue h_set_html(JSContext *js, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this;
  return write_as(js, argc, argv, 1);
}

static JSValue h_create(JSContext *js, JSValueConst this, int argc,
                        JSValueConst *argv) {
  (void)this;
  const char *tag = str_arg(js, argc, argv, 0);
  CTUI_WM_SCRIPT_NODE node = tag ? H(create)(HCTX, tag) : 0;

  JS_FreeCString(js, tag);
  return node_val(js, node);
}

static JSValue h_create_text(JSContext *js, JSValueConst this, int argc,
                             JSValueConst *argv) {
  (void)this;
  const char *text = str_arg(js, argc, argv, 0);
  CTUI_WM_SCRIPT_NODE node = H(create_text)(HCTX, text ? text : "");

  JS_FreeCString(js, text);
  return node_val(js, node);
}

static JSValue h_insert(JSContext *js, JSValueConst this, int argc,
                        JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  CTUI_WM_SCRIPT_NODE script_node = node_arg(js, argc, argv, 1);
  CTUI_WM_SCRIPT_NODE before_elem = node_arg(js, argc, argv, 2);

  return JS_NewBool(js,
                    node && script_node &&
                        H(insert)(HCTX, node, script_node, before_elem) == 0);
}

static JSValue h_remove(JSContext *js, JSValueConst this, int argc,
                        JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  return JS_NewBool(js, node && H(remove)(HCTX, node) == 0);
}

static JSValue h_listen(JSContext *js, JSValueConst this, int argc,
                        JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  const char *type = str_arg(js, argc, argv, 1);
  int cookie = int_arg(js, argc, argv, 2);
  int ok = node && type && H(listen)(HCTX, node, type, cookie) == 0;

  JS_FreeCString(js, type);
  return JS_NewBool(js, ok);
}

static JSValue h_unlisten(JSContext *js, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  const char *type = str_arg(js, argc, argv, 1);

  if (node && type) {
    H(unlisten)(HCTX, node, type, int_arg(js, argc, argv, 2));
  }

  JS_FreeCString(js, type);
  return JS_UNDEFINED;
}

static JSValue h_set_timer(JSContext *js, JSValueConst this, int argc,
                           JSValueConst *argv) {
  (void)this;
  int ms = int_arg(js, argc, argv, 0);
  return JS_NewInt32(js, H(set_timer)(HCTX, ms < 0 ? 0 : ms,
                                      int_arg(js, argc, argv, 1),
                                      int_arg(js, argc, argv, 2)));
}

static JSValue h_clear_timer(JSContext *js, JSValueConst this, int argc,
                             JSValueConst *argv) {
  (void)this;
  H(clear_timer)(HCTX, int_arg(js, argc, argv, 0));
  return JS_UNDEFINED;
}

static JSValue h_alert(JSContext *js, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);
  long long at = pause_begin(of(js));

  H(alert)(HCTX, value ? value : "");
  pause_end(of(js), at);
  JS_FreeCString(js, value);

  return JS_UNDEFINED;
}

static JSValue h_confirm(JSContext *js, JSValueConst this, int argc,
                         JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);
  long long at = pause_begin(of(js));
  int yes = H(confirm)(HCTX, value ? value : "");

  pause_end(of(js), at);
  JS_FreeCString(js, value);
  return JS_NewBool(js, yes);
}

static JSValue h_prompt(JSContext *js, JSValueConst this, int argc,
                        JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);
  const char *def = str_arg(js, argc, argv, 1);
  long long at = pause_begin(of(js));
  char *rest = H(prompt)(HCTX, value ? value : "", def ? def : "");

  pause_end(of(js), at);
  JS_FreeCString(js, value);
  JS_FreeCString(js, def);

  return owned_str(js, rest);
}

static JSValue h_store_get(JSContext *js, JSValueConst this, int argc,
                           JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);
  JSValue stored_value =
      value ? owned_str(js, H(store_get)(HCTX, value)) : JS_NULL;

  JS_FreeCString(js, value);
  return stored_value;
}

static JSValue h_store_set(JSContext *js, JSValueConst this, int argc,
                           JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);
  const char *text = str_arg(js, argc, argv, 1);

  if (value) {
    H(store_set)(HCTX, value, text);
  }

  JS_FreeCString(js, value);
  JS_FreeCString(js, text);
  return JS_UNDEFINED;
}

static JSValue h_log(JSContext *js, JSValueConst this, int argc,
                     JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 1);

  H(log)(HCTX, int_arg(js, argc, argv, 0), value ? value : "");
  JS_FreeCString(js, value);
  return JS_UNDEFINED;
}

static JSValue h_go(JSContext *js, JSValueConst this, int argc,
                    JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);

  if (value && H(go)) {
    H(go)(HCTX, value);
  }

  JS_FreeCString(js, value);
  return JS_UNDEFINED;
}

static JSValue h_open(JSContext *js, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);

  if (value && H(open)) {
    H(open)(HCTX, value);
  }

  else if (value && H(go)) {
    H(go)(HCTX, value);
  }

  JS_FreeCString(js, value);
  return JS_UNDEFINED;
}

static JSValue h_address(JSContext *js, JSValueConst this, int argc,
                         JSValueConst *argv) {
  (void)this, (void)argc, (void)argv;
  char *url = H(address) ? H(address)(HCTX) : NULL;
  JSValue value = JS_NewString(js, url ? url : "");

  free(url);
  return value;
}

static JSValue h_current(JSContext *js, JSValueConst this, int argc,
                         JSValueConst *argv) {
  (void)this, (void)argc, (void)argv;
  return node_val(js, H(current) ? H(current)(HCTX) : 0);
}

/* request(method, url, headers, body, cookie): 0 sent, -1 refused */
static JSValue h_request(JSContext *js, JSValueConst this, int argc,
                         JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);
  const char *text = str_arg(js, argc, argv, 1);
  const char *h = str_arg(js, argc, argv, 2);
  size_t len = 0;
  const char *buf = argc > 3 && JS_IsString(argv[3])
                        ? JS_ToCStringLen(js, &len, argv[3])
                        : NULL;
  int result = text && H(request) ? H(request)(HCTX, value, text, h, buf, len,
                                               int_arg(js, argc, argv, 4))
                                  : -1;

  JS_FreeCString(js, value);
  JS_FreeCString(js, text);
  JS_FreeCString(js, h);
  JS_FreeCString(js, buf);

  return JS_NewInt32(js, result);
}

static JSValue h_abort(JSContext *js, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  if (H(abort)) {
    H(abort)(HCTX, int_arg(js, argc, argv, 0));
  }

  return JS_UNDEFINED;
}

static JSValue h_cookie_get(JSContext *js, JSValueConst this, int argc,
                            JSValueConst *argv) {
  (void)this, (void)argc, (void)argv;
  char *cur = H(cookie_get) ? H(cookie_get)(HCTX) : NULL;
  JSValue value = JS_NewString(js, cur ? cur : "");

  free(cur);
  return value;
}

static JSValue h_cookie_set(JSContext *js, JSValueConst this, int argc,
                            JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);

  if (value && H(cookie_set)) {
    H(cookie_set)(HCTX, value);
  }

  JS_FreeCString(js, value);
  return JS_UNDEFINED;
}

static JSValue h_set_address(JSContext *js, JSValueConst this, int argc,
                             JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);
  int result = value && H(set_address) ? H(set_address)(HCTX, value) : -1;

  JS_FreeCString(js, value);
  return JS_NewInt32(js, result);
}

static JSValue h_viewport(JSContext *js, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this, (void)argc, (void)argv;
  int w = 640;
  int h = 400;

  if (H(viewport)) {
    H(viewport)(HCTX, &w, &h);
  }

  JSValue value = JS_NewArray(js);
  JS_SetPropertyUint32(js, value, 0, JS_NewInt32(js, w));
  JS_SetPropertyUint32(js, value, 1, JS_NewInt32(js, h));

  return value;
}

static JSValue h_media(JSContext *js, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);
  int result = value && H(media) ? H(media)(HCTX, value) : 0;

  JS_FreeCString(js, value);
  return JS_NewBool(js, result);
}

static JSValue h_computed(JSContext *js, JSValueConst this, int argc,
                          JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  return node && H(computed) ? owned_str(js, H(computed)(HCTX, node)) : JS_NULL;
}

static JSValue h_copy(JSContext *js, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  const char *text = str_arg(js, argc, argv, 0);
  int result = text && H(copy) ? H(copy)(HCTX, text) : -1;

  JS_FreeCString(js, text);
  return JS_NewInt32(js, result);
}

/* a synchronous request's wait: the app's time, not the script's */
static JSValue h_wait(JSContext *js, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  if (!H(wait)) {
    return JS_NewInt32(js, -1);
  }

  long long at = pause_begin(of(js));
  int result =
      H(wait)(HCTX, int_arg(js, argc, argv, 0), int_arg(js, argc, argv, 1));

  pause_end(of(js), at);
  return JS_NewInt32(js, result);
}

static JSValue h_post(JSContext *js, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  const char *value = str_arg(js, argc, argv, 0);
  const char *text = str_arg(js, argc, argv, 1);
  size_t len = 0;
  const char *buf = argc > 2 && JS_IsString(argv[2])
                        ? JS_ToCStringLen(js, &len, argv[2])
                        : NULL;

  if (value && H(post)) {
    H(post)(HCTX, value, text, buf ? buf : "", buf ? len : 0);
  }

  JS_FreeCString(js, value);
  JS_FreeCString(js, text);
  JS_FreeCString(js, buf);

  return JS_UNDEFINED;
}

static JSValue h_history(JSContext *js, JSValueConst this, int argc,
                         JSValueConst *argv) {
  (void)this;
  if (H(history)) {
    H(history)(HCTX, int_arg(js, argc, argv, 0));
  }

  return JS_UNDEFINED;
}

/* load(node, src, cookie): 0 on its way, -1 refused */
static JSValue h_load(JSContext *js, JSValueConst this, int argc,
                      JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);
  const char *value = str_arg(js, argc, argv, 1);
  int result = node && value && H(load)
                   ? H(load)(HCTX, node, value, int_arg(js, argc, argv, 2))
                   : -1;

  JS_FreeCString(js, value);
  return JS_NewInt32(js, result);
}

static JSValue h_focus(JSContext *js, JSValueConst this, int argc,
                       JSValueConst *argv) {
  (void)this;
  CTUI_WM_SCRIPT_NODE node = node_arg(js, argc, argv, 0);

  if (node && H(focus)) {
    H(focus)(HCTX, node);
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

static int interrupt(JSContext *js, void *opaque) {
  (void)js;
  CTUI_WM_SCRIPT *script = opaque;

  if (script->deadline && now_ms() > script->deadline) {
    script->stopped = 1;
    return 1;
  }

  return 0;
}

/* the exception pending, told to the host as an error (name: where) */
static void report(CTUI_WM_SCRIPT *script, const char *name) {
  JSValue value = JS_GetException(script->cx);
  const char *msg = JS_ToCString(script->cx, value);
  JSValue stack_at = JS_IsObject(value)
                         ? JS_GetPropertyStr(script->cx, value, "stack")
                         : JS_UNDEFINED;
  const char *stack =
      JS_IsUndefined(stack_at) ? NULL : JS_ToCString(script->cx, stack_at);
  char buf[1024];

  if (script->stopped) {
    snprintf(buf, sizeof buf, "%s: stopped after %d ms (too long)", name,
             script->budget_ms);
  }

  else {
    snprintf(buf, sizeof buf, "%s: %s%s%s", name, msg ? msg : "an error",
             stack && *stack ? "\n" : "", stack ? stack : "");
  }

  script->host.log(script->host.ctx, CTUI_WM_SCRIPT_ERROR, buf);
  JS_FreeCString(script->cx, msg);
  JS_FreeCString(script->cx, stack);
  JS_FreeValue(script->cx, stack_at);
  JS_FreeValue(script->cx, value);
}

/* code about to run: the budget starts (an outer run's goes on) */
static void enter(CTUI_WM_SCRIPT *script) {
  if (script->depth++ == 0) {
    script->stopped = 0;
    script->deadline = now_ms() + script->budget_ms;
  }
}

/* code done: the promises it settled run too, within the same budget */
static void leave(CTUI_WM_SCRIPT *script) {
  if (script->depth == 1) {
    JSContext *pcx;
    int job_result;

    while ((job_result = JS_ExecutePendingJob(script->rt, &pcx)) != 0) {
      if (job_result < 0) {
        report(script, "a promise");
        if (script->stopped) {
          break;
        }
      }
    }

    script->deadline = 0;
  }

  script->depth--;
}

/* a global function prelude.js defines, called with argv: its value
 * (JS_FreeValue it), JS_EXCEPTION reported */
static JSValue call(CTUI_WM_SCRIPT *script, const char *fn, int argc,
                    JSValueConst *argv) {
  JSValue value = JS_GetGlobalObject(script->cx);
  JSValue callee = JS_GetPropertyStr(script->cx, value, fn);
  JSValue returned = JS_IsFunction(script->cx, callee)
                         ? JS_Call(script->cx, callee, value, argc, argv)
                         : JS_UNDEFINED;

  if (JS_IsException(returned)) {
    report(script, fn);
  }

  JS_FreeValue(script->cx, callee);
  JS_FreeValue(script->cx, value);
  return returned;
}

static const char PRELUDE[] =
#include "qjs_prelude.h"
    ;

CTUI_WM_SCRIPT *ctui_wm_qjs_open(const CTUI_WM_SCRIPT_HOST *host,
                                 int budget_ms) {
  CTUI_WM_SCRIPT *script = calloc(1, sizeof *script);
  if (!script) {
    return NULL;
  }

  script->host = *host;
  script->budget_ms = budget_ms > 0 ? budget_ms : 1000;
  script->rt = JS_NewRuntime();
  script->cx = script->rt ? JS_NewContext(script->rt) : NULL;

  if (!script->cx) {
    ctui_wm_qjs_close(script);
    return NULL;
  }

  JS_SetMemoryLimit(script->rt, QJS_MEMORY);
  JS_SetMaxStackSize(script->rt, QJS_STACK);
  JS_SetInterruptHandler(script->rt, interrupt, script);
  JS_SetContextOpaque(script->cx, script);
  JSValue value = JS_GetGlobalObject(script->cx);
  JSValue h = JS_NewObject(script->cx);

  JS_SetPropertyFunctionList(script->cx, h, HOST, sizeof HOST / sizeof *HOST);
  JS_SetPropertyStr(script->cx, value, "__host", h);
  JS_FreeValue(script->cx, value);

  if (ctui_wm_qjs_run(script, PRELUDE, sizeof PRELUDE - 1, "prelude.js") != 0) {
    ctui_wm_qjs_close(script);
    return NULL;
  }

  return script;
}

int ctui_wm_qjs_run(CTUI_WM_SCRIPT *script, const char *src, size_t len,
                    const char *name) {
  /* the engine wants its input NUL-terminated */
  char *copy = malloc(len + 1);
  if (!copy) {
    return -1;
  }

  memcpy(copy, src, len);
  copy[len] = '\0';
  enter(script);
  JSValue value = JS_Eval(script->cx, copy, len, name ? name : "<script>",
                          JS_EVAL_TYPE_GLOBAL);
  free(copy);
  int rc = 0;

  if (JS_IsException(value)) {
    report(script, name ? name : "<script>");
    rc = -1;
  }

  JS_FreeValue(script->cx, value);
  leave(script);
  return rc;
}

int ctui_wm_qjs_hear(CTUI_WM_SCRIPT *script, int cookie, const char *type,
                     CTUI_WM_SCRIPT_NODE target, CTUI_WM_SCRIPT_NODE current,
                     const char *key) {
  enter(script);
  JSValue argv[5] = {
      JS_NewInt32(script->cx, cookie), JS_NewString(script->cx, type),
      node_val(script->cx, target), node_val(script->cx, current),
      key ? JS_NewString(script->cx, key) : JS_NULL};
  JSValue value = call(script, "__hear", 5, argv);
  int32_t out = 0;

  if (!JS_IsException(value)) {
    JS_ToInt32(script->cx, &out, value);
  }

  JS_FreeValue(script->cx, value);
  for (int i = 0; i < 5; i++) {
    JS_FreeValue(script->cx, argv[i]);
  }

  leave(script);
  return out & (CTUI_WM_SCRIPT_CANCEL | CTUI_WM_SCRIPT_STOP);
}

int ctui_wm_qjs_hear_ev(CTUI_WM_SCRIPT *script, int cookie,
                        const CTUI_WM_SCRIPT_EVENT *event) {
  enter(script);
  JSValue argv[10] = {JS_NewInt32(script->cx, cookie),
                      JS_NewString(script->cx, event->type),
                      node_val(script->cx, event->target),
                      node_val(script->cx, event->current),
                      event->key ? JS_NewString(script->cx, event->key)
                                 : JS_NULL,
                      JS_NewInt32(script->cx, (int32_t)event->mods),
                      JS_NewInt32(script->cx, event->button),
                      JS_NewInt32(script->cx, event->x),
                      JS_NewInt32(script->cx, event->y),
                      JS_NewUint32(script->cx, event->serial)};
  JSValue value = call(script, "__hear", 10, argv);
  int32_t out = 0;

  if (!JS_IsException(value)) {
    JS_ToInt32(script->cx, &out, value);
  }

  JS_FreeValue(script->cx, value);
  for (int i = 0; i < 10; i++) {
    JS_FreeValue(script->cx, argv[i]);
  }

  leave(script);
  return out & (CTUI_WM_SCRIPT_CANCEL | CTUI_WM_SCRIPT_STOP);
}

void ctui_wm_qjs_timer(CTUI_WM_SCRIPT *script, int cookie) {
  enter(script);
  JSValue value = JS_NewInt32(script->cx, cookie);

  JS_FreeValue(script->cx, call(script, "__timer", 1, &value));
  leave(script);
}

void ctui_wm_qjs_reply(CTUI_WM_SCRIPT *script, int cookie,
                       const CTUI_WM_SCRIPT_REPLY *reply) {
  enter(script);
  JSValue argv[7] = {
      JS_NewInt32(script->cx, cookie),
      JS_NewInt32(script->cx, reply->status),
      JS_NewString(script->cx, reply->type ? reply->type : ""),
      JS_NewStringLen(script->cx, reply->body ? reply->body : "", reply->n),
      JS_NewString(script->cx, reply->url ? reply->url : ""),
      JS_NewString(script->cx, reply->err ? reply->err : ""),
      reply->headers ? JS_NewString(script->cx, reply->headers) : JS_NULL};

  JS_FreeValue(script->cx, call(script, "__answer", 7, argv));
  for (int i = 0; i < 7; i++) {
    JS_FreeValue(script->cx, argv[i]);
  }

  leave(script);
}

void ctui_wm_qjs_answer(CTUI_WM_SCRIPT *script, int cookie, int status,
                        const char *type, const char *body, size_t len,
                        const char *url, const char *err) {
  CTUI_WM_SCRIPT_REPLY reply = {.status = status,
                                .type = type,
                                .body = body,
                                .n = len,
                                .url = url,
                                .err = err};
  ctui_wm_qjs_reply(script, cookie, &reply);
}

void ctui_wm_qjs_close(CTUI_WM_SCRIPT *script) {
  if (!script) {
    return;
  }

  if (script->cx) {
    JS_FreeContext(script->cx);
  }

  if (script->rt) {
    JS_FreeRuntime(script->rt);
  }

  free(script->nodes);
  free(script->set);
  free(script);
}

size_t ctui_wm_qjs_memory(CTUI_WM_SCRIPT *script) {
  JSMemoryUsage usage;
  JS_ComputeMemoryUsage(script->rt, &usage);
  return usage.malloc_size > 0 ? (size_t)usage.malloc_size : 0;
}
