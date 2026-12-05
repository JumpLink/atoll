/* The languages the Language page offers: English, the one VibeOS is written in, and those it is translated into
 * (NS_LINGUAS: po/LINGUAS, read by meson, the list update-po.py and check-po.py work through), never the hundreds of
 * locales the system has (locales-all). Each with the installed locale it is set as, and its name in its own
 * language, as Android's list has them. GLib, GIO and ICU only, so the tests use the same code as the page. */
#pragma once

#include <gio/gio.h>

typedef struct {
  char *locale;      /* "de_DE.UTF-8" */
  char *name;        /* "Deutsch"; a region's: "German (Germany)" */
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

/* the Formats list's regions: the UTF-8 locales of @installed that are one of those languages' (any region of it:
 * de_AT, de_CH, de_DE...; never another language's), named in the language of the ICU locale @in ("German
 * (Austria)" in en_US), by name as the user's language sorts them. @names: @installed's names in that language,
 * parallel to it (the ones kept with the list), or NULL to name them with @namer. The region @current is set to
 * ("" or NULL: the language's) comes first, and is there when it is not one of them too (a region set before, or one
 * no longer installed): nobody's formats change without a word. NsLanguage items, ns_language_free. */
GPtrArray *ns_languages_regions (const char *const *installed, const char *const *names, const char *current,
                                 const char *in, NsLanguageNamer namer);

void ns_language_free (NsLanguage *language);

/* Vibe and Dictate back to the session's language, for a new one: the language picked in them (vibeos.Dictate's
 * "language", which their introduction and their Language row set) reset, so that they listen and speak in the
 * language the user has just set, as every app takes it (with the key empty they take the first of the user's
 * languages they have a model for). In @source, NULL for the default; nothing where Vibe or that key is not there. */
void ns_languages_dictate_follow (GSettingsSchemaSource *source);
