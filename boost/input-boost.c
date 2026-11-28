/* input-boost: what Android's input boost does, for the phone's GPU and CPUs. While a finger or a pen is on the
 * screen, and for a moment after it lifts, their clocks have a floor; the rest of the time their governors are free to
 * go down. Panfrost's simple_ondemand rests the S10e's Mali-G76 at 156 MHz and looks at its load every 50 ms, so the
 * first frames of every gesture rendered at a quarter of the clock they needed: the launcher's first blur frame took
 * 29.8 ms of GPU at 156 MHz and 5.7 ms at 572 MHz, and with a 572 MHz floor every frame of the back and home flights
 * made 60 fps (2026-11-04). The hold covers what runs on after the finger: a fling's scroll, a flight home, the drawer
 * settling. Keys (power, volume) boost too, for what they animate. As the POCO's touchboost.py did, the floors can
 * also stay up while some hardware is busy: the GPU while a camera streams (it debayers every frame: the POCO's 20 MP
 * front camera made 23 fps instead of 28 at the GPU's rest, 2026-10-14), every floor while a video records (the
 * soft ISP and the conversion for the encoder are 2.5 cores of work at 1080p60).
 *
 * The input devices are read, never grabbed: the compositor gets every event as before. Sysfs is written only when
 * what the floors hold changes. A device package sets the environment, in a drop-in of input-boost.service:
 *   INPUT_BOOST_GPU        the GPU's devfreq directory (default: the first /sys/class/devfreq/<*.gpu>)
 *   INPUT_BOOST_GPU_HZ     its floor while boosted (default 572000000; 0: no GPU floor)
 *   INPUT_BOOST_GPU_REST   its floor otherwise (default: its floor at the start, or its lowest frequency if that
 *                          was the boost itself, a boost that died boosted, or a game's, the yield file there)
 *   INPUT_BOOST_CPU        CPU floors while boosted, as "policy0=1324800 policy6=1209600" (kHz; default none)
 *   INPUT_BOOST_CPU_REST   their floors otherwise, the same way (default: as for the GPU, the lowest being
 *                          cpuinfo_min_freq)
 *   INPUT_BOOST_HOLD_MS    how long the boost outlasts the last event (default 1000)
 *   INPUT_BOOST_GPU_WHILE  runtime_status files: the GPU's floor stays up while any of them reads "active" (a camera)
 *   INPUT_BOOST_ALL_WHILE  runtime_status files: every floor stays up while all of them read "active" (a camera and
 *                          the video encoder: a recording)
 *   INPUT_BOOST_GPU_YIELD  a file: while it exists, the GPU's floor is someone else's (a game's) and is not written
 *                          (default /run/vibeos/gpu-boost)
 *   INPUT_BOOST_WAIT_S     how long the start waits for the GPU's devfreq, whose driver may load after us (default 30)
 * "input-boost --rest" puts the floors at rest and ends: the unit's ExecStopPost=, for a daemon that crashed or was
 * killed while boosted (a clean stop has put them there already, and a second time changes nothing). */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define MAX_DEVICES 16
#define MAX_FLOORS 8
#define MAX_WATCHED 8
#define STUCK_MS 10000          /* a contact with no event for this long is a lost release, not a finger */
#define BUSY_POLL_MS 1000       /* how often the WHILE files are read, when there are any */
#define LONG_BITS (8 * sizeof (unsigned long))
#define NBITS(n) ((n) / LONG_BITS + 1)
#define TEST_BIT(bits, n) (((bits)[(n) / LONG_BITS] >> ((n) % LONG_BITS)) & 1)
/* journald's levels (SyslogLevelPrefix): an unprefixed line is info, which a journal kept at notice drops */
#define NOTICE "<5>"
#define WARNING "<4>"

typedef struct {
  char path[256];               /* a min_freq file */
  char boost[24];               /* what it holds while boosted */
  char rest[24];                /* and otherwise */
  char written[24];             /* what we wrote last ("": nothing, or someone else may have since) */
  bool gpu;
} Floor;

typedef struct {
  int fd;
  char node[300];               /* /dev/input/eventN */
  bool touch;                   /* a touchscreen or a pen: boosted for as long as it reports contact */
  bool down;
} Device;

