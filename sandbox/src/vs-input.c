/* Game controllers in the sandbox (vs-input.h) */
#define _GNU_SOURCE
#include "vs-input.h"

#include <errno.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <libudev.h>
#include <linux/nsfs.h>
#include <linux/openat2.h>
#include <sched.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <unistd.h>

/* the input subsystem's character devices (evdev, joydev) */
#define INPUT_MAJOR 13

gboolean
vs_input_is_controller (const char *devnode, const char *id_input_joystick)
{
  if (g_strcmp0 (id_input_joystick, "1") || !devnode || !g_str_has_prefix (devnode, "/dev/input/"))
    return FALSE;
  const char *name = devnode + strlen ("/dev/input/");
  const char *number = g_str_has_prefix (name, "event") ? name + strlen ("event")
                       : g_str_has_prefix (name, "js")  ? name + strlen ("js")
                                                         : NULL;
  if (!number || !*number)
    return FALSE;
  for (const char *p = number; *p; p++)
    if (!g_ascii_isdigit (*p))
      return FALSE;
  return TRUE;
}

/* ---- the controllers plugged in ---- */

typedef struct {
  dev_t  rdev;
  char  *syspath;   /* the device's in /sys: input device numbers are never given again, so it names this one */
} Node;

static void
node_free (Node *n)
{
  g_free (n->syspath);
  g_free (n);
}

/* devnode → Node: the controllers there are now, as udev has them */
static GHashTable *
controllers_now (struct udev *udev)
{
  GHashTable *now = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) node_free);
  struct udev_enumerate *e = udev_enumerate_new (udev);
  if (!e)
    return now;
  udev_enumerate_add_match_subsystem (e, "input");
  udev_enumerate_add_match_property (e, "ID_INPUT_JOYSTICK", "1");
  if (udev_enumerate_scan_devices (e) == 0) {
    struct udev_list_entry *entry;
    udev_list_entry_foreach (entry, udev_enumerate_get_list_entry (e)) {
      struct udev_device *d = udev_device_new_from_syspath (udev, udev_list_entry_get_name (entry));
      if (!d)
        continue;
      const char *devnode = udev_device_get_devnode (d);
      dev_t rdev = udev_device_get_devnum (d);
      struct stat st;
      /* and the node on the host is that device's */
      if (vs_input_is_controller (devnode, udev_device_get_property_value (d, "ID_INPUT_JOYSTICK"))
          && major (rdev) == INPUT_MAJOR && lstat (devnode, &st) == 0 && S_ISCHR (st.st_mode) && st.st_rdev == rdev) {
        Node *n = g_new0 (Node, 1);
        n->rdev = rdev;
        n->syspath = g_strdup (udev_device_get_syspath (d));
        g_hash_table_replace (now, g_strdup (devnode), n);
      }
      udev_device_unref (d);
    }
  }
  udev_enumerate_unref (e);
  return now;
}

struct _VsControllers {
  struct udev         *udev;
  struct udev_monitor *monitor;    /* NULL: none plugged in or out after the start */
  GHashTable          *nodes;      /* devnode → Node: the ones the sandbox has */
  GPtrArray           *at_start;   /* the nodes for bubblewrap */
  int                  user_ns;    /* the sandbox's (the one that owns its mount namespace), -1 */
  int                  mount_ns;
  int                  block_fd;   /* until bubblewrap has read it */
  guint                ready_watch;
  guint                udev_watch;
};

VsControllers *
vs_controllers_new (void)
{
  struct udev *udev = udev_new ();
  if (!udev)
    return NULL;
  VsControllers *c = g_new0 (VsControllers, 1);
  c->udev = udev;
  c->user_ns = c->mount_ns = c->block_fd = -1;
  /* following first, so that one plugged in or out while they are found is not missed */
  c->monitor = udev_monitor_new_from_netlink (udev, "udev");
  if (c->monitor && (udev_monitor_filter_add_match_subsystem_devtype (c->monitor, "input", NULL) < 0
                     || udev_monitor_enable_receiving (c->monitor) < 0))
    g_clear_pointer (&c->monitor, udev_monitor_unref);
  c->nodes = controllers_now (udev);
  c->at_start = g_ptr_array_new_with_free_func (g_free);
  GHashTableIter it;
  gpointer key;
  g_hash_table_iter_init (&it, c->nodes);
  while (g_hash_table_iter_next (&it, &key, NULL))
    g_ptr_array_add (c->at_start, g_strdup (key));
  g_ptr_array_add (c->at_start, NULL);
  return c;
}

