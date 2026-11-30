/* calls-client: by its "ready", the client knows the calls the service has. The in-call screen (incall-window.c)
 * waits for "ready" and closes when it finds no call then, so a call not yet read at "ready" is a call whose screen
 * never comes up: an outgoing call's, after the dial button, and the ongoing call's, from its notification (0.1.6).
 *
 * A stand-in for the call service (vibeos-dialer-calls) on a session bus of the test's own (GTestDBus), with one
 * call dialling, as the service has it when the app starts the in-call screen after a Dial. */
#include "../src/calls-client.h"

static const char introspection[] =
  "<node>"
  "  <interface name='" CALLS_INTERFACE "'>"
  "    <property name='Calls' type='aa{sv}' access='read'/>"
  "    <property name='Muted' type='b' access='read'/>"
  "    <property name='Speaker' type='b' access='read'/>"
  "    <property name='Status' type='s' access='read'/>"
  "    <property name='Features' type='as' access='read'/>"
  "    <property name='Country' type='s' access='read'/>"
  "    <property name='MissedCount' type='u' access='read'/>"
  "    <property name='CanRecord' type='b' access='read'/>"
  "  </interface>"
  "</node>";

#define CALL_ID 7
#define CALL_NUMBER "+447700900123"

static GVariant *
get_property (GDBusConnection *connection, const char *sender, const char *path, const char *interface,
              const char *name, GError **error, gpointer data)
{
  if (g_str_equal (name, "Calls"))
    {
      GVariantBuilder calls, call;

      g_variant_builder_init (&calls, G_VARIANT_TYPE ("aa{sv}"));
      g_variant_builder_init (&call, G_VARIANT_TYPE ("a{sv}"));
      g_variant_builder_add (&call, "{sv}", "id", g_variant_new_uint32 (CALL_ID));
      g_variant_builder_add (&call, "{sv}", "number", g_variant_new_string (CALL_NUMBER));
      g_variant_builder_add (&call, "{sv}", "direction", g_variant_new_uint32 (CALL_DIRECTION_OUTGOING));
      g_variant_builder_add (&call, "{sv}", "state", g_variant_new_uint32 (CALL_STATE_DIALING));
      g_variant_builder_add_value (&calls, g_variant_builder_end (&call));
      return g_variant_builder_end (&calls);
    }
  if (g_str_equal (name, "Muted") || g_str_equal (name, "Speaker") || g_str_equal (name, "CanRecord"))
    return g_variant_new_boolean (FALSE);
  if (g_str_equal (name, "Status"))
    return g_variant_new_string ("ready");
  if (g_str_equal (name, "Features"))
    return g_variant_new_strv (NULL, 0);
  if (g_str_equal (name, "Country"))
    return g_variant_new_string ("GB");
  if (g_str_equal (name, "MissedCount"))
    return g_variant_new_uint32 (0);
  return NULL;
}

typedef struct
{
  GMainLoop *loop;
  gboolean ready;
  gboolean had_call;            /* at "ready": the call, as the service has it */
} Run;

static void
on_ready (CallsClient *client, Run *run)
{
  CallInfo *primary = calls_client_get_primary (client);

  run->ready = TRUE;
  run->had_call = primary && primary->id == CALL_ID && g_str_equal (primary->number, CALL_NUMBER)
                  && primary->state == CALL_STATE_DIALING;
  g_main_loop_quit (run->loop);
}

static gboolean
on_timeout (gpointer data)
{
  g_main_loop_quit (data);
  return G_SOURCE_REMOVE;
}

static void
test_ready_knows_the_calls (void)
{
  static const GDBusInterfaceVTable vtable = { .get_property = get_property };
  g_autoptr(GTestDBus) bus = g_test_dbus_new (G_TEST_DBUS_NONE);
  g_autoptr(GDBusConnection) service = NULL;
  g_autoptr(GDBusNodeInfo) node = NULL;
  g_autoptr(GError) error = NULL;
  g_autoptr(GVariant) owned = NULL;
  CallsClient *client;
  Run run = { 0 };
  guint timeout;

  g_test_dbus_up (bus);
  service = g_dbus_connection_new_for_address_sync (g_test_dbus_get_bus_address (bus),
                                                    G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT
                                                    | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
                                                    NULL, NULL, &error);
  g_assert_no_error (error);
  node = g_dbus_node_info_new_for_xml (introspection, &error);
  g_assert_no_error (error);
  g_assert_cmpuint (g_dbus_connection_register_object (service, CALLS_PATH, node->interfaces[0], &vtable, NULL, NULL,
                                                       &error), !=, 0);
  g_assert_no_error (error);
  owned = g_dbus_connection_call_sync (service, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                       "org.freedesktop.DBus", "RequestName",
                                       g_variant_new ("(su)", CALLS_BUS_NAME, 0x4 /* DO_NOT_QUEUE */),
                                       G_VARIANT_TYPE ("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
  g_assert_no_error (error);

  /* the client reaches the service the way the in-call screen does at its start */
  run.loop = g_main_loop_new (NULL, FALSE);
  client = calls_client_get ();
  g_signal_connect (client, "ready", G_CALLBACK (on_ready), &run);
  timeout = g_timeout_add_seconds (10, on_timeout, run.loop);
  g_main_loop_run (run.loop);
  if (run.ready)
    g_source_remove (timeout);

  g_assert_true (run.ready);
  g_assert_true (calls_client_is_ready (client));
  g_assert_true (run.had_call);
  g_main_loop_unref (run.loop);
  /* the session bus goes down only once nothing holds it: the client's proxy does (the client is the process's) */
  g_object_run_dispose (G_OBJECT (client));
  g_dbus_connection_close_sync (service, NULL, NULL);
  g_test_dbus_down (bus);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/calls-client/ready-knows-the-calls", test_ready_knows_the_calls);
  return g_test_run ();
}
