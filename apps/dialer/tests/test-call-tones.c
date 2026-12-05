/* call-tones: the in-band keypad tones. Each key's pair of frequencies; the samples, read back key by key with the
 * Goertzel filter a receiver uses; a run played through GStreamer into a file (the test sink standing in for the
 * sound server's) and read back; a sink that fails, one run at a time, a player freed while it plays, and no sound
 * server to find the call's sink on. */
#include "../src/call-tones.h"
#include "../src/gst-start.h"

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <gst/gst.h>
#include <math.h>
#include <string.h>

static const guint rows[] = { 697, 770, 852, 941 };
static const guint cols[] = { 1209, 1336, 1477, 1633 };
static const char keys[] = "123A456B789C*0#D";

/* the power of @freq in @samples */
static double
goertzel (const gint16 *samples, gsize n, double freq, guint rate)
{
  double coeff = 2 * cos (2 * G_PI * freq / rate), s1 = 0, s2 = 0;

  for (gsize i = 0; i < n; i++)
    {
      double s0 = samples[i] / 32768.0 + coeff * s1 - s2;

      s2 = s1;
      s1 = s0;
    }
  return s1 * s1 + s2 * s2 - coeff * s1 * s2;
}

/* the key in @samples: the strongest row and column, each well over the others; '?' for none, '-' for silence */
static char
key_in (const gint16 *samples, gsize n, guint rate)
{
  double row[4], col[4], best_row = 0, best_col = 0, next_row = 0, next_col = 0, total = 0;
  int r = 0, c = 0;

  for (gsize i = 0; i < n; i++)
    total += (double) samples[i] * samples[i];
  if (total / n < 1)
    return '-';
  for (int i = 0; i < 4; i++)
    {
      row[i] = goertzel (samples, n, rows[i], rate);
      col[i] = goertzel (samples, n, cols[i], rate);
    }
  for (int i = 0; i < 4; i++)
    {
      if (row[i] > best_row)
        next_row = best_row, best_row = row[i], r = i;
      else if (row[i] > next_row)
        next_row = row[i];
      if (col[i] > best_col)
        next_col = best_col, best_col = col[i], c = i;
      else if (col[i] > next_col)
        next_col = col[i];
    }
  if (best_row < 20 * next_row || best_col < 20 * next_col)
    return '?';
  return keys[r * 4 + c];
}

/* the keys in a run's samples as call_tones_render lays them out: each key's tone, then the silence after it */
static char *
read_keys (const gint16 *samples, gsize n, guint rate)
{
  gsize lead = (gsize) rate * CALL_TONES_LEAD_MS / 1000, on = (gsize) rate * CALL_TONES_ON_MS / 1000;
  gsize off = (gsize) rate * CALL_TONES_OFF_MS / 1000;
  GString *read = g_string_new (NULL);

  g_assert_cmpint (key_in (samples, lead, rate), ==, '-');
  for (gsize at = lead; at + on + off <= n; at += on + off)
    {
      g_string_append_c (read, key_in (samples + at, on, rate));
      g_assert_cmpint (key_in (samples + at + on, off, rate), ==, '-');
    }
  return g_string_free (read, FALSE);
}

static void
test_frequencies (void)
{
  guint low, high;

  for (guint i = 0; keys[i]; i++)
    {
      g_assert_true (call_tones_frequencies (keys[i], &low, &high));
      g_assert_cmpuint (low, ==, rows[i / 4]);
      g_assert_cmpuint (high, ==, cols[i % 4]);
    }
  g_assert_true (call_tones_frequencies ('d', &low, &high));
  g_assert_cmpuint (low, ==, 941);
  g_assert_cmpuint (high, ==, 1633);
  for (const char *c = ",;+wpE "; *c; c++)
    g_assert_false (call_tones_frequencies (*c, &low, &high));
  g_assert_false (call_tones_frequencies ('\0', &low, &high));
}

