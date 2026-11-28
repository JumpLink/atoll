/* When a slider of Sound and vibration (ns-sound.c) previews its value, and what with: the part of it that is plain
 * logic, which tests/test-preview.c checks.
 *
 * As Android's sliders do: the user moves the volume or the vibration strength, and hears or feels it. Only the
 * user: a value set from elsewhere (the volume keys, another app writing the key, the page opening) previews
 * nothing, because only the user's moves call ns_settle_moved (GtkRange's change-value, which a value set in code
 * never emits). The preview waits until the slider has been still for NS_PREVIEW_SETTLE_MS, or the finger lets go,
 * so that a drag is one preview where it stops and not one per step. */
#pragma once

#include <glib.h>

#define NS_PREVIEW_SETTLE_MS 150
/* a volume's preview, at most: a second of the ringtone or the alarm sound */
#define NS_PREVIEW_SOUND_MS 1000
/* the vibration strength's preview: one buzz, long enough to tell one strength from the next */
#define NS_PREVIEW_BUZZ_MS 200
/* a preview that takes over from the Phone's or the Clock's waits this long, so that the speaker's volume they set is
 * back to what it was before the next one is set up from it */
#define NS_PREVIEW_HANDOVER_MS 250

/* one slider's pending preview */
typedef struct {
  gint64 due;                   /* when it plays (ms, the caller's clock), 0 for none */
} NsSettle;

/* the user moved the slider at @now (ms) */
void     ns_settle_moved    (NsSettle *s, gint64 now);
/* the slider's timer ran at @now: TRUE when the preview plays now. FALSE otherwise, with *wait (when not NULL) how
 * many ms are left before it does, or -1 when none is pending */
gboolean ns_settle_check    (NsSettle *s, gint64 now, gint64 *wait);
/* the finger (or the pointer) let go: TRUE when a move is waiting for its preview, which plays now */
gboolean ns_settle_released (NsSettle *s);
/* nothing pending any more (the page went) */
void     ns_settle_cancel   (NsSettle *s);

/* what each slider plays */
typedef enum {
  NS_PREVIEW_NONE,
  NS_PREVIEW_MEDIA,             /* the shell's volume sound, played here */
  NS_PREVIEW_RING,              /* the ringtone, by the Phone's call service at the ring volume */
  NS_PREVIEW_ALARM,             /* the alarm sound, by the Clock's service at the alarm volume */
} NsPreviewSound;

/* Whether a volume's preview waits NS_PREVIEW_HANDOVER_MS before it plays: when it takes over from the Phone's or the
 * Clock's (@running), or comes less than that after one of theirs stopped (@putting_back). Each of them sets the
 * speaker to its own volume while it plays and puts it back after, from what it read before; one set up before the
 * speaker is back would read the last preview's volume as the speaker's own, and leave it there. The same app's
 * again too: asked for a second preview over its first, each of them asks for the speaker's volume twice in a row
 * (to put it back, to save it) and keeps the first preview's. */
gboolean ns_preview_waits (NsPreviewSound running, gboolean putting_back);

/* Whether a stream on the media slider's output counts as something playing there, which the user hears at the new
 * volume already (and the volume sound would only interrupt): the shell's rule (volume.js _playing), a stream that
 * is running and is not an event sound. @corked, its media.role (NULL for none), @pid its process (0 when unknown),
 * and @own the process of the preview's own player, which never counts. */
gboolean ns_preview_stream_plays (gboolean corked, const char *role, guint32 pid, guint32 own);

/* The Phone's PreviewRingtone argument for the ringtone key's value (vibeos.Dialer ringtone): "default" for unset (''
 * or "default"), the sound's URI as it is, NULL for "none" (the phone rings without a sound, so there is nothing to
 * hear) */
const char *ns_preview_ringtone (const char *value);

/* The vibration preview's magnitude for the Vibration intensity slider's 0…100, 0 for none. feedbackd caps every
 * vibration at max-haptic-strength (MIN, not a scale: a theme event at its default 0.5 feels the same from 50 % up),
 * so the preview asks for the strength itself, which is what the Phone's and the Clock's 1.0 come to under it. */
double   ns_preview_strength (double value);
