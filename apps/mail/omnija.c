/* O_CLOEXEC */
#define _GNU_SOURCE

#include "omnija.h"

#include "core/deflate.h"
#include "xdg/ini.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned le16(const unsigned char *bytes) {
  return bytes[0] | bytes[1] << 8;
}

static uint32_t le32(const unsigned char *bytes) {
  return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
         (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

char *ctui_wm_mail_zip_member(const unsigned char *zip, size_t len,
                              const char *name, size_t max, size_t *out_len) {
  *out_len = 0;
  if (len < 22) {
    return NULL;
  }

  /* the end of central directory record: the last one, a comment after it
   * up to 64 KiB */
  size_t eocd = len - 22;
  size_t stop = len > 22 + 65535 ? len - 22 - 65535 : 0;

  for (;; eocd--) {
    if (le32(zip + eocd) == 0x06054b50) {
      break;
    }

    if (eocd == stop) {
      return NULL;
    }
  }

  size_t size = le16(zip + eocd + 10);
  size_t code_len = le32(zip + eocd + 16);
  size_t cd_size = le32(zip + eocd + 12);

  if (code_len > eocd || cd_size > eocd - code_len) {
    return NULL;
  }

  size_t nl = strlen(name);
  size_t at = code_len;

  for (size_t i = 0; i < size; i++) {
    if (at + 46 > code_len + cd_size || le32(zip + at) != 0x02014b50) {
      return NULL;
    }

    size_t file_len = le16(zip + at + 28);
    size_t extra_len = le16(zip + at + 30);
    size_t comment_len = le16(zip + at + 32);

    if (46 + file_len + extra_len + comment_len > code_len + cd_size - at) {
      return NULL;
    }

    if (file_len == nl && !memcmp(zip + at + 46, name, nl)) {
      unsigned method = le16(zip + at + 10);
      size_t csize = le32(zip + at + 20);
      size_t usize = le32(zip + at + 24);
      size_t local_off = le32(zip + at + 42);

      if ((method != 0 && method != 8) || usize > max || local_off > len - 30 ||
          le32(zip + local_off) != 0x04034b50) {
        return NULL;
      }

      size_t data = local_off + 30 + le16(zip + local_off + 26) +
                    le16(zip + local_off + 28);
      if (data > len || csize > len - data || (method == 0 && csize != usize)) {
        return NULL;
      }

      char *out = malloc(usize + 1);
      if (!out) {
        return NULL;
      }

      if (method == 0) {
        memcpy(out, zip + data, usize);
      }

      else if (ctui_inflate_raw(zip + data, csize, (unsigned char *)out,
                                usize) != 0) {
        free(out);
        return NULL;
      }

      out[usize] = '\0';
      *out_len = usize;
      return out;
    }

    at += 46 + file_len + extra_len + comment_len;
  }

  return NULL;
}

int ctui_wm_mail_tb_appdir(const char *profile, char *out, size_t cap) {
  char path[4200];
  snprintf(path, sizeof path, "%s/compatibility.ini", profile);
  char *text = ctui_wm_ini_load(path);

  if (!text) {
    return -1;
  }

  int ok =
      (ctui_wm_ini_get(text, "Compatibility", "LastAppDir", out, cap) &&
       out[0]) ||
      (ctui_wm_ini_get(text, "Compatibility", "LastPlatformDir", out, cap) &&
       out[0]);
  free(text);
  return ok ? 0 : -1;
}

char *ctui_wm_mail_omni_member(const char *appdir, const char *name, char *err,
                               size_t err_cap) {
  char path[4200];
  snprintf(path, sizeof path, "%s/omni.ja", appdir);
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  struct stat file_info;

  if (fd < 0 || fstat(fd, &file_info) != 0 || file_info.st_size < 22) {
    snprintf(err, err_cap, "%s: can't read it", path);
    if (fd >= 0) {
      close(fd);
    }

    return NULL;
  }

  void *map =
      mmap(NULL, (size_t)file_info.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);

  if (map == MAP_FAILED) {
    snprintf(err, err_cap, "%s: can't map it", path);
    return NULL;
  }

  size_t got;
  char *text = ctui_wm_mail_zip_member(map, (size_t)file_info.st_size, name,
                                       4u << 20, &got);

  munmap(map, (size_t)file_info.st_size);
  if (!text) {
    snprintf(err, err_cap, "%s: no %s in it", path, name);
  }

  return text;
}
