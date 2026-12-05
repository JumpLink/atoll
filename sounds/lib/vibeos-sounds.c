/* The phone's sounds: see vibeos-sounds.h. The index (sounds/vibeos/index, sounds/tools/lineage-sounds.py writes it)
 * is a key file: [Defaults] KIND=FILE, and one group per kind, FILE=NAME. */
#include "vibeos-sounds.h"

#include <string.h>

static const struct {
  const char *dir;              /* in sounds/vibeos */
  const char *default_file;     /* LineageOS's, when the index does not say */
  const char *theme;            /* sounds/freedesktop/stereo/... */
} kinds[] = {
  [VIBEOS_SOUND_RINGTONE] = { "ringtones", "Orion.ogg", "phone-incoming-call.oga" },
  [VIBEOS_SOUND_NOTIFICATION] = { "notifications", "Argon.ogg", "message-new-instant.oga" },
  [VIBEOS_SOUND_ALARM] = { "alarms", "Hassium.ogg", "alarm-clock-elapsed.oga" },
};

static const char *const default_titles[] = {
  [VIBEOS_SOUND_RINGTONE] = "Orion",
  [VIBEOS_SOUND_NOTIFICATION] = "Argon",
  [VIBEOS_SOUND_ALARM] = "Hassium",
};

void
vibeos_sound_free (VibeosSound *sound)
{
  if (!sound)
    return;
  g_free (sound->uri);
  g_free (sound->title);
  g_free (sound);
}

static gboolean
kind_ok (VibeosSoundKind kind)
{
  return (guint) kind < G_N_ELEMENTS (kinds);
}

/* a data dir's index, or NULL */
static GKeyFile *
index_in (const char *data_dir)
{
  g_autofree char *path = g_build_filename (data_dir, "sounds", "vibeos", "index", NULL);
  GKeyFile *index = g_key_file_new ();

  if (!g_key_file_load_from_file (index, path, G_KEY_FILE_NONE, NULL))
    g_clear_pointer (&index, g_key_file_unref);
  return index;
}

/* the file's name without its extension */
static char *
base_title (const char *path)
{
  char *base = g_path_get_basename (path);
  char *dot = strrchr (base, '.');

  if (dot && dot != base)
    *dot = 0;
  return base;
}

/* the name of @name in @index's group @kind, or NULL */
static char *
indexed_title (GKeyFile *index, const char *kind, const char *name)
{
  char *title = index ? g_key_file_get_value (index, kind, name, NULL) : NULL;

  if (title && !*g_strstrip (title))
    g_clear_pointer (&title, g_free);
  return title;
}

static gboolean
is_sound_file (const char *name)
{
  static const char *const suffixes[] = { ".ogg", ".oga", ".opus", ".wav", ".flac", ".mp3" };

  if (name[0] == '.')
    return FALSE;
  for (guint i = 0; i < G_N_ELEMENTS (suffixes); i++)
    if (g_str_has_suffix (name, suffixes[i]))
      return TRUE;
  return FALSE;
}

/* Android's order: by name ignoring case (MediaStore's title key), then by file */
static int
by_title (gconstpointer a, gconstpointer b)
{
  const VibeosSound *x = *(VibeosSound **) a, *y = *(VibeosSound **) b;
  g_autofree char *fx = g_utf8_casefold (x->title, -1), *fy = g_utf8_casefold (y->title, -1);
  int c = g_utf8_collate (fx, fy);

  return c ? c : g_strcmp0 (x->uri, y->uri);
}

GPtrArray *
vibeos_sounds_list (VibeosSoundKind kind)
{
  GPtrArray *sounds = g_ptr_array_new_with_free_func ((GDestroyNotify) vibeos_sound_free);
  g_autoptr(GHashTable) seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  const char *const *dirs = g_get_system_data_dirs ();

  if (!kind_ok (kind))
    return sounds;
  for (guint i = 0; dirs[i]; i++)
    {
      g_autofree char *path = g_build_filename (dirs[i], "sounds", "vibeos", kinds[kind].dir, NULL);
      g_autoptr(GDir) dir = g_dir_open (path, 0, NULL);
      g_autoptr(GKeyFile) index = dir ? index_in (dirs[i]) : NULL;
      const char *name;

      while (dir && (name = g_dir_read_name (dir)))
        {
          g_autofree char *file = g_build_filename (path, name, NULL);
          VibeosSound *sound;

          if (!is_sound_file (name) || g_hash_table_contains (seen, name)
              || !g_file_test (file, G_FILE_TEST_IS_REGULAR))
            continue;
          sound = g_new0 (VibeosSound, 1);
          sound->uri = g_filename_to_uri (file, NULL, NULL);
          sound->title = indexed_title (index, kinds[kind].dir, name);
          if (!sound->title)
            sound->title = base_title (name);
          if (!sound->uri)
            {
              vibeos_sound_free (sound);
              continue;
            }
          g_hash_table_add (seen, g_strdup (name));
          g_ptr_array_add (sounds, sound);
        }
    }
  g_ptr_array_sort (sounds, by_title);
  return sounds;
}

