/* strdup/strndup are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/chooser.h"

#include "services/filemanager.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHOOSER_IFACE "org.freedesktop.impl.portal.FileChooser"
#define REQUEST_IFACE "org.freedesktop.impl.portal.Request"

static const char *KIND_NAMES[] = {"OpenFile", "SaveFile", "SaveFiles"};

static void req_free(CTUI_WM_CHOOSER_REQ *q) {
  free(q->app_id);
  free(q->title);
  free(q->accept);
  free(q->name);
  free(q->folder);
  free(q->file);
  for (int i = 0; i < q->nfiles; i++) {
    free(q->files[i]);
  }
  free(q->files);
  for (int i = 0; i < q->nfilters; i++) {
    free(q->filters[i]);
  }
  sd_bus_slot_unref(q->request);
  sd_bus_message_unref(q->call);
  free(q);
}

/* out of the list and freed */
static void req_drop(CTUI_WM_CHOOSER *ch, CTUI_WM_CHOOSER_REQ *q) {
  for (int i = 0; i < ch->count; i++) {
    if (ch->reqs[i] == q) {
      memmove(&ch->reqs[i], &ch->reqs[i + 1],
              sizeof *ch->reqs * (size_t)(ch->count - i - 1));
      ch->count--;
      break;
    }
  }
  req_free(q);
}

CTUI_WM_CHOOSER_REQ *ctui_wm_chooser_find(CTUI_WM_CHOOSER *ch, unsigned id) {
  for (int i = 0; i < ch->count; i++) {
    if (ch->reqs[i]->id == id) {
      return ch->reqs[i];
    }
  }
  return NULL;
}

/* --- answering --- */

void ctui_wm_chooser_cancel(CTUI_WM_CHOOSER *ch, unsigned id, int response) {
  CTUI_WM_CHOOSER_REQ *q = ctui_wm_chooser_find(ch, id);
  if (!q) {
    return;
  }
  sd_bus_message *r = NULL;
  if (sd_bus_message_new_method_return(q->call, &r) >= 0 &&
      sd_bus_message_append(r, "ua{sv}", (unsigned)response, 0) >= 0) {
    sd_bus_send(NULL, r, NULL);
  }
  sd_bus_message_unref(r);
  ctui_logf(E_INF, "[CTUI_WM:FILES] - chooser %u (%s for %s): %s @ tick %d\n",
            id, KIND_NAMES[q->kind], q->app_id,
            response == CTUI_WM_CHOOSER_CANCELLED ? "cancelled" : "ended",
            ctui_tick_advance());
  req_drop(ch, q);
}

void ctui_wm_chooser_answer(CTUI_WM_CHOOSER *ch, unsigned id,
                            const char *const *paths, int n) {
  CTUI_WM_CHOOSER_REQ *q = ctui_wm_chooser_find(ch, id);
  if (!q) {
    return;
  }
  if (n < 1) {
    ctui_wm_chooser_cancel(ch, id, CTUI_WM_CHOOSER_CANCELLED);
    return;
  }
  sd_bus_message *r = NULL;
  int ok = sd_bus_message_new_method_return(q->call, &r) >= 0 &&
           sd_bus_message_append(r, "u", 0u) >= 0 &&
           sd_bus_message_open_container(r, 'a', "{sv}") >= 0 &&
           sd_bus_message_open_container(r, 'e', "sv") >= 0 &&
           sd_bus_message_append(r, "s", "uris") >= 0 &&
           sd_bus_message_open_container(r, 'v', "as") >= 0 &&
           sd_bus_message_open_container(r, 'a', "s") >= 0;
  /* SaveFiles: one folder, the files named in it */
  int count = q->kind == CTUI_WM_CHOOSER_SAVE_FILES ? q->nfiles : n;
  for (int i = 0; ok && i < count; i++) {
    char joined[8192];
    const char *path = paths[i];
    if (q->kind == CTUI_WM_CHOOSER_SAVE_FILES) {
      snprintf(joined, sizeof joined, "%s%s%s", paths[0],
               strcmp(paths[0], "/") ? "/" : "", q->files[i]);
      path = joined;
    }
    char *uri = ctui_wm_uri_from_path(path);
    ok = sd_bus_message_append(r, "s", uri) >= 0;
    free(uri);
  }
  ok = ok && sd_bus_message_close_container(r) >= 0 &&
       sd_bus_message_close_container(r) >= 0 &&
       sd_bus_message_close_container(r) >= 0;
  if (ok && q->kind == CTUI_WM_CHOOSER_OPEN) {
    ok = sd_bus_message_append(r, "{sv}", "writable", "b", 1) >= 0;
  }
  ok = ok && sd_bus_message_close_container(r) >= 0;
  if (ok) {
    sd_bus_send(NULL, r, NULL);
  }
  sd_bus_message_unref(r);
  ctui_logf(ok ? E_INF : E_WRN,
            "[CTUI_WM:FILES] - chooser %u (%s for %s): %d picked%s @ tick "
            "%d\n",
            id, KIND_NAMES[q->kind], q->app_id, count, ok ? "" : ", no reply",
            ctui_tick_advance());
  if (!ok) {
    sd_bus_reply_method_errorf(q->call, SD_BUS_ERROR_FAILED,
                               "can't build the reply");
  }
  req_drop(ch, q);
}

