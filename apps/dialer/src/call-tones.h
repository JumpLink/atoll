/* In-band keypad tones: a run of keypad tones (DTMF) played into a call's uplink, for a call whose modem did not send
 * them (ModemManager's Call.SendDtmf refused). The other side hears them as a phone line carries them, which is all a
 * bank's or a voicemail's menu listens for.
 *
 * They go to the sink the sound server has on the sound card's "Play Voice" PCM (call-audio-ucm.h), the one the
 * recording announcement goes to: a node of the card's "Voice Call" profile, there while a call is up, looked up
 * afresh for each run (the profile can go off and back during a call). Each tone is its two frequencies (ITU-T Q.23)
 * for CALL_TONES_ON_MS, then CALL_TONES_OFF_MS of silence: longer than the 40 ms Q.24 asks of a receiver, so that they
 * come through a voice codec (AMR) whole.
 *
 * One run at a time: the call service sends a call's tones in order, the next run once this one is done. */
#pragma once

#include <glib.h>

#define CALL_TONES_ON_MS 160
#define CALL_TONES_OFF_MS 90
#define CALL_TONES_LEAD_MS 40       /* silence before a run's first tone: the stream's start takes none of a tone */
#define CALL_TONES_RATE 48000
#define CALL_TONES_AMPLITUDE 0.25   /* of full scale, each of the two: -12 dBFS, the pair at most -6 dBFS */
#define CALL_TONES_FIND_MS 3000     /* for the sink on the Play Voice PCM to be found */
#define CALL_TONES_END_MS 5000      /* beyond a run's own length, for it to be played to its end */

typedef struct _CallTones CallTones;

/* a run done: played to its end (@error NULL), or not played (@error says why) */
typedef void (*CallTonesDone) (const GError *error, gpointer data);

/* the tones into the sink on @playback_pcm, as PipeWire names it (call_audio_ucm_pcm_path) */
CallTones *call_tones_new (const char *playback_pcm);
/* what is playing stops, and its done () is not called */
void       call_tones_free (CallTones *self);

/* @tones played, @done after, always from the main loop (never before this has returned); FALSE with @error, and no
 * @done, when a run is playing already or @tones has no keypad key in it. Anything in @tones but a key is left out */
gboolean   call_tones_play (CallTones *self, const char *tones, CallTonesDone done, gpointer data, GError **error);
gboolean   call_tones_is_playing (CallTones *self);

/* a keypad key's two frequencies in Hz: FALSE for anything but 0-9, *, #, A-D (a-d too) */
gboolean   call_tones_frequencies (char key, guint *low, guint *high);
/* @tones as samples: S16 in the machine's order, mono, @rate Hz; CALL_TONES_LEAD_MS of silence, then for each key
 * CALL_TONES_ON_MS of its tone and CALL_TONES_OFF_MS of silence. NULL when there is no key in it */
gint16    *call_tones_render (const char *tones, guint rate, gsize *n_samples);
/* how long @tones takes to play, in ms (0 for no key) */
guint      call_tones_duration_ms (const char *tones);

/* for the tests: a GStreamer sink (its description) in place of the sound server's sink, so that none is looked up
 * ("filesink location=… append=true" writes the samples as they are made); NULL for the sound server again */
void       call_tones_set_test_sink (CallTones *self, const char *sink);
