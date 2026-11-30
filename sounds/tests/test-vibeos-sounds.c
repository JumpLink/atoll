/* vibeos-sounds.c on made-up data dirs: the lists and their order, the names, the defaults, what a setting plays and
 * every fallback; then on vibeos-sounds' own files (the source's sounds/ directory, given as the first argument).
 *
 * The made-up data dirs are three of the test's own: FIRST (sounds/vibeos, a few files and an index), SECOND (a file
 * of the same name, which FIRST's hides, and one of its own) and THEME (sounds/freedesktop/stereo); with --real, the
 * only data dir is REAL, the source's sounds/ directory as sounds/vibeos. XDG_DATA_DIRS is set before GLib first
 * reads it. */
#include "vibeos-sounds.h"

#include <gio/gio.h>
#include <glib/gstdio.h>

static char *root, *first, *second, *theme, *real;

static void
put (const char *dir, const char *relative, const char *text)
{
  g_autofree char *path = g_build_filename (dir, relative, NULL);
  g_autofree char *parent = g_path_get_dirname (path);

  g_assert_cmpint (g_mkdir_with_parents (parent, 0755), ==, 0);
  g_assert_true (g_file_set_contents (path, text, -1, NULL));
}

static char *
uri_of (const char *dir, const char *relative)
{
  g_autofree char *path = g_build_filename (dir, relative, NULL);

  return g_filename_to_uri (path, NULL, NULL);
}

static void
drop (const char *dir, const char *relative)
{
  g_autofree char *path = g_build_filename (dir, relative, NULL);

  g_assert_cmpint (g_unlink (path), ==, 0);
}

static void
setup_dirs (void)
{
  put (first, "sounds/vibeos/index",
       "# a test index\n"
       "[Defaults]\nringtones=Orion.ogg\nnotifications=Argon.ogg\nalarms=Hassium.ogg\n"
       "[ringtones]\nBOOTES.ogg=Boötes\nOrion.ogg=Orion\nRing_Classic_02.ogg=Bell Phone\nzeta.ogg=zeta\n"
       "[notifications]\nArgon.ogg=Argon\n[alarms]\nHassium.ogg=Hassium\nBlank.ogg=  \n");
  put (first, "sounds/vibeos/ringtones/Orion.ogg", "o");
  put (first, "sounds/vibeos/ringtones/BOOTES.ogg", "b");
  put (first, "sounds/vibeos/ringtones/Ring_Classic_02.ogg", "r");
  put (first, "sounds/vibeos/ringtones/zeta.ogg", "z");
  put (first, "sounds/vibeos/ringtones/Unnamed_One.ogg", "u");      /* not in the index */
  put (first, "sounds/vibeos/ringtones/README", "not a sound");
  put (first, "sounds/vibeos/ringtones/.hidden.ogg", "h");
  put (first, "sounds/vibeos/notifications/Argon.ogg", "a");
  put (first, "sounds/vibeos/alarms/Hassium.ogg", "h");
  put (first, "sounds/vibeos/alarms/Blank.ogg", "b");               /* an empty name in the index */
  put (second, "sounds/vibeos/ringtones/Orion.ogg", "another");     /* hidden by FIRST's */
  put (second, "sounds/vibeos/ringtones/Andromeda.ogg", "an");
  put (theme, "sounds/freedesktop/stereo/phone-incoming-call.oga", "ring");
  put (theme, "sounds/freedesktop/stereo/message-new-instant.oga", "message");
  put (theme, "sounds/freedesktop/stereo/alarm-clock-elapsed.oga", "alarm");
}

static GStrv
titles (VibeosSoundKind kind)
{
  g_autoptr(GPtrArray) sounds = vibeos_sounds_list (kind);
  g_autoptr(GStrvBuilder) builder = g_strv_builder_new ();

  for (guint i = 0; i < sounds->len; i++)
    g_strv_builder_add (builder, ((VibeosSound *) sounds->pdata[i])->title);
  return g_strv_builder_end (builder);
}