/* --- the request's options --- */

/* at a variant: its contents' signature, or "" */
static const char *variant_sig(sd_bus_message *m) {
  char type;
  const char *contents = NULL;
  if (sd_bus_message_peek_type(m, &type, &contents) <= 0 || type != 'v') {
    return "";
  }
  return contents ? contents : "";
}

/* a variant holding "ay" (a NUL-terminated path) */
static char *read_bytes(sd_bus_message *m) {
  if (sd_bus_message_enter_container(m, 'v', "ay") < 0) {
    return NULL;
  }
  const void *p = NULL;
  size_t n = 0;
  char *out = NULL;
  if (sd_bus_message_read_array(m, 'y', &p, &n) >= 0 && n) {
    out = strndup(p, n);
  }
  sd_bus_message_exit_container(m);
  return out;
}

/* "(sa(us))" -> "NAME\tglob:PAT\tmime:TYPE..." (the struct entered) */
static char *read_filter_body(sd_bus_message *m) {
  const char *name;
  if (sd_bus_message_read(m, "s", &name) < 0 ||
      sd_bus_message_enter_container(m, 'a', "(us)") < 0) {
    return NULL;
  }
  size_t cap = strlen(name) + 64, len;
  char *out = malloc(cap);
  len = (size_t)snprintf(out, cap, "%s", name);
  for (char *t = out; *t; t++) {
    if (*t == '\t') {
      *t = ' '; /* the separator */
    }
  }
  unsigned type;
  const char *pat;
  while (sd_bus_message_read(m, "(us)", &type, &pat) > 0) {
    size_t need = len + strlen(pat) + 8;
    if (need > cap) {
      cap = need * 2;
      out = realloc(out, cap);
    }
    len += (size_t)snprintf(out + len, cap - len, "\t%s:%s",
                            type == 1 ? "mime" : "glob", pat);
    /* a tab inside a pattern would split it: blanked */
    for (char *t = out + len - strlen(pat); *t; t++) {
      if (*t == '\t') {
        *t = ' ';
      }
    }
  }
  sd_bus_message_exit_container(m);
  return out;
}

