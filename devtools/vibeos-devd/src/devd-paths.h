/* Where vibeos-devd keeps things. VIBEOS_DEVD_ROOT in the environment puts all of it under one directory (the
 * tests); VIBEOS_SDK_TEMPLATES names the templates' directory (the source tree's, in development). */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

char *devd_projects_dir   (void);                    /* ~/.local/share/vibeos/projects */
char *devd_project_dir    (const char *app_id);      /* … /<app id> */
char *devd_state_dir      (void);                    /* ~/.local/state/vibeos/devd: devd.db */
char *devd_logs_dir       (void);                    /* … /logs */
char *devd_log_path       (guint job);               /* … /job-<n>.log */
char *devd_build_dir      (const char *app_id);      /* ~/.cache/vibeos/devd/build/<app id> */
char *devd_templates_dir  (void);

G_END_DECLS
