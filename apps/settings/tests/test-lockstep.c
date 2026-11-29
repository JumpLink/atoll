/* ns-lockstep: the login keyring is given the new password only once the root side said yes, in both directions
 * (to Swipe, and from it to a PIN or pattern: the same two steps), with stand-ins for both that record their input.
 *
 *   - the root side yes: the keyring step runs, each with its own input
 *   - the root side no (a wrong secret, polkit's refusal, a crash, no program): the keyring step never runs
 *   - the keyring step failing, or missing: reported, after the root side's yes
 */
#include "../src/ns-lockstep.h"

#include <glib/gstdio.h>
#include <string.h>

static char *dir;
static GMainLoop *loop;
static int lock_status, keyring_status;
static int nexts;
static int failures;

static void
next (gpointer data)
{
  nexts++;
}

static void
done (int lock, int keyring, gpointer data)
{
  lock_status = lock;
  keyring_status = keyring;
  g_main_loop_quit (loop);
}

static char *
recorded (const char *name)
{
  g_autofree char *path = g_build_filename (dir, name, NULL);
  char *text = NULL;
  if (!g_file_get_contents (path, &text, NULL, NULL))
    return NULL;
  return text;
}

static void
forget (void)
{
  g_autofree char *lock = g_build_filename (dir, "lock.in", NULL), *keyring = g_build_filename (dir, "keyring.in", NULL);
  g_unlink (lock);
  g_unlink (keyring);
}

/* the root side as `lock_script`, the keyring's as `keyring_script` (sh -c), with two secrets as input */
static void
run (const char *lock_script, const char *keyring_script)
{
  g_autofree char *lock = g_strdup_printf ("cat > '%s/lock.in'; %s", dir, lock_script);
  g_autofree char *keyring = g_strdup_printf ("cat > '%s/keyring.in'; %s", dir, keyring_script);
  const char *lock_argv[] = { "sh", "-c", lock, NULL }, *keyring_argv[] = { "sh", "-c", keyring, NULL };
  g_autoptr (GBytes) lock_input = g_bytes_new ("1478\0", 5), keyring_input = g_bytes_new ("\n1478\n", 6);

  forget ();
  nexts = 0;
  ns_lockstep_run (lock_argv, lock_input, keyring_argv, keyring_input, next, done, NULL);
  g_main_loop_run (loop);
}

static void
check (const char *name, gboolean ok)
{
  g_print ("%s %s\n", ok ? "PASS" : "FAIL", name);
  failures += !ok;
}

int
main (void)
{
  dir = g_dir_make_tmp ("lockstep-XXXXXX", NULL);
  loop = g_main_loop_new (NULL, FALSE);

  run ("exit 0", "exit 0");
  {
    g_autofree char *lock = recorded ("lock.in"), *keyring = recorded ("keyring.in");
    check ("yes: the root side had its input", lock && !memcmp (lock, "1478\0", 5));
    check ("yes: then the keyring had its own", keyring && !strcmp (keyring, "\n1478\n"));
    check ("yes: both said 0", lock_status == 0 && keyring_status == 0);
    check ("yes: next() once, between them", nexts == 1);
  }

  const struct { const char *script, *name; int status; } refused[] = {
    { "exit 1", "a wrong secret (1)", 1 },
    { "exit 4", "still Swipe (4)", 4 },
    { "exit 126", "polkit said no (126)", 126 },
    { "kill -KILL $$", "killed", NS_LOCKSTEP_FAILED },
  };
  for (guint i = 0; i < G_N_ELEMENTS (refused); i++) {
    run (refused[i].script, "exit 0");
    g_autofree char *keyring = recorded ("keyring.in");
    g_autofree char *name = g_strdup_printf ("no: %s: the keyring never asked", refused[i].name);
    check (name, keyring == NULL && lock_status == refused[i].status && keyring_status == NS_LOCKSTEP_NOT_RUN &&
           nexts == 0);
  }
  {
    const char *lock_argv[] = { "/nonexistent/vibeos-set-screen-lock", NULL };
    g_autofree char *keyring = g_strdup_printf ("cat > '%s/keyring.in'", dir);
    const char *keyring_argv[] = { "sh", "-c", keyring, NULL };
    forget ();
    nexts = 0;
    ns_lockstep_run (lock_argv, NULL, keyring_argv, NULL, next, done, NULL);
    /* (done() ran already: nothing to wait for) */
    g_autofree char *got = recorded ("keyring.in");
    check ("no program for the root side: the keyring never asked",
           got == NULL && lock_status == NS_LOCKSTEP_FAILED && keyring_status == NS_LOCKSTEP_NOT_RUN && nexts == 0);
  }

  run ("exit 0", "exit 2");
  check ("the keyring locked (2): reported after the yes", lock_status == 0 && keyring_status == 2);
  {
    const char *lock_argv[] = { "true", NULL }, *keyring_argv[] = { "/nonexistent/vibeos-keyring-rekey", NULL };
    ns_lockstep_run (lock_argv, NULL, keyring_argv, NULL, NULL, done, NULL);
    g_main_loop_run (loop);
    check ("no keyring program: reported after the yes", lock_status == 0 && keyring_status == NS_LOCKSTEP_FAILED);
  }

  forget ();
  g_rmdir (dir);
  g_print (failures ? "%d FAILED\n" : "ALL PASSED\n", failures);
  return failures ? 1 : 0;
}