static void
test_list (void)
{
  g_auto(GStrv) rings = titles (VIBEOS_SOUND_RINGTONE);
  g_auto(GStrv) alarms = titles (VIBEOS_SOUND_ALARM);
  g_autoptr(GPtrArray) sounds = vibeos_sounds_list (VIBEOS_SOUND_RINGTONE);
  g_autofree char *orion = uri_of (first, "sounds/vibeos/ringtones/Orion.ogg");
  const char *const want[] = { "Andromeda", "Bell Phone", "Boötes", "Orion", "Unnamed_One", "zeta", NULL };

  /* by name, ignoring case, from both dirs, the index's names, a file the index lacks by its own name, no README and
   * no hidden file */
  g_assert_cmpstrv (rings, want);
  /* a name in two dirs is the first dir's */
  for (guint i = 0; i < sounds->len; i++)
    if (g_str_equal (((VibeosSound *) sounds->pdata[i])->title, "Orion"))
      g_assert_cmpstr (((VibeosSound *) sounds->pdata[i])->uri, ==, orion);
  /* an empty name in the index: the file's */
  g_assert_cmpstr (alarms[0], ==, "Blank");
  g_assert_cmpstr (alarms[1], ==, "Hassium");
  g_assert_null (alarms[2]);
}

static void
test_titles (void)
{
  g_autofree char *bootes = uri_of (first, "sounds/vibeos/ringtones/BOOTES.ogg");
  g_autofree char *other = uri_of (root, "Mine/My_Song.v2.ogg");
  g_autofree char *t1 = vibeos_sounds_title (bootes);
  g_autofree char *t2 = vibeos_sounds_title (other);
  g_autofree char *t3 = vibeos_sounds_title ("/home/someone/Music/Song.mp3");
  g_autofree char *bootes_path = g_build_filename (first, "sounds/vibeos/ringtones/BOOTES.ogg", NULL);
  g_autofree char *t4 = vibeos_sounds_title (bootes_path);

  g_assert_cmpstr (t1, ==, "Boötes");
  g_assert_cmpstr (t2, ==, "My_Song.v2");
  g_assert_cmpstr (t3, ==, "Song");
  g_assert_cmpstr (t4, ==, "Boötes");
  g_assert_cmpstr (vibeos_sounds_default_title (VIBEOS_SOUND_RINGTONE), ==, "Orion");
  g_assert_cmpstr (vibeos_sounds_default_title (VIBEOS_SOUND_NOTIFICATION), ==, "Argon");
  g_assert_cmpstr (vibeos_sounds_default_title (VIBEOS_SOUND_ALARM), ==, "Hassium");
}

