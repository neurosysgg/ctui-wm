/* ctui-mail's reader: what's done to messages (PLAN.md "b3") -- the
 * marks, flags (read, flagged), moves (to Trash, Archive, Junk, a folder
 * picked from a list), deleting for good inside Trash (asked first), and
 * undoing the last moves by where the server said they went (COPYUID).
 * Moved messages leave the list at once; a move that fails puts them back
 * (the folder asked again, the hits returned). */
#define _GNU_SOURCE

#include "ui/reader_internal.h"

#include "folders.h"
#include "imap.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UNDO_KEPT MAIL_UNDO_KEPT
#define ACTS_MAX MAIL_ACTS_MAX

/* --- the messages an action takes: the marked rows, else the open
 * message, else the cursor's --- */

typedef MAIL_TGT TGT;

static int cmp_tgt(const void *a, const void *b) {
  const TGT *x = a;
  const TGT *y = b;
  int order = strcmp(x->box, y->box);

  return order ? order : x->uid < y->uid ? -1 : x->uid > y->uid;
}

static TGT tgt_of(MAIL_UI *ui, int row) {
  const CTUI_WM_MAIL_SUMMARY *summary = ctui_wm_mail_rd_row(ui, row);
  return (TGT){ctui_wm_mail_rd_row_box(ui, row),
               ctui_wm_mail_rd_row_uid(ui, row), summary ? summary->flags : 0,
               summary != NULL, row};
}

int ctui_wm_mail_act_marked(MAIL_UI *ui) {
  int total = 0;
  int rows = ctui_wm_mail_rd_rows(ui);

  for (int r = 0; ui->list.marks && r < rows && r < ui->list.count; r++) {
    total += ui->list.marks[r] != 0;
  }

  return total;
}

/* malloc'd, sorted by mailbox then UID; NULL (`total` 0) when there's none */
static TGT *targets(MAIL_UI *ui, int *total) {
  *total = 0;
  int rows = ctui_wm_mail_rd_rows(ui);
  int marked = ui->view ? 0 : ctui_wm_mail_act_marked(ui);
  TGT *target = malloc((size_t)(marked ? marked : 1) * sizeof *target);

  if (!target) {
    return NULL;
  }

  if (marked) {
    for (int r = 0; r < rows && r < ui->list.count; r++) {
      if (ui->list.marks[r]) {
        target[(*total)++] = tgt_of(ui, r);
      }
    }
  }

  else {
    int row = ui->view ? ui->view_row : ui->list.selected;
    if (row >= 0 && row < rows) {
      target[(*total)++] = tgt_of(ui, row);
    }
  }

  int count = 0;
  for (int i = 0; i < *total; i++) {
    if (target[i].uid) {
      target[count++] = target[i];
    }
  }

  *total = count;
  if (!count) {
    free(target);
    return NULL;
  }

  qsort(target, (size_t)count, sizeof *target, cmp_tgt);
  return target;
}

/* the run of targets from i on in one mailbox: its end */
static int group_end(const TGT *target, int count, int i) {
  int j = i + 1;
  while (j < count && !strcmp(target[j].box, target[i].box)) {
    j++;
  }

  return j;
}

/* target[i..j)'s UIDs as a set, malloc'd */
static char *uid_set(const TGT *target, int i, int j, unsigned **uids) {
  unsigned *number = malloc((size_t)(j - i) * sizeof *number);
  if (!number) {
    return NULL;
  }

  for (int k = i; k < j; k++) {
    number[k - i] = target[k].uid;
  }

  CTUI_BUF buf = {0};
  ctui_wm_imap_set_of(&buf, number, j - i);
  *uids = number;

  if (!buf.s) {
    free(number);
    *uids = NULL;
  }

  return buf.s;
}

static const char *plural(int count) { return count == 1 ? "" : "s"; }

/* --- marks --- */

void ctui_wm_mail_act_mark_all(MAIL_UI *ui) {
  ctui_wm_mail_rd_list_fit(ui);
  if (ui->list.marks && ui->list.count) {
    memset(ui->list.marks, 1, (size_t)ui->list.count);
    ctui_wm_mail_rd_status(ui, 0, "%d marked", ui->list.count);
  }
}

void ctui_wm_mail_act_mark_clear(MAIL_UI *ui) {
  if (ui->list.marks && ui->list.count) {
    memset(ui->list.marks, 0, (size_t)ui->list.count);
  }
}

void ctui_wm_mail_act_mark_extend(MAIL_UI *ui, int dir) {
  ctui_wm_mail_rd_list_fit(ui);
  int to = ui->list.selected + dir;

  if (!ui->list.marks || to < 0 || to >= ui->list.count) {
    return;
  }

  ui->list.marks[ui->list.selected] = 1;
  ui->list.marks[to] = 1;
  ctui_table_select(&ui->list, to);
}

