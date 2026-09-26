/* the agents (NM secrets, bluez pairing, polkit) and the prompt popup they ask
 * through */
#define _GNU_SOURCE

#include "super/super_internal.h"

/* a prompt popup that went away with questions left gets a successor, but
 * not sooner than this (one that dies at start mustn't spin) */
#define CTUI_WM_PROMPT_RELAUNCH_MS 1000

void ctui_wm_super_prompt_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_prompts_json(&sv->prompts, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "prompt", b.s);
    sv->prompt_dirty = 0;
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

/* coalesced: a new prompt is several changes (added, its fields, its
 * error), sent once per main-loop pass */
static void prompts_changed(CTUI_WM_PROMPTS *p, void *userdata) {
  (void)p;
  SUPER *sv = userdata;
  sv->prompt_dirty = 1;
}

void ctui_wm_super_agents_apply(SUPER *sv) {
  if (!sv->prompts.changed) {
    ctui_wm_prompts_init(&sv->prompts);
    sv->prompts.changed = prompts_changed;
    sv->prompts.userdata = sv;
  }
  const CTUI_WM_AGENTS_CFG *ac = &sv->cfg->agents;
  if (ac->network && !sv->nmagent_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    sv->nmagent_on =
        sv->sysbus &&
        ctui_wm_nmagent_start(&sv->nmagent, sv->sysbus, &sv->prompts) == 0;
  } else if (!ac->network && sv->nmagent_on) {
    ctui_wm_nmagent_stop(&sv->nmagent);
    sv->nmagent_on = 0;
  }
  if (ac->bluetooth && !sv->btagent_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    sv->btagent_on =
        sv->sysbus &&
        ctui_wm_btagent_start(&sv->btagent, sv->sysbus, &sv->prompts) == 0;
  } else if (!ac->bluetooth && sv->btagent_on) {
    ctui_wm_btagent_stop(&sv->btagent);
    sv->btagent_on = 0;
  }
  if (ac->polkit && !sv->pkagent_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    sv->pkagent_on =
        sv->sysbus &&
        ctui_wm_pkagent_start(&sv->pkagent, sv->sysbus, &sv->prompts) == 0;
  } else if (!ac->polkit && sv->pkagent_on) {
    ctui_wm_pkagent_stop(&sv->pkagent);
    sv->pkagent_on = 0;
  }
}

void ctui_wm_super_agents_stop(SUPER *sv) {
  if (sv->nmagent_on) {
    ctui_wm_nmagent_stop(&sv->nmagent);
    sv->nmagent_on = 0;
  }
  if (sv->btagent_on) {
    ctui_wm_btagent_stop(&sv->btagent);
    sv->btagent_on = 0;
  }
  if (sv->pkagent_on) {
    ctui_wm_pkagent_stop(&sv->pkagent);
    sv->pkagent_on = 0;
  }
  ctui_wm_prompts_free(&sv->prompts);
  if (sv->prompt_dirty) {
    ctui_wm_super_prompt_send(sv, -1); /* {"prompt":null}: the popup goes */
  }
}

/* {"cmd":"prompt","action":"answer","id","round","values":[...]} or
 * "action":"cancel" from the popup */
void ctui_wm_super_prompt_command(SUPER *sv, int client,
                                  const CTUI_WM_JSON *msg) {
  (void)client;
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  unsigned id = ctui_wm_json_uint(ctui_wm_json_get(msg, "id"), 0);
  if (strcmp(action, "cancel") == 0) {
    ctui_wm_prompts_cancel(&sv->prompts, id);
    return;
  }
  if (strcmp(action, "answer") != 0) {
    return;
  }
  const CTUI_WM_JSON *list = ctui_wm_json_get(msg, "values");
  const char *values[CTUI_WM_PROMPT_MAX_FIELDS];
  int n = list && list->type == CTUI_WM_JSON_ARRAY ? list->count : 0;
  if (n > CTUI_WM_PROMPT_MAX_FIELDS) {
    return;
  }
  for (int i = 0; i < n; i++) {
    values[i] = ctui_wm_json_str(&list->items[i], "");
  }
  ctui_wm_prompts_answer(&sv->prompts, id,
                         ctui_wm_json_int(ctui_wm_json_get(msg, "round"), -1),
                         values, n);
  /* the parsed message is ours to wipe (the answer may be a password) */
  for (int i = 0; i < n; i++) {
    char *s = list->items[i].string;
    if (s) {
      explicit_bzero(s, strlen(s));
    }
  }
}

/* the popup said hello / went away */
void ctui_wm_super_prompt_hello(SUPER *sv, int client) {
  sv->prompt_not_before = 0;
  ctui_wm_super_prompt_send(sv, client);
}

void ctui_wm_super_prompt_gone(SUPER *sv) {
  sv->prompt_not_before = ctui_wm_super_now_ms() + CTUI_WM_PROMPT_RELAUNCH_MS;
}

long ctui_wm_super_agents_next_ms(const SUPER *sv, long now) {
  long next = sv->prompt_dirty ? 0 : -1;
  if (sv->prompts.count && ctui_wm_hub_count(sv->hub, "prompt") == 0) {
    long in = sv->prompt_not_before > now ? sv->prompt_not_before - now : 0;
    next = next < 0 || in < next ? in : next;
  }
  if (sv->nmagent_on) {
    long in = ctui_wm_nmagent_next_ms(&sv->nmagent, now);
    next = in >= 0 && (next < 0 || in < next) ? in : next;
  }
  if (sv->btagent_on) {
    long in = ctui_wm_btagent_next_ms(&sv->btagent, now);
    next = in >= 0 && (next < 0 || in < next) ? in : next;
  }
  if (sv->pkagent_on) {
    long in = ctui_wm_pkagent_next_ms(&sv->pkagent, now);
    next = in >= 0 && (next < 0 || in < next) ? in : next;
  }
  return next;
}

void ctui_wm_super_agents_tick(SUPER *sv, long now) {
  if (sv->nmagent_on) {
    ctui_wm_nmagent_tick(&sv->nmagent, now);
  }
  if (sv->btagent_on) {
    ctui_wm_btagent_tick(&sv->btagent, now);
  }
  if (sv->pkagent_on) {
    ctui_wm_pkagent_tick(&sv->pkagent, now);
  }
  if (sv->prompt_dirty) {
    ctui_wm_super_prompt_send(sv, -1);
  }
  /* something to ask and no popup asking it: launch one */
  if (!sv->prompts.count || ctui_wm_hub_count(sv->hub, "prompt") > 0 ||
      now < sv->prompt_not_before) {
    return;
  }
  /* a launch gets 3 s to say hello before the next try */
  sv->prompt_not_before = now + 3000;
  const CTUI_WM_AGENTS_CFG *ac = &sv->cfg->agents;
  ctui_wm_super_kbd_popup_launch(sv, &sv->prompt_pop, "prompt-popup",
                                 ac->screen, ac->width, ac->lines);
}
