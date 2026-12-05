/* The System update: VibeOS itself, as Android's "System update" shows it.
 *
 * The store answers it as one entry, first (sw-updates.h: sw_updates_get_system): the vibeos version it brings, its
 * download, the changelog entries between the installed version and it, and whether it restarts the phone ("restart":
 * only when it moves what needs one, such as the kernel, the device package, the shell or the session). App Installer
 * installs it (SystemUpdate: sw-installer.h), and its helper says at the end whether what it changed needs a restart;
 * then the phone restarts when its owner chooses ("Restart now": logind's Reboot, as the power menu and Settings'
 * Restart do).
 *
 * One view of it, kept up to date by itself (SystemView): on Mine as a card first on the sheet, and as a page of its
 * own with the whole changelog (Settings > System > System updates opens that page: the app action
 * "show-system-update"). It shows:
 *   - an update to install: VibeOS 0.1.7, its size (and that the phone restarts at the end, when it does), Update;
 *   - one being installed: what it is doing and how far, with no Cancel (dpkg is never stopped halfway); the phone
 *     can be used meanwhile, and the view stays up while Software's own files are replaced under it;
 *   - one installed that needs a restart: "Restart now" (one that needs none is simply done);
 *   - one refused or failed: App Installer's sentence, and Try again while the store still has it.
 *
 * Update on a network that counts the data (a phone's mobile data) asks first while the update setting is "On Wi-Fi
 * only", as Android does: a system update is large. Update all starts the System update first and queues the apps'
 * updates behind it (sw-installer.h holds them while it runs). */
#include "sw-pages.h"
#include "sw-check.h"
#include "sw-installer.h"
#include "sw-json.h"
#include "sw-updates.h"
#include "sw-widgets.h"
#include "sw-window.h"

#include <glib/gi18n.h>
#include <string.h>

typedef struct {
  GtkWidget *box, *info, *version, *caption, *status, *bar, *button;
  gboolean   on_page;   /* the page's view: no tap to open the page */
} SystemView;

/* "1:0.1.7" as people read it */
static char *
display_version (const char *version)
{
  const char *colon = version ? strchr (version, ':') : NULL;

  return g_strdup (colon ? colon + 1 : version ? version : "");
}

/* ---- restarting the phone -------------------------------------------------------------------------------------- */

static void
on_reboot (GObject *source, GAsyncResult *res, gpointer data)
{
  g_autoptr (GtkWidget) from = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GVariant) reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), res, &error);

  if (!reply)
    {
      g_dbus_error_strip_remote_error (error);
      /* TRANSLATORS: %s is the system's own reason */
      g_autofree char *text = g_strdup_printf (_("The phone could not be restarted: %s"), error->message);

      sw_window_toast (from, text);
    }
}

/* logind's restart, as the power menu's Restart does it (the default reboot mode: this system again) */
static void
restart_phone (GtkWidget *from)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GDBusConnection) sys = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, &error);
  g_autoptr (GVariant) reply = NULL;

  if (!sys)
    {
      sw_window_toast (from, _("The phone could not be restarted. Restart it from the power menu."));
      return;
    }
  reply = g_dbus_connection_call_sync (sys, "org.freedesktop.login1", "/org/freedesktop/login1",
                                       "org.freedesktop.login1.Manager", "SetRebootParameter",
                                       g_variant_new ("(s)", ""), NULL, G_DBUS_CALL_FLAGS_NONE, 3000, NULL, NULL);
  g_dbus_connection_call (sys, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager",
                          "Reboot", g_variant_new ("(b)", TRUE), NULL,
                          G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION, -1, NULL, on_reboot,
                          g_object_ref (from));
}

/* ---- starting it ----------------------------------------------------------------------------------------------- */

typedef struct {
  GtkWidget *from;
  gboolean   apps;      /* Update all: the apps' updates after it */
} Start;

static void
start_free (Start *start)
{
  g_object_unref (start->from);
  g_free (start);
}

static void
start_now (Start *start)
{
  SwInstaller *installer = sw_installer_get_default ();
  SwUpdates *updates = sw_updates_get_default ();
  const SwSystem *system = sw_installer_get_system (installer);

  /* the System update first (not again when it waits for a restart): the jobs queued after it wait for it */
  if (sw_updates_get_system (updates) && !sw_installer_system_busy (installer)
      && !(system->phase == SW_SYSTEM_DONE && system->restart))
    sw_installer_system_update (installer);
  if (start->apps)
    {
      g_autoptr (GPtrArray) list = sw_updates_list (updates);

      for (guint i = 0; i < list->len; i++)
        {
          JsonObject *app = sw_json_object (g_ptr_array_index (list, i), "app");

          sw_installer_install (installer, sw_json_string (app, "package"), sw_json_string (app, "name"),
                                start->from);
        }
    }
  start_free (start);
}

