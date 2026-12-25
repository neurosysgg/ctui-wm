/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "agents/prompt.h"

#include "json/json.h"

#include <stdlib.h>
#include <string.h>

void ctui_wm_prompts_init(CTUI_WM_PROMPTS *prompts) {
  *prompts = (CTUI_WM_PROMPTS){0};
}

static char *dup_or_null(const char *text) {
  return text ? strdup(text) : NULL;
}

static void fields_free(CTUI_WM_PROMPT *prompt) {
  for (int i = 0; i < prompt->field_count; i++) {
    free(prompt->fields[i].label);
    free(prompt->fields[i].value);
  }

  prompt->field_count = 0;
}

static void prompt_free(CTUI_WM_PROMPT *prompt) {
  fields_free(prompt);
  free(prompt->title);
  free(prompt->text);
  free(prompt->error);
  free(prompt->accept);
}

void ctui_wm_prompts_free(CTUI_WM_PROMPTS *prompts) {
  for (int i = 0; i < prompts->count; i++) {
    prompt_free(&prompts->items[i]);
  }

  free(prompts->items);
  prompts->items = NULL;
  prompts->count = 0;
}

static void changed(CTUI_WM_PROMPTS *prompts) {
  if (prompts->changed) {
    prompts->changed(prompts, prompts->userdata);
  }
}

void ctui_wm_prompts_touch(CTUI_WM_PROMPTS *prompts) { changed(prompts); }

unsigned ctui_wm_prompts_add(CTUI_WM_PROMPTS *prompts, const char *title,
                             const char *text, const char *accept,
                             CTUI_WM_PROMPT_FN done, void *userdata) {
  prompts->items = realloc(prompts->items, sizeof *prompts->items *
                                               (size_t)(prompts->count + 1));
  CTUI_WM_PROMPT *item = &prompts->items[prompts->count++];

  if (++prompts->next_id == 0) {
    prompts->next_id = 1;
  }

  *item = (CTUI_WM_PROMPT){.id = prompts->next_id,
                           .title = strdup(title ? title : ""),
                           .text = strdup(text ? text : ""),
                           .accept = strdup(accept ? accept : "OK"),
                           .done = done,
                           .userdata = userdata};
  changed(prompts);
  return item->id;
}

CTUI_WM_PROMPT *ctui_wm_prompts_find(CTUI_WM_PROMPTS *prompts, unsigned id) {
  for (int i = 0; i < prompts->count; i++) {
    if (prompts->items[i].id == id) {
      return &prompts->items[i];
    }
  }

  return NULL;
}

int ctui_wm_prompts_field(CTUI_WM_PROMPTS *prompts, unsigned id,
                          const char *label, const char *value, int secret) {
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);
  if (!prompt || prompt->field_count >= CTUI_WM_PROMPT_MAX_FIELDS) {
    return -1;
  }

  prompt->fields[prompt->field_count++] =
      (CTUI_WM_PROMPT_FIELD){.label = strdup(label ? label : ""),
                             .value = secret ? NULL : dup_or_null(value),
                             .secret = secret};
  changed(prompts);
  return 0;
}

void ctui_wm_prompts_clear_fields(CTUI_WM_PROMPTS *prompts, unsigned id) {
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);
  if (prompt && prompt->field_count) {
    fields_free(prompt);
    changed(prompts);
  }
}

void ctui_wm_prompts_set_text(CTUI_WM_PROMPTS *prompts, unsigned id,
                              const char *text) {
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);
  if (prompt) {
    free(prompt->text);
    prompt->text = strdup(text ? text : "");
    changed(prompts);
  }
}

void ctui_wm_prompts_set_accept(CTUI_WM_PROMPTS *prompts, unsigned id,
                                const char *accept) {
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);
  if (prompt) {
    free(prompt->accept);
    prompt->accept = strdup(accept ? accept : "OK");
    changed(prompts);
  }
}

void ctui_wm_prompts_set_error(CTUI_WM_PROMPTS *prompts, unsigned id,
                               const char *error) {
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);
  if (prompt) {
    free(prompt->error);
    prompt->error = dup_or_null(error);
    changed(prompts);
  }
}

void ctui_wm_prompts_set_busy(CTUI_WM_PROMPTS *prompts, unsigned id, int busy) {
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);
  if (prompt && prompt->busy != busy) {
    prompt->busy = busy;
    changed(prompts);
  }
}

