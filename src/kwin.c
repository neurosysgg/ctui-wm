/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "kwin.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CTUI_WM_KWIN_PATH "/org/ctuiwm/KWin"
#define CTUI_WM_KWIN_IFACE "org.ctuiwm.KWin"
/* the name the script is loaded under, so a restarted supervisor finds
 * (and unloads) its predecessor's */
#define CTUI_WM_KWIN_PLUGIN "ctui-wm"

/* --- the store --- */

void ctui_wm_kwin_init(CTUI_WM_KWIN *k) { *k = (CTUI_WM_KWIN){0}; }

static void window_free(CTUI_WM_WINDOW *w) {
  free(w->id);
  free(w->caption);
  free(w->cls);
  free(w->app);
  free(w->output);
  free(w->icon_path);
  for (int i = 0; i < w->desktop_count; i++) {
    free(w->desktops[i]);
  }
  free(w->desktops);
}

static void clear(CTUI_WM_KWIN *k) {
  for (int i = 0; i < k->count; i++) {
    window_free(&k->windows[i]);
  }
  k->count = 0;
  free(k->active);
  k->active = NULL;
}

CTUI_WM_WINDOW *ctui_wm_kwin_find(CTUI_WM_KWIN *k, const char *id) {
  for (int i = 0; id && i < k->count; i++) {
    if (strcmp(k->windows[i].id, id) == 0) {
      return &k->windows[i];
    }
  }
  return NULL;
}

/* replaces *field with a copy of value; 1 if that changed it */
static int set_str(char **field, const char *value) {
  if (*field && strcmp(*field, value) == 0) {
    return 0;
  }
  free(*field);
  *field = strdup(value);
  return 1;
}

static int set_desktops(CTUI_WM_WINDOW *w, const CTUI_WM_JSON *list) {
  int n = list && list->type == CTUI_WM_JSON_ARRAY ? list->count : 0;
  int same = n == w->desktop_count;
  for (int i = 0; same && i < n; i++) {
    same = strcmp(w->desktops[i], ctui_wm_json_str(&list->items[i], "")) == 0;
  }
  if (same) {
    return 0;
  }
  for (int i = 0; i < w->desktop_count; i++) {
    free(w->desktops[i]);
  }
  free(w->desktops);
  w->desktops = n ? calloc((size_t)n, sizeof *w->desktops) : NULL;
  for (int i = 0; i < n; i++) {
    w->desktops[i] = strdup(ctui_wm_json_str(&list->items[i], ""));
  }
  w->desktop_count = n;
  return 1;
}

static int update_window(CTUI_WM_KWIN *k, const char *id,
                         const CTUI_WM_JSON *ev) {
  CTUI_WM_WINDOW *w = ctui_wm_kwin_find(k, id);
  int changed = 0;
  if (!w) {
    if (k->count == k->cap) {
      k->cap = k->cap ? k->cap * 2 : 16;
      k->windows = realloc(k->windows, (size_t)k->cap * sizeof *k->windows);
    }
    w = &k->windows[k->count++];
    *w = (CTUI_WM_WINDOW){.id = strdup(id), .seq = k->next_seq++};
    changed = 1;
  }
  changed |= set_str(&w->caption,
                     ctui_wm_json_str(ctui_wm_json_get(ev, "caption"), ""));
  changed |=
      set_str(&w->cls, ctui_wm_json_str(ctui_wm_json_get(ev, "class"), ""));
  changed |=
      set_str(&w->app, ctui_wm_json_str(ctui_wm_json_get(ev, "app"), ""));
  changed |= set_str(&w->output,
                     ctui_wm_json_str(ctui_wm_json_get(ev, "output"), ""));
  changed |= set_desktops(w, ctui_wm_json_get(ev, "desktops"));
  int minimized = ctui_wm_json_bool(ctui_wm_json_get(ev, "minimized"), 0);
  int pid = (int)ctui_wm_json_num(ctui_wm_json_get(ev, "pid"), 0);
  changed |= minimized != w->minimized || pid != w->pid;
  w->minimized = minimized;
  w->pid = pid;
  return changed;
}

