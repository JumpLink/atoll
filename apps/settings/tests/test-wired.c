/* ns-wired against a stand-in NetworkManager (tests/standin.py nm, on the test's own bus: tests/wired.sh starts both
 * and names it as the system bus): the adapter Network and VPN's details open, the profile of each adapter, what the
 * page starts from, a static address refused whole (nothing sent), one saved and activated again, IPv6 turned off, a
 * profile bound to its adapter's MAC address on its first save, a new profile for an adapter that had none (saved
 * only without a cable, activated with one), the USB port's profile kept as it is, and a USB port told from an adapter
 * by the driver NetworkManager names or the kernel's DEVTYPE=gadget. What NetworkManager stored is
 * read back from the stand-in (GetSettings), not from libnm's copy. Documentation addresses only. */
#include "../src/ns-wired.h"

static NMClient *client;
static GDBusConnection *bus;

#define WIRED1 "00000000-0000-4000-8000-000000000001"
#define OFFICE "00000000-0000-4000-8000-000000000002"
#define USB    "00000000-0000-4000-8000-0000000000a0"

/* ---- the stand-in ---- */

static GVariant *
test_call (const char *method, GVariant *args, const char *reply)
{
  g_autoptr (GError) err = NULL;
  GVariant *r = g_dbus_connection_call_sync (bus, NM_DBUS_SERVICE, "/org/vibeos/Test", "org.vibeos.Test", method, args,
                                             reply ? G_VARIANT_TYPE (reply) : NULL, G_DBUS_CALL_FLAGS_NONE, 30000,
                                             NULL, &err);
  g_assert_no_error (err);
  return r;
}

/* what was asked of the stand-in since the last check, one line */
static char *
calls (void)
{
  g_autoptr (GVariant) r = test_call ("Calls", NULL, "(as)");
  g_autofree const char **list = NULL;
  g_variant_get (r, "(^a&s)", &list);
  char *text = g_strjoinv ("; ", (char **) list);
  g_variant_unref (test_call ("ClearCalls", NULL, NULL));
  return text;
}

static gboolean
woken (gpointer flag)
{
  *(gboolean *) flag = TRUE;
  return G_SOURCE_REMOVE;
}

/* the main context run until `done` (or 60 s: qemu is slow) */
static gboolean
wait_for (gboolean (*done) (gpointer), gpointer data)
{
  gint64 end = g_get_monotonic_time () + 60 * G_USEC_PER_SEC;
  while (!done (data) && g_get_monotonic_time () < end) {
    gboolean tick = FALSE;
    guint id = g_timeout_add (20, woken, &tick);
    g_main_context_iteration (NULL, TRUE);
    if (!tick)
      g_source_remove (id);
  }
  return done (data);
}

/* the profile as the stand-in stored it */
static NMConnection *
stored (const char *uuid)
{
  NMRemoteConnection *rc = nm_client_get_connection_by_uuid (client, uuid);
  g_assert_nonnull (rc);
  g_autoptr (GError) err = NULL;
  g_autoptr (GVariant) r = g_dbus_connection_call_sync (bus, NM_DBUS_SERVICE, nm_connection_get_path (NM_CONNECTION (rc)),
                                                        NM_DBUS_INTERFACE_SETTINGS_CONNECTION, "GetSettings", NULL,
                                                        G_VARIANT_TYPE ("(a{sa{sv}})"), G_DBUS_CALL_FLAGS_NONE, 30000,
                                                        NULL, &err);
  g_assert_no_error (err);
  g_autoptr (GVariant) dict = g_variant_get_child_value (r, 0);
  NMConnection *conn = nm_simple_connection_new_from_dbus (dict, &err);
  g_assert_no_error (err);
  return conn;
}

static NMDevice *
dev (const char *name)
{
  NMDevice *d = nm_client_get_device_by_iface (client, name);
  g_assert_nonnull (d);
  return d;
}

