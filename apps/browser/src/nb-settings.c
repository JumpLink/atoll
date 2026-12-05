/* nb-settings: the Settings page, in Settings' own look (libvibeos's settings pages): the small bar with ← and the
 * large title that collapses into it, the rows on cards (the general ones, then Privacy & security under its title in
 * the accent), a switch at the end of each switch row, and a choice (Search engine, Suggestions provider) opening a
 * page of its choices with the check mark at the one set. The home page is still set in its dialog (a switch and a
 * URL). Advanced share, Web debugging and LookLock are left out. */
#include "nb.h"
#include "nb-suggest.h"
#include "nb-widgets.h"

#include <vibeos.h>

typedef struct {
  NbTab     *t;
  GtkWidget *page, *engine_row, *provider_row, *home_row;
} Settings;

/* ---- switch rows: a tap anywhere on the row flips the switch, the switch the prefs.json key ---- */

typedef struct {
  const char *key;
  gboolean    fallback;
} SwitchPref;

static void
on_switch_changed (VibeosSwitch *sw, GParamSpec *pspec, const SwitchPref *p)
{
  nb_store_set_bool (nb->store, p->key, vibeos_switch_get_active (sw));
  nb_apply_settings ();
}

static void
switch_row (GtkWidget *group, const char *title, const char *summary, const SwitchPref *p)
{
  GtkWidget *row = vibeos_settings_row_switch (group, NULL, title, summary, NULL, NULL);
  VibeosSwitch *sw = VIBEOS_SWITCH (vibeos_settings_row_get_switch (row));

  vibeos_switch_set_active (sw, nb_store_get_bool (nb->store, p->key, p->fallback));
  g_signal_connect (sw, "notify::active", G_CALLBACK (on_switch_changed), (gpointer) p);
}

static const SwitchPref reach_mode = { "reachMode", FALSE };
static const SwitchPref fullscreen_shortcuts = { "fullscreenShortcuts", FALSE };
static const SwitchPref dynamic_popups = { "dynamicPopups", FALSE };
static const SwitchPref javascript = { "javascript", TRUE };
static const SwitchPref location = { "location", TRUE };
static const SwitchPref do_not_track = { "doNotTrack", FALSE };
static const SwitchPref cookies = { "cookies", TRUE };

/* ---- the choices: a page of them over Settings, the check mark at the one set; a tap writes it, and Settings shows
 * it once it is back on top (on_map) ---- */

static int
engine_index (void)
{
  const char *url = nb_store_get_string (nb->store, "searchEngine", NB_DEFAULT_ENGINE);
  for (int i = 0; nb_engine_urls[i]; i++)
    if (g_str_equal (nb_engine_urls[i], url))
      return i;
  return -1;
}

static int
provider_index (void)
{
  const char *id = nb_store_get_string (nb->store, "suggestionProvider", "GOOGLE");
  for (int i = 0; nb_suggest_ids[i]; i++)
    if (g_str_equal (nb_suggest_ids[i], id))
      return i;
  return -1;
}

static void
sync_choices (Settings *s)
{
  int e = engine_index (), p = provider_index ();

  vibeos_list_row_set_summary (VIBEOS_LIST_ROW (s->engine_row), e >= 0 ? nb_engine_names[e] : NULL);
  vibeos_list_row_set_summary (VIBEOS_LIST_ROW (s->provider_row), p >= 0 ? _(nb_suggest_names[p]) : NULL);
}

/* the picker's ←: the tab's top page goes (the picker) */
static void
on_picker_back (VibeosTopBar *bar, NbTab *t)
{
  nb_tab_pop_page (t);
}

