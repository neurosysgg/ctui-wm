/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "agents/prompt.h"

#include "base/json.h"

#include <stdlib.h>
#include <string.h>

void ctui_wm_prompts_init(CTUI_WM_PROMPTS *p) { *p = (CTUI_WM_PROMPTS){0}; }

static char *dup_or_null(const char *s) { return s ? strdup(s) : NULL; }

static void fields_free(CTUI_WM_PROMPT *q) {
  for (int i = 0; i < q->field_count; i++) {
    free(q->fields[i].label);
    free(q->fields[i].value);
  }
  q->field_count = 0;
}

static void prompt_free(CTUI_WM_PROMPT *q) {
  fields_free(q);
  free(q->title);
  free(q->text);
  free(q->error);
  free(q->accept);
}

void ctui_wm_prompts_free(CTUI_WM_PROMPTS *p) {
  for (int i = 0; i < p->count; i++) {
    prompt_free(&p->items[i]);
  }
  free(p->items);
  p->items = NULL;
  p->count = 0;
}

static void changed(CTUI_WM_PROMPTS *p) {
  if (p->changed) {
    p->changed(p, p->userdata);
  }
}

void ctui_wm_prompts_touch(CTUI_WM_PROMPTS *p) { changed(p); }

unsigned ctui_wm_prompts_add(CTUI_WM_PROMPTS *p, const char *title,
                             const char *text, const char *accept,
                             CTUI_WM_PROMPT_FN done, void *userdata) {
  p->items = realloc(p->items, sizeof *p->items * (size_t)(p->count + 1));
  CTUI_WM_PROMPT *q = &p->items[p->count++];
  if (++p->next_id == 0) {
    p->next_id = 1;
  }
  *q = (CTUI_WM_PROMPT){.id = p->next_id,
                        .title = strdup(title ? title : ""),
                        .text = strdup(text ? text : ""),
                        .accept = strdup(accept ? accept : "OK"),
                        .done = done,
                        .userdata = userdata};
  changed(p);
  return q->id;
}

CTUI_WM_PROMPT *ctui_wm_prompts_find(CTUI_WM_PROMPTS *p, unsigned id) {
  for (int i = 0; i < p->count; i++) {
    if (p->items[i].id == id) {
      return &p->items[i];
    }
  }
  return NULL;
}

int ctui_wm_prompts_field(CTUI_WM_PROMPTS *p, unsigned id, const char *label,
                          const char *value, int secret) {
  CTUI_WM_PROMPT *q = ctui_wm_prompts_find(p, id);
  if (!q || q->field_count >= CTUI_WM_PROMPT_MAX_FIELDS) {
    return -1;
  }
  q->fields[q->field_count++] =
      (CTUI_WM_PROMPT_FIELD){.label = strdup(label ? label : ""),
                             .value = secret ? NULL : dup_or_null(value),
                             .secret = secret};
  changed(p);
  return 0;
}

void ctui_wm_prompts_clear_fields(CTUI_WM_PROMPTS *p, unsigned id) {
  CTUI_WM_PROMPT *q = ctui_wm_prompts_find(p, id);
  if (q && q->field_count) {
    fields_free(q);
    changed(p);
  }
}

void ctui_wm_prompts_set_text(CTUI_WM_PROMPTS *p, unsigned id,
                              const char *text) {
  CTUI_WM_PROMPT *q = ctui_wm_prompts_find(p, id);
  if (q) {
    free(q->text);
    q->text = strdup(text ? text : "");
    changed(p);
  }
}

void ctui_wm_prompts_set_accept(CTUI_WM_PROMPTS *p, unsigned id,
                                const char *accept) {
  CTUI_WM_PROMPT *q = ctui_wm_prompts_find(p, id);
  if (q) {
    free(q->accept);
    q->accept = strdup(accept ? accept : "OK");
    changed(p);
  }
}

void ctui_wm_prompts_set_error(CTUI_WM_PROMPTS *p, unsigned id,
                               const char *error) {
  CTUI_WM_PROMPT *q = ctui_wm_prompts_find(p, id);
  if (q) {
    free(q->error);
    q->error = dup_or_null(error);
    changed(p);
  }
}

void ctui_wm_prompts_set_busy(CTUI_WM_PROMPTS *p, unsigned id, int busy) {
  CTUI_WM_PROMPT *q = ctui_wm_prompts_find(p, id);
  if (q && q->busy != busy) {
    q->busy = busy;
    changed(p);
  }
}