/* --- flags --- */

void ctui_wm_mail_act_flag(MAIL_UI *ui, unsigned bit) {
  int count;
  TGT *target = targets(ui, &count);

  if (!target) {
    return;
  }

  /* on, unless every one known has it already */
  int add = 0;
  int known = 0;

  for (int i = 0; i < count; i++) {
    known += target[i].known;
    add |= target[i].known && !(target[i].flags & bit);
  }

  add |= !known;
  for (int i = 0; i < count;) {
    int j = group_end(target, count, i);
    unsigned *number;
    char *set = uid_set(target, i, j, &number);

    if (set) {
      free(number);
      CTUI_WM_MAIL_REQ request = {.kind = CTUI_WM_MAIL_REQ_STORE,
                                  .id = ui->gen,
                                  .add = add,
                                  .set = set};

      snprintf(request.flags, sizeof request.flags, "%s",
               bit == CTUI_WM_MAIL_SEEN ? "\\Seen" : "\\Flagged");
      snprintf(request.mailbox, sizeof request.mailbox, "%s", target[i].box);
      ctui_wm_mail_rd_ask(ui, ui->cur, &request);
    }

    for (int k = i; k < j; k++) {
      if (target[k].known) {
        ctui_wm_mail_rd_set_flags(ui, target[k].box, target[k].uid,
                                  add ? target[k].flags | bit
                                      : target[k].flags & ~bit);
      }
    }

    i = j;
  }

  const char *what = bit == CTUI_WM_MAIL_SEEN ? (add ? "read" : "unread")
                     : add                    ? "flagged"
                                              : "not flagged";
  if (count == 1) {
    ctui_wm_mail_rd_status(ui, 0, "marked %s", what);
  }

  else {
    ctui_wm_mail_rd_status(ui, 0, "%d messages marked %s", count, what);
  }

  free(target);
}

/* --- moves --- */

/* a move or a delete on its way: what to put back if it fails */
typedef MAIL_ACT ACT;

/* moves done, newest last, for z */
typedef MAIL_UNDO UNDO;

static void act_free(ACT *act) {
  free(act->uids);
  free(act->hits);
  free(act->hit_box);
  free(act->u_src);
  free(act->u_dst);
  memset(act, 0, sizeof *act);
}

static void undo_free(UNDO *undo) {
  free(undo->src);
  free(undo->dst);
  free(undo->hits);
  free(undo->hit_box);
  memset(undo, 0, sizeof *undo);
}

static void undo_push(MAIL_UI *ui, UNDO *undo) {
  if (ui->nundo == UNDO_KEPT) {
    undo_free(&ui->undo[0]);
    memmove(&ui->undo[0], &ui->undo[1], (UNDO_KEPT - 1) * sizeof *ui->undo);
    ui->nundo--;
  }

  ui->undo[ui->nundo++] = *undo;
}

static const CTUI_WM_MAIL_FOLDER *special(MAIL_UI *ui, int acc, int kind) {
  if (acc < 0) {
    return NULL;
  }

  for (int i = 0; i < ui->acc[acc].nfolders; i++) {
    const CTUI_WM_MAIL_FOLDER *folder = &ui->acc[acc].folders[i];
    if (folder->special == kind && !folder->noselect) {
      return folder;
    }
  }

  return NULL;
}

static const char *label_of(MAIL_UI *ui, const char *box) {
  const CTUI_WM_MAIL_FOLDER *folder = ctui_wm_mail_rd_folder(ui, ui->cur, box);
  return folder ? folder->label : box;
}

/* the hits of box's uids[0..count) copied out (with their mailbox names) */
static void take_hits(MAIL_UI *ui, ACT *act, const char *box,
                      const unsigned *uids, int count) {
  if (!ui->search) {
    return;
  }

  for (int i = 0; i < count; i++) {
    int h = ctui_wm_mail_rd_search_find(ui, box, uids[i]);
    if (h < 0) {
      continue;
    }

    HIT *hit = realloc(act->hits, (size_t)(act->nhits + 1) * sizeof *hit);
    char (*hit_box)[512] =
        realloc(act->hit_box, (size_t)(act->nhits + 1) * sizeof *hit_box);

    if (hit) {
      act->hits = hit;
    }

    if (hit_box) {
      act->hit_box = hit_box;
    }

    if (!hit || !hit_box) {
      return;
    }

    act->hits[act->nhits] = ui->hits[h];
    snprintf(act->hit_box[act->nhits], sizeof *act->hit_box, "%s", box);
    act->nhits++;
  }
}

