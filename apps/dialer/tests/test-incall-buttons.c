/* incall-buttons: the in-call screen's buttons. The keypad is on in every state a call is live in, on any modem (the
 * service sends its tones through the modem, else in-band), and off only once the call is over; the grids of the
 * phones there are (no hold: the S10e; hold: the POCO), with a second call, and on a phone that does not record. */
#include "../src/incall-buttons.h"

static const CallState live_states[] = {
  CALL_STATE_CONNECTING, CALL_STATE_DIALING, CALL_STATE_INCOMING, CALL_STATE_CALL_WAITING, CALL_STATE_ACTIVE,
  CALL_STATE_ONHOLD, CALL_STATE_DISCONNECTING,
};

static void
assert_grid (const InCallButtons *buttons, const ButtonId expected[GRID_POSITIONS])
{
  for (int p = 0; p < GRID_POSITIONS; p++)
    g_assert_cmpint (buttons->placed[p], ==, expected[p]);
}

static void
test_keypad_on_while_live (void)
{
  for (guint i = 0; i < G_N_ELEMENTS (live_states); i++)
    for (int hold = 0; hold < 2; hold++)
      for (int record = 0; record < 2; record++)
        for (int locked = 0; locked < 2; locked++)
          {
            InCallButtonsFor call = { .has_call = TRUE, .state = live_states[i], .can_hold = hold,
                                      .can_record = record, .locked = locked };
            InCallButtons buttons;

            incall_buttons_choose (&call, &buttons);
            g_assert_true (buttons.allowed[BUTTON_KEYPAD]);
            g_assert_true (buttons.enabled[BUTTON_KEYPAD]);
            /* the second place, after Mute, as Lineage has it */
            g_assert_cmpint (buttons.placed[1], ==, BUTTON_KEYPAD);
          }
}

static void
test_keypad_off_when_over (void)
{
  InCallButtonsFor over = { .has_call = TRUE, .state = CALL_STATE_DISCONNECTED, .can_hold = TRUE };
  InCallButtonsFor none = { .has_call = FALSE, .state = CALL_STATE_ACTIVE, .can_hold = TRUE };
  InCallButtons buttons;

  incall_buttons_choose (&over, &buttons);
  /* "Call ended" a moment: still there, off, as Mute and Speaker are */
  g_assert_cmpint (buttons.placed[1], ==, BUTTON_KEYPAD);
  g_assert_false (buttons.enabled[BUTTON_KEYPAD]);
  g_assert_false (buttons.enabled[BUTTON_MUTE]);
  g_assert_false (buttons.enabled[BUTTON_SPEAKER]);
  incall_buttons_choose (&none, &buttons);
  g_assert_false (buttons.enabled[BUTTON_KEYPAD]);
}

/* the S10e: its modem does not hold. Add call shows, off; no Hold */
static void
test_no_hold (void)
{
  static const ButtonId grid[GRID_POSITIONS] = {
    BUTTON_MUTE, BUTTON_KEYPAD, BUTTON_SPEAKER, BUTTON_RECORD, BUTTON_ADD_CALL, NO_BUTTON,
  };
  InCallButtonsFor call = { .has_call = TRUE, .state = CALL_STATE_ACTIVE, .can_record = TRUE };
  InCallButtons buttons;

  incall_buttons_choose (&call, &buttons);
  assert_grid (&buttons, grid);
  g_assert_true (buttons.enabled[BUTTON_MUTE]);
  g_assert_true (buttons.enabled[BUTTON_KEYPAD]);
  g_assert_true (buttons.enabled[BUTTON_SPEAKER]);
  g_assert_true (buttons.enabled[BUTTON_RECORD]);
  g_assert_false (buttons.enabled[BUTTON_ADD_CALL]);
  g_assert_false (buttons.allowed[BUTTON_HOLD]);
}

/* the POCO: it holds. All six, Add call on unless over the lock screen; Record only while the call is up */
static void
test_hold (void)
{
  static const ButtonId grid[GRID_POSITIONS] = {
    BUTTON_MUTE, BUTTON_KEYPAD, BUTTON_SPEAKER, BUTTON_RECORD, BUTTON_ADD_CALL, BUTTON_HOLD,
  };
  InCallButtonsFor call = { .has_call = TRUE, .state = CALL_STATE_ACTIVE, .can_hold = TRUE, .can_record = TRUE };
  InCallButtons buttons;

  incall_buttons_choose (&call, &buttons);
  assert_grid (&buttons, grid);
  g_assert_true (buttons.enabled[BUTTON_ADD_CALL]);
  g_assert_true (buttons.enabled[BUTTON_HOLD]);
  call.locked = TRUE;
  incall_buttons_choose (&call, &buttons);
  g_assert_false (buttons.enabled[BUTTON_ADD_CALL]);
  g_assert_true (buttons.enabled[BUTTON_KEYPAD]);
  call.locked = FALSE;
  call.state = CALL_STATE_ONHOLD;
  incall_buttons_choose (&call, &buttons);
  g_assert_false (buttons.enabled[BUTTON_RECORD]);
  g_assert_true (buttons.enabled[BUTTON_KEYPAD]);
  g_assert_true (buttons.enabled[BUTTON_HOLD]);
}

/* a second call, on a modem that holds: Swap in Add call's place */
static void
test_second_call (void)
{
  static const ButtonId grid[GRID_POSITIONS] = {
    BUTTON_MUTE, BUTTON_KEYPAD, BUTTON_SPEAKER, BUTTON_RECORD, BUTTON_SWAP, BUTTON_HOLD,
  };
  InCallButtonsFor call = { .has_call = TRUE, .state = CALL_STATE_ACTIVE, .can_hold = TRUE, .can_record = TRUE,
                            .secondary = TRUE };
  InCallButtons buttons;

  incall_buttons_choose (&call, &buttons);
  assert_grid (&buttons, grid);
  g_assert_true (buttons.enabled[BUTTON_SWAP]);
  g_assert_false (buttons.enabled[BUTTON_ADD_CALL]);
}

/* a phone that does not record calls: the rest move up */
static void
test_no_record (void)
{
  static const ButtonId grid[GRID_POSITIONS] = {
    BUTTON_MUTE, BUTTON_KEYPAD, BUTTON_SPEAKER, BUTTON_ADD_CALL, BUTTON_HOLD, NO_BUTTON,
  };
  InCallButtonsFor call = { .has_call = TRUE, .state = CALL_STATE_ACTIVE, .can_hold = TRUE };
  InCallButtons buttons;

  incall_buttons_choose (&call, &buttons);
  assert_grid (&buttons, grid);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/incall-buttons/keypad-on-while-live", test_keypad_on_while_live);
  g_test_add_func ("/incall-buttons/keypad-off-when-over", test_keypad_off_when_over);
  g_test_add_func ("/incall-buttons/no-hold", test_no_hold);
  g_test_add_func ("/incall-buttons/hold", test_hold);
  g_test_add_func ("/incall-buttons/second-call", test_second_call);
  g_test_add_func ("/incall-buttons/no-record", test_no_record);
  return g_test_run ();
}
