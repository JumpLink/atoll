/* Settings' address helpers, GLib only, so the tests use the same interface as the pages:
 *   - which IPv6 address a network's page shows: a global one first, else a unique local one (fc00::/7), never a
 *     link-local one, which every interface has and which says nothing about the network;
 *   - a static address typed on a wired network's page, checked whole before anything of it is written: the address,
 *     its network prefix length, the gateway and the DNS servers;
 *   - what the SSH row says to type: the address of a link an SSH client can reach the device on. */
#pragma once

#include <gio/gio.h>

const char *ns_ip_pick_v6 (const char *const *addrs);

/* what is wrong with a static address, the first thing found; the page says it */
typedef enum {
  NS_IP_OK,
  NS_IP_BAD_ADDRESS,      /* missing, not an address of the family, or none a device can have (loopback, multicast,
                           * unspecified, IPv4 broadcast, IPv6 link-local) */
  NS_IP_BAD_PREFIX,       /* not a whole number from 1 to 32 (IPv4) or 128 (IPv6) */
  NS_IP_NETWORK_ADDRESS,  /* IPv4: the network's own address (host part all 0) or its broadcast address (all 1) */
  NS_IP_BAD_GATEWAY,      /* not an address of the family, the address itself, or none a router can have */
  NS_IP_GATEWAY_OUTSIDE,  /* not in the address's network (an IPv6 gateway may be link-local) */
  NS_IP_BAD_DNS,          /* one of the DNS servers is not an address of the family */
} NsIpProblem;

typedef struct {
  char   *address;        /* in its canonical form ("2001:db8::10", not "2001:DB8:0::10") */
  guint   prefix;
  char   *gateway;        /* NULL: none */
  char  **dns;            /* never NULL; empty: none */
} NsIpStatic;

/* `family` G_SOCKET_FAMILY_IPV4 or _IPV6. `address` may carry its prefix ("192.0.2.10/24"), which then wins over
 * `prefix`; an empty `prefix` is 24 (IPv4) or 64 (IPv6). `gateway` and `dns` may be empty or NULL; `dns` is a list
 * with commas, semicolons or spaces between its addresses (each kept once). `out` (may be NULL) is filled only when
 * the answer is NS_IP_OK; free it with ns_ip_static_clear. */
NsIpProblem ns_ip_static_check (GSocketFamily family, const char *address, const char *prefix, const char *gateway,
                                const char *dns, NsIpStatic *out);
void        ns_ip_static_clear (NsIpStatic *s);
/* whether `a` and `b` (texts of one family) are in the same network of `prefix` bits */
gboolean    ns_ip_same_network (const char *a, const char *b, guint prefix);

/* the address an SSH client types for one link, of the link's `addrs` (texts, either family): its first IPv4 address
 * that is not link-local (169.254/16) or loopback, else ns_ip_pick_v6's. NULL: none worth typing. */
const char *ns_ip_pick_ssh (const char *const *addrs);

