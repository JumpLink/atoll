/* uinput-device: a virtual game controller or keyboard, for verify-controllers.sh (tests only, not installed).
 *
 *   uinput-device pad|keyboard
 *
 * Makes the device, prints its directory in /sys (/sys/devices/virtual/input/inputN), and keeps it until its standard
 * input closes. The controller presses and releases its A button (BTN_SOUTH) every 100 ms, for a reader to have
 * something to read; the keyboard sends nothing. Needs write access to /dev/uinput (root, as a rule). */
#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int
emit (int fd, int type, int code, int value)
{
  struct input_event ev;
  memset (&ev, 0, sizeof ev);
  ev.type = type;
  ev.code = code;
  ev.value = value;
  return write (fd, &ev, sizeof ev) == (ssize_t) sizeof ev ? 0 : -1;
}

int
main (int argc, char **argv)
{
  if (argc != 2 || (strcmp (argv[1], "pad") && strcmp (argv[1], "keyboard"))) {
    fprintf (stderr, "usage: uinput-device pad|keyboard\n");
    return 2;
  }
  int pad = !strcmp (argv[1], "pad");
  int fd = open ("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    perror ("/dev/uinput");
    return 77;
  }
  struct uinput_setup setup;
  memset (&setup, 0, sizeof setup);
  setup.id.bustype = BUS_VIRTUAL;
  setup.id.vendor = 0x1d6b;  /* the Linux Foundation's, as other virtual devices */
  ioctl (fd, UI_SET_EVBIT, EV_KEY);
  if (pad) {
    static const int buttons[] = { BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL, BTN_TR,
                                   BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR };
    static const int axes[] = { ABS_X, ABS_Y, ABS_RX, ABS_RY };
    for (unsigned i = 0; i < sizeof buttons / sizeof *buttons; i++)
      ioctl (fd, UI_SET_KEYBIT, buttons[i]);
    ioctl (fd, UI_SET_EVBIT, EV_ABS);
    for (unsigned i = 0; i < sizeof axes / sizeof *axes; i++) {
      struct uinput_abs_setup abs;
      memset (&abs, 0, sizeof abs);
      abs.code = axes[i];
      abs.absinfo.minimum = -32768;
      abs.absinfo.maximum = 32767;
      abs.absinfo.fuzz = 16;
      abs.absinfo.flat = 128;
      ioctl (fd, UI_SET_ABSBIT, axes[i]);
      ioctl (fd, UI_ABS_SETUP, &abs);
    }
    setup.id.product = 0x7701;
    snprintf (setup.name, sizeof setup.name, "VibeOS test game controller");
  } else {
    for (int key = KEY_ESC; key <= KEY_SPACE; key++)
      ioctl (fd, UI_SET_KEYBIT, key);
    setup.id.product = 0x7702;
    snprintf (setup.name, sizeof setup.name, "VibeOS test keyboard");
  }
  if (ioctl (fd, UI_DEV_SETUP, &setup) < 0 || ioctl (fd, UI_DEV_CREATE) < 0) {
    perror ("uinput");
    return 1;
  }
  char sysname[64] = "";
  if (ioctl (fd, UI_GET_SYSNAME (sizeof sysname), sysname) < 0) {
    perror ("UI_GET_SYSNAME");
    ioctl (fd, UI_DEV_DESTROY);
    return 1;
  }
  printf ("/sys/devices/virtual/input/%s\n", sysname);
  fflush (stdout);

  struct pollfd in = { .fd = 0, .events = POLLIN };
  for (;;) {
    int n = poll (&in, 1, 100);
    if (n < 0 && errno == EINTR)
      continue;
    if (n != 0) {
      char buf[64];
      if (n < 0 || read (0, buf, sizeof buf) <= 0)
        break;
      continue;
    }
    if (pad && (emit (fd, EV_KEY, BTN_SOUTH, 1) < 0 || emit (fd, EV_SYN, SYN_REPORT, 0) < 0
                || emit (fd, EV_KEY, BTN_SOUTH, 0) < 0 || emit (fd, EV_SYN, SYN_REPORT, 0) < 0)
        && errno != EAGAIN)
      break;
  }
  ioctl (fd, UI_DEV_DESTROY);
  close (fd);
  return 0;
}
