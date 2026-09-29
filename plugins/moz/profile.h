#ifndef CTUI_WM_MOZ_PROFILE_H
#define CTUI_WM_MOZ_PROFILE_H

#include <stddef.h>

/* The profile a Mozilla app uses, under its root (~/.thunderbird,
 * ~/.config/zen, ~/.mozilla/firefox): installs.ini's Default= (what the
 * installed app opens), else profiles.ini's [Install...] Default=, else
 * the [Profile...] marked Default=1, else the only one. Not simply the
 * Default=1 profile: that's often an unused one (notes/password-manager.md).
 * Its directory into out: 0, or -1 with why in err. */
int ctui_wm_moz_profile(const char *root, char *out, size_t cap, char *err,
                        size_t err_cap);

#endif