void ctui_wm_prompts_new_round(CTUI_WM_PROMPTS *p, unsigned id) {
  CTUI_WM_PROMPT *q = ctui_wm_prompts_find(p, id);
  if (q) {
    q->round++;
    changed(p);
  }
}

void ctui_wm_prompts_remove(CTUI_WM_PROMPTS *p, unsigned id) {
  CTUI_WM_PROMPT *q = ctui_wm_prompts_find(p, id);
  if (!q) {
    return;
  }
  prompt_free(q);
  int i = (int)(q - p->items);
  memmove(q, q + 1, sizeof *q * (size_t)(p->count - i - 1));
  p->count--;
  changed(p);
}

int ctui_wm_prompts_answer(CTUI_WM_PROMPTS *p, unsigned id, int round,
                           const char *const *values, int count) {
  CTUI_WM_PROMPT *q = ctui_wm_prompts_find(p, id);
  if (!q || q->busy || q->round != round || count != q->field_count ||
      !q->done) {
    return 0;
  }
  static const char *const none[1] = {NULL};
  q->done(p, id, count ? values : none, q->userdata);
  return 1;
}

int ctui_wm_prompts_cancel(CTUI_WM_PROMPTS *p, unsigned id) {
  CTUI_WM_PROMPT *q = ctui_wm_prompts_find(p, id);
  if (!q || !q->done) {
    return 0;
  }
  q->done(p, id, NULL, q->userdata);
  return 1;
}

static void quote_or_null(CTUI_WM_BUF *b, const char *s) {
  if (s) {
    ctui_wm_json_quote(b, s);
  } else {
    ctui_wm_buf_add(b, "null", 4);
  }
}

void ctui_wm_prompts_json(const CTUI_WM_PROMPTS *p, CTUI_WM_BUF *out) {
  if (!p->count) {
    ctui_wm_buf_printf(out, "{\"prompt\":null,\"queued\":0}");
    return;
  }
  const CTUI_WM_PROMPT *q = &p->items[0];
  ctui_wm_buf_printf(
      out, "{\"prompt\":{\"id\":%u,\"round\":%d,\"title\":", q->id, q->round);
  ctui_wm_json_quote(out, q->title);
  ctui_wm_buf_printf(out, ",\"text\":");
  ctui_wm_json_quote(out, q->text);
  ctui_wm_buf_printf(out, ",\"error\":");
  quote_or_null(out, q->error);
  ctui_wm_buf_printf(out, ",\"accept\":");
  ctui_wm_json_quote(out, q->accept);
  ctui_wm_buf_printf(out, ",\"busy\":%s,\"fields\":[",
                     q->busy ? "true" : "false");
  for (int i = 0; i < q->field_count; i++) {
    const CTUI_WM_PROMPT_FIELD *f = &q->fields[i];
    ctui_wm_buf_printf(out, "%s{\"label\":", i ? "," : "");
    ctui_wm_json_quote(out, f->label);
    ctui_wm_buf_printf(out, ",\"value\":");
    ctui_wm_json_quote(out, f->secret || !f->value ? "" : f->value);
    ctui_wm_buf_printf(out, ",\"secret\":%s}", f->secret ? "true" : "false");
  }
  ctui_wm_buf_printf(out, "]},\"queued\":%d}", p->count);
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
  const unsigned char *p = (const unsigned char *)(in ? in : "");
  size_t n = 0;
  while (*p) {
    int c1 = p[0] == 0xc2 && p[1] >= 0x80 && p[1] <= 0x9f;
    if (n == max && (*p & 0xc0) != 0x80) {
      /* at a character's start with no room left: cut here */
      memcpy(out + n, ELLIPSIS, sizeof ELLIPSIS);
      return out;
    }
    if (n == max) {
      /* inside a character that doesn't fit: drop its start too */
      while (n && ((unsigned char)out[n - 1] & 0xc0) == 0x80) {
        n--;
      }
      n -= n > 0;
      memcpy(out + n, ELLIPSIS, sizeof ELLIPSIS);
      return out;
    }
    out[n++] = *p < 0x20 || *p == 0x7f || c1 ? ' ' : (char)*p;
    p += c1 ? 2 : 1;
  }
  out[n] = '\0';
  return out;
}
