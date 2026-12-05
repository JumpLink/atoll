/* An app's licence as the app page shows it (Licence): the store gives the SPDX expression of the app's AppStream data
 * ("GPL-3.0-or-later", "MIT OR Apache-2.0", "LicenseRef-proprietary"); a person reads names. GLib only: the tests
 * link it alone. */
#pragma once

#include <glib.h>

/* `spdx` for a person: each licence a known SPDX id names by its short name ("GPL-3.0-or-later" is "GPLv3+",
 * "Apache-2.0" "Apache 2.0"), any other id as it is; AppStream's LicenseRef-proprietary, and any other LicenseRef-
 * but LicenseRef-free, as "Proprietary", LicenseRef-free (a free licence SPDX has no id for) as "Free licence"; AND,
 * OR and WITH as words of the user's language, parentheses kept. NULL for NULL or an empty expression. Newly
 * allocated */
char *sw_license_name (const char *spdx);
