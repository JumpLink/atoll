/* Call recordings' files (call-recording.h). */
#include "call-recording.h"
#include "call-log.h"

#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <string.h>

#define PARTY_MAX       100     /* bytes of the name's other-side part: a file name holds 255 */
#define UNKNOWN         "unknown"       /* Lineage's, for a call with no number */
#define SOUNDS_DIR      "vibeos-dialer/sounds"
#define FALLBACK        "en"
#define STAMP           "yyMMdd_HHmmssSSS"
#define RING_MS         (3 * 60 * 1000)  /* the longest a call rings before it is answered and can be recorded */

char *
call_recording_default_folder (void)
{
  return g_build_filename (g_get_home_dir (), "Recordings", "Call recordings", NULL);
}

char *
call_recording_folder (GSettings *settings)
{
  g_autofree char *folder = g_settings_get_string (settings, "recordings-folder");

  /* only a whole path: a relative one would depend on where the service was started */
  if (!folder[0] || !g_path_is_absolute (folder))
    return call_recording_default_folder ();
  return g_steal_pointer (&folder);
}

char *
call_recording_folder_display (const char *folder)
{
  const char *home = g_get_home_dir ();
  size_t len = strlen (home);

  /* the home folder as Files calls it */
  if (len > 1 && g_str_has_prefix (folder, home) && (folder[len] == '/' || !folder[len]))
    /* TRANSLATORS: the home folder, the start of a folder's path ("Home/Recordings"), as Files names it */
    return g_strconcat (C_("folder", "Home"), folder + len, NULL);
  return g_strdup (folder);
}

/* what a file name may not hold: the path separator, what FAT and exFAT memory cards refuse, control characters,
 * and the invisible format characters (a right-to-left override would make a name read as another) */
static gboolean
is_unfit (gunichar c)
{
  return (c < 0x80 && strchr ("/\\:*?\"<>|", (int) c)) || g_unichar_iscntrl (c)
         || g_unichar_type (c) == G_UNICODE_FORMAT;
}

/* no leading dots or spaces (a hidden file, or a name that starts blank), no trailing ones (FAT drops them) */
static void
trim (GString *name)
{
  gsize start = 0;

  while (start < name->len && (name->str[start] == '.' || name->str[start] == ' '))
    start++;
  g_string_erase (name, 0, start);
  while (name->len && (name->str[name->len - 1] == '.' || name->str[name->len - 1] == ' '))
    g_string_truncate (name, name->len - 1);
}

static char *
party_part (const char *party)
{
  g_autofree char *valid = g_utf8_make_valid (party ? party : "", -1);
  GString *name = g_string_new (NULL);

  for (const char *p = valid; *p; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);

      if (is_unfit (c))
        g_string_append_c (name, '_');
      else
        g_string_append_unichar (name, c);
    }
  trim (name);
  if (name->len > PARTY_MAX)
    {
      /* cut at a character's start */
      const char *end = g_utf8_find_prev_char (name->str, name->str + PARTY_MAX + 1);

      g_string_truncate (name, end ? (gsize) (end - name->str) : 0);
      trim (name);
    }
  if (!name->len)
    g_string_assign (name, UNKNOWN);
  return g_string_free (name, FALSE);
}

char *
call_recording_file_name (const char *party, GDateTime *when)
{
  g_autofree char *name = party_part (party);
  g_autofree char *stamp = g_date_time_format (when, "%y%m%d_%H%M%S");

  return g_strdup_printf ("%s_%s%03d%s", name, stamp, g_date_time_get_microsecond (when) / 1000,
                          CALL_RECORDING_EXTENSION);
}

/* the digits at @at, @n of them, as a number; -1 if they are not all digits */
static int
digits (const char *at, guint n)
{
  int value = 0;

  for (guint i = 0; i < n; i++)
    {
      if (!g_ascii_isdigit (at[i]))
        return -1;
      value = value * 10 + g_ascii_digit_value (at[i]);
    }
  return value;
}

