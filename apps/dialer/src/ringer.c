/* The ringer (ringer.h): GStreamer for the ringtone and the keypad tones, PulseAudio's API (PipeWire's pulse server)
 * for the speaker's volume, feedbackd for the vibration and for the ringer mode. */
#include "ringer.h"

#include "gst-start.h"
#include "vibeos-sounds.h"

#include <gst/app/gstappsrc.h>
#include <gst/gst.h>
#include <math.h>
#include <pulse/glib-mainloop.h>
#include <pulse/pulseaudio.h>
#include <string.h>

/* A call never comes in silent unless None is chosen: a ringtone that is not there rings the default, Orion
 * (vibeos-sounds); one that does not play, the default and then the freedesktop sound theme's ring; and with none of
 * them playing, a tone of the ringer's own, 440 Hz in the ringtone's place (RING_TONE_*) */
#define RING_TONE_HZ 440.0
#define RING_TONE_VOLUME 0.5
#define RING_TONE_ON_MS 1000
#define RING_TONE_OFF_MS 1000
/* A ring step (the ringtone, each fallback, the tone) that hangs is given up on, and the next one rings: one under
 * emulation with no sound server neither played nor failed, and the call rang silent while it waited. It has
 * RING_STEP_OPEN_MS to open: its sound decoded and at the sink (RING_STEP_OPENED), else the file or its decoder is at
 * fault. Then RING_STEP_START_MS more to start playing: that is the sink, which on a phone woken by the call can take
 * seconds to come up, and every step rings through the same one, so the step waits for it rather than give way to
 * the next. (Not PAUSED for opened: a pipeline is PAUSED only once its sink has taken the first buffer, which for
 * pulsesink is once its stream on the sound server is up.) */
#define RING_STEP_OPEN_MS 2000
#define RING_STEP_START_MS 8000
#define RING_STEP_OPENED "vibeos-ringer-opened"
/* the default pattern: a second on, a second off */
#define VIBRATE_ON_MS 1000
#define VIBRATE_PERIOD_MS 2000

/* the keypad tone at 80 of 100, the two sines sharing it */
#define TONE_VOLUME 0.4
/* The keypad tones' stream opens, silent, with the keypad and stays open while it is up, so a key only switches a
 * tone on and off; it closes with the keypad, or once the keys have been still this long */
#define TONE_IDLE_MS 15000
/* the sound server's buffer, µs: how long a tone waits behind it once switched on (pulsesink's 200 ms default made
 * the tone sound two or three keys late), and the size of each piece it is handed */
#define TONE_BUFFER_US 50000
#define TONE_LATENCY_US 10000
/* the tones are made here, a piece at a time as the sound server takes them: 10 ms pieces at 48 kHz */
#define TONE_RATE 48000
#define TONE_PIECE 480
/* a tone fades in and out over 3 ms, as a sine switched on or off at full strength clicks */
#define TONE_RAMP (TONE_RATE * 3 / 1000)
/* a tap shorter than this still sounds this long: one between two pieces would otherwise not sound at all */
#define TONE_MIN (TONE_RATE * 60 / 1000)

/* playbin's GstPlayFlags: audio, with its own volume */
#define PLAY_FLAG_AUDIO 0x02
#define PLAY_FLAG_SOFT_VOLUME 0x10

typedef enum {
  RINGER_MODE_NORMAL,           /* feedbackd's full */
  RINGER_MODE_VIBRATE,          /* quiet */
  RINGER_MODE_SILENT,           /* silent */
} RingerMode;

/* a ring step on its way to playing (RING_STEP_*) */
typedef struct {
  guint id;                     /* its limit, while it runs */
  gboolean opened;
  gint64 since;                 /* when the step began, monotonic µs */
} StepWatch;

struct _Ringer {
  GSettings *settings;
  GSettings *feedback;          /* org.sigxcpu.feedbackd, for the profile; NULL without feedbackd */
  gboolean ringing;

  GstElement *player;
  char *uri;
  char *chosen;                 /* the ringtone this call rang first */
  guint fallbacks;              /* what the player rings: 0 the ringtone set, 1 the default, 2 the sound theme's ring */
  StepWatch player_watch;       /* the player's step, till it plays (RING_STEP_*) */
  gboolean previewing;          /* the player plays a ringtone once, for Settings */
  GstElement *ring_tone;        /* the last resort, while it rings: a tone, on and off (RING_TONE_*) */
  GstElement *ring_tone_src;    /* ... its sine, in ring_tone */
  gboolean ring_tone_wanted;    /* ... once GStreamer is up */
  gboolean ring_tone_on;
  guint ring_tone_id;
  StepWatch ring_tone_watch;    /* ... till it plays (RING_STEP_*) */
  guint gst_wait_id;            /* the ringtone waits for GStreamer */
  guint vibrate_id;