static int remove_window(CTUI_WM_KWIN *k, const char *id) {
  CTUI_WM_WINDOW *w = ctui_wm_kwin_find(k, id);
  if (!w) {
    return 0;
  }
  window_free(w);
  int i = (int)(w - k->windows);
  memmove(w, w + 1, (size_t)(k->count - i - 1) * sizeof *w);
  k->count--;
  /* "active" stays: the id just matches nothing until KWin names the
   * next one */
  return 1;
}

int ctui_wm_kwin_event(CTUI_WM_KWIN *k, const CTUI_WM_JSON *ev) {
  const char *what = ctui_wm_json_str(ctui_wm_json_get(ev, "ev"), "");
  const char *id = ctui_wm_json_str(ctui_wm_json_get(ev, "id"), NULL);
  int changed = 0;
  if (strcmp(what, "reset") == 0) {
    changed = k->count > 0 || k->active;
    clear(k);
  } else if (!id) {
    return 0;
  } else if (strcmp(what, "window") == 0) {
    changed = update_window(k, id, ev);
  } else if (strcmp(what, "remove") == 0) {
    changed = remove_window(k, id);
  } else if (strcmp(what, "active") == 0) {
    changed = set_str(&k->active, id);
  } else if (strcmp(what, "desktop") == 0) {
    changed = set_str(&k->desktop, id);
  }
  if (changed && k->changed) {
    k->changed(k, k->userdata);
  }
  return changed;
}

void ctui_wm_kwin_json(const CTUI_WM_KWIN *k, CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "{\"windows\":[", 12);
  for (int i = 0; i < k->count; i++) {
    const CTUI_WM_WINDOW *w = &k->windows[i];
    ctui_wm_buf_add(out, i ? ",{\"id\":" : "{\"id\":", i ? 7 : 6);
    ctui_wm_json_quote(out, w->id);
    ctui_wm_buf_add(out, ",\"caption\":", 11);
    ctui_wm_json_quote(out, w->caption);
    ctui_wm_buf_add(out, ",\"class\":", 9);
    ctui_wm_json_quote(out, w->cls);
    ctui_wm_buf_add(out, ",\"app\":", 7);
    ctui_wm_json_quote(out, w->app);
    ctui_wm_buf_add(out, ",\"output\":", 10);
    ctui_wm_json_quote(out, w->output);
    ctui_wm_buf_printf(out, ",\"icon_path\":");
    ctui_wm_json_quote(out, w->icon_path ? w->icon_path : "");
    ctui_wm_buf_add(out, ",\"desktops\":[", 13);
    for (int d = 0; d < w->desktop_count; d++) {
      if (d) {
        ctui_wm_buf_add(out, ",", 1);
      }
      ctui_wm_json_quote(out, w->desktops[d]);
    }
    ctui_wm_buf_printf(out, "],\"minimized\":%s}",
                       w->minimized ? "true" : "false");
  }
  ctui_wm_buf_add(out, "],\"active\":", 11);
  ctui_wm_json_quote(out, k->active ? k->active : "");
  ctui_wm_buf_add(out, ",\"desktop\":", 11);
  ctui_wm_json_quote(out, k->desktop ? k->desktop : "");
  ctui_wm_buf_add(out, "}", 1);
}

/* --- the script --- */

/* Only taskbar windows are reported (normal, not skipTaskbar), so layer
 * surfaces -- our own zones and popups -- never show up, and a zone taking
 * focus on a click doesn't count as a window being activated. "last" is
 * the window a "toggle" minimizes, for the same reason: by the time a
 * click on a window list arrives, its zone has the focus. */