/* hits back in the list, their UIDs mapped through from[i] -> to[i]
 * (NULL: as they were) */
static void put_hits(MAIL_UI *ui, HIT *hits, char (*boxes)[512], int count,
                     const unsigned *from, const unsigned *to, int nmap) {
  if (!ui->search || !count) {
    return;
  }

  HIT *h = malloc((size_t)count * sizeof *h);
  int slot = 0;

  for (int i = 0; h && i < count; i++) {
    int box = ctui_wm_mail_rd_search_box(ui, boxes[i]);
    if (box < 0) {
      continue;
    }

    h[slot] = hits[i];
    h[slot].box = box;

    if (from) {
      int found = 0;
      for (int j = 0; j < nmap; j++) {
        if (from[j] == hits[i].m.uid) {
          h[slot].m.uid = to[j];
          found = 1;
          break;
        }
      }

      if (!found) {
        continue;
      }
    }

    slot++;
  }

  ctui_wm_mail_rd_search_put(ui, h, slot);
  free(h);
}

/* the counts of a folder a move added `added` messages to (`unseen` of them
 * unread) */
static void counts_add(MAIL_UI *ui, const char *box, int added,
                       long long unseen) {
  if (!strcmp(box, ui->box)) {
    return; /* the open one's come with its resync */
  }

  CTUI_WM_MAIL_FOLDER *folder =
      (CTUI_WM_MAIL_FOLDER *)ctui_wm_mail_rd_folder(ui, ui->cur, box);
  if (!folder) {
    return;
  }

  if (folder->messages >= 0) {
    folder->messages =
        folder->messages + added < 0 ? 0 : folder->messages + added;
  }

  if (folder->unseen >= 0) {
    folder->unseen = folder->unseen + unseen < 0 ? 0 : folder->unseen + unseen;
  }
}

static ACT *act_new(MAIL_UI *ui) {
  if (ui->nacts == ACTS_MAX) {
    ctui_wm_mail_rd_status(ui, 1, "too much on its way: wait a moment");
    return NULL;
  }

  ACT *act = &ui->acts[ui->nacts++];
  memset(act, 0, sizeof *act);
  act->id = ++ui->act_id;
  act->acc = ui->cur;

  return act;
}

/* after messages left: the open one's place taken by the next, if any */
static void view_follow(MAIL_UI *ui, int was_viewing, unsigned uid) {
  if (!was_viewing || !ui->view || ui->view_uid != uid) {
    return;
  }

  if (ctui_wm_mail_rd_search_find(ui, ui->view_box, uid) >= 0 ||
      (!ui->search && !strcmp(ui->view_box, ui->box) &&
       ctui_wm_mail_rd_row_uid(ui, ui->view_row) == uid)) {
    return; /* still there */
  }

  int rows = ctui_wm_mail_rd_rows(ui);
  if (ui->view_row >= 0 && ui->view_row < rows &&
      ctui_wm_mail_rd_row(ui, ui->view_row)) {
    ctui_wm_mail_rd_message_open(ui, ui->view_row);
  }

  else {
    ctui_wm_mail_rd_message_close(ui);
  }
}

/* target[i..j) (one mailbox) moved to dest (expunge: removed for good
 * instead): asked, and out of the list now */
static void send_move(MAIL_UI *ui, const TGT *target, int i, int j,
                      const char *dest, int expunge) {
  ACT *act = act_new(ui);
  if (!act) {
    return;
  }

  char *set = uid_set(target, i, j, &act->uids);
  if (!set) {
    ui->nacts--;
    return;
  }

  act->n = j - i;
  act->expunge = expunge;
  snprintf(act->box, sizeof act->box, "%s", target[i].box);
  snprintf(act->dest, sizeof act->dest, "%s", dest ? dest : "");

  for (int k = i; k < j; k++) {
    act->unseen += target[k].known && !(target[k].flags & CTUI_WM_MAIL_SEEN);
  }

  take_hits(ui, act, act->box, act->uids, act->n);
  CTUI_WM_MAIL_REQ request = {.kind = expunge ? CTUI_WM_MAIL_REQ_EXPUNGE
                                              : CTUI_WM_MAIL_REQ_MOVE,
                              .id = act->id,
                              .set = set};

  snprintf(request.mailbox, sizeof request.mailbox, "%s", act->box);
  snprintf(request.dest, sizeof request.dest, "%s", act->dest);
  ctui_wm_mail_rd_ask(ui, ui->cur, &request);
  ctui_wm_mail_rd_drop(ui, act->box, act->uids, act->n);

  if (!expunge) {
    counts_add(ui, act->dest, act->n, act->unseen);
  }
}