static void
on_data_answer (VibeosDialog *dialog, int response, Start *start)
{
  if (response == VIBEOS_RESPONSE_OK)
    start_now (start);
  else
    start_free (start);
}

static guint64
download_size (gboolean apps)
{
  SwUpdates *updates = sw_updates_get_default ();
  guint64 size = sw_json_int (sw_updates_get_system (updates), "download_size", 0);

  if (apps)
    {
      g_autoptr (GPtrArray) list = sw_updates_list (updates);

      for (guint i = 0; i < list->len; i++)
        size += sw_json_int (g_ptr_array_index (list, i), "download_size", 0);
    }
  return size;
}

static void
on_network_known (gpointer data)
{
  Start *start = data;
  g_autoptr (GSettingsSchema) schema = g_settings_schema_source_lookup (g_settings_schema_source_get_default (),
                                                                         "vibeos.Software", TRUE);
  g_autoptr (GSettings) settings = schema ? g_settings_new ("vibeos.Software") : NULL;
  g_autofree char *mode = settings ? g_settings_get_string (settings, "update-mode") : g_strdup ("wifi");
  g_autofree char *size = NULL, *text = NULL;
  VibeosDialog *dialog;

  /* a tap is a yes on any network but one that counts the data, unless the setting says any network */
  if (!g_strcmp0 (mode, "always") || !g_network_monitor_get_network_metered (g_network_monitor_get_default ())
      || !sw_updates_get_system (sw_updates_get_default ()))
    {
      start_now (start);
      return;
    }
  size = sw_format_size (download_size (start->apps));
  dialog = vibeos_dialog_new (_("Use mobile data?"));
  /* TRANSLATORS: %s is the size of the download ("58 MB") */
  text = *size ? g_strdup_printf (_("The system update downloads %s, and this network counts the data."), size)
               : g_strdup (_("The system update is a large download, and this network counts the data."));
  vibeos_dialog_set_message (dialog, text);
  vibeos_dialog_add_button (dialog, _("Cancel"), VIBEOS_RESPONSE_CANCEL);
  vibeos_dialog_add_button (dialog, _("Download"), VIBEOS_RESPONSE_OK);
  g_signal_connect (dialog, "response", G_CALLBACK (on_data_answer), start);
  vibeos_dialog_present (dialog, start->from);
}

/* the System update (and with `apps`, every app's update after it), after the question on a counted network */
void
sw_system_start (GtkWidget *from, gboolean apps)
{
  Start *start = g_new0 (Start, 1);

  start->from = g_object_ref (from);
  start->apps = apps;
  sw_api_when_network_known (on_network_known, start);
}

/* ---- the view -------------------------------------------------------------------------------------------------- */

static void
on_button (GtkWidget *button, SystemView *v)
{
  const SwSystem *system = sw_installer_get_system (sw_installer_get_default ());

  if (system->phase == SW_SYSTEM_DONE && system->restart)
    restart_phone (button);
  else
    sw_system_start (button, FALSE);
}

static void
on_info (GtkWidget *info, SystemView *v)
{
  sw_window_push (info, sw_system_page_new ());
}

/* whether there is anything to show: an update to install, one running, one that ended and has something to say */
static gboolean
system_shown (void)
{
  const SwSystem *system = sw_installer_get_system (sw_installer_get_default ());

  if (sw_updates_get_system (sw_updates_get_default ()))
    return TRUE;
  switch (system->phase)
    {
    case SW_SYSTEM_STARTING:
    case SW_SYSTEM_RUNNING:
    case SW_SYSTEM_REFUSED:
    case SW_SYSTEM_FAILED:
      return TRUE;
    case SW_SYSTEM_DONE:
      return system->restart;
    default:
      return FALSE;
    }
}