  GstElement *tone;             /* the keypad tones: the key's two sines, made by tone_need_data, into the speaker */
  guint tone_idle_id;
  gboolean tones_open;          /* the keypad is up: the tones' stream starts as soon as GStreamer is up */
  guint tone_wait_id;
  /* the key, from the main thread to the one making the tones */
  GMutex tone_lock;
  double tone_low, tone_high;   /* Hz, of the key held or last held */
  gboolean tone_on;             /* a key is held */
  guint tone_presses;           /* keys pressed so far */
  /* the tone maker's own, in the streaming thread */
  guint tone_presses_seen;
  guint tone_min_left;          /* samples the last press sounds for at least */
  double tone_level;            /* 0…1, following tone_on along the ramp */
  double tone_phase_low, tone_phase_high; /* radians: a tone goes on unbroken from one piece to the next */
  guint64 tone_samples;         /* made since the stream opened, for the pieces' timestamps */

  /* the speaker's volume, kept while ringing */
  pa_glib_mainloop *pa_loop;
  pa_context *pa;
  gboolean saved;               /* saved_volume and saved_mute hold what the speaker had before */
  pa_cvolume saved_volume;
  int saved_mute;
  pa_volume_t set_volume;       /* what it was set to: the user changing it meanwhile keeps theirs */
};

static RingerMode
ringer_mode (Ringer *self)
{
  g_autofree char *profile = self->feedback ? g_settings_get_string (self->feedback, "profile") : NULL;

  if (g_strcmp0 (profile, "silent") == 0)
    return RINGER_MODE_SILENT;
  if (g_strcmp0 (profile, "quiet") == 0)
    return RINGER_MODE_VIBRATE;
  return RINGER_MODE_NORMAL;
}

/* For the tests only (test-ring-stall.py), steps that hang: VIBEOS_DIALER_TEST_RING_URI=FROM=TO plays TO where FROM
 * would be played, into VIBEOS_DIALER_TEST_RING_SINK (a bin, its pad ghosted) or else a fakesink, and
 * VIBEOS_DIALER_TEST_RING_TONE is a pipeline for the tone (its volume element named "tone", its sink "sink") */
static const char *
played_uri (const char *uri)
{
  const char *swap = g_getenv ("VIBEOS_DIALER_TEST_RING_URI");
  const char *to = swap ? strchr (swap, '=') : NULL;

  if (uri && to && strlen (uri) == (gsize) (to - swap) && strncmp (swap, uri, to - swap) == 0)
    return to + 1;
  return uri;
}

/* the default ringtone's file (Orion, else the sound theme's ring), as a URI, or NULL */
static char *
default_ringtone (void)
{
  return vibeos_sounds_resolve (VIBEOS_SOUND_RINGTONE, RINGER_DEFAULT, NULL);
}

/* what rings after self->uri did not play: the default, then the sound theme's ring, each once and each only if it
 * is not a file that already failed; NULL when there is nothing left to try */
static char *
next_fallback (Ringer *self)
{
  while (self->fallbacks < 2)
    {
      g_autofree char *uri = NULL;

      self->fallbacks++;
      uri = self->fallbacks == 1 ? vibeos_sounds_default_uri (VIBEOS_SOUND_RINGTONE)
                                 : vibeos_sounds_theme_uri (VIBEOS_SOUND_RINGTONE);
      if (uri && g_strcmp0 (uri, self->uri) != 0 && g_strcmp0 (uri, self->chosen) != 0)
        return g_steal_pointer (&uri);
    }
  return NULL;
}

/* --- the speaker's volume */

static void
on_sink_restore (pa_context *pa, const pa_sink_info *info, int eol, void *data)
{
  Ringer *self = data;

  if (eol || !info || !self->saved)
    return;
  self->saved = FALSE;
  /* moved by the user while it rang: theirs stays */
  if (pa_cvolume_max (&info->volume) != self->set_volume)
    return;
  pa_operation_unref (pa_context_set_sink_volume_by_index (pa, info->index, &self->saved_volume, NULL, NULL));
  pa_operation_unref (pa_context_set_sink_mute_by_index (pa, info->index, self->saved_mute, NULL, NULL));
}

static void
on_sink_ring (pa_context *pa, const pa_sink_info *info, int eol, void *data)
{
  Ringer *self = data;
  pa_cvolume volume;

  if (eol || !info || !(self->ringing || self->previewing))
    return;
  if (!self->saved)
    {
      self->saved_volume = info->volume;
      self->saved_mute = info->mute;
      self->saved = TRUE;
    }
  self->set_volume = (pa_volume_t) round (PA_VOLUME_NORM * g_settings_get_double (self->settings, "ring-volume"));
  pa_cvolume_set (&volume, info->volume.channels, self->set_volume);
  pa_operation_unref (pa_context_set_sink_volume_by_index (pa, info->index, &volume, NULL, NULL));
  pa_operation_unref (pa_context_set_sink_mute_by_index (pa, info->index, 0, NULL, NULL));
}

static void
sync_volume (Ringer *self)
{
  if (!self->pa || pa_context_get_state (self->pa) != PA_CONTEXT_READY)
    return;
  if ((self->ringing || self->previewing) && (self->player || self->ring_tone))
    pa_operation_unref (pa_context_get_sink_info_by_name (self->pa, "@DEFAULT_SINK@", on_sink_ring, self));
  else if (self->saved)
    pa_operation_unref (pa_context_get_sink_info_by_name (self->pa, "@DEFAULT_SINK@", on_sink_restore, self));
}

