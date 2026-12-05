/* The unlock pattern's dots (src/ns-dots.c): which dots a finger joins, as the lock screen joins them (bouncer.js), and
 * the ticks it sends for them, read by a stand-in feedbackd (org.sigxcpu.Feedback.Haptic) on a D-Bus of the test's
 * own: one Vibrate per dot the finger reaches, as "vibeos.Settings", one step at the lock screen's magnitude 1.0 for
 * 12 ms (haptics.js DOT_TICK). Skipped without dbus-daemon. */
#include "../src/ns-dots.h"

#include <string.h>

static const char *const FEEDBACK_XML =
  "<node>"
  "  <interface name='org.sigxcpu.Feedback.Haptic'>"
  "    <method name='Vibrate'>"
  "      <arg direction='in' name='app_id' type='s'/>"
  "      <arg direction='in' name='pattern' type='a(du)'/>"
  "      <arg direction='out' name='success' type='b'/>"
  "    </method>"
  "  </interface>"
  "  <interface name='org.sigxcpu.Feedback'>"
  "    <method name='TriggerFeedback'>"
  "      <arg direction='in' name='app_id' type='s'/>"
  "      <arg direction='in' name='event' type='s'/>"
  "      <arg direction='in' name='hints' type='a{sv}'/>"
  "      <arg direction='in' name='timeout' type='i'/>"
  "      <arg direction='out' name='id' type='u'/>"
  "    </method>"
  "  </interface>"
  "</node>";

/* what the stand-in was asked: "Vibrate APP magnitude×ms,…" or "TriggerFeedback APP EVENT", in order */
static GPtrArray *calls;

static void
feedback_call (GDBusConnection *bus, const char *sender, const char *path, const char *iface, const char *method,
               GVariant *params, GDBusMethodInvocation *inv, gpointer data)
{
  if (!g_strcmp0 (method, "Vibrate")) {
    const char *app;
    GVariantIter *steps;
    double magnitude;
    guint32 ms;
    GString *s = g_string_new (NULL);

    g_variant_get (params, "(&sa(du))", &app, &steps);
    g_string_append_printf (s, "Vibrate %s", app);
    for (const char *sep = " "; g_variant_iter_next (steps, "(du)", &magnitude, &ms); sep = ",")
      g_string_append_printf (s, "%s%.2f×%u", sep, magnitude, ms);
    g_variant_iter_free (steps);
    g_ptr_array_add (calls, g_string_free (s, FALSE));
    g_dbus_method_invocation_return_value (inv, g_variant_new ("(b)", TRUE));
    return;
  }
  const char *app, *event;
  g_variant_get (params, "(&s&s@a{sv}i)", &app, &event, NULL, NULL);
  g_ptr_array_add (calls, g_strdup_printf ("TriggerFeedback %s %s", app, event));
  g_dbus_method_invocation_return_value (inv, g_variant_new ("(u)", 1));
}

/* the calls sent so far, in: the bus flushed, and the stand-in's side run until it has @n of them (or 5 s) */
static void
settle (guint n)
{
  gint64 until = g_get_monotonic_time () + 5 * G_USEC_PER_SEC;
  while (calls->len < n && g_get_monotonic_time () < until)
    g_main_context_iteration (NULL, TRUE);
  /* and a little longer: nothing more is on its way */
  gint64 more = g_get_monotonic_time () + 200000;
  while (g_get_monotonic_time () < more)
    g_main_context_iteration (NULL, FALSE);
}

/* a finger's way over the grid, as ns-pattern.c's hit () sees it: each dot it comes within reach of, in order; a dot
 * joined already is skipped there (hit () looks for a dot not yet joined), so it is here */
static guint
draw (GDBusConnection *bus, const guint *path, guint n, char *seq, guint *len)
{
  guint ticks = 0;
  for (guint i = 0; i < n; i++) {
    gboolean in = FALSE;
    for (guint j = 0; j < *len; j++)
      in |= seq[j] == (char) ('1' + path[i]);
    if (!in && ns_dots_reach (bus, "vibeos.Settings", seq, len, path[i]) > 0)
      ticks++;
  }
  return ticks;
}