/* what each setting plays, and each fallback in turn as the files go */
static void
test_resolve (void)
{
  g_autofree char *orion = uri_of (first, "sounds/vibeos/ringtones/Orion.ogg");
  g_autofree char *zeta = uri_of (first, "sounds/vibeos/ringtones/zeta.ogg");
  g_autofree char *zeta_path = g_build_filename (first, "sounds/vibeos/ringtones/zeta.ogg", NULL);
  g_autofree char *gone = uri_of (first, "sounds/vibeos/ringtones/Gone.ogg");
  g_autofree char *argon = uri_of (first, "sounds/vibeos/notifications/Argon.ogg");
  g_autofree char *hassium = uri_of (first, "sounds/vibeos/alarms/Hassium.ogg");
  g_autofree char *ring = uri_of (theme, "sounds/freedesktop/stereo/phone-incoming-call.oga");
  g_autofree char *message = uri_of (theme, "sounds/freedesktop/stereo/message-new-instant.oga");
  g_autofree char *alarm = uri_of (theme, "sounds/freedesktop/stereo/alarm-clock-elapsed.oga");
  g_autofree char *second_orion = uri_of (second, "sounds/vibeos/ringtones/Orion.ogg");
  char *got;

#define PLAYS(kind, setting, none, want) \
  G_STMT_START { got = vibeos_sounds_resolve (kind, setting, none); g_assert_cmpstr (got, ==, want); g_free (got); } \
  G_STMT_END

  /* the defaults, LineageOS's */
  PLAYS (VIBEOS_SOUND_RINGTONE, "", "none", orion);
  PLAYS (VIBEOS_SOUND_RINGTONE, "default", "none", orion);
  PLAYS (VIBEOS_SOUND_RINGTONE, NULL, "none", orion);
  PLAYS (VIBEOS_SOUND_NOTIFICATION, "", "none", argon);
  PLAYS (VIBEOS_SOUND_ALARM, "", "silent", hassium);
  /* None */
  PLAYS (VIBEOS_SOUND_RINGTONE, "none", "none", NULL);
  PLAYS (VIBEOS_SOUND_ALARM, "silent", "silent", NULL);
  /* a word that is none for another key is just a missing file here */
  PLAYS (VIBEOS_SOUND_ALARM, "none", "silent", hassium);
  /* the sound chosen, by URI or by path */
  PLAYS (VIBEOS_SOUND_RINGTONE, zeta, "none", zeta);
  PLAYS (VIBEOS_SOUND_RINGTONE, zeta_path, "none", zeta);
  /* a sound that went missing: the default */
  PLAYS (VIBEOS_SOUND_RINGTONE, gone, "none", orion);
  PLAYS (VIBEOS_SOUND_RINGTONE, "file:///nowhere/at/all.ogg", "none", orion);
  PLAYS (VIBEOS_SOUND_RINGTONE, "not a uri", "none", orion);
  g_assert_true (vibeos_sounds_exists (zeta));
  g_assert_false (vibeos_sounds_exists (gone));
  g_assert_false (vibeos_sounds_exists (""));

  /* the default gone from the first dir: the second's of the same name */
  drop (first, "sounds/vibeos/ringtones/Orion.ogg");
  PLAYS (VIBEOS_SOUND_RINGTONE, gone, "none", second_orion);
  /* gone from both: the sound theme's ring, never silence */
  drop (second, "sounds/vibeos/ringtones/Orion.ogg");
  got = vibeos_sounds_default_uri (VIBEOS_SOUND_RINGTONE);
  g_assert_null (got);
  PLAYS (VIBEOS_SOUND_RINGTONE, "", "none", ring);
  PLAYS (VIBEOS_SOUND_RINGTONE, gone, "none", ring);
  PLAYS (VIBEOS_SOUND_RINGTONE, zeta, "none", zeta);
  drop (first, "sounds/vibeos/notifications/Argon.ogg");
  PLAYS (VIBEOS_SOUND_NOTIFICATION, "default", "none", message);
  drop (first, "sounds/vibeos/alarms/Hassium.ogg");
  PLAYS (VIBEOS_SOUND_ALARM, "", "silent", alarm);
  /* no theme either: nothing to play, which the caller handles (the Phone rings with a tone of its own) */
  drop (theme, "sounds/freedesktop/stereo/phone-incoming-call.oga");
  PLAYS (VIBEOS_SOUND_RINGTONE, gone, "none", NULL);
  PLAYS (VIBEOS_SOUND_RINGTONE, zeta, "none", zeta);
#undef PLAYS
}

