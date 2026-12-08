/* A package handed to App Installer (vibeos.Installer1.InstallFile, apps/installer/data/vibeos.Installer1.xml).
 * App Installer asks the user (its sheet, then polkit's password dialog) and does the install; devd only follows the
 * job: its Progress and Finished signals, which App Installer sends to the caller alone. Nothing here can answer the
 * question for the user. */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

typedef struct _DevdInstall DevdInstall;

/* App Installer's status ("reading", "asking", "waiting-for-auth", "installing"…), percent -1 when not known */
typedef void (*DevdInstallProgress) (const char *status, int percent, gpointer data);
/* its result, "done", "cancelled", "refused" or "failed", and its sentence for the user; once, last */
typedef void (*DevdInstallDone)     (const char *result, const char *message, gpointer data);

/* asks App Installer to install the .deb at `path` (absolute); NULL with the reason when it cannot be asked */
DevdInstall *devd_install_start  (const char *path, DevdInstallProgress progress, DevdInstallDone done, gpointer data,
                                  GError **error);
/* asks App Installer to stop it (it stops before the real transaction, and during the download) */
void         devd_install_cancel (DevdInstall *install);
/* no more callbacks */
void         devd_install_free   (DevdInstall *install);

G_END_DECLS