void ctui_wm_prompts_new_round(CTUI_WM_PROMPTS *prompts, unsigned id) {
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);
  if (prompt) {
    prompt->round++;
    changed(prompts);
  }
}

void ctui_wm_prompts_remove(CTUI_WM_PROMPTS *prompts, unsigned id) {
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);
  if (!prompt) {
    return;
  }

  prompt_free(prompt);
  int i = (int)(prompt - prompts->items);

  memmove(prompt, prompt + 1,
          sizeof *prompt * (size_t)(prompts->count - i - 1));
  prompts->count--;
  changed(prompts);
}

int ctui_wm_prompts_answer(CTUI_WM_PROMPTS *prompts, unsigned id, int round,
                           const char *const *values, int count) {
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);
  if (!prompt || prompt->busy || prompt->round != round ||
      count != prompt->field_count || !prompt->done) {
    return 0;
  }

  static const char *const none[1] = {NULL};
  prompt->done(prompts, id, count ? values : none, prompt->userdata);
  return 1;
}

int ctui_wm_prompts_cancel(CTUI_WM_PROMPTS *prompts, unsigned id) {
  CTUI_WM_PROMPT *prompt = ctui_wm_prompts_find(prompts, id);
  if (!prompt || !prompt->done) {
    return 0;
  }

  prompt->done(prompts, id, NULL, prompt->userdata);
  return 1;
}

static void quote_or_null(CTUI_BUF *buf, const char *text) {
  if (text) {
    ctui_json_quote(buf, text);
  }

  else {
    ctui_buf_add(buf, "null", 4);
  }
}

void ctui_wm_prompts_json(const CTUI_WM_PROMPTS *prompts, CTUI_BUF *out) {
  if (!prompts->count) {
    ctui_buf_printf(out, "{\"prompt\":null,\"queued\":0}");
    return;
  }

  const CTUI_WM_PROMPT *item = &prompts->items[0];
  ctui_buf_printf(out,
                  "{\"prompt\":{\"id\":%u,\"round\":%d,\"title\":", item->id,
                  item->round);
  ctui_json_quote(out, item->title);
  ctui_buf_printf(out, ",\"text\":");
  ctui_json_quote(out, item->text);
  ctui_buf_printf(out, ",\"error\":");
  quote_or_null(out, item->error);
  ctui_buf_printf(out, ",\"accept\":");
  ctui_json_quote(out, item->accept);
  ctui_buf_printf(out, ",\"busy\":%s,\"fields\":[",
                  item->busy ? "true" : "false");

  for (int i = 0; i < item->field_count; i++) {
    const CTUI_WM_PROMPT_FIELD *field = &item->fields[i];
    ctui_buf_printf(out, "%s{\"label\":", i ? "," : "");
    ctui_json_quote(out, field->label);
    ctui_buf_printf(out, ",\"value\":");
    ctui_json_quote(out, field->secret || !field->value ? "" : field->value);
    ctui_buf_printf(out, ",\"secret\":%s}", field->secret ? "true" : "false");
  }

  ctui_buf_printf(out, "]},\"queued\":%d}", prompts->count);
}

char *ctui_wm_prompt_untrusted(const char *in, size_t max, char *out,
                               size_t cap) {
  static const char ELLIPSIS[] = "\xe2\x80\xa6";
  if (cap < sizeof ELLIPSIS) {
    if (cap) {
      out[0] = '\0';
    }

    return out;
  }

  if (max > cap - sizeof ELLIPSIS) {
    max = cap - sizeof ELLIPSIS;
  }

  const unsigned char *bytes = (const unsigned char *)(in ? in : "");
  size_t count = 0;

  while (*bytes) {
    int is_c1 = bytes[0] == 0xc2 && bytes[1] >= 0x80 && bytes[1] <= 0x9f;
    if (count == max && (*bytes & 0xc0) != 0x80) {
      /* at a character's start with no room left: cut here */
      memcpy(out + count, ELLIPSIS, sizeof ELLIPSIS);
      return out;
    }

    if (count == max) {
      /* inside a character that doesn't fit: drop its start too */
      while (count && ((unsigned char)out[count - 1] & 0xc0) == 0x80) {
        count--;
      }

      count -= count > 0;
      memcpy(out + count, ELLIPSIS, sizeof ELLIPSIS);
      return out;
    }

    out[count++] =
        *bytes < 0x20 || *bytes == 0x7f || is_c1 ? ' ' : (char)*bytes;
    bytes += is_c1 ? 2 : 1;
  }

  out[count] = '\0';
  return out;
}
