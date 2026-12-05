/* sw_license_name: the licence on an app's page, as a person reads it. Untranslated (C locale): the words are the
 * English ones. */
#include "sw-license.h"

#include <locale.h>

static void
check (const char *spdx, const char *expected)
{
  g_autofree char *name = sw_license_name (spdx);
  g_assert_cmpstr (name, ==, expected);
}

static void
test_single (void)
{
  check ("GPL-3.0-or-later", "GPLv3+");
  check ("GPL-2.0-only", "GPLv2");
  check ("GPL-3.0+", "GPLv3+");
  check ("LGPL-2.1-or-later", "LGPLv2.1+");
  check ("Apache-2.0", "Apache 2.0");
  check ("MIT", "MIT");
  check ("mit", "MIT");
  check ("CC-BY-SA-4.0", "CC BY-SA 4.0");
  /* an id this list does not know: as it is */
  check ("Hippocratic-2.1", "Hippocratic-2.1");
  check (" BSD-3-Clause ", "BSD 3-Clause");
}

static void
test_refs (void)
{
  check ("LicenseRef-proprietary", "Proprietary");
  check ("LicenseRef-proprietary=https://example.com/eula", "Proprietary");
  check ("licenseref-proprietary", "Proprietary");
  check ("LicenseRef-meinblox-eula", "Proprietary");
  check ("DocumentRef-x:LicenseRef-y", "Proprietary");
  check ("LicenseRef-free", "Free licence");
  check ("LicenseRef-free=https://example.com/license", "Free licence");
}

static void
test_compound (void)
{
  check ("MIT OR Apache-2.0", "MIT or Apache 2.0");
  check ("GPL-2.0-or-later WITH Classpath-exception-2.0", "GPLv2+ with Classpath exception");
  check ("(MIT OR Apache-2.0) AND LicenseRef-proprietary", "(MIT or Apache 2.0) and Proprietary");
  check ("GPL-3.0-or-later AND (CC-BY-SA-4.0 OR CC0-1.0)", "GPLv3+ and (CC BY-SA 4.0 or CC0)");
  check ("MIT and BSD-2-Clause", "MIT and BSD 2-Clause");
  check ("((MIT))", "((MIT))");
}

static void
test_none (void)
{
  check (NULL, NULL);
  check ("", NULL);
  check ("   ", NULL);
}

int
main (int argc, char **argv)
{
  setlocale (LC_ALL, "C");
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/license/single", test_single);
  g_test_add_func ("/license/refs", test_refs);
  g_test_add_func ("/license/compound", test_compound);
  g_test_add_func ("/license/none", test_none);
  return g_test_run ();
}