const char *const *
vs_controllers_nodes (VsControllers *c)
{
  return (const char *const *) c->at_start->pdata;
}

/* ---- the sandbox's /dev, from outside ----
 *
 * Each step runs in a child process of its own: one that enters a namespace must have a single thread, and this one
 * has GLib's. The children only make system calls (no allocation, no locks), and say how it went by their exit
 * status. */

static gboolean
write_file (const char *path, const char *text)
{
  int fd = open (path, O_WRONLY | O_CLOEXEC);
  if (fd < 0)
    return FALSE;
  gboolean ok = write (fd, text, strlen (text)) == (ssize_t) strlen (text);
  close (fd);
  return ok;
}

static int
wait_child (pid_t pid)
{
  int status;
  while (waitpid (pid, &status, 0) < 0)
    if (errno != EINTR)
      return -1;
  return WIFEXITED (status) ? WEXITSTATUS (status) : -1;
}

/* a mount of the host's node `devnode`, not attached anywhere: what is moved into the sandbox. It is made in a user
 * and mount namespace of its own (copying a mount needs CAP_SYS_ADMIN where the mount is), and handed back over a
 * socket. -1 when it cannot, or the node is not `rdev` any more. */
static int
clone_node (const char *devnode, dev_t rdev)
{
  char uid_map[32], gid_map[32];
  g_snprintf (uid_map, sizeof uid_map, "%u %u 1", (guint) getuid (), (guint) getuid ());
  g_snprintf (gid_map, sizeof gid_map, "%u %u 1", (guint) getgid (), (guint) getgid ());
  int sv[2];
  if (socketpair (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) < 0)
    return -1;
  pid_t pid = fork ();
  if (pid < 0) {
    close (sv[0]);
    close (sv[1]);
    return -1;
  }
  if (pid == 0) {
    int tree = -1;
    if (unshare (CLONE_NEWUSER | CLONE_NEWNS) == 0 && write_file ("/proc/self/setgroups", "deny")
        && write_file ("/proc/self/uid_map", uid_map) && write_file ("/proc/self/gid_map", gid_map))
      tree = open_tree (AT_FDCWD, devnode, OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC | AT_SYMLINK_NOFOLLOW);
    if (tree < 0)
      _exit (1);
    char byte = 'x';
    char control[CMSG_SPACE (sizeof (int))];
    memset (control, 0, sizeof control);
    struct iovec iov = { &byte, 1 };
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = control, .msg_controllen = sizeof control };
    struct cmsghdr *h = CMSG_FIRSTHDR (&msg);
    h->cmsg_level = SOL_SOCKET;
    h->cmsg_type = SCM_RIGHTS;
    h->cmsg_len = CMSG_LEN (sizeof (int));
    memcpy (CMSG_DATA (h), &tree, sizeof (int));
    _exit (sendmsg (sv[1], &msg, MSG_NOSIGNAL) == 1 ? 0 : 1);
  }
  close (sv[1]);
  int tree = -1;
  char byte;
  char control[CMSG_SPACE (sizeof (int))];
  struct iovec iov = { &byte, 1 };
  struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = control, .msg_controllen = sizeof control };
  ssize_t n;
  while ((n = recvmsg (sv[0], &msg, MSG_CMSG_CLOEXEC)) < 0 && errno == EINTR)
    ;
  struct cmsghdr *h = n == 1 ? CMSG_FIRSTHDR (&msg) : NULL;
  if (h && h->cmsg_level == SOL_SOCKET && h->cmsg_type == SCM_RIGHTS && h->cmsg_len == CMSG_LEN (sizeof (int)))
    memcpy (&tree, CMSG_DATA (h), sizeof (int));
  close (sv[0]);
  wait_child (pid);
  struct stat st;
  if (tree >= 0 && (fstat (tree, &st) < 0 || !S_ISCHR (st.st_mode) || st.st_rdev != rdev)) {
    close (tree);
    tree = -1;
  }
  return tree;
}