/* target[0..count) moved to dest: each mailbox's own request (those already in
 * dest left alone) */
static void move_to(MAIL_UI *ui, TGT *target, int count, const char *dest) {
  int moved = 0;
  int viewing = ui->view;
  unsigned vuid = ui->view_uid;

  for (int i = 0; i < count;) {
    int j = group_end(target, count, i);
    if (strcmp(target[i].box, dest) != 0) {
      send_move(ui, target, i, j, dest, 0);
      moved += j - i;
    }

    i = j;
  }

  if (moved) {
    ctui_wm_mail_rd_status(ui, 0, "%d message%s to %s…", moved, plural(moved),
                           label_of(ui, dest));
  }

  else {
    ctui_wm_mail_rd_status(ui, 0, "already in %s", label_of(ui, dest));
  }

  view_follow(ui, viewing, vuid);
}

/* --- the question (deleting for good) and the folder picker --- */

/* `target`'s boxes copied into boxes (they point into the list's, which
 * change) */
static int hold(TGT **target, int count, char (**boxes)[512]) {
  *boxes = malloc((size_t)(count ? count : 1) * sizeof **boxes);
  if (!*boxes) {
    return -1;
  }

  for (int i = 0; i < count; i++) {
    snprintf((*boxes)[i], sizeof **boxes, "%s", (*target)[i].box);
    (*target)[i].box = (*boxes)[i];
  }

  return 0;
}

int ctui_wm_mail_act_busy(MAIL_UI *ui) { return ui->ask.asking || ui->pk.open; }

static void ask_close(MAIL_UI *ui) {
  free(ui->ask.t);
  free(ui->ask.boxes);
  memset(&ui->ask, 0, sizeof ui->ask);
}

static void pick_close(MAIL_UI *ui) {
  free(ui->pk.t);
  free(ui->pk.boxes);
  free(ui->pk.rows);
  free(ui->pk.paths);
  ui->pk.t = NULL;
  ui->pk.boxes = NULL;
  ui->pk.rows = NULL;
  ui->pk.paths = NULL;
  ui->pk.open = 0;
}

static void pick_filter(MAIL_UI *ui) {
  const ACCT *account = &ui->acc[ui->cur];
  ui->pk.nrows = 0;
  char want[256];
  size_t want_len = 0;

  for (const char *c = ui->pk.buf; *c && want_len + 1 < sizeof want; c++) {
    want[want_len++] = (char)tolower((unsigned char)*c);
  }

  want[want_len] = '\0';
  for (int i = 0; i < account->nfolders && i < ui->pk.npaths; i++) {
    if (account->folders[i].noselect) {
      continue;
    }

    char low[512];
    size_t slot = 0;

    for (const char *c = ui->pk.paths[i]; *c && slot + 1 < sizeof low; c++) {
      low[slot++] = (char)tolower((unsigned char)*c);
    }

    low[slot] = '\0';
    if (!want_len || strstr(low, want)) {
      ui->pk.rows[ui->pk.nrows++] = i;
    }
  }

  if (ui->pk.sel >= ui->pk.nrows) {
    ui->pk.sel = ui->pk.nrows ? ui->pk.nrows - 1 : 0;
  }
}

static void pick_open(MAIL_UI *ui, TGT *target, int count) {
  const ACCT *account = &ui->acc[ui->cur];
  pick_close(ui);
  ui->pk.rows =
      malloc((size_t)(account->nfolders ? account->nfolders : 1) * sizeof(int));
  ui->pk.paths = malloc((size_t)(account->nfolders ? account->nfolders : 1) *
                        sizeof *ui->pk.paths);

  if (!ui->pk.rows || !ui->pk.paths ||
      hold(&target, count, &ui->pk.boxes) != 0) {
    free(target);
    pick_close(ui);
    return;
  }

  ui->pk.npaths = account->nfolders;
  for (int i = 0; i < account->nfolders; i++) {
    const CTUI_WM_MAIL_FOLDER *folder = &account->folders[i];
    CTUI_BUF buf = {0};

    if (folder->special == CTUI_WM_MAIL_F_INBOX) {
      ctui_buf_add(&buf, "Inbox", 5);
    }

    else {
      ctui_wm_mail_mutf7(folder->name, &buf);
    }

    /* the levels shown as a › b */
    size_t off = 0;
    for (size_t k = 0; buf.s && k < buf.len && off + 6 < sizeof *ui->pk.paths;
         k++) {
      if (folder->delim && buf.s[k] == folder->delim) {
        memcpy(ui->pk.paths[i] + off, " \xe2\x80\xba ", 5);
        off += 5;
      }

      else {
        ui->pk.paths[i][off++] = buf.s[k];
      }
    }

    ui->pk.paths[i][off] = '\0';
    free(buf.s);
  }

  ui->pk.t = target;
  ui->pk.n = count;
  ui->pk.buf[0] = '\0';
  ui->pk.e = (CTUI_ENTRY){.buf = ui->pk.buf,
                          .cap = sizeof ui->pk.buf,
                          .style = &ui->sh->style,
                          .placeholder = "type to narrow the list"};
  ui->pk.sel = ui->pk.top = 0;
  ui->pk.open = 1;
  pick_filter(ui);
}

