/* inst-system: the System update's state, its words, the guard's match, and the job against a stand-in helper (a
 * script writing the state file as vibeos-system-update does). No root, no pkexec, no apt. */
#include "inst-pk.h"
#include "inst-system.h"

#include <glib/gstdio.h>
#include <string.h>

static char *dir;

static char *
path (const char *name)
{
  return g_build_filename (dir, name, NULL);
}

static void
put (const char *name, const char *text)
{
  g_autofree char *p = path (name);

  g_assert_true (g_file_set_contents (p, text, -1, NULL));
}

static void
script (const char *name, const char *text)
{
  g_autofree char *p = path (name);

  put (name, text);
  g_assert_cmpint (g_chmod (p, 0755), ==, 0);
}

/* the helper's stand-in: check-power, start, alive and index answer from files in the test's directory */
static void
setup (const char *power_rc, const char *start_status, const char *alive_rc)
{
  g_autofree char *helper = path ("helper"), *pkexec = path ("pkexec"), *status = path ("status");

  script ("helper",
          "#!/bin/sh\n"
          "d=$(dirname \"$0\")\n"
          "case $1 in\n"
          "check-power) exit $(cat \"$d/power-rc\") ;;\n"
          "start) [ ! -s \"$d/start-status\" ] || { cp \"$d/start-status\" \"$d/status.new\" && mv \"$d/status.new\" \"$d/status\"; }; exit 0 ;;\n"
          "alive) exit $(cat \"$d/alive-rc\") ;;\n"
          "index) cat \"$d/index\" ;;\n"
          "esac\n");
  script ("pkexec", "#!/bin/sh\nexit 126\n");
  put ("power-rc", power_rc);
  put ("start-status", start_status);
  put ("alive-rc", alive_rc);
  g_unlink (status);
  inst_system_set_paths (helper, NULL, status, 20, 200);
}

static void
test_parse (void)
{
  InstSystemStatus s = { 0 };
  g_autofree char *m = NULL;

  inst_system_status_parse (&s, "state=installing\npercent=47\nphase=system\ndetail=libvibeos-1-0\nreason=\n"
                                "names=\nversion=1:0.1.7\nrestart=no\nsize=61234567\n");
  g_assert_cmpstr (s.state, ==, "installing");
  g_assert_cmpint (s.percent, ==, 47);
  g_assert_cmpstr (s.phase, ==, "system");
  g_assert_cmpstr (s.version, ==, "1:0.1.7");
  g_assert_false (s.restart);
  g_assert_cmpuint (s.size, ==, 61234567);
  g_assert_false (inst_system_state_final (s.state));
  g_assert_cmpstr (inst_system_status_id (&s), ==, "installing");

  inst_system_status_parse (&s, "state=done\npercent=100\nversion=1:0.1.7\nrestart=yes\n");
  g_assert_true (inst_system_state_final (s.state));
  g_assert_cmpstr (inst_system_result (&s), ==, "done");
  m = inst_system_message (&s);
  g_assert_cmpstr (m, ==, "VibeOS 0.1.7 is installed. Restart the phone to finish.");
  g_clear_pointer (&m, g_free);

  inst_system_status_parse (&s, "state=done\nrestart=no\n");
  m = inst_system_message (&s);
  g_assert_cmpstr (m, ==, "VibeOS is up to date.");
  g_clear_pointer (&m, g_free);

  inst_system_status_parse (&s, "state=refused\nreason=removal\nnames=vibeos-navi\n");
  g_assert_cmpstr (inst_system_result (&s), ==, "refused");
  m = inst_system_message (&s);
  g_assert_nonnull (strstr (m, "would remove vibeos-navi,"));
  g_clear_pointer (&m, g_free);

  inst_system_status_parse (&s, "state=refused\nreason=missing\nnames=a b c d e\n");
  m = inst_system_message (&s);
  g_assert_nonnull (strstr (m, "(a, b, c and 2 more)"));
  g_clear_pointer (&m, g_free);

  inst_system_status_parse (&s, "state=failed\nreason=dpkg\n");
  g_assert_cmpstr (inst_system_result (&s), ==, "failed");
  m = inst_system_message (&s);
  g_assert_nonnull (strstr (m, "Restart the phone"));
  g_clear_pointer (&m, g_free);

  inst_system_status_parse (&s, "state=interrupted\nreason=interrupted\n");
  g_assert_true (inst_system_state_final (s.state));
  g_assert_cmpstr (inst_system_result (&s), ==, "failed");

  /* nothing since the phone started */
  inst_system_status_parse (&s, "");
  g_assert_cmpstr (s.state, ==, "");
  g_assert_false (inst_system_state_final (s.state));
  inst_system_status_clear (&s);
}

