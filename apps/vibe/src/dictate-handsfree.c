/* dictate-handsfree: see dictate-handsfree.h. */
#include "dictate-handsfree.h"

#include "dictate-gst.h"
#include "dictate-output.h"

#include <gio/gio.h>
#include <gst/gst.h>

/* after the conversation: long enough for the gap between a turn and its answer, short of autoswitch's own wait */
#define RELEASE_MS 1500

struct _DictateHandsFree
{
  gboolean busy;
  GstElement *pipeline;         /* the hold, while it is open */
  guint bus_watch;
  guint release;
  GCancellable *asking;         /* the question to the sound server, while it is out */
};

/* the pipeline set to NULL off the main thread: a stream the sound server has not answered for yet would hold the
 * state change (pulsesrc waits for it) */
static void
set_null (GstElement *pipeline, gpointer data)
{
  gst_element_set_state (pipeline, GST_STATE_NULL);
  gst_object_unref (pipeline);
}

static void
close_hold (DictateHandsFree *self)
{
  g_clear_handle_id (&self->bus_watch, g_source_remove);
  if (self->pipeline)
    {
      g_debug ("hands-free: the hold goes");
      gst_element_call_async (self->pipeline, set_null, NULL, NULL);
      self->pipeline = NULL;
    }
}

/* the hold failed: no hands-free device for it now, or a call is on (WirePlumber's answer); not asked again until
 * the next conversation */
static gboolean
on_bus (GstBus *bus, GstMessage *message, gpointer data)
{
  DictateHandsFree *self = data;
  g_autoptr (GError) error = NULL;

  if (GST_MESSAGE_TYPE (message) != GST_MESSAGE_ERROR)
    return G_SOURCE_CONTINUE;
  gst_message_parse_error (message, &error, NULL);
  g_debug ("hands-free: no hold: %s", error->message);
  self->bus_watch = 0;
  close_hold (self);
  return G_SOURCE_REMOVE;
}

static void
open_hold (DictateHandsFree *self)
{
  g_autoptr (GError) error = NULL;
  GstBus *bus;

  if (self->pipeline || !dictate_gst_ready ())
    return;
  self->pipeline = gst_parse_launch ("pulsesrc client-name=Vibe "
                                     "stream-properties=\"props,media.role=Assistant,vibeos.voice.hold=(string)true\" "
                                     "! fakesink sync=false", &error);
  if (!self->pipeline)
    {
      g_debug ("hands-free: %s", error->message);
      return;
    }
  gst_object_ref_sink (self->pipeline);
  bus = gst_element_get_bus (self->pipeline);
  self->bus_watch = gst_bus_add_watch (bus, on_bus, self);
  gst_object_unref (bus);
  g_debug ("hands-free: the hold opens");
  if (gst_element_set_state (self->pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE)
    close_hold (self);
}

static void
ask_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  g_task_return_boolean (task, dictate_output_hands_free ());
}

static void
on_asked (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (GError) error = NULL;
  gboolean hands_free = g_task_propagate_boolean (G_TASK (result), &error);
  DictateHandsFree *self;

  /* cancelled: self is gone */
  if (error)
    return;
  self = data;
  g_clear_object (&self->asking);
  if (hands_free && self->busy)
    open_hold (self);
}

static gboolean
on_release (gpointer data)
{
  DictateHandsFree *self = data;

  self->release = 0;
  close_hold (self);
  return G_SOURCE_REMOVE;
}

DictateHandsFree *
dictate_hands_free_new (void)
{
  return g_new0 (DictateHandsFree, 1);
}

void
dictate_hands_free_set_busy (DictateHandsFree *self, gboolean busy)
{
  gboolean was;

  if (!self)
    return;
  was = self->busy;
  self->busy = busy;
  if (!busy)
    {
      if (self->pipeline && !self->release)
        self->release = g_timeout_add (RELEASE_MS, on_release, self);
      return;
    }
  g_clear_handle_id (&self->release, g_source_remove);
  /* a conversation starting: the sound server asked, off the main thread, whether a hands-free device is there */
  if (!was && !self->pipeline && !self->asking)
    {
      g_autoptr (GTask) task = NULL;

      self->asking = g_cancellable_new ();
      task = g_task_new (NULL, self->asking, on_asked, self);
      g_task_run_in_thread (task, ask_thread);
    }
}

void
dictate_hands_free_free (DictateHandsFree *self)
{
  if (!self)
    return;
  if (self->asking)
    {
      g_cancellable_cancel (self->asking);
      g_clear_object (&self->asking);
    }
  g_clear_handle_id (&self->release, g_source_remove);
  close_hold (self);
  g_free (self);
}
