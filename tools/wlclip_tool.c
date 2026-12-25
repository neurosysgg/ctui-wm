/* A stand-in for wl-copy/wl-paste over ext-data-control-v1, to test the
 * clipboard history against a headless KWin without touching the real
 * clipboard (see HISTORY.md, "Phase 5 clipboard"). `make tools/wlclip_tool`.
 *
 *   wlclip_tool paste            prints the selection's text (or what it
 *                                offers, if it isn't text) and exits
 *   wlclip_tool copy TEXT [-m MIME]... [--hint]
 *                                owns the selection with TEXT (as UTF-8
 *                                text, or as each -m type) until someone
 *                                else takes it; --hint adds KDE's
 *                                password-manager hint
 *   wlclip_tool clear            empties the selection */
#define _GNU_SOURCE

#include "ext-data-control-v1-client-protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>

static struct wl_seat *seat;
static struct ext_data_control_manager_v1 *manager;
static const char *text;
static int done;

static void global(void *data, struct wl_registry *registry, uint32_t name,
                   const char *iface, uint32_t version) {
  (void)data;
  (void)version;

  if (!seat && strcmp(iface, wl_seat_interface.name) == 0) {
    seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
  }

  else if (strcmp(iface, ext_data_control_manager_v1_interface.name) == 0) {
    manager = wl_registry_bind(registry, name,
                               &ext_data_control_manager_v1_interface, 1);
  }
}
static void global_remove(void *ctx, struct wl_registry *registry,
                          uint32_t count) {
  (void)ctx;
  (void)registry;
  (void)count;
}
static const struct wl_registry_listener REG = {global, global_remove};

/* paste: the offer's types, then its text */
static char mimes[4096];
static void offer_mime(void *data, struct ext_data_control_offer_v1 *offer,
                       const char *mime) {
  (void)data;
  (void)offer;
  strncat(mimes, mime, sizeof mimes - strlen(mimes) - 2);
  strcat(mimes, " ");
}
static const struct ext_data_control_offer_v1_listener OFFER = {offer_mime};

static void dev_offer(void *data, struct ext_data_control_device_v1 *device,
                      struct ext_data_control_offer_v1 *offer) {
  (void)data;
  (void)device;
  mimes[0] = '\0';
  ext_data_control_offer_v1_add_listener(offer, &OFFER, NULL);
}
static void dev_selection(void *data, struct ext_data_control_device_v1 *device,
                          struct ext_data_control_offer_v1 *offer) {
  (void)device;
  struct wl_display *display = data;

  if (text || done) {
    return; /* copy/clear: not ours to print */
  }

  done = 1;
  if (!offer) {
    printf("(empty)\n");
    return;
  }

  if (!strstr(mimes, "text/plain;charset=utf-8 ")) {
    printf("(no text: %s)\n", mimes);
    return;
  }

  int pipe_fds[2];
  if (pipe(pipe_fds) != 0) {
    return;
  }

  ext_data_control_offer_v1_receive(offer, "text/plain;charset=utf-8",
                                    pipe_fds[1]);
  wl_display_flush(display);
  close(pipe_fds[1]);
  char buf[65536];
  ssize_t got;

  while ((got = read(pipe_fds[0], buf, sizeof buf)) > 0) {
    fwrite(buf, 1, (size_t)got, stdout);
  }

  close(pipe_fds[0]);
  printf("\n");
}
static void dev_finished(void *ctx, struct ext_data_control_device_v1 *dev) {
  (void)ctx;
  (void)dev;
}
static void dev_primary(void *ctx, struct ext_data_control_device_v1 *dev,
                        struct ext_data_control_offer_v1 *offer) {
  (void)ctx;
  (void)dev;
  (void)offer;
}
static const struct ext_data_control_device_v1_listener DEV = {
    dev_offer, dev_selection, dev_finished, dev_primary};

static void src_send(void *data, struct ext_data_control_source_v1 *source,
                     const char *mime, int fd) {
  (void)data;
  (void)source;
  (void)mime;

  if (write(fd, text, strlen(text)) < 0) {
    perror("write");
  }

  close(fd);
}
static void src_cancelled(void *data,
                          struct ext_data_control_source_v1 *source) {
  (void)data;
  (void)source;
  done = 1;
}
static const struct ext_data_control_source_v1_listener SRC = {src_send,
                                                               src_cancelled};

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: wlclip_tool paste | copy TEXT [-m MIME]... "
                    "[--hint] | clear\n");
    return 2;
  }

  struct wl_display *display = wl_display_connect(NULL);
  if (!display) {
    fprintf(stderr, "no compositor\n");
    return 1;
  }

  struct wl_registry *registry = wl_display_get_registry(display);
  wl_registry_add_listener(registry, &REG, NULL);
  wl_display_roundtrip(display);

  if (!seat || !manager) {
    fprintf(stderr, "no seat or ext-data-control\n");
    return 1;
  }

  struct ext_data_control_device_v1 *dev =
      ext_data_control_manager_v1_get_data_device(manager, seat);
  ext_data_control_device_v1_add_listener(dev, &DEV, display);

  if (strcmp(argv[1], "copy") == 0 && argc >= 3) {
    text = argv[2];
    struct ext_data_control_source_v1 *src =
        ext_data_control_manager_v1_create_data_source(manager);
    ext_data_control_source_v1_add_listener(src, &SRC, NULL);
    int typed = 0;

    for (int i = 3; i < argc; i++) {
      if (strcmp(argv[i], "-m") == 0 && i + 1 < argc) {
        ext_data_control_source_v1_offer(src, argv[++i]);
        typed = 1;
      }

      else if (strcmp(argv[i], "--hint") == 0) {
        ext_data_control_source_v1_offer(src, "x-kde-passwordManagerHint");
      }
    }

    if (!typed) {
      ext_data_control_source_v1_offer(src, "text/plain;charset=utf-8");
    }

    ext_data_control_device_v1_set_selection(dev, src);
  }

  else if (strcmp(argv[1], "clear") == 0) {
    text = "";
    ext_data_control_device_v1_set_selection(dev, NULL);
    wl_display_roundtrip(display);

    return 0;
  }

  else if (strcmp(argv[1], "paste") != 0) {
    fprintf(stderr, "unknown command %s\n", argv[1]);
    return 2;
  }

  while (!done && wl_display_dispatch(display) >= 0) {
  }

  fflush(stdout);
  wl_display_disconnect(display);
  return 0;
}
