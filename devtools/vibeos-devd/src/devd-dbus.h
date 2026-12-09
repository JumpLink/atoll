/* vibeos.Devd1 on the session bus (dbus/vibeos.Devd1.xml documents it). */
#pragma once

#include <gio/gio.h>

#include "devd-jobs.h"
#include "devd-sessions.h"

G_BEGIN_DECLS

#define DEVD_OBJECT_PATH "/vibeos/Devd"

/* exports the interfaces on `bus`; `activity` is called for every call and every job event (the idle timer) */
gboolean devd_dbus_register   (GDBusConnection *bus, void (*activity) (void), GError **error);
void     devd_dbus_unregister (void);
/* the job events, as the signals they are */
const DevdJobEvents *devd_dbus_job_events (void);
/* the sessions' events, as the signals they are */
const DevdSessionEvents *devd_dbus_session_events (void);

G_END_DECLS
