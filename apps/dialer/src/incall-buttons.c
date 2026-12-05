/* The in-call screen's buttons (incall-buttons.h). */
#include "incall-buttons.h"

/* the button slots for a GSM call, each with its buttons in order of preference; the buttons never allowed here are
 * left out */
static const ButtonId slots[][2] = {
  { BUTTON_MUTE, NO_BUTTON },
  { BUTTON_KEYPAD, NO_BUTTON },
  { BUTTON_SPEAKER, NO_BUTTON },
  { BUTTON_RECORD, NO_BUTTON },
  { BUTTON_SWAP, BUTTON_ADD_CALL },
  { BUTTON_HOLD, NO_BUTTON },
};

/* each slot takes its first allowed button, in order and without gaps; the
 * buttons it passed over then fill what is left, if they are allowed and enabled */
static void
place (InCallButtons *out)
{
  ButtonId conflicts[N_BUTTONS];
  guint n = 0, n_conflicts = 0;

  for (guint i = 0; i < G_N_ELEMENTS (slots) && n < GRID_POSITIONS; i++)
    for (guint j = 0; j < G_N_ELEMENTS (slots[i]) && slots[i][j] != NO_BUTTON; j++)
      if (out->allowed[slots[i][j]])
        {
          out->placed[n++] = slots[i][j];
          for (j++; j < G_N_ELEMENTS (slots[i]) && slots[i][j] != NO_BUTTON; j++)
            conflicts[n_conflicts++] = slots[i][j];
          break;
        }
  for (guint i = 0; i < n_conflicts && n < GRID_POSITIONS; i++)
    if (out->allowed[conflicts[i]] && out->enabled[conflicts[i]])
      out->placed[n++] = conflicts[i];
  for (; n < GRID_POSITIONS; n++)
    out->placed[n] = NO_BUTTON;
}

void
incall_buttons_choose (const InCallButtonsFor *call, InCallButtons *out)
{
  gboolean live = call->has_call && call->state != CALL_STATE_DISCONNECTED;

  /* Mute, Keypad and Speaker are always there, and on while the call is: the keypad's tones go through the modem,
   * else in-band (the service's), so no modem turns it off */
  out->allowed[BUTTON_MUTE] = out->allowed[BUTTON_KEYPAD] = out->allowed[BUTTON_SPEAKER] = TRUE;
  out->enabled[BUTTON_MUTE] = out->enabled[BUTTON_KEYPAD] = out->enabled[BUTTON_SPEAKER] = live;
  /* Record on a phone that can record calls, while the call is up (as Lineage has it) */
  out->allowed[BUTTON_RECORD] = call->can_record;
  out->enabled[BUTTON_RECORD] = live && call->state == CALL_STATE_ACTIVE;
  /* Swap with a second call, while this one is up; Hold only on a modem that holds */
  out->allowed[BUTTON_SWAP] = call->secondary && call->can_hold;
  out->enabled[BUTTON_SWAP] = live && call->state == CALL_STATE_ACTIVE;
  out->allowed[BUTTON_HOLD] = call->can_hold;
  out->enabled[BUTTON_HOLD] = live;
  /* Add call is always shown, and on only when a second call can be made: the first one has to go on hold, there
   * is not one already, and the Phone app it opens can show (not over the lock screen) */
  out->allowed[BUTTON_ADD_CALL] = TRUE;
  out->enabled[BUTTON_ADD_CALL] = live && call->can_hold && !call->secondary && !call->locked;
  place (out);
}
