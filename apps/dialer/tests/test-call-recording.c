/* call-recording: the recordings' file names and the time read back from them, the default folder, how the folder
 * is shown, the settings (GSETTINGS_SCHEMA_DIR: the build's compiled schema; GSETTINGS_BACKEND=memory), and which
 * recording a call in the log plays */
#include "../src/call-recording.h"
#include "../src/call-log.h"

#include <glib/gstdio.h>
#include <string.h>

static GDateTime *
at (int hour, int minute, double seconds)
{
  g_autoptr(GTimeZone) tz = g_time_zone_new_identifier ("UTC");

  return g_date_time_new (tz, 2026, 11, 24, hour, minute, seconds);
}

static void
test_name (void)
{
  g_autoptr(GDateTime) when = at (14, 3, 22.123);
  g_autoptr(GDateTime) midnight = at (0, 0, 0);
  g_autofree char *contact = call_recording_file_name ("Anna Schmidt", when);
  g_autofree char *number = call_recording_file_name ("+447700900123", when);
  g_autofree char *zero = call_recording_file_name ("+447700900123", midnight);

  /* Lineage's order: the other side, then yyMMdd_HHmmssSSS */
  g_assert_cmpstr (contact, ==, "Anna Schmidt_261124_140322123.opus");
  g_assert_cmpstr (number, ==, "+447700900123_261124_140322123.opus");
  g_assert_cmpstr (zero, ==, "+447700900123_261124_000000000.opus");
}

static void
test_unknown (void)
{
  g_autoptr(GDateTime) when = at (9, 5, 7);
  g_autofree char *none = call_recording_file_name (NULL, when);
  g_autofree char *empty = call_recording_file_name ("", when);
  g_autofree char *dots = call_recording_file_name (" .. ", when);

  /* Lineage's word for a call with no number; nothing left after the cleaning is the same */
  g_assert_cmpstr (none, ==, "unknown_261124_090507000.opus");
  g_assert_cmpstr (empty, ==, "unknown_261124_090507000.opus");
  g_assert_cmpstr (dots, ==, "unknown_261124_090507000.opus");
}

static void
test_sanitized (void)
{
  g_autoptr(GDateTime) when = at (14, 3, 22);
  g_autofree char *slashes = call_recording_file_name ("../etc/passwd", when);
  g_autofree char *fat = call_recording_file_name ("A\\B:C*D?E\"F<G>H|I", when);
  g_autofree char *control = call_recording_file_name ("Line\none\ttab", when);
  g_autofree char *override = call_recording_file_name ("Evil" "\xe2\x80\xae" "gpj.exe", when);
  g_autofree char *hidden = call_recording_file_name (".hidden", when);
  g_autofree char *trailing = call_recording_file_name ("Dr. Who. ", when);
  g_autofree char *broken = call_recording_file_name ("caf\xc3", when);
  g_autofree char *unicode = call_recording_file_name ("Иван Петров", when);

  g_assert_cmpstr (slashes, ==, "_etc_passwd_261124_140322000.opus");
  g_assert_cmpstr (fat, ==, "A_B_C_D_E_F_G_H_I_261124_140322000.opus");
  g_assert_cmpstr (control, ==, "Line_one_tab_261124_140322000.opus");
  /* an invisible right-to-left override would make the name read "Evilexe.jpg" */
  g_assert_cmpstr (override, ==, "Evil_gpj.exe_261124_140322000.opus");
  g_assert_cmpstr (hidden, ==, "hidden_261124_140322000.opus");
  g_assert_cmpstr (trailing, ==, "Dr. Who_261124_140322000.opus");
  g_assert_true (g_utf8_validate (broken, -1, NULL));
  g_assert_true (g_str_has_prefix (broken, "caf"));
  g_assert_cmpstr (unicode, ==, "Иван Петров_261124_140322000.opus");
}

static void
test_long (void)
{
  g_autoptr(GDateTime) when = at (14, 3, 22);
  g_autoptr(GString) party = g_string_new (NULL);
  g_autofree char *name = NULL;
  const char *suffix = "_261124_140322000.opus";
  size_t part;

  /* two-byte letters, so a cut at a byte count lands inside one */
  for (int i = 0; i < 120; i++)
    g_string_append (party, "ä");
  name = call_recording_file_name (party->str, when);
  g_assert_true (g_utf8_validate (name, -1, NULL));
  g_assert_true (g_str_has_suffix (name, suffix));
  part = strlen (name) - strlen (suffix);
  g_assert_cmpuint (part, <=, 100);
  g_assert_cmpuint (part, ==, 100);     /* 50 whole letters */
  g_assert_cmpuint (strlen (name), <, 255);
}

