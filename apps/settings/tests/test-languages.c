/* ns_languages_list and ns_languages_regions on the locales localectl lists. Language: only English and the
 * languages of po/LINGUAS (never the hundreds of locales-all), each by its name in its own language, the user's first
 * and the rest by name, each set as the user's locale of it, else as its usual region's, else as another installed
 * one, and a language with no UTF-8 locale installed left out. Formats: those languages' regions, the one set first.
 * The names are libvibeos's (ICU's), as the page has them. And a new language resetting Vibe's own pick of one
 * (ns_languages_dictate_follow), against the source tree's vibeos.Dictate schema (TEST_DICTATE_SCHEMA, empty when
 * there is none) in GSettings' memory backend. */
#include "../src/ns-languages.h"

#include <glib/gstdio.h>
#include <locale.h>
#include <string.h>
#include <vibeos.h>

#ifndef TEST_DICTATE_SCHEMA
#define TEST_DICTATE_SCHEMA ""
#endif

/* a part of what the image's locales-all gives: Arabic and others ahead of the languages, regions of each, and
 * locales that are no use (not UTF-8, a modifier) */
static const char *const image[] = {
  "af_ZA.UTF-8", "ar_AE.UTF-8", "ar_BH.UTF-8", "ar_EG.UTF-8", "ar_SA.UTF-8", "ast_ES.UTF-8", "be_BY.UTF-8",
  "ca_ES.UTF-8@valencia", "de_AT.UTF-8", "de_CH.UTF-8", "de_DE.UTF-8", "de_LU.UTF-8", "en_AU.UTF-8", "en_GB.UTF-8",
  "en_US.UTF-8", "es_AR.UTF-8", "es_ES.UTF-8", "es_MX.UTF-8", "fr_BE.UTF-8", "fr_CA.UTF-8", "fr_FR.UTF-8",
  "he_IL.UTF-8", "it_CH.UTF-8", "it_IT.UTF-8", "nl_BE.UTF-8", "nl_NL.UTF-8", "pl_PL.UTF-8", "ru_RU.UTF-8",
  "ru_UA.UTF-8", "sr_RS.UTF-8@latin", "uk_UA.UTF-8", "zh_CN.UTF-8", "zu_ZA.UTF-8", NULL,
};

/* the list as "name=locale" words */
static char *
words (GPtrArray *list)
{
  GString *s = g_string_new (NULL);
  for (guint i = 0; i < list->len; i++) {
    NsLanguage *l = list->pdata[i];
    g_string_append_printf (s, "%s%s=%s", i ? " " : "", l->name, l->locale);
  }
  return g_string_free (s, FALSE);
}

static char *
list_of (const char *const *installed, const char *current)
{
  g_autoptr (GPtrArray) list = ns_languages_list (installed, current, vibeos_locale_name);
  return words (list);
}

/* the languages are po/LINGUAS's, read by meson, English first: the list is not kept anywhere else */
static void
test_shipped (void)
{
  g_autofree char *text = NULL;
  g_assert_true (g_file_get_contents (TEST_LINGUAS, &text, NULL, NULL));
  g_autoptr (GStrvBuilder) b = g_strv_builder_new ();
  g_strv_builder_add (b, "en");
  g_auto (GStrv) lines = g_strsplit (text, "\n", -1);
  for (guint i = 0; lines[i]; i++) {
    if (g_str_has_prefix (g_strstrip (lines[i]), "#"))
      continue;
    g_auto (GStrv) w = g_strsplit_set (lines[i], " \t", -1);
    for (guint j = 0; w[j]; j++)
      if (*w[j])
        g_strv_builder_add (b, w[j]);
  }
  g_auto (GStrv) want = g_strv_builder_end (b);
  g_auto (GStrv) got = ns_languages_shipped ();
  g_assert_cmpstrv (got, want);
  g_assert_cmpuint (g_strv_length (got), ==, 10);
}

/* the image's locales, no language chosen yet (C.UTF-8): the ten, by name, each as its usual region's */
static void
test_image (void)
{
  g_autofree char *got = list_of (image, "C.UTF-8");
  g_assert_cmpstr (got, ==,
                   "Deutsch=de_DE.UTF-8 English=en_US.UTF-8 Español=es_ES.UTF-8 Français=fr_FR.UTF-8 "
                   "Italiano=it_IT.UTF-8 Nederlands=nl_NL.UTF-8 Polski=pl_PL.UTF-8 Русский=ru_RU.UTF-8 "
                   "Українська=uk_UA.UTF-8 עברית=he_IL.UTF-8");
  g_assert_null (strstr (got, "ar_"));
  g_autofree char *none = list_of (image, NULL);
  g_assert_cmpstr (none, ==, got);
}

