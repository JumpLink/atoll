/* @APP_NAME@: a VibeOS app on GTK 4 and libvibeos. */
#include <gtk/gtk.h>
#include <vibeos.h>

/* once, before any window: libvibeos's stylesheet and colours, which follow the system's theme */
static void
on_startup (GApplication *app, gpointer data)
{
  vibeos_init ();
}

static void
on_tap (GtkWidget *button, gpointer data)
{
  static int taps;
  g_autofree char *text = g_strdup_printf ("Tapped %d times", ++taps);

  gtk_label_set_text (GTK_LABEL (data), text);
}

static void
on_activate (GApplication *app, gpointer data)
{
  GtkWindow *window = gtk_application_get_active_window (GTK_APPLICATION (app));

  if (!window) {
    GtkWidget *column = gtk_box_new (GTK_ORIENTATION_VERTICAL, 24);
    GtkWidget *title = gtk_label_new ("@APP_NAME@");
    GtkWidget *count = gtk_label_new ("Tap the button");
    GtkWidget *button = vibeos_text_button_new ("Tap me");

    gtk_widget_set_valign (column, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class (title, "title-1");
    gtk_box_append (GTK_BOX (column), title);
    gtk_box_append (GTK_BOX (column), count);
    gtk_box_append (GTK_BOX (column), button);
    g_signal_connect (button, "clicked", G_CALLBACK (on_tap), count);

    window = GTK_WINDOW (vibeos_window_new (GTK_APPLICATION (app)));
    gtk_window_set_title (window, "@APP_NAME@");
    vibeos_window_set_content (window, column);
  }
  gtk_window_present (window);
}

int
main (int argc, char **argv)
{
  g_autoptr (GtkApplication) app = gtk_application_new (APP_ID, G_APPLICATION_DEFAULT_FLAGS);

  g_signal_connect (app, "startup", G_CALLBACK (on_startup), NULL);
  g_signal_connect (app, "activate", G_CALLBACK (on_activate), NULL);
  return g_application_run (G_APPLICATION (app), argc, argv);
}