static void
test_default_folder (void)
{
  g_autofree char *folder = call_recording_default_folder ();
  g_autofree char *expected = g_build_filename (g_get_home_dir (), "Recordings", "Call recordings", NULL);

  g_assert_cmpstr (folder, ==, expected);
}

static void
test_display (void)
{
  g_autofree char *standard = call_recording_default_folder ();
  g_autofree char *shown = call_recording_folder_display (standard);
  g_autofree char *home = call_recording_folder_display (g_get_home_dir ());
  g_autofree char *card = call_recording_folder_display ("/media/card/Calls");
  g_autofree char *beside = g_strconcat (g_get_home_dir (), "2/Calls", NULL);
  g_autofree char *beside_shown = call_recording_folder_display (beside);

  /* the home folder as Files names it (the tests run untranslated) */
  g_assert_cmpstr (shown, ==, "Home/Recordings/Call recordings");
  g_assert_cmpstr (home, ==, "Home");
  g_assert_cmpstr (card, ==, "/media/card/Calls");
  /* a folder whose name only starts like the home folder's is not in it */
  g_assert_cmpstr (beside_shown, ==, beside);
}

static void
test_settings (void)
{
  g_autoptr(GSettings) settings = g_settings_new ("vibeos.Dialer");
  g_autofree char *standard = call_recording_default_folder ();
  g_autofree char *folder = NULL, *relative = NULL, *chosen = NULL;

  /* off, announced, the default folder */
  g_assert_false (g_settings_get_boolean (settings, "record-calls"));
  g_assert_true (g_settings_get_boolean (settings, "announce-recording"));
  folder = call_recording_folder (settings);
  g_assert_cmpstr (folder, ==, standard);

  /* a relative path is not a folder the service can find: the default */
  g_settings_set_string (settings, "recordings-folder", "Calls");
  relative = call_recording_folder (settings);
  g_assert_cmpstr (relative, ==, standard);

  g_settings_set_string (settings, "recordings-folder", "/media/card/Calls");
  chosen = call_recording_folder (settings);
  g_assert_cmpstr (chosen, ==, "/media/card/Calls");
  g_settings_reset (settings, "recordings-folder");
}

/* the announcement in the first of the user's languages it is there in, else in English */
static void
test_announcement (void)
{
  g_autofree char *tmp = g_dir_make_tmp ("test-call-recording-XXXXXX", NULL);
  g_autofree char *empty = g_build_filename (tmp, "empty", NULL);
  g_autofree char *data = g_build_filename (tmp, "data", NULL);
  g_autofree char *app = g_build_filename (data, "vibeos-dialer", NULL);
  g_autofree char *sounds = g_build_filename (app, "sounds", NULL);
  const char *dirs[] = { empty, data, NULL };
  const char *none[] = { empty, NULL };
  const char *french[] = { "fr_FR.UTF-8", "fr_FR", "fr", "C", NULL };
  const char *dutch[] = { "nl_NL.UTF-8", "nl_NL", "nl", "C", NULL };
  const char *second[] = { "pt_BR.UTF-8@euro", "pt_BR", "pt", "de_DE", "de", "C", NULL };
  const char *posix[] = { "C", NULL };
  g_autofree char *fr = NULL, *nl = NULL, *de = NULL, *c = NULL, *gone = NULL;

  g_assert_no_errno (g_mkdir_with_parents (sounds, 0700));
  g_assert_no_errno (g_mkdir_with_parents (empty, 0700));
  for (const char **lang = (const char *[]) { "en", "de", "fr", NULL }; *lang; lang++)
    {
      g_autofree char *name = g_strdup_printf ("call-recording-%s.opus", *lang);
      g_autofree char *path = g_build_filename (sounds, name, NULL);

      g_assert_true (g_file_set_contents (path, "OggS", -1, NULL));
    }
  fr = call_recording_announcement (french, dirs);
  nl = call_recording_announcement (dutch, dirs);
  de = call_recording_announcement (second, dirs);
  c = call_recording_announcement (posix, dirs);
  gone = call_recording_announcement (french, none);
  g_assert_true (g_str_has_suffix (fr, "/data/vibeos-dialer/sounds/call-recording-fr.opus"));
  /* no Dutch one: English */
  g_assert_true (g_str_has_suffix (nl, "/call-recording-en.opus"));
  /* no Portuguese one: the user's next language, before English */
  g_assert_true (g_str_has_suffix (de, "/call-recording-de.opus"));
  g_assert_true (g_str_has_suffix (c, "/call-recording-en.opus"));
  g_assert_null (gone);
  for (const char **lang = (const char *[]) { "en", "de", "fr", NULL }; *lang; lang++)
    {
      g_autofree char *name = g_strdup_printf ("call-recording-%s.opus", *lang);
      g_autofree char *path = g_build_filename (sounds, name, NULL);

      g_unlink (path);
    }
  g_rmdir (sounds);
  g_rmdir (app);
  g_rmdir (data);
  g_rmdir (empty);
  g_rmdir (tmp);
}

