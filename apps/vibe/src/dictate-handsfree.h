/* dictate-handsfree: Agent's conversation kept on a car's or a headset's hands-free profile, from the first word to
 * the last answer, as Android's assistant keeps its Bluetooth audio (SCO) open for the whole of one.
 *
 * Agent's microphone and voice say media.role "Assistant", and while a Bluetooth device with a hands-free profile is
 * connected WirePlumber links them to it (call-routing.lua): the device goes to its hands-free profile for as long
 * as something records from it (autoswitch). Between two turns nothing does, and a few seconds later it would go
 * back to its media profile, only to come back for the answer: so while the conversation is on, a capture of its own
 * (vibeos.voice.hold) holds it. It is opened only while such a device is connected, WirePlumber links it to that
 * device and nowhere else, and fails it with none or in a call; it goes RELEASE_MS after the conversation is over. */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct _DictateHandsFree DictateHandsFree;

DictateHandsFree *dictate_hands_free_new      (void);
/* the conversation on (listening, thinking, speaking) or over: on, the hold opens (once the sound server has said a
 * hands-free device is there); over, it goes a little later, unless the conversation is on again by then */
void              dictate_hands_free_set_busy (DictateHandsFree *self, gboolean busy);
void              dictate_hands_free_free     (DictateHandsFree *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (DictateHandsFree, dictate_hands_free_free)

G_END_DECLS
