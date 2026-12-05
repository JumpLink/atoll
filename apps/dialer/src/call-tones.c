/* In-band keypad tones (call-tones.h): the samples made here, GStreamer to play them, PulseAudio's API (PipeWire's
 * pulse server) to find the sink on the Play Voice PCM, as the call recorder finds it. */
#include "call-tones.h"
#include "gst-start.h"

#include <gio/gio.h>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>
#include <math.h>
#include <pulse/glib-mainloop.h>
#include <pulse/pulseaudio.h>
#include <string.h>

#define CLIENT_NAME "Phone keypad tones"
#define RAMP_MS 5               /* each tone fades in and out over this, so that it starts and ends without a click */

struct _CallTones
{
  char *pcm;                    /* the Play Voice PCM, as PipeWire names it */
  char *test_sink;

  /* the run playing: its tones, then the sink found for it, then its pipeline */
  char *tones;
  CallTonesDone done;
  gpointer data;
  char *sink;
  guint begin_id, gst_wait_id, find_id, end_id;
  gboolean finding;
  GstElement *pipeline;

  pa_glib_mainloop *pa_loop;
  pa_context *pa;
  pa_operation *listing;
};

static void find_sink (CallTones *self);

/* --- the samples */

gboolean
call_tones_frequencies (char key, guint *low, guint *high)
{
  /* the keypad's 4 × 4: a row's low tone, a column's high one */
  static const char keys[] = "123A456B789C*0#D";
  static const guint rows[] = { 697, 770, 852, 941 };
  static const guint cols[] = { 1209, 1336, 1477, 1633 };
  const char *at = key ? strchr (keys, g_ascii_toupper (key)) : NULL;

  if (!at)
    return FALSE;
  *low = rows[(at - keys) / 4];
  *high = cols[(at - keys) % 4];
  return TRUE;
}

static guint
count_keys (const char *tones)
{
  guint keys = 0, low, high;

  for (const char *c = tones; *c; c++)
    keys += call_tones_frequencies (*c, &low, &high);
  return keys;
}

guint
call_tones_duration_ms (const char *tones)
{
  guint keys = count_keys (tones);

  return keys ? CALL_TONES_LEAD_MS + keys * (CALL_TONES_ON_MS + CALL_TONES_OFF_MS) : 0;
}

gint16 *
call_tones_render (const char *tones, guint rate, gsize *n_samples)
{
  guint keys = count_keys (tones), low, high;
  gsize lead = (gsize) rate * CALL_TONES_LEAD_MS / 1000, on = (gsize) rate * CALL_TONES_ON_MS / 1000;
  gsize off = (gsize) rate * CALL_TONES_OFF_MS / 1000, ramp = (gsize) rate * RAMP_MS / 1000, at = lead;
  gint16 *out;

  *n_samples = 0;
  if (!keys)
    return NULL;
  *n_samples = lead + keys * (on + off);
  out = g_new0 (gint16, *n_samples);
  for (const char *c = tones; *c; c++)
    {
      if (!call_tones_frequencies (*c, &low, &high))
        continue;
      for (gsize i = 0; i < on; i++)
        {
          gsize edge = MIN (i, on - 1 - i);
          double gain = edge < ramp ? 0.5 - 0.5 * cos (G_PI * edge / ramp) : 1;
          double value = CALL_TONES_AMPLITUDE * gain * (sin (2 * G_PI * low * i / rate)
                                                        + sin (2 * G_PI * high * i / rate));

          out[at + i] = (gint16) lround (value * G_MAXINT16);
        }
      at += on + off;
    }
  return out;
}

/* --- the run's end */

static void
drop_pipeline (CallTones *self)
{
  g_autoptr(GstBus) bus = NULL;

  if (!self->pipeline)
    return;
  bus = gst_element_get_bus (self->pipeline);
  gst_bus_remove_watch (bus);
  /* off the main thread, after the start (a sink that does not close holds that thread, not the service) */
  gst_start_set_state (self->pipeline, GST_STATE_NULL, NULL, NULL);
  g_clear_object (&self->pipeline);
}

/* the run over: everything of it goes; done () is called when @report */
static void
finish (CallTones *self, const GError *error, gboolean report)
{
  CallTonesDone done = self->done;
  gpointer data = self->data;

  g_clear_handle_id (&self->begin_id, g_source_remove);
  g_clear_handle_id (&self->find_id, g_source_remove);
  g_clear_handle_id (&self->end_id, g_source_remove);
  if (self->gst_wait_id)
    gst_start_cancel (self->gst_wait_id);
  self->gst_wait_id = 0;
  self->finding = FALSE;
  if (self->listing)
    pa_operation_cancel (self->listing);
  g_clear_pointer (&self->listing, pa_operation_unref);
  drop_pipeline (self);
  g_clear_pointer (&self->tones, g_free);
  g_clear_pointer (&self->sink, g_free);
  self->done = NULL;
  self->data = NULL;
  if (report && done)
    done (error, data);
}

