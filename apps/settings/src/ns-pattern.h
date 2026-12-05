/* "Set pattern" / "Set PIN": the new unlock pattern or PIN becomes the user's password (see ns-pattern.c).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <gtk/gtk.h>

/* ok: the pattern (or PIN) was confirmed and is now the user's password */
typedef void (*NsPatternDone) (gboolean ok, gpointer user_data);

void ns_pattern_dialog_present (GtkWidget *parent, gboolean pin, NsPatternDone callback, gpointer user_data);

/* Swipe: the current PIN or pattern, and the screen lock is Swipe (ok); the password stays as it is */
void ns_pattern_dialog_present_swipe (GtkWidget *parent, NsPatternDone callback, gpointer user_data);

/* The screen lock is Swipe: 1 when the user is in the group vibeos-swipe, root's state (vibeos-set-screen-lock), 0 when
 * not, -1 when there is no such group (a system without it: vibeos.Shell lock-type is all there is). Whether the lock
 * screen asks for a secret follows this, never lock-type, which only says how it asks: the pattern or the PIN pad. */
#define NS_SWIPE_GROUP "vibeos-swipe"
/* root's record of each user's password form, as vibeos-set-own-password keeps it (FORM_DIR there) */
#define NS_SCREEN_LOCK_FORMS "/var/lib/vibeos/screen-lock"
int ns_screen_lock_swipe (void);
/* the password's form as root keeps it (vibeos-set-own-password, /var/lib/vibeos/screen-lock/USER): "pin", "pattern",
 * or NULL without that record; read again at each call */
const char *ns_screen_lock_form (void);