static void
test_join (void)
{
  struct { guint path[9]; guint n; const char *seq; } cases[] = {
    { { 0, 1, 2, 5, 8 }, 5, "12369" },          /* neighbours only */
    { { 0, 2 }, 2, "123" },                     /* along the top row, over 2 */
    { { 0, 8 }, 2, "159" },                     /* corner to corner, over the middle */
    { { 6, 2 }, 2, "753" },
    { { 1, 7, 3, 5 }, 4, "25846" },             /* down the middle over 5; 4 to 6 over 5, joined: 6 alone */
    { { 0, 5 }, 2, "16" },                      /* a knight's move: nothing on the way */
    { { 0, 7 }, 2, "18" },
    { { 3, 0, 6 }, 3, "41" "7" },               /* 1 to 7 over 4, joined already */
    { { 4, 4, 0, 4, 8 }, 5, "519" },            /* the same dot again joins nothing */
    { { 0, 1, 2, 3, 4, 5, 6, 7, 8 }, 9, "123456789" },
  };
  for (guint c = 0; c < G_N_ELEMENTS (cases); c++) {
    char seq[10] = "";
    guint len = 0;
    for (guint i = 0; i < cases[c].n; i++)
      ns_dots_join (seq, &len, cases[c].path[i]);
    g_assert_cmpstr (seq, ==, cases[c].seq);
    g_assert_cmpuint (len, ==, strlen (cases[c].seq));
  }
  /* a full pattern takes no more; a dot out of the grid none */
  char seq[10] = "123456789";
  guint len = 9;
  g_assert_cmpuint (ns_dots_join (seq, &len, 4), ==, 0);
  char one[10] = "";
  guint n = 0;
  g_assert_cmpuint (ns_dots_join (one, &n, 9), ==, 0);
  g_assert_cmpuint (n, ==, 0);
}

static void
test_ticks (void)
{
  g_autofree char *daemon = g_find_program_in_path ("dbus-daemon");
  if (!daemon) {
    g_test_skip ("no dbus-daemon");
    return;
  }
  g_autoptr (GTestDBus) test_bus = g_test_dbus_new (G_TEST_DBUS_NONE);
  g_test_dbus_up (test_bus);
  g_autoptr (GError) error = NULL;
  /* the stand-in feedbackd: its own connection, owning the name */
  g_autoptr (GDBusConnection) service =
    g_dbus_connection_new_for_address_sync (g_test_dbus_get_bus_address (test_bus),
                                            G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                            G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, &error);
  g_assert_no_error (error);
  g_autoptr (GDBusNodeInfo) node = g_dbus_node_info_new_for_xml (FEEDBACK_XML, &error);
  g_assert_no_error (error);
  static const GDBusInterfaceVTable vtable = { feedback_call, NULL, NULL, { 0 } };
  for (guint i = 0; node->interfaces[i]; i++) {
    g_dbus_connection_register_object (service, "/org/sigxcpu/Feedback", node->interfaces[i], &vtable, NULL, NULL,
                                       &error);
    g_assert_no_error (error);
  }
  g_autoptr (GVariant) owned =
    g_dbus_connection_call_sync (service, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                 "RequestName", g_variant_new ("(su)", "org.sigxcpu.Feedback", 4), G_VARIANT_TYPE ("(u)"),
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
  g_assert_no_error (error);
  /* the app's side, as ns-pattern.c has it: the session bus */
  g_autoptr (GDBusConnection) app = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, &error);
  g_assert_no_error (error);
  calls = g_ptr_array_new_with_free_func (g_free);

  /* a Z: seven dots, seven ticks */
  char seq[10] = "";
  guint len = 0;
  const guint z[] = { 0, 1, 2, 4, 6, 7, 8 };
  g_assert_cmpuint (draw (app, z, G_N_ELEMENTS (z), seq, &len), ==, 7);
  g_assert_cmpstr (seq, ==, "1235789");
  settle (7);
  g_assert_cmpuint (calls->len, ==, 7);
  for (guint i = 0; i < calls->len; i++)
    g_assert_cmpstr (calls->pdata[i], ==, "Vibrate vibeos.Settings 1.00×12");

  /* over dots on the way: 1, then 3 (over 2), 9 (over 6), 7 (over 8), then 5: five ticks for eight dots, as the lock
   * screen gives one per dot reached; and the finger back over joined dots (8, 2) gives none */
  g_ptr_array_set_size (calls, 0);
  seq[0] = '\0';
  len = 0;
  const guint over[] = { 0, 2, 8, 6, 7, 1, 4 };
  g_assert_cmpuint (draw (app, over, G_N_ELEMENTS (over), seq, &len), ==, 5);
  g_assert_cmpstr (seq, ==, "12369875");
  settle (5);
  g_assert_cmpuint (calls->len, ==, 5);
  for (guint i = 0; i < calls->len; i++)
    g_assert_cmpstr (calls->pdata[i], ==, "Vibrate vibeos.Settings 1.00×12");

  /* the tick alone, and none without a bus */
  g_ptr_array_set_size (calls, 0);
  ns_dots_tick (app, "vibeos.Settings");
  ns_dots_tick (NULL, "vibeos.Settings");
  settle (1);
  g_assert_cmpuint (calls->len, ==, 1);

  g_clear_pointer (&calls, g_ptr_array_unref);
  g_dbus_connection_close_sync (app, NULL, NULL);
  g_clear_object (&app);
  g_test_dbus_down (test_bus);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/dots/join", test_join);
  g_test_add_func ("/dots/ticks", test_ticks);
  return g_test_run ();
}