static NMRemoteConnection *
profile (const char *uuid)
{
  NMRemoteConnection *rc = nm_client_get_connection_by_uuid (client, uuid);
  g_assert_nonnull (rc);
  return rc;
}

static void
set (char **field, const char *value)
{
  g_free (*field);
  *field = g_strdup (value);
}

typedef struct {
  gboolean done, ok;
  char    *error;
} Saved;

static void
saved (GObject *src, GAsyncResult *res, gpointer data)
{
  Saved *s = data;
  g_autoptr (GError) err = NULL;
  s->ok = ns_wired_save_finish (res, &err);
  s->error = err ? g_strdup (err->message) : NULL;
  s->done = TRUE;
}

static gboolean
is_done (gpointer s)
{
  return ((Saved *) s)->done;
}

static void
check_saved (Saved *s)
{
  g_assert_true (wait_for (is_done, s));
  g_assert_cmpstr (s->error, ==, NULL);
  g_assert_true (s->ok);
  g_free (s->error);
}

/* `w` into `uuid`'s profile, saved through ns_wired_save_async */
static void
save (const NsWired *w, const char *uuid, NMDevice *d)
{
  NsIpProblem problem;
  GSocketFamily family;
  g_autoptr (GError) err = NULL;
  NMRemoteConnection *rc = profile (uuid);
  g_assert_true (ns_wired_apply (w, NM_CONNECTION (rc), d, &problem, &family, &err));
  g_assert_no_error (err);
  g_assert_cmpint (problem, ==, NS_IP_OK);
  Saved s = { 0 };
  ns_wired_save_async (client, rc, d, NULL, saved, &s);
  check_saved (&s);
}

static const char *
ip4_address (NMDevice *d)
{
  NMIPConfig *ip = nm_device_get_ip4_config (d);
  GPtrArray *a = ip ? nm_ip_config_get_addresses (ip) : NULL;
  return a && a->len ? nm_ip_address_get_address (a->pdata[0]) : NULL;
}

/* ---- the cases, in order: each starts where the last one left the stand-in ---- */

static void
test_adapter (void)
{
  g_assert_true (ns_wired_adapter (client) == dev ("enx020000000001"));
  g_assert_true (ns_wired_is_gadget (dev ("usb0")));
  g_assert_false (ns_wired_is_gadget (dev ("enx020000000001")));
  g_assert_false (ns_wired_is_gadget (dev ("wlan0")));
}

/* no stand-in needed: the USB port's driver by kernel, and DEVTYPE=gadget whatever the driver */
static void
test_gadget_kind (void)
{
  g_assert_true (ns_wired_gadget_kind ("g_ether", NULL));
  g_assert_true (ns_wired_gadget_kind ("configfs-gadget", NULL));
  g_assert_true (ns_wired_gadget_kind ("configfs-gadget.g1", NULL));
  g_assert_true (ns_wired_gadget_kind ("usb_f_ncm", "DEVTYPE=gadget\nINTERFACE=usb0\nIFINDEX=7\n"));
  g_assert_true (ns_wired_gadget_kind (NULL, "INTERFACE=usb0\nIFINDEX=7\nDEVTYPE=gadget"));
  /* adapters: a USB NIC's driver, a uevent without DEVTYPE or with another one */
  g_assert_false (ns_wired_gadget_kind ("r8152", "INTERFACE=enx020000000001\nIFINDEX=4\n"));
  g_assert_false (ns_wired_gadget_kind ("cdc_ncm", "DEVTYPE=wwan\nINTERFACE=wwan0\n"));
  g_assert_false (ns_wired_gadget_kind ("ax88179_178a", "INTERFACE=eth0\nDEVTYPE=gadgetx\n"));
  g_assert_false (ns_wired_gadget_kind ("configfs", NULL));
  g_assert_false (ns_wired_gadget_kind (NULL, NULL));
}

