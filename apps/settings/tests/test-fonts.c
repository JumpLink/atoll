/* Which fonts Settings offers in a language (ns-fonts.c), on a fontconfig of the test's own with the repository's
 * two fonts only: VibeOS Roboto (Latin, Cyrillic, Vietnamese) and Droid Sans Mono (Latin, Cyrillic), neither with
 * Hebrew. Run by meson with FONTCONFIG_FILE naming the configuration it writes. */
#include "../src/ns-fonts.h"

#include <fontconfig/fontconfig.h>

static void
test_covers (void)
{
  g_assert_true (ns_font_covers ("VibeOS Roboto", "en"));
  g_assert_true (ns_font_covers ("VibeOS Roboto", "ru"));
  g_assert_true (ns_font_covers ("VibeOS Roboto", "uk"));
  g_assert_true (ns_font_covers ("VibeOS Roboto", "pl"));
  g_assert_false (ns_font_covers ("VibeOS Roboto", "he"));
  /* a language with its territory, as gettext names it */
  g_assert_true (ns_font_covers ("VibeOS Roboto", "pt_BR"));
  g_assert_true (ns_font_covers ("Droid Sans Mono", "de"));
  g_assert_false (ns_font_covers ("Droid Sans Mono", "vi"));
  /* a family that is not installed has no letters; nor does fontconfig's substitute for it count */
  g_assert_false (ns_font_covers ("No Such Font", "en"));
  g_assert_false (ns_font_covers ("sans-serif", "en"));
}

static void
assert_choices (const char *lang, const char *expected)
{
  static const char *const families[] = { "Droid Sans Mono", "No Such Font", "VibeOS Roboto", NULL };
  g_autoptr (GPtrArray) choices = ns_font_choices (families, lang);
  g_autoptr (GString) got = g_string_new (NULL);

  for (guint i = 0; i < choices->len; i++)
    g_string_append_printf (got, "%s%s", i ? ", " : "", (const char *) choices->pdata[i]);
  g_assert_cmpstr (got->str, ==, expected);
}

/* in order, and only the ones with the language's letters: none in Hebrew */
static void
test_choices (void)
{
  assert_choices ("en", "Droid Sans Mono, VibeOS Roboto");
  assert_choices ("ru", "Droid Sans Mono, VibeOS Roboto");
  assert_choices ("vi", "VibeOS Roboto");
  assert_choices ("he", "");
}

/* the session's first language, without its encoding; C is English */
static void
test_language (void)
{
  g_autofree char *uk = NULL, *c = NULL;

  g_setenv ("LANGUAGE", "uk_UA.UTF-8:en", TRUE);
  uk = ns_font_language ();
  g_assert_cmpstr (uk, ==, "uk_UA");
  g_setenv ("LANGUAGE", "C", TRUE);
  c = ns_font_language ();
  g_assert_cmpstr (c, ==, "en");
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_assert_nonnull (g_getenv ("FONTCONFIG_FILE"));
  g_assert_true (FcInit ());
  g_test_add_func ("/fonts/covers", test_covers);
  g_test_add_func ("/fonts/choices", test_choices);
  g_test_add_func ("/fonts/language", test_language);
  return g_test_run ();
}