static const char SCRIPT[] =
    "// ctui-wm's KWin bridge: generated by the supervisor, loaded as\n"
    "// \"" CTUI_WM_KWIN_PLUGIN "\". Reports taskbar windows, runs commands "
    "from Poll().\n"
    "const SVC = \"%s\", PATH = \"" CTUI_WM_KWIN_PATH "\", IFACE = \""
    CTUI_WM_KWIN_IFACE "\";\n"
    "function send(ev) { callDBus(SVC, PATH, IFACE, \"Event\", "
    "JSON.stringify(ev)); }\n"
    "function key(w) { return w.internalId.toString(); }\n"
    "function wanted(w) { return w.normalWindow && !w.skipTaskbar; }\n"
    "function info(w) {\n"
    "  return {ev: \"window\", id: key(w), caption: w.caption,\n"
    "          class: w.resourceClass, app: w.desktopFileName,\n"
    "          output: w.output ? w.output.name : \"\",\n"
    "          desktops: w.onAllDesktops ? [] : w.desktops.map(d => d.id),\n"
    "          minimized: w.minimized, pid: w.pid};\n"
    "}\n"
    "function update(w) { send(wanted(w) ? info(w) : {ev: \"remove\", id: "
    "key(w)}); }\n"
    "function watch(w) {\n"
    "  const u = () => update(w);\n"
    "  for (const s of [w.captionChanged, w.minimizedChanged, "
    "w.outputChanged,\n"
    "                   w.desktopsChanged, w.onAllDesktopsChanged,\n"
    "                   w.skipTaskbarChanged, w.desktopFileNameChanged])\n"
    "    if (s) s.connect(u);\n"
    "}\n"
    "let last = null;\n"
    "function activated(w) {\n"
    "  if (w && wanted(w)) { last = w; send({ev: \"active\", id: key(w)}); "
    "}\n"
    "}\n"
    "function run(c) {\n"
    "  const w = workspace.windowList().find(w => key(w) === c.id);\n"
    "  if (!w) return;\n"
    "  const here = w.onAllDesktops ||\n"
    "    w.desktops.some(d => d.id === workspace.currentDesktop.id);\n"
    "  if (c.action === \"toggle\" && w === last && !w.minimized && here)\n"
    "    w.minimized = true;\n"
    "  else if (c.action === \"toggle\" || c.action === \"activate\") {\n"
    "    w.minimized = false;\n"
    "    workspace.activeWindow = w;\n"
    "  } else if (c.action === \"minimize\") w.minimized = true;\n"
    "  else if (c.action === \"close\") w.closeWindow();\n"
    "  else if (c.action === \"place\") {\n"
    "    const o = workspace.screens.find(s => s.name === c.output);\n"
    "    if (!o) return;\n"
    "    if (w.maximizable) w.setMaximize(false, false);\n"
    "    w.minimized = false;\n"
    "    w.frameGeometry = {x: o.geometry.x + c.x, y: o.geometry.y + c.y,\n"
    "                       width: c.w, height: c.h};\n"
    "    workspace.activeWindow = w;\n"
    "  }\n"
    "}\n"
    "function poll() {\n"
    "  callDBus(SVC, PATH, IFACE, \"Poll\", function (line) {\n"
    "    if (line) {\n"
    "      try { run(JSON.parse(line)); }\n"
    "      catch (e) { console.warn(\"ctui-wm bridge:\", e); }\n"
    "    }\n"
    "    poll();\n"
    "  });\n"
    "}\n"
    "workspace.windowAdded.connect(w => { watch(w); update(w); });\n"
    "workspace.windowRemoved.connect(w => {\n"
    "  if (w === last) last = null;\n"
    "  send({ev: \"remove\", id: key(w)});\n"
    "});\n"
    "workspace.windowActivated.connect(activated);\n"
    "workspace.currentDesktopChanged.connect(() =>\n"
    "  send({ev: \"desktop\", id: workspace.currentDesktop.id}));\n"
    "send({ev: \"reset\"});\n"
    "for (const w of workspace.windowList()) {\n"
    "  watch(w);\n"
    "  if (wanted(w)) send(info(w));\n"
    "}\n"
    "activated(workspace.activeWindow);\n"
    "send({ev: \"desktop\", id: workspace.currentDesktop.id});\n"
    "poll();\n";

void ctui_wm_kwin_script(CTUI_WM_BUF *out, const char *service) {
  ctui_wm_buf_printf(out, SCRIPT, service);
}

/* --- commands (the long poll) --- */

static void answer_poll(CTUI_WM_KWIN *k, const char *line) {
  if (!k->poll) {
    return;
  }
  int r = sd_bus_reply_method_return(k->poll, "s", line);
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:KWIN] - can't answer Poll: %s\n",
              strerror(-r));
  }
  k->poll = sd_bus_message_unref(k->poll);
}

/* hands the next queued command to a waiting Poll() */
static void pump(CTUI_WM_KWIN *k) {
  if (!k->poll || k->queued == 0) {
    return;
  }
  char *line = k->queue[0];
  memmove(k->queue, k->queue + 1, (size_t)(k->queued - 1) * sizeof *k->queue);
  k->queued--;
  answer_poll(k, line);
  free(line);
}