static void
view_update (SystemView *v)
{
  SwInstaller *installer = sw_installer_get_default ();
  const SwSystem *system = sw_installer_get_system (installer);
  JsonObject *entry = sw_updates_get_system (sw_updates_get_default ());
  gboolean busy = sw_installer_system_busy (installer);
  gboolean restart = system->phase == SW_SYSTEM_DONE && system->restart;
  /* the version it brings; with none to install, the one there is */
  const char *version = entry ? sw_json_string (entry, "version")
                        : system->version ? system->version : sw_installer_get_installed (installer, "vibeos");
  g_autofree char *shown = display_version (version);
  g_autofree char *title = NULL, *size = NULL, *status = NULL;
  const char *action = NULL;

  gtk_widget_set_visible (v->box, v->on_page || system_shown ());
  /* the name and the version, as the store and About phone write them */
  title = *shown ? g_strdup_printf ("VibeOS %s", shown) : g_strdup ("VibeOS");
  gtk_label_set_text (GTK_LABEL (v->version), title);

  size = entry ? sw_format_size (sw_json_int (entry, "download_size", 0)) : g_strdup ("");
  if (busy)
    gtk_label_set_text (GTK_LABEL (v->caption), _("You can keep using the phone while it installs."));
  else if (restart)
    gtk_label_set_text (GTK_LABEL (v->caption), _("Installed. The phone restarts to finish it."));
  else if (entry && sw_check_system_restarts (entry))
    {
      /* TRANSLATORS: %s is the download's size ("58 MB") */
      g_autofree char *text = *size ? g_strdup_printf (_("%s · The phone restarts at the end"), size)
                                    : g_strdup (_("The phone restarts at the end"));

      gtk_label_set_text (GTK_LABEL (v->caption), text);
    }
  else if (entry)
    gtk_label_set_text (GTK_LABEL (v->caption), size);   /* no restart: its size alone */
  else
    gtk_label_set_text (GTK_LABEL (v->caption), _("VibeOS is up to date."));
  gtk_widget_set_visible (v->caption, *gtk_label_get_text (GTK_LABEL (v->caption)) != '\0');

  if (busy)
    status = sw_system_describe (system);
  else if ((system->phase == SW_SYSTEM_REFUSED || system->phase == SW_SYSTEM_FAILED || restart) && system->message)
    status = g_strdup (system->message);
  gtk_label_set_text (GTK_LABEL (v->status), status ? status : "");
  gtk_widget_set_visible (v->status, status != NULL);
  gtk_widget_set_visible (v->bar, busy);
  if (busy)
    sw_progress_set_percent (SW_PROGRESS (v->bar), system->phase == SW_SYSTEM_RUNNING ? system->percent : -1);

  if (restart)
    action = _("Restart now");
  else if (!busy && entry)
    action = system->phase == SW_SYSTEM_REFUSED || system->phase == SW_SYSTEM_FAILED ? _("Try again") : _("Update");
  if (action)
    sw_button_set_label (v->button, action);
  gtk_widget_set_visible (v->button, action != NULL);
}

static void
on_system_changed (SwInstaller *installer, GtkWidget *box)
{
  view_update (g_object_get_data (G_OBJECT (box), "sw-system-view"));
}

static void
on_updates_changed (SwUpdates *updates, GtkWidget *box)
{
  view_update (g_object_get_data (G_OBJECT (box), "sw-system-view"));
}

static GtkWidget *
view_new (gboolean on_page)
{
  SystemView *v = g_new0 (SystemView, 1);
  GtkWidget *column = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);

  v->on_page = on_page;
  v->box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
  gtk_widget_add_css_class (v->box, "sw-system");
  g_object_set_data_full (G_OBJECT (v->box), "sw-system-view", v, g_free);

  v->version = sw_label_new ("", "sw-system-version");
  gtk_box_append (GTK_BOX (column), v->version);
  v->caption = sw_label_new ("", "sw-caption");
  gtk_box_append (GTK_BOX (column), v->caption);
  if (on_page)
    v->info = column;
  else
    {
      /* the card opens the page: what is new in it, all of it */
      v->info = vibeos_pressable_new (column);
      gtk_widget_add_css_class (v->info, "sw-system-info");
      gtk_accessible_update_property (GTK_ACCESSIBLE (v->info), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                      _("System update: what's new"), -1);
      g_signal_connect (v->info, "clicked", G_CALLBACK (on_info), v);
    }
  gtk_box_append (GTK_BOX (v->box), v->info);

  v->status = sw_label_new ("", "sw-job-line");
  gtk_box_append (GTK_BOX (v->box), v->status);
  v->bar = sw_progress_bar_new (4);
  gtk_box_append (GTK_BOX (v->box), v->bar);
  v->button = sw_button_new (_("Update"), SW_BUTTON_FILLED);
  gtk_widget_set_halign (v->button, GTK_ALIGN_START);
  g_signal_connect (v->button, "clicked", G_CALLBACK (on_button), v);
  gtk_box_append (GTK_BOX (v->box), v->button);

  g_signal_connect_object (sw_installer_get_default (), "system-changed", G_CALLBACK (on_system_changed), v->box, 0);
  g_signal_connect_object (sw_updates_get_default (), "changed", G_CALLBACK (on_updates_changed), v->box, 0);
  view_update (v);
  return v->box;
}

