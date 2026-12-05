/* The phone's sounds: vibeos-sounds' ringtones, notification sounds and alarm sounds (LineageOS's, in
 * $XDG_DATA_DIRS/sounds/vibeos/{ringtones,notifications,alarms}), their names, LineageOS's defaults, and the file a
 * sound setting plays. GLib only, built into each app that needs it (the Phone, Messages, the Clock, Settings), as
 * vibeos-locale.c is.
 *
 * A sound's name is the one vibeos-sounds' index gives it (the file's TITLE tag, as Android shows it), else its file's
 * name without the extension. Lists are in Android's order: by name, ignoring case.
 *
 * A setting holds a sound file's URI, "" or "default" for the default, or the app's word for none. What it plays
 * (vibeos_sounds_resolve) is never a file that is not there: a sound that went missing plays the default, and a
 * default that is not installed the freedesktop sound theme's sound of that kind. */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef enum {
  VIBEOS_SOUND_RINGTONE,
  VIBEOS_SOUND_NOTIFICATION,
  VIBEOS_SOUND_ALARM,
} VibeosSoundKind;

typedef struct {
  char *uri;                    /* file:// */
  char *title;                  /* "Orion" */
} VibeosSound;

void        vibeos_sound_free (VibeosSound *sound);

/* every sound of @kind installed, as VibeosSound, in Android's order; a file name in two data dirs is the first's */
GPtrArray  *vibeos_sounds_list (VibeosSoundKind kind);
/* the name of the sound at @uri (any file: one of vibeos-sounds' by its index, another by its file name) */
char       *vibeos_sounds_title (const char *uri);
/* LineageOS's default's name, "Orion", "Argon" or "Hassium", whether or not it is installed */
const char *vibeos_sounds_default_title (VibeosSoundKind kind);
/* the default's file, as a URI, or NULL when vibeos-sounds is not installed */
char       *vibeos_sounds_default_uri (VibeosSoundKind kind);
/* the freedesktop sound theme's sound of that kind (phone-incoming-call, message-new-instant, alarm-clock-elapsed),
 * as a URI, or NULL when the theme is not installed */
char       *vibeos_sounds_theme_uri (VibeosSoundKind kind);
/* whether @uri is a file that is there */
gboolean    vibeos_sounds_exists (const char *uri);
/* What @setting plays, as a URI: NULL for @none (the setting's word for no sound; NULL when it has none) and when no
 * sound at all is installed; otherwise the setting's file when it is there, else the default, else the theme's. */
char       *vibeos_sounds_resolve (VibeosSoundKind kind, const char *setting, const char *none);

G_END_DECLS
