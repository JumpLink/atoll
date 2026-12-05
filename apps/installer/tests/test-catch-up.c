/* Package lists behind the store (inst_job_set_wanted, RefreshSources): the store offers a version published after
 * apt last looked, so the lists have only the installed one. Against the demo's stand-in PackageKit (inst-demo.h:
 * candidate= until a refresh, fresh= after it), each case in a process of its own with its own settings:
 *   - the lists catch up: one refresh, then the wanted version is installed;
 *   - they do not: one refresh, then "This update is not available yet", never "done" with nothing changed;
 *   - they were refreshed a moment ago: no second refresh, the same answer;
 *   - without a wanted version nothing is refreshed (the old way);
 * and which Resolve answers are behind the versions asked for. */
#include "inst-demo.h"
#include "inst-job.h"
#include "inst-pk.h"

#include <locale.h>

#define BEHIND "package=meinblox,installed=0.2-1,candidate=0.2-1,delay=1"
#define CATCH_UP BEHIND ",fresh=0.2.1-1"
#define NOT_YET_TEXT "This update is not available yet. Try again in a few minutes."

typedef struct {
  GMainLoop *loop;
  gboolean   refreshing_seen, ready_seen;
} Run;

static void
on_changed (InstJob *job, Run *run)
{
  if (!g_strcmp0 (inst_job_get_status_id (job), "refreshing"))
    run->refreshing_seen = TRUE;
  if (inst_job_get_phase (job) == INST_PHASE_READY && !run->ready_seen)
    {
      run->ready_seen = TRUE;
      if (inst_job_can_start (job))
        inst_job_start (job);
      else
        g_main_loop_quit (run->loop);
    }
}

static void
on_finished (InstJob *job, Run *run)
{
  g_main_loop_quit (run->loop);
}

/* an update of meinblox as Software asks for it, to `wanted` (or none), until it ends or waits at READY */
static InstJob *
run_update (const char *wanted, Run *run)
{
  InstJob *job = inst_job_new_package ("meinblox");

  run->loop = g_main_loop_new (NULL, FALSE);
  inst_job_set_wanted (job, wanted);
  g_signal_connect (job, "changed", G_CALLBACK (on_changed), run);
  g_signal_connect (job, "finished", G_CALLBACK (on_finished), run);
  inst_job_prepare (job);
  g_main_loop_run (run->loop);
  g_main_loop_unref (run->loop);
  return job;
}

static void
in_subprocess (const char *path, const char *demo)
{
  g_auto (GStrv) envp = g_environ_setenv (g_get_environ (), "VIBEOS_INSTALLER_DEMO", demo, TRUE);

  g_test_trap_subprocess_with_envp (path, (const char *const *) envp, 60 * G_USEC_PER_SEC,
                                    G_TEST_SUBPROCESS_INHERIT_STDERR);
  g_test_trap_assert_passed ();
}

static void
test_catch_up (void)
{
  g_autoptr (InstJob) job = NULL;
  Run run = { 0 };

  if (!g_test_subprocess ())
    {
      in_subprocess ("/catch-up/catch-up", CATCH_UP);
      return;
    }
  job = run_update ("0.2.1-1", &run);
  g_assert_true (run.refreshing_seen);
  g_assert_cmpint (inst_pk_demo_refreshes, ==, 1);
  g_assert_cmpstr (inst_job_get_result (job), ==, "done");
  g_assert_cmpstr (inst_job_get_plan (job)->version, ==, "0.2.1-1");
  g_assert_cmpint (inst_job_get_plan (job)->change, ==, INST_CHANGE_UPGRADE);
  /* the refresh counts: RefreshSources leaves these lists alone for a while */
  g_assert_cmpint (inst_lists_age (), <, INST_LISTS_RECENT);
}

static void
test_not_yet (void)
{
  g_autoptr (InstJob) job = NULL;
  Run run = { 0 };

  if (!g_test_subprocess ())
    {
      in_subprocess ("/catch-up/not-yet", BEHIND);
      return;
    }
  job = run_update ("0.2.1-1", &run);
  g_assert_true (run.refreshing_seen);
  g_assert_cmpint (inst_pk_demo_refreshes, ==, 1);
  /* nothing to ask and nothing installed: the same version again would be a no-op that says "done" */
  g_assert_false (run.ready_seen);
  g_assert_cmpstr (inst_job_get_result (job), ==, "failed");
  g_assert_cmpstr (inst_job_get_text (job), ==, NOT_YET_TEXT);
}

