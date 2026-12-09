/* Resource caps on a project's code (docs/developer/architecture.md, A8): each step of a build or a run runs in a
 * transient scope of the user's systemd (systemd-run --user --scope), with a memory limit, a task limit and a lower
 * CPU weight than the user's other programs, so a build cannot take the phone's memory or its processor from the
 * session. A phone's numbers by default; VIBEOS_DEVD_MEMORY_MAX, VIBEOS_DEVD_SWAP_MAX, VIBEOS_DEVD_TASKS_MAX and
 * VIBEOS_DEVD_CPU_WEIGHT in the daemon's environment change them (systemd's units: 1536M, 1G; a number of tasks; a
 * weight 1-10000).
 *
 * It fails closed, like the sandbox: with the caps asked for (the default) and no user manager that can apply them
 * (no systemd-run, no systemd --user, or one without the memory, pids and cpu controllers), the job is refused with
 * the reason and nothing runs. VIBEOS_DEVD_CAPS=off in the daemon's own environment turns them off (tests on a
 * private bus, a machine without systemd); that is then in the audit trail and at the top of every job's log. */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* the caps are asked for (VIBEOS_DEVD_CAPS is not "off") */
gboolean devd_caps_enabled (void);
/* "on", "off" or "missing" (asked for, and they cannot be applied here), for a project's info */
const char *devd_caps_state (void);
/* FALSE, with the reason in `error` (G_DBUS_ERROR_FAILED), when they are asked for and cannot be applied */
gboolean devd_caps_check (GError **error);

/* `argv` to run in a scope of its own with the caps: a new vector, or a copy of `argv` when they are off. NULL with
 * `error` when they are asked for and cannot be applied, or a limit in the environment is not one. A compile step
 * (meson compile) also gets as many jobs (-j) as the memory cap holds. */
char   **devd_caps_wrap  (char **argv, const char *description, GError **error);

G_END_DECLS
