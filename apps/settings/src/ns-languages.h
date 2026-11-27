/* The languages the Language page offers: English, the one VibeOS is written in, and those it is translated into
 * (NS_LINGUAS: po/LINGUAS, read by meson, the list update-po.py and check-po.py work through), never the hundreds of
 * locales the system has (locales-all). Each with the installed locale it is set as, and its name in its own
 * language, as Android's list has them. GLib and ICU only, so the tests use the same code as the page. */
#pragma once

#include <glib.h>

typedef struct {
  char *locale;      /* "de_DE.UTF-8" */
  char *name;        /* "Deutsch" */
} NsLanguage;

/* names a locale as vibeos_locale_name () does: @posix in the language of @in, or with @in NULL in its own */
typedef char *(*NsLanguageNamer) (const char *posix, const char *in);

/* "en" and the languages of NS_LINGUAS, in that order */
GStrv ns_languages_shipped (void);

/* the languages to offer, of the UTF-8 locales @installed (localectl list-locales): each as @current when that is
 * one of its locales (the region the user has stays), else as its usual region's (ICU's likely one: de_DE, uk_UA,
 * en_US) when installed, else as its first installed one; one with no locale installed is left out (setting it
 * would leave the session in English). The one @current is in comes first, the rest by their names as the user's
 * language sorts them. NsLanguage items, ns_language_free. */
GPtrArray *ns_languages_list (const char *const *installed, const char *current, NsLanguageNamer namer);

void ns_language_free (NsLanguage *language);