static void
test_profiles (void)
{
  g_assert_true (ns_wired_profile (client, dev ("enx020000000001")) == profile (WIRED1));
  /* the second adapter has no profile bound to it: the one used last of those that fit it, "Office" */
  g_assert_true (ns_wired_profile (client, dev ("enx020000000002")) == profile (OFFICE));
  g_assert_true (ns_wired_profile (client, dev ("enx020000000003")) == profile (OFFICE));
  g_assert_true (ns_wired_profile (client, dev ("usb0")) == profile (USB));
  g_assert_true (ns_wired_device (client, NM_CONNECTION (profile (WIRED1))) == dev ("enx020000000001"));
  g_assert_true (ns_wired_device (client, NM_CONNECTION (profile (OFFICE))) == dev ("enx020000000002"));
  g_assert_true (ns_wired_device (client, NM_CONNECTION (profile (USB))) == dev ("usb0"));
  g_assert_nonnull (ns_wired_active (NM_CONNECTION (profile (WIRED1)), dev ("enx020000000001")));
  g_assert_null (ns_wired_active (NM_CONNECTION (profile (OFFICE)), dev ("enx020000000002")));
}

static void
test_read (void)
{
  /* DHCP's address: what Static starts from */
  g_autoptr (NsWired) w = ns_wired_read (NM_CONNECTION (profile (WIRED1)), dev ("enx020000000001"));
  g_assert_cmpstr (w->method4, ==, "auto");
  g_assert_cmpstr (w->address4, ==, "192.0.2.10");
  g_assert_cmpstr (w->prefix4, ==, "24");
  g_assert_cmpstr (w->gateway4, ==, "192.0.2.1");
  g_assert_cmpstr (w->dns4, ==, "192.0.2.53");
  g_assert_cmpstr (w->method6, ==, "auto");
  g_assert_cmpstr (w->address6, ==, "2001:db8::10");
  g_assert_cmpstr (w->prefix6, ==, "64");
  g_assert_cmpstr (w->gateway6, ==, "fe80::1");
  g_assert_cmpstr (w->dns6, ==, "");

  /* a static profile not in use: its own address, and nothing of a family it does not set */
  g_autoptr (NsWired) o = ns_wired_read (NM_CONNECTION (profile (OFFICE)), dev ("enx020000000002"));
  g_assert_cmpstr (o->method4, ==, "manual");
  g_assert_cmpstr (o->address4, ==, "192.0.2.30");
  g_assert_cmpstr (o->gateway4, ==, "192.0.2.1");
  g_assert_cmpstr (o->dns4, ==, "192.0.2.53");
  g_assert_cmpstr (o->address6, ==, "");

  /* the USB port's methods, as they are */
  g_autoptr (NsWired) u = ns_wired_read (NM_CONNECTION (profile (USB)), dev ("usb0"));
  g_assert_cmpstr (u->method4, ==, "shared");
  g_assert_cmpstr (u->method6, ==, "link-local");
  g_assert_cmpstr (u->address4, ==, "203.0.113.1");
}

static void
check_refused (NsWired *w, NsIpProblem expected, GSocketFamily expected_family)
{
  NsIpProblem problem;
  GSocketFamily family = G_SOCKET_FAMILY_INVALID;
  g_autoptr (GError) err = NULL;
  NMConnection *conn = NM_CONNECTION (profile (WIRED1));
  g_assert_false (ns_wired_apply (w, conn, dev ("enx020000000001"), &problem, &family, &err));
  g_assert_no_error (err);
  g_assert_cmpint (problem, ==, expected);
  g_assert_cmpint (family, ==, expected_family);
  /* nothing of it in the profile */
  g_assert_cmpstr (nm_setting_ip_config_get_method (nm_connection_get_setting_ip4_config (conn)), ==, "auto");
  g_assert_cmpstr (nm_setting_ip_config_get_method (nm_connection_get_setting_ip6_config (conn)), ==, "auto");
}