static void
on_pa_state (pa_context *pa, void *data)
{
  if (pa_context_get_state (pa) == PA_CONTEXT_READY)
    sync_volume (data);
}

static void
connect_sound_server (Ringer *self)
{
  if (self->pa && PA_CONTEXT_IS_GOOD (pa_context_get_state (self->pa)))
    return;
  g_clear_pointer (&self->pa, pa_context_unref);
  self->pa = pa_context_new (pa_glib_mainloop_get_api (self->pa_loop), "Phone ringer");
  pa_context_set_state_callback (self->pa, on_pa_state, self);
  if (pa_context_connect (self->pa, NULL, PA_CONTEXT_NOFAIL, NULL) < 0)
    g_warning ("ringer: cannot reach the sound server: %s", pa_strerror (pa_context_errno (self->pa)));
}

/* --- the last resort: a tone, on for RING_TONE_ON_MS and off for RING_TONE_OFF_MS, while it rings */

static gboolean
on_ring_tone_step (gpointer data)
{
  Ringer *self = data;

  self->ring_tone_on = !self->ring_tone_on;
  g_object_set (self->ring_tone_src, "volume", self->ring_tone_on ? RING_TONE_VOLUME : 0.0, NULL);
  self->ring_tone_id = g_timeout_add (self->ring_tone_on ? RING_TONE_ON_MS : RING_TONE_OFF_MS, on_ring_tone_step,
                                      self);
  return G_SOURCE_REMOVE;
}

/* a step begins: RING_STEP_OPEN_MS to open */
static void
watch_step (StepWatch *watch, GSourceFunc on_limit, gpointer data)
{
  g_clear_handle_id (&watch->id, g_source_remove);
  watch->opened = FALSE;
  watch->since = g_get_monotonic_time ();
  watch->id = g_timeout_add (RING_STEP_OPEN_MS, on_limit, data);
}

static int
watch_ms (StepWatch *watch)
{
  return (int) ((g_get_monotonic_time () - watch->since) / 1000);
}

/* @message from the bus of the step's @pipeline: opened, its limit RING_STEP_START_MS from now; TRUE if it has just
 * started playing */
static gboolean
watch_message (StepWatch *watch, GstMessage *message, GstElement *pipeline, GSourceFunc on_limit, gpointer data)
{
  GstState state = GST_STATE_VOID_PENDING;

  if (!watch->id)
    return FALSE;
  if (GST_MESSAGE_TYPE (message) == GST_MESSAGE_STATE_CHANGED && GST_MESSAGE_SRC (message) == GST_OBJECT (pipeline))
    gst_message_parse_state_changed (message, NULL, &state, NULL);
  else if (GST_MESSAGE_TYPE (message) != GST_MESSAGE_APPLICATION || !gst_message_has_name (message, RING_STEP_OPENED))
    return FALSE;
  if (state == GST_STATE_PLAYING)
    {
      g_clear_handle_id (&watch->id, g_source_remove);
      return TRUE;
    }
  if (!watch->opened && (state == GST_STATE_VOID_PENDING || state == GST_STATE_PAUSED))
    {
      watch->opened = TRUE;
      g_source_remove (watch->id);
      watch->id = g_timeout_add (RING_STEP_START_MS, on_limit, data);
    }
  return FALSE;
}

/* the step's sound reaches its sink, decoded: RING_STEP_OPENED on the bus (from a streaming thread) */
static GstPadProbeReturn
on_sink_event (GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
  GstElement *sink = data;

  if (GST_EVENT_TYPE (GST_PAD_PROBE_INFO_EVENT (info)) == GST_EVENT_CAPS)
    gst_element_post_message (sink, gst_message_new_application (GST_OBJECT (sink),
                                                                 gst_structure_new_empty (RING_STEP_OPENED)));
  return GST_PAD_PROBE_OK;
}

static void
watch_sink (GstElement *sink)
{
  g_autoptr(GstPad) pad = gst_element_get_static_pad (sink, "sink");

  if (pad)
    gst_pad_add_probe (pad, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM, on_sink_event, sink, NULL);
}

/* a step's pipeline given up on: its bus and its signals cut off first, so that nothing it still posts (a late
 * PLAYING, a late error) reaches the ringer, then stopped on the state thread, which holds it until it is */
static void
drop_pipeline (Ringer *self, GstElement **pipeline)
{
  g_autoptr(GstBus) bus = NULL;

  if (!*pipeline)
    return;
  bus = gst_element_get_bus (*pipeline);
  gst_bus_remove_watch (bus);
  gst_bus_set_flushing (bus, TRUE);
  g_signal_handlers_disconnect_by_data (*pipeline, self);
  gst_start_set_state (*pipeline, GST_STATE_NULL, NULL, NULL);
  g_clear_pointer (pipeline, gst_object_unref);
}

static gboolean on_ring_tone_limit (gpointer data);