int ctui_wm_kwin_command(CTUI_WM_KWIN *k, const char *action,
                         const char *id) {
  static const char *const actions[] = {"activate", "toggle", "minimize",
                                        "close"};
  int known = 0;
  for (size_t i = 0; i < sizeof actions / sizeof *actions; i++) {
    known |= strcmp(action, actions[i]) == 0;
  }
  if (!known || !ctui_wm_kwin_find(k, id) ||
      k->queued == CTUI_WM_KWIN_QUEUE) {
    return -1;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"action\":\"%s\",\"id\":", action);
  ctui_wm_json_quote(&b, id);
  ctui_wm_buf_add(&b, "}", 1);
  k->queue[k->queued++] = b.s;
  ctui_logf(E_INF, "[CTUI_WM:KWIN] - %s %s @ tick %d\n", action, id,
            ctui_tick_advance());
  pump(k);
  return 0;
}

int ctui_wm_kwin_place(CTUI_WM_KWIN *k, const char *id, const char *output,
                       int x, int y, int w, int h) {
  if (!ctui_wm_kwin_find(k, id) || k->queued == CTUI_WM_KWIN_QUEUE) {
    return -1;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, "{\"action\":\"place\",\"id\":", 23);
  ctui_wm_json_quote(&b, id);
  ctui_wm_buf_add(&b, ",\"output\":", 10);
  ctui_wm_json_quote(&b, output);
  ctui_wm_buf_printf(&b, ",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}", x, y, w,
                     h);
  k->queue[k->queued++] = b.s;
  ctui_logf(E_INF, "[CTUI_WM:KWIN] - place %s at %s %dx%d+%d+%d @ tick %d\n",
            id, output, w, h, x, y, ctui_tick_advance());
  pump(k);
  return 0;
}

long ctui_wm_kwin_next_ms(const CTUI_WM_KWIN *k, long now_ms) {
  if (!k->poll) {
    return -1;
  }
  long due = k->poll_since_ms + CTUI_WM_KWIN_POLL_MS - now_ms;
  return due > 0 ? due : 0;
}

void ctui_wm_kwin_tick(CTUI_WM_KWIN *k, long now_ms) {
  if (k->poll && ctui_wm_kwin_next_ms(k, now_ms) == 0) {
    answer_poll(k, "");
  }
}

/* --- the bus side --- */

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int method_event(sd_bus_message *m, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CTUI_WM_KWIN *k = userdata;
  const char *line;
  int r = sd_bus_message_read(m, "s", &line);
  if (r < 0) {
    return r;
  }
  char perr[128];
  CTUI_WM_JSON *ev = ctui_wm_json_parse(line, perr, sizeof perr);
  if (ev) {
    ctui_wm_kwin_event(k, ev);
    ctui_wm_json_free(ev);
  } else {
    ctui_logf(E_WRN, "[CTUI_WM:KWIN] - bad event from the script: %s\n",
              perr);
  }
  return sd_bus_reply_method_return(m, "");
}

static int method_poll(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_KWIN *k = userdata;
  /* a second poller (a script we failed to unload) replaces the first */
  answer_poll(k, "");
  k->poll = sd_bus_message_ref(m);
  k->poll_since_ms = mono_ms();
  pump(k);
  return 1; /* answered later */
}

static const sd_bus_vtable KWIN_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Event", "s", "", method_event, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Poll", "", "s", method_poll, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};

static int run_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_KWIN *k = userdata;
  if (!k->bus) {
    return 0; /* freed meanwhile */
  }
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:KWIN] - KWin won't run the script: %s\n",
              e->message);
    return 0;
  }
  k->loaded = 1;
  ctui_logf(E_INF, "[CTUI_WM:KWIN] - bridge script running @ tick %d\n",
            ctui_tick_advance());
  return 0;
}