/* Mine's card: the section's header and the view, there while there is something to show */
GtkWidget *
sw_system_card_new (void)
{
  GtkWidget *section = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0), *view = view_new (FALSE);

  gtk_widget_add_css_class (section, "sw-mine-section");
  gtk_box_append (GTK_BOX (section), sw_section_header_new (_("System update"), NULL, NULL, NULL, NULL));
  gtk_box_append (GTK_BOX (section), view);
  /* the section goes with its view */
  g_object_bind_property (view, "visible", section, "visible", G_BINDING_SYNC_CREATE);
  return section;
}

/* ---- the page -------------------------------------------------------------------------------------------------- */

typedef struct {
  GtkWidget *page, *notes;
} SystemPage;

/* the API's text blocks: paragraphs, bullets and numbered lists (as the app page shows them) */
static void
add_blocks (GtkWidget *box, JsonArray *blocks)
{
  for (guint i = 0; blocks && i < json_array_get_length (blocks); i++)
    {
      JsonObject *block = sw_json_array_object (blocks, i);
      const char *type = sw_json_string (block, "type");
      JsonArray *items = sw_json_array (block, "items");

      if (!g_strcmp0 (type, "paragraph") && sw_json_string (block, "text"))
        gtk_box_append (GTK_BOX (box), sw_label_new (sw_json_string (block, "text"), "sw-body-text"));
      else if (items)
        for (guint j = 0; j < json_array_get_length (items); j++)
          {
            JsonNode *node = json_array_get_element (items, j);
            const char *item = JSON_NODE_HOLDS_VALUE (node) ? json_node_get_string (node) : NULL;
            g_autofree char *line = NULL;

            if (!item)
              continue;
            line = !g_strcmp0 (type, "numbered") ? g_strdup_printf ("%u.  %s", j + 1, item)
                                                 : g_strdup_printf ("•  %s", item);
            gtk_box_append (GTK_BOX (box), sw_label_new (line, "sw-body-item"));
          }
    }
}

static void
notes_update (SystemPage *s)
{
  JsonObject *entry = sw_updates_get_system (sw_updates_get_default ());
  JsonArray *changelog = sw_json_array (entry, "changelog");
  GtkWidget *child;

  while ((child = gtk_widget_get_first_child (s->notes)))
    gtk_box_remove (GTK_BOX (s->notes), child);
  if (!changelog || !json_array_get_length (changelog))
    return;
  gtk_box_append (GTK_BOX (s->notes), sw_section_header_new (_("What's new"), NULL, NULL, NULL, NULL));
  for (guint i = 0; i < json_array_get_length (changelog); i++)
    {
      JsonObject *release = sw_json_array_object (changelog, i);
      JsonArray *notes = sw_json_array (release, "notes");
      const char *version = sw_json_string (release, "version");
      g_autofree char *date = sw_format_date (sw_json_string (release, "date"));
      g_autofree char *line = NULL;
      GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);

      if (!version)
        continue;
      /* TRANSLATORS: the version's number, then the date it came out */
      line = date ? g_strdup_printf (_("Version %s · %s"), version, date) : g_strdup_printf (_("Version %s"), version);
      gtk_box_append (GTK_BOX (s->notes), sw_label_new (line, "sw-caption-padded"));
      gtk_widget_add_css_class (box, "sw-description");
      add_blocks (box, notes);
      if (!notes || !json_array_get_length (notes))
        gtk_box_append (GTK_BOX (box), sw_label_new (_("No changes were listed for this version."), "sw-body-text"));
      gtk_box_append (GTK_BOX (s->notes), box);
    }
}

static void
on_page_updates_changed (SwUpdates *updates, GtkWidget *page)
{
  notes_update (g_object_get_data (G_OBJECT (page), "sw-system-page"));
}

GtkWidget *
sw_system_page_new (void)
{
  SystemPage *s = g_new0 (SystemPage, 1);
  GtkWidget *column = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

  s->page = sw_page_new (_("System update"));
  g_object_set_data_full (G_OBJECT (s->page), "sw-system-page", s, g_free);
  gtk_widget_add_css_class (column, "sw-system-page");
  gtk_box_append (GTK_BOX (column), view_new (TRUE));
  s->notes = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_append (GTK_BOX (column), s->notes);
  sw_page_set_body (s->page, sw_scroll_new (column));
  g_signal_connect_object (sw_updates_get_default (), "changed", G_CALLBACK (on_page_updates_changed), s->page, 0);
  notes_update (s);
  /* the page is where the update is looked for: an answer an hour old is asked again */
  sw_updates_check_if_stale (sw_updates_get_default ());
  return s->page;
}