static void
test_render (void)
{
  gsize n;
  g_autofree gint16 *samples = call_tones_render ("0123456789*#ABCD", 8000, &n);
  g_autofree gint16 *skipped = NULL;
  g_autofree char *read = read_keys (samples, n, 8000);
  gint16 peak = 0;

  g_assert_cmpstr (read, ==, "0123456789*#ABCD");
  g_assert_cmpuint (n, ==, 8000 * call_tones_duration_ms ("0123456789*#ABCD") / 1000);
  for (gsize i = 0; i < n; i++)
    peak = MAX (peak, ABS (samples[i]));
  /* the pair at -6 dBFS at most: no clipping, and loud enough for a receiver */
  g_assert_cmpint (peak, <=, G_MAXINT16 / 2 + 1);
  g_assert_cmpint (peak, >, G_MAXINT16 / 4);
  /* anything but a key is left out */
  skipped = call_tones_render (",1;x5", 48000, &n);
  g_free (read);
  read = read_keys (skipped, n, 48000);
  g_assert_cmpstr (read, ==, "15");
  g_assert_null (call_tones_render ("", 48000, &n));
  g_assert_null (call_tones_render (",;x", 48000, &n));
  g_assert_cmpuint (call_tones_duration_ms ("x"), ==, 0);
  g_assert_cmpuint (call_tones_duration_ms ("1"), ==, CALL_TONES_LEAD_MS + CALL_TONES_ON_MS + CALL_TONES_OFF_MS);
}

typedef struct {
  GMainLoop *loop;
  gboolean done;
  GError *error;
} Run;

static void
on_done (const GError *error, gpointer data)
{
  Run *run = data;

  run->done = TRUE;
  run->error = error ? g_error_copy (error) : NULL;
  g_main_loop_quit (run->loop);
}

static gboolean
on_over (gpointer data)
{
  g_main_loop_quit (data);
  return G_SOURCE_REMOVE;
}

/* @tones played, the main loop run until it is done or @ms are over */
static void
play (CallTones *tones, const char *keys_played, guint ms, Run *run)
{
  g_autoptr(GError) error = NULL;
  guint over;

  memset (run, 0, sizeof *run);
  run->loop = g_main_loop_new (NULL, FALSE);
  g_assert_true (call_tones_play (tones, keys_played, on_done, run, &error));
  g_assert_no_error (error);
  g_assert_true (call_tones_is_playing (tones));
  over = g_timeout_add (ms, on_over, run->loop);
  g_main_loop_run (run->loop);
  if (run->done)
    g_source_remove (over);
  g_main_loop_unref (run->loop);
}

static void
test_played (void)
{
  g_autofree char *dir = g_dir_make_tmp ("test-call-tones-XXXXXX", NULL);
  g_autofree char *path = g_build_filename (dir, "tones.raw", NULL);
  g_autofree char *sink = g_strdup_printf ("filesink location=%s append=true", path);
  g_autofree char *contents = NULL;
  g_autofree char *read = NULL;
  CallTones *tones = call_tones_new ("hw:0,5");
  gsize first = (gsize) call_tones_duration_ms ("15") * (CALL_TONES_RATE / 1000);
  gsize second = (gsize) call_tones_duration_ms ("9#") * (CALL_TONES_RATE / 1000);
  gsize length;
  Run run;

  call_tones_set_test_sink (tones, sink);
  play (tones, "15", 30000, &run);
  g_assert_true (run.done);
  g_assert_no_error (run.error);
  g_assert_false (call_tones_is_playing (tones));
  /* the next run after it, into the same file */
  play (tones, "9#", 30000, &run);
  g_assert_true (run.done);
  g_assert_no_error (run.error);
  g_assert_true (g_file_get_contents (path, &contents, &length, NULL));
  /* every sample, as it was made: nothing converted on the way */
  g_assert_cmpuint (length, ==, (first + second) * sizeof (gint16));
  read = read_keys ((const gint16 *) contents, first, CALL_TONES_RATE);
  g_assert_cmpstr (read, ==, "15");
  g_free (read);
  read = read_keys ((const gint16 *) contents + first, second, CALL_TONES_RATE);
  g_assert_cmpstr (read, ==, "9#");
  call_tones_free (tones);
  g_unlink (path);
  g_rmdir (dir);
}