/* `names` (marked for translation) on a picker page titled `title`, over Settings */
static void
open_picker (Settings *s, const char *title, const char *const *names, int selected, VibeosSettingsPicked picked)
{
  g_autoptr (GStrvBuilder) builder = g_strv_builder_new ();
  g_auto (GStrv) labels = NULL;
  GtkWidget *picker;

  for (int i = 0; names[i]; i++)
    g_strv_builder_add (builder, _(names[i]));
  labels = g_strv_builder_end (builder);
  picker = vibeos_settings_picker_new (title, (const char *const *) labels,
                                       selected >= 0 ? (guint) selected : G_MAXUINT, picked, NULL);
  g_signal_connect (vibeos_settings_page_get_bar (picker), "back", G_CALLBACK (on_picker_back), s->t);
  nb_tab_push_page (s->t, picker);
}

static void
on_engine_picked (GtkWidget *picker, guint index, gpointer data)
{
  nb_store_set_string (nb->store, "searchEngine", nb_engine_urls[index]);
}

static void
on_engine (VibeosListRow *row, Settings *s)
{
  open_picker (s, _("Search engine"), nb_engine_names, engine_index (), on_engine_picked);
}

static void
on_provider_picked (GtkWidget *picker, guint index, gpointer data)
{
  nb_store_set_string (nb->store, "suggestionProvider", nb_suggest_ids[index]);
}

static void
on_provider (VibeosListRow *row, Settings *s)
{
  open_picker (s, _("Suggestions provider"), nb_suggest_names, provider_index (), on_provider_picked);
}

/* ---- the home page ---- */

static void
sync_home_summary (Settings *s)
{
  vibeos_list_row_set_summary (VIBEOS_LIST_ROW (s->home_row), nb_home_autoload () ? nb_home_page () : _("Disabled"));
}

typedef struct {
  Settings  *s;
  GtkWidget *mark, *field;
} HomeEdit;

static void
on_home_check (GtkWidget *row, HomeEdit *h)
{
  gboolean on = !nb_mark_get_active (NB_MARK (h->mark));
  nb_mark_set_active (NB_MARK (h->mark), on);
  /* the URL field only while the switch is on */
  gtk_widget_set_sensitive (h->field, on);
}

static void
on_home_response (NbDialog *d, int response, HomeEdit *h)
{
  if (response == NB_RESPONSE_OK) {
    const char *url = gtk_editable_get_text (GTK_EDITABLE (nb_field_get_entry (h->field)));
    nb_store_set_string (nb->store, "homePage", url && *url ? url : NB_DEFAULT_HOME);
    nb_store_set_bool (nb->store, "homePageAutoload", nb_mark_get_active (NB_MARK (h->mark)));
  } else if (response == NB_RESPONSE_NEUTRAL) {
    nb_store_set_string (nb->store, "homePage", NB_DEFAULT_HOME);
    nb_store_set_bool (nb->store, "homePageAutoload", TRUE);
  }
  sync_home_summary (h->s);
}

static void
on_home (VibeosListRow *row, Settings *s)
{
  HomeEdit *h = g_new0 (HomeEdit, 1);
  NbDialog *d = nb_dialog_new (_("Select home page"));
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

  h->s = s;
  nb_dialog_set_message (d, _("Write the home page URL"));
  /* the checkbox "Enabled", then the outlined URL field (hint "Home page"), enabled only while the box is
   * checked */
  gtk_widget_add_css_class (box, "nb-home-edit");
  GtkWidget *check = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class (check, "nb-check-row");
  h->mark = nb_mark_new (NB_MARK_CHECK);
  nb_mark_set_active (NB_MARK (h->mark), nb_home_autoload ());
  gtk_box_append (GTK_BOX (check), h->mark);
  GtkWidget *label = nb_label (_("Enabled"), 14, "nb-check-text", FALSE);
  gtk_widget_set_valign (label, GTK_ALIGN_CENTER);
  gtk_box_append (GTK_BOX (check), label);
  GtkWidget *check_row = vibeos_pressable_new (check);
  gtk_accessible_update_property (GTK_ACCESSIBLE (check_row), GTK_ACCESSIBLE_PROPERTY_LABEL, _("Enabled"), -1);
  g_signal_connect (check_row, "clicked", G_CALLBACK (on_home_check), h);
  gtk_box_append (GTK_BOX (box), check_row);
  h->field = nb_field_new (_("Home page"), FALSE);
  GtkEntry *entry = nb_field_get_entry (h->field);
  gtk_editable_set_text (GTK_EDITABLE (entry), nb_home_page ());
  gtk_entry_set_input_purpose (entry, GTK_INPUT_PURPOSE_URL);
  gtk_widget_set_sensitive (h->field, nb_home_autoload ());
  gtk_box_append (GTK_BOX (box), h->field);
  nb_dialog_set_content (d, box);
  nb_dialog_add_button (d, _("Reset"), NB_RESPONSE_NEUTRAL);
  nb_dialog_add_button (d, _("Cancel"), NB_RESPONSE_CANCEL);
  nb_dialog_add_button (d, _("OK"), NB_RESPONSE_OK);
  g_object_set_data_full (G_OBJECT (d), "nb-data", h, (GDestroyNotify) g_free);
  g_signal_connect (d, "response", G_CALLBACK (on_home_response), h);
  nb_dialog_present (d, s->t->win);
}

