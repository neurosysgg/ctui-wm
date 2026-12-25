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

static void req_free(CTUI_WM_CHOOSER_REQ *req) {
  free(req->app_id);
  free(req->title);
  free(req->accept);
  free(req->name);
  free(req->folder);
  free(req->file);

  for (int i = 0; i < req->nfiles; i++) {
    free(req->files[i]);
  }

  free(req->files);
  for (int i = 0; i < req->nfilters; i++) {
    free(req->filters[i]);
  }

  sd_bus_slot_unref(req->request);
  sd_bus_message_unref(req->call);
  free(req);
}

/* out of the list and freed */
static void req_drop(CTUI_WM_CHOOSER *ch, CTUI_WM_CHOOSER_REQ *req) {
  for (int i = 0; i < ch->count; i++) {
    if (ch->reqs[i] == req) {
      memmove(&ch->reqs[i], &ch->reqs[i + 1],
              sizeof *ch->reqs * (size_t)(ch->count - i - 1));
      ch->count--;
      break;
    }
  }

  req_free(req);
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
  CTUI_WM_CHOOSER_REQ *req = ctui_wm_chooser_find(ch, id);
  if (!req) {
    return;
  }

  sd_bus_message *reply = NULL;
  if (sd_bus_message_new_method_return(req->call, &reply) >= 0 &&
      sd_bus_message_append(reply, "ua{sv}", (unsigned)response, 0) >= 0) {
    sd_bus_send(NULL, reply, NULL);
  }

  sd_bus_message_unref(reply);
  ctui_logf(E_INF, "[CTUI_WM:FILES] - chooser %u (%s for %s): %s @ tick %d\n",
            id, KIND_NAMES[req->kind], req->app_id,
            response == CTUI_WM_CHOOSER_CANCELLED ? "cancelled" : "ended",
            ctui_tick_advance());
  req_drop(ch, req);
}

void ctui_wm_chooser_answer(CTUI_WM_CHOOSER *ch, unsigned id,
                            const char *const *paths, int total) {
  CTUI_WM_CHOOSER_REQ *req = ctui_wm_chooser_find(ch, id);
  if (!req) {
    return;
  }

  if (total < 1) {
    ctui_wm_chooser_cancel(ch, id, CTUI_WM_CHOOSER_CANCELLED);
    return;
  }

  sd_bus_message *reply = NULL;
  int ok = sd_bus_message_new_method_return(req->call, &reply) >= 0 &&
           sd_bus_message_append(reply, "u", 0u) >= 0 &&
           sd_bus_message_open_container(reply, 'a', "{sv}") >= 0 &&
           sd_bus_message_open_container(reply, 'e', "sv") >= 0 &&
           sd_bus_message_append(reply, "s", "uris") >= 0 &&
           sd_bus_message_open_container(reply, 'v', "as") >= 0 &&
           sd_bus_message_open_container(reply, 'a', "s") >= 0;
  /* SaveFiles: one folder, the files named in it */
  int count = req->kind == CTUI_WM_CHOOSER_SAVE_FILES ? req->nfiles : total;

  for (int i = 0; ok && i < count; i++) {
    char joined[8192];
    const char *path = joined;

    if (req->kind == CTUI_WM_CHOOSER_SAVE_FILES) {
      /* paths has the one folder: paths[i] past it isn't there */
      snprintf(joined, sizeof joined, "%s%s%s", paths[0],
               strcmp(paths[0], "/") ? "/" : "", req->files[i]);
    }

    else {
      path = paths[i];
    }

    char *uri = ctui_wm_uri_from_path(path);
    ok = sd_bus_message_append(reply, "s", uri) >= 0;
    free(uri);
  }

  ok = ok && sd_bus_message_close_container(reply) >= 0 &&
       sd_bus_message_close_container(reply) >= 0 &&
       sd_bus_message_close_container(reply) >= 0;
  if (ok && req->kind == CTUI_WM_CHOOSER_OPEN) {
    ok = sd_bus_message_append(reply, "{sv}", "writable", "b", 1) >= 0;
  }

  ok = ok && sd_bus_message_close_container(reply) >= 0;
  if (ok) {
    sd_bus_send(NULL, reply, NULL);
  }

  sd_bus_message_unref(reply);
  ctui_logf(ok ? E_INF : E_WRN,
            "[CTUI_WM:FILES] - chooser %u (%s for %s): %d picked%s @ tick "
            "%d\n",
            id, KIND_NAMES[req->kind], req->app_id, count,
            ok ? "" : ", no reply", ctui_tick_advance());

  if (!ok) {
    sd_bus_reply_method_errorf(req->call, SD_BUS_ERROR_FAILED,
                               "can't build the reply");
  }

  req_drop(ch, req);
}

/* --- the request's options --- */

/* at a variant: its contents' signature, or "" */
static const char *variant_sig(sd_bus_message *msg) {
  char type;
  const char *contents = NULL;

  if (sd_bus_message_peek_type(msg, &type, &contents) <= 0 || type != 'v') {
    return "";
  }

  return contents ? contents : "";
}

