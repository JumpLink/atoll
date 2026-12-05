/* Call recordings' files: the folder they go into and their names. Shared by the service, which writes them, and
 * the app's Settings, which shows the folder.
 *
 * The folder is LineageOS Dialer's, "Recordings/Call recordings" on the phone's storage, here in the home folder,
 * unless the "recordings-folder" setting names another. A file is named as Lineage names it, the other side then
 * the date and time to the millisecond (<number>_<yyMMdd_HHmmssSSS>), with the contact's name in place of the
 * number when the caller is a contact. Recordings are Ogg Opus (.opus). */
#pragma once

#include <gio/gio.h>

#define CALL_RECORDING_EXTENSION ".opus"

/* the default folder: ~/Recordings/Call recordings */
char *call_recording_default_folder (void);

/* the folder the "recordings-folder" key of @settings (vibeos.Dialer) names, or the default when it is empty */
char *call_recording_folder (GSettings *settings);

/* @folder as the Settings row shows it: in the home folder "Home/Recordings/Call recordings", elsewhere the path */
char *call_recording_folder_display (const char *folder);

/* the file name for a recording of a call with @party (the contact's name or the number; NULL or "" for none,
 * "unknown") that started at @when: "Anna Schmidt_261124_140322123.opus". What a file name cannot hold here or on
 * a memory card (/ \ : * ? " < > | and control characters) becomes "_", and a long name is cut short */
char *call_recording_file_name (const char *party, GDateTime *when);

/* when the recording a file is named for started (its name's date and time, local), in Unix ms; 0 for a name that is
 * not a recording's ("<party>_<yyMMdd_HHmmssSSS>.opus") */
gint64 call_recording_time (const char *file_name);

/* of a call's recordings (more than one when Record was tapped again), the one to play: the longest whose file is
 * there; NULL for none */
char *call_recording_longest (const char * const *paths, guint n_paths);

/* each call in @entries (CallLogEntry, newest first, as call_log_list has them) with the recording to play, the
 * path of its file, or NULL: the one the service kept with the call while its file is there (a recording the user
 * deleted is no more), and for a call logged before the log kept them, the longest file in @folder made while it was
 * up: one that started after the call began, before it could have ended (its length after up to 3 min of ringing),
 * and before the next call began */
void call_recording_match (GPtrArray *entries, const char *folder);

/* the announcement "This call is now being recorded" (call-recording-<language>.opus in vibeos-dialer/sounds) in
 * the first of @languages (g_get_language_names: "fr_FR.UTF-8", "fr_FR", "fr", "C") it is there in, under the first
 * of @data_dirs that has it; else the English one; NULL when there is none */
char *call_recording_announcement (const char * const *languages, const char * const *data_dirs);
