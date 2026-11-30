#include "ns-ip.h"

#include <string.h>

enum { RANK_NONE, RANK_LOCAL, RANK_GLOBAL };

static int
rank (const char *text)
{
  g_autoptr (GInetAddress) a = text ? g_inet_address_new_from_string (text) : NULL;
  if (!a || g_inet_address_get_family (a) != G_SOCKET_FAMILY_IPV6)
    return RANK_NONE;
  if (g_inet_address_get_is_link_local (a) || g_inet_address_get_is_loopback (a) || g_inet_address_get_is_any (a) ||
      g_inet_address_get_is_multicast (a))
    return RANK_NONE;
  const guint8 *b = g_inet_address_to_bytes (a);
  return (b[0] & 0xfe) == 0xfc ? RANK_LOCAL : RANK_GLOBAL;
}

const char *
ns_ip_pick_v6 (const char *const *addrs)
{
  const char *best = NULL;
  int best_rank = RANK_NONE;
  for (guint i = 0; addrs && addrs[i]; i++) {
    int r = rank (addrs[i]);
    if (r > best_rank) {
      best = addrs[i];
      best_rank = r;
    }
  }
  return best;
}

/* ---- a static address ---- */

static char *
stripped (const char *text)
{
  return g_strstrip (g_strdup (text ? text : ""));
}

/* an address of `family` as typed: surrounding blanks allowed, nothing else (no zone, no prefix) */
static GInetAddress *
parse (GSocketFamily family, const char *text)
{
  g_autofree char *t = stripped (text);
  GInetAddress *a = *t ? g_inet_address_new_from_string (t) : NULL;
  if (a && g_inet_address_get_family (a) != family)
    g_clear_object (&a);
  return a;
}

static gboolean
all_ones (GInetAddress *a)
{
  const guint8 *b = g_inet_address_to_bytes (a);
  gsize n = g_inet_address_get_native_size (a);
  for (gsize i = 0; i < n; i++)
    if (b[i] != 0xff)
      return FALSE;
  return TRUE;
}

/* none a device or a router can have as its own */
static gboolean
nobodys (GInetAddress *a)
{
  return g_inet_address_get_is_any (a) || g_inet_address_get_is_loopback (a) || g_inet_address_get_is_multicast (a) ||
         (g_inet_address_get_family (a) == G_SOCKET_FAMILY_IPV4 && all_ones (a));
}

/* whether every bit of `a` after the first `prefix` is `one` */
static gboolean
host_part_is (GInetAddress *a, guint prefix, gboolean one)
{
  const guint8 *b = g_inet_address_to_bytes (a);
  guint bits = g_inet_address_get_native_size (a) * 8;
  for (guint i = prefix; i < bits; i++)
    if (!!(b[i / 8] & (0x80 >> (i % 8))) != one)
      return FALSE;
  return TRUE;
}

static gboolean
same_network (GInetAddress *a, GInetAddress *b, guint prefix)
{
  if (g_inet_address_get_family (a) != g_inet_address_get_family (b))
    return FALSE;
  const guint8 *x = g_inet_address_to_bytes (a), *y = g_inet_address_to_bytes (b);
  guint bits = MIN (prefix, g_inet_address_get_native_size (a) * 8);
  for (guint i = 0; i < bits; i++) {
    guint8 m = 0x80 >> (i % 8);
    if ((x[i / 8] & m) != (y[i / 8] & m))
      return FALSE;
  }
  return TRUE;
}

gboolean
ns_ip_same_network (const char *a, const char *b, guint prefix)
{
  g_autoptr (GInetAddress) x = a ? g_inet_address_new_from_string (a) : NULL;
  g_autoptr (GInetAddress) y = b ? g_inet_address_new_from_string (b) : NULL;
  return x && y && same_network (x, y, prefix);
}

void
ns_ip_static_clear (NsIpStatic *s)
{
  g_clear_pointer (&s->address, g_free);
  g_clear_pointer (&s->gateway, g_free);
  g_clear_pointer (&s->dns, g_strfreev);
  s->prefix = 0;
}

