/* cam-settings: see cam-settings.h. Settings' own look (libvibeos's settings pages): the small bar with ← and the
 * large title that collapses into it, cards titled in the accent, a switch at the end of each row, and a choice
 * opening a page of its choices with a check mark at the one picked. */
#include "cam-settings.h"

#include <glib/gi18n.h>
#include <vibeos.h>

typedef struct {
  const char *key;
  const char *title;
  const char *const *labels;
  const char *const *values;
  int         n;
  GtkWidget  *row;
} ListRow;

struct _CamSettings {
  GtkWidget        parent;
  GSettings       *settings;
  CamSettingsRows  rows;
  GtkWidget       *stack;
  GtkWidget       *root;         /* the first page */
  GPtrArray       *open;         /* the pages over it, the last on top */
  GtkWidget       *invert_row;
  GPtrArray       *lists;        /* ListRow * */
  GtkWidget       *bright, *location, *leveler, *gestures, *photos, *video;
};

G_DEFINE_FINAL_TYPE (CamSettings, cam_settings, GTK_TYPE_WIDGET)

enum { SIG_CLOSED, N_SIGNALS };
static guint signals[N_SIGNALS];

static void go_back (CamSettings *self);

/* ---- pages ----------------------------------------------------------------------------------------------------- */

static void
on_bar_back (VibeosTopBar *bar, CamSettings *self)
{
  go_back (self);
}

static GtkWidget *
page_new (CamSettings *self, const char *title, GtkWidget **content)
{
  GtkWidget *page = vibeos_settings_page_new (title, content);

  g_signal_connect (vibeos_settings_page_get_bar (page), "back", G_CALLBACK (on_bar_back), self);
  gtk_stack_add_child (GTK_STACK (self->stack), page);
  return page;
}

/* `page` (in the stack already) over the page on top */
static void
open_page (CamSettings *self, GtkWidget *page)
{
  g_ptr_array_add (self->open, page);
  gtk_stack_set_visible_child (GTK_STACK (self->stack), page);
}

/* the page on top closed: a picker goes, the Gestures page stays for the next time */
static void
close_page (CamSettings *self)
{
  GtkWidget *top = g_ptr_array_steal_index (self->open, self->open->len - 1);

  gtk_stack_set_visible_child (GTK_STACK (self->stack),
                               self->open->len ? self->open->pdata[self->open->len - 1] : self->root);
  if (g_object_get_data (G_OBJECT (top), "cam-picker"))
    gtk_stack_remove (GTK_STACK (self->stack), top);
}

static void
go_back (CamSettings *self)
{
  if (self->open->len)
    close_page (self);
  else
    g_signal_emit (self, signals[SIG_CLOSED], 0);
}

/* ---- rows ------------------------------------------------------------------------------------------------------ */

static GtkWidget *
link_row (GtkWidget *group, const char *title, GCallback clicked, CamSettings *self)
{
  GtkWidget *row = vibeos_list_row_new (title, NULL);

  g_signal_connect (row, "clicked", clicked, self);
  vibeos_card_list_append (VIBEOS_CARD_LIST (group), row);
  return row;
}

/* About: VibeOS's About sheet, as every VibeOS app has it */
static const VibeosAboutSection cam_legal[] = {
  { "libcamera", N_("The cameras are driven by <a href=\"https://libcamera.org/\">libcamera</a>, under the GNU LGPL "
                    "2.1 or later.") },
  { NULL }
};

static const VibeosAboutInfo cam_about = { .name = N_("Camera"), .icon_name = "vibeos.Camera", .legal = cam_legal };

static void
on_about (VibeosListRow *row, CamSettings *self)
{
  vibeos_about_present (GTK_WIDGET (self), &cam_about);
}

static GtkWidget *
switch_row (CamSettings *self, GtkWidget *group, const char *key, const char *title, const char *summary)
{
  return vibeos_settings_row_switch (group, NULL, title, summary, key ? self->settings : NULL, key);
}

static int
list_index (CamSettings *self, ListRow *list)
{
  g_autofree char *value = g_settings_get_string (self->settings, list->key);

  for (int i = 0; i < list->n; i++)
    if (g_str_equal (list->values[i], value))
      return i;
  return 0;
}

static void
show_list (CamSettings *self, ListRow *list)
{
  /* the row's summary: the chosen entry */
  vibeos_list_row_set_summary (VIBEOS_LIST_ROW (list->row), list->labels[list_index (self, list)]);
}

static void
on_picked (GtkWidget *picker, guint index, gpointer data)
{
  CamSettings *self = g_object_get_data (G_OBJECT (picker), "cam-settings");
  ListRow *list = data;

  g_settings_set_string (self->settings, list->key, list->values[index]);
}

