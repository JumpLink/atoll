/* ns-ip's helpers: ns_ip_pick_v6 on the lists NetworkManager hands a Wi-Fi page (a network with IPv6 only, the case that
 * showed no address at all; global before unique local, never link-local); a wired network's static address checked
 * whole (ns_ip_static_check: each problem the page names, the canonical form and the defaults it saves); the address
 * the SSH row says to type. Documentation prefixes only. */
#include "../src/ns-ip.h"

static void
test_global_first (void)
{
  const char *addrs[] = { "fe80::1", "fd00::2", "2001:db8::3", "2001:db8::4", NULL };
  g_assert_cmpstr (ns_ip_pick_v6 (addrs), ==, "2001:db8::3");
}

static void
test_unique_local (void)
{
  const char *addrs[] = { "fe80::1", "fd12:3456::2", NULL };
  g_assert_cmpstr (ns_ip_pick_v6 (addrs), ==, "fd12:3456::2");
}

static void
test_nothing (void)
{
  const char *link_local[] = { "fe80::1", NULL };
  const char *none[] = { NULL };
  const char *junk[] = { "", "not an address", "192.0.2.1", "::1", "::", "ff02::1", NULL };
  g_assert_null (ns_ip_pick_v6 (link_local));
  g_assert_null (ns_ip_pick_v6 (none));
  g_assert_null (ns_ip_pick_v6 (NULL));
  g_assert_null (ns_ip_pick_v6 (junk));
}

#define V4 G_SOCKET_FAMILY_IPV4
#define V6 G_SOCKET_FAMILY_IPV6

static NsIpProblem
check4 (const char *address, const char *prefix, const char *gateway, const char *dns)
{
  return ns_ip_static_check (V4, address, prefix, gateway, dns, NULL);
}

static NsIpProblem
check6 (const char *address, const char *prefix, const char *gateway, const char *dns)
{
  return ns_ip_static_check (V6, address, prefix, gateway, dns, NULL);
}

static void
test_static_v4 (void)
{
  NsIpStatic s = { 0 };
  g_assert_cmpint (ns_ip_static_check (V4, " 192.0.2.10 ", "24", "192.0.2.1",
                                       "192.0.2.53, 198.51.100.53;192.0.2.53\t203.0.113.53", &s), ==, NS_IP_OK);
  g_assert_cmpstr (s.address, ==, "192.0.2.10");
  g_assert_cmpuint (s.prefix, ==, 24);
  g_assert_cmpstr (s.gateway, ==, "192.0.2.1");
  const char *dns[] = { "192.0.2.53", "198.51.100.53", "203.0.113.53", NULL };
  g_assert_true (g_strv_equal ((const char *const *) s.dns, dns));
  ns_ip_static_clear (&s);
  g_assert_null (s.address);
  g_assert_null (s.dns);

  /* no prefix: 24; no gateway, no DNS: none, an empty list */
  g_assert_cmpint (ns_ip_static_check (V4, "192.0.2.10", "", NULL, "", &s), ==, NS_IP_OK);
  g_assert_cmpuint (s.prefix, ==, 24);
  g_assert_null (s.gateway);
  g_assert_nonnull (s.dns);
  g_assert_null (s.dns[0]);
  ns_ip_static_clear (&s);

  /* the address's own prefix wins over the field's: 192.0.2.1 is in 192.0.2.0/28 */
  g_assert_cmpint (ns_ip_static_check (V4, "192.0.2.10/28", "24", "192.0.2.1", NULL, &s), ==, NS_IP_OK);
  g_assert_cmpuint (s.prefix, ==, 28);
  ns_ip_static_clear (&s);
  g_assert_cmpint (check4 ("192.0.2.10/28", "24", "192.0.2.17", NULL), ==, NS_IP_GATEWAY_OUTSIDE);
  /* a /31 or a /32 has no network or broadcast address to refuse */
  g_assert_cmpint (check4 ("192.0.2.0", "31", NULL, NULL), ==, NS_IP_OK);
  g_assert_cmpint (check4 ("192.0.2.255", "32", NULL, NULL), ==, NS_IP_OK);
}