/* the user's language first, as the locale they have it in (the region stays); the rest by name */
static void
test_current_first (void)
{
  g_autofree char *at = list_of (image, "de_AT.UTF-8");
  g_assert_true (g_str_has_prefix (at, "Deutsch=de_AT.UTF-8 English=en_US.UTF-8 Español=es_ES.UTF-8 "));
  g_assert_null (strstr (at, "de_DE"));
  g_autofree char *ua = list_of (image, "ru_UA.UTF-8");
  g_assert_true (g_str_has_prefix (ua, "Русский=ru_UA.UTF-8 Deutsch=de_DE.UTF-8 English=en_US.UTF-8 "));
  g_assert_true (g_str_has_suffix (ua, "Polski=pl_PL.UTF-8 Українська=uk_UA.UTF-8 עברית=he_IL.UTF-8"));
  g_autofree char *gb = list_of (image, "en_GB.UTF-8");
  g_assert_true (g_str_has_prefix (gb, "English=en_GB.UTF-8 Deutsch=de_DE.UTF-8 "));
  /* a language VibeOS is not translated into, set before: not added to the list */
  g_autofree char *ar = list_of (image, "ar_EG.UTF-8"), *plain = list_of (image, NULL);
  g_assert_cmpstr (ar, ==, plain);
}

/* a locale not installed: the language as another region's, or not offered at all */
static void
test_missing (void)
{
  const char *const some[] = { "de_CH.utf8", "de_AT.utf8", "en_GB.UTF-8", "pl_PL", "pl_PL.ISO-8859-2",
                               "sr_RS.UTF-8@latin", "ru_RU.UTF-8@cyrillic", "C.UTF-8", NULL };
  g_autofree char *got = list_of (some, NULL);
  g_assert_cmpstr (got, ==, "Deutsch=de_AT.utf8 English=en_GB.UTF-8");
  const char *const nothing[] = { NULL };
  g_autoptr (GPtrArray) empty = ns_languages_list (nothing, "de_DE.UTF-8", vibeos_locale_name);
  g_assert_cmpuint (empty->len, ==, 0);
  g_autoptr (GPtrArray) none = ns_languages_list (NULL, NULL, vibeos_locale_name);
  g_assert_cmpuint (none->len, ==, 0);
}

static char *
regions_of (const char *const *installed, const char *const *names, const char *current, const char *in)
{
  g_autoptr (GPtrArray) list = ns_languages_regions (installed, names, current, in, vibeos_locale_name);
  return words (list);
}

/* Formats: the regions of those languages only (none of Arabic, Afrikaans, Chinese...), every region of each, named
 * in the user's language, by name */
static void
test_regions (void)
{
  g_autofree char *got = regions_of (image, NULL, "", "en_US");
  g_assert_cmpstr (got, ==,
                   "Dutch (Belgium)=nl_BE.UTF-8 Dutch (Netherlands)=nl_NL.UTF-8 English (Australia)=en_AU.UTF-8 "
                   "English (United Kingdom)=en_GB.UTF-8 English (United States)=en_US.UTF-8 "
                   "French (Belgium)=fr_BE.UTF-8 French (Canada)=fr_CA.UTF-8 French (France)=fr_FR.UTF-8 "
                   "German (Austria)=de_AT.UTF-8 German (Germany)=de_DE.UTF-8 German (Luxembourg)=de_LU.UTF-8 "
                   "German (Switzerland)=de_CH.UTF-8 Hebrew (Israel)=he_IL.UTF-8 Italian (Italy)=it_IT.UTF-8 "
                   "Italian (Switzerland)=it_CH.UTF-8 Polish (Poland)=pl_PL.UTF-8 Russian (Russia)=ru_RU.UTF-8 "
                   "Russian (Ukraine)=ru_UA.UTF-8 Spanish (Argentina)=es_AR.UTF-8 Spanish (Mexico)=es_MX.UTF-8 "
                   "Spanish (Spain)=es_ES.UTF-8 Ukrainian (Ukraine)=uk_UA.UTF-8");
  g_autofree char *none = regions_of (image, NULL, NULL, "en_US");
  g_assert_cmpstr (none, ==, got);
  /* in German, as a German user has them */
  g_autofree char *de = regions_of (image, NULL, NULL, "de_DE");
  g_assert_nonnull (strstr (de, "Deutsch (Österreich)=de_AT.UTF-8"));
  g_assert_nonnull (strstr (de, "Deutsch (Schweiz)=de_CH.UTF-8"));
  g_assert_nonnull (strstr (de, "Englisch (Vereinigte Staaten)=en_US.UTF-8"));
}