static int load_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_KWIN *k = userdata;
  if (!k->bus) {
    return 0; /* freed meanwhile */
  }
  const sd_bus_error *e = sd_bus_message_get_error(m);
  int id = -1;
  if (e || sd_bus_message_read(m, "i", &id) < 0 || id < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:KWIN] - KWin won't load %s: %s\n",
              k->script_path, e ? e->message : "refused");
    return 0;
  }
  char path[64];
  snprintf(path, sizeof path, "/Scripting/Script%d", id);
  int r = sd_bus_call_method_async(k->bus, NULL, "org.kde.KWin", path,
                                   "org.kde.kwin.Script", "run", run_reply,
                                   k, "");
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:KWIN] - can't start the script: %s\n",
              strerror(-r));
  }
  return 0;
}

static int unload_reply(sd_bus_message *m, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CTUI_WM_KWIN *k = userdata;
  if (!k->bus) {
    return 0; /* freed meanwhile */
  }
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (e) {
    /* most likely no KWin on this bus (dbus-run-session) */
    ctui_logf(E_WRN, "[CTUI_WM:KWIN] - no KWin scripting (%s), no window "
                     "list\n",
              e->message);
    return 0;
  }
  int r = sd_bus_call_method_async(k->bus, NULL, "org.kde.KWin", "/Scripting",
                                   "org.kde.kwin.Scripting", "loadScript",
                                   load_reply, k, "ss", k->script_path,
                                   CTUI_WM_KWIN_PLUGIN);
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:KWIN] - can't load the script: %s\n",
              strerror(-r));
  }
  return 0;
}

int ctui_wm_kwin_bus(CTUI_WM_KWIN *k, sd_bus *bus, const char *dir) {
  const char *unique = NULL;
  if (sd_bus_get_unique_name(bus, &unique) < 0) {
    return -1;
  }
  snprintf(k->script_path, sizeof k->script_path, "%s/kwin-bridge.js", dir);
  FILE *f = fopen(k->script_path, "w");
  if (!f) {
    ctui_logf(E_ERR, "[CTUI_WM:KWIN] - can't write %s: %s\n", k->script_path,
              strerror(errno));
    return -1;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_kwin_script(&b, unique);
  fputs(b.s, f);
  fclose(f);
  free(b.s);

  int r = sd_bus_add_object_vtable(bus, &k->slot, CTUI_WM_KWIN_PATH,
                                   CTUI_WM_KWIN_IFACE, KWIN_VTABLE, k);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:KWIN] - can't export %s: %s\n",
              CTUI_WM_KWIN_PATH, strerror(-r));
    return -1;
  }
  k->bus = sd_bus_ref(bus);
  /* a previous supervisor's script (a crash skips the unload) calls back
   * to a name that's gone: replace it. The async chain continues in
   * unload_reply() -> load_reply() -> run_reply(). The calls hold no slot:
   * k lives in the supervisor for good, and a reply after a free finds it
   * zeroed and bails. */
  r = sd_bus_call_method_async(bus, NULL, "org.kde.KWin", "/Scripting",
                               "org.kde.kwin.Scripting", "unloadScript",
                               unload_reply, k, "s", CTUI_WM_KWIN_PLUGIN);
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:KWIN] - can't reach KWin: %s\n",
              strerror(-r));
  }
  ctui_logf(E_INF, "[CTUI_WM:KWIN] - bridge at %s%s @ tick %d\n", unique,
            CTUI_WM_KWIN_PATH, ctui_tick_advance());
  return 0;
}

void ctui_wm_kwin_free(CTUI_WM_KWIN *k) {
  if (k->bus) {
    answer_poll(k, "");
    if (k->loaded) {
      /* synchronous, briefly: the supervisor may be about to exit, and a
       * script left behind would keep calling a dead name */
      sd_bus_message *call = NULL, *reply = NULL;
      if (sd_bus_message_new_method_call(k->bus, &call, "org.kde.KWin",
                                         "/Scripting",
                                         "org.kde.kwin.Scripting",
                                         "unloadScript") >= 0 &&
          sd_bus_message_append(call, "s", CTUI_WM_KWIN_PLUGIN) >= 0) {
        sd_bus_call(k->bus, call, 1000000, NULL, &reply);
      }
      sd_bus_message_unref(call);
      sd_bus_message_unref(reply);
    }
    sd_bus_slot_unref(k->slot);
    sd_bus_unref(k->bus);
  }
  clear(k);
  free(k->windows);
  free(k->desktop);
  for (int i = 0; i < k->queued; i++) {
    free(k->queue[i]);
  }
  *k = (CTUI_WM_KWIN){0};
}