static void
test_static_v4_problems (void)
{
  const char *bad_addresses[] = { "", "   ", "192.0.2", "192.0.2.256", "192.0.2.1.5", "01.2.3.4", "2001:db8::1",
                                  "127.0.0.1", "224.0.0.1", "0.0.0.0", "255.255.255.255", "host.example", NULL };
  for (guint i = 0; bad_addresses[i]; i++)
    g_assert_cmpint (check4 (bad_addresses[i], "24", NULL, NULL), ==, NS_IP_BAD_ADDRESS);
  g_assert_cmpint (check4 (NULL, "24", NULL, NULL), ==, NS_IP_BAD_ADDRESS);

  const char *bad_prefixes[] = { "0", "33", "abc", "-1", "+24", "24.5", "2 4", "0x18", NULL };
  for (guint i = 0; bad_prefixes[i]; i++)
    g_assert_cmpint (check4 ("192.0.2.10", bad_prefixes[i], NULL, NULL), ==, NS_IP_BAD_PREFIX);
  g_assert_cmpint (check4 ("192.0.2.10/", "24", NULL, NULL), ==, NS_IP_BAD_PREFIX);
  g_assert_cmpint (check4 ("192.0.2.10/40", "24", NULL, NULL), ==, NS_IP_BAD_PREFIX);

  g_assert_cmpint (check4 ("192.0.2.0", "24", NULL, NULL), ==, NS_IP_NETWORK_ADDRESS);
  g_assert_cmpint (check4 ("192.0.2.255", "24", NULL, NULL), ==, NS_IP_NETWORK_ADDRESS);
  g_assert_cmpint (check4 ("192.0.2.16/28", NULL, NULL, NULL), ==, NS_IP_NETWORK_ADDRESS);

  g_assert_cmpint (check4 ("192.0.2.10", "24", "192.0.2.10", NULL), ==, NS_IP_BAD_GATEWAY);
  g_assert_cmpint (check4 ("192.0.2.10", "24", "192.0.2.255", NULL), ==, NS_IP_BAD_GATEWAY);
  g_assert_cmpint (check4 ("192.0.2.10", "24", "192.0.2.0", NULL), ==, NS_IP_BAD_GATEWAY);
  g_assert_cmpint (check4 ("192.0.2.10", "24", "2001:db8::1", NULL), ==, NS_IP_BAD_GATEWAY);
  g_assert_cmpint (check4 ("192.0.2.10", "24", "gateway", NULL), ==, NS_IP_BAD_GATEWAY);
  g_assert_cmpint (check4 ("192.0.2.10", "24", "198.51.100.1", NULL), ==, NS_IP_GATEWAY_OUTSIDE);
  g_assert_cmpint (check4 ("192.0.2.10", "32", "192.0.2.1", NULL), ==, NS_IP_GATEWAY_OUTSIDE);

  g_assert_cmpint (check4 ("192.0.2.10", "24", NULL, "192.0.2.53,,dns.example"), ==, NS_IP_BAD_DNS);
  g_assert_cmpint (check4 ("192.0.2.10", "24", NULL, "2001:db8::53"), ==, NS_IP_BAD_DNS);
  g_assert_cmpint (check4 ("192.0.2.10", "24", NULL, "0.0.0.0"), ==, NS_IP_BAD_DNS);
  g_assert_cmpint (check4 ("192.0.2.10", "24", NULL, "192.0.2.300"), ==, NS_IP_BAD_DNS);
  /* the first problem found: the address before the gateway, the gateway before the DNS */
  g_assert_cmpint (check4 ("192.0.2.0", "24", "x", "y"), ==, NS_IP_NETWORK_ADDRESS);
  g_assert_cmpint (check4 ("192.0.2.10", "24", "x", "y"), ==, NS_IP_BAD_GATEWAY);
}