static void
on_list_row (VibeosListRow *row, CamSettings *self)
{
  ListRow *list = g_object_get_data (G_OBJECT (row), "cam-list");
  g_autoptr (GStrvBuilder) b = g_strv_builder_new ();

  for (int i = 0; i < list->n; i++)
    g_strv_builder_add (b, list->labels[i]);
  g_auto (GStrv) labels = g_strv_builder_end (b);
  GtkWidget *picker = vibeos_settings_picker_new (list->title, (const char *const *) labels,
                                                  list_index (self, list), on_picked, list);

  g_object_set_data (G_OBJECT (picker), "cam-settings", self);
  g_object_set_data (G_OBJECT (picker), "cam-picker", GINT_TO_POINTER (1));
  g_signal_connect (vibeos_settings_page_get_bar (picker), "back", G_CALLBACK (on_bar_back), self);
  gtk_stack_add_child (GTK_STACK (self->stack), picker);
  open_page (self, picker);
}

static GtkWidget *
list_row (CamSettings *self, GtkWidget *group, const char *key, const char *title, const char *const *labels,
          const char *const *values, int n)
{
  ListRow *data = g_new0 (ListRow, 1);

  data->key = key;
  data->title = title;
  data->labels = labels;
  data->values = values;
  data->n = n;
  data->row = vibeos_list_row_new (title, NULL);
  g_object_set_data (G_OBJECT (data->row), "cam-list", data);
  g_signal_connect (data->row, "clicked", G_CALLBACK (on_list_row), self);
  vibeos_card_list_append (VIBEOS_CARD_LIST (group), data->row);
  g_ptr_array_add (self->lists, data);
  show_list (self, data);
  return data->row;
}

static void
on_gestures (VibeosListRow *row, CamSettings *self)
{
  open_page (self, g_object_get_data (G_OBJECT (self), "cam-gestures-page"));
}

static gboolean
on_key (GtkEventControllerKey *keys, guint keyval, guint keycode, GdkModifierType state, CamSettings *self)
{
  if (keyval != GDK_KEY_Escape && keyval != GDK_KEY_Back)
    return FALSE;
  go_back (self);
  return TRUE;
}

static void
on_changed (GSettings *settings, const char *key, CamSettings *self)
{
  for (guint i = 0; i < self->lists->len; i++)
    {
      ListRow *list = self->lists->pdata[i];

      if (g_str_equal (list->key, key))
        show_list (self, list);
    }
  if (g_str_equal (key, "volume-buttons-action"))
    {
      g_autofree char *action = g_settings_get_string (settings, key);

      /* "Invert volume buttons" means something only for Zoom */
      gtk_widget_set_sensitive (self->invert_row, g_str_equal (action, "zoom"));
    }
  if (g_str_equal (key, "save-location"))
    {
      g_autofree char *value = g_settings_get_string (settings, key);
      VibeosSwitch *toggle = VIBEOS_SWITCH (vibeos_settings_row_get_switch (self->location));

      if (vibeos_switch_get_active (toggle) != g_str_equal (value, "on"))
        vibeos_switch_set_active (toggle, g_str_equal (value, "on"));
    }
}

static void
on_location_switch (VibeosSwitch *toggle, GParamSpec *pspec, CamSettings *self)
{
  g_autofree char *value = g_settings_get_string (self->settings, "save-location");
  gboolean on = vibeos_switch_get_active (toggle);

  /* a three-way key (unset asks once): the switch writes on or off; the window asks GeoClue and turns it back off
   * if it refuses */
  if (on != g_str_equal (value, "on"))
    g_settings_set_string (self->settings, "save-location", on ? "on" : "off");
}

static void
cam_settings_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *min, int *nat,
                      int *min_base, int *nat_base)
{
  GtkWidget *child = gtk_widget_get_first_child (widget);

  gtk_widget_measure (child, orientation, for_size, min, nat, NULL, NULL);
}

static void
cam_settings_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  gtk_widget_allocate (gtk_widget_get_first_child (widget), width, height, -1, NULL);
}

static void
cam_settings_dispose (GObject *object)
{
  CamSettings *self = CAM_SETTINGS (object);
  GtkWidget *child;

  if (self->settings)
    g_signal_handlers_disconnect_by_data (self->settings, self);
  while ((child = gtk_widget_get_first_child (GTK_WIDGET (self))))
    gtk_widget_unparent (child);
  g_clear_object (&self->settings);
  g_clear_pointer (&self->lists, g_ptr_array_unref);
  g_clear_pointer (&self->open, g_ptr_array_unref);
  G_OBJECT_CLASS (cam_settings_parent_class)->dispose (object);
}