/* the region set comes first: one of the list's (not twice), or one outside it (set before, or no longer installed),
 * so that nobody's formats change without a word */
static void
test_regions_current (void)
{
  g_autofree char *ch = regions_of (image, NULL, "de_CH.UTF-8", "en_US");
  g_assert_true (g_str_has_prefix (ch, "German (Switzerland)=de_CH.UTF-8 Dutch (Belgium)=nl_BE.UTF-8 "));
  g_assert_null (strstr (strstr (ch, "de_CH") + 1, "de_CH"));
  g_autofree char *eg = regions_of (image, NULL, "ar_EG.UTF-8", "en_US");
  g_assert_true (g_str_has_prefix (eg, "Arabic (Egypt)=ar_EG.UTF-8 Dutch (Belgium)=nl_BE.UTF-8 "));
  g_assert_null (strstr (eg, "ar_AE"));
  g_autofree char *gone = regions_of (image, NULL, "ja_JP.UTF-8", "en_US");
  g_assert_true (g_str_has_prefix (gone, "Japanese (Japan)=ja_JP.UTF-8 Dutch (Belgium)=nl_BE.UTF-8 "));
}

/* the names kept with the list (the cache's, parallel to it) are the ones shown; a locale with no name keeps its own */
static void
test_regions_named (void)
{
  const char *const installed[] = { "ar_EG.UTF-8", "de_DE.UTF-8", "en_US.UTF-8", "pl_PL", NULL };
  const char *const names[] = { "Egypt!", "B: Germany", "A: America", "Poland", NULL };
  g_autofree char *got = regions_of (installed, names, NULL, "en_US");
  g_assert_cmpstr (got, ==, "A: America=en_US.UTF-8 B: Germany=de_DE.UTF-8");
  g_autoptr (GPtrArray) raw = ns_languages_regions (installed, NULL, NULL, "en_US", NULL);
  g_autofree char *plain = words (raw);
  g_assert_cmpstr (plain, ==, "de_DE.UTF-8=de_DE.UTF-8 en_US.UTF-8=en_US.UTF-8");
}

/* @xml as @file in a new directory, compiled there by glib-compile-schemas: its schemas, *dir the directory (for
 * gone). NULL, and the test skipped, without the compiler */
static GSettingsSchemaSource *
schemas_of (const char *file, const char *xml, char **dir)
{
  g_autofree char *compiler = g_find_program_in_path ("glib-compile-schemas");
  g_autoptr (GError) error = NULL;
  if (!compiler) {
    g_test_skip ("no glib-compile-schemas");
    return NULL;
  }
  *dir = g_dir_make_tmp ("test-languages-XXXXXX", &error);
  g_assert_no_error (error);
  g_autofree char *path = g_build_filename (*dir, file, NULL);
  g_assert_true (g_file_set_contents (path, xml, -1, &error));
  const char *argv[] = { compiler, "--strict", *dir, NULL };
  int status = 0;
  g_assert_true (g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL, &status, &error));
  g_assert_true (g_spawn_check_wait_status (status, &error));
  GSettingsSchemaSource *source = g_settings_schema_source_new_from_directory (*dir, NULL, FALSE, &error);
  g_assert_no_error (error);
  return source;
}

/* @dir and what schemas_of put in it */
static void
gone (char *dir)
{
  g_autoptr (GDir) d = g_dir_open (dir, 0, NULL);
  for (const char *name; d && (name = g_dir_read_name (d));) {
    g_autofree char *path = g_build_filename (dir, name, NULL);
    g_unlink (path);
  }
  g_rmdir (dir);
  g_free (dir);
}

