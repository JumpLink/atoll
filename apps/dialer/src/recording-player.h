/* The player of a call's recording, from Recents and Call history: a dialog over the window that plays the file at once,
 * in the app's own process (GStreamer's playbin, to the sound server's default output, whichever that is now). It
 * shows who the call was with (as the entry shows them) and when, play and pause, a seek bar with the position and
 * the length, and Close. Closing it stops the playback; a call coming in, or one going on, pauses it. */
#pragma once

#include <gtk/gtk.h>

/* the recording at @path of the call with @title at @date (Unix ms), over the window @parent is in */
void recording_player_present (GtkWidget *parent, const char *title, gint64 date, const char *path);
