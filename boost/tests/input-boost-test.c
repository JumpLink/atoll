/* input-boost's tests: its functions against a fake sysfs in a temporary directory (no device, no root, nothing of
 * the machine's is read or written). One test per behaviour: the hold, the floors held while hardware is busy, the
 * GPU yielded to a game, the floors' rest (given, from the start, after a boost that died, --rest), the journal levels
 * of its lines, a pen counted as touch, the wait for the GPU's devfreq, and the daemon's loop and clean stop. */
#define main input_boost_main
#include "../input-boost.c"
#undef main

#include <sys/stat.h>
#include <sys/wait.h>

static char root[200];
static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { fprintf (stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void
put (const char *rel, const char *value)
{
  char path[512], dir[512];
  snprintf (path, sizeof path, "%s/%s", root, rel);
  snprintf (dir, sizeof dir, "%s", path);
  for (char *s = strchr (dir + strlen (root) + 1, '/'); s; s = strchr (s + 1, '/')) {
    *s = 0;
    mkdir (dir, 0755);
    *s = '/';
  }
  FILE *f = fopen (path, "w");
  fprintf (f, "%s\n", value);
  fclose (f);
}

static const char *
get (const char *rel)
{
  static char buf[64];
  char path[512];
  snprintf (path, sizeof path, "%s/%s", root, rel);
  return read_str (path, buf, sizeof buf) ? buf : "(none)";
}

static const char *
at (const char *rel)
{
  static char path[4][512];
  static int i;
  i = (i + 1) % 4;
  snprintf (path[i], sizeof path[i], "%s/%s", root, rel);
  return path[i];
}

/* A fresh state and a fake machine: a GPU (devfreq 5000000.gpu, 180-565 MHz, its floor at 267 MHz as the POCO's
 * udev rule sets it), two CPU policies at their lowest, a camera and a video encoder, both suspended */
static void
reset (void)
{
  char cmd[600];
  snprintf (cmd, sizeof cmd, "rm -rf '%s'/sys '%s'/run", root, root);
  if (system (cmd) != 0)
    abort ();
  put ("sys/class/devfreq/5000000.gpu/min_freq", "267000000");
  put ("sys/class/devfreq/5000000.gpu/available_frequencies", "180000000 267000000 355000000 430000000 565000000");
  put ("sys/cpu/policy0/scaling_min_freq", "300000");
  put ("sys/cpu/policy0/cpuinfo_min_freq", "300000");
  put ("sys/cpu/policy6/scaling_min_freq", "652800");
  put ("sys/cpu/policy6/cpuinfo_min_freq", "652800");
  put ("sys/camss/runtime_status", "suspended");
  put ("sys/venus/runtime_status", "suspended");
  static char dev[512], cpu[512];
  snprintf (dev, sizeof dev, "%s/sys/class/devfreq", root);
  snprintf (cpu, sizeof cpu, "%s/sys/cpu", root);
  devfreq_dir = dev;
  cpufreq_dir = cpu;
  n_floors = n_gpu_while = n_all_while = n_devices = 0;
  hold_ms = 1000;
  snprintf (gpu_yield, sizeof gpu_yield, "%s/run/vibeos/gpu-boost", root);
  const char *vars[] = { "INPUT_BOOST_GPU", "INPUT_BOOST_GPU_HZ", "INPUT_BOOST_GPU_REST", "INPUT_BOOST_CPU",
                         "INPUT_BOOST_CPU_REST", "INPUT_BOOST_HOLD_MS", "INPUT_BOOST_GPU_WHILE", "INPUT_BOOST_ALL_WHILE",
                         "INPUT_BOOST_GPU_YIELD" };
  for (size_t i = 0; i < sizeof vars / sizeof *vars; i++)
    unsetenv (vars[i]);
}

/* The POCO's floors, as its drop-in sets them */
static void
poco (void)
{
  setenv ("INPUT_BOOST_GPU_HZ", "565000000", 1);
  setenv ("INPUT_BOOST_GPU_REST", "267000000", 1);
  setenv ("INPUT_BOOST_CPU", "policy0=1324800 policy6=1209600", 1);
}

#define GPU "sys/class/devfreq/5000000.gpu/min_freq"
#define CPU0 "sys/cpu/policy0/scaling_min_freq"
#define CPU6 "sys/cpu/policy6/scaling_min_freq"

/* 1. The hold: 1 s after the last event by default, a contact keeps the boost up to STUCK_MS, the variable sets it */
static void
test_hold (void)
{
  reset ();
  CHECK (configure (0));
  CHECK (hold_ms == 1000);
  int64_t t = 50000;
  CHECK (!input_holds (t, 0, false, hold_ms));                  /* no event yet */
  CHECK (input_holds (t, t, false, hold_ms));
  CHECK (input_holds (t + 999, t, false, hold_ms));
  CHECK (!input_holds (t + 1000, t, false, hold_ms));
  CHECK (input_left (t + 400, t, false, hold_ms) == 600);
  CHECK (input_left (t + 1000, t, false, hold_ms) == -1);
  /* a finger resting on the glass: held, but a release lost for STUCK_MS ends it */
  CHECK (input_holds (t + 5000, t, true, hold_ms));
  CHECK (input_left (t + 5000, t, true, hold_ms) == STUCK_MS - 5000);
  CHECK (!input_holds (t + STUCK_MS, t, true, hold_ms));
  reset ();
  setenv ("INPUT_BOOST_HOLD_MS", "1200", 1);
  CHECK (configure (0));
  CHECK (hold_ms == 1200);
}

/* 2. Floors held while hardware is busy: the GPU's while the camera streams, all of them while it records */
static void
test_busy (void)
{
  reset ();
  poco ();
  setenv ("INPUT_BOOST_GPU_WHILE", at ("sys/camss/runtime_status"), 1);
  char all[1100];
  snprintf (all, sizeof all, "%s %s", at ("sys/camss/runtime_status"), at ("sys/venus/runtime_status"));
  setenv ("INPUT_BOOST_ALL_WHILE", all, 1);
  CHECK (configure (0));
  CHECK (n_gpu_while == 1 && n_all_while == 2);
  CHECK (busy_level () == LEVEL_REST);
  put ("sys/venus/runtime_status", "active");                   /* a video plays: no floor */
  CHECK (busy_level () == LEVEL_REST);
  put ("sys/venus/runtime_status", "suspended");
  put ("sys/camss/runtime_status", "active");                   /* the camera streams */
  CHECK (busy_level () == LEVEL_GPU);
  apply (LEVEL_GPU, false);
  CHECK (!strcmp (get (GPU), "565000000"));
  CHECK (!strcmp (get (CPU0), "300000") && !strcmp (get (CPU6), "652800"));
  put ("sys/venus/runtime_status", "active");                   /* and records */
  CHECK (busy_level () == LEVEL_ALL);
  apply (LEVEL_ALL, false);
  CHECK (!strcmp (get (GPU), "565000000") && !strcmp (get (CPU0), "1324800") && !strcmp (get (CPU6), "1209600"));
  put ("sys/camss/runtime_status", "suspended");
  put ("sys/venus/runtime_status", "suspended");
  CHECK (busy_level () == LEVEL_REST);
  apply (LEVEL_REST, false);
  CHECK (!strcmp (get (GPU), "267000000") && !strcmp (get (CPU0), "300000") && !strcmp (get (CPU6), "652800"));
  /* no files: never busy */
  reset ();
  poco ();
  CHECK (configure (0));
  CHECK (busy_level () == LEVEL_REST);
}

/* 3. The GPU yielded: while the yield file exists its floor is not written, the CPUs' are; ours again after */
static void
test_yield (void)
{
  reset ();
  poco ();
  setenv ("INPUT_BOOST_GPU_YIELD", at ("run/game-gpu"), 1);
  CHECK (configure (0));
  put ("run/game-gpu", "");
  put (GPU, "430000000");                                       /* the game's floor */
  apply (LEVEL_ALL, false);
  CHECK (!strcmp (get (GPU), "430000000"));
  CHECK (!strcmp (get (CPU0), "1324800"));
  apply (LEVEL_REST, false);
  CHECK (!strcmp (get (GPU), "430000000"));
  CHECK (!strcmp (get (CPU0), "300000"));
  unlink (at ("run/game-gpu"));
  apply (LEVEL_ALL, false);
  CHECK (!strcmp (get (GPU), "565000000"));
  apply (LEVEL_REST, false);
  CHECK (!strcmp (get (GPU), "267000000"));
  /* the default file */
  reset ();
  poco ();
  CHECK (configure (0));
  CHECK (!yielded ());
  put ("run/vibeos/gpu-boost", "");
  CHECK (yielded ());
}

/* 4. The rest: given; else the floor at the start; else, when that was the boost (a daemon that died boosted), the
 * lowest. --rest puts them there */
static void
test_rest (void)
{
  reset ();
  poco ();
  put (GPU, "565000000");                                       /* died boosted */
  put (CPU0, "1324800");
  CHECK (configure (0));
  CHECK (!strcmp (floors[0].rest, "267000000"));                /* given */
  CHECK (!strcmp (floors[1].rest, "300000"));                   /* the lowest: the start was the boost */
  CHECK (!strcmp (floors[2].rest, "652800"));                   /* the start */
  apply (LEVEL_REST, true);
  CHECK (!strcmp (get (GPU), "267000000") && !strcmp (get (CPU0), "300000") && !strcmp (get (CPU6), "652800"));
  /* without INPUT_BOOST_GPU_REST: the start, or the lowest */
  reset ();
  setenv ("INPUT_BOOST_GPU_HZ", "565000000", 1);
  CHECK (configure (0));
  CHECK (!strcmp (floors[0].rest, "267000000"));
  reset ();
  setenv ("INPUT_BOOST_GPU_HZ", "565000000", 1);
  put (GPU, "565000000");
  CHECK (configure (0));
  CHECK (!strcmp (floors[0].rest, "180000000"));
  /* a game held the GPU when we started (its yield file there): its floor is not our rest, the lowest is */
  reset ();
  setenv ("INPUT_BOOST_GPU_HZ", "565000000", 1);
  put ("run/vibeos/gpu-boost", "");
  put (GPU, "430000000");
  CHECK (configure (0));
  CHECK (!strcmp (floors[0].rest, "180000000"));
  /* the CPUs' rest given */
  reset ();
  poco ();
  setenv ("INPUT_BOOST_CPU_REST", "policy6=768000", 1);
  CHECK (configure (0));
  CHECK (!strcmp (floors[1].rest, "300000") && !strcmp (floors[2].rest, "768000"));
  /* --rest: the program itself, after a boost that died */
  reset ();
  poco ();
  put (GPU, "565000000");
  put (CPU0, "1324800");
  put (CPU6, "1209600");
  pid_t pid = fork ();
  if (pid == 0) {
    char *argv[] = { "input-boost", "--rest", NULL };
    if (!freopen ("/dev/null", "w", stdout))                    /* its lines: not the test's */
      _exit (2);
    _exit (input_boost_main (2, argv));
  }
  int status;
  waitpid (pid, &status, 0);
  CHECK (WIFEXITED (status) && WEXITSTATUS (status) == 0);
  CHECK (!strcmp (get (GPU), "267000000") && !strcmp (get (CPU0), "300000") && !strcmp (get (CPU6), "652800"));
  /* a second time, after a clean stop: nothing changes */
  pid = fork ();
  if (pid == 0) {
    char *argv[] = { "input-boost", "--rest", NULL };
    if (!freopen ("/dev/null", "w", stdout))
      _exit (2);
    _exit (input_boost_main (2, argv));
  }
  waitpid (pid, &status, 0);
  CHECK (WIFEXITED (status) && WEXITSTATUS (status) == 0);
  CHECK (!strcmp (get (GPU), "267000000") && !strcmp (get (CPU0), "300000") && !strcmp (get (CPU6), "652800"));
}

/* 5. Every line it prints goes to the journal at notice (<5>) or warning (<4>), not as info */
static void
test_levels (void)
{
  reset ();
  poco ();
  setenv ("INPUT_BOOST_CPU", "policy0=1324800 policy9=1000000", 1);    /* policy9 does not exist: a warning */
  char out[512], err[512];
  snprintf (out, sizeof out, "%s/out", root);
  snprintf (err, sizeof err, "%s/err", root);
  fflush (stdout);
  fflush (stderr);
  int o = dup (1), e = dup (2);
  int fo = open (out, O_WRONLY | O_CREAT | O_TRUNC, 0644), fe = open (err, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  dup2 (fo, 1);
  dup2 (fe, 2);
  configure (0);
  unlink (at (CPU0));                                           /* a write that fails: a warning */
  apply (LEVEL_ALL, false);
  fflush (stdout);
  fflush (stderr);
  dup2 (o, 1);
  dup2 (e, 2);
  close (fo);
  close (fe);
  int lines = 0;
  char line[512];
  FILE *f = fopen (out, "r");
  while (fgets (line, sizeof line, f)) {
    lines++;
    CHECK (!strncmp (line, "<5>", 3));
  }
  fclose (f);
  CHECK (lines >= 2);                                           /* the GPU's floor, policy0's */
  lines = 0;
  f = fopen (err, "r");
  while (fgets (line, sizeof line, f)) {
    lines++;
    CHECK (!strncmp (line, "<4>", 3));
  }
  fclose (f);
  CHECK (lines >= 2);                                           /* policy9, the failed write */
}

/* 6. A pen counts as touch, and its tip's contact (BTN_TOUCH) holds the boost; keys are keys; a mouse is nothing */
static void
test_pen (void)
{
  unsigned long abs[NBITS (ABS_MAX)], key[NBITS (KEY_MAX)];
#define SET(bits, n) ((bits)[(n) / LONG_BITS] |= 1UL << ((n) % LONG_BITS))
  memset (abs, 0, sizeof abs); memset (key, 0, sizeof key);
  SET (abs, ABS_X); SET (abs, ABS_Y); SET (abs, ABS_MT_POSITION_X); SET (abs, ABS_MT_POSITION_Y); SET (key, BTN_TOUCH);
  CHECK (classify (abs, key) == KIND_TOUCH);                    /* a touchscreen */
  memset (abs, 0, sizeof abs); memset (key, 0, sizeof key);
  SET (abs, ABS_X); SET (abs, ABS_Y); SET (abs, ABS_PRESSURE); SET (key, BTN_TOOL_PEN); SET (key, BTN_TOUCH);
  CHECK (classify (abs, key) == KIND_TOUCH);                    /* a pen */
  memset (abs, 0, sizeof abs); memset (key, 0, sizeof key);
  SET (key, KEY_POWER);
  CHECK (classify (abs, key) == KIND_KEYS);
  memset (abs, 0, sizeof abs); memset (key, 0, sizeof key);
  SET (key, KEY_VOLUMEDOWN);
  CHECK (classify (abs, key) == KIND_KEYS);
  memset (abs, 0, sizeof abs); memset (key, 0, sizeof key);
  SET (key, BTN_LEFT); SET (key, BTN_RIGHT);
  CHECK (classify (abs, key) == KIND_NONE);                     /* a mouse */
  memset (abs, 0, sizeof abs); memset (key, 0, sizeof key);
  SET (abs, ABS_X); SET (key, BTN_LEFT);
  CHECK (classify (abs, key) == KIND_NONE);                     /* positions but no pen */
  Device pen = { .fd = -1, .touch = true };
  struct input_event down = { .type = EV_KEY, .code = BTN_TOUCH, .value = 1 };
  struct input_event up = { .type = EV_KEY, .code = BTN_TOUCH, .value = 0 };
  struct input_event hover = { .type = EV_KEY, .code = BTN_TOOL_PEN, .value = 1 };
  take_event (&pen, &hover);
  CHECK (!pen.down);                                            /* hovering: events, no contact */
  take_event (&pen, &down);
  CHECK (pen.down);
  take_event (&pen, &up);
  CHECK (!pen.down);
  Device keys = { .fd = -1, .touch = false };
  take_event (&keys, &down);
  CHECK (!keys.down);
}

/* 7. The GPU's devfreq, waited for: found once its driver makes it; no GPU floor (the CPUs' still) when it never
 * comes; no floor at all: configure fails */
static void
test_wait (void)
{
  reset ();
  poco ();
  char cmd[600];
  snprintf (cmd, sizeof cmd, "rm -rf '%s'/sys/class/devfreq/5000000.gpu", root);
  if (system (cmd) != 0)
    abort ();
  pid_t pid = fork ();
  if (pid == 0) {
    usleep (700000);
    put ("sys/class/devfreq/5000000.gpu/available_frequencies", "180000000 267000000 565000000");
    put (GPU, "267000000");
    _exit (0);
  }
  int64_t t = now_ms ();
  CHECK (configure (3));
  int64_t waited = now_ms () - t;
  waitpid (pid, NULL, 0);
  CHECK (waited >= 600 && waited < 2500);
  CHECK (n_floors == 3 && floors[0].gpu);
  /* never comes */
  reset ();
  poco ();
  if (system (cmd) != 0)
    abort ();
  t = now_ms ();
  CHECK (configure (1));
  waited = now_ms () - t;
  CHECK (waited >= 900 && waited < 2500);
  CHECK (n_floors == 2 && !floors[0].gpu);
  /* INPUT_BOOST_GPU named but absent, and no CPU floors: nothing to hold */
  reset ();
  setenv ("INPUT_BOOST_GPU", at ("sys/class/devfreq/nothing.gpu"), 1);
  CHECK (!configure (0));
  /* INPUT_BOOST_GPU_HZ=0: no GPU floor, no wait */
  reset ();
  setenv ("INPUT_BOOST_GPU_HZ", "0", 1);
  setenv ("INPUT_BOOST_CPU", "policy0=1324800", 1);
  t = now_ms ();
  CHECK (configure (5));
  CHECK (now_ms () - t < 200);
  CHECK (n_floors == 1 && !floors[0].gpu);
}

/* 8. The daemon itself, with no input device: the start puts the floors at rest (here after a boost that died), the
 * camera holds the GPU's floor within a second, a clean stop (SIGTERM) leaves them at rest */
static void
test_daemon (void)
{
  reset ();
  poco ();
  setenv ("INPUT_BOOST_GPU_WHILE", at ("sys/camss/runtime_status"), 1);
  static char in[512];
  snprintf (in, sizeof in, "%s/input", root);
  mkdir (in, 0755);
  put (CPU0, "1324800");
  pid_t pid = fork ();
  if (pid == 0) {
    char *argv[] = { "input-boost", NULL };
    input_dir = in;
    if (!freopen ("/dev/null", "w", stdout))
      _exit (2);
    _exit (input_boost_main (1, argv));
  }
  usleep (400000);
  CHECK (!strcmp (get (CPU0), "300000"));
  CHECK (!strcmp (get (GPU), "267000000"));
  put ("sys/camss/runtime_status", "active");
  usleep (1600000);
  CHECK (!strcmp (get (GPU), "565000000"));
  CHECK (!strcmp (get (CPU0), "300000") && !strcmp (get (CPU6), "652800"));
  put ("sys/camss/runtime_status", "suspended");
  usleep (1600000);
  CHECK (!strcmp (get (GPU), "267000000"));
  put ("sys/camss/runtime_status", "active");
  usleep (1600000);
  CHECK (!strcmp (get (GPU), "565000000"));
  kill (pid, SIGTERM);
  int status;
  waitpid (pid, &status, 0);
  CHECK (WIFEXITED (status) && WEXITSTATUS (status) == 0);
  CHECK (!strcmp (get (GPU), "267000000") && !strcmp (get (CPU0), "300000"));
}

int
main (void)
{
  snprintf (root, sizeof root, "%s/input-boost-test.XXXXXX", getenv ("TMPDIR") ?: "/tmp");
  if (!mkdtemp (root)) {
    perror ("mkdtemp");
    return 1;
  }
  setvbuf (stdout, NULL, _IOLBF, 0);
  test_hold ();
  test_busy ();
  test_yield ();
  test_rest ();
  test_levels ();
  test_pen ();
  test_wait ();
  test_daemon ();
  char cmd[300];
  snprintf (cmd, sizeof cmd, "rm -rf '%s'", root);
  if (system (cmd) != 0)
    fprintf (stderr, "could not remove %s\n", root);
  fprintf (stderr, "%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
