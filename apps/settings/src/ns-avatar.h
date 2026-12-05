/* The user's picture (Settings › Users), as AccountsService keeps it: a picture chosen by the user is made into a
 * square PNG and handed to AccountsService (SetIconFile), which keeps its own copy; an empty file name takes the copy
 * away again, and AccountsService then gives ~/.face as the picture (VibeOS's logo, vibeos-default-face), as for a
 * user who never chose one. The app's and the tests'. */
#pragma once

#include <gio/gio.h>

/* the side of the square picture, in px */
#define NS_AVATAR_SIZE 512
/* the largest picture AccountsService takes from a user (it refuses a larger file) */
#define NS_AVATAR_MAX_BYTES (1024 * 1024)

/* `source` (any picture GdkPixbuf reads, turned as its EXIF orientation says) cut to its centre square and scaled to
 * `size` px, as a PNG at `dest`, NS_AVATAR_MAX_BYTES at most: a picture with transparency that would be larger is
 * put on white. FALSE with `error` set when it is not a picture */
gboolean    ns_avatar_square_png  (GFile *source, const char *dest, int size, GError **error);
/* the same in a thread; the result is ns_avatar_square_png_finish's */
void        ns_avatar_square_png_async  (GFile *source, const char *dest, int size, GCancellable *cancellable,
                                         GAsyncReadyCallback callback, gpointer data);
gboolean    ns_avatar_square_png_finish (GAsyncResult *result, GError **error);

/* whether AccountsService's IconFile is a picture the user chose (its own copy, or a picture set by another
 * program), rather than the default it gives without one: ~/.face in the user's home `home`, or nothing */
gboolean    ns_avatar_is_chosen   (const char *icon_file, const char *home);
/* the file to show for IconFile `icon_file`: it, when it is a picture file that can be read (not a huge one),
 * else ~/.face in `home`, else VibeOS's logo `fallback`; NULL when none of them is (the generic icon then). Newly
 * allocated */
char       *ns_avatar_shown_file  (const char *icon_file, const char *home, const char *fallback);

/* AccountsService's SetIconFile on the user at `user_path` (an object path of org.freedesktop.Accounts) on `system`:
 * `file` the new picture, "" to have none. Polkit lets the active user change their own without asking; anywhere
 * else it may ask (interactive authorization) */
void        ns_avatar_set         (GDBusConnection *system, const char *user_path, const char *file,
                                   GCancellable *cancellable, GAsyncReadyCallback callback, gpointer data);
gboolean    ns_avatar_set_finish  (GDBusConnection *system, GAsyncResult *result, GError **error);
