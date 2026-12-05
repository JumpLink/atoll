/* call-recorder: a recording with the announcement, and ones whose announcement cannot be played into the call (an
 * error, or a sink that never takes it), which go on being recorded with their file kept; a source that goes before
 * anything is recorded and comes back (one recording, not a failure), one that never comes back (a failure after
 * CALL_RECORDER_WAIT_MS), and one that goes after it recorded (the recording ends, its file kept). GStreamer's test
 * elements stand in for the sound server's source and sinks (call_recorder_set_test_elements); G_TEST_SRCDIR: the
 * source, for the English announcement */
#include "../src/call-recorder.h"

#include <glib/gstdio.h>
#include <gst/gst.h>

#define SOURCE "audiotestsrc is-live=true wave=sine freq=440"
#define SINK "fakesink sync=true"
/* a source that fails after 14 buffers of 1024 samples, 0.3 s: as the S10e's went 0.3 s into its first recording, when
 * the call's firmware took the card off its Voice Call profile to boot */
#define SOURCE_GOES SOURCE " ! identity error-after=14"
/* one that fails 3 s in, after it recorded */
#define SOURCE_GOES_LATER SOURCE " ! identity error-after=140"

typedef struct {
  GMainLoop *loop;
  gboolean stopped;
  CallRecorderEnd end;
  gint64 stopped_ms;            /* since the recording started */
  gint64 started;
  CallRecorder *recorder;
  guint back_id;
} Run;

static void
on_stopped (CallRecorderEnd end, gpointer data)
{
  Run *run = data;

  run->stopped = TRUE;
  run->end = end;
  run->stopped_ms = (g_get_monotonic_time () - run->started) / 1000;
  g_main_loop_quit (run->loop);
}

/* the source back, one that goes on */
static gboolean
on_back (gpointer data)
{
  Run *run = data;

  run->back_id = 0;
  call_recorder_set_test_elements (run->recorder, SOURCE, SINK);
  call_recorder_set_test_source_back (run->recorder);
  return G_SOURCE_REMOVE;
}

static gboolean
on_time (gpointer data)
{
  g_main_loop_quit (data);
  return G_SOURCE_REMOVE;
}

/* a recording from @source into a new folder, its announcement played into @sink, the source back after @back_ms
 * (0: never) if it went; the main loop runs until the recorder stops by itself or @ms are over. The file's path in
 * @path */
static void
record_from (const char *source, const char *sink, guint announce_ms, guint back_ms, guint ms, Run *run, char **path)
{
  g_autofree char *announcement = g_test_build_filename (G_TEST_DIST, "data", "sounds", "call-recording-en.opus",
                                                         NULL);
  g_autofree char *folder = g_dir_make_tmp ("test-call-recorder-XXXXXX", NULL);
  g_autoptr(GError) error = NULL;
  CallRecorder *recorder;
  guint timer;

  g_assert_nonnull (folder);
  *path = g_build_filename (folder, "Call recordings", "+447700900123_261130_120000000.opus", NULL);
  run->loop = g_main_loop_new (NULL, FALSE);
  run->stopped = FALSE;
  recorder = call_recorder_new (on_stopped, run);
  run->recorder = recorder;
  call_recorder_set_test_elements (recorder, source, sink);
  if (announce_ms)
    call_recorder_set_test_announce_ms (recorder, announce_ms);
  run->started = g_get_monotonic_time ();
  g_assert_true (call_recorder_start (recorder, *path, "hw:Test,4", "hw:Test,5", announcement, &error));
  g_assert_no_error (error);
  timer = g_timeout_add (ms, on_time, run->loop);
  run->back_id = back_ms ? g_timeout_add (back_ms, on_back, run) : 0;
  g_main_loop_run (run->loop);
  if (run->stopped)
    g_source_remove (timer);
  else
    call_recorder_stop (recorder);
  g_clear_handle_id (&run->back_id, g_source_remove);
  g_assert_false (call_recorder_is_recording (recorder));
  call_recorder_free (recorder);
  g_main_loop_unref (run->loop);
}

static void
record (const char *sink, guint announce_ms, guint ms, Run *run, char **path)
{
  record_from (SOURCE, sink, announce_ms, 0, ms, run, path);
}