static void pick_done(MAIL_UI *ui, int row) {
  if (row < 0 || row >= ui->pk.nrows) {
    return;
  }

  char dest[512];
  snprintf(dest, sizeof dest, "%s",
           ui->acc[ui->cur].folders[ui->pk.rows[row]].name);
  TGT *target = ui->pk.t;
  char (*boxes)[512] = ui->pk.boxes;
  int count = ui->pk.n;

  ui->pk.t = NULL;
  ui->pk.boxes = NULL;
  pick_close(ui);
  move_to(ui, target, count, dest);
  ctui_wm_mail_act_mark_clear(ui);
  free(target);
  free(boxes);
}

void ctui_wm_mail_act_move(MAIL_UI *ui, int kind) {
  if (ui->cur < 0) {
    return;
  }

  int count;
  TGT *target = targets(ui, &count);

  if (!target) {
    return;
  }

  if (kind == ACT_PICK) {
    pick_open(ui, target, count);
    return;
  }

  const CTUI_WM_MAIL_FOLDER *dest = NULL;
  if (kind == ACT_ARCHIVE) {
    dest = special(ui, ui->cur, CTUI_WM_MAIL_F_ARCHIVE);
    if (!dest) {
      dest = special(ui, ui->cur,
                     CTUI_WM_MAIL_F_ALL); /* Gmail: out of the Inbox */
    }

    if (!dest) {
      ctui_wm_mail_rd_status(ui, 1,
                             "%s has no Archive folder (m moves anywhere)",
                             ui->acc[ui->cur].a->name);
      free(target);
      return;
    }

    move_to(ui, target, count, dest->name);
  }

  else if (kind == ACT_JUNK) {
    const CTUI_WM_MAIL_FOLDER *junk = special(ui, ui->cur, CTUI_WM_MAIL_F_JUNK);
    const CTUI_WM_MAIL_FOLDER *inbox =
        special(ui, ui->cur, CTUI_WM_MAIL_F_INBOX);

    if (!junk) {
      ctui_wm_mail_rd_status(ui, 1, "%s has no Junk folder",
                             ui->acc[ui->cur].a->name);
      free(target);
      return;
    }

    /* in Junk already: back to the Inbox ("not junk") */
    int moved = 0;
    int back = 0;

    for (int i = 0; i < count; i++) {
      if (!strcmp(target[i].box, junk->name)) {
        back++;
      }
    }

    if (back && inbox) {
      TGT *tgt = malloc((size_t)back * sizeof *tgt);
      if (tgt) {
        for (int i = 0; i < count; i++) {
          if (!strcmp(target[i].box, junk->name)) {
            tgt[moved++] = target[i];
          }
        }

        move_to(ui, tgt, moved, inbox->name);
        free(tgt);
      }
    }

    if (back < count) {
      moved = 0;
      for (int i = 0; i < count; i++) {
        if (strcmp(target[i].box, junk->name) != 0) {
          target[moved++] = target[i];
        }
      }

      move_to(ui, target, moved, junk->name);
    }
  }

  else {
    const CTUI_WM_MAIL_FOLDER *trash =
        special(ui, ui->cur, CTUI_WM_MAIL_F_TRASH);
    int moved = 0;
    int gone = 0;

    for (int i = 0; i < count; i++) {
      gone += !trash || !strcmp(target[i].box, trash->name);
    }

    if (trash && gone < count) {
      TGT *targets_kept = malloc((size_t)count * sizeof *targets_kept);
      for (int i = 0; targets_kept && i < count; i++) {
        if (strcmp(target[i].box, trash->name) != 0) {
          targets_kept[moved++] = target[i];
        }
      }

      if (targets_kept) {
        move_to(ui, targets_kept, moved, trash->name);
      }

      free(targets_kept);
    }

    if (gone) {
      /* the ones in Trash (or all, without one) go for good: asked */
      moved = 0;
      for (int i = 0; i < count; i++) {
        if (!trash || !strcmp(target[i].box, trash->name)) {
          target[moved++] = target[i];
        }
      }

      ask_close(ui);
      if (hold(&target, moved, &ui->ask.boxes) != 0) {
        free(target);
        return;
      }

      ui->ask.t = target;
      ui->ask.n = moved;
      ui->ask.asking = 1;
      char *text = ui->ask.text;

      snprintf(text, sizeof ui->ask.text,
               "%d message%s %s deleted for good: this can't be undone.", moved,
               plural(moved), trash ? "in Trash will be" : "will be");
      ui->dlg = (CTUI_DIALOG){.open = 1,
                              .title = "Delete for good?",
                              .text = text,
                              .buttons = {"Delete", "Keep"},
                              .button_count = 2,
                              .focus = 1,
                              .progress = -1,
                              .width = 52,
                              .style = &ui->sh->style};
      ctui_wm_mail_act_mark_clear(ui);

      return;
    }
  }

  ctui_wm_mail_act_mark_clear(ui);
  free(target);
}

