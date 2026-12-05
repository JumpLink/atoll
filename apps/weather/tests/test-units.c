/* test-units: the temperatures' unit, chosen or the region's, as kept in temperature-unit, and a temperature in it */
#include "../src/wx-units.h"

#include <math.h>

static void
test_keys (void)
{
  for (WxUnit u = 0; u < WX_UNITS; u++)
    g_assert_cmpint (wx_unit_from_key (wx_unit_key (u)), ==, u);
  g_assert_cmpstr (wx_unit_key (WX_UNIT_FAHRENHEIT), ==, "fahrenheit");
  /* anything else, and none: Automatic */
  g_assert_cmpint (wx_unit_from_key ("kelvin"), ==, WX_UNIT_AUTOMATIC);
  g_assert_cmpint (wx_unit_from_key (NULL), ==, WX_UNIT_AUTOMATIC);
}

static void
test_chosen (void)
{
  /* Automatic is the region's; a unit chosen is that unit wherever the phone is */
  g_assert_false (wx_unit_fahrenheit (WX_UNIT_AUTOMATIC, FALSE));
  g_assert_true (wx_unit_fahrenheit (WX_UNIT_AUTOMATIC, TRUE));
  g_assert_false (wx_unit_fahrenheit (WX_UNIT_CELSIUS, TRUE));
  g_assert_true (wx_unit_fahrenheit (WX_UNIT_FAHRENHEIT, FALSE));
}

static void
test_temperature (void)
{
  struct {
    double celsius;
    gboolean fahrenheit;
    const char *text;
  } cases[] = {
    { 22.4, FALSE, "22°" }, { 22.4, TRUE, "72°" }, { -0.3, FALSE, "0°" }, { -17.9, TRUE, "0°" },
    { -40, TRUE, "-40°" }, { 100, TRUE, "212°" }, { 3.5, FALSE, "4°" },
  };
  for (guint i = 0; i < G_N_ELEMENTS (cases); i++) {
    g_autofree char *text = wx_unit_temperature (cases[i].celsius, cases[i].fahrenheit);
    g_assert_cmpstr (text, ==, cases[i].text);
  }
  g_autofree char *none = wx_unit_temperature (NAN, TRUE);
  g_assert_cmpstr (none, ==, "–");
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/units/keys", test_keys);
  g_test_add_func ("/units/chosen", test_chosen);
  g_test_add_func ("/units/temperature", test_temperature);
  return g_test_run ();
}