/* What the floors hold */
typedef enum { LEVEL_REST, LEVEL_GPU, LEVEL_ALL } Level;

typedef enum { KIND_NONE, KIND_KEYS, KIND_TOUCH } Kind;

static Floor floors[MAX_FLOORS];
static int n_floors;
static Device devices[MAX_DEVICES];
static int n_devices;
static char gpu_while[MAX_WATCHED][256];
static int n_gpu_while;
static char all_while[MAX_WATCHED][256];
static int n_all_while;
static char gpu_yield[256] = "/run/vibeos/gpu-boost";
static int hold_ms = 1000;
static int wait_s = 30;
/* the system's directories (the tests point them elsewhere) */
static const char *devfreq_dir = "/sys/class/devfreq";
static const char *cpufreq_dir = "/sys/devices/system/cpu/cpufreq";
static const char *input_dir = "/dev/input";
static volatile sig_atomic_t quit;

static int64_t
now_ms (void)
{
  struct timespec t;
  clock_gettime (CLOCK_MONOTONIC, &t);
  return (int64_t) t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static bool
read_str (const char *path, char *buf, size_t size)
{
  FILE *f = fopen (path, "r");
  if (!f)
    return false;
  bool ok = fgets (buf, size, f) != NULL;
  fclose (f);
  if (ok)
    buf[strcspn (buf, "\n")] = 0;
  return ok;
}

static bool
write_str (const char *path, const char *value)
{
  int fd = open (path, O_WRONLY | O_TRUNC | O_CLOEXEC);     /* as a shell's > does: sysfs ignores it */
  bool ok = fd >= 0 && write (fd, value, strlen (value)) >= 0;
  if (!ok)
    fprintf (stderr, WARNING "input-boost: %s: %s\n", path, strerror (errno));
  if (fd >= 0)
    close (fd);
  return ok;
}

/* A floor rests at REST if given, else at what it was when we started, unless that is the boost itself (a boost that
 * died boosted) or someone else's (OWNED: a game's, on the GPU): then at the lowest the hardware allows */
static void
add_floor (const char *path, const char *boost, const char *rest, const char *lowest, bool gpu, bool owned)
{
  if (n_floors == MAX_FLOORS)
    return;
  Floor *f = &floors[n_floors];
  char now[24];
  if (!read_str (path, now, sizeof now)) {
    fprintf (stderr, WARNING "input-boost: %s: %s\n", path, strerror (errno));
    return;
  }
  *f = (Floor) { .gpu = gpu };
  snprintf (f->path, sizeof f->path, "%s", path);
  snprintf (f->boost, sizeof f->boost, "%s", boost);
  snprintf (f->rest, sizeof f->rest, "%s", rest && *rest ? rest : strcmp (now, boost) && !owned ? now : lowest);
  snprintf (f->written, sizeof f->written, "%s", now);
  n_floors++;
  printf (NOTICE "input-boost: %s %s while boosted, %s at rest\n", f->path, f->boost, f->rest);
}

/* The GPU's devfreq directory: INPUT_BOOST_GPU, or the first <*.gpu> */
static bool
find_gpu (char *dir, size_t size)
{
  const char *env = getenv ("INPUT_BOOST_GPU");
  char path[512];
  *dir = 0;
  if (env && *env) {
    snprintf (dir, size, "%s", env);
  } else {
    DIR *d = opendir (devfreq_dir);
    struct dirent *e;
    while (d && (e = readdir (d))) {
      size_t n = strlen (e->d_name);
      if (n > 4 && !strcmp (e->d_name + n - 4, ".gpu")) {
        snprintf (dir, size, "%s/%s", devfreq_dir, e->d_name);
        break;
      }
    }
    if (d)
      closedir (d);
  }
  snprintf (path, sizeof path, "%s/min_freq", dir);
  return *dir && access (path, F_OK) == 0;
}

/* The GPU's driver may be a module that loads after we start: its devfreq is waited for, WAIT seconds at most */
static bool
wait_gpu (char *dir, size_t size, int wait)
{
  for (int i = 0;; i++) {
    if (find_gpu (dir, size))
      return true;
    if (i >= wait * 4 || quit)
      return false;
    if (i == 0)
      printf (NOTICE "input-boost: waiting %d s for the GPU's devfreq\n", wait);
    usleep (250000);
  }
}

/* While the yield file exists, the GPU's floor is a game's */
static bool
yielded (void)
{
  return *gpu_yield && access (gpu_yield, F_OK) == 0;
}

static void
add_gpu (int wait)
{
  const char *hz = getenv ("INPUT_BOOST_GPU_HZ") ?: "572000000";
  char dir[256];
  if (!strcmp (hz, "0")) {
    printf (NOTICE "input-boost: no GPU floor (INPUT_BOOST_GPU_HZ=0)\n");
    return;
  }
  if (!wait_gpu (dir, sizeof dir, wait)) {
    fprintf (stderr, WARNING "input-boost: no GPU devfreq%s%s: no GPU floor\n", *dir ? " at " : "", dir);
    return;
  }
  /* the lowest of its frequencies, listed lowest first */
  char path[512], freqs[512], lowest[24] = "0";
  snprintf (path, sizeof path, "%s/available_frequencies", dir);
  if (read_str (path, freqs, sizeof freqs))
    sscanf (freqs, "%23s", lowest);
  snprintf (path, sizeof path, "%s/min_freq", dir);
  add_floor (path, hz, getenv ("INPUT_BOOST_GPU_REST"), lowest, true, yielded ());
}

/* POLICY's value in a "policy0=1324800 policy6=1209600" list, or NULL */
static const char *
policy_value (const char *list, const char *policy, char *value, size_t size)
{
  char p[32], v[24];
  int n;
  while (list && sscanf (list, " %31[^= ]=%23s%n", p, v, &n) == 2) {
    if (!strcmp (p, policy)) {
      snprintf (value, size, "%s", v);
      return value;
    }
    list += n;
  }
  return NULL;
}

static void
add_cpus (void)
{
  const char *env = getenv ("INPUT_BOOST_CPU"), *rests = getenv ("INPUT_BOOST_CPU_REST");
  char policy[32], khz[24], path[512], lowest[24], rest[24];
  int n;
  while (env && sscanf (env, " %31[^= ]=%23s%n", policy, khz, &n) == 2) {
    snprintf (path, sizeof path, "%s/%s/cpuinfo_min_freq", cpufreq_dir, policy);
    if (!read_str (path, lowest, sizeof lowest))
      snprintf (lowest, sizeof lowest, "0");
    snprintf (path, sizeof path, "%s/%s/scaling_min_freq", cpufreq_dir, policy);
    add_floor (path, khz, policy_value (rests, policy, rest, sizeof rest), lowest, false, false);
    env += n;
  }
}

/* A space-separated list of files */
static int
add_files (char list[][256], const char *env)
{
  int n = 0, len;
  char path[256];
  while (env && n < MAX_WATCHED && sscanf (env, " %255s%n", path, &len) == 1) {
    snprintf (list[n++], 256, "%s", path);
    env += len;
  }
  return n;
}

static bool
is_active (const char *path)
{
  char s[32];
  return read_str (path, s, sizeof s) && !strcmp (s, "active");
}

/* The hardware that holds floors up: any of the GPU's files active, or all of ALL's */
static Level
busy_level (void)
{
  bool all = n_all_while > 0;
  for (int i = 0; i < n_all_while && all; i++)
    all = is_active (all_while[i]);
  if (all)
    return LEVEL_ALL;
  for (int i = 0; i < n_gpu_while; i++)
    if (is_active (gpu_while[i]))
      return LEVEL_GPU;
  return LEVEL_REST;
}

/* Each floor at what LEVEL wants, written when that is not what we wrote last (FORCE: written anyway) */
static void
apply (Level level, bool force)
{
  bool yield = yielded ();
  for (int i = 0; i < n_floors; i++) {
    Floor *f = &floors[i];
    if (f->gpu && yield) {
      *f->written = 0;          /* the game sets it: ours is written again once it is done */
      continue;
    }
    const char *want = level == LEVEL_ALL || (level == LEVEL_GPU && f->gpu) ? f->boost : f->rest;
    if (!force && !strcmp (f->written, want))
      continue;
    if (write_str (f->path, want))
      snprintf (f->written, sizeof f->written, "%s", want);
  }
}

/* Whether input holds the boost at NOW: an event less than HOLD ms ago, or a contact (a finger or the pen's tip on
 * the glass) whose last event is less than STUCK_MS old. LAST 0: no event yet */
static bool
input_holds (int64_t now, int64_t last, bool down, int hold)
{
  if (!last)
    return false;
  if (down && now - last < STUCK_MS)
    return true;
  return now - last < hold;
}

/* How long until input_holds changes by itself, in ms; -1: not while nothing happens */
static int64_t
input_left (int64_t now, int64_t last, bool down, int hold)
{
  if (!input_holds (now, last, down, hold))
    return -1;
  return (down && now - last < STUCK_MS ? last + STUCK_MS : last + hold) - now;
}

/* A touchscreen (multitouch positions), a pen (a tool with positions: the Pad 5's NVTCapacitivePen), or the keys
 * (power, volume) */
static Kind
classify (const unsigned long *abs, const unsigned long *key)
{
  if (TEST_BIT (abs, ABS_MT_POSITION_X))
    return KIND_TOUCH;
  if (TEST_BIT (abs, ABS_X) && TEST_BIT (key, BTN_TOOL_PEN))
    return KIND_TOUCH;
  if (TEST_BIT (key, KEY_POWER) || TEST_BIT (key, KEY_VOLUMEUP) || TEST_BIT (key, KEY_VOLUMEDOWN))
    return KIND_KEYS;
  return KIND_NONE;
}

static bool
contact (int fd)
{
  unsigned long key[NBITS (KEY_MAX)] = { 0 };
  if (ioctl (fd, EVIOCGKEY (sizeof key), key) < 0)
    return false;
  return TEST_BIT (key, BTN_TOUCH);
}

/* One event: a finger's or the pen tip's contact begins or ends (BTN_TOUCH, a pen's too), or the kernel dropped
 * events and the contact is read again */
static void
take_event (Device *dev, const struct input_event *ev)
{
  if (!dev->touch)
    return;
  if (ev->type == EV_KEY && ev->code == BTN_TOUCH)
    dev->down = ev->value != 0;
  else if (ev->type == EV_SYN && ev->code == SYN_DROPPED)
    dev->down = contact (dev->fd);
}

/* Opens every device not open yet: the panel, the pen and the keys at start, any that appears later (the panel again
 * after its driver is reloaded) */
static void
scan (void)
{
  DIR *d = opendir (input_dir);
  struct dirent *e;
  while (d && (e = readdir (d)) && n_devices < MAX_DEVICES) {
    if (strncmp (e->d_name, "event", 5))
      continue;
    char node[300];
    snprintf (node, sizeof node, "%s/%s", input_dir, e->d_name);
    bool known = false;
    for (int i = 0; i < n_devices && !known; i++)
      known = !strcmp (devices[i].node, node);
    if (known)
      continue;
    int fd = open (node, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
      continue;
    unsigned long abs[NBITS (ABS_MAX)] = { 0 }, key[NBITS (KEY_MAX)] = { 0 };
    ioctl (fd, EVIOCGBIT (EV_ABS, sizeof abs), abs);
    ioctl (fd, EVIOCGBIT (EV_KEY, sizeof key), key);
    Kind kind = classify (abs, key);
    if (kind == KIND_NONE) {
      close (fd);
      continue;
    }
    Device *dev = &devices[n_devices++];
    char name[128] = "";
    ioctl (fd, EVIOCGNAME (sizeof name), name);
    *dev = (Device) { .fd = fd, .touch = kind == KIND_TOUCH, .down = kind == KIND_TOUCH && contact (fd) };
    snprintf (dev->node, sizeof dev->node, "%s", node);
    printf (NOTICE "input-boost: %s (%s), %s\n", node, name, dev->touch ? "touch" : "keys");
  }
  if (d)
    closedir (d);
  fflush (stdout);
}

/* Reads what the device has; false once it is gone */
static bool
drain (Device *dev)
{
  struct input_event ev[64];
  for (;;) {
    ssize_t n = read (dev->fd, ev, sizeof ev);
    if (n <= 0)
      return n == 0 || errno == EAGAIN || errno == EINTR;
    for (size_t i = 0; i < n / sizeof *ev; i++)
      take_event (dev, &ev[i]);
  }
}

static void
on_signal (int sig)
{
  (void) sig;
  quit = 1;
}

/* The floors and the rest of the environment. WAIT: how long to wait for the GPU's devfreq */
static bool
configure (int wait)
{
  const char *env;
  if ((env = getenv ("INPUT_BOOST_HOLD_MS")))
    hold_ms = atoi (env);
  if ((env = getenv ("INPUT_BOOST_GPU_YIELD")))
    snprintf (gpu_yield, sizeof gpu_yield, "%s", env);
  n_gpu_while = add_files (gpu_while, getenv ("INPUT_BOOST_GPU_WHILE"));
  n_all_while = add_files (all_while, getenv ("INPUT_BOOST_ALL_WHILE"));
  add_gpu (wait);
  add_cpus ();
  return n_floors > 0;
}

int
main (int argc, char **argv)
{
  bool rest_only = argc > 1 && !strcmp (argv[1], "--rest");
  const char *env = getenv ("INPUT_BOOST_WAIT_S");
  setvbuf (stdout, NULL, _IOLBF, 0);
  if (env)
    wait_s = atoi (env);
  struct sigaction sa = { .sa_handler = on_signal };      /* no SA_RESTART: poll returns to look at quit */
  sigaction (SIGTERM, &sa, NULL);
  sigaction (SIGINT, &sa, NULL);
  if (!configure (rest_only ? 0 : wait_s)) {
    fprintf (stderr, WARNING "input-boost: no floor to hold\n");
    return rest_only ? 0 : 1;
  }
  if (rest_only) {
    apply (LEVEL_REST, true);
    printf (NOTICE "input-boost: the floors at rest\n");
    return 0;
  }
  int watch = inotify_init1 (IN_NONBLOCK | IN_CLOEXEC);
  inotify_add_watch (watch, input_dir, IN_CREATE | IN_ATTRIB);
  scan ();
  printf (NOTICE "input-boost: hold %d ms%s%s\n", hold_ms, n_gpu_while || n_all_while ? ", and while busy" : "",
          *gpu_yield ? ", the GPU yielded while its yield file exists" : "");

  int64_t last = 0;
  Level applied = busy_level ();
  apply (applied, true);
  while (!quit) {
    bool down = false;
    for (int i = 0; i < n_devices; i++)
      down |= devices[i].down;
    int64_t left = input_left (now_ms (), last, down, hold_ms);
    if ((n_gpu_while || n_all_while) && (left < 0 || left > BUSY_POLL_MS))
      left = BUSY_POLL_MS;
    struct pollfd p[MAX_DEVICES + 1] = { { .fd = watch, .events = POLLIN } };
    for (int i = 0; i < n_devices; i++)
      p[i + 1] = (struct pollfd) { .fd = devices[i].fd, .events = POLLIN };
    if (poll (p, n_devices + 1, left < 0 ? -1 : (int) left) < 0 && errno != EINTR)
      break;

    for (int i = n_devices - 1; i >= 0; i--) {
      if (!p[i + 1].revents)
        continue;
      last = now_ms ();
      if (!drain (&devices[i]) || (p[i + 1].revents & (POLLERR | POLLHUP))) {
        close (devices[i].fd);
        devices[i] = devices[--n_devices];
      }
    }
    if (p[0].revents) {
      char buf[4096];
      while (read (watch, buf, sizeof buf) > 0)
        ;
      scan ();
    }
    down = false;
    for (int i = 0; i < n_devices; i++)
      down |= devices[i].down;
    Level level = input_holds (now_ms (), last, down, hold_ms) ? LEVEL_ALL : busy_level ();
    if (level != applied) {
      applied = level;
      apply (level, false);
    }
  }
  apply (LEVEL_REST, false);
  return 0;
}