static GSettings *
settings_of (GSettingsSchemaSource *source, const char *id)
{
  g_autoptr (GSettingsSchema) schema = g_settings_schema_source_lookup (source, id, FALSE);
  g_assert_nonnull (schema);
  return g_settings_new_full (schema, NULL, NULL);
}

/* Russian picked in Vibe's introduction, then English set: Vibe's pick is gone (the key back to its default, nothing
 * the user set), and nothing else of Vibe's changed */
static void
test_dictate_follow (void)
{
  g_autofree char *xml = NULL;
  char *dir = NULL;
  if (!*TEST_DICTATE_SCHEMA) {
    g_test_skip ("no vibeos.Dictate schema in this source tree");
    return;
  }
  g_assert_true (g_file_get_contents (TEST_DICTATE_SCHEMA, &xml, NULL, NULL));
  g_autoptr (GSettingsSchemaSource) source = schemas_of ("vibeos.Dictate.gschema.xml", xml, &dir);
  if (!source)
    return;
  g_autoptr (GSettings) s = settings_of (source, "vibeos.Dictate");
  g_settings_set_string (s, "language", "ru");
  g_settings_set_double (s, "talk-speed", 1.5);
  ns_languages_dictate_follow (source);
  g_autofree char *language = g_settings_get_string (s, "language");
  g_assert_cmpstr (language, ==, "");
  g_autoptr (GVariant) mine = g_settings_get_user_value (s, "language");
  g_assert_null (mine);
  g_assert_cmpfloat (g_settings_get_double (s, "talk-speed"), ==, 1.5);
  /* and again, with nothing picked: still nothing */
  ns_languages_dictate_follow (source);
  g_autoptr (GVariant) still = g_settings_get_user_value (s, "language");
  g_assert_null (still);
  gone (dir);
}

/* no Vibe (another schema has a "language"), and a Vibe whose schema has no such key: nothing changes, no warning
 * (criticals are fatal here) */
static void
test_dictate_absent (void)
{
  char *dir = NULL;
  g_autoptr (GSettingsSchemaSource) other = schemas_of ("vibeos.Other.gschema.xml",
    "<schemalist><schema id='vibeos.Other' path='/vibeos/Other/'>"
    "<key name='language' type='s'><default>''</default></key></schema></schemalist>", &dir);
  if (!other)
    return;
  g_autoptr (GSettings) s = settings_of (other, "vibeos.Other");
  g_settings_set_string (s, "language", "ru");
  ns_languages_dictate_follow (other);
  g_autofree char *kept = g_settings_get_string (s, "language");
  g_assert_cmpstr (kept, ==, "ru");
  gone (dir);

  g_autoptr (GSettingsSchemaSource) older = schemas_of ("vibeos.Dictate.gschema.xml",
    "<schemalist><schema id='vibeos.Dictate' path='/vibeos/DictateOlder/'>"
    "<key name='talk-speed' type='d'><default>1.0</default></key></schema></schemalist>", &dir);
  g_autoptr (GSettings) o = settings_of (older, "vibeos.Dictate");
  g_settings_set_double (o, "talk-speed", 2.0);
  ns_languages_dictate_follow (older);
  g_assert_cmpfloat (g_settings_get_double (o, "talk-speed"), ==, 2.0);
  gone (dir);
}

int
main (int argc, char **argv)
{
  /* the GSettings of these tests in memory, never the user's */
  g_setenv ("GSETTINGS_BACKEND", "memory", TRUE);
  /* the names' order as code points (C.UTF-8 collates so): the page sorts them as the user's language does */
  setlocale (LC_ALL, "C.UTF-8");
  g_test_init (&argc, &argv, NULL);
  g_log_set_always_fatal (G_LOG_LEVEL_CRITICAL);
  g_test_add_func ("/languages/shipped", test_shipped);
  g_test_add_func ("/languages/image", test_image);
  g_test_add_func ("/languages/current-first", test_current_first);
  g_test_add_func ("/languages/missing", test_missing);
  g_test_add_func ("/languages/regions", test_regions);
  g_test_add_func ("/languages/regions-current", test_regions_current);
  g_test_add_func ("/languages/regions-named", test_regions_named);
  g_test_add_func ("/languages/dictate-follow", test_dictate_follow);
  g_test_add_func ("/languages/dictate-absent", test_dictate_absent);
  return g_test_run ();
}
