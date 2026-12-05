/* SwUpdates: which installed apps the store has newer versions of.
 *
 * POST /updates/check (public: no account needed) gets every installed package and its version, and answers with the
 * store apps of them whose version for this architecture is newer, with sizes and release notes. Software asks when
 * it starts, when the installed list changes (an install or update finishes, apt ran), when the last check is an hour
 * old while it runs (looked at every ten minutes and when its window comes to the front) if the update setting allows
 * it (vibeos.Software update-mode: "wifi" only on an unmetered network, "always", "never"), and whenever the user
 * refreshes Mine. The count shows on the Mine tab. Without the window, `vibeos-software --check-updates` (sw-check.h)
 * asks from a timer and suggests the new ones in a notification.
 *
 * Software does not install updates by itself: Update and Update all on Mine do, through App Installer. After each
 * answer with app updates App Installer is asked to catch the package lists up with them (sw_check_refresh_sources):
 * the store can know a version before the lists do.
 *
 * The System update (VibeOS itself, docs/api.md §12.2) is kept apart from the apps' entries: sw_updates_get_system.
 * The packages it moves are not app updates; an app entry whose new version needs it carries "needs_system_update".
 * While it is being installed, the installed list changes all the time: nothing is asked until it ends. */
#pragma once

#include "sw-api.h"

G_BEGIN_DECLS

#define SW_TYPE_UPDATES (sw_updates_get_type ())
G_DECLARE_FINAL_TYPE (SwUpdates, sw_updates, SW, UPDATES, GObject)

SwUpdates  *sw_updates_get_default (void);

/* asks the store; `asked` is a user's refresh (it ignores the setting) */
void        sw_updates_check       (SwUpdates *self, gboolean asked);
/* the update entry of `package` (app, installed_version, version, download_size, installed_size, release), or NULL */
JsonObject *sw_updates_get         (SwUpdates *self, const char *package);
/* every app's entry, by app name (not the System update) */
GPtrArray  *sw_updates_list        (SwUpdates *self);
/* the System update's entry, or NULL */
JsonObject *sw_updates_get_system  (SwUpdates *self);
/* `package` is one the System update moves: updated with it, never on its own */
gboolean    sw_updates_in_system   (SwUpdates *self, const char *package);
/* the entry of `package` can be installed only once the System update is in */
gboolean    sw_updates_needs_system (SwUpdates *self, const char *package);
gboolean    sw_updates_is_checking (SwUpdates *self);
/* the last check's error, or NULL */
const SwApiError *sw_updates_get_error (SwUpdates *self);
/* a check has answered since Software started */
gboolean    sw_updates_has_checked (SwUpdates *self);
/* checks (if the setting allows) when the last check went out an hour ago or more, or never */
void        sw_updates_check_if_stale (SwUpdates *self);
/* Mine shows the updates: they count as suggested (sw-check.h), and the notification about them goes. When the
 * timer's check found more since this list came, it asks the store again instead, and the answer is marked when Mine
 * shows it. */
void        sw_updates_mark_seen   (SwUpdates *self);

/* Signals: "changed" () */

G_END_DECLS