/* the file, if left, and the folders record () made */
static void
clean (const char *path)
{
  g_autofree char *folder = g_path_get_dirname (path);
  g_autofree char *top = g_path_get_dirname (folder);

  g_unlink (path);
  g_rmdir (folder);
  g_rmdir (top);
}

static gboolean
file_with_audio (const char *path)
{
  GStatBuf st;

  return g_stat (path, &st) == 0 && st.st_size > 4096;
}

/* the files in @path's folder */
static guint
files_beside (const char *path)
{
  g_autofree char *folder = g_path_get_dirname (path);
  g_autoptr(GDir) dir = g_dir_open (folder, 0, NULL);
  guint n = 0;

  while (dir && g_dir_read_name (dir))
    n++;
  return n;
}

/* played to its end in time: the recording goes on until it is stopped, and its file stays */
static void
test_announced (void)
{
  Run run;
  g_autofree char *path = NULL;

  record (SINK, 0, 5000, &run, &path);
  g_assert_false (run.stopped);
  g_assert_true (file_with_audio (path));
  clean (path);
}

/* a sink that takes one buffer and no more (as a node whose PCM something else holds): no error, so the time for
 * the announcement runs out: it is given up, and the call goes on being recorded, its file kept */
static void
test_never_played (void)
{
  Run run;
  g_autofree char *path = NULL;

  record ("appsink max-buffers=1 drop=false sync=false", 1500, 8000, &run, &path);
  g_assert_false (run.stopped);
  g_assert_true (file_with_audio (path));
  clean (path);
}

/* a sink that fails: the announcement given up at once, the call goes on being recorded, its file kept */
static void
test_sink_fails (void)
{
  Run run;
  g_autofree char *path = NULL;

  record ("filesink location=/nonexistent/announcement", 0, 8000, &run, &path);
  g_assert_false (run.stopped);
  g_assert_true (file_with_audio (path));
  clean (path);
}

/* the source gone 0.3 s in, back 2 s later: one recording, from the source that came back, not a failure */
static void
test_source_back (void)
{
  Run run;
  g_autofree char *path = NULL;

  record_from (SOURCE_GOES, SINK, 0, 2300, 7000, &run, &path);
  g_assert_false (run.stopped);
  g_assert_true (file_with_audio (path));
  g_assert_cmpuint (files_beside (path), ==, 1);
  clean (path);
}

/* the source gone 0.3 s in, never back: a failure once it has been waited for, as at the start, and no file */
static void
test_source_never_back (void)
{
  Run run;
  g_autofree char *path = NULL;

  record_from (SOURCE_GOES, SINK, 0, 0, 15000, &run, &path);
  g_assert_true (run.stopped);
  g_assert_cmpint (run.end, ==, CALL_RECORDER_FAILED);
  g_assert_cmpint (run.stopped_ms, >=, CALL_RECORDER_WAIT_MS);
  g_assert_cmpint (run.stopped_ms, <, CALL_RECORDER_WAIT_MS + 5000);
  g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));
  clean (path);
}

/* the source gone 3 s in, after it recorded (the call's profile left): the recording ends, its file kept, as before */
static void
test_source_gone_later (void)
{
  Run run;
  g_autofree char *path = NULL;

  record_from (SOURCE_GOES_LATER, SINK, 0, 0, 8000, &run, &path);
  g_assert_true (run.stopped);
  g_assert_cmpint (run.end, ==, CALL_RECORDER_ENDED);
  g_assert_true (file_with_audio (path));
  clean (path);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  /* GStreamer and its registry before any test: the registry is made on the first use, which under arm64 emulation
   * (a package build) takes up to a minute, and made inside a test it ran in that test's time, which ended before
   * anything was recorded */
  gst_init (NULL, NULL);
  /* the recorder warns of each failure these tests make: criticals stay fatal, warnings are logged */
  g_log_set_always_fatal (G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
  g_test_add_func ("/call-recorder/announced", test_announced);
  g_test_add_func ("/call-recorder/never-played", test_never_played);
  g_test_add_func ("/call-recorder/sink-fails", test_sink_fails);
  g_test_add_func ("/call-recorder/source-back", test_source_back);
  g_test_add_func ("/call-recorder/source-never-back", test_source_never_back);
  g_test_add_func ("/call-recorder/source-gone-later", test_source_gone_later);
  return g_test_run ();
}
