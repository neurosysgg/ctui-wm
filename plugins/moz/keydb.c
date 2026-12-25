#include "keydb.h"

#include <nss.h>
#include <nssb64.h>
#include <pk11pub.h>
#include <pk11sdr.h>
#include <prerror.h>
#include <secitem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* NSS is process-wide: its context and the key slot, one a process */
static NSSInitContext *g_ctx;
static PK11SlotInfo *g_slot;

int ctui_wm_moz_keydb_open(const char *dir, char *err, size_t err_cap) {
  ctui_wm_moz_keydb_close();
  char spec[4200];
  struct stat file_info;

  snprintf(spec, sizeof spec, "%s/key4.db", dir);
  if (stat(spec, &file_info) != 0) {
    snprintf(err, err_cap, "%s: no key4.db", dir);
    return -1;
  }

  snprintf(spec, sizeof spec, "sql:%s", dir);
  /* read-only (the app may be running: SQLite takes concurrent readers),
   * only the built-in module: no pkcs11.txt modules, no root certs */
  g_ctx = NSS_InitContext(spec, "", "", "", NULL,
                          NSS_INIT_READONLY | NSS_INIT_NOMODDB |
                              NSS_INIT_NOROOTINIT | NSS_INIT_OPTIMIZESPACE);

  if (!g_ctx) {
    snprintf(err, err_cap, "%s: NSS can't open it (%s)", dir,
             PR_ErrorToName(PR_GetError()));
    return -1;
  }

  g_slot = PK11_GetInternalKeySlot();
  if (!g_slot) {
    snprintf(err, err_cap, "%s: no key slot", dir);
    ctui_wm_moz_keydb_close();
    return -1;
  }

  /* without a primary password, the empty one logs in */
  if (PK11_NeedLogin(g_slot) &&
      PK11_CheckUserPassword(g_slot, "") != SECSuccess) {
    return 1;
  }

  return 0;
}

int ctui_wm_moz_keydb_unlock(const char *password, char *err, size_t err_cap) {
  if (!g_slot) {
    snprintf(err, err_cap, "no profile open");
    return -1;
  }

  if (PK11_CheckUserPassword(g_slot, password) != SECSuccess) {
    snprintf(err, err_cap, "wrong primary password");
    return -1;
  }

  return 0;
}

char *ctui_wm_moz_keydb_decrypt(const char *enc, char *err, size_t err_cap) {
  if (!g_slot) {
    snprintf(err, err_cap, "no profile open");
    return NULL;
  }

  SECItem in = {siBuffer, NULL, 0};
  SECItem out = {siBuffer, NULL, 0};

  if (!NSSBase64_DecodeBuffer(NULL, &in, enc, (unsigned)strlen(enc))) {
    snprintf(err, err_cap, "not base64");
    return NULL;
  }

  SECStatus rc = PK11SDR_Decrypt(&in, &out, NULL);
  SECITEM_FreeItem(&in, PR_FALSE);

  if (rc != SECSuccess) {
    snprintf(err, err_cap, "can't decrypt it (%s)",
             PR_ErrorToName(PR_GetError()));
    return NULL;
  }

  char *text = malloc(out.len + 1);
  if (text) {
    memcpy(text, out.data, out.len);
    text[out.len] = '\0';
  }

  else {
    snprintf(err, err_cap, "out of memory");
  }

  SECITEM_ZfreeItem(&out, PR_FALSE);
  return text;
}

void ctui_wm_moz_keydb_close(void) {
  if (g_slot) {
    PK11_FreeSlot(g_slot);
    g_slot = NULL;
  }

  if (g_ctx) {
    NSS_ShutdownContext(g_ctx);
    g_ctx = NULL;
  }
}
