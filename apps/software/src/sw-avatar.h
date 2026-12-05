/* The user's picture on the store: the picture they chose for their account on the phone (Settings › Users, which
 * AccountsService keeps), shown with their reviews. Posting a review first brings the store's copy up to date
 * (sw_avatar_sync): the picture is sent when it is not the one sent last, the store's copy deleted when the user has
 * none any more, and nothing happens when nothing changed. What is sent is made here from the picture's pixels alone,
 * its centre square at SW_AVATAR_SIZE px as a PNG: nothing of the file's metadata (EXIF, a camera's GPS position)
 * leaves the phone. Which picture was sent last is kept per store and account, as its SHA-256, in
 * $XDG_STATE_HOME/vibeos-software/avatar.ini. No widgets: the tests link it alone. */
#pragma once

#include <gio/gio.h>
#include <json-glib/json-glib.h>

#include "sw-api.h"

/* the side of the picture sent, in px (the store makes its own, smaller copy) */
#define SW_AVATAR_SIZE 256

/* whether AccountsService's IconFile `icon_file` is a picture the user chose: not empty, and not ~/.face in `home`,
 * the default it gives without one (VibeOS's logo) */
gboolean      sw_avatar_is_chosen   (const char *icon_file, const char *home);

/* the user's own picture (a file to read), or NULL for none: AccountsService's answer, read on the system bus */
void          sw_avatar_lookup        (GCancellable *cancellable, GAsyncReadyCallback callback, gpointer data);
char         *sw_avatar_lookup_finish (GAsyncResult *result, GError **error);

/* the picture at `path` as it is sent: upright (EXIF orientation), its centre square scaled to `size`, a PNG made
 * from the pixels. NULL with `error` set when it is not a picture */
GBytes       *sw_avatar_prepare     (const char *path, int size, GError **error);
/* the SHA-256 of `png`, in hex */
char         *sw_avatar_hash        (GBytes *png);

typedef enum {
  SW_AVATAR_KEEP,     /* the store has what the phone has: nothing to do */
  SW_AVATAR_UPLOAD,   /* a picture the store does not have yet */
  SW_AVATAR_DELETE,   /* no picture any more, and the store kept one */
} SwAvatarStep;

/* what to do, from the hash of the picture sent last (`sent`, NULL: none, or deleted since) and of the picture now
 * (`now`, NULL: the user has none) */
SwAvatarStep  sw_avatar_step        (const char *sent, const char *now);

/* the hash of the picture last sent to the account `account` of the store at `store`, or NULL; and keeping it (NULL:
 * none there any more) */
char         *sw_avatar_sent_get    (const char *store, const char *account);
void          sw_avatar_sent_set    (const char *store, const char *account, const char *hash);

/* the store's copy brought up to date for the signed-in account `account` (its id) on `api`: `callback` gets the
 * store's answer (its User object, with avatar_url) when something was sent, an empty result when nothing had to be,
 * or the error. A review is posted whatever happens here. */
void          sw_avatar_sync        (SwApi *api, const char *account, GCancellable *cancellable,
                                     SwApiCallback callback, gpointer data);
/* the same with the picture known: `path` (NULL: the user has none) */
void          sw_avatar_sync_file   (SwApi *api, const char *account, const char *path, GCancellable *cancellable,
                                     SwApiCallback callback, gpointer data);
