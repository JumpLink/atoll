/* Settings' fonts: see ns-fonts.h */
#include "ns-fonts.h"

#include <fontconfig/fontconfig.h>
#include <string.h>

/* Google Sans Flex where fonts-vibeos-sansflex is installed (the shell's own font), then what the image ships: Adwaita
 * Sans (GNOME's), DejaVu (fonts-dejavu-core), URW's base 35 (fonts-urw-base35: Nimbus Sans, URW Gothic, C059, P052,
 * URW Bookman) and Quicksand (fonts-quicksand). A font not installed is not offered. Left out: monospaced, script and
 * CJK faces, and the system's own VibeOS Roboto, which is "System". */
const char *const ns_fonts[] = { "Google Sans Flex", "Adwaita Sans", "DejaVu Sans", "Nimbus Sans", "URW Gothic",
                                 "Quicksand", "DejaVu Serif", "C059", "P052", "URW Bookman", NULL };

gboolean
ns_font_covers (const char *family, const char *lang)
{
  g_autofree char *code = g_strdup (lang);
  FcPattern *pattern;
  FcObjectSet *objects;
  FcFontSet *set;
  gboolean covers = FALSE;

  g_return_val_if_fail (family != NULL && lang != NULL, FALSE);
  /* fontconfig's languages: "pt-br", not "pt_BR" */
  for (char *p = code; *p; p++)
    *p = *p == '_' ? '-' : g_ascii_tolower (*p);
  pattern = FcPatternBuild (NULL, FC_FAMILY, FcTypeString, (const FcChar8 *) family, (char *) NULL);
  objects = FcObjectSetBuild (FC_FAMILY, FC_LANG, (char *) NULL);
  set = FcFontList (NULL, pattern, objects);
  for (int i = 0; set && i < set->nfont && !covers; i++)
    {
      FcLangSet *langs = NULL;

      if (FcPatternGetLangSet (set->fonts[i], FC_LANG, 0, &langs) == FcResultMatch)
        covers = FcLangSetHasLang (langs, (const FcChar8 *) code) != FcLangDifferentLang;
    }
  if (set)
    FcFontSetDestroy (set);
  FcObjectSetDestroy (objects);
  FcPatternDestroy (pattern);
  return covers;
}

GPtrArray *
ns_font_choices (const char *const *families, const char *lang)
{
  GPtrArray *choices = g_ptr_array_new ();

  for (const char *const *f = families; *f; f++)
    if (ns_font_covers (*f, lang))
      g_ptr_array_add (choices, (gpointer) *f);
  return choices;
}

char *
ns_font_language (void)
{
  const char *name = g_get_language_names ()[0];
  gsize length = strcspn (name, ".@");

  if (length == 0 || !strncmp (name, "C", length) || !strncmp (name, "POSIX", length))
    return g_strdup ("en");
  return g_strndup (name, length);
}