static void
test_refused (void)
{
  g_free (calls ());
  g_autoptr (NsWired) w = ns_wired_read (NM_CONNECTION (profile (WIRED1)), dev ("enx020000000001"));
  set (&w->method4, "manual");
  set (&w->address4, "192.0.2.50");
  set (&w->gateway4, "198.51.100.1");
  check_refused (w, NS_IP_GATEWAY_OUTSIDE, G_SOCKET_FAMILY_IPV4);
  set (&w->gateway4, "192.0.2.1");
  set (&w->address4, "");
  check_refused (w, NS_IP_BAD_ADDRESS, G_SOCKET_FAMILY_IPV4);
  /* a good IPv4 does not go in without a good IPv6 */
  set (&w->address4, "192.0.2.50");
  set (&w->method6, "manual");
  set (&w->dns6, "2001:db8::53, junk");
  check_refused (w, NS_IP_BAD_DNS, G_SOCKET_FAMILY_IPV6);
  g_autofree char *c = calls ();
  g_assert_cmpstr (c, ==, "");
}

static gboolean
has_static_address (gpointer d)
{
  return !g_strcmp0 (ip4_address (d), "192.0.2.50");
}

static void
test_static (void)
{
  NMDevice *d = dev ("enx020000000001");
  g_autoptr (NsWired) w = ns_wired_read (NM_CONNECTION (profile (WIRED1)), d);
  set (&w->method4, "manual");
  set (&w->address4, "192.0.2.50/24");
  set (&w->prefix4, "16");   /* the address's own /24 wins */
  set (&w->gateway4, "192.0.2.1");
  set (&w->dns4, "192.0.2.53, 192.0.2.54");
  save (w, WIRED1, d);
  g_autofree char *c = calls ();
  g_assert_cmpstr (c, ==, "Update2 Wired connection 1; ActivateConnection Wired connection 1 enx020000000001");

  g_autoptr (NMConnection) s = stored (WIRED1);
  NMSettingIPConfig *ip4 = nm_connection_get_setting_ip4_config (s);
  g_assert_cmpstr (nm_setting_ip_config_get_method (ip4), ==, "manual");
  g_assert_cmpuint (nm_setting_ip_config_get_num_addresses (ip4), ==, 1);
  g_assert_cmpstr (nm_ip_address_get_address (nm_setting_ip_config_get_address (ip4, 0)), ==, "192.0.2.50");
  g_assert_cmpuint (nm_ip_address_get_prefix (nm_setting_ip_config_get_address (ip4, 0)), ==, 24);
  g_assert_cmpstr (nm_setting_ip_config_get_gateway (ip4), ==, "192.0.2.1");
  g_assert_cmpuint (nm_setting_ip_config_get_num_dns (ip4), ==, 2);
  g_assert_cmpstr (nm_setting_ip_config_get_dns (ip4, 1), ==, "192.0.2.54");
  /* IPv6 did not change: left as it was, its own DNS server too */
  NMSettingIPConfig *ip6 = nm_connection_get_setting_ip6_config (s);
  g_assert_cmpstr (nm_setting_ip_config_get_method (ip6), ==, "auto");
  g_assert_cmpuint (nm_setting_ip_config_get_num_dns (ip6), ==, 1);
  /* bound by its name already: no MAC address added */
  g_assert_null (nm_setting_wired_get_mac_address (nm_connection_get_setting_wired (s)));
  /* activated again: the adapter has the address now */
  g_assert_true (wait_for (has_static_address, d));
}

