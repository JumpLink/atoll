/* The temperatures' unit: the one chosen in Weather's Settings (vibeos.Weather's temperature-unit), or Automatic, the
 * user's region's (vibeos_locale_uses_fahrenheit: the Formats region, else the time zone's country, else the
 * language's). The forecast comes in degrees Celsius. */
#pragma once

#include <glib.h>

typedef enum {
  WX_UNIT_AUTOMATIC,
  WX_UNIT_CELSIUS,
  WX_UNIT_FAHRENHEIT,
} WxUnit;

#define WX_UNITS 3

/* temperature-unit's value ("automatic", "celsius", "fahrenheit") as a unit; Automatic for any other */
WxUnit      wx_unit_from_key    (const char *value);
/* the unit as temperature-unit has it */
const char *wx_unit_key         (WxUnit unit);
/* TRUE for degrees Fahrenheit: chosen, or Automatic where the region tells the weather in them */
gboolean    wx_unit_fahrenheit  (WxUnit unit, gboolean region_fahrenheit);
/* a temperature given in °C, in degrees Fahrenheit or Celsius, whole, with the degree sign alone ("22°", "72°"),
 * never "-0°"; "–" for none (NaN); newly allocated */
char       *wx_unit_temperature (double celsius, gboolean fahrenheit);