static void
test_guard (void)
{
  g_autoptr (GHashTable) index = NULL;
  g_autoptr (GPtrArray) packages = g_ptr_array_new_with_free_func ((GDestroyNotify) inst_pk_package_free);

  setup ("0", "", "0");
  put ("index", "libvibeos-1-0 1:0.1.7\nlibwebkitgtk-6.0-4 2.54.3-1+neo6\nvibeos-navi 1:0.1.7\n");
  index = inst_system_index ();
  g_assert_cmpuint (g_hash_table_size (index), ==, 3);

  /* a new package of the system component, nothing updated: allowed */
  g_ptr_array_add (packages, inst_pk_package_new (INST_PK_INFO_INSTALLING, "vibeos-navi;1:0.1.7;arm64;local", ""));
  /* Debian's update, and a VibeOS package at a version the system component does not have (main's hotfix) */
  g_ptr_array_add (packages, inst_pk_package_new (INST_PK_INFO_UPDATING, "libfoo;2.0;arm64;debian-unstable-main", ""));
  g_ptr_array_add (packages, inst_pk_package_new (INST_PK_INFO_UPDATING, "libvibeos-1-0;1:0.1.6+1;arm64;local", ""));
  g_assert_null (inst_system_index_hit (index, packages));
  /* the system component's version updated: refused, named */
  g_ptr_array_add (packages, inst_pk_package_new (INST_PK_INFO_UPDATING, "libvibeos-1-0;1:0.1.7;arm64;local", ""));
  g_assert_cmpstr (inst_system_index_hit (index, packages), ==, "libvibeos-1-0");

  /* no system component (a phone of 0.1.6): nothing is ever refused */
  put ("index", "");
  g_clear_pointer (&index, g_hash_table_unref);
  index = inst_system_index ();
  g_assert_cmpuint (g_hash_table_size (index), ==, 0);
  g_assert_null (inst_system_index_hit (index, packages));
}

typedef struct {
  GMainLoop *loop;
  GPtrArray *statuses;
  int        top_percent;
} Watch;

static void
on_changed (InstSystemJob *job, Watch *w)
{
  const char *status = inst_system_job_get_status (job);

  if (!w->statuses->len || g_strcmp0 (g_ptr_array_index (w->statuses, w->statuses->len - 1), status))
    g_ptr_array_add (w->statuses, g_strdup (status));
  w->top_percent = MAX (w->top_percent, inst_system_job_get_percent (job));
}

static void
on_finished (InstSystemJob *job, Watch *w)
{
  g_main_loop_quit (w->loop);
}

static gboolean
give_up (gpointer data)
{
  g_assert_not_reached ();
  return G_SOURCE_REMOVE;
}

/* runs `job` to its end; `then` is put as the state file after `after_ms` (NULL: nothing) */
typedef struct {
  const char *text;
} Later;

static gboolean
write_later (gpointer data)
{
  Later *later = data;
  g_autofree char *tmp = path ("status.new"), *p = path ("status");

  g_assert_true (g_file_set_contents (tmp, later->text, -1, NULL));
  g_assert_cmpint (g_rename (tmp, p), ==, 0);
  return G_SOURCE_REMOVE;
}

static InstSystemJob *
run_job (Watch *w, const char *then, guint after_ms)
{
  InstSystemJob *job = inst_system_job_new (7);
  Later later = { then };
  guint timeout = g_timeout_add_seconds (20, give_up, NULL);

  w->loop = g_main_loop_new (NULL, FALSE);
  w->statuses = g_ptr_array_new_with_free_func (g_free);
  w->top_percent = -1;
  g_signal_connect (job, "changed", G_CALLBACK (on_changed), w);
  g_signal_connect (job, "finished", G_CALLBACK (on_finished), w);
  if (then)
    g_timeout_add (after_ms, write_later, &later);
  inst_system_job_start (job);
  g_main_loop_run (w->loop);
  g_source_remove (timeout);
  g_main_loop_unref (w->loop);
  g_assert_true (inst_system_job_is_finished (job));
  return job;
}

