/* vibeos-dictate: Dictate, speech to text on the phone itself.
 *
 * A start button and a document: what is said appears in the document as it is said, recognised on the phone by
 * Moonshine or Vosk, by the language (dictate-engine.c), with nothing sent anywhere. The document is plain text,
 * edited as any other.
 *
 * Vibe, the assistant, was this program started with --agent until it became an app of its own (apps/vibe,
 * vibeos-vibe): that start, from a session file or a script of before, is handed to it. */
#include "dictate-env.h"
#include "dictate-window.h"

#include <errno.h>
#include <glib/gi18n.h>
#include <locale.h>
#include <string.h>
#include <unistd.h>
#include <vibeos.h>

#define APP_ID          "vibeos.Dictate"

static void
on_startup (GApplication *app, gpointer data)
{
  GtkCssProvider *css;

  /* the text follows Font size and Bold text; the stylesheet in sp and dp, over libvibeos's */
  vibeos_init_full (VIBEOS_INIT_SCALED_TEXT);
  css = vibeos_css_load_resource ("/vibeos/Dictate/dictate.css", GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
#if GTK_CHECK_VERSION (4, 20, 0)
  /* its @media (prefers-contrast: more) rules follow High contrast, which libvibeos sets on GTK's settings: a
   * provider of the app's own is not told by GTK */
  if (css)
    g_object_bind_property (gtk_settings_get_default (), "gtk-interface-contrast", css, "prefers-contrast",
                            G_BINDING_SYNC_CREATE);
#endif
  /* GStreamer's start-up, the sound server and the network, none waited for: the windows say what is missing */
  dictate_env_start ();
}

static void
on_activate (GApplication *app, gpointer data)
{
  GtkWindow *window = gtk_application_get_active_window (GTK_APPLICATION (app));

  if (!window)
    window = GTK_WINDOW (dictate_window_new (GTK_APPLICATION (app)));
  gtk_window_present (window);
}

/* "dictate": the FAB's start and stop, for other programs over D-Bus (org.gtk.Actions on /vibeos/Dictate) */
static void
on_dictate (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  GtkApplication *app = data;
  GtkWindow *window = gtk_application_get_active_window (app);

  if (!window)
    window = GTK_WINDOW (dictate_window_new (app));
  gtk_window_present (window);
  dictate_window_toggle_dictation (GTK_WIDGET (window));
}

/* vibeos-dictate --agent [--background] ...: Vibe's start of before, run as vibeos-vibe with the rest */
static int
start_vibe (int argc, char **argv)
{
  g_autofree char *vibe = g_build_filename (BINDIR, "vibeos-vibe", NULL);
  g_autoptr (GPtrArray) args = g_ptr_array_new ();

  g_ptr_array_add (args, vibe);
  for (int i = 1; i < argc; i++)
    if (!g_str_equal (argv[i], "--agent"))
      g_ptr_array_add (args, argv[i]);
  g_ptr_array_add (args, NULL);
  g_message ("Vibe is an app of its own now: starting %s", vibe);
  execv (vibe, (char **) args->pdata);
  /* a diagnostic on the terminal, as the log's: no window is shown for it */
  g_printerr ("Vibe is the vibeos-vibe package now, and %s did not start: %s\n", vibe, g_strerror (errno));
  return 1;
}

int
main (int argc, char **argv)
{
  g_autoptr (GtkApplication) app = NULL;

  setlocale (LC_ALL, "");
  bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);

  for (int i = 1; i < argc; i++)
    if (g_str_equal (argv[i], "--agent"))
      return start_vibe (argc, argv);

  /* Moonshine's ONNX Runtime on one thread: on both reference phones that recognises faster than on all eight
   * cores (0.22 against 0.32 s of work per second of speech on the S10e), and leaves the others idle. Set before
   * any thread starts. */
  g_setenv ("MOONSHINE_ORT_SINGLE_THREAD", "1", FALSE);
  /* no gst_init () here: with no plugin registry it forks the plugin scanner, and a driver that hangs under it
   * would keep the app from registering on the bus. It runs on a thread once the app is up (dictate_env_start) */

  app = gtk_application_new (APP_ID, G_APPLICATION_DEFAULT_FLAGS);
  {
    static const GActionEntry actions[] = {
      { .name = "dictate", .activate = on_dictate },
    };

    g_action_map_add_action_entries (G_ACTION_MAP (app), actions, G_N_ELEMENTS (actions), app);
  }
  g_signal_connect (app, "startup", G_CALLBACK (on_startup), NULL);
  g_signal_connect (app, "activate", G_CALLBACK (on_activate), NULL);
  return g_application_run (G_APPLICATION (app), argc, argv);
}