static void
test_just_refreshed (void)
{
  g_autoptr (InstJob) job = NULL;
  Run run = { 0 };

  if (!g_test_subprocess ())
    {
      in_subprocess ("/catch-up/just-refreshed", BEHIND);
      return;
    }
  /* another job, or RefreshSources, refreshed them a moment ago and found what there is */
  inst_lists_touch ();
  job = run_update ("0.2.1-1", &run);
  g_assert_false (run.refreshing_seen);
  g_assert_cmpint (inst_pk_demo_refreshes, ==, 0);
  g_assert_cmpstr (inst_job_get_result (job), ==, "failed");
  g_assert_cmpstr (inst_job_get_text (job), ==, NOT_YET_TEXT);
}

static void
test_no_wanted (void)
{
  g_autoptr (InstJob) job = NULL;
  Run run = { 0 };

  if (!g_test_subprocess ())
    {
      in_subprocess ("/catch-up/no-wanted", CATCH_UP);
      return;
    }
  job = run_update (NULL, &run);
  g_assert_false (run.refreshing_seen);
  g_assert_cmpint (inst_pk_demo_refreshes, ==, 0);
  g_assert_cmpstr (inst_job_get_plan (job)->version, ==, "0.2-1");
}

static void
add (GPtrArray *packages, guint info, const char *name, const char *version)
{
  g_autofree char *id = g_strdup_printf ("%s;%s;arm64;%s", name, version,
                                         info == INST_PK_INFO_INSTALLED ? "installed:vibeos-main" : "vibeos-main");

  g_ptr_array_add (packages, inst_pk_package_new (info, id, NULL));
}

static void
test_behind (void)
{
  g_autoptr (GPtrArray) packages = g_ptr_array_new_with_free_func ((GDestroyNotify) inst_pk_package_free);
  g_autoptr (GHashTable) wanted = g_hash_table_new (g_str_hash, g_str_equal);

  add (packages, INST_PK_INFO_INSTALLED, "meinblox", "0.2-1");
  add (packages, INST_PK_INFO_INSTALLED, "notes", "1.0-1");
  add (packages, INST_PK_INFO_AVAILABLE, "notes", "1.1-1");
  g_assert_cmpstr (inst_pk_newest_version (packages, "notes"), ==, "1.1-1");
  g_assert_cmpstr (inst_pk_newest_version (packages, "meinblox"), ==, "0.2-1");
  g_assert_null (inst_pk_newest_version (packages, "chess"));

  g_hash_table_insert (wanted, "notes", "1.1-1");
  g_assert_false (inst_pk_sources_behind (packages, wanted));
  /* what is installed is the newest the lists know: behind the store's 0.2.1-1 */
  g_hash_table_insert (wanted, "meinblox", "0.2.1-1");
  g_assert_true (inst_pk_sources_behind (packages, wanted));
  /* the lists caught up, or went past it */
  add (packages, INST_PK_INFO_AVAILABLE, "meinblox", "0.2.2-1");
  g_assert_false (inst_pk_sources_behind (packages, wanted));
  /* a package the lists do not know at all */
  g_hash_table_insert (wanted, "chess", "1:48.0-1");
  g_assert_true (inst_pk_sources_behind (packages, wanted));
}

int
main (int argc, char **argv)
{
  setlocale (LC_ALL, "C");
  g_setenv ("LANGUAGE", "C", TRUE);
  g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
  g_test_add_func ("/catch-up/catch-up", test_catch_up);
  g_test_add_func ("/catch-up/not-yet", test_not_yet);
  g_test_add_func ("/catch-up/just-refreshed", test_just_refreshed);
  g_test_add_func ("/catch-up/no-wanted", test_no_wanted);
  g_test_add_func ("/catch-up/behind", test_behind);
  return g_test_run ();
}
