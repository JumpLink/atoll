/* The sliders' previews (src/ns-preview.c): when they play, on a made-up clock, driven the way ns-sound.c drives them
 * (one timer per slider, armed by the user's first move and run again for what is left while the moves go on), and
 * what they play. */
#include "../src/ns-preview.h"

/* a slider as ns-sound.c wires it: the user's moves (change-value), the value set in code (a GSettings binding, the
 * sound server's volume), the finger letting go, and the timer; `played` counts the previews and `at` is the last
 * one's time */
typedef struct {
  NsSettle settle;
  gint64 timer;                 /* when the timer runs, 0 for none */
  double value, previewed;
  guint played;
  gint64 at;
} Slider;

static void
preview (Slider *s, gint64 now)
{
  s->played++;
  s->at = now;
  s->previewed = s->value;
}

static void
user_moves (Slider *s, gint64 now, double value)
{
  s->value = value;
  ns_settle_moved (&s->settle, now);
  if (!s->timer)
    s->timer = now + NS_PREVIEW_SETTLE_MS;
}

/* what a value set from elsewhere does: only the value changes */
static void
code_sets (Slider *s, double value)
{
  s->value = value;
}

static void
lets_go (Slider *s, gint64 now)
{
  if (ns_settle_released (&s->settle)) {
    s->timer = 0;
    preview (s, now);
  }
}

/* the clock moves on to @now, the timer running on the way whenever it is due */
static void
run_until (Slider *s, gint64 now)
{
  while (s->timer && s->timer <= now) {
    gint64 at = s->timer, wait;
    s->timer = 0;
    if (ns_settle_check (&s->settle, at, &wait))
      preview (s, at);
    else if (wait > 0)
      s->timer = at + wait;
  }
}

static void
test_page_opens (void)
{
  Slider s = { 0 };
  /* the binding and the sound server set the values as the page comes up, and again later */
  code_sets (&s, 40);
  run_until (&s, 10000);
  code_sets (&s, 70);
  run_until (&s, 20000);
  g_assert_cmpuint (s.played, ==, 0);
  gint64 wait = 0;
  g_assert_false (ns_settle_check (&s.settle, 20000, &wait));
  g_assert_cmpint (wait, ==, -1);
  /* nor does a touch that moves nothing, let go */
  lets_go (&s, 20100);
  g_assert_cmpuint (s.played, ==, 0);
}

static void
test_drag_then_still (void)
{
  Slider s = { 0 };
  /* a drag, a step every 16 ms for half a second, the finger still on it afterwards */
  for (gint64 t = 1000; t <= 1500; t += 16) {
    run_until (&s, t);
    user_moves (&s, t, (t - 1000) / 5.0);
  }
  run_until (&s, 1496 + NS_PREVIEW_SETTLE_MS - 1);
  g_assert_cmpuint (s.played, ==, 0);
  run_until (&s, 1496 + NS_PREVIEW_SETTLE_MS);
  g_assert_cmpuint (s.played, ==, 1);
  g_assert_cmpint (s.at, ==, 1496 + NS_PREVIEW_SETTLE_MS);
  g_assert_cmpfloat (s.previewed, ==, s.value);
  /* letting go afterwards plays it no second time */
  lets_go (&s, 2000);
  run_until (&s, 5000);
  g_assert_cmpuint (s.played, ==, 1);
}

static void
test_drag_then_release (void)
{
  Slider s = { 0 };
  for (gint64 t = 1000; t <= 1300; t += 16) {
    run_until (&s, t);
    user_moves (&s, t, t / 100.0);
  }
  /* let go 20 ms after the last move: at once, not 150 ms later */
  run_until (&s, 1316);
  lets_go (&s, 1316);
  g_assert_cmpuint (s.played, ==, 1);
  g_assert_cmpint (s.at, ==, 1316);
  run_until (&s, 5000);
  g_assert_cmpuint (s.played, ==, 1);
}

static void
test_pauses_in_a_drag (void)
{
  Slider s = { 0 };
  /* moved, held still 200 ms (a preview), moved on, let go: the second stop is a preview too */
  user_moves (&s, 1000, 10);
  user_moves (&s, 1050, 20);
  run_until (&s, 1250);
  g_assert_cmpuint (s.played, ==, 1);
  g_assert_cmpfloat (s.previewed, ==, 20);
  user_moves (&s, 1260, 30);
  run_until (&s, 1300);
  lets_go (&s, 1300);
  g_assert_cmpuint (s.played, ==, 2);
  g_assert_cmpfloat (s.previewed, ==, 30);
}

static void
test_keys (void)
{
  Slider s = { 0 };
  /* the arrow keys (or a scroll): no finger to let go, the timer plays it once they stop */
  user_moves (&s, 1000, 50);
  user_moves (&s, 1100, 60);
  user_moves (&s, 1200, 70);
  run_until (&s, 1349);
  g_assert_cmpuint (s.played, ==, 0);
  run_until (&s, 1350);
  g_assert_cmpuint (s.played, ==, 1);
  g_assert_cmpfloat (s.previewed, ==, 70);
}

