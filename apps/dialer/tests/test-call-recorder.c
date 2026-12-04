/* call-recorder: a recording with the announcement, and one whose announcement cannot be played into the call (an
 * error, or a sink that never takes it), which ends as not announced with its file gone. GStreamer's test elements
 * stand in for the sound server's source and sinks (call_recorder_set_test_elements); G_TEST_SRCDIR: the source, for
 * the English announcement */
#include "../src/call-recorder.h"

#include <glib/gstdio.h>
#include <gst/gst.h>

#define SOURCE "audiotestsrc is-live=true wave=sine freq=440"

typedef struct {
  GMainLoop *loop;
  gboolean stopped;
  CallRecorderEnd end;
} Run;

static void
on_stopped (CallRecorderEnd end, gpointer data)
{
  Run *run = data;

  run->stopped = TRUE;
  run->end = end;
  g_main_loop_quit (run->loop);
}

static gboolean
on_time (gpointer data)
{
  g_main_loop_quit (data);
  return G_SOURCE_REMOVE;
}

/* a recording into a new folder, its announcement played into @sink; the main loop runs until the recorder stops
 * by itself or @ms are over. The file's path in @path */
static void
record (const char *sink, guint announce_ms, guint ms, Run *run, char **path)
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
  call_recorder_set_test_elements (recorder, SOURCE, sink);
  if (announce_ms)
    call_recorder_set_test_announce_ms (recorder, announce_ms);
  g_assert_true (call_recorder_start (recorder, *path, "hw:Test,4", "hw:Test,5", announcement, &error));
  g_assert_no_error (error);
  timer = g_timeout_add (ms, on_time, run->loop);
  g_main_loop_run (run->loop);
  if (run->stopped)
    g_source_remove (timer);
  else
    call_recorder_stop (recorder);
  g_assert_false (call_recorder_is_recording (recorder));
  call_recorder_free (recorder);
  g_main_loop_unref (run->loop);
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

/* played to its end in time: the recording goes on until it is stopped, and its file stays */
static void
test_announced (void)
{
  Run run;
  g_autofree char *path = NULL;

  record ("fakesink sync=true", 0, 5000, &run, &path);
  g_assert_false (run.stopped);
  g_assert_true (file_with_audio (path));
  clean (path);
}

/* a sink that takes one buffer and no more (as a node whose PCM something else holds): no error, no end, so the
 * time runs out: not recorded, the file gone */
static void
test_never_played (void)
{
  Run run;
  g_autofree char *path = NULL;

  record ("appsink max-buffers=1 drop=false sync=false", 1500, 8000, &run, &path);
  g_assert_true (run.stopped);
  g_assert_cmpint (run.end, ==, CALL_RECORDER_NOT_ANNOUNCED);
  g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));
  clean (path);
}

/* a sink that fails: not recorded, the file gone, at once */
static void
test_sink_fails (void)
{
  Run run;
  g_autofree char *path = NULL;
  gint64 start = g_get_monotonic_time ();

  record ("filesink location=/nonexistent/announcement", 0, 8000, &run, &path);
  g_assert_true (run.stopped);
  g_assert_cmpint (run.end, ==, CALL_RECORDER_NOT_ANNOUNCED);
  g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));
  g_assert_cmpint (g_get_monotonic_time () - start, <, CALL_RECORDER_ANNOUNCE_MS * 1000);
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
  return g_test_run ();
}
