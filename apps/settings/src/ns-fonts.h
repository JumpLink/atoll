/* Settings' fonts (Wallpaper and style, below Color): the families offered, and which of them can show the language
 * Settings is in. A face is offered only when one is installed with every letter of the language (fontconfig's
 * language coverage), so that its preview, written in the language's alphabet, is the face's own and never a
 * fallback's. "System" is not a family: Settings always offers it. */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* the families Settings offers, sans-serif then serif, NULL-terminated: the image's fonts fit for a phone's text */
extern const char *const ns_fonts[];

/* whether a face of `family` is installed with the letters of `lang` (a language as gettext names it: "ru",
 * "pt_BR"; fontconfig's other territory counts) */
gboolean   ns_font_covers   (const char *family, const char *lang);
/* of `families` (NULL-terminated), the ones ns_font_covers for `lang`, in their order */
GPtrArray *ns_font_choices  (const char *const *families, const char *lang);
/* the language Settings is shown in, as ns_font_covers takes it: the first of the session's languages, "en" for C */
char      *ns_font_language (void);

G_END_DECLS
