/* Settings (msg-settings.h), as Settings' own pages look (libvibeos's settings pages). */
#include "msg-settings.h"

#include <glib/gi18n.h>
#include <vibeos.h>

struct _MsgSettings {
  GtkWidget parent;
  GSettings *settings;

  GtkWidget *box;
};

G_DEFINE_FINAL_TYPE (MsgSettings, msg_settings, GTK_TYPE_WIDGET)

enum { CLOSED, SHOW_ADVANCED, N_SIGNALS };
static guint signals[N_SIGNALS];

static void
on_advanced_clicked (GtkWidget *row, gpointer data)
{
  g_signal_emit (data, signals[SHOW_ADVANCED], 0);
}

static void
on_up (MsgSettings *self)
{
  g_signal_emit (self, signals[CLOSED], 0);
}

static void
msg_settings_dispose (GObject *object)
{
  MsgSettings *self = MSG_SETTINGS (object);

  g_clear_pointer (&self->box, gtk_widget_unparent);
  g_clear_object (&self->settings);
  G_OBJECT_CLASS (msg_settings_parent_class)->dispose (object);
}

static void
msg_settings_class_init (MsgSettingsClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = msg_settings_dispose;
  gtk_widget_class_set_layout_manager_type (widget_class, GTK_TYPE_BIN_LAYOUT);
  gtk_widget_class_set_css_name (widget_class, "msg-settings");
  signals[CLOSED] = g_signal_new ("closed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                  G_TYPE_NONE, 0);
  signals[SHOW_ADVANCED] = g_signal_new ("show-advanced", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
                                         NULL, G_TYPE_NONE, 0);
}

static void
msg_settings_init (MsgSettings *self)
{
}

/* a settings page: @title's bar over a card, which @list is set to */
static MsgSettings *
settings_page (const char *title, GtkWidget **list)
{
  MsgSettings *self = g_object_new (MSG_TYPE_SETTINGS, NULL);
  GtkWidget *content;

  self->settings = g_settings_new ("vibeos.Messaging");
  self->box = vibeos_settings_page_new (title, &content);
  gtk_widget_set_parent (self->box, GTK_WIDGET (self));
  g_signal_connect_swapped (vibeos_settings_page_get_bar (self->box), "back", G_CALLBACK (on_up), self);
  *list = vibeos_settings_group (content, NULL);
  return self;
}

static void
switch_row (MsgSettings *self, GtkWidget *list, const char *title, const char *summary, const char *key)
{
  vibeos_settings_row_switch (list, NULL, title, summary, self->settings, key);
}

GtkWidget *
msg_settings_new (void)
{
  GtkWidget *list, *advanced;
  MsgSettings *self = settings_page (_("Messages settings"), &list);

  /* what this app acts on, less what msg-settings.h leaves out */
  switch_row (self, list, _("Hear outgoing message sounds"), NULL, "send-sound");
  switch_row (self, list, _("Swipe to delete"), _("Swipe to the right to delete a conversation"),
              "swipe-right-deletes");
  /* the sub-page: the SIM's settings */
  advanced = vibeos_list_row_new (_("Advanced"), _("SMS delivery reports"));
  g_signal_connect (advanced, "clicked", G_CALLBACK (on_advanced_clicked), self);
  vibeos_card_list_append (VIBEOS_CARD_LIST (list), advanced);
  return GTK_WIDGET (self);
}

GtkWidget *
msg_settings_new_advanced (void)
{
  GtkWidget *list;
  MsgSettings *self = settings_page (_("Advanced"), &list);

  /* the SIM's settings, less their MMS ones (msg-settings.h) */
  switch_row (self, list, _("SMS delivery reports"), _("Request a delivery report for each SMS you send"),
              "delivery-reports");
  return GTK_WIDGET (self);
}