static gboolean
on_ring_tone_message (GstBus *bus, GstMessage *message, gpointer data)
{
  Ringer *self = data;
  g_autoptr(GError) error = NULL;

  if (watch_message (&self->ring_tone_watch, message, self->ring_tone, on_ring_tone_limit, self))
    g_message ("ringer: the ring tone plays, %d ms after it began", watch_ms (&self->ring_tone_watch));
  if (GST_MESSAGE_TYPE (message) != GST_MESSAGE_ERROR)
    return G_SOURCE_CONTINUE;
  gst_message_parse_error (message, &error, NULL);
  g_warning ("ringer: cannot play the ring tone either: %s", error->message);
  g_clear_handle_id (&self->ring_tone_watch.id, g_source_remove);
  g_clear_handle_id (&self->ring_tone_id, g_source_remove);
  gst_start_set_state (self->ring_tone, GST_STATE_NULL, NULL, NULL);
  return G_SOURCE_CONTINUE;
}

/* the tone hangs: nothing is left to ring with; its pipeline goes, and the next call's is new */
static gboolean
on_ring_tone_limit (gpointer data)
{
  Ringer *self = data;

  self->ring_tone_watch.id = 0;
  if (self->ring_tone_watch.opened)
    g_warning ("ringer: cannot play the ring tone either: it did not start within %d ms of opening",
               RING_STEP_START_MS);
  else
    g_warning ("ringer: cannot play the ring tone either: it did not open within %d ms", RING_STEP_OPEN_MS);
  g_clear_handle_id (&self->ring_tone_id, g_source_remove);
  self->ring_tone_src = NULL;
  drop_pipeline (self, &self->ring_tone);
  return G_SOURCE_REMOVE;
}

/* the tone's pipeline: a sine into the speaker, as the ringtone's stream */
static GstElement *
make_ring_tone (Ringer *self)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *description = g_strdup_printf ("audiotestsrc name=tone wave=sine freq=%g volume=%g is-live=true ! "
                                                  "audioconvert ! audioresample ! pulsesink name=sink",
                                                  RING_TONE_HZ, RING_TONE_VOLUME);
  const char *test = g_getenv ("VIBEOS_DIALER_TEST_RING_TONE");
  GstElement *pipeline = gst_parse_launch (test ? test : description, &error);
  g_autoptr(GstElement) sink = NULL;
  g_autoptr(GstBus) bus = NULL;

  if (!pipeline)
    {
      g_warning ("ringer: no ring tone: %s", error ? error->message : "?");
      return NULL;
    }
  sink = gst_bin_get_by_name (GST_BIN (pipeline), "sink");
  if (sink && !test)
    {
      g_autoptr(GstStructure) props = gst_structure_new ("props", "media.role", G_TYPE_STRING, "phone",
                                                         "application.id", G_TYPE_STRING, "vibeos.Dialer", NULL);

      g_object_set (sink, "stream-properties", props, NULL);
    }
  if (sink)
    watch_sink (sink);
  bus = gst_element_get_bus (pipeline);
  gst_bus_add_watch (bus, on_ring_tone_message, self);
  return pipeline;
}

/* GStreamer is up */
static void
start_ring_tone_now (Ringer *self)
{
  self->ring_tone_wanted = FALSE;
  if (!self->ringing)
    return;
  if (!self->ring_tone)
    {
      if (!(self->ring_tone = make_ring_tone (self)))
        return;
      /* held by the pipeline, which lives as long as the ringer */
      self->ring_tone_src = gst_bin_get_by_name (GST_BIN (self->ring_tone), "tone");
      gst_object_unref (self->ring_tone_src);
    }
  g_message ("ringer: no ringtone plays: ringing with a tone");
  connect_sound_server (self);
  sync_volume (self);
  self->ring_tone_on = TRUE;
  g_object_set (self->ring_tone_src, "volume", RING_TONE_VOLUME, NULL);
  gst_start_set_state (self->ring_tone, GST_STATE_PLAYING, NULL, NULL);
  g_clear_handle_id (&self->ring_tone_id, g_source_remove);
  self->ring_tone_id = g_timeout_add (RING_TONE_ON_MS, on_ring_tone_step, self);
  watch_step (&self->ring_tone_watch, on_ring_tone_limit, self);
}

static void start_when_ready (Ringer *self);

static void
start_ring_tone (Ringer *self)
{
  g_clear_pointer (&self->uri, g_free);
  self->ring_tone_wanted = TRUE;
  if (gst_start_is_ready ())
    start_ring_tone_now (self);
  else
    start_when_ready (self);
}

static void
stop_ring_tone (Ringer *self)
{
  self->ring_tone_wanted = FALSE;
  g_clear_handle_id (&self->ring_tone_id, g_source_remove);
  g_clear_handle_id (&self->ring_tone_watch.id, g_source_remove);
  if (self->ring_tone)
    gst_start_set_state (self->ring_tone, GST_STATE_NULL, NULL, NULL);
}

/* --- the ringtone */

/* near the end of the ringtone: the same again, without a gap (Ringtone.setLooping) */
static void
on_about_to_finish (GstElement *player, gpointer data)
{
  Ringer *self = data;

  /* a preview plays once */
  if (!self->previewing)
    g_object_set (player, "uri", played_uri (self->uri), NULL);
}

static void start_player (Ringer *self);

/* the step the player rang did not play: the next one, in a player of its own (a ringtone that does not play: the
 * default one, Orion, then the sound theme's ring, then a tone) */