static int read_options(sd_bus_message *m, CTUI_WM_CHOOSER_REQ *q,
                        char **current_filter) {
  int r = sd_bus_message_enter_container(m, 'a', "{sv}");
  if (r < 0) {
    return r;
  }
  while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
    const char *key;
    if ((r = sd_bus_message_read(m, "s", &key)) < 0) {
      return r;
    }
    const char *sig = variant_sig(m);
    int handled = 1;
    if (!strcmp(sig, "b") && (!strcmp(key, "multiple") ||
                              !strcmp(key, "directory") ||
                              !strcmp(key, "modal"))) {
      int b = 0;
      sd_bus_message_read(m, "v", "b", &b);
      if (!strcmp(key, "multiple")) {
        q->multiple = b;
      } else if (!strcmp(key, "directory")) {
        q->directory = b;
      }
    } else if (!strcmp(sig, "s") && (!strcmp(key, "accept_label") ||
                                     !strcmp(key, "current_name"))) {
      const char *s = "";
      sd_bus_message_read(m, "v", "s", &s);
      char **to = !strcmp(key, "accept_label") ? &q->accept : &q->name;
      free(*to);
      *to = strdup(s);
    } else if (!strcmp(sig, "ay") && (!strcmp(key, "current_folder") ||
                                      !strcmp(key, "current_file"))) {
      char **to = !strcmp(key, "current_folder") ? &q->folder : &q->file;
      free(*to);
      *to = read_bytes(m);
    } else if (!strcmp(sig, "aay") && !strcmp(key, "files")) {
      sd_bus_message_enter_container(m, 'v', "aay");
      sd_bus_message_enter_container(m, 'a', "ay");
      const void *p;
      size_t n;
      while (sd_bus_message_read_array(m, 'y', &p, &n) > 0) {
        q->files = realloc(q->files, sizeof *q->files * (size_t)(q->nfiles + 1));
        char *name = strndup(p, n);
        char *slash = strrchr(name, '/'); /* names only, into the folder */
        if (slash) {
          memmove(name, slash + 1, strlen(slash + 1) + 1);
        }
        q->files[q->nfiles++] = name;
      }
      sd_bus_message_exit_container(m);
      sd_bus_message_exit_container(m);
    } else if (!strcmp(sig, "a(sa(us))") && !strcmp(key, "filters")) {
      sd_bus_message_enter_container(m, 'v', sig);
      sd_bus_message_enter_container(m, 'a', "(sa(us))");
      while (sd_bus_message_enter_container(m, 'r', "sa(us)") > 0) {
        char *f = read_filter_body(m);
        if (f && q->nfilters < CTUI_WM_CHOOSER_FILTERS) {
          q->filters[q->nfilters++] = f;
        } else {
          free(f);
        }
        sd_bus_message_exit_container(m);
      }
      sd_bus_message_exit_container(m);
      sd_bus_message_exit_container(m);
    } else if (!strcmp(sig, "(sa(us))") && !strcmp(key, "current_filter")) {
      sd_bus_message_enter_container(m, 'v', sig);
      sd_bus_message_enter_container(m, 'r', "sa(us)");
      free(*current_filter);
      *current_filter = read_filter_body(m);
      sd_bus_message_exit_container(m);
      sd_bus_message_exit_container(m);
    } else {
      handled = 0; /* choices, and whatever comes later */
    }
    if (!handled && (r = sd_bus_message_skip(m, "v")) < 0) {
      return r;
    }
    if ((r = sd_bus_message_exit_container(m)) < 0) {
      return r;
    }
  }
  if (r < 0) {
    return r;
  }
  return sd_bus_message_exit_container(m);
}

/* --- the calls --- */

/* the Request's slot can't go from inside its own call: the request
 * ends at the next ctui_wm_chooser_reap() */
static int method_close(sd_bus_message *m, void *userdata, sd_bus_error *e) {
  (void)e;
  CTUI_WM_CHOOSER_REQ *q = userdata;
  if (!q->closed && q->ch->close) {
    q->ch->close(q->ch, q, q->ch->userdata);
  }
  q->closed = 1;
  return sd_bus_reply_method_return(m, "");
}

void ctui_wm_chooser_reap(CTUI_WM_CHOOSER *ch) {
  for (int i = 0; i < ch->count; i++) {
    if (ch->reqs[i]->closed) {
      ctui_wm_chooser_cancel(ch, ch->reqs[i]->id, CTUI_WM_CHOOSER_ENDED);
      i = -1; /* the list changed */
    }
  }
}

static const sd_bus_vtable REQUEST_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Close", "", "", method_close, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};