static void ask_done(MAIL_UI *ui, int yes) {
  if (yes && ui->ask.n) {
    int viewing = ui->view;
    unsigned vuid = ui->view_uid;

    for (int i = 0; i < ui->ask.n;) {
      int j = group_end(ui->ask.t, ui->ask.n, i);
      send_move(ui, ui->ask.t, i, j, NULL, 1);
      i = j;
    }

    ctui_wm_mail_rd_status(ui, 0, "deleting %d message%s…", ui->ask.n,
                           plural(ui->ask.n));
    view_follow(ui, viewing, vuid);
  }

  ask_close(ui);
}

/* --- undo --- */

void ctui_wm_mail_act_undo(MAIL_UI *ui) {
  if (!ui->nundo) {
    ctui_wm_mail_rd_status(ui, 0, "nothing to undo");
    return;
  }

  UNDO *undo = &ui->undo[ui->nundo - 1];
  if (undo->acc != ui->cur) {
    ctui_wm_mail_rd_status(ui, 0,
                           "the last move was in %s: open one of its "
                           "folders to undo it",
                           ui->acc[undo->acc].a->name);
    return;
  }

  ACT *act = act_new(ui);
  if (!act) {
    return;
  }

  CTUI_BUF set = {0};
  unsigned *dst = malloc((size_t)undo->n * sizeof *dst);

  if (!dst) {
    ui->nacts--;
    return;
  }

  memcpy(dst, undo->dst, (size_t)undo->n * sizeof *dst);
  /* sets are ascending: dst sorted, src follows it */
  ctui_wm_imap_set_of(&set, dst, undo->n);

  if (!set.s) {
    free(dst);
    ui->nacts--;
    return;
  }

  act->undo = 1;
  snprintf(act->box, sizeof act->box, "%s", undo->dest);
  snprintf(act->dest, sizeof act->dest, "%s", undo->box);
  act->uids = dst;
  act->n = undo->n;
  /* the entry moves into the action: back on the stack if it fails */
  act->u_src = undo->src;
  act->u_dst = undo->dst;
  act->u_n = undo->n;
  act->u_validity = undo->validity;
  act->hits = undo->hits;
  act->hit_box = undo->hit_box;
  act->nhits = undo->nhits;
  act->unseen = undo->unseen;
  memset(undo, 0, sizeof *undo);
  ui->nundo--;
  CTUI_WM_MAIL_REQ request = {
      .kind = CTUI_WM_MAIL_REQ_MOVE, .id = act->id, .set = set.s};

  snprintf(request.mailbox, sizeof request.mailbox, "%s", act->box);
  snprintf(request.dest, sizeof request.dest, "%s", act->dest);
  ctui_wm_mail_rd_ask(ui, ui->cur, &request);
  ctui_wm_mail_rd_drop(ui, act->box, act->uids, act->n);
  counts_add(ui, act->box, 0, -act->unseen);
  counts_add(ui, act->dest, act->n, act->unseen);
  ctui_wm_mail_rd_status(ui, 0, "putting %d message%s back in %s…", act->n,
                         plural(act->n), label_of(ui, act->dest));
}

/* --- the answers --- */