NsIpProblem
ns_ip_static_check (GSocketFamily family, const char *address, const char *prefix, const char *gateway,
                    const char *dns, NsIpStatic *out)
{
  guint max = family == G_SOCKET_FAMILY_IPV4 ? 32 : 128;
  g_autofree char *addr = stripped (address);
  g_autofree char *pre = NULL;
  char *slash = strchr (addr, '/');
  /* the address's own prefix wins over the field's */
  if (slash) {
    *slash = 0;
    pre = stripped (slash + 1);
    if (!*pre)
      return NS_IP_BAD_PREFIX;
  } else {
    pre = stripped (prefix);
  }
  g_autoptr (GInetAddress) a = parse (family, addr);
  if (!a || nobodys (a) ||
      (family == G_SOCKET_FAMILY_IPV6 && g_inet_address_get_is_link_local (a)))
    return NS_IP_BAD_ADDRESS;

  guint64 p = family == G_SOCKET_FAMILY_IPV4 ? 24 : 64;
  if (*pre && !g_ascii_string_to_unsigned (pre, 10, 1, max, &p, NULL))
    return NS_IP_BAD_PREFIX;
  /* a /31 and a /32 have no network or broadcast address of their own */
  if (family == G_SOCKET_FAMILY_IPV4 && p <= 30 && (host_part_is (a, p, FALSE) || host_part_is (a, p, TRUE)))
    return NS_IP_NETWORK_ADDRESS;

  g_autofree char *gw_text = stripped (gateway);
  g_autoptr (GInetAddress) gw = NULL;
  if (*gw_text) {
    gw = parse (family, gw_text);
    if (!gw || nobodys (gw) || g_inet_address_equal (gw, a))
      return NS_IP_BAD_GATEWAY;
    /* an IPv6 router is often its link-local address, which is in no prefix of the address's */
    gboolean link_local = family == G_SOCKET_FAMILY_IPV6 && g_inet_address_get_is_link_local (gw);
    if (!link_local && !same_network (a, gw, p))
      return NS_IP_GATEWAY_OUTSIDE;
    if (family == G_SOCKET_FAMILY_IPV4 && p <= 30 && (host_part_is (gw, p, FALSE) || host_part_is (gw, p, TRUE)))
      return NS_IP_BAD_GATEWAY;
  }

  g_autoptr (GPtrArray) servers = g_ptr_array_new_with_free_func (g_free);
  g_auto (GStrv) parts = g_regex_split_simple ("[,;\\s]+", dns ? dns : "", 0, 0);
  for (guint i = 0; parts[i]; i++) {
    if (!*parts[i])
      continue;
    g_autoptr (GInetAddress) d = parse (family, parts[i]);
    if (!d || g_inet_address_get_is_any (d) || g_inet_address_get_is_multicast (d))
      return NS_IP_BAD_DNS;
    char *text = g_inet_address_to_string (d);
    if (g_ptr_array_find_with_equal_func (servers, text, g_str_equal, NULL))
      g_free (text);
    else
      g_ptr_array_add (servers, text);
  }

  if (out) {
    out->address = g_inet_address_to_string (a);
    out->prefix = p;
    out->gateway = gw ? g_inet_address_to_string (gw) : NULL;
    g_ptr_array_add (servers, NULL);
    out->dns = (char **) g_ptr_array_steal (servers, NULL);
  }
  return NS_IP_OK;
}

/* ---- SSH ---- */

const char *
ns_ip_pick_ssh (const char *const *addrs)
{
  for (guint i = 0; addrs && addrs[i]; i++) {
    g_autoptr (GInetAddress) a = g_inet_address_new_from_string (addrs[i]);
    if (a && g_inet_address_get_family (a) == G_SOCKET_FAMILY_IPV4 && !g_inet_address_get_is_link_local (a) &&
        !nobodys (a))
      return addrs[i];
  }
  return ns_ip_pick_v6 (addrs);
}
