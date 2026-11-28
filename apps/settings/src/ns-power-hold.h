/* What holding the power key does: vibeos.Shell power-key-hold, which the shell reads at each press
 * (extension/keylaunch.js). The power menu, or Vibe, the digital assistant, which the shell takes only while Vibe is
 * installed; the power menu by default, and Vibe only when the user picks it. The page is Android 17's "Press & hold
 * power button" (System > Gestures, ns-buttons.c). */
#pragma once

#include <glib.h>

#define NS_HOLD_KEY        "power-key-hold"
#define NS_HOLD_POWER_MENU "power-menu"
#define NS_HOLD_VIBE       "vibe"
/* Vibe's desktop file, as the shell looks it up */
#define NS_HOLD_VIBE_APP   "vibeos.Agent.desktop"

/* the values the page offers, in its order (Android's: the assistant first), NULL-terminated; the shell's schema has
 * the same choices */
extern const char *const ns_hold_choices[];

/* what holding the key does now, as the shell sees it: the key's value, and whether Vibe is installed */
const char *ns_hold_in_effect (const char *value, gboolean vibe_installed);

/* what the Gestures row says under its title for what holding the key does now (translated) */
const char *ns_hold_summary (const char *in_effect);