static void
test_ipv6_off (void)
{
  NMDevice *d = dev ("enx020000000001");
  g_autoptr (NsWired) w = ns_wired_read (NM_CONNECTION (profile (WIRED1)), d);
  /* the static IPv4 just saved is what the page shows */
  g_assert_cmpstr (w->method4, ==, "manual");
  g_assert_cmpstr (w->address4, ==, "192.0.2.50");
  g_assert_cmpstr (w->dns4, ==, "192.0.2.53, 192.0.2.54");
  set (&w->method6, "disabled");
  save (w, WIRED1, d);
  g_free (calls ());
  g_autoptr (NMConnection) s = stored (WIRED1);
  NMSettingIPConfig *ip6 = nm_connection_get_setting_ip6_config (s);
  g_assert_cmpstr (nm_setting_ip_config_get_method (ip6), ==, "disabled");
  g_assert_cmpuint (nm_setting_ip_config_get_num_dns (ip6), ==, 0);
  g_assert_cmpstr (nm_ip_address_get_address (
                     nm_setting_ip_config_get_address (nm_connection_get_setting_ip4_config (s), 0)), ==, "192.0.2.50");
}

static void
test_bind (void)
{
  NMDevice *d = dev ("enx020000000002");
  g_autoptr (NsWired) w = ns_wired_read (NM_CONNECTION (profile (OFFICE)), d);
  set (&w->dns4, "192.0.2.53 192.0.2.54");
  save (w, OFFICE, d);
  /* not in use: saved, not activated */
  g_autofree char *c = calls ();
  g_assert_cmpstr (c, ==, "Update2 Office");
  g_autoptr (NMConnection) s = stored (OFFICE);
  g_assert_cmpstr (nm_setting_wired_get_mac_address (nm_connection_get_setting_wired (s)), ==, "02:00:00:00:00:02");
  g_assert_null (nm_setting_connection_get_interface_name (nm_connection_get_setting_connection (s)));
  /* it no longer follows another adapter: the third one has no profile now */
  g_assert_true (ns_wired_profile (client, dev ("enx020000000002")) == profile (OFFICE));
  g_assert_null (ns_wired_profile (client, dev ("enx020000000003")));
}

static void
deleted (GObject *src, GAsyncResult *res, gpointer data)
{
  g_autoptr (GError) err = NULL;
  g_assert_true (nm_remote_connection_delete_finish (NM_REMOTE_CONNECTION (src), res, &err));
  *(gboolean *) data = TRUE;
}

static gboolean
is_true (gpointer flag)
{
  return *(gboolean *) flag;
}

static gboolean
has_profile (gpointer d)
{
  return ns_wired_profile (client, d) != NULL;
}

static gboolean
no_profile (gpointer d)
{
  return ns_wired_profile (client, d) == NULL;
}

static gboolean
cable_in (gpointer d)
{
  return nm_device_get_state (d) == NM_DEVICE_STATE_DISCONNECTED;
}

static gboolean
connected (gpointer d)
{
  return nm_device_get_state (d) == NM_DEVICE_STATE_ACTIVATED && ip4_address (d);
}

/* a new profile for `d`, added (and activated when it has a cable) */
static NMRemoteConnection *
add_new (NMDevice *d)
{
  g_autoptr (NsWired) w = ns_wired_read (NULL, d);
  g_assert_cmpstr (w->method4, ==, "auto");
  g_assert_cmpstr (w->address4, ==, "");
  NsIpProblem problem;
  GSocketFamily family;
  g_autoptr (GError) err = NULL;
  g_autoptr (NMConnection) conn = ns_wired_new_profile (w, d, &problem, &family, &err);
  g_assert_no_error (err);
  g_assert_nonnull (conn);
  Saved s = { 0 };
  ns_wired_add_async (client, conn, d, NULL, saved, &s);
  check_saved (&s);
  g_assert_true (wait_for (has_profile, d));
  NMRemoteConnection *rc = ns_wired_profile (client, d);
  g_assert_cmpstr (nm_connection_get_id (NM_CONNECTION (rc)), ==, "Ethernet");
  g_autoptr (NMConnection) st = stored (nm_connection_get_uuid (NM_CONNECTION (rc)));
  g_assert_cmpstr (nm_setting_wired_get_mac_address (nm_connection_get_setting_wired (st)), ==, "02:00:00:00:00:03");
  g_assert_cmpstr (nm_setting_ip_config_get_method (nm_connection_get_setting_ip4_config (st)), ==, "auto");
  return rc;
}

