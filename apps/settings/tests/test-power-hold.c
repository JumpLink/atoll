/* What holding the power key does, as the "Press & hold power button" page and the Gestures row show it
 * (ns-power-hold.c): Vibe only when it is picked and installed, the power menu otherwise, and what the row says for
 * each. With the source tree's shell schema (TEST_SHELL_SCHEMA, empty when there is none): the shell has the same
 * choices as the page, and the power menu as its default. */
#include "../src/ns-power-hold.h"

#include <locale.h>
#include <string.h>

static void
test_in_effect (void)
{
  g_assert_cmpstr (ns_hold_in_effect (NS_HOLD_VIBE, TRUE), ==, NS_HOLD_VIBE);
  /* the shell's rule: Vibe not installed, the power menu */
  g_assert_cmpstr (ns_hold_in_effect (NS_HOLD_VIBE, FALSE), ==, NS_HOLD_POWER_MENU);
  g_assert_cmpstr (ns_hold_in_effect (NS_HOLD_POWER_MENU, TRUE), ==, NS_HOLD_POWER_MENU);
  g_assert_cmpstr (ns_hold_in_effect (NS_HOLD_POWER_MENU, FALSE), ==, NS_HOLD_POWER_MENU);
  /* anything else, as the shell takes it */
  g_assert_cmpstr (ns_hold_in_effect ("", TRUE), ==, NS_HOLD_POWER_MENU);
  g_assert_cmpstr (ns_hold_in_effect (NULL, TRUE), ==, NS_HOLD_POWER_MENU);
}

static void
test_summary (void)
{
  g_assert_cmpstr (ns_hold_summary (NS_HOLD_VIBE), ==, "Access digital assistant");
  g_assert_cmpstr (ns_hold_summary (NS_HOLD_POWER_MENU), ==, "Access power menu");
}

static void
test_choices (void)
{
  g_assert_cmpstr (ns_hold_choices[0], ==, NS_HOLD_VIBE);
  g_assert_cmpstr (ns_hold_choices[1], ==, NS_HOLD_POWER_MENU);
  g_assert_null (ns_hold_choices[2]);
}

/* the shell's key: its choices are the page's, its default the power menu */
static void
test_shell_schema (void)
{
  if (!*TEST_SHELL_SCHEMA) {
    g_test_skip ("no shell schema in this source tree");
    return;
  }
  g_autofree char *xml = NULL;
  g_assert_true (g_file_get_contents (TEST_SHELL_SCHEMA, &xml, NULL, NULL));
  g_autofree char *start = g_strdup_printf ("<key name=\"%s\" type=\"s\">", NS_HOLD_KEY);
  const char *key = strstr (xml, start);
  g_assert_nonnull (key);
  const char *end = strstr (key, "</key>");
  g_assert_nonnull (end);
  g_autofree char *body = g_strndup (key, end - key);

  g_autoptr (GRegex) choice = g_regex_new ("<choice value=\"([^\"]+)\"/>", 0, 0, NULL);
  g_autoptr (GMatchInfo) m = NULL;
  g_autoptr (GPtrArray) shell = g_ptr_array_new_with_free_func (g_free);
  for (g_regex_match (choice, body, 0, &m); g_match_info_matches (m); g_match_info_next (m, NULL))
    g_ptr_array_add (shell, g_match_info_fetch (m, 1));
  guint n = g_strv_length ((char **) ns_hold_choices);
  g_assert_cmpuint (shell->len, ==, n);
  for (guint i = 0; i < n; i++)
    g_assert_true (g_ptr_array_find_with_equal_func (shell, ns_hold_choices[i], g_str_equal, NULL));

  g_autofree char *def = g_strdup_printf ("<default>'%s'</default>", NS_HOLD_POWER_MENU);
  g_assert_nonnull (strstr (body, def));
}

int
main (int argc, char **argv)
{
  /* the strings as the sources have them */
  setlocale (LC_ALL, "C.UTF-8");
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/power-hold/in-effect", test_in_effect);
  g_test_add_func ("/power-hold/summary", test_summary);
  g_test_add_func ("/power-hold/choices", test_choices);
  g_test_add_func ("/power-hold/shell-schema", test_shell_schema);
  return g_test_run ();
}