char *
vibeos_sounds_title (const char *uri)
{
  g_autofree char *path = NULL;
  const char *const *dirs = g_get_system_data_dirs ();

  if (!uri || !*uri)
    return g_strdup ("");
  path = g_str_has_prefix (uri, "/") ? g_strdup (uri) : g_filename_from_uri (uri, NULL, NULL);
  if (!path)
    return base_title (uri);
  /* one of vibeos-sounds': $DATA/sounds/vibeos/KIND/FILE, named by $DATA's index */
  for (guint i = 0; dirs[i]; i++)
    for (guint k = 0; k < G_N_ELEMENTS (kinds); k++)
      {
        g_autofree char *dir = g_build_filename (dirs[i], "sounds", "vibeos", kinds[k].dir, NULL);
        g_autofree char *parent = g_path_get_dirname (path);

        if (g_str_equal (parent, dir))
          {
            g_autoptr(GKeyFile) index = index_in (dirs[i]);
            g_autofree char *name = g_path_get_basename (path);
            char *title = indexed_title (index, kinds[k].dir, name);

            if (title)
              return title;
          }
      }
  return base_title (path);
}

const char *
vibeos_sounds_default_title (VibeosSoundKind kind)
{
  return kind_ok (kind) ? default_titles[kind] : "";
}

char *
vibeos_sounds_default_uri (VibeosSoundKind kind)
{
  const char *const *dirs = g_get_system_data_dirs ();

  if (!kind_ok (kind))
    return NULL;
  for (guint i = 0; dirs[i]; i++)
    {
      g_autoptr(GKeyFile) index = index_in (dirs[i]);
      g_autofree char *name = index ? g_key_file_get_value (index, "Defaults", kinds[kind].dir, NULL) : NULL;
      g_autofree char *path = NULL;

      if (!name || !*name || strchr (name, '/'))
        {
          g_free (name);
          name = g_strdup (kinds[kind].default_file);
        }
      path = g_build_filename (dirs[i], "sounds", "vibeos", kinds[kind].dir, name, NULL);
      if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
        return g_filename_to_uri (path, NULL, NULL);
    }
  return NULL;
}

char *
vibeos_sounds_theme_uri (VibeosSoundKind kind)
{
  const char *const *dirs = g_get_system_data_dirs ();

  if (!kind_ok (kind))
    return NULL;
  for (guint i = 0; dirs[i]; i++)
    {
      g_autofree char *path = g_build_filename (dirs[i], "sounds", "freedesktop", "stereo", kinds[kind].theme, NULL);

      if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
        return g_filename_to_uri (path, NULL, NULL);
    }
  return NULL;
}

gboolean
vibeos_sounds_exists (const char *uri)
{
  g_autofree char *path = NULL;

  if (!uri || !*uri)
    return FALSE;
  path = g_str_has_prefix (uri, "/") ? g_strdup (uri) : g_filename_from_uri (uri, NULL, NULL);
  return path && g_file_test (path, G_FILE_TEST_IS_REGULAR);
}

char *
vibeos_sounds_resolve (VibeosSoundKind kind, const char *setting, const char *none)
{
  char *uri;

  if (!kind_ok (kind))
    return NULL;
  if (none && setting && g_str_equal (setting, none))
    return NULL;
  if (setting && *setting && !g_str_equal (setting, "default") && vibeos_sounds_exists (setting))
    return g_str_has_prefix (setting, "/") ? g_filename_to_uri (setting, NULL, NULL) : g_strdup (setting);
  if (setting && *setting && !g_str_equal (setting, "default"))
    g_message ("sounds: %s is not there: the default sound instead", setting);
  uri = vibeos_sounds_default_uri (kind);
  return uri ? uri : vibeos_sounds_theme_uri (kind);
}