static void
test_code_during_drag (void)
{
  Slider s = { 0 };
  /* the sound server echoing values back while the user drags adds no preview of its own */
  user_moves (&s, 1000, 10);
  code_sets (&s, 11);
  code_sets (&s, 12);
  run_until (&s, 1150);
  g_assert_cmpuint (s.played, ==, 1);
  code_sets (&s, 13);
  run_until (&s, 3000);
  lets_go (&s, 3000);
  g_assert_cmpuint (s.played, ==, 1);
}

static void
test_cancel (void)
{
  Slider s = { 0 };
  user_moves (&s, 1000, 10);
  ns_settle_cancel (&s.settle);
  run_until (&s, 3000);
  lets_go (&s, 3000);
  g_assert_cmpuint (s.played, ==, 0);
}

static void
test_clock_at_zero (void)
{
  NsSettle s = { 0 };
  /* a move at time 0 is still a move */
  ns_settle_moved (&s, -NS_PREVIEW_SETTLE_MS);
  g_assert_true (ns_settle_released (&s));
}

static void
test_waits (void)
{
  /* over the Phone's or the Clock's, whatever comes next: they put the speaker back first */
  g_assert_true (ns_preview_waits (NS_PREVIEW_RING, FALSE));
  g_assert_true (ns_preview_waits (NS_PREVIEW_ALARM, FALSE));
  /* and just after one of theirs ended, while they still put it back */
  g_assert_true (ns_preview_waits (NS_PREVIEW_NONE, TRUE));
  g_assert_true (ns_preview_waits (NS_PREVIEW_MEDIA, TRUE));
  /* the media sound leaves the speaker's volume alone, and nothing playing is nothing to wait for */
  g_assert_false (ns_preview_waits (NS_PREVIEW_MEDIA, FALSE));
  g_assert_false (ns_preview_waits (NS_PREVIEW_NONE, FALSE));
}

static void
test_stream_plays (void)
{
  /* music, a video, a call's ring: running and not an event */
  g_assert_true (ns_preview_stream_plays (FALSE, "music", 100, 200));
  g_assert_true (ns_preview_stream_plays (FALSE, NULL, 100, 0));
  g_assert_true (ns_preview_stream_plays (FALSE, "phone", 100, 200));
  /* paused, an event sound (a key's click, the shell's volume sound), or the preview's own player */
  g_assert_false (ns_preview_stream_plays (TRUE, "music", 100, 200));
  g_assert_false (ns_preview_stream_plays (FALSE, "event", 100, 200));
  g_assert_false (ns_preview_stream_plays (FALSE, NULL, 200, 200));
  /* a stream whose process is unknown is not taken for the preview's */
  g_assert_true (ns_preview_stream_plays (FALSE, NULL, 0, 0));
}

static void
test_ringtone (void)
{
  g_assert_cmpstr (ns_preview_ringtone (""), ==, "default");
  g_assert_cmpstr (ns_preview_ringtone (NULL), ==, "default");
  g_assert_cmpstr (ns_preview_ringtone ("default"), ==, "default");
  g_assert_null (ns_preview_ringtone ("none"));
  g_assert_cmpstr (ns_preview_ringtone ("file:///usr/share/sounds/android/ringtones/Atria.ogg"), ==,
                   "file:///usr/share/sounds/android/ringtones/Atria.ogg");
}

static void
test_strength (void)
{
  g_assert_cmpfloat (ns_preview_strength (0), ==, 0.0);
  g_assert_cmpfloat_with_epsilon (ns_preview_strength (40), 0.4, 1e-9);
  g_assert_cmpfloat (ns_preview_strength (100), ==, 1.0);
  g_assert_cmpfloat (ns_preview_strength (130), ==, 1.0);
  g_assert_cmpfloat (ns_preview_strength (-5), ==, 0.0);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/preview/page-opens", test_page_opens);
  g_test_add_func ("/preview/drag-then-still", test_drag_then_still);
  g_test_add_func ("/preview/drag-then-release", test_drag_then_release);
  g_test_add_func ("/preview/pauses-in-a-drag", test_pauses_in_a_drag);
  g_test_add_func ("/preview/keys", test_keys);
  g_test_add_func ("/preview/code-during-drag", test_code_during_drag);
  g_test_add_func ("/preview/cancel", test_cancel);
  g_test_add_func ("/preview/clock-at-zero", test_clock_at_zero);
  g_test_add_func ("/preview/waits", test_waits);
  g_test_add_func ("/preview/stream-plays", test_stream_plays);
  g_test_add_func ("/preview/ringtone", test_ringtone);
  g_test_add_func ("/preview/strength", test_strength);
  return g_test_run ();
}