static void
ring_next (Ringer *self)
{
  g_autofree char *fallback = NULL;

  g_clear_handle_id (&self->player_watch.id, g_source_remove);
  drop_pipeline (self, &self->player);
  fallback = next_fallback (self);
  if (!fallback)
    {
      start_ring_tone (self);
      return;
    }
  g_message ("ringer: ringing %s instead", fallback);
  g_free (self->uri);
  self->uri = g_steal_pointer (&fallback);
  start_player (self);
}

static gboolean
on_player_limit (gpointer data)
{
  Ringer *self = data;

  self->player_watch.id = 0;
  if (self->player_watch.opened)
    g_warning ("ringer: %s did not start within %d ms of opening", self->uri, RING_STEP_START_MS);
  else
    g_warning ("ringer: %s did not open within %d ms", self->uri, RING_STEP_OPEN_MS);
  ring_next (self);
  return G_SOURCE_REMOVE;
}

static gboolean
on_player_message (GstBus *bus, GstMessage *message, gpointer data)
{
  Ringer *self = data;
  g_autoptr(GError) error = NULL;

  if (watch_message (&self->player_watch, message, self->player, on_player_limit, self))
    g_message ("ringer: %s plays, %d ms after it began", self->uri, watch_ms (&self->player_watch));
  /* a preview played to its end: the speaker's volume goes back */
  if (GST_MESSAGE_TYPE (message) == GST_MESSAGE_EOS && self->previewing)
    ringer_preview (self, NULL);
  if (GST_MESSAGE_TYPE (message) != GST_MESSAGE_ERROR)
    return G_SOURCE_CONTINUE;
  gst_message_parse_error (message, &error, NULL);
  g_warning ("ringer: cannot play %s: %s", self->uri, error->message);
  if (self->previewing)
    {
      ringer_preview (self, NULL);
      return G_SOURCE_CONTINUE;
    }
  if (self->ringing)
    ring_next (self);
  return G_SOURCE_CONTINUE;
}

static GstElement *
make_player (Ringer *self)
{
  GstElement *player, *sink;
  g_autoptr(GstBus) bus = NULL;

  /* the tests' step that hangs (played_uri) plays into their sink: it is not to fail on the sound server */
  gboolean test = played_uri (self->uri) != self->uri;
  const char *test_sink = test ? g_getenv ("VIBEOS_DIALER_TEST_RING_SINK") : NULL;

  player = gst_element_factory_make ("playbin", "ringer");
  if (test_sink)
    sink = gst_parse_bin_from_description (test_sink, TRUE, NULL);
  else
    sink = gst_element_factory_make (test ? "fakesink" : "pulsesink", NULL);
  bus = gst_element_get_bus (player);
  if (sink && !test)
    {
      g_autoptr(GstStructure) props = gst_structure_new ("props", "media.role", G_TYPE_STRING, "phone",
                                                         "application.id", G_TYPE_STRING, "vibeos.Dialer", NULL);

      g_object_set (sink, "stream-properties", props, NULL);
    }
  if (sink)
    {
      watch_sink (sink);
      g_object_set (player, "audio-sink", sink, NULL);
    }
  g_object_set (player, "flags", PLAY_FLAG_AUDIO | PLAY_FLAG_SOFT_VOLUME, NULL);
  g_signal_connect (player, "about-to-finish", G_CALLBACK (on_about_to_finish), self);
  gst_bus_add_watch (bus, on_player_message, self);
  return player;
}

/* the ringtone, or the preview, from self->uri, in a player of its own (one set to another URI before it had
 * stopped could take the URI as the one after, and play neither); GStreamer is up. A ring step that hangs is given up
 * on (RING_STEP_*). */
static void
start_player (Ringer *self)
{
  drop_pipeline (self, &self->player);
  self->player = make_player (self);
  connect_sound_server (self);
  sync_volume (self);
  g_object_set (self->player, "uri", played_uri (self->uri), "volume", 1.0, NULL);
  gst_start_set_state (self->player, GST_STATE_PLAYING, NULL, NULL);
  g_clear_handle_id (&self->player_watch.id, g_source_remove);
  if (self->ringing && !self->previewing)
    watch_step (&self->player_watch, on_player_limit, self);
}

static void
cancel_player_wait (Ringer *self)
{
  if (self->gst_wait_id)
    gst_start_cancel (self->gst_wait_id);
  self->gst_wait_id = 0;
}

static void
on_gst_ready (gboolean ready, gpointer data)
{
  Ringer *self = data;

  self->gst_wait_id = 0;
  if (!ready && self->previewing)
    {
      /* no sound for the preview */
      self->previewing = FALSE;
      sync_volume (self);
    }
  else if (ready && self->ringing && self->ring_tone_wanted)
    start_ring_tone_now (self);
  else if (ready && (self->ringing || self->previewing))
    start_player (self);
}

/* the sound at once if GStreamer is up, else as soon as it is: the call's screen and vibration do not wait for it */
static void
start_when_ready (Ringer *self)
{
  if (gst_start_is_ready ())
    start_player (self);
  else if (!self->gst_wait_id)
    self->gst_wait_id = gst_start_wait (on_gst_ready, self);
}