gint64
call_recording_time (const char *file_name)
{
  size_t length = strlen (file_name), tail = strlen ("_" STAMP CALL_RECORDING_EXTENSION);
  const char *stamp;
  int year, month, day, hour, minute, second, ms;
  g_autoptr(GDateTime) when = NULL;

  /* a party (at least "unknown"), "_", the date and time, the extension */
  if (length <= tail || !g_str_has_suffix (file_name, CALL_RECORDING_EXTENSION))
    return 0;
  stamp = file_name + length - tail + 1;
  if (stamp[-1] != '_' || stamp[6] != '_')
    return 0;
  year = digits (stamp, 2);
  month = digits (stamp + 2, 2);
  day = digits (stamp + 4, 2);
  hour = digits (stamp + 7, 2);
  minute = digits (stamp + 9, 2);
  second = digits (stamp + 11, 2);
  ms = digits (stamp + 13, 3);
  if (year < 0 || month < 0 || day < 0 || hour < 0 || minute < 0 || second < 0 || ms < 0)
    return 0;
  when = g_date_time_new_local (2000 + year, month, day, hour, minute, second);
  return when ? g_date_time_to_unix (when) * 1000 + ms : 0;
}

/* the size of the file at @path, -1 when there is no such file */
static goffset
file_size (const char *path)
{
  GStatBuf st;

  return g_stat (path, &st) == 0 && S_ISREG (st.st_mode) ? st.st_size : -1;
}

char *
call_recording_longest (const char * const *paths, guint n_paths)
{
  const char *longest = NULL;
  goffset longest_size = -1;

  for (guint i = 0; i < n_paths; i++)
    {
      goffset size = file_size (paths[i]);

      if (size > longest_size)
        {
          longest = paths[i];
          longest_size = size;
        }
    }
  return g_strdup (longest);
}

void
call_recording_match (GPtrArray *entries, const char *folder)
{
  g_autoptr(GDir) dir = NULL;
  g_autoptr(GHashTable) linked = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  g_autofree gboolean *kept = g_new0 (gboolean, MAX (entries->len, 1));
  g_autofree goffset *sizes = g_new0 (goffset, MAX (entries->len, 1));
  const char *name;

  /* the recordings the service kept with their calls: shown while their files are there, and never another's */
  for (guint i = 0; i < entries->len; i++)
    {
      CallLogEntry *call = entries->pdata[i];

      if (!call->recording)
        continue;
      kept[i] = TRUE;
      g_hash_table_add (linked, g_path_get_basename (call->recording));
      if (file_size (call->recording) < 0)
        g_clear_pointer (&call->recording, g_free);
    }
  if (!folder || !(dir = g_dir_open (folder, 0, NULL)))
    return;
  while ((name = g_dir_read_name (dir)))
    {
      gint64 started = call_recording_time (name);
      g_autofree char *path = NULL;
      CallLogEntry *call = NULL;
      guint at;
      goffset size;

      if (!started || g_hash_table_contains (linked, name))
        continue;
      /* the call it was made in: the last one to begin before it */
      for (at = 0; at < entries->len; at++)
        if (((CallLogEntry *) entries->pdata[at])->date <= started)
          {
            call = entries->pdata[at];
            break;
          }
      /* only a call that was up is recorded */
      if (!call || kept[at] || call->duration <= 0
          || (call->type != CALL_TYPE_INCOMING && call->type != CALL_TYPE_OUTGOING)
          || started > call->date + call->duration * 1000 + RING_MS)
        continue;
      path = g_build_filename (folder, name, NULL);
      size = file_size (path);
      /* several of one call: the longest */
      if (size < 0 || (call->recording && size <= sizes[at]))
        continue;
      g_free (call->recording);
      call->recording = g_steal_pointer (&path);
      sizes[at] = size;
    }
}

static char *
announcement_in (const char *language, const char * const *data_dirs)
{
  g_autofree char *name = g_strdup_printf ("call-recording-%s.opus", language);

  for (guint i = 0; data_dirs[i]; i++)
    {
      g_autofree char *path = g_build_filename (data_dirs[i], SOUNDS_DIR, name, NULL);

      if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
        return g_steal_pointer (&path);
    }
  return NULL;
}

char *
call_recording_announcement (const char * const *languages, const char * const *data_dirs)
{
  for (guint i = 0; languages[i]; i++)
    {
      /* the language alone: "pt_BR.UTF-8@euro" is "pt"; "C" and "POSIX" are none */
      g_autofree char *code = g_strndup (languages[i], strcspn (languages[i], "_.@"));
      char *path;

      if (!*code || g_str_equal (code, "C") || g_str_equal (code, "POSIX"))
        continue;
      if ((path = announcement_in (code, data_dirs)))
        return path;
    }
  return announcement_in (FALLBACK, data_dirs);
}