static void
cam_settings_class_init (CamSettingsClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = cam_settings_dispose;
  widget_class->measure = cam_settings_measure;
  widget_class->size_allocate = cam_settings_size_allocate;
  signals[SIG_CLOSED] = g_signal_new ("closed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                      G_TYPE_NONE, 0);
}

static void
cam_settings_init (CamSettings *self)
{
  self->lists = g_ptr_array_new_with_free_func (g_free);
  self->open = g_ptr_array_new ();
  gtk_widget_set_focusable (GTK_WIDGET (self), TRUE);
}

static void
build (CamSettings *self)
{
  static const char *const mirror_values[] = { "off", "on", "front" };
  static const char *const action_values[] = { "shutter", "focus", "mic-mute", "zoom", "default", "nothing" };
  static const char *mirror_labels[3], *action_labels[6];
  GtkWidget *content, *group;
  GtkEventController *keys = gtk_event_controller_key_new ();

  mirror_labels[0] = C_("mirror", "Off");
  mirror_labels[1] = C_("mirror", "On");
  mirror_labels[2] = _("Front facing camera only");
  action_labels[0] = _("Shutter");
  action_labels[1] = _("Focus");
  action_labels[2] = _("Microphone mute");
  action_labels[3] = _("Zoom");
  /* the keys keep their usual job: the volume */
  action_labels[4] = _("System default");
  action_labels[5] = _("Nothing");

  self->stack = gtk_stack_new ();
  gtk_stack_set_transition_type (GTK_STACK (self->stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
  gtk_stack_set_transition_duration (GTK_STACK (self->stack), 150);
  gtk_widget_add_css_class (self->stack, "cam-settings");

  /* the root page */
  self->root = page_new (self, _("Settings"), &content);
  group = vibeos_settings_group (content, _("General"));
  self->bright = switch_row (self, group, "bright-screen", _("Bright screen"), _("Locks brightness to 100%"));
  self->location = switch_row (self, group, NULL, _("Save location data"), _("Include GPS location in metadata"));
  {
    g_autofree char *value = g_settings_get_string (self->settings, "save-location");
    VibeosSwitch *toggle = VIBEOS_SWITCH (vibeos_settings_row_get_switch (self->location));

    vibeos_switch_set_active (toggle, g_str_equal (value, "on"));
    g_signal_connect (toggle, "notify::active", G_CALLBACK (on_location_switch), self);
  }
  switch_row (self, group, "shutter-sound", _("Shutter sound"), _("Play a sound on capture"));
  self->leveler = switch_row (self, group, "leveler", _("Leveler"), _("Indicator that shows device orientation"));
  self->gestures = link_row (group, _("Gestures"), G_CALLBACK (on_gestures), self);
  self->photos = vibeos_settings_group (content, _("Photos"));
  switch_row (self, self->photos, "photo-ffc-mirror", _("Mirror front camera"),
              _("Save front camera photos as they appear in the preview"));
  self->video = vibeos_settings_group (content, C_("settings", "Video"));
  list_row (self, self->video, "video-mirror-mode", _("Enable video mirroring"), mirror_labels, mirror_values, 3);
  /* last, About: the camera has no ⋮ (its top corners are the flash's and the flip's), so it is here */
  group = vibeos_settings_group (content, _("About"));
  link_row (group, _("About Camera"), G_CALLBACK (on_about), self);

  /* Gestures: one card per key the phone has; a GNOME phone has the volume keys */
  g_object_set_data (G_OBJECT (self), "cam-gestures-page", page_new (self, _("Gestures"), &content));
  group = vibeos_settings_group (content, _("Volume buttons"));
  list_row (self, group, "volume-buttons-action", _("Volume buttons action"), action_labels, action_values, 6);
  self->invert_row = switch_row (self, group, "volume-buttons-invert", _("Invert volume buttons"),
                                 _("Invert volume up and down behavior"));
  on_changed (self->settings, "volume-buttons-action", self);
  g_signal_connect (self->settings, "changed", G_CALLBACK (on_changed), self);

  gtk_stack_set_visible_child (GTK_STACK (self->stack), self->root);
  gtk_widget_set_parent (self->stack, GTK_WIDGET (self));
  g_signal_connect (keys, "key-pressed", G_CALLBACK (on_key), self);
  gtk_widget_add_controller (GTK_WIDGET (self), keys);
}

GtkWidget *
cam_settings_new (GSettings *settings, CamSettingsRows rows)
{
  CamSettings *self = g_object_new (CAM_TYPE_SETTINGS, NULL);

  self->settings = g_object_ref (settings);
  build (self);
  cam_settings_set_rows (self, rows);
  return GTK_WIDGET (self);
}

void
cam_settings_set_rows (CamSettings *self, CamSettingsRows rows)
{
  self->rows = rows;
  gtk_widget_set_visible (self->bright, rows & CAM_SETTINGS_BRIGHT);
  gtk_widget_set_visible (self->location, rows & CAM_SETTINGS_LOCATION);
  gtk_widget_set_visible (self->leveler, rows & CAM_SETTINGS_LEVELER);
  gtk_widget_set_visible (self->gestures, rows & CAM_SETTINGS_GESTURES);
  gtk_widget_set_visible (self->photos, rows & CAM_SETTINGS_FRONT);
  gtk_widget_set_visible (self->video, rows & CAM_SETTINGS_VIDEO);
}

void
cam_settings_reset (CamSettings *self)
{
  while (self->open->len)
    close_page (self);
  vibeos_settings_page_scroll_to_top (self->root);
}