static void
play_ringtone (Ringer *self)
{
  g_autofree char *setting = g_settings_get_string (self->settings, "ringtone");

  /* "None": the phone rings without a sound (and vibrates, if it is to) */
  if (g_str_equal (setting, RINGER_SILENT))
    return;
  if (self->previewing)
    ringer_preview (self, NULL);
  g_free (self->uri);
  /* the ringtone set, read at each call; one that is not there, the default */
  self->uri = vibeos_sounds_resolve (VIBEOS_SOUND_RINGTONE, setting, RINGER_SILENT);
  self->fallbacks = 0;
  g_free (self->chosen);
  self->chosen = g_strdup (self->uri);
  if (!self->uri)
    {
      g_warning ("ringer: no ringtone installed");
      start_ring_tone (self);
      return;
    }
  start_when_ready (self);
}

void
ringer_preview (Ringer *self, const char *uri)
{
  g_autofree char *file = NULL;

  if (self->previewing)
    {
      cancel_player_wait (self);
      drop_pipeline (self, &self->player);
      self->previewing = FALSE;
      sync_volume (self);
    }
  if (!uri || !*uri || self->ringing || ringer_mode (self) != RINGER_MODE_NORMAL)
    return;
  /* the default, or a sound that is not there: what a call would ring */
  if ((g_str_equal (uri, RINGER_DEFAULT) || !vibeos_sounds_exists (uri)) && !(file = default_ringtone ()))
    return;
  g_free (self->uri);
  self->uri = file ? g_steal_pointer (&file) : g_strdup (uri);
  self->previewing = TRUE;
  /* at the ring volume, as the picker plays it on the ring stream */
  start_when_ready (self);
}

/* --- the keypad tones */

/* the DTMF pairs, 0…D: the row's low tone and the column's high one, Hz */
static gboolean
dtmf_pair (char key, guint *low, guint *high)
{
  static const char keys[] = "123456789*0#";
  static const guint rows[] = { 697, 770, 852, 941 };
  static const guint cols[] = { 1209, 1336, 1477 };
  const char *at = key ? strchr (keys, key) : NULL;

  if (!at)
    return FALSE;
  *low = rows[(at - keys) / 3];
  *high = cols[(at - keys) % 3];
  return TRUE;
}

/* The next piece of the tones, made as the sound server takes the last one: silence between keys, the key's two
 * sines while it is held. Its pitch and whether it is held are read together, so a press sounds its own key from its
 * first sample. (Two sine sources and a gate after them began every press with 40-60 ms of the last key's tone, and a
 * short tap played only that: by the time the gate opened, that much was already made at the old pitch.) */
static void
tone_need_data (GstAppSrc *src, guint length, gpointer data)
{
  Ringer *self = data;
  GstBuffer *piece = gst_buffer_new_allocate (NULL, TONE_PIECE * sizeof (gint16), NULL);
  GstMapInfo map;
  gint16 *out;
  double low, high, step_low, step_high;
  gboolean on;
  guint presses;

  g_mutex_lock (&self->tone_lock);
  low = self->tone_low;
  high = self->tone_high;
  on = self->tone_on;
  presses = self->tone_presses;
  g_mutex_unlock (&self->tone_lock);
  if (presses != self->tone_presses_seen)
    {
      self->tone_presses_seen = presses;
      self->tone_min_left = TONE_MIN;
    }
  step_low = 2 * G_PI * low / TONE_RATE;
  step_high = 2 * G_PI * high / TONE_RATE;

  gst_buffer_map (piece, &map, GST_MAP_WRITE);
  out = (gint16 *) map.data;
  for (guint i = 0; i < TONE_PIECE; i++)
    {
      double want = on || self->tone_min_left > 0 ? 1 : 0;

      if (self->tone_min_left > 0)
        self->tone_min_left--;
      if (self->tone_level < want)
        self->tone_level = MIN (want, self->tone_level + 1.0 / TONE_RAMP);
      else if (self->tone_level > want)
        self->tone_level = MAX (want, self->tone_level - 1.0 / TONE_RAMP);
      if (self->tone_level == 0)
        {
          /* the next tone starts from 0, rising */
          self->tone_phase_low = self->tone_phase_high = 0;
          out[i] = 0;
          continue;
        }
      out[i] = (gint16) lrint (G_MAXINT16 * TONE_VOLUME / 2 * self->tone_level
                               * (sin (self->tone_phase_low) + sin (self->tone_phase_high)));
      self->tone_phase_low = fmod (self->tone_phase_low + step_low, 2 * G_PI);
      self->tone_phase_high = fmod (self->tone_phase_high + step_high, 2 * G_PI);
    }
  gst_buffer_unmap (piece, &map);
  GST_BUFFER_PTS (piece) = gst_util_uint64_scale_int (self->tone_samples, GST_SECOND, TONE_RATE);
  GST_BUFFER_DURATION (piece) = gst_util_uint64_scale_int (TONE_PIECE, GST_SECOND, TONE_RATE);
  self->tone_samples += TONE_PIECE;
  gst_app_src_push_buffer (src, piece);
}

/* the tone maker back at the start for the next stream: after the stream stopped (its thread has ended), in the thread
 * that stopped it */