void ctui_wm_mail_act_event(MAIL_UI *ui, CTUI_WM_MAIL_EV *event) {
  int i = 0;
  while (i < ui->nacts && ui->acts[i].id != event->id) {
    i++;
  }

  if (i == ui->nacts) {
    return;
  }

  ACT act = ui->acts[i];
  memmove(&ui->acts[i], &ui->acts[i + 1],
          (size_t)(ui->nacts - i - 1) * sizeof act);
  ui->nacts--;
  int same = act.acc == ui->cur;

  if (event->kind == CTUI_WM_MAIL_EV_ERROR) {
    if (act.undo) {
      /* the entry back on the stack */
      UNDO undo = {.acc = act.acc,
                   .validity = act.u_validity,
                   .src = act.u_src,
                   .dst = act.u_dst,
                   .n = act.u_n,
                   .hits = act.hits,
                   .hit_box = act.hit_box,
                   .nhits = act.nhits,
                   .unseen = act.unseen};
      snprintf(undo.box, sizeof undo.box, "%s", act.dest);
      snprintf(undo.dest, sizeof undo.dest, "%s", act.box);
      act.u_src = act.u_dst = NULL;
      act.hits = NULL;
      act.hit_box = NULL;
      undo_push(ui, &undo);
      ctui_wm_mail_rd_status(ui, 1, "not put back: %s", event->err);
    }

    else {
      ctui_wm_mail_rd_status(ui, 1, "%s: %s",
                             act.expunge ? "not deleted" : "not moved",
                             event->err);
      if (same) {
        put_hits(ui, act.hits, act.hit_box, act.nhits, NULL, NULL, 0);
      }
    }

    if (same) {
      if (!act.expunge) {
        counts_add(ui, act.dest, -act.n, -act.unseen);
      }

      counts_add(ui, act.box, act.n, act.unseen); /* back where they were */
      ctui_wm_mail_rd_resync(ui);
    }

    act_free(&act);
    return;
  }

  if (act.expunge) {
    ctui_wm_mail_rd_status(ui, 0, "%d message%s deleted for good", act.n,
                           plural(act.n));
    act_free(&act);
    return;
  }

  if (act.undo) {
    /* the hits back, their UIDs followed: first move src -> dst, now dst
     * -> the new ones */
    if (same && event->nuids) {
      unsigned *now = malloc((size_t)act.u_n * sizeof *now);
      for (int j = 0; now && j < act.u_n; j++) {
        now[j] = 0;
        for (int msg_at = 0; msg_at < event->nuids; msg_at++) {
          if (event->uids[msg_at] == act.u_dst[j]) {
            now[j] = event->dst[msg_at];
            break;
          }
        }
      }

      if (now) {
        put_hits(ui, act.hits, act.hit_box, act.nhits, act.u_src, now, act.u_n);
      }

      free(now);
    }

    ctui_wm_mail_rd_status(ui, 0, "%d message%s back in %s", act.n,
                           plural(act.n),
                           same ? label_of(ui, act.dest) : act.dest);
    act_free(&act);
    return;
  }

  if (event->nuids > 0) {
    UNDO undo = {.acc = act.acc,
                 .validity = event->uidvalidity,
                 .src = event->uids,
                 .dst = event->dst,
                 .n = event->nuids,
                 .hits = act.hits,
                 .hit_box = act.hit_box,
                 .nhits = act.nhits,
                 .unseen = act.unseen};
    snprintf(undo.box, sizeof undo.box, "%s", act.box);
    snprintf(undo.dest, sizeof undo.dest, "%s", act.dest);
    event->uids = event->dst = NULL;
    act.hits = NULL;
    act.hit_box = NULL;
    undo_push(ui, &undo);
    ctui_wm_mail_rd_status(ui, 0, "%d message%s moved to %s \xc2\xb7 z undoes",
                           act.n, plural(act.n),
                           same ? label_of(ui, act.dest) : act.dest);
  }

  else {
    ctui_wm_mail_rd_status(ui, 0,
                           "%d message%s moved to %s (the server doesn't say "
                           "where: no undo)",
                           act.n, plural(act.n),
                           same ? label_of(ui, act.dest) : act.dest);
  }

  act_free(&act);
}

/* --- the picker, drawn and driven --- */

void ctui_wm_mail_act_pick_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