static void
fail (CallTones *self, const char *format, ...) G_GNUC_PRINTF (2, 3);

static void
fail (CallTones *self, const char *format, ...)
{
  g_autoptr(GError) error = NULL;
  va_list args;

  va_start (args, format);
  error = g_error_new_valist (G_IO_ERROR, G_IO_ERROR_FAILED, format, args);
  va_end (args);
  finish (self, error, TRUE);
}

/* --- playing */

static gboolean
on_message (GstBus *bus, GstMessage *message, gpointer data)
{
  CallTones *self = data;
  g_autoptr(GError) error = NULL;

  switch (GST_MESSAGE_TYPE (message))
    {
    case GST_MESSAGE_EOS:
      /* the sink posts it once it has played the last sample */
      finish (self, NULL, TRUE);
      return G_SOURCE_REMOVE;
    case GST_MESSAGE_ERROR:
      gst_message_parse_error (message, &error, NULL);
      fail (self, "%s", error->message);
      return G_SOURCE_REMOVE;
    default:
      return G_SOURCE_CONTINUE;
    }
}

static gboolean
on_end_over (gpointer data)
{
  CallTones *self = data;

  self->end_id = 0;
  /* a sink that does not take the samples (a node that never starts) gives no error */
  fail (self, "not played in %u ms", call_tones_duration_ms (self->tones) + CALL_TONES_END_MS);
  return G_SOURCE_REMOVE;
}

static void
play (CallTones *self)
{
  g_autofree char *description = g_strdup_printf ("appsrc name=src format=time ! audioconvert ! audioresample ! "
                                                  "%s name=sink", self->test_sink ? self->test_sink : "pulsesink");
  g_autoptr(GError) error = NULL;
  g_autoptr(GstElement) src = NULL, sink = NULL;
  g_autoptr(GstBus) bus = NULL;
  g_autoptr(GstCaps) caps = NULL;
  gsize n_samples;
  gint16 *samples = call_tones_render (self->tones, CALL_TONES_RATE, &n_samples);
  GstBuffer *buffer;

  self->pipeline = gst_parse_launch_full (description, NULL, GST_PARSE_FLAG_FATAL_ERRORS, &error);
  if (!self->pipeline)
    {
      g_free (samples);
      fail (self, "%s", error->message);
      return;
    }
  caps = gst_caps_new_simple ("audio/x-raw", "format", G_TYPE_STRING,
                              G_BYTE_ORDER == G_LITTLE_ENDIAN ? "S16LE" : "S16BE", "layout", G_TYPE_STRING,
                              "interleaved", "rate", G_TYPE_INT, CALL_TONES_RATE, "channels", G_TYPE_INT, 1, NULL);
  src = gst_bin_get_by_name (GST_BIN (self->pipeline), "src");
  g_object_set (src, "caps", caps, NULL);
  buffer = gst_buffer_new_wrapped (samples, n_samples * sizeof (gint16));
  GST_BUFFER_PTS (buffer) = 0;
  GST_BUFFER_DURATION (buffer) = gst_util_uint64_scale (n_samples, GST_SECOND, CALL_TONES_RATE);
  /* the whole run at once, then its end: the sink says when it has played it */
  gst_app_src_push_buffer (GST_APP_SRC (src), buffer);
  gst_app_src_end_of_stream (GST_APP_SRC (src));
  if (!self->test_sink)
    {
      /* the call's sink only: if it goes, the tones do not move to another (the phone's speaker) */
      g_autoptr(GstStructure) props = gst_structure_new ("props", "application.id", G_TYPE_STRING, "vibeos.Dialer",
                                                         "media.name", G_TYPE_STRING, "Keypad tones",
                                                         "node.dont-reconnect", G_TYPE_STRING, "true", NULL);

      sink = gst_bin_get_by_name (GST_BIN (self->pipeline), "sink");
      g_object_set (sink, "client-name", CLIENT_NAME, "stream-properties", props, "device", self->sink, NULL);
    }
  bus = gst_element_get_bus (self->pipeline);
  gst_bus_add_watch (bus, on_message, self);
  self->end_id = g_timeout_add (call_tones_duration_ms (self->tones) + CALL_TONES_END_MS, on_end_over, self);
  gst_start_set_state (self->pipeline, GST_STATE_PLAYING, NULL, NULL);
}

/* --- the sink on the Play Voice PCM */

static gboolean
on_find_over (gpointer data)
{
  CallTones *self = data;

  self->find_id = 0;
  fail (self, "no sink on %s in %d ms", self->pcm, CALL_TONES_FIND_MS);
  return G_SOURCE_REMOVE;
}

