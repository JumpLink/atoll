/* What holding the power key does (ns-power-hold.h): the rule the shell follows (extension/keylaunch.js holdArmed),
 * for what the page marks and the Gestures row says. */
#include "ns-power-hold.h"

#include <glib/gi18n.h>

const char *const ns_hold_choices[] = { NS_HOLD_VIBE, NS_HOLD_POWER_MENU, NULL };

const char *
ns_hold_in_effect (const char *value, gboolean vibe_installed)
{
  return vibe_installed && !g_strcmp0 (value, NS_HOLD_VIBE) ? NS_HOLD_VIBE : NS_HOLD_POWER_MENU;
}

/* Android's words (Settings power_menu_summary_long_press_for_assistant, ..._for_power_menu) */
const char *
ns_hold_summary (const char *in_effect)
{
  return !g_strcmp0 (in_effect, NS_HOLD_VIBE) ? _("Access digital assistant") : _("Access power menu");
}