static gboolean
has_status (Watch *w, const char *status)
{
  for (guint i = 0; i < w->statuses->len; i++)
    if (!strcmp (g_ptr_array_index (w->statuses, i), status))
      return TRUE;
  return FALSE;
}

static void
test_job_battery (void)
{
  Watch w;
  g_autoptr (InstSystemJob) job = NULL;

  setup ("1", "state=installing\n", "0");
  job = run_job (&w, NULL, 0);
  g_assert_cmpstr (inst_system_job_get_result (job), ==, "refused");
  g_assert_nonnull (strstr (inst_system_job_get_message (job), "battery is too low"));
  g_assert_false (has_status (&w, "waiting-for-auth"));   /* refused before any password */
  g_ptr_array_unref (w.statuses);
}

static void
test_job_dismissed (void)
{
  Watch w;
  g_autoptr (InstSystemJob) job = NULL;
  g_autofree char *helper = path ("helper"), *pkexec = path ("pkexec"), *status = path ("status");

  setup ("0", "state=installing\n", "0");
  inst_system_set_paths (helper, pkexec, status, 20, 200);
  job = run_job (&w, NULL, 0);
  g_assert_cmpstr (inst_system_job_get_result (job), ==, "cancelled");
  g_assert_true (has_status (&w, "waiting-for-auth"));
  g_ptr_array_unref (w.statuses);
}

static void
test_job_done (void)
{
  Watch w;
  g_autoptr (InstSystemJob) job = NULL;

  setup ("0", "state=downloading\npercent=30\nversion=1:0.1.7\n", "0");
  job = run_job (&w, "state=done\npercent=100\nversion=1:0.1.7\nrestart=yes\n", 600);
  g_assert_cmpstr (inst_system_job_get_result (job), ==, "done");
  g_assert_cmpstr (inst_system_job_get_message (job), ==, "VibeOS 0.1.7 is installed. Restart the phone to finish.");
  g_assert_true (inst_system_job_get_state (job)->restart);
  g_assert_true (has_status (&w, "downloading"));
  g_assert_cmpint (w.top_percent, ==, 30);
  g_ptr_array_unref (w.statuses);
}

static void
test_job_attach_dead (void)
{
  Watch w;
  g_autoptr (InstSystemJob) job = NULL;

  /* the file says it runs, its unit is gone: no second start, the job ends as interrupted */
  setup ("1", "", "3");
  put ("status", "state=installing\npercent=60\n");
  job = run_job (&w, NULL, 0);
  g_assert_cmpstr (inst_system_job_get_result (job), ==, "failed");
  g_assert_nonnull (strstr (inst_system_job_get_message (job), "cut short"));
  g_ptr_array_unref (w.statuses);
}

static void
test_job_attach_refused (void)
{
  Watch w;
  g_autoptr (InstSystemJob) job = NULL;

  /* it runs (alive), goes quiet past the check, then is refused */
  setup ("1", "", "0");
  put ("status", "state=checking\npercent=4\n");
  job = run_job (&w, "state=refused\nreason=removal\nnames=vibeos-navi\n", 500);
  g_assert_cmpstr (inst_system_job_get_result (job), ==, "refused");
  g_assert_nonnull (strstr (inst_system_job_get_message (job), "vibeos-navi"));
  g_assert_true (has_status (&w, "checking"));
  g_ptr_array_unref (w.statuses);
}

int
main (int argc, char **argv)
{
  g_autoptr (GError) error = NULL;
  int ret;

  g_test_init (&argc, &argv, NULL);
  dir = g_dir_make_tmp ("test-system-XXXXXX", &error);
  g_assert_no_error (error);
  g_test_add_func ("/system/parse", test_parse);
  g_test_add_func ("/system/guard", test_guard);
  g_test_add_func ("/system/job/battery", test_job_battery);
  g_test_add_func ("/system/job/dismissed", test_job_dismissed);
  g_test_add_func ("/system/job/done", test_job_done);
  g_test_add_func ("/system/job/attach-dead", test_job_attach_dead);
  g_test_add_func ("/system/job/attach-refused", test_job_attach_refused);
  ret = g_test_run ();
  {
    /* the test's own directory: its files by name, then the directory */
    const char *names[] = { "helper", "pkexec", "status", "status.new", "power-rc", "start-status", "alive-rc",
                            "index", NULL };

    for (guint i = 0; names[i]; i++)
      {
        g_autofree char *p = path (names[i]);

        g_unlink (p);
      }
    g_rmdir (dir);
  }
  g_free (dir);
  return ret;
}