static void
on_sink_info (pa_context *pa, const pa_sink_info *info, int eol, void *data)
{
  CallTones *self = data;

  if (!self->finding)
    return;
  if (!eol)
    {
      if (!self->sink && g_strcmp0 (pa_proplist_gets (info->proplist, "api.alsa.path"), self->pcm) == 0)
        self->sink = g_strdup (info->name);
      return;
    }
  g_clear_pointer (&self->listing, pa_operation_unref);
  self->finding = FALSE;
  g_clear_handle_id (&self->find_id, g_source_remove);
  if (self->sink)
    play (self);
  else
    fail (self, "no sink on %s: the call's profile is not on", self->pcm);
}

static void
list_sinks (CallTones *self)
{
  g_clear_pointer (&self->listing, pa_operation_unref);
  self->listing = pa_context_get_sink_info_list (self->pa, on_sink_info, self);
  if (!self->listing)
    fail (self, "cannot list the sound server's sinks: %s", pa_strerror (pa_context_errno (self->pa)));
}

static void
on_pa_state (pa_context *pa, void *data)
{
  CallTones *self = data;

  switch (pa_context_get_state (pa))
    {
    case PA_CONTEXT_READY:
      if (self->finding)
        list_sinks (self);
      break;
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED:
      g_clear_pointer (&self->listing, pa_operation_unref);
      if (self->finding)
        fail (self, "no sound server: %s", pa_strerror (pa_context_errno (pa)));
      break;
    default:
      break;
    }
}

static void
disconnect_sound_server (CallTones *self)
{
  if (!self->pa)
    return;
  if (self->listing)
    pa_operation_cancel (self->listing);
  g_clear_pointer (&self->listing, pa_operation_unref);
  pa_context_set_state_callback (self->pa, NULL, NULL);
  pa_context_disconnect (self->pa);
  g_clear_pointer (&self->pa, pa_context_unref);
  g_clear_pointer (&self->pa_loop, pa_glib_mainloop_free);
}

static void
find_sink (CallTones *self)
{
  self->finding = TRUE;
  self->find_id = g_timeout_add (CALL_TONES_FIND_MS, on_find_over, self);
  if (self->pa && pa_context_get_state (self->pa) == PA_CONTEXT_READY)
    {
      list_sinks (self);
      return;
    }
  if (self->pa && PA_CONTEXT_IS_GOOD (pa_context_get_state (self->pa)))
    return;                     /* connecting: READY lists them */
  disconnect_sound_server (self);
  self->pa_loop = pa_glib_mainloop_new (NULL);
  self->pa = pa_context_new (pa_glib_mainloop_get_api (self->pa_loop), CLIENT_NAME);
  pa_context_set_state_callback (self->pa, on_pa_state, self);
  if (pa_context_connect (self->pa, NULL, PA_CONTEXT_NOFAIL, NULL) < 0)
    fail (self, "no sound server: %s", pa_strerror (pa_context_errno (self->pa)));
}

/* --- starting a run */

static void
begin (CallTones *self)
{
  if (self->test_sink)
    play (self);
  else
    find_sink (self);
}

static void
on_gst_ready (gboolean ready, gpointer data)
{
  CallTones *self = data;

  self->gst_wait_id = 0;
  if (ready)
    begin (self);
  else
    fail (self, "GStreamer did not start");
}

/* the run begun from the main loop: a sound server that cannot be reached fails it inside pa_context_connect, and its
 * done () is never called before call_tones_play has returned */
static gboolean
on_begin (gpointer data)
{
  CallTones *self = data;

  self->begin_id = 0;
  if (gst_start_is_ready ())
    begin (self);
  else
    self->gst_wait_id = gst_start_wait (on_gst_ready, self);
  return G_SOURCE_REMOVE;
}

gboolean
call_tones_play (CallTones *self, const char *tones, CallTonesDone done, gpointer data, GError **error)
{
  if (self->tones)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_BUSY, "Tones are playing already");
      return FALSE;
    }
  if (!count_keys (tones))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "No keypad key in \"%s\"", tones);
      return FALSE;
    }
  self->tones = g_strdup (tones);
  self->done = done;
  self->data = data;
  self->begin_id = g_idle_add (on_begin, self);
  return TRUE;
}

gboolean
call_tones_is_playing (CallTones *self)
{
  return self->tones != NULL;
}

/* --- the object */

CallTones *
call_tones_new (const char *playback_pcm)
{
  CallTones *self = g_new0 (CallTones, 1);

  self->pcm = g_strdup (playback_pcm);
  return self;
}

void
call_tones_free (CallTones *self)
{
  if (!self)
    return;
  finish (self, NULL, FALSE);
  disconnect_sound_server (self);
  g_free (self->pcm);
  g_free (self->test_sink);
  g_free (self);
}

void
call_tones_set_test_sink (CallTones *self, const char *sink)
{
  g_free (self->test_sink);
  self->test_sink = g_strdup (sink);
}
