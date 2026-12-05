/* An app's licence for a person: see sw-license.h. */
#include "sw-license.h"

#include <glib/gi18n.h>
#include <string.h>

/* the licences the store's apps come under, and a few more, by their short names (names, not translated); an
 * id SPDX has deprecated ("GPL-3.0+") as its current one */
static const struct {
  const char *id, *name;
} known[] = {
  { "GPL-1.0-only", "GPLv1" }, { "GPL-1.0-or-later", "GPLv1+" }, { "GPL-1.0", "GPLv1" }, { "GPL-1.0+", "GPLv1+" },
  { "GPL-2.0-only", "GPLv2" }, { "GPL-2.0-or-later", "GPLv2+" }, { "GPL-2.0", "GPLv2" }, { "GPL-2.0+", "GPLv2+" },
  { "GPL-3.0-only", "GPLv3" }, { "GPL-3.0-or-later", "GPLv3+" }, { "GPL-3.0", "GPLv3" }, { "GPL-3.0+", "GPLv3+" },
  { "LGPL-2.0-only", "LGPLv2" }, { "LGPL-2.0-or-later", "LGPLv2+" }, { "LGPL-2.0", "LGPLv2" },
  { "LGPL-2.0+", "LGPLv2+" }, { "LGPL-2.1-only", "LGPLv2.1" }, { "LGPL-2.1-or-later", "LGPLv2.1+" },
  { "LGPL-2.1", "LGPLv2.1" }, { "LGPL-2.1+", "LGPLv2.1+" }, { "LGPL-3.0-only", "LGPLv3" },
  { "LGPL-3.0-or-later", "LGPLv3+" }, { "LGPL-3.0", "LGPLv3" }, { "LGPL-3.0+", "LGPLv3+" },
  { "AGPL-3.0-only", "AGPLv3" }, { "AGPL-3.0-or-later", "AGPLv3+" }, { "AGPL-3.0", "AGPLv3" },
  { "MIT", "MIT" }, { "MIT-0", "MIT-0" }, { "Apache-2.0", "Apache 2.0" }, { "BSD-2-Clause", "BSD 2-Clause" },
  { "BSD-3-Clause", "BSD 3-Clause" }, { "0BSD", "0BSD" }, { "ISC", "ISC" }, { "MPL-2.0", "MPL 2.0" },
  { "Zlib", "zlib" }, { "Unlicense", "Unlicense" }, { "BSL-1.0", "Boost" }, { "EPL-2.0", "EPL 2.0" },
  { "EUPL-1.2", "EUPL 1.2" }, { "Artistic-2.0", "Artistic 2.0" }, { "PSF-2.0", "PSF 2.0" },
  { "Python-2.0", "Python 2.0" }, { "OFL-1.1", "OFL 1.1" }, { "WTFPL", "WTFPL" }, { "CC0-1.0", "CC0" },
  { "CC-BY-3.0", "CC BY 3.0" }, { "CC-BY-4.0", "CC BY 4.0" }, { "CC-BY-SA-3.0", "CC BY-SA 3.0" },
  { "CC-BY-SA-4.0", "CC BY-SA 4.0" },
  /* exceptions, after WITH */
  { "Classpath-exception-2.0", "Classpath exception" }, { "LLVM-exception", "LLVM exception" },
  { "GCC-exception-3.1", "GCC exception" }, { "OpenSSL-exception", "OpenSSL exception" },
};

/* one licence's name */
static const char *
license_name (const char *id)
{
  /* "LicenseRef-x", "DocumentRef-y:LicenseRef-x", with AppStream's "=URL" or not (SPDX ids ignore case) */
  g_autofree char *lower = g_ascii_strdown (id, -1);
  const char *ref = strstr (lower, "licenseref-");
  if (ref)
    return g_str_has_prefix (ref, "licenseref-free") ? _("Free licence") : _("Proprietary");
  for (guint i = 0; i < G_N_ELEMENTS (known); i++)
    if (!g_ascii_strcasecmp (id, known[i].id))
      return known[i].name;
  return id;
}

char *
sw_license_name (const char *spdx)
{
  g_autoptr (GString) out = g_string_new (NULL);
  const char *p = spdx;

  if (!spdx)
    return NULL;
  while (*p) {
    if (g_ascii_isspace (*p)) {
      p++;
      continue;
    }
    if (*p == '(' || *p == ')') {
      /* a space before "(" after a word; none after "(" or before ")" */
      if (*p == '(' && out->len && out->str[out->len - 1] != '(')
        g_string_append_c (out, ' ');
      g_string_append_c (out, *p++);
      continue;
    }
    const char *end = p;
    while (*end && !g_ascii_isspace (*end) && *end != '(' && *end != ')')
      end++;
    g_autofree char *word = g_strndup (p, end - p);
    p = end;
    const char *shown;
    if (!g_ascii_strcasecmp (word, "AND"))
      /* TRANSLATORS: between two licences an app comes under both of */
      shown = C_("licence", "and");
    else if (!g_ascii_strcasecmp (word, "OR"))
      /* TRANSLATORS: between two licences an app comes under either of, as its user chooses */
      shown = C_("licence", "or");
    else if (!g_ascii_strcasecmp (word, "WITH"))
      /* TRANSLATORS: between a licence and an exception to it ("GPLv2+ with Classpath exception") */
      shown = C_("licence", "with");
    else
      shown = license_name (word);
    if (out->len && out->str[out->len - 1] != '(')
      g_string_append_c (out, ' ');
    g_string_append (out, shown);
  }
  return out->len ? g_strdup (out->str) : NULL;
}
