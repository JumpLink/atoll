/* The Settings page: switch rows bound to GSettings on Settings' cards, under a bar of its own whose ← is the shell's
 * Back. */
#pragma once

#include <gtk/gtk.h>

#include "fm-window.h"

G_BEGIN_DECLS

GtkWidget *fm_settings_page_new (FmShell *shell);

G_END_DECLS