static int
open_dir (int dirfd, const char *path)
{
  struct open_how how = { .flags = O_PATH | O_DIRECTORY | O_CLOEXEC, .resolve = RESOLVE_NO_SYMLINKS };
  return (int) syscall (SYS_openat2, dirfd, path, &how, sizeof how);
}

/* takes away whatever is at `name` in `dir`: a node's mount (a device node there is only ever a mount: nothing in
 * the sandbox can make one), then the file. TRUE when nothing is left. */
static gboolean
take_out (int dir, const char *name)
{
  struct stat st;
  for (int i = 0; i < 4; i++) {
    if (fstatat (dir, name, &st, AT_SYMLINK_NOFOLLOW) < 0)
      return errno == ENOENT;
    if (!S_ISCHR (st.st_mode))
      break;
    if (fchdir (dir) < 0 || umount2 (name, MNT_DETACH | UMOUNT_NOFOLLOW) < 0)
      return FALSE;
  }
  return unlinkat (dir, name, 0) == 0 || errno == ENOENT;
}

enum { STEP_OK = 0, STEP_NO_SANDBOX = 2, STEP_NO_DIRS, STEP_STALE, STEP_TARGET, STEP_MOUNT, STEP_LINK };

/* in the sandbox: `tree` (or, -1, nothing) as the controller node `name` */
static int
sandbox_step (VsControllers *c, const char *name, int tree)
{
  char link[64];
  g_snprintf (link, sizeof link, "../%s/%s", VS_INPUT_HOTPLUG_DIR + strlen ("/dev/"), name);
  pid_t pid = fork ();
  if (pid < 0)
    return -1;
  if (pid == 0) {
    if (setns (c->user_ns, CLONE_NEWUSER) < 0 || setns (c->mount_ns, CLONE_NEWNS) < 0)
      _exit (STEP_NO_SANDBOX);
    int dev = open_dir (AT_FDCWD, "/dev");
    int input = dev < 0 ? -1 : open_dir (dev, "input");
    int hotplug = dev < 0 ? -1 : open_dir (dev, VS_INPUT_HOTPLUG_DIR + strlen ("/dev/"));
    if (input < 0 || hotplug < 0)
      _exit (STEP_NO_DIRS);
    /* the one before (or whatever the app left at its name) */
    if (!take_out (input, name) || !take_out (hotplug, name))
      _exit (STEP_STALE);
    if (tree < 0)
      _exit (STEP_OK);
    int target = openat (hotplug, name, O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (target < 0)
      _exit (STEP_TARGET);
    close (target);
    if (move_mount (tree, "", hotplug, name, MOVE_MOUNT_F_EMPTY_PATH) < 0)
      _exit (STEP_MOUNT);
    /* its name in /dev/input last: by then it is a device */
    if (symlinkat (link, input, name) < 0)
      _exit (STEP_LINK);
    _exit (STEP_OK);
  }
  return wait_child (pid);
}

static gboolean
put_in (VsControllers *c, const char *devnode, const Node *n)
{
  int tree = clone_node (devnode, n->rdev);
  /* and it was this controller's node when it was copied: its device is still there */
  if (tree >= 0 && access (n->syspath, F_OK) < 0)
    g_clear_fd (&tree, NULL);
  if (tree < 0) {
    g_printerr ("vibeos-sandbox: the game controller %s could not be copied\n", devnode);
    return FALSE;
  }
  int status = sandbox_step (c, strrchr (devnode, '/') + 1, tree);
  close (tree);
  if (status != STEP_OK)
    g_printerr ("vibeos-sandbox: the game controller %s did not go in (%d)\n", devnode, status);
  return status == STEP_OK;
}

static gboolean
take_away (VsControllers *c, const char *devnode)
{
  int status = sandbox_step (c, strrchr (devnode, '/') + 1, -1);
  if (status != STEP_OK)
    g_printerr ("vibeos-sandbox: the game controller %s did not go (%d)\n", devnode, status);
  return status == STEP_OK;
}

/* the sandbox's controllers made the same as the host's */
static void
sync_nodes (VsControllers *c)
{
  g_autoptr (GHashTable) now = controllers_now (c->udev);
  GHashTableIter it;
  gpointer key, value;
  /* the ones gone, or whose number is another device's now. One that could not be taken away stays listed, and is
   * tried again the next time */
  g_hash_table_iter_init (&it, c->nodes);
  while (g_hash_table_iter_next (&it, &key, &value)) {
    Node *had = value, *is = g_hash_table_lookup (now, key);
    if (is && is->rdev == had->rdev && !g_strcmp0 (is->syspath, had->syspath))
      continue;
    if (take_away (c, key))
      g_hash_table_iter_remove (&it);
  }
  /* the ones new */
  g_hash_table_iter_init (&it, now);
  while (g_hash_table_iter_next (&it, &key, &value)) {
    if (g_hash_table_contains (c->nodes, key) || !put_in (c, key, value))
      continue;
    g_hash_table_iter_steal (&it);
    g_hash_table_insert (c->nodes, key, value);
  }
}

static gboolean
on_udev (int fd, GIOCondition condition, gpointer data)
{
  VsControllers *c = data;
  struct udev_device *d;
  /* whatever came (and if events were lost, ENOBUFS, the same): the host's controllers are looked at again */
  while ((d = udev_monitor_receive_device (c->monitor)))
    udev_device_unref (d);
  sync_nodes (c);
  return G_SOURCE_CONTINUE;
}

static void
start_following (VsControllers *c)
{
  g_clear_fd (&c->block_fd, NULL);
  if (c->monitor)
    c->udev_watch = g_unix_fd_add (udev_monitor_get_fd (c->monitor), G_IO_IN, on_udev, c);
  /* what changed while bubblewrap made the sandbox */
  sync_nodes (c);
}

/* bubblewrap reads the byte on --block-fd after it has made the sandbox (its mounts, then the user namespace that
 * cannot make others), and only then starts the app */
static gboolean
check_ready (gpointer data)
{
  VsControllers *c = data;
  int left = 0;
  if (ioctl (c->block_fd, FIONREAD, &left) < 0 || left > 0)
    return G_SOURCE_CONTINUE;
  c->ready_watch = 0;
  start_following (c);
  return G_SOURCE_REMOVE;
}

gboolean
vs_controllers_follow (VsControllers *c, pid_t pid, int block_fd)
{
  g_autofree char *path = g_strdup_printf ("/proc/%d/ns/mnt", (int) pid);
  c->block_fd = block_fd;
  c->mount_ns = pid > 0 ? open (path, O_RDONLY | O_CLOEXEC) : -1;
  /* the user namespace bubblewrap made first, which owns the mount namespace (the app is in one inside it) */
  c->user_ns = c->mount_ns < 0 ? -1 : ioctl (c->mount_ns, NS_GET_USERNS);
  if (c->user_ns < 0) {
    g_printerr ("vibeos-sandbox: the sandbox's namespaces: %s; the game controllers plugged in from now on stay out\n",
                g_strerror (errno));
    g_clear_fd (&c->mount_ns, NULL);
    g_clear_fd (&c->block_fd, NULL);
    return FALSE;
  }
  if (check_ready (c) == G_SOURCE_CONTINUE)
    c->ready_watch = g_timeout_add (10, check_ready, c);
  return TRUE;
}

void
vs_controllers_free (VsControllers *c)
{
  if (!c)
    return;
  g_clear_handle_id (&c->ready_watch, g_source_remove);
  g_clear_handle_id (&c->udev_watch, g_source_remove);
  g_clear_fd (&c->block_fd, NULL);
  g_clear_fd (&c->user_ns, NULL);
  g_clear_fd (&c->mount_ns, NULL);
  g_clear_pointer (&c->monitor, udev_monitor_unref);
  g_clear_pointer (&c->at_start, g_ptr_array_unref);
  g_clear_pointer (&c->nodes, g_hash_table_unref);
  udev_unref (c->udev);
  g_free (c);
}