/* the time a recording's file name carries, back: to the millisecond, in the local time it was written in */
static void
test_time (void)
{
  g_autoptr(GDateTime) when = g_date_time_new_local (2026, 12, 4, 22, 52, 2.335);
  g_autoptr(GDateTime) new_year = g_date_time_new_local (2027, 1, 1, 0, 0, 0);
  g_autofree char *name = call_recording_file_name ("Anna_Schmidt", when);
  g_autofree char *unknown = call_recording_file_name (NULL, new_year);

  g_assert_cmpint (call_recording_time (name), ==, g_date_time_to_unix_usec (when) / 1000);
  g_assert_cmpint (call_recording_time (unknown), ==, g_date_time_to_unix (new_year) * 1000);
  /* not a recording's */
  g_assert_cmpint (call_recording_time ("notes.txt"), ==, 0);
  g_assert_cmpint (call_recording_time ("_261204_225202335.opus"), ==, 0);
  g_assert_cmpint (call_recording_time ("a_261204_225202335.ogg"), ==, 0);
  g_assert_cmpint (call_recording_time ("a_261204-225202335.opus"), ==, 0);
  g_assert_cmpint (call_recording_time ("a_2612O4_225202335.opus"), ==, 0);
  g_assert_cmpint (call_recording_time ("a_261304_225202335.opus"), ==, 0);
}

/* a file of @size bytes in @folder, named as a recording of @party that started at @ms; its path */
static char *
recording_at (const char *folder, const char *party, gint64 ms, gsize size)
{
  g_autoptr(GDateTime) when = g_date_time_new_from_unix_local_usec (ms * 1000);
  g_autofree char *name = call_recording_file_name (party, when);
  g_autofree char *data = g_malloc0 (size);
  char *path = g_build_filename (folder, name, NULL);

  g_assert_true (g_file_set_contents (path, data, size, NULL));
  return path;
}

static CallLogEntry *
call (gint64 date, gint64 duration, CallType type, const char *recording)
{
  CallLogEntry *entry = g_new0 (CallLogEntry, 1);

  entry->number = g_strdup ("+447700900123");
  entry->date = date;
  entry->duration = duration;
  entry->type = type;
  entry->recording = g_strdup (recording);
  return entry;
}

static const char *
recording_of (GPtrArray *entries, guint i)
{
  return ((CallLogEntry *) entries->pdata[i])->recording;
}

/* the longest of a call's recordings whose file is there */
static void
test_longest (void)
{
  g_autofree char *folder = g_dir_make_tmp ("test-call-recording-XXXXXX", NULL);
  g_autofree char *short_one = recording_at (folder, "a", 1000, 10);
  g_autofree char *long_one = recording_at (folder, "a", 2000, 100);
  g_autofree char *gone = g_build_filename (folder, "a_261204_225202335.opus", NULL);
  const char *paths[] = { short_one, long_one, gone };
  g_autofree char *longest = call_recording_longest (paths, 3);
  g_autofree char *none = call_recording_longest (paths + 2, 1);
  g_autofree char *nothing = call_recording_longest (NULL, 0);

  g_assert_cmpstr (longest, ==, long_one);
  g_assert_null (none);
  g_assert_null (nothing);
  g_unlink (short_one);
  g_unlink (long_one);
  g_rmdir (folder);
}

/* each call in the log with the recording it plays: the one the service kept while it is there, and for a call
 * logged before that, the longest one made while it was up */
