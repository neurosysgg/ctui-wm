#ifndef CTUI_WM_FEEDS_LISTS_H
#define CTUI_WM_FEEDS_LISTS_H

#include "store.h"

#include "json/buf.h"

/* A service's list kept subscribed (PLAN.md "Feed sources"): lists.json
 * in the state folder holds, per list, its service, kind and account
 * (svc.h), the folder its feeds go into, how its syncs went, and its
 * members: every feed the list has had. A sync adds new, flags gone: a
 * feed the list gained is subscribed; one it lost stays subscribed,
 * marked "no longer followed" (the feed's gone) for the user to remove by
 * hand; one the user unticked or removed is dismissed and never
 * subscribed again, whatever the list does. Written like the rest of the
 * state: under the folder's lock, reread first. */

/* a list is synced this often while it works (failures back off: 30 min
 * doubling up to this) */
#define CTUI_WM_FEEDS_LIST_EVERY (24 * 3600)

/* lists.json read again (another process wrote it): 0, or -1 with why */
int ctui_wm_feeds_lists_reload(CTUI_WM_FEEDS *feeds, char *err, size_t err_cap);

/* the list (service, kind, account), or -1 */
int ctui_wm_feeds_list_find(const CTUI_WM_FEEDS *feeds, const char *service,
                            const char *kind, const char *account);
/* what to call it: "GitHub starred: octocat" */
void ctui_wm_feeds_list_label(const CTUI_WM_FEEDS_LIST *list, char *out,
                              size_t cap);
/* members of `list` in state (CTUI_WM_FEEDS_FOLLOWED, ...) */
int ctui_wm_feeds_list_count(const CTUI_WM_FEEDS_LIST *list, int state);
/* seconds until `list` is due (<= 0: it is) */
long long ctui_wm_feeds_list_due_in(const CTUI_WM_FEEDS_LIST *list,
                                    long long now);

/* a list added, synced at now with follows follow[0..count): pick[k] (NULL:
 * all) whether follow[k] is wanted -- the others dismissed; the wanted ones
 * subscribed into folder (NULL: none). How many were subscribed, or -1 with
 * why in err (the list there already, ...) */
int ctui_wm_feeds_list_add(CTUI_WM_FEEDS *feeds, const char *service,
                           const char *kind, const char *account,
                           const char *folder,
                           const CTUI_WM_FEEDS_FOLLOW *follow, int count,
                           const unsigned char *pick, long long now, char *err,
                           size_t err_cap);

/* list i's sync at now: follows follow[0..count) (fail NULL), or it failed
 * (fail says why: noted, backed off). New members subscribed into its folder
 * (their names appended to names, ", " between, if names isn't NULL), members
 * no longer there marked gone. How many were subscribed; -1 for a failed
 * sync, or with why in err */
int ctui_wm_feeds_list_synced(CTUI_WM_FEEDS *feeds, int i,
                              const CTUI_WM_FEEDS_FOLLOW *follow, int count,
                              const char *fail, long long now, CTUI_BUF *names,
                              char *err, size_t err_cap);

/* list i no longer kept (its feeds stay subscribed): 0, or -1 */
int ctui_wm_feeds_list_remove(CTUI_WM_FEEDS *feeds, int i, char *err,
                              size_t err_cap);

#endif
