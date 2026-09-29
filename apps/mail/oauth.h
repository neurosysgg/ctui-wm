#ifndef CTUI_WM_MAIL_OAUTH_H
#define CTUI_WM_MAIL_OAUTH_H

#include <stddef.h>

/* OAuth2 providers, as Thunderbird knows them (its OAuth2Providers.sys.mjs,
 * HISTORY.md session 91): a server's host names its issuer, whose refresh
 * tokens Thunderbird saved under "oauth://ISSUER" (moz/logins.h). We
 * refresh with Thunderbird's client, so its tokens work for us; we never
 * write one back. Only the providers the user has (Google, Microsoft);
 * another is a row here. */
typedef struct {
  const char *domain; /* the host, or what it ends in after a '.' */
  const char *issuer;
  const char *token_url;
  const char *client_id;
  const char *client_secret; /* NULL: none (a public client) */
  const char *imap_scope, *smtp_scope;
} CTUI_WM_MAIL_OAUTH;

/* host's provider, or NULL */
const CTUI_WM_MAIL_OAUTH *ctui_wm_mail_oauth_for(const char *host);
/* its scope for a server type ("imap", "smtp"), or NULL */
const char *ctui_wm_mail_oauth_scope(const CTUI_WM_MAIL_OAUTH *o,
                                     const char *type);

/* the token request refreshing refresh for scope (form-encoded): a new
 * string (explicit_bzero() it), or NULL */
char *ctui_wm_mail_oauth_form(const CTUI_WM_MAIL_OAUTH *o, const char *refresh,
                              const char *scope);
/* the provider's reply (HTTP status, JSON body): 0 with *access (a new
 * string: explicit_bzero() it), *expires_s and *rotated (it sent a new
 * refresh token, which we don't keep: Thunderbird's stays valid), or -1
 * with why in err ("invalid_grant: ..." = Thunderbird has to sign in
 * again) */
int ctui_wm_mail_oauth_reply(int status, const char *body, const char *refresh,
                             char **access, int *expires_s, int *rotated,
                             char *err, size_t err_cap);
/* both, over the net (blocking, timeout_ms) */
int ctui_wm_mail_oauth_refresh(const CTUI_WM_MAIL_OAUTH *o,
                               const char *refresh, const char *scope,
                               int timeout_ms, char **access, int *expires_s,
                               int *rotated, char *err, size_t err_cap);

#endif