/* a variant holding "ay" (a NUL-terminated path) */
static char *read_bytes(sd_bus_message *msg) {
  if (sd_bus_message_enter_container(msg, 'v', "ay") < 0) {
    return NULL;
  }

  const void *ptr = NULL;
  size_t len = 0;
  char *out = NULL;

  if (sd_bus_message_read_array(msg, 'y', &ptr, &len) >= 0 && len) {
    out = strndup(ptr, len);
  }

  sd_bus_message_exit_container(msg);
  return out;
}

/* "(sa(us))" -> "NAME\tglob:PAT\tmime:TYPE..." (the struct entered) */
static char *read_filter_body(sd_bus_message *msg) {
  const char *name;
  if (sd_bus_message_read(msg, "s", &name) < 0 ||
      sd_bus_message_enter_container(msg, 'a', "(us)") < 0) {
    return NULL;
  }

  size_t cap = strlen(name) + 64;
  size_t len;
  char *out = malloc(cap);

  len = (size_t)snprintf(out, cap, "%s", name);
  for (char *text = out; *text; text++) {
    if (*text == '\t') {
      *text = ' '; /* the separator */
    }
  }

  unsigned type;
  const char *pat;

  while (sd_bus_message_read(msg, "(us)", &type, &pat) > 0) {
    size_t need = len + strlen(pat) + 8;
    if (need > cap) {
      cap = need * 2;
      out = realloc(out, cap);
    }

    len += (size_t)snprintf(out + len, cap - len, "\t%s:%s",
                            type == 1 ? "mime" : "glob", pat);
    /* a tab inside a pattern would split it: blanked */
    for (char *title = out + len - strlen(pat); *title; title++) {
      if (*title == '\t') {
        *title = ' ';
      }
    }
  }

  sd_bus_message_exit_container(msg);
  return out;
}

static int read_options(sd_bus_message *msg, CTUI_WM_CHOOSER_REQ *req,
                        char **current_filter) {
  int rc = sd_bus_message_enter_container(msg, 'a', "{sv}");
  if (rc < 0) {
    return rc;
  }

  while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key;
    if ((rc = sd_bus_message_read(msg, "s", &key)) < 0) {
      return rc;
    }

    const char *sig = variant_sig(msg);
    int handled = 1;

    if (!strcmp(sig, "b") &&
        (!strcmp(key, "multiple") || !strcmp(key, "directory") ||
         !strcmp(key, "modal"))) {
      int bool_value = 0;
      sd_bus_message_read(msg, "v", "b", &bool_value);

      if (!strcmp(key, "multiple")) {
        req->multiple = bool_value;
      }

      else if (!strcmp(key, "directory")) {
        req->directory = bool_value;
      }
    }

    else if (!strcmp(sig, "s") &&
             (!strcmp(key, "accept_label") || !strcmp(key, "current_name"))) {
      const char *text = "";
      sd_bus_message_read(msg, "v", "s", &text);
      char **to = !strcmp(key, "accept_label") ? &req->accept : &req->name;

      free(*to);
      *to = strdup(text);
    }

    else if (!strcmp(sig, "ay") &&
             (!strcmp(key, "current_folder") || !strcmp(key, "current_file"))) {
      char **to = !strcmp(key, "current_folder") ? &req->folder : &req->file;
      free(*to);
      *to = read_bytes(msg);
    }

    else if (!strcmp(sig, "aay") && !strcmp(key, "files")) {
      sd_bus_message_enter_container(msg, 'v', "aay");
      sd_bus_message_enter_container(msg, 'a', "ay");
      const void *ptr;
      size_t len;

      while (sd_bus_message_read_array(msg, 'y', &ptr, &len) > 0) {
        req->files =
            realloc(req->files, sizeof *req->files * (size_t)(req->nfiles + 1));
        char *name = strndup(ptr, len);
        char *slash = strrchr(name, '/'); /* names only, into the folder */

        if (slash) {
          memmove(name, slash + 1, strlen(slash + 1) + 1);
        }

        req->files[req->nfiles++] = name;
      }

      sd_bus_message_exit_container(msg);
      sd_bus_message_exit_container(msg);
    }

    else if (!strcmp(sig, "a(sa(us))") && !strcmp(key, "filters")) {
      sd_bus_message_enter_container(msg, 'v', sig);
      sd_bus_message_enter_container(msg, 'a', "(sa(us))");

      while (sd_bus_message_enter_container(msg, 'r', "sa(us)") > 0) {
        char *filter_body = read_filter_body(msg);
        if (filter_body && req->nfilters < CTUI_WM_CHOOSER_FILTERS) {
          req->filters[req->nfilters++] = filter_body;
        }

        else {
          free(filter_body);
        }

        sd_bus_message_exit_container(msg);
      }

      sd_bus_message_exit_container(msg);
      sd_bus_message_exit_container(msg);
    }

    else if (!strcmp(sig, "(sa(us))") && !strcmp(key, "current_filter")) {
      sd_bus_message_enter_container(msg, 'v', sig);
      sd_bus_message_enter_container(msg, 'r', "sa(us)");
      free(*current_filter);
      *current_filter = read_filter_body(msg);
      sd_bus_message_exit_container(msg);
      sd_bus_message_exit_container(msg);
    }

    else {
      handled = 0; /* choices, and whatever comes later */
    }

    if (!handled && (rc = sd_bus_message_skip(msg, "v")) < 0) {
      return rc;
    }

    if ((rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }
  }

  if (rc < 0) {
    return rc;
  }

  return sd_bus_message_exit_container(msg);
}

