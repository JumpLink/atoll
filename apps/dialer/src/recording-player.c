/* The player of a call's recording (recording-player.h). */
#include "recording-player.h"
#include "call-dates.h"
#include "calls-client.h"

#include <glib/gi18n.h>
#include <gst/gst.h>
#include <vibeos.h>

#define TICK_MS 200             /* the position shown again, while it plays */

typedef struct
{
  VibeosDialog *dialog;
  GstElement *playbin;
  guint bus_watch;
  guint tick_id;
  GtkWidget *button, *scale, *position, *length, *error;
  gint64 duration;              /* ns; -1 while it is not known */
  gboolean playing;             /* asked to play (the pipeline gets there a moment later) */
  gboolean ended;               /* played to its end: Play starts it again */
  gboolean closed;
} Player;

/* "1:05", "1:02:05" */
static char *
time_text (gint64 ns)
{
  gint64 s = MAX (ns, 0) / GST_SECOND;

  if (s >= 3600)
    return g_strdup_printf ("%d:%02d:%02d", (int) (s / 3600), (int) (s / 60 % 60), (int) (s % 60));
  return g_strdup_printf ("%d:%02d", (int) (s / 60), (int) (s % 60));
}

static void
show_position (Player *player, gint64 ns)
{
  g_autofree char *text = time_text (ns);

  gtk_label_set_text (GTK_LABEL (player->position), text);
  gtk_range_set_value (GTK_RANGE (player->scale), (double) MAX (ns, 0) / GST_SECOND);
}

static void
show_button (Player *player)
{
  vibeos_fab_set_icon (VIBEOS_PRESSABLE (player->button),
                       player->playing ? "dialer-pause-filled-symbolic" : "dialer-play-filled-symbolic");
  gtk_accessible_update_property (GTK_ACCESSIBLE (player->button), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                  player->playing ? _("Pause") : _("Play"), -1);
}

/* the length, once the file has been read that far */
static void
query_duration (Player *player)
{
  gint64 duration;
  g_autofree char *text = NULL;

  if (!gst_element_query_duration (player->playbin, GST_FORMAT_TIME, &duration) || duration <= 0
      || duration == player->duration)
    return;
  player->duration = duration;
  text = time_text (duration);
  gtk_label_set_text (GTK_LABEL (player->length), text);
  gtk_range_set_range (GTK_RANGE (player->scale), 0, (double) duration / GST_SECOND);
}

static gboolean
on_tick (gpointer data)
{
  Player *player = data;
  gint64 position;

  if (gst_element_query_position (player->playbin, GST_FORMAT_TIME, &position))
    show_position (player, position);
  return G_SOURCE_CONTINUE;
}

static void
set_playing (Player *player, gboolean playing)
{
  gint64 position;

  if (player->closed || !player->playbin)
    return;
  player->playing = playing;
  if (playing)
    {
      /* played to its end: from the start again */
      if (player->ended)
        gst_element_seek_simple (player->playbin, GST_FORMAT_TIME, GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE, 0);
      player->ended = FALSE;
      gst_element_set_state (player->playbin, GST_STATE_PLAYING);
      if (!player->tick_id)
        player->tick_id = g_timeout_add (TICK_MS, on_tick, player);
    }
  else
    {
      gst_element_set_state (player->playbin, GST_STATE_PAUSED);
      g_clear_handle_id (&player->tick_id, g_source_remove);
      if (!player->ended && gst_element_query_position (player->playbin, GST_FORMAT_TIME, &position))
        show_position (player, position);
    }
  show_button (player);
}

static void
on_button_clicked (Player *player)
{
  set_playing (player, !player->playing);
}

/* the seek bar moved by the user (not by the position shown) */
static gboolean
on_change_value (GtkRange *range, GtkScrollType scroll, double value, Player *player)
{
  if (player->closed || !player->playbin || player->duration <= 0)
    return TRUE;
  value = CLAMP (value, 0, (double) player->duration / GST_SECOND);
  gst_element_seek_simple (player->playbin, GST_FORMAT_TIME, GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE,
                           (gint64) (value * GST_SECOND));
  player->ended = FALSE;
  show_position (player, (gint64) (value * GST_SECOND));
  return TRUE;
}

static gboolean
on_bus (GstBus *bus, GstMessage *message, gpointer data)
{
  Player *player = data;
  g_autoptr(GError) error = NULL;

  switch (GST_MESSAGE_TYPE (message))
    {
    case GST_MESSAGE_EOS:
      /* at the end: it stays there, Play starts it again */
      player->ended = TRUE;
      set_playing (player, FALSE);
      show_position (player, player->duration);
      break;
    case GST_MESSAGE_ERROR:
      gst_message_parse_error (message, &error, NULL);
      g_warning ("recording player: %s", error->message);
      set_playing (player, FALSE);
      gst_element_set_state (player->playbin, GST_STATE_NULL);
      gtk_widget_set_visible (player->error, TRUE);
      gtk_widget_set_sensitive (player->button, FALSE);
      gtk_widget_set_sensitive (player->scale, FALSE);
      player->bus_watch = 0;
      return G_SOURCE_REMOVE;
    case GST_MESSAGE_DURATION_CHANGED:
    case GST_MESSAGE_ASYNC_DONE:
      query_duration (player);
      break;
    default:
      break;
    }
  return G_SOURCE_CONTINUE;
}

/* a call ringing, being dialled or up */
static gboolean
call_going (CallsClient *client)
{
  GPtrArray *calls = calls_client_get_calls (client);

  for (guint i = 0; i < calls->len; i++)
    if (((CallInfo *) calls->pdata[i])->state != CALL_STATE_DISCONNECTED)
      return TRUE;
  return FALSE;
}

