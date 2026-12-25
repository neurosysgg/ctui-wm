#ifndef CTUI_WM_PROMPT_H
#define CTUI_WM_PROMPT_H

#include "json/buf.h"

/* Questions the agents (nmagent.h, ...) ask the user: a Wi-Fi password, a
 * bluetooth passkey to confirm, an admin password. They queue here in the
 * supervisor; the prompt popup (`ctui-wm prompt-popup`, hub role "prompt",
 * widgets/promptview.h) shows the oldest and sends the answer back.
 *
 * A prompt has a title, a text, an optional error line, up to
 * CTUI_WM_PROMPT_MAX_FIELDS fields (plain or secret) and an accept button.
 * It stays queued until its owner removes it: the owner's done callback
 * gets the answer (or the cancel) and removes the prompt, or keeps it
 * (busy, with an error, a new round of input) for another go.
 *
 * Secrets: the popup never gets a secret field's value back from here
 * (fields only carry plain values), and answers are handed to done in
 * buffers the caller wipes afterwards. */

#define CTUI_WM_PROMPT_MAX_FIELDS 4

typedef struct {
  char *label; /* "Password" */
  char *value; /* a plain field's initial value; NULL for "" */
  int secret;  /* shown as dots, never sent back to the popup */
} CTUI_WM_PROMPT_FIELD;

typedef struct CTUI_WM_PROMPTS CTUI_WM_PROMPTS;

/* the user answered prompt id (values: one per field, in order) or
 * cancelled it (values == NULL). Don't keep the values: they're wiped
 * after this returns. */
typedef void (*CTUI_WM_PROMPT_FN)(CTUI_WM_PROMPTS *prompts, unsigned id,
                                  const char *const *values, void *userdata);

typedef struct {
  unsigned id;
  char *title, *text;
  char *error;  /* NULL = none */
  char *accept; /* the accept button, "OK" by default */
  int busy;     /* waiting on something else (the password is being checked):
                   the popup shows it but takes nothing but a cancel */
  int round;    /* bumped whenever the popup should start over with empty
                   input (a new PAM question, a wrong password) */
  CTUI_WM_PROMPT_FIELD fields[CTUI_WM_PROMPT_MAX_FIELDS];
  int field_count;
  CTUI_WM_PROMPT_FN done;
  void *userdata;
} CTUI_WM_PROMPT;

struct CTUI_WM_PROMPTS {
  CTUI_WM_PROMPT *items; /* oldest first: items[0] is the one shown */
  int count;
  unsigned next_id;
  /* after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_PROMPTS *prompts, void *userdata);
  void *userdata;
};

void ctui_wm_prompts_init(CTUI_WM_PROMPTS *prompts);
/* drops every prompt without calling done */
void ctui_wm_prompts_free(CTUI_WM_PROMPTS *prompts);

/* queues a prompt (strings copied; accept NULL = "OK") and returns its id
 * (never 0). Fields are added with ctui_wm_prompts_field() before the next
 * change goes out -- or call ctui_wm_prompts_touch() after. */
unsigned ctui_wm_prompts_add(CTUI_WM_PROMPTS *prompts, const char *title,
                             const char *text, const char *accept,
                             CTUI_WM_PROMPT_FN done, void *userdata);
/* appends a field to prompt id; -1 if it's gone or full */
int ctui_wm_prompts_field(CTUI_WM_PROMPTS *prompts, unsigned id,
                          const char *label, const char *value, int secret);
/* drops prompt id's fields (a new set of questions comes next) */
void ctui_wm_prompts_clear_fields(CTUI_WM_PROMPTS *prompts, unsigned id);
CTUI_WM_PROMPT *ctui_wm_prompts_find(CTUI_WM_PROMPTS *prompts, unsigned id);
/* sets prompt id's text */
void ctui_wm_prompts_set_text(CTUI_WM_PROMPTS *prompts, unsigned id,
                              const char *text);
/* sets prompt id's accept button label (NULL = "OK") */
void ctui_wm_prompts_set_accept(CTUI_WM_PROMPTS *prompts, unsigned id,
                                const char *accept);
/* sets prompt id's error line (NULL clears it) / busy flag; new_round
 * bumps its round */
void ctui_wm_prompts_set_error(CTUI_WM_PROMPTS *prompts, unsigned id,
                               const char *error);
void ctui_wm_prompts_set_busy(CTUI_WM_PROMPTS *prompts, unsigned id, int busy);
void ctui_wm_prompts_new_round(CTUI_WM_PROMPTS *prompts, unsigned id);
/* announces a change made directly to a prompt's fields */
void ctui_wm_prompts_touch(CTUI_WM_PROMPTS *prompts);
/* drops prompt id without calling done (its owner is done with it) */
void ctui_wm_prompts_remove(CTUI_WM_PROMPTS *prompts, unsigned id);

/* the popup's answer to prompt id in round `round` (values: count of
 * them, one per field) / its cancel: calls done. A stale answer (another
 * round, a prompt that's gone, the wrong number of values, a busy prompt)
 * is ignored: 0; 1 when done ran. */
int ctui_wm_prompts_answer(CTUI_WM_PROMPTS *prompts, unsigned id, int round,
                           const char *const *values, int count);
int ctui_wm_prompts_cancel(CTUI_WM_PROMPTS *prompts, unsigned id);

/* the one shown, for the popup: {"prompt":{"id","round","title","text",
 * "error","accept","busy","fields":[{"label","value","secret"}]},
 * "queued":N} or {"prompt":null,"queued":0}. Secret fields' values are
 * never in it. */
void ctui_wm_prompts_json(const CTUI_WM_PROMPTS *prompts, CTUI_BUF *out);

/* untrusted text for a prompt's text: a device's name, a command line,
 * an SSID. Control characters (C0, DEL, C1: a newline could push the
 * prompt's facts out of the popup) become spaces, and past max bytes it
 * is cut at a character boundary, ending in "…". out has cap bytes;
 * returns out. */
char *ctui_wm_prompt_untrusted(const char *in, size_t max, char *out,
                               size_t cap);

#endif