static void
tone_reset (gpointer data)
{
  Ringer *self = data;

  g_mutex_lock (&self->tone_lock);
  self->tone_presses_seen = self->tone_presses;
  g_mutex_unlock (&self->tone_lock);
  self->tone_min_left = 0;
  self->tone_level = self->tone_phase_low = self->tone_phase_high = 0;
  self->tone_samples = 0;
}

/* the stream stopped, and the tone maker back at the start for the next one */
static void
tone_stop_stream (Ringer *self)
{
  g_mutex_lock (&self->tone_lock);
  self->tone_on = FALSE;
  g_mutex_unlock (&self->tone_lock);
  gst_start_set_state (self->tone, GST_STATE_NULL, tone_reset, self);
}

static gboolean
tone_idle (gpointer data)
{
  Ringer *self = data;

  self->tone_idle_id = 0;
  tone_stop_stream (self);
  return G_SOURCE_REMOVE;
}

static GstElement *
make_tone (Ringer *self)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GstStructure) props = gst_structure_new ("props", "media.role", G_TYPE_STRING, "phone",
                                                     "application.id", G_TYPE_STRING, "vibeos.Dialer", NULL);
  g_autoptr(GstCaps) caps = NULL;
  GstAppSrcCallbacks callbacks = { .need_data = tone_need_data };
  GstElement *tone, *src, *sink;

  /* the stream runs from the dialpad's opening to its closing, silent between keys: a stream started or resumed for
   * each key woke the speaker every time (the tone came late) and first played out what the last key had left in
   * its buffer (garbled). The source holds one piece at most, so each is made just before the sound server needs it */
  tone = gst_parse_launch ("appsrc name=src format=time ! audioconvert ! audioresample ! pulsesink name=sink", &error);
  if (!tone)
    {
      g_warning ("ringer: no keypad tones: %s", error->message);
      return NULL;
    }
  caps = gst_caps_new_simple ("audio/x-raw", "format", G_TYPE_STRING,
                              G_BYTE_ORDER == G_LITTLE_ENDIAN ? "S16LE" : "S16BE", "layout", G_TYPE_STRING,
                              "interleaved", "rate", G_TYPE_INT, TONE_RATE, "channels", G_TYPE_INT, 1, NULL);
  src = gst_bin_get_by_name (GST_BIN (tone), "src");
  g_object_set (src, "caps", caps, "max-bytes", (guint64) (TONE_PIECE * sizeof (gint16)), NULL);
  gst_app_src_set_callbacks (GST_APP_SRC (src), &callbacks, self, NULL);
  gst_object_unref (src);
  sink = gst_bin_get_by_name (GST_BIN (tone), "sink");
  g_object_set (sink, "stream-properties", props, "buffer-time", (gint64) TONE_BUFFER_US,
                "latency-time", (gint64) TONE_LATENCY_US, NULL);
  gst_object_unref (sink);
  return tone;
}

/* a keypad tone: only with "Keypad tones" on, not in Vibrate or Mute, and not over the ringtone */
static gboolean
tones_wanted (Ringer *self)
{
  return g_settings_get_boolean (self->settings, "dtmf-tone-when-dialing") && ringer_mode (self) == RINGER_MODE_NORMAL
         && !self->ringing;
}

static gboolean tone_running (Ringer *self);

static void
on_tone_gst_ready (gboolean ready, gpointer data)
{
  Ringer *self = data;

  self->tone_wait_id = 0;
  /* the keypad is still up: its stream starts now (a key pressed before is lost) */
  if (ready && self->tones_open && tones_wanted (self))
    tone_running (self);
}

/* the stream running, silent, with the idle timeout started again; FALSE while GStreamer is not up */
static gboolean
tone_running (Ringer *self)
{
  if (!self->tone)
    {
      if (!gst_start_is_ready ())
        {
          self->tones_open = TRUE;
          if (!self->tone_wait_id)
            self->tone_wait_id = gst_start_wait (on_tone_gst_ready, self);
          return FALSE;
        }
      if (!(self->tone = make_tone (self)))
        return FALSE;
    }
  g_clear_handle_id (&self->tone_idle_id, g_source_remove);
  self->tone_idle_id = g_timeout_add (TONE_IDLE_MS, tone_idle, self);
  gst_start_set_state (self->tone, GST_STATE_PLAYING, NULL, NULL);
  return TRUE;
}

void
ringer_prepare_tones (Ringer *self)
{
  if (tones_wanted (self))
    tone_running (self);
}

void
ringer_play_tone (Ringer *self, char key)
{
  guint low, high;

  if (!dtmf_pair (key, &low, &high) || !tones_wanted (self) || !tone_running (self))
    return;
  g_mutex_lock (&self->tone_lock);
  self->tone_low = low;
  self->tone_high = high;
  self->tone_on = TRUE;
  self->tone_presses++;
  g_mutex_unlock (&self->tone_lock);
}

void
ringer_stop_tone (Ringer *self)
{
  g_mutex_lock (&self->tone_lock);
  self->tone_on = FALSE;
  g_mutex_unlock (&self->tone_lock);
}

