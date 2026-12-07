/* A wired network's profile, as Network and VPN's details page edits it: the NetworkManager connection of an
 * Ethernet adapter (a USB-C hub's) or of the USB port, its IPv4 (DHCP or static) and IPv6 (automatic, manual or off).
 * libnm and GLib only, so the tests run it against a stand-in NetworkManager (tests/wired.sh).
 *
 * One profile per adapter, bound by the adapter's permanent MAC address (802-3-ethernet.mac-address), the way
 * NetworkManager matches it whatever the interface is called: a profile saved on this page is bound to the adapter
 * it was saved for, if it was bound to none, and another adapter gets a profile of its own (NetworkManager's
 * "Wired connection 2", DHCP) instead of this one's static address. An adapter without a permanent address (one that
 * makes up a new one each time) leaves its profile unbound: a binding would not find it again. */
#pragma once

#include <NetworkManager.h>

#include "ns-ip.h"

typedef struct {
  /* NetworkManager's ipv4.method and ipv6.method: "auto", "manual" (and for IPv6 "disabled"), or the profile's own
   * other method ("shared", "link-local", "ignore", ...), kept as it is */
  char *method4, *method6;
  /* the static fields, as typed: the profile's own static address, or what the adapter has now (DHCP's, the
   * router's), so that Static starts from the network's values */
  char *address4, *prefix4, *gateway4, *dns4;
  char *address6, *prefix6, *gateway6, *dns6;
} NsWired;

/* `conn` (NULL: a new profile) and the device it is for (NULL: none present) */
NsWired  *ns_wired_read (NMConnection *conn, NMDevice *dev);
void      ns_wired_free (NsWired *w);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (NsWired, ns_wired_free)

/* `w` into `conn`, all or nothing: a copy of `conn` is changed and checked (ns_ip_static_check for each static
 * family, then NetworkManager's own rules), and only a copy that passes replaces `conn`'s settings. A family whose
 * method did not change and is not manual is left exactly as it was (its DNS servers, its options). The profile is
 * bound to `dev`'s permanent MAC address if it is bound to nothing yet. FALSE: `*problem` says what is wrong with a
 * static address and `*family` which one, or `error` (NetworkManager's rules) is set; `conn` is unchanged. */
gboolean  ns_wired_apply (const NsWired *w, NMConnection *conn, NMDevice *dev, NsIpProblem *problem,
                          GSocketFamily *family, GError **error);

/* a new profile for `dev`, bound to it, with `w` in it: ns_wired_apply's answers */
NMConnection *ns_wired_new_profile (const NsWired *w, NMDevice *dev, NsIpProblem *problem, GSocketFamily *family,
                                    GError **error);

/* the USB port as a network to a computer (u_ether: ECM, NCM, RNDIS), not an adapter */
gboolean  ns_wired_is_gadget (NMDevice *dev);
/* the same from the driver NetworkManager names for it and its net device's uevent (either may be NULL) */
gboolean  ns_wired_gadget_kind (const char *driver, const char *uevent);
/* the Ethernet adapter that is there (not the USB port, not one NetworkManager leaves alone): the one connected
 * first, then one with a cable in, then any. NULL: none. */
NMDevice *ns_wired_adapter (NMClient *client);
/* the profile `dev` uses: the one active on it, else one bound to it, else the one used last of those it can take */
NMRemoteConnection *ns_wired_profile (NMClient *client, NMDevice *dev);
/* the device `conn` is for: the one it is active on, else one it is available on, else NULL (no adapter it fits) */
NMDevice *ns_wired_device (NMClient *client, NMConnection *conn);
/* the active connection of `conn` on `dev` (connecting or connected), or NULL */
NMActiveConnection *ns_wired_active (NMConnection *conn, NMDevice *dev);

/* commits `conn` (its settings changed by ns_wired_apply) to disk, then, if it was active on `dev`, activates it
 * there again so that the change applies */
void      ns_wired_save_async (NMClient *client, NMRemoteConnection *conn, NMDevice *dev, GCancellable *cancellable,
                               GAsyncReadyCallback done, gpointer data);
/* adds `conn` (ns_wired_new_profile's) for good and, if `dev` can take it now, activates it there */
void      ns_wired_add_async (NMClient *client, NMConnection *conn, NMDevice *dev, GCancellable *cancellable,
                              GAsyncReadyCallback done, gpointer data);
gboolean  ns_wired_save_finish (GAsyncResult *res, GError **error);