static void
test_sink_fails (void)
{
  CallTones *tones = call_tones_new ("hw:0,5");
  Run run;

  call_tones_set_test_sink (tones, "filesink location=/nonexistent/folder/tones.raw");
  play (tones, "1", 30000, &run);
  g_assert_true (run.done);
  g_assert_nonnull (run.error);
  g_clear_error (&run.error);
  g_assert_false (call_tones_is_playing (tones));
  call_tones_free (tones);
}

static void
test_refused (void)
{
  g_autoptr(GError) error = NULL;
  CallTones *tones = call_tones_new ("hw:0,5");
  Run run = { 0 };

  /* nothing to play */
  g_assert_false (call_tones_play (tones, ",;", on_done, &run, &error));
  g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
  g_clear_error (&error);
  /* one run at a time */
  call_tones_set_test_sink (tones, "fakesink sync=true");
  g_assert_true (call_tones_play (tones, "1", on_done, &run, NULL));
  g_assert_false (call_tones_play (tones, "2", on_done, &run, &error));
  g_assert_error (error, G_IO_ERROR, G_IO_ERROR_BUSY);
  /* freed while it plays: its done does not come */
  call_tones_free (tones);
  run.loop = g_main_loop_new (NULL, FALSE);
  g_timeout_add (1000, on_over, run.loop);
  g_main_loop_run (run.loop);
  g_main_loop_unref (run.loop);
  g_assert_false (run.done);
}

/* no sound server, so no sink on the call's PCM: done, with why, within CALL_TONES_FIND_MS */
static void
test_no_sound_server (void)
{
  CallTones *tones = call_tones_new ("hw:0,5");
  gint64 start = g_get_monotonic_time ();
  Run run;

  play (tones, "1", CALL_TONES_FIND_MS + 10000, &run);
  g_assert_true (run.done);
  g_assert_nonnull (run.error);
  g_test_message ("%s", run.error->message);
  g_clear_error (&run.error);
  g_assert_cmpint ((g_get_monotonic_time () - start) / 1000, <, CALL_TONES_FIND_MS + 5000);
  call_tones_free (tones);
}

static void
on_gst (gboolean ready, gpointer data)
{
  g_assert_true (ready);
  g_main_loop_quit (data);
}

int
main (int argc, char **argv)
{
  g_autoptr(GMainLoop) loop = g_main_loop_new (NULL, FALSE);
  g_autofree char *dir = g_dir_make_tmp ("test-call-tones-pulse-XXXXXX", NULL);
  g_autofree char *server = g_strdup_printf ("unix:%s/none", dir);
  int status;

  g_test_init (&argc, &argv, NULL);
  /* a sound server that is not there, whatever the desk has */
  g_setenv ("PULSE_SERVER", server, TRUE);
  /* the player warns of nothing itself; criticals stay fatal */
  g_log_set_always_fatal (G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
  /* GStreamer and its registry before any test: the registry is made on the first use, which under arm64 emulation
   * takes up to a minute, longer than gst_start_wait waits; then up for the player as the service has it */
  gst_init (NULL, NULL);
  gst_start_begin (NULL);
  gst_start_wait (on_gst, loop);
  g_main_loop_run (loop);
  g_test_add_func ("/call-tones/frequencies", test_frequencies);
  g_test_add_func ("/call-tones/render", test_render);
  g_test_add_func ("/call-tones/played", test_played);
  g_test_add_func ("/call-tones/sink-fails", test_sink_fails);
  g_test_add_func ("/call-tones/refused", test_refused);
  g_test_add_func ("/call-tones/no-sound-server", test_no_sound_server);
  status = g_test_run ();
  g_rmdir (dir);
  return status;
}