void
ringer_release_tones (Ringer *self)
{
  g_clear_handle_id (&self->tone_idle_id, g_source_remove);
  self->tones_open = FALSE;
  if (self->tone_wait_id)
    gst_start_cancel (self->tone_wait_id);
  self->tone_wait_id = 0;
  if (self->tone)
    tone_stop_stream (self);
}

/* --- the vibration */

/* feedbackd's haptic pattern: (strength, ms) pairs, on and off in turn */
static void
vibrate (const guint *ms, guint n)
{
  g_autoptr(GDBusConnection) bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
  GVariantBuilder pattern;

  if (!bus)
    return;
  g_variant_builder_init (&pattern, G_VARIANT_TYPE ("a(du)"));
  for (guint i = 0; i < n; i++)
    if (ms[i])
      g_variant_builder_add (&pattern, "(du)", i % 2 ? 0.0 : 1.0, ms[i]);
  g_dbus_connection_call (bus, "org.sigxcpu.Feedback", "/org/sigxcpu/Feedback", "org.sigxcpu.Feedback.Haptic",
                          "Vibrate", g_variant_new ("(sa(du))", "vibeos.Dialer", &pattern), NULL,
                          G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
}

static gboolean
vibrate_step (gpointer data)
{
  const guint ms[] = { VIBRATE_ON_MS };

  vibrate (ms, 1);
  return G_SOURCE_CONTINUE;
}

/* --- start and stop */

void
ringer_start (Ringer *self)
{
  RingerMode mode = ringer_mode (self);

  if (self->ringing)
    return;
  self->ringing = TRUE;
  ringer_release_tones (self);
  if (mode == RINGER_MODE_NORMAL && g_settings_get_double (self->settings, "ring-volume") > 0)
    play_ringtone (self);
  if (mode == RINGER_MODE_VIBRATE
      || (mode == RINGER_MODE_NORMAL && g_settings_get_boolean (self->settings, "vibrate-when-ringing")))
    {
      vibrate_step (self);
      self->vibrate_id = g_timeout_add (VIBRATE_PERIOD_MS, vibrate_step, self);
    }
  g_message ("ringer: ringing (%s)", mode == RINGER_MODE_NORMAL ? "ring" : mode == RINGER_MODE_VIBRATE
                                                                           ? "vibrate" : "mute");
}

void
ringer_vibrate (Ringer *self, guint on1, guint off, guint on2)
{
  const guint ms[] = { on1, off, on2 };

  if (ringer_mode (self) != RINGER_MODE_SILENT)
    vibrate (ms, on2 ? 3 : 1);
}

void
ringer_stop (Ringer *self)
{
  if (!self->ringing)
    return;
  self->ringing = FALSE;
  cancel_player_wait (self);
  g_clear_handle_id (&self->player_watch.id, g_source_remove);
  drop_pipeline (self, &self->player);
  stop_ring_tone (self);
  g_clear_handle_id (&self->vibrate_id, g_source_remove);
  sync_volume (self);
}

gboolean
ringer_is_ringing (Ringer *self)
{
  return self->ringing;
}

Ringer *
ringer_new (GSettings *settings)
{
  Ringer *self = g_new0 (Ringer, 1);
  GSettingsSchemaSource *schemas = g_settings_schema_source_get_default ();
  g_autoptr(GSettingsSchema) feedback = schemas ? g_settings_schema_source_lookup (schemas, "org.sigxcpu.feedbackd",
                                                                                   TRUE) : NULL;

  self->settings = g_object_ref (settings);
  if (feedback)
    self->feedback = g_settings_new ("org.sigxcpu.feedbackd");
  self->pa_loop = pa_glib_mainloop_new (NULL);
  /* GStreamer starts with the service, so that it is up by the first call; the ringtone's and the tones' elements are
   * loaded with it */
  gst_start_begin ((const char * const[]) { "playbin", "pulsesink", "appsrc", "audioconvert", "audioresample",
                                            "audiotestsrc", NULL });
  g_mutex_init (&self->tone_lock);
  return self;
}

void
ringer_free (Ringer *self)
{
  ringer_stop (self);
  cancel_player_wait (self);
  if (self->tone_wait_id)
    gst_start_cancel (self->tone_wait_id);
  g_clear_handle_id (&self->tone_idle_id, g_source_remove);
  if (self->tone)
    {
      gst_element_set_state (self->tone, GST_STATE_NULL);
      gst_object_unref (self->tone);
    }
  if (self->player)
    {
      g_autoptr(GstBus) bus = gst_element_get_bus (self->player);

      gst_bus_remove_watch (bus);
      gst_object_unref (self->player);
    }
  if (self->ring_tone)
    {
      g_autoptr(GstBus) bus = gst_element_get_bus (self->ring_tone);

      gst_element_set_state (self->ring_tone, GST_STATE_NULL);
      gst_bus_remove_watch (bus);
      gst_object_unref (self->ring_tone);
    }
  if (self->pa)
    {
      pa_context_disconnect (self->pa);
      pa_context_unref (self->pa);
    }
  pa_glib_mainloop_free (self->pa_loop);
  g_clear_object (&self->feedback);
  g_object_unref (self->settings);
  g_free (self->uri);
  g_free (self->chosen);
  g_mutex_clear (&self->tone_lock);
  g_free (self);
}