/* --- the calls --- */

/* the Request's slot can't go from inside its own call: the request
 * ends at the next ctui_wm_chooser_reap() */
static int method_close(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CTUI_WM_CHOOSER_REQ *req = userdata;

  if (!req->closed && req->ch->close) {
    req->ch->close(req->ch, req, req->ch->userdata);
  }

  req->closed = 1;
  return sd_bus_reply_method_return(msg, "");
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

static int request(sd_bus_message *msg, CTUI_WM_CHOOSER *ch, int kind) {
  const char *handle;
  const char *app_id;
  const char *parent;
  const char *title;
  int rc = sd_bus_message_read(msg, "osss", &handle, &app_id, &parent, &title);

  if (rc < 0) {
    return rc;
  }

  CTUI_WM_CHOOSER_REQ *req = calloc(1, sizeof *req);
  req->ch = ch;
  req->kind = kind;
  req->current_filter = -1;
  req->app_id = strdup(app_id);
  req->title = strdup(title);
  char *current = NULL;

  rc = read_options(msg, req, &current);
  if (rc < 0) {
    free(current);
    req_free(req);
    return rc;
  }

  /* the current filter by its name (the part before the first tab) */
  for (int i = 0; current && i < req->nfilters; i++) {
    size_t len = strcspn(current, "\t");
    if (!strncmp(req->filters[i], current, len) &&
        (req->filters[i][len] == '\t' || !req->filters[i][len])) {
      req->current_filter = i;
    }
  }

  free(current);
  req->id = ++ch->next_id;
  req->call = sd_bus_message_ref(msg);
  sd_bus_add_object_vtable(sd_bus_message_get_bus(msg), &req->request, handle,
                           REQUEST_IFACE, REQUEST_VTABLE, req);
  ch->reqs = realloc(ch->reqs, sizeof *ch->reqs * (size_t)(ch->count + 1));
  ch->reqs[ch->count++] = req;
  ctui_logf(E_INF,
            "[CTUI_WM:FILES] - chooser %u: %s for %s (\"%s\"%s%s, %d "
            "filter%s, in %s) @ tick %d\n",
            req->id, KIND_NAMES[kind], app_id, title,
            req->multiple ? ", multiple" : "",
            req->directory ? ", a folder" : "", req->nfilters,
            req->nfilters == 1 ? "" : "s", req->folder ? req->folder : "-",
            ctui_tick_advance());

  if (!ch->start || ch->start(ch, req, ch->userdata) != 0) {
    ctui_wm_chooser_cancel(ch, req->id, CTUI_WM_CHOOSER_ENDED);
  }

  return 1; /* answered later */
}

static int method_open(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  return request(msg, userdata, CTUI_WM_CHOOSER_OPEN);
}

static int method_save(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  return request(msg, userdata, CTUI_WM_CHOOSER_SAVE);
}

static int method_save_files(sd_bus_message *msg, void *userdata,
                             sd_bus_error *err) {
  (void)err;
  return request(msg, userdata, CTUI_WM_CHOOSER_SAVE_FILES);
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

static int name_acquired(sd_bus_message *msg, void *userdata,
                         sd_bus_error *ret) {
  (void)userdata;
  (void)ret;
  const sd_bus_error *err = sd_bus_message_get_error(msg);

  if (err) {
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - can't own %s: %s\n",
              CTUI_WM_CHOOSER_NAME, err->message);
  }

  else {
    ctui_logf(E_INF, "[CTUI_WM:FILES] - %s owned @ tick %d\n",
              CTUI_WM_CHOOSER_NAME, ctui_tick_advance());
  }

  return 0;
}

int ctui_wm_chooser_bus(CTUI_WM_CHOOSER *ch, sd_bus *bus) {
  int rc = sd_bus_add_object_vtable(bus, &ch->slot, CTUI_WM_CHOOSER_PATH,
                                    CHOOSER_IFACE, CHOOSER_VTABLE, ch);
  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FILES] - can't export the chooser: %s\n",
              strerror(-rc));
    return -1;
  }

  ch->bus = bus;
  rc = sd_bus_request_name_async(bus, NULL, CTUI_WM_CHOOSER_NAME, 0,
                                 name_acquired, ch);

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FILES] - can't request %s: %s\n",
              CTUI_WM_CHOOSER_NAME, strerror(-rc));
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