/* vibeos-sounds' own files, as installed: the three kinds, the defaults there and named as Android names them */
static void
test_real (void)
{
  g_autoptr(GPtrArray) rings = vibeos_sounds_list (VIBEOS_SOUND_RINGTONE);
  g_autoptr(GPtrArray) notes = vibeos_sounds_list (VIBEOS_SOUND_NOTIFICATION);
  g_autoptr(GPtrArray) alarms = vibeos_sounds_list (VIBEOS_SOUND_ALARM);
  const VibeosSoundKind all[] = { VIBEOS_SOUND_RINGTONE, VIBEOS_SOUND_NOTIFICATION, VIBEOS_SOUND_ALARM };
  const char *const files[] = { "ringtones/Orion.ogg", "notifications/Argon.ogg", "alarms/Hassium.ogg" };

  g_assert_cmpuint (rings->len, >=, 100);
  g_assert_cmpuint (notes->len, >=, 80);
  g_assert_cmpuint (alarms->len, >=, 20);
  for (guint i = 0; i < G_N_ELEMENTS (all); i++)
    {
      g_autofree char *relative = g_build_filename ("sounds", "vibeos", files[i], NULL);
      g_autofree char *want = uri_of (real, relative);
      g_autofree char *got = vibeos_sounds_default_uri (all[i]);
      g_autofree char *title = vibeos_sounds_title (got);
      g_autofree char *played = vibeos_sounds_resolve (all[i], "", "none");

      g_assert_cmpstr (got, ==, want);
      g_assert_cmpstr (played, ==, want);
      g_assert_cmpstr (title, ==, vibeos_sounds_default_title (all[i]));
    }
  /* Android's order, by the index's names */
  for (guint i = 1; i < rings->len; i++)
    {
      g_autofree char *a = g_utf8_casefold (((VibeosSound *) rings->pdata[i - 1])->title, -1);
      g_autofree char *b = g_utf8_casefold (((VibeosSound *) rings->pdata[i])->title, -1);

      g_assert_cmpint (g_utf8_collate (a, b), <=, 0);
    }
}

static void
rm_rf (const char *path)
{
  g_autoptr(GDir) dir = g_file_test (path, G_FILE_TEST_IS_SYMLINK) ? NULL : g_dir_open (path, 0, NULL);
  const char *name;

  while (dir && (name = g_dir_read_name (dir)))
    {
      g_autofree char *child = g_build_filename (path, name, NULL);

      rm_rf (child);
    }
  g_remove (path);
}

/* test-vibeos-sounds: the made-up data dirs; test-vibeos-sounds --real SOUNDS_DIR: vibeos-sounds' own files alone */
int
main (int argc, char **argv)
{
  g_autofree char *dirs = NULL;
  gboolean own;
  int status;

  g_test_init (&argc, &argv, NULL);
  own = argc == 3 && g_str_equal (argv[1], "--real");
  root = g_dir_make_tmp ("test-sounds-XXXXXX", NULL);
  g_assert_nonnull (root);
  if (own)
    {
      g_autoptr(GFile) source = g_file_new_for_commandline_arg (argv[2]);
      g_autofree char *target = g_file_get_path (source);
      g_autofree char *link = NULL, *parent = NULL;
      g_autoptr(GFile) file = NULL;

      real = g_build_filename (root, "real", NULL);
      link = g_build_filename (real, "sounds", "vibeos", NULL);
      file = g_file_new_for_path (link);
      g_assert_cmpint (g_mkdir_with_parents (real, 0755), ==, 0);
      parent = g_path_get_dirname (link);
      g_assert_cmpint (g_mkdir_with_parents (parent, 0755), ==, 0);
      g_assert_true (g_file_make_symbolic_link (file, target, NULL, NULL));
      g_setenv ("XDG_DATA_DIRS", real, TRUE);
      g_test_add_func ("/sounds/real", test_real);
    }
  else
    {
      first = g_build_filename (root, "first", NULL);
      second = g_build_filename (root, "second", NULL);
      theme = g_build_filename (root, "theme", NULL);
      dirs = g_strjoin (":", first, second, theme, NULL);
      g_setenv ("XDG_DATA_DIRS", dirs, TRUE);
      setup_dirs ();
      g_test_add_func ("/sounds/list", test_list);
      g_test_add_func ("/sounds/titles", test_titles);
      g_test_add_func ("/sounds/resolve", test_resolve);
    }
  status = g_test_run ();
  rm_rf (root);
  return status;
}
