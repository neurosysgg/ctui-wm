/* strdup is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/filemanager.h"

#include "ctui.h"

#include <stdlib.h>
#include <string.h>

#define FM_IFACE "org.freedesktop.FileManager1"

static int unhex(int ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

char *ctui_wm_uri_path(const char *uri) {
  const char *p;
  if (uri[0] == '/') {
    return strdup(uri);
  }
  if (!strncmp(uri, "file:///", 8)) {
    p = uri + 7;
  } else if (!strncmp(uri, "file://localhost/", 17)) {
    p = uri + 16;
  } else {
    return NULL;
  }
  size_t n = strlen(p);
  char *out = malloc(n + 1);
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    int hi, lo;
    if (p[i] == '%' && i + 2 < n &&
        (hi = unhex(p[i + 1])) >= 0 && (lo = unhex(p[i + 2])) >= 0) {
      if (!hi && !lo) {
        free(out);
        return NULL; /* "%00" */
      }
      out[o++] = (char)(hi << 4 | lo);
      i += 2;
    } else if (p[i] == '?' || p[i] == '#') {
      break; /* a query or a fragment isn't the path */
    } else {
      out[o++] = p[i];
    }
  }
  out[o] = '\0';
  return out;
}

char *ctui_wm_uri_from_path(const char *path) {
  static const char hex[] = "0123456789ABCDEF";
  char *out = malloc(strlen(path) * 3 + 8);
  size_t o = 0;
  memcpy(out, "file://", 7);
  o = 7;
  for (const unsigned char *s = (const unsigned char *)path; *s; s++) {
    if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
        (*s >= '0' && *s <= '9') || strchr("/-._~!$&'()*+,;=:@", *s)) {
      out[o++] = (char)*s;
    } else {
      out[o++] = '%';
      out[o++] = hex[*s >> 4];
      out[o++] = hex[*s & 15];
    }
  }
  out[o] = '\0';
  return out;
}

/* each URI of the call's "as" through show() */
static int show_all(sd_bus_message *m, CTUI_WM_FILEMANAGER *fm, int select,
                    const char *method) {
  int r = sd_bus_message_enter_container(m, 'a', "s");
  if (r < 0) {
    return r;
  }
  const char *uri;
  int shown = 0;
  while ((r = sd_bus_message_read(m, "s", &uri)) > 0) {
    char *path = ctui_wm_uri_path(uri);
    if (!path) {
      ctui_logf(E_WRN, "[CTUI_WM:FILES] - %s: not a local file: %s\n",
                method, uri);
    } else if (shown++ < CTUI_WM_FILEMANAGER_MAX && fm->show) {
      ctui_logf(E_INF, "[CTUI_WM:FILES] - %s %s @ tick %d\n", method, path,
                ctui_tick_advance());
      fm->show(fm, path, select, fm->userdata);
    }
    free(path);
  }
  if (r < 0) {
    return r;
  }
  sd_bus_message_exit_container(m);
  return sd_bus_reply_method_return(m, "");
}

static int method_show_folders(sd_bus_message *m, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  return show_all(m, userdata, 0, "ShowFolders");
}

static int method_show_items(sd_bus_message *m, void *userdata,
                             sd_bus_error *err) {
  (void)err;
  return show_all(m, userdata, 1, "ShowItems");
}

/* no properties dialog: the item, selected, where its details show */
static int method_show_properties(sd_bus_message *m, void *userdata,
                                  sd_bus_error *err) {
  (void)err;
  return show_all(m, userdata, 1, "ShowItemProperties");
}

static const sd_bus_vtable FM_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("ShowFolders", "as" "s", "", method_show_folders,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ShowItems", "as" "s", "", method_show_items,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ShowItemProperties", "as" "s", "", method_show_properties,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};

static int name_acquired(sd_bus_message *m, void *userdata,
                         sd_bus_error *ret) {
  (void)userdata;
  (void)ret;
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - can't own %s: %s\n",
              CTUI_WM_FILEMANAGER_NAME, e->message);
    return 0;
  }
  unsigned result = 0;
  sd_bus_message_read(m, "u", &result);
  ctui_logf(E_INF, "[CTUI_WM:FILES] - %s: %s @ tick %d\n",
            CTUI_WM_FILEMANAGER_NAME,
            result == 1 ? "owned" : "queued (another file manager has it)",
            ctui_tick_advance());
  return 0;
}

int ctui_wm_filemanager_bus(CTUI_WM_FILEMANAGER *fm, sd_bus *bus) {
  int r = sd_bus_add_object_vtable(bus, &fm->slot, CTUI_WM_FILEMANAGER_PATH,
                                   FM_IFACE, FM_VTABLE, fm);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FILES] - can't export %s: %s\n",
              CTUI_WM_FILEMANAGER_PATH, strerror(-r));
    return -1;
  }
  fm->bus = bus;
  /* queued: a running nautilus keeps it until it quits */
  r = sd_bus_request_name_async(bus, NULL, CTUI_WM_FILEMANAGER_NAME,
                                SD_BUS_NAME_QUEUE |
                                    SD_BUS_NAME_ALLOW_REPLACEMENT,
                                name_acquired, fm);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FILES] - can't request %s: %s\n",
              CTUI_WM_FILEMANAGER_NAME, strerror(-r));
    return -1;
  }
  return 0;
}

void ctui_wm_filemanager_free(CTUI_WM_FILEMANAGER *fm) {
  if (fm->bus) {
    sd_bus_release_name(fm->bus, CTUI_WM_FILEMANAGER_NAME);
  }
  sd_bus_slot_unref(fm->slot);
  fm->bus = NULL;
  fm->slot = NULL;
}
