/* The in-call screen's buttons for a GSM call through ModemManager: which may show, which are on, and where they go
 * in its grid. Kept apart from the screen (incall-view.c) so that a test goes through every case
 * (tests/test-incall-buttons.c). */
#pragma once

#include <glib.h>

#include "call-types.h"

/* the buttons this phone has; the GSM chooser's others (Merge, Manage, Video call, Change SIM) need what the modem or
 * this phone does not have, so they are never allowed. Record is LineageOS's: on a phone that can record calls
 * (CanRecord, the service's), it records this call or stops recording it, whether Settings' "Record every call" is
 * on or off; checked it reads "Recording call – 00:10". Its first use asks "Enable call recording?" with Lineage's
 * notice, once */
typedef enum
{
  BUTTON_MUTE,
  BUTTON_KEYPAD,
  BUTTON_SPEAKER,
  BUTTON_RECORD,
  BUTTON_SWAP,                  /* to the held call */
  BUTTON_ADD_CALL,
  BUTTON_HOLD,
  N_BUTTONS,
  NO_BUTTON = -1,
} ButtonId;

#define GRID_POSITIONS 6        /* 2 rows × 3 */

/* what the buttons go by */
typedef struct
{
  gboolean has_call;            /* the screen shows a call */
  CallState state;              /* its state */
  gboolean secondary;           /* there is a second call */
  gboolean locked;              /* the screen is over the lock screen */
  gboolean can_hold;            /* the modem holds calls: the service's "hold" */
  gboolean can_record;          /* calls can be recorded: the service's CanRecord */
} InCallButtonsFor;

typedef struct
{
  gboolean allowed[N_BUTTONS];  /* it may show */
  gboolean enabled[N_BUTTONS];  /* it is on */
  ButtonId placed[GRID_POSITIONS]; /* the grid, row by row; NO_BUTTON where nothing goes */
} InCallButtons;

void incall_buttons_choose (const InCallButtonsFor *call, InCallButtons *out);