static void
test_new (void)
{
  NMDevice *d = dev ("enx020000000003");
  g_free (calls ());
  /* no cable: saved for when one comes */
  NMRemoteConnection *rc = add_new (d);
  g_autofree char *c = calls ();
  g_assert_cmpstr (c, ==, "AddConnection Ethernet");
  gboolean gone = FALSE;
  nm_remote_connection_delete_async (rc, NULL, deleted, &gone);
  g_assert_true (wait_for (is_true, &gone));
  g_assert_true (wait_for (no_profile, d));
  g_free (calls ());

  /* a cable in: added and activated at once */
  g_variant_unref (test_call ("SetDevice", g_variant_new ("(sub)", "enx020000000003", 30, TRUE), NULL));
  g_assert_true (wait_for (cable_in, d));
  add_new (d);
  g_autofree char *c2 = calls ();
  g_assert_cmpstr (c2, ==, "AddAndActivateConnection Ethernet; ActivateConnection Ethernet enx020000000003");
  g_assert_true (wait_for (connected, d));
}

static void
test_gadget (void)
{
  NMDevice *d = dev ("usb0");
  NMRemoteConnection *rc = profile (USB);
  g_autoptr (NsWired) w = ns_wired_read (NM_CONNECTION (rc), d);
  g_autoptr (NMConnection) copy = nm_simple_connection_new_clone (NM_CONNECTION (rc));
  NsIpProblem problem;
  GSocketFamily family;
  g_autoptr (GError) err = NULL;
  /* nothing changed: shared and link-local only stay, with their address; no MAC address for the USB port */
  g_assert_true (ns_wired_apply (w, copy, d, &problem, &family, &err));
  NMSettingIPConfig *ip4 = nm_connection_get_setting_ip4_config (copy);
  g_assert_cmpstr (nm_setting_ip_config_get_method (ip4), ==, "shared");
  g_assert_cmpuint (nm_setting_ip_config_get_num_addresses (ip4), ==, 1);
  g_assert_cmpstr (nm_setting_ip_config_get_method (nm_connection_get_setting_ip6_config (copy)), ==, "link-local");
  g_assert_null (nm_setting_wired_get_mac_address (nm_connection_get_setting_wired (copy)));
  /* DHCP picked for it: the shared address goes */
  set (&w->method4, "auto");
  g_assert_true (ns_wired_apply (w, copy, d, &problem, &family, &err));
  g_assert_cmpstr (nm_setting_ip_config_get_method (ip4 = nm_connection_get_setting_ip4_config (copy)), ==, "auto");
  g_assert_cmpuint (nm_setting_ip_config_get_num_addresses (ip4), ==, 0);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  if (!g_getenv ("DBUS_SYSTEM_BUS_ADDRESS")) {
    g_print ("1..0 # SKIP run by tests/wired.sh, which starts the stand-in NetworkManager\n");
    return 0;
  }
  g_autoptr (GError) err = NULL;
  bus = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, &err);
  g_assert_no_error (err);
  client = nm_client_new (NULL, &err);
  g_assert_no_error (err);
  g_assert_true (nm_client_get_nm_running (client));
  g_test_add_func ("/wired/adapter", test_adapter);
  g_test_add_func ("/wired/gadget-kind", test_gadget_kind);
  g_test_add_func ("/wired/profiles", test_profiles);
  g_test_add_func ("/wired/read", test_read);
  g_test_add_func ("/wired/refused", test_refused);
  g_test_add_func ("/wired/static", test_static);
  g_test_add_func ("/wired/ipv6-off", test_ipv6_off);
  g_test_add_func ("/wired/bind", test_bind);
  g_test_add_func ("/wired/new", test_new);
  g_test_add_func ("/wired/gadget", test_gadget);
  int status = g_test_run ();
  g_clear_object (&client);
  g_clear_object (&bus);
  return status;
}
