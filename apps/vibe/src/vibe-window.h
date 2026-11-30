/* Vibe's window: the conversation on the stage (dictate-stage.h), its Settings and introduction as pages over it.
 *
 * What is said is heard by the speech engine Dictate has too (apps/dictate/src, dictate-engine.h), a turn at a time,
 * and goes to the model (dictate-talk.h), whose reply is written and spoken. */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

GtkWidget *vibe_window_new           (GtkApplication *app);
/* what a tap does: listen, or stop (the "dictate" action, for other programs) */
void       vibe_window_toggle        (GtkWidget *window);
/* the power key held (`held`) and let go: Vibe listens from the hold, through any pause while the key is held, and
 * once it is let go until the speaker pauses; then answers. `locked`: the phone is locked, and Vibe only reads
 * until vibe_window_unlocked () (or a hold on the unlocked phone) */
void       vibe_window_hold          (GtkWidget *window, gboolean held, gboolean locked);
/* the hold given up while the key is still down (it became part of a key chord): listening stops, nothing is sent */
void       vibe_window_hold_cancel   (GtkWidget *window);
void       vibe_window_unlocked      (GtkWidget *window);

/* the call `id` rings, and is said aloud, then Vibe listens for what to do (the window need not be on the screen); it
 * stopped ringing; the calls now (DictateCall, dictate-calls.h), for what the model is told goes on */
void       vibe_window_announce_call (GtkWidget *window, guint id);
void       vibe_window_call_stopped  (GtkWidget *window, guint id);
void       vibe_window_calls_changed (GtkWidget *window, GPtrArray *calls);

G_END_DECLS
