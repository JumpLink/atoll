/* The Settings page (fm-settings.h): Settings' own look (libvibeos's settings pages): the small bar with ← and the
 * large title that collapses into it, cards titled in the accent, a switch at the end of each row. */
#include "fm-settings.h"

#include <glib/gi18n.h>
#include <vibeos.h>

static void
on_back (VibeosTopBar *bar, FmShell *shell)
{
  fm_shell_back (shell);
}

static void
switch_row (GtkWidget *group, GSettings *settings, const char *key, const char *title)
{
  vibeos_settings_row_switch (group, NULL, title, NULL, settings, key);
}

GtkWidget *
fm_settings_page_new (FmShell *shell)
{
  GtkWidget *content, *page = vibeos_settings_page_new (_("Settings"), &content);
  GtkWidget *group;

  g_signal_connect (vibeos_settings_page_get_bar (page), "back", G_CALLBACK (on_back), shell);
  /* File Manager+'s own categories, with only what applies on a Linux phone */
  group = vibeos_settings_group (content, _("View"));
  switch_row (group, shell->settings, "show-hidden", _("Show hidden files"));
  switch_row (group, shell->settings, "show-thumbnails", _("Show thumbnails"));
  group = vibeos_settings_group (content, _("Recycle Bin Settings"));
  switch_row (group, shell->settings, "use-recycle-bin", _("Use Recycle bin by default"));
  switch_row (group, shell->settings, "recycle-confirmation", _("Show recycle confirmation"));
  group = vibeos_settings_group (content, _("Advanced Settings"));
  switch_row (group, shell->settings, "show-history", _("Show history"));
  switch_row (group, shell->settings, "show-system", _("Show system storage"));
  return page;
}