/* a call came in (or went out): the recording stops where it is */
static void
on_calls_changed (CallsClient *client, Player *player)
{
  if (player->playing && call_going (client))
    set_playing (player, FALSE);
}

static void
on_response (VibeosDialog *dialog, int response, Player *player)
{
  set_playing (player, FALSE);
  player->closed = TRUE;
  if (player->playbin)
    gst_element_set_state (player->playbin, GST_STATE_NULL);
}

/* with the dialog, once it has gone (or the window with it) */
static void
player_free (gpointer data)
{
  Player *player = data;

  g_signal_handlers_disconnect_by_data (calls_client_get (), player);
  g_clear_handle_id (&player->tick_id, g_source_remove);
  g_clear_handle_id (&player->bus_watch, g_source_remove);
  if (player->playbin)
    {
      gst_element_set_state (player->playbin, GST_STATE_NULL);
      gst_object_unref (player->playbin);
    }
  g_free (player);
}

static GtkWidget *
time_label (gfloat xalign)
{
  GtkWidget *label = gtk_label_new ("0:00");

  gtk_label_set_xalign (GTK_LABEL (label), xalign);
  gtk_widget_add_css_class (label, "recording-time");
  return label;
}

/* the playbin for @path, playing it to the default output; NULL with @error */
static GstElement *
make_playbin (const char *path, GError **error)
{
  g_autofree char *uri = NULL;
  GstElement *playbin;

  if (!gst_init_check (NULL, NULL, error) || !(uri = g_filename_to_uri (path, NULL, error)))
    return NULL;
  playbin = gst_element_factory_make ("playbin", NULL);
  if (!playbin)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "no playbin (gstreamer1.0-plugins-base)");
      return NULL;
    }
  g_object_set (playbin, "uri", uri, NULL);
  /* sound only: no video sink for an audio file's cover art */
  gst_util_set_object_arg (G_OBJECT (playbin), "flags", "audio+soft-volume");
  return gst_object_ref_sink (playbin);
}

void
recording_player_present (GtkWidget *parent, const char *title, gint64 date, const char *path)
{
  Player *player = g_new0 (Player, 1);
  CallsClient *client = calls_client_get ();
  GtkWidget *content = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *line = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *times = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  g_autofree char *when = call_dates_details (date);
  g_autoptr(GError) error = NULL;
  GstBus *bus;

  player->duration = -1;
  player->dialog = vibeos_dialog_new (title);
  vibeos_dialog_set_message (player->dialog, when);
  gtk_widget_add_css_class (content, "recording-player");

  /* play or pause, a filled circle, then the seek bar */
  player->button = vibeos_icon_button_new ("dialer-play-filled-symbolic");
  vibeos_pressable_set_fill_role (VIBEOS_PRESSABLE (player->button), VIBEOS_PRIMARY, FALSE);
  gtk_widget_add_css_class (player->button, "recording-play");
  gtk_widget_set_valign (player->button, GTK_ALIGN_CENTER);
  g_signal_connect_swapped (player->button, "clicked", G_CALLBACK (on_button_clicked), player);
  gtk_box_append (GTK_BOX (line), player->button);
  player->scale = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 1, 0.1);
  gtk_scale_set_draw_value (GTK_SCALE (player->scale), FALSE);
  gtk_widget_set_hexpand (player->scale, TRUE);
  gtk_widget_set_valign (player->scale, GTK_ALIGN_CENTER);
  gtk_accessible_update_property (GTK_ACCESSIBLE (player->scale), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                  _("Playback position"), -1);
  g_signal_connect (player->scale, "change-value", G_CALLBACK (on_change_value), player);
  gtk_box_append (GTK_BOX (line), player->scale);
  gtk_box_append (GTK_BOX (content), line);

  /* the position under the bar's start, the length under its end */
  player->position = time_label (0);
  gtk_widget_set_hexpand (player->position, TRUE);
  player->length = time_label (1);
  gtk_box_append (GTK_BOX (times), player->position);
  gtk_box_append (GTK_BOX (times), player->length);
  gtk_widget_add_css_class (times, "recording-times");
  gtk_box_append (GTK_BOX (content), times);

  player->error = gtk_label_new (_("Can't play this recording"));
  gtk_label_set_wrap (GTK_LABEL (player->error), TRUE);
  gtk_label_set_xalign (GTK_LABEL (player->error), 0);
  gtk_widget_add_css_class (player->error, "recording-error");
  gtk_widget_set_visible (player->error, FALSE);
  gtk_box_append (GTK_BOX (content), player->error);

  vibeos_dialog_set_content (player->dialog, content);
  vibeos_dialog_add_button (player->dialog, _("Close"), VIBEOS_RESPONSE_CANCEL);
  g_object_set_data_full (G_OBJECT (player->dialog), "player", player, player_free);
  g_signal_connect (player->dialog, "response", G_CALLBACK (on_response), player);
  g_signal_connect (client, "changed", G_CALLBACK (on_calls_changed), player);

  player->playbin = make_playbin (path, &error);
  if (!player->playbin)
    {
      g_warning ("recording player: %s", error->message);
      gtk_widget_set_visible (player->error, TRUE);
      gtk_widget_set_sensitive (player->button, FALSE);
      gtk_widget_set_sensitive (player->scale, FALSE);
    }
  else
    {
      bus = gst_element_get_bus (player->playbin);
      player->bus_watch = gst_bus_add_watch (bus, on_bus, player);
      gst_object_unref (bus);
      /* at once, unless a call is going on: then it waits, paused at its start */
      if (call_going (client))
        gst_element_set_state (player->playbin, GST_STATE_PAUSED);
      else
        set_playing (player, TRUE);
    }
  show_button (player);
  vibeos_dialog_present (player->dialog, parent);
}
