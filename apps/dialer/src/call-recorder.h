/* The service's call recorder: a call's audio into a file, and the announcement that the call is being recorded.
 *
 * What it records is the sound card's "Capture Voice" PCM (call-audio-ucm.h), both sides of the call, read through the
 * sound server (PipeWire's pulse server) from the source it has on that PCM. The announcement goes to the sink on the
 * "Play Voice" PCM, into the call, for the other side, and to the default sink, the phone's own during a call, for
 * this side. Those are nodes of the card's "Voice Call" profile, which the call audio daemon (callaudiod, or a phone's
 * own) switches to as the call comes up: the recorder waits for them, up to CALL_RECORDER_WAIT_MS.
 *
 * A source that goes before anything is recorded is the card's profile going off and back as the call starts (the
 * S10e's, whose call firmware boots only with the card's PCMs closed, after WirePlumber has switched it to the Voice
 * Call profile for the call), not the call's end: the recorder waits for it again the same way, up to
 * CALL_RECORDER_LOST times, and the recording starts anew, its announcement played again. One that goes later ends the
 * recording, its file kept.
 *
 * A recording is Ogg Opus, mono (the two sides mixed), written as it goes, so one cut short still plays. Its folder is
 * made 0700 and the file 0600: only the user reads their recordings. The announcement never stands in the way of a
 * recording: when it cannot be played to the other side (an error, or not played to its end within
 * CALL_RECORDER_ANNOUNCE_MS: a sink that never takes it, a PCM something else holds), it stops and the call goes on
 * being recorded.
 *
 * One recording at a time. */
#pragma once

#include <glib.h>

#define CALL_RECORDER_WAIT_MS 10000
#define CALL_RECORDER_LOST 3                /* times a source gone before anything was recorded is waited for again */
#define CALL_RECORDER_ANNOUNCE_MS 10000     /* the announcements are 2.3 to 3.1 s */

typedef struct _CallRecorder CallRecorder;

/* how a recording ended by itself */
typedef enum {
  CALL_RECORDER_ENDED,          /* it had recorded, and its source went (the call's profile left) */
  CALL_RECORDER_FAILED,         /* it never recorded: no source in time, at the start or after its source went (more
                                 * than CALL_RECORDER_LOST times), or the file could not be written */
} CallRecorderEnd;

typedef void (*CallRecorderStopped) (CallRecorderEnd end, gpointer data);

CallRecorder *call_recorder_new (CallRecorderStopped stopped, gpointer data);
void          call_recorder_free (CallRecorder *self);

/* record into @path (its folder made as needed) from @capture_pcm, as PipeWire names it (call_audio_ucm_pcm_path),
 * and once that runs, play @announcement (a sound file) into @playback_pcm and the phone's own sink; NULL for no
 * announcement. FALSE with @error when it is recording already; what goes wrong later ends it with stopped () */
gboolean      call_recorder_start (CallRecorder *self, const char *path, const char *capture_pcm,
                                   const char *playback_pcm, const char *announcement, GError **error);
/* the recording ends, its file complete; stopped () is not called */
void          call_recorder_stop (CallRecorder *self);
gboolean      call_recorder_is_recording (CallRecorder *self);

/* the announcement in the user's language (g_get_language_names), else in English, from vibeos-dialer/sounds in the
 * system's data directories (call_recording_announcement); NULL when it is not there */
char         *call_recorder_announcement (void);

/* for the tests: GStreamer elements in place of pulsesrc and pulsesink, with no sound server to look the PCMs up in
 * ("audiotestsrc is-live=true", "fakesink sync=true") */
void          call_recorder_set_test_elements (CallRecorder *self, const char *source, const char *sink);
/* for the tests: how long the announcement may take to be played into the call, CALL_RECORDER_ANNOUNCE_MS otherwise */
void          call_recorder_set_test_announce_ms (CallRecorder *self, guint ms);
/* for the tests: the test source, gone since it ended or failed before anything was recorded, is there again (as the
 * sound server's source comes back), as call_recorder_set_test_elements () has it now: the recording waiting for it
 * begins */
void          call_recorder_set_test_source_back (CallRecorder *self);
