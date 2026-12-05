/* the temperatures' unit (see wx-units.h) */
#include "wx-units.h"

#include <math.h>

static const char *const keys[WX_UNITS] = { "automatic", "celsius", "fahrenheit" };

WxUnit
wx_unit_from_key (const char *value)
{
  for (guint i = 0; i < WX_UNITS; i++)
    if (!g_strcmp0 (value, keys[i]))
      return i;
  return WX_UNIT_AUTOMATIC;
}

const char *
wx_unit_key (WxUnit unit)
{
  return keys[unit < WX_UNITS ? unit : WX_UNIT_AUTOMATIC];
}

gboolean
wx_unit_fahrenheit (WxUnit unit, gboolean region_fahrenheit)
{
  return unit == WX_UNIT_FAHRENHEIT || (unit != WX_UNIT_CELSIUS && region_fahrenheit);
}

char *
wx_unit_temperature (double celsius, gboolean fahrenheit)
{
  if (isnan (celsius))
    return g_strdup ("–");
  double r = round (fahrenheit ? celsius * 9 / 5 + 32 : celsius);
  return g_strdup_printf ("%.0f°", r == 0 ? 0 : r);     /* never "-0°" */
}