static int request(sd_bus_message *m, CTUI_WM_CHOOSER *ch, int kind) {
  const char *handle, *app_id, *parent, *title;
  int r = sd_bus_message_read(m, "osss", &handle, &app_id, &parent, &title);
  if (r < 0) {
    return r;
  }
  CTUI_WM_CHOOSER_REQ *q = calloc(1, sizeof *q);
  q->ch = ch;
  q->kind = kind;
  q->current_filter = -1;
  q->app_id = strdup(app_id);
  q->title = strdup(title);
  char *current = NULL;
  r = read_options(m, q, &current);
  if (r < 0) {
    free(current);
    req_free(q);
    return r;
  }
  /* the current filter by its name (the part before the first tab) */
  for (int i = 0; current && i < q->nfilters; i++) {
    size_t n = strcspn(current, "\t");
    if (!strncmp(q->filters[i], current, n) &&
        (q->filters[i][n] == '\t' || !q->filters[i][n])) {
      q->current_filter = i;
    }
  }
  free(current);
  q->id = ++ch->next_id;
  q->call = sd_bus_message_ref(m);
  sd_bus_add_object_vtable(sd_bus_message_get_bus(m), &q->request, handle,
                           REQUEST_IFACE, REQUEST_VTABLE, q);
  ch->reqs = realloc(ch->reqs, sizeof *ch->reqs * (size_t)(ch->count + 1));
  ch->reqs[ch->count++] = q;
  ctui_logf(E_INF,
            "[CTUI_WM:FILES] - chooser %u: %s for %s (\"%s\"%s%s, %d "
            "filter%s, in %s) @ tick %d\n",
            q->id, KIND_NAMES[kind], app_id, title,
            q->multiple ? ", multiple" : "",
            q->directory ? ", a folder" : "", q->nfilters,
            q->nfilters == 1 ? "" : "s", q->folder ? q->folder : "-",
            ctui_tick_advance());
  if (!ch->start || ch->start(ch, q, ch->userdata) != 0) {
    ctui_wm_chooser_cancel(ch, q->id, CTUI_WM_CHOOSER_ENDED);
  }
  return 1; /* answered later */
}

static int method_open(sd_bus_message *m, void *userdata, sd_bus_error *e) {
  (void)e;
  return request(m, userdata, CTUI_WM_CHOOSER_OPEN);
}

static int method_save(sd_bus_message *m, void *userdata, sd_bus_error *e) {
  (void)e;
  return request(m, userdata, CTUI_WM_CHOOSER_SAVE);
}

static int method_save_files(sd_bus_message *m, void *userdata,
                             sd_bus_error *e) {
  (void)e;
  return request(m, userdata, CTUI_WM_CHOOSER_SAVE_FILES);
}

static const sd_bus_vtable CHOOSER_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("OpenFile", "osssa{sv}", "ua{sv}", method_open,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SaveFile", "osssa{sv}", "ua{sv}", method_save,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SaveFiles", "osssa{sv}", "ua{sv}", method_save_files,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};

static int name_acquired(sd_bus_message *m, void *userdata,
                         sd_bus_error *ret) {
  (void)userdata;
  (void)ret;
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - can't own %s: %s\n",
              CTUI_WM_CHOOSER_NAME, e->message);
  } else {
    ctui_logf(E_INF, "[CTUI_WM:FILES] - %s owned @ tick %d\n",
              CTUI_WM_CHOOSER_NAME, ctui_tick_advance());
  }
  return 0;
}

int ctui_wm_chooser_bus(CTUI_WM_CHOOSER *ch, sd_bus *bus) {
  int r = sd_bus_add_object_vtable(bus, &ch->slot, CTUI_WM_CHOOSER_PATH,
                                   CHOOSER_IFACE, CHOOSER_VTABLE, ch);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FILES] - can't export the chooser: %s\n",
              strerror(-r));
    return -1;
  }
  ch->bus = bus;
  r = sd_bus_request_name_async(bus, NULL, CTUI_WM_CHOOSER_NAME, 0,
                                name_acquired, ch);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FILES] - can't request %s: %s\n",
              CTUI_WM_CHOOSER_NAME, strerror(-r));
    return -1;
  }
  return 0;
}

void ctui_wm_chooser_free(CTUI_WM_CHOOSER *ch) {
  while (ch->count > 0) {
    ctui_wm_chooser_cancel(ch, ch->reqs[0]->id, CTUI_WM_CHOOSER_ENDED);
  }
  free(ch->reqs);
  ch->reqs = NULL;
  if (ch->bus) {
    sd_bus_release_name(ch->bus, CTUI_WM_CHOOSER_NAME);
  }
  sd_bus_slot_unref(ch->slot);
  ch->slot = NULL;
  ch->bus = NULL;
}