static void
test_static_v6 (void)
{
  NsIpStatic s = { 0 };
  g_assert_cmpint (ns_ip_static_check (V6, "2001:DB8:0:0::10", "", "fe80::1", "2001:db8::53 2001:DB8::53", &s), ==,
                   NS_IP_OK);
  g_assert_cmpstr (s.address, ==, "2001:db8::10");
  g_assert_cmpuint (s.prefix, ==, 64);
  g_assert_cmpstr (s.gateway, ==, "fe80::1");
  const char *dns[] = { "2001:db8::53", NULL };
  g_assert_true (g_strv_equal ((const char *const *) s.dns, dns));
  ns_ip_static_clear (&s);

  g_assert_cmpint (check6 ("2001:db8::10/56", NULL, "2001:db8:0:ff::1", NULL), ==, NS_IP_OK);
  g_assert_cmpint (check6 ("2001:db8::10", "64", "2001:db8:1::1", NULL), ==, NS_IP_GATEWAY_OUTSIDE);
  g_assert_cmpint (check6 ("2001:db8::10", "128", NULL, NULL), ==, NS_IP_OK);
  g_assert_cmpint (check6 ("fe80::10", "64", NULL, NULL), ==, NS_IP_BAD_ADDRESS);
  g_assert_cmpint (check6 ("::1", "64", NULL, NULL), ==, NS_IP_BAD_ADDRESS);
  g_assert_cmpint (check6 ("::", "64", NULL, NULL), ==, NS_IP_BAD_ADDRESS);
  g_assert_cmpint (check6 ("ff02::1", "64", NULL, NULL), ==, NS_IP_BAD_ADDRESS);
  g_assert_cmpint (check6 ("192.0.2.10", "64", NULL, NULL), ==, NS_IP_BAD_ADDRESS);
  g_assert_cmpint (check6 ("2001:db8::10", "129", NULL, NULL), ==, NS_IP_BAD_PREFIX);
  g_assert_cmpint (check6 ("2001:db8::10", "0", NULL, NULL), ==, NS_IP_BAD_PREFIX);
  g_assert_cmpint (check6 ("2001:db8::10", "64", "2001:db8::10", NULL), ==, NS_IP_BAD_GATEWAY);
  g_assert_cmpint (check6 ("2001:db8::10", "64", "ff02::2", NULL), ==, NS_IP_BAD_GATEWAY);
  g_assert_cmpint (check6 ("2001:db8::10", "64", "192.0.2.1", NULL), ==, NS_IP_BAD_GATEWAY);
  g_assert_cmpint (check6 ("2001:db8::10", "64", NULL, "2001:db8::53, 192.0.2.53"), ==, NS_IP_BAD_DNS);
  g_assert_cmpint (check6 ("2001:db8::10", "64", NULL, "2001:db8::53%eth0"), ==, NS_IP_BAD_DNS);
}

static void
test_same_network (void)
{
  g_assert_true (ns_ip_same_network ("192.0.2.10", "192.0.2.200", 24));
  g_assert_false (ns_ip_same_network ("192.0.2.10", "192.0.3.10", 24));
  g_assert_true (ns_ip_same_network ("192.0.2.10", "192.0.3.10", 22));
  g_assert_true (ns_ip_same_network ("2001:db8::1", "2001:db8::ffff", 64));
  g_assert_false (ns_ip_same_network ("2001:db8::1", "2001:db8:1::1", 64));
  g_assert_false (ns_ip_same_network ("192.0.2.10", "2001:db8::1", 0));
  g_assert_false (ns_ip_same_network ("192.0.2.10", "junk", 24));
  g_assert_false (ns_ip_same_network (NULL, "192.0.2.10", 24));
}

static void
test_pick_ssh (void)
{
  const char *mixed[] = { "fe80::1", "169.254.3.4", "2001:db8::7", "192.0.2.7", "192.0.2.8", NULL };
  const char *v6_only[] = { "fe80::1", "fd00::7", "2001:db8::7", NULL };
  const char *nothing[] = { "fe80::1", "127.0.0.1", "169.254.3.4", NULL };
  g_assert_cmpstr (ns_ip_pick_ssh (mixed), ==, "192.0.2.7");
  g_assert_cmpstr (ns_ip_pick_ssh (v6_only), ==, "2001:db8::7");
  g_assert_null (ns_ip_pick_ssh (nothing));
  g_assert_null (ns_ip_pick_ssh (NULL));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/ip/global-first", test_global_first);
  g_test_add_func ("/ip/unique-local", test_unique_local);
  g_test_add_func ("/ip/nothing", test_nothing);
  g_test_add_func ("/ip/static-v4", test_static_v4);
  g_test_add_func ("/ip/static-v4-problems", test_static_v4_problems);
  g_test_add_func ("/ip/static-v6", test_static_v6);
  g_test_add_func ("/ip/same-network", test_same_network);
  g_test_add_func ("/ip/pick-ssh", test_pick_ssh);
  return g_test_run ();
}