/* ---- clear cookies ---- */

static void
on_clear_cookies (VibeosListRow *row, Settings *s)
{
  /* every cookie goes, then a long toast */
  nb_clear_cookies ();
  nb_toast_show (s->t->win, _("Cleared all the cookies"));
}

/* ---- the page ---- */

static void
on_back (VibeosTopBar *bar, Settings *s)
{
  nb_tab_pop_page (s->t);
}

/* back on top (a picker closed over it): the choices as they are now */
static void
on_map (GtkWidget *page, Settings *s)
{
  sync_choices (s);
}

static GtkWidget *
link_row (GtkWidget *group, const char *title, GCallback clicked, Settings *s)
{
  GtkWidget *row = vibeos_list_row_new (title, NULL);

  g_signal_connect (row, "clicked", clicked, s);
  vibeos_card_list_append (VIBEOS_CARD_LIST (group), row);
  return row;
}

GtkWidget *
nb_settings_page_new (NbTab *t)
{
  Settings *s = g_new0 (Settings, 1);
  GtkWidget *content, *group;

  s->t = t;
  s->page = vibeos_settings_page_new (_("Settings"), &content);
  g_object_set_data_full (G_OBJECT (s->page), "nb-settings", s, g_free);
  g_signal_connect (vibeos_settings_page_get_bar (s->page), "back", G_CALLBACK (on_back), s);
  g_signal_connect (s->page, "map", G_CALLBACK (on_map), s);

  group = vibeos_settings_group (content, NULL);
  s->engine_row = link_row (group, _("Search engine"), G_CALLBACK (on_engine), s);
  s->provider_row = link_row (group, _("Suggestions provider"), G_CALLBACK (on_provider), s);
  sync_choices (s);
  s->home_row = link_row (group, _("Home page"), G_CALLBACK (on_home), s);
  sync_home_summary (s);
  switch_row (group, _("Reach mode"), _("Relocate interface elements for easier one-hand usage"), &reach_mode);
  switch_row (group, _("Fullscreen shortcuts"), _("Force shortcuts to open in fullscreen mode"),
              &fullscreen_shortcuts);

  group = vibeos_settings_group (content, _("Privacy & security"));
  switch_row (group, _("Dynamic popups"), _("Allow JavaScript to open popups without user interaction"),
              &dynamic_popups);
  switch_row (group, "JavaScript", _("Enable JavaScript"), &javascript);
  switch_row (group, _("Location"), _("Allow websites to request access to your location"), &location);
  switch_row (group, _("Do Not Track"), _("Send a Do Not Track request to websites you visit"), &do_not_track);
  switch_row (group, _("Cookies"), _("Allow websites to save and load cookies"), &cookies);
  link_row (group, _("Clear cookies"), G_CALLBACK (on_clear_cookies), s);
  return s->page;
}
