#include "ns-languages.h"

#include <string.h>
#include <unicode/uloc.h>

#ifndef NS_LINGUAS
#error NS_LINGUAS: the languages of po/LINGUAS, from meson
#endif

GStrv
ns_languages_shipped (void)
{
  g_autoptr (GStrvBuilder) b = g_strv_builder_new ();
  g_strv_builder_add (b, "en");
  g_auto (GStrv) words = g_strsplit_set (NS_LINGUAS, " ", -1);
  for (guint i = 0; words[i]; i++)
    if (*words[i] && strcmp (words[i], "en"))
      g_strv_builder_add (b, words[i]);
  return g_strv_builder_end (b);
}

void
ns_language_free (NsLanguage *language)
{
  if (!language)
    return;
  g_free (language->locale);
  g_free (language->name);
  g_free (language);
}

void
ns_languages_dictate_follow (GSettingsSchemaSource *source)
{
  if (!source)
    source = g_settings_schema_source_get_default ();
  g_autoptr (GSettingsSchema) schema = source ? g_settings_schema_source_lookup (source, "vibeos.Dictate", TRUE) : NULL;
  if (!schema || !g_settings_schema_has_key (schema, "language"))
    return;
  g_autoptr (GSettings) settings = g_settings_new_full (schema, NULL, NULL);
  g_settings_reset (settings, "language");
}

/* @locale is a UTF-8 one of @language's, with no modifier: "de_AT.UTF-8" for "de", never "sr_RS.UTF-8@latin" */
static gboolean
of_language (const char *locale, const char *language)
{
  size_t n = strlen (language);
  if (!locale || strncmp (locale, language, n) || (locale[n] != '_' && locale[n] != '.') || strchr (locale, '@'))
    return FALSE;
  const char *dot = strchr (locale, '.');
  return dot && (!g_ascii_strcasecmp (dot + 1, "UTF-8") || !g_ascii_strcasecmp (dot + 1, "utf8"));
}

/* the region the language is usually spoken in, by ICU's likely subtags ("uk" -> "UA"); NULL when it has none */
static char *
likely_region (const char *language)
{
  UErrorCode status = U_ZERO_ERROR;
  char full[ULOC_FULLNAME_CAPACITY], country[ULOC_COUNTRY_CAPACITY];
  uloc_addLikelySubtags (language, full, sizeof full, &status);
  if (U_FAILURE (status))
    return NULL;
  int32_t n = uloc_getCountry (full, country, sizeof country, &status);
  return U_SUCCESS (status) && n > 0 ? g_strndup (country, n) : NULL;
}

static const char *
locale_for (const char *language, const char *const *installed, const char *current)
{
  if (of_language (current, language))
    for (guint i = 0; installed && installed[i]; i++)
      if (!strcmp (installed[i], current))
        return installed[i];
  g_autofree char *region = likely_region (language);
  g_autofree char *usual = region ? g_strdup_printf ("%s_%s.", language, region) : NULL;
  if (usual)
    for (guint i = 0; installed && installed[i]; i++)
      if (g_str_has_prefix (installed[i], usual) && of_language (installed[i], language))
        return installed[i];
  const char *first = NULL;
  for (guint i = 0; installed && installed[i]; i++)
    if (of_language (installed[i], language) && (!first || strcmp (installed[i], first) < 0))
      first = installed[i];
  return first;
}

static gint
by_name (gconstpointer a, gconstpointer b)
{
  const NsLanguage *x = *(NsLanguage *const *) a, *y = *(NsLanguage *const *) b;
  return g_utf8_collate (x->name, y->name);
}

GPtrArray *
ns_languages_list (const char *const *installed, const char *current, NsLanguageNamer namer)
{
  GPtrArray *out = g_ptr_array_new_with_free_func ((GDestroyNotify) ns_language_free);
  NsLanguage *now = NULL;
  g_auto (GStrv) shipped = ns_languages_shipped ();
  for (guint i = 0; shipped[i]; i++) {
    const char *locale = locale_for (shipped[i], installed, current);
    if (!locale) {
      g_debug ("Language: no UTF-8 locale of '%s' installed: not offered", shipped[i]);
      continue;
    }
    NsLanguage *l = g_new0 (NsLanguage, 1);
    l->locale = g_strdup (locale);
    /* the language alone ("Deutsch", not "Deutsch (Deutschland)"): its region is Formats' */
    l->name = namer ? namer (shipped[i], NULL) : NULL;
    if (!l->name)
      l->name = g_strdup (shipped[i]);
    if (current && !strcmp (locale, current))
      now = l;
    else
      g_ptr_array_add (out, l);
  }
  g_ptr_array_sort (out, by_name);
  if (now)
    g_ptr_array_insert (out, 0, now);
  return out;
}

static NsLanguage *
named (const char *locale, const char *name, const char *in, NsLanguageNamer namer)
{
  NsLanguage *l = g_new0 (NsLanguage, 1);
  l->locale = g_strdup (locale);
  l->name = name && *name ? g_strdup (name) : namer ? namer (locale, in) : NULL;
  if (!l->name)
    l->name = g_strdup (locale);
  return l;
}

GPtrArray *
ns_languages_regions (const char *const *installed, const char *const *names, const char *current, const char *in,
                      NsLanguageNamer namer)
{
  GPtrArray *out = g_ptr_array_new_with_free_func ((GDestroyNotify) ns_language_free);
  NsLanguage *now = NULL;
  g_auto (GStrv) shipped = ns_languages_shipped ();
  for (guint i = 0; installed && installed[i]; i++) {
    gboolean ours = FALSE;
    for (guint j = 0; shipped[j] && !ours; j++)
      ours = of_language (installed[i], shipped[j]);
    gboolean is_current = current && *current && !strcmp (installed[i], current);
    if (!ours && !is_current)
      continue;
    NsLanguage *l = named (installed[i], names ? names[i] : NULL, in, namer);
    if (is_current && !now)
      now = l;
    else
      g_ptr_array_add (out, l);
  }
  g_ptr_array_sort (out, by_name);
  if (!now && current && *current)
    now = named (current, NULL, in, namer);
  if (now)
    g_ptr_array_insert (out, 0, now);
  return out;
}
