/* the agents (NM secrets, bluez pairing, polkit) and the prompt popup they ask
 * through */
#define _GNU_SOURCE

#include "super/super_internal.h"

/* a prompt popup that went away with questions left gets a successor, but
 * not sooner than this (one that dies at start mustn't spin) */
#define CTUI_WM_PROMPT_RELAUNCH_MS 1000

void ctui_wm_super_prompt_send(SUPER *super, int client) {
  CTUI_BUF buf = {0};
  ctui_wm_prompts_json(&super->prompts, &buf);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "prompt", buf.s);
    super->prompt_dirty = 0;
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

/* coalesced: a new prompt is several changes (added, its fields, its
 * error), sent once per main-loop pass */
static void prompts_changed(CTUI_WM_PROMPTS *prompts, void *userdata) {
  (void)prompts;
  SUPER *super = userdata;

  super->prompt_dirty = 1;
}

void ctui_wm_super_agents_apply(SUPER *super) {
  if (!super->prompts.changed) {
    ctui_wm_prompts_init(&super->prompts);
    super->prompts.changed = prompts_changed;
    super->prompts.userdata = super;
  }

  const CTUI_WM_AGENTS_CFG *config = &super->cfg->agents;
  if (config->network && !super->nmagent_on) {
    if (!super->sysbus) {
      super->sysbus = ctui_wm_bus_open_system();
    }

    super->nmagent_on =
        super->sysbus && ctui_wm_nmagent_start(&super->nmagent, super->sysbus,
                                               &super->prompts) == 0;
  }

  else if (!config->network && super->nmagent_on) {
    ctui_wm_nmagent_stop(&super->nmagent);
    super->nmagent_on = 0;
  }

  if (config->bluetooth && !super->btagent_on) {
    if (!super->sysbus) {
      super->sysbus = ctui_wm_bus_open_system();
    }

    super->btagent_on =
        super->sysbus && ctui_wm_btagent_start(&super->btagent, super->sysbus,
                                               &super->prompts) == 0;
  }

  else if (!config->bluetooth && super->btagent_on) {
    ctui_wm_btagent_stop(&super->btagent);
    super->btagent_on = 0;
  }

  if (config->polkit && !super->pkagent_on) {
    if (!super->sysbus) {
      super->sysbus = ctui_wm_bus_open_system();
    }

    super->pkagent_on =
        super->sysbus && ctui_wm_pkagent_start(&super->pkagent, super->sysbus,
                                               &super->prompts) == 0;
  }

  else if (!config->polkit && super->pkagent_on) {
    ctui_wm_pkagent_stop(&super->pkagent);
    super->pkagent_on = 0;
  }
}

void ctui_wm_super_agents_stop(SUPER *super) {
  if (super->nmagent_on) {
    ctui_wm_nmagent_stop(&super->nmagent);
    super->nmagent_on = 0;
  }

  if (super->btagent_on) {
    ctui_wm_btagent_stop(&super->btagent);
    super->btagent_on = 0;
  }

  if (super->pkagent_on) {
    ctui_wm_pkagent_stop(&super->pkagent);
    super->pkagent_on = 0;
  }

  ctui_wm_prompts_free(&super->prompts);
  if (super->prompt_dirty) {
    ctui_wm_super_prompt_send(super, -1); /* {"prompt":null}: the popup goes */
  }
}

/* {"cmd":"prompt","action":"answer","id","round","values":[...]} or
 * "action":"cancel" from the popup */
void ctui_wm_super_prompt_command(SUPER *super, int client,
                                  const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  unsigned id = ctui_json_uint(ctui_json_get(msg, "id"), 0);

  if (strcmp(action, "cancel") == 0) {
    ctui_wm_prompts_cancel(&super->prompts, id);
    return;
  }

  if (strcmp(action, "answer") != 0) {
    return;
  }

  const CTUI_JSON *list = ctui_json_get(msg, "values");
  const char *values[CTUI_WM_PROMPT_MAX_FIELDS] = {0};
  int total = list && list->type == CTUI_JSON_ARRAY ? list->count : 0;

  if (total > CTUI_WM_PROMPT_MAX_FIELDS) {
    return;
  }

  for (int i = 0; i < total; i++) {
    values[i] = ctui_json_str(&list->items[i], "");
  }

  ctui_wm_prompts_answer(&super->prompts, id,
                         ctui_json_int(ctui_json_get(msg, "round"), -1), values,
                         total);
  /* the parsed message is ours to wipe (the answer may be a password) */
  for (int i = 0; i < total; i++) {
    char *text = list->items[i].string;
    if (text) {
      explicit_bzero(text, strlen(text));
    }
  }
}

/* the popup said hello / went away */
void ctui_wm_super_prompt_hello(SUPER *super, int client) {
  super->prompt_not_before = 0;
  ctui_wm_super_prompt_send(super, client);
}

void ctui_wm_super_prompt_gone(SUPER *super) {
  super->prompt_not_before =
      ctui_wm_super_now_ms() + CTUI_WM_PROMPT_RELAUNCH_MS;
}

long ctui_wm_super_agents_next_ms(const SUPER *super, long now) {
  long next = super->prompt_dirty ? 0 : -1;
  if (super->prompts.count && ctui_wm_hub_count(super->hub, "prompt") == 0) {
    long in =
        super->prompt_not_before > now ? super->prompt_not_before - now : 0;
    next = next < 0 || in < next ? in : next;
  }

  if (super->nmagent_on) {
    long in = ctui_wm_nmagent_next_ms(&super->nmagent, now);
    next = in >= 0 && (next < 0 || in < next) ? in : next;
  }

  if (super->btagent_on) {
    long in = ctui_wm_btagent_next_ms(&super->btagent, now);
    next = in >= 0 && (next < 0 || in < next) ? in : next;
  }

  if (super->pkagent_on) {
    long in = ctui_wm_pkagent_next_ms(&super->pkagent, now);
    next = in >= 0 && (next < 0 || in < next) ? in : next;
  }

  return next;
}

void ctui_wm_super_agents_tick(SUPER *super, long now) {
  if (super->nmagent_on) {
    ctui_wm_nmagent_tick(&super->nmagent, now);
  }

  if (super->btagent_on) {
    ctui_wm_btagent_tick(&super->btagent, now);
  }

  if (super->pkagent_on) {
    ctui_wm_pkagent_tick(&super->pkagent, now);
  }

  if (super->prompt_dirty) {
    ctui_wm_super_prompt_send(super, -1);
  }

  /* something to ask and no popup asking it: launch one */
  if (!super->prompts.count || ctui_wm_hub_count(super->hub, "prompt") > 0 ||
      now < super->prompt_not_before) {
    return;
  }

  /* a launch gets 3 s to say hello before the next try */
  super->prompt_not_before = now + 3000;
  const CTUI_WM_AGENTS_CFG *config = &super->cfg->agents;

  ctui_wm_super_kbd_popup_launch(super, &super->prompt_pop, "prompt-popup",
                                 config->screen, config->width, config->lines);
}