void ctui_wm_mail_act_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  MAIL_UI *ui = self->widget_data;
  if (!ui->pk.open || self->w < 20 || self->h < 8) {
    return;
  }

  const CTUI_STYLE *style = &ui->sh->style;
  int inner_w = self->w - 8 > 60 ? 60 : self->w - 8;
  int list = ui->pk.nrows > 3 ? ui->pk.nrows : 3;
  int h = 4 + list; /* frame, the line to type into, a gap, the list */

  if (h > self->h - 4) {
    h = self->h - 4;
  }

  int w = inner_w + 4;
  int x = (self->w - w) / 2;
  int y = (self->h - h) / 2;

  ui->pk.x = x;
  ui->pk.y = y;
  ui->pk.w = w;
  ui->pk.h = h;
  char text[128];

  snprintf(text, sizeof text, "Move %d message%s to", ui->pk.n,
           plural(ui->pk.n));
  ctui_wm_appshell_box(ui->sh, self, comp, y, x, w, h, text, NULL);
  ctui_entry_draw(self, comp, y + 1, x + 2, inner_w, &ui->pk.e, 1);
  ui->pk.page = h - 4;

  if (ui->pk.sel < ui->pk.top) {
    ui->pk.top = ui->pk.sel;
  }

  else if (ui->pk.sel >= ui->pk.top + ui->pk.page) {
    ui->pk.top = ui->pk.sel - ui->pk.page + 1;
  }

  if (!ui->pk.nrows) {
    ctui_widget_puts(self, comp, y + 3, x + 2, "no folder by that name",
                     style->dim_fg, style->bg);
    return;
  }

  /* in the look the folders in a list box, a column in from the frame */
  int boxed =
      ctui_wm_appshell_listbox(self, y + 3, x + 1, inner_w + 2, ui->pk.page);
  for (int r = 0; r < ui->pk.page && ui->pk.top + r < ui->pk.nrows; r++) {
    int i = ui->pk.top + r;
    ctui_wm_appshell_list_row(ui->sh, self, comp, y + 3 + r, x + 1 + boxed,
                              inner_w + 2 - 2 * boxed,
                              ui->pk.paths[ui->pk.rows[i]], i == ui->pk.sel);
  }
}

static int pick_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int page = ui->pk.page > 1 ? ui->pk.page - 1 : 1;
  switch (keypress->type) {
  case CTUI_KEY_ESC:
    pick_close(ui);
    ctui_wm_mail_rd_status(ui, 0, "not moved");
    return 1;
  case CTUI_KEY_ENTER:
    pick_done(ui, ui->pk.sel);
    return 1;
  case CTUI_KEY_UP:
    ui->pk.sel = ui->pk.sel > 0 ? ui->pk.sel - 1 : 0;
    return 1;
  case CTUI_KEY_DOWN:
    ui->pk.sel = ui->pk.sel + 1 < ui->pk.nrows ? ui->pk.sel + 1 : ui->pk.sel;
    return 1;
  case CTUI_KEY_PGUP:
    ui->pk.sel = ui->pk.sel > page ? ui->pk.sel - page : 0;
    return 1;
  case CTUI_KEY_PGDN:
    ui->pk.sel = ui->pk.sel + page < ui->pk.nrows ? ui->pk.sel + page
                 : ui->pk.nrows                   ? ui->pk.nrows - 1
                                                  : 0;
    return 1;
  default:
    if (ctui_entry_key(&ui->pk.e, keypress)) {
      ui->pk.sel = ui->pk.top = 0;
      pick_filter(ui);
    }

    return 1;
  }
}

int ctui_wm_mail_act_key(MAIL_UI *ui,
                         const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (ui->ask.asking) {
    int result = ctui_dialog_key(&ui->dlg, keypress);
    if (result == CTUI_DIALOG_CHOSEN || result == CTUI_DIALOG_CANCEL) {
      ask_done(ui, result == CTUI_DIALOG_CHOSEN && ui->dlg.focus == 0);
    }

    return 1;
  }

  return ui->pk.open ? pick_key(ui, keypress) : 0;
}

int ctui_wm_mail_act_mouse(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (ui->ask.asking) {
    int result = ctui_dialog_mouse(&ui->dlg, mouse);
    if (result == CTUI_DIALOG_CHOSEN || result == CTUI_DIALOG_CANCEL) {
      ask_done(ui, result == CTUI_DIALOG_CHOSEN && ui->dlg.focus == 0);
    }

    return 1;
  }

  if (!ui->pk.open) {
    return 0;
  }

  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    int step = mouse->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
    ui->pk.sel += step;
    ui->pk.sel = ui->pk.sel >= ui->pk.nrows ? ui->pk.nrows - 1 : ui->pk.sel;
    ui->pk.sel = ui->pk.sel < 0 ? 0 : ui->pk.sel;

    return 1;
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 1;
  }

  int row_at = mouse->row - ui->pick_w.y - ui->pk.y - 3;
  int col_at = mouse->col - ui->pick_w.x - ui->pk.x;

  if (mouse->row - ui->pick_w.y < ui->pk.y ||
      mouse->row - ui->pick_w.y >= ui->pk.y + ui->pk.h || col_at < 0 ||
      col_at >= ui->pk.w) {
    pick_close(ui); /* a click beside the box */
    ctui_wm_mail_rd_status(ui, 0, "not moved");
    return 1;
  }

  if (row_at == -2) {
    ctui_entry_click(&ui->pk.e, col_at - 2);
  }

  else if (row_at >= 0 && row_at < ui->pk.page &&
           ui->pk.top + row_at < ui->pk.nrows) {
    pick_done(ui, ui->pk.top + row_at);
  }

  return 1;
}
