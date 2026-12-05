/* Game controllers in the sandbox: whatever the permissions, an app has the game controllers (the devices udev marks
 * ID_INPUT_JOYSTICK=1), their /dev/input/event* and /dev/input/js* nodes, and nothing else of /dev/input: keyboards,
 * touch screens, the power and volume keys stay out.
 *
 * The ones plugged in when the app starts, bubblewrap binds (VsSandbox.controller_devices). The supervisor
 * (vs-run.c) follows udev while the app runs, and puts in the ones plugged in after the start: a copy of the host's
 * node (open_tree, in a user and mount namespace of its own) is mounted in VS_INPUT_HOTPLUG_DIR in the sandbox
 * (joining the sandbox's user and mount namespaces, which the user owns), and /dev/input/<name> is a link to it, so
 * the node is a working device the moment its name appears in /dev/input (SDL and the like watch it with inotify).
 * One unplugged goes again, link, node and mount; so does one whose number a device that is not a controller has
 * taken since.
 *
 * The app cannot move what the supervisor takes away: /dev, /dev/input and VS_INPUT_HOTPLUG_DIR are mounts of their
 * own and each node a mount, which nothing in the sandbox can rename or remove.
 *
 * Without udev (not running, or no libudev) there are none: the app runs without them. */
#pragma once

#include <glib.h>
#include <sys/types.h>

G_BEGIN_DECLS

/* where the controllers plugged in after the start are, in the sandbox */
#define VS_INPUT_HOTPLUG_DIR "/dev/.controllers"

/* whether a device udev reports, by its node and its ID_INPUT_JOYSTICK, is a game controller's node the sandbox may
 * have: /dev/input/eventN or /dev/input/jsN, marked "1" */
gboolean vs_input_is_controller (const char *devnode, const char *id_input_joystick);

typedef struct _VsControllers VsControllers;

/* starts following udev and finds the controllers plugged in now; NULL without udev */
VsControllers      *vs_controllers_new    (void);
/* the nodes of those plugged in now, for bubblewrap (NULL-terminated, owned by `c`) */
const char *const  *vs_controllers_nodes  (VsControllers *c);
/* from now on, follows the controllers plugged in and out for the sandbox whose first process is `pid`.
 * `block_fd` is the end bubblewrap's --block-fd was written to (taken): the sandbox is made once bubblewrap has read
 * the byte, and nothing goes in or out before. FALSE when it cannot (it then still closes `block_fd`). */
gboolean            vs_controllers_follow (VsControllers *c, pid_t pid, int block_fd);
void                vs_controllers_free   (VsControllers *c);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (VsControllers, vs_controllers_free)

G_END_DECLS