static void
test_match (void)
{
  g_autofree char *folder = g_dir_make_tmp ("test-call-recording-XXXXXX", NULL);
  gint64 t = 1796421600000;     /* 2026-12-04 22:00 UTC */
  g_autoptr(GPtrArray) entries = g_ptr_array_new_with_free_func ((GDestroyNotify) call_log_entry_free);
  g_autofree char *kept = recording_at (folder, "Anna", t + 305000, 300);
  g_autofree char *gone = g_build_filename (folder, "Anna_261204_220325000.opus", NULL);
  g_autofree char *after_kept = recording_at (folder, "Anna", t + 330000, 900);
  g_autofree char *short_one = recording_at (folder, "Ben", t + 105000, 500);
  g_autofree char *long_one = recording_at (folder, "Ben", t + 110000, 600);
  g_autofree char *first = recording_at (folder, "Cleo", t + 5000, 100);
  g_autofree char *rang_long = recording_at (folder, "Dan", t - 1000000 + 170000, 100);
  g_autofree char *too_late = recording_at (folder, "Dan", t - 2000000 + 10000 + 180000 + 5000, 100);
  g_autofree char *before_all = recording_at (folder, "Eve", t - 5000000, 100);
  g_autofree char *not_one = g_build_filename (folder, "notes.txt", NULL);

  g_assert_true (g_file_set_contents (not_one, "", 0, NULL));
  /* newest first, as the log lists them */
  g_ptr_array_add (entries, call (t + 600000, 0, CALL_TYPE_MISSED, NULL));
  g_ptr_array_add (entries, call (t + 300000, 60, CALL_TYPE_INCOMING, kept));
  g_ptr_array_add (entries, call (t + 200000, 30, CALL_TYPE_OUTGOING, gone));
  g_ptr_array_add (entries, call (t + 100000, 20, CALL_TYPE_OUTGOING, NULL));
  g_ptr_array_add (entries, call (t, 10, CALL_TYPE_INCOMING, NULL));
  g_ptr_array_add (entries, call (t - 1000000, 5, CALL_TYPE_INCOMING, NULL));
  g_ptr_array_add (entries, call (t - 2000000, 10, CALL_TYPE_OUTGOING, NULL));
  call_recording_match (entries, folder);

  /* a missed call has none */
  g_assert_null (recording_of (entries, 0));
  /* the one the service kept, not the longer one made later in the same call */
  g_assert_cmpstr (recording_of (entries, 1), ==, kept);
  /* the one kept was deleted: none, never another */
  g_assert_null (recording_of (entries, 2));
  /* two made in one call: the longest */
  g_assert_cmpstr (recording_of (entries, 3), ==, long_one);
  g_assert_cmpstr (recording_of (entries, 4), ==, first);
  /* one that rang for almost 3 min before it was answered */
  g_assert_cmpstr (recording_of (entries, 5), ==, rang_long);
  /* one made after the call could have ended */
  g_assert_null (recording_of (entries, 6));

  /* no folder: the kept ones still checked */
  g_ptr_array_set_size (entries, 0);
  g_ptr_array_add (entries, call (t + 300000, 60, CALL_TYPE_INCOMING, kept));
  g_ptr_array_add (entries, call (t + 200000, 30, CALL_TYPE_OUTGOING, gone));
  call_recording_match (entries, NULL);
  g_assert_cmpstr (recording_of (entries, 0), ==, kept);
  g_assert_null (recording_of (entries, 1));

  for (const char * const *path = (const char *[]) { kept, after_kept, short_one, long_one, first, rang_long,
                                                     too_late, before_all, not_one, NULL };
       *path; path++)
    g_unlink (*path);
  g_rmdir (folder);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/call-recording/name", test_name);
  g_test_add_func ("/call-recording/unknown", test_unknown);
  g_test_add_func ("/call-recording/sanitized", test_sanitized);
  g_test_add_func ("/call-recording/long", test_long);
  g_test_add_func ("/call-recording/default-folder", test_default_folder);
  g_test_add_func ("/call-recording/display", test_display);
  g_test_add_func ("/call-recording/settings", test_settings);
  g_test_add_func ("/call-recording/announcement", test_announcement);
  g_test_add_func ("/call-recording/time", test_time);
  g_test_add_func ("/call-recording/longest", test_longest);
  g_test_add_func ("/call-recording/match", test_match);
  return g_test_run ();
}
