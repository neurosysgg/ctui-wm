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
  const char *cur;
  if (uri[0] == '/') {
    return strdup(uri);
  }

  if (!strncmp(uri, "file:///", 8)) {
    cur = uri + 7;
  }

  else if (!strncmp(uri, "file://localhost/", 17)) {
    cur = uri + 16;
  }

  else {
    return NULL;
  }

  size_t len = strlen(cur);
  char *out = malloc(len + 1);
  size_t off = 0;

  for (size_t i = 0; i < len; i++) {
    int hi;
    int lo;

    if (cur[i] == '%' && i + 2 < len && (hi = unhex(cur[i + 1])) >= 0 &&
        (lo = unhex(cur[i + 2])) >= 0) {
      if (!hi && !lo) {
        free(out);
        return NULL; /* "%00" */
      }

      out[off++] = (char)(hi << 4 | lo);
      i += 2;
    }

    else if (cur[i] == '?' || cur[i] == '#') {
      break; /* a query or a fragment isn't the path */
    }

    else {
      out[off++] = cur[i];
    }
  }

  out[off] = '\0';
  return out;
}

char *ctui_wm_uri_from_path(const char *path) {
  static const char hex[] = "0123456789ABCDEF";
  char *out = malloc(strlen(path) * 3 + 8);
  size_t off = 0;

  memcpy(out, "file://", 7);
  off = 7;

  for (const unsigned char *bytes = (const unsigned char *)path; *bytes;
       bytes++) {
    if ((*bytes >= 'a' && *bytes <= 'z') || (*bytes >= 'A' && *bytes <= 'Z') ||
        (*bytes >= '0' && *bytes <= '9') ||
        strchr("/-._~!$&'()*+,;=:@", *bytes)) {
      out[off++] = (char)*bytes;
    }

    else {
      out[off++] = '%';
      out[off++] = hex[*bytes >> 4];
      out[off++] = hex[*bytes & 15];
    }
  }

  out[off] = '\0';
  return out;
}

/* each URI of the call's "as" through show() */
static int show_all(sd_bus_message *msg, CTUI_WM_FILEMANAGER *filemanager,
                    int select, const char *method) {
  int rc = sd_bus_message_enter_container(msg, 'a', "s");
  if (rc < 0) {
    return rc;
  }

  const char *uri;
  int shown = 0;

  while ((rc = sd_bus_message_read(msg, "s", &uri)) > 0) {
    char *path = ctui_wm_uri_path(uri);
    if (!path) {
      ctui_logf(E_WRN, "[CTUI_WM:FILES] - %s: not a local file: %s\n", method,
                uri);
    }

    else if (shown++ < CTUI_WM_FILEMANAGER_MAX && filemanager->show) {
      ctui_logf(E_INF, "[CTUI_WM:FILES] - %s %s @ tick %d\n", method, path,
                ctui_tick_advance());
      filemanager->show(filemanager, path, select, filemanager->userdata);
    }

    free(path);
  }

  if (rc < 0) {
    return rc;
  }

  sd_bus_message_exit_container(msg);
  return sd_bus_reply_method_return(msg, "");
}

static int method_show_folders(sd_bus_message *msg, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  return show_all(msg, userdata, 0, "ShowFolders");
}

static int method_show_items(sd_bus_message *msg, void *userdata,
                             sd_bus_error *err) {
  (void)err;
  return show_all(msg, userdata, 1, "ShowItems");
}

/* no properties dialog: the item, selected, where its details show */
static int method_show_properties(sd_bus_message *msg, void *userdata,
                                  sd_bus_error *err) {
  (void)err;
  return show_all(msg, userdata, 1, "ShowItemProperties");
}

static const sd_bus_vtable FM_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("ShowFolders",
                  "as"
                  "s",
                  "", method_show_folders, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ShowItems",
                  "as"
                  "s",
                  "", method_show_items, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ShowItemProperties",
                  "as"
                  "s",
                  "", method_show_properties, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};

static int name_acquired(sd_bus_message *msg, void *userdata,
                         sd_bus_error *ret) {
  (void)userdata;
  (void)ret;
  const sd_bus_error *err = sd_bus_message_get_error(msg);

  if (err) {
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - can't own %s: %s\n",
              CTUI_WM_FILEMANAGER_NAME, err->message);
    return 0;
  }

  unsigned result = 0;
  sd_bus_message_read(msg, "u", &result);
  ctui_logf(E_INF, "[CTUI_WM:FILES] - %s: %s @ tick %d\n",
            CTUI_WM_FILEMANAGER_NAME,
            result == 1 ? "owned" : "queued (another file manager has it)",
            ctui_tick_advance());

  return 0;
}

int ctui_wm_filemanager_bus(CTUI_WM_FILEMANAGER *filemanager, sd_bus *bus) {
  int rc = sd_bus_add_object_vtable(bus, &filemanager->slot,
                                    CTUI_WM_FILEMANAGER_PATH, FM_IFACE,
                                    FM_VTABLE, filemanager);
  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FILES] - can't export %s: %s\n",
              CTUI_WM_FILEMANAGER_PATH, strerror(-rc));
    return -1;
  }

  filemanager->bus = bus;
  /* queued: a running nautilus keeps it until it quits */
  rc = sd_bus_request_name_async(bus, NULL, CTUI_WM_FILEMANAGER_NAME,
                                 SD_BUS_NAME_QUEUE |
                                     SD_BUS_NAME_ALLOW_REPLACEMENT,
                                 name_acquired, filemanager);

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FILES] - can't request %s: %s\n",
              CTUI_WM_FILEMANAGER_NAME, strerror(-rc));
    return -1;
  }

  return 0;
}

void ctui_wm_filemanager_free(CTUI_WM_FILEMANAGER *filemanager) {
  if (filemanager->bus) {
    sd_bus_release_name(filemanager->bus, CTUI_WM_FILEMANAGER_NAME);
  }

  sd_bus_slot_unref(filemanager->slot);
  filemanager->bus = NULL;
  filemanager->slot = NULL;
}
