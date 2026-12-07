#include "ns-wired.h"

#include <string.h>
#include <sys/socket.h>

static gboolean
is_wired (NMConnection *conn)
{
  return conn && !g_strcmp0 (nm_connection_get_connection_type (conn), NM_SETTING_WIRED_SETTING_NAME);
}

static NMSettingIPConfig *
ip_setting (NMConnection *conn, gboolean v6)
{
  if (!conn)
    return NULL;
  return v6 ? nm_connection_get_setting_ip6_config (conn) : nm_connection_get_setting_ip4_config (conn);
}

/* a profile without the setting is NetworkManager's default for it: automatic */
static const char *
method_of (NMConnection *conn, gboolean v6)
{
  NMSettingIPConfig *s = ip_setting (conn, v6);
  const char *m = s ? nm_setting_ip_config_get_method (s) : NULL;
  return m ? m : "auto";
}

static char *
join_dns (const char *const *list)
{
  return list ? g_strjoinv (", ", (char **) list) : g_strdup ("");
}

/* the static fields of one family: the profile's own static address, else the adapter's address now */
static void
fill_static (NMSettingIPConfig *s, NMIPConfig *now, gboolean v6, char **address, char **prefix, char **gateway,
             char **dns)
{
  if (s && !g_strcmp0 (nm_setting_ip_config_get_method (s), "manual") && nm_setting_ip_config_get_num_addresses (s)) {
    NMIPAddress *a = nm_setting_ip_config_get_address (s, 0);
    *address = g_strdup (nm_ip_address_get_address (a));
    *prefix = g_strdup_printf ("%u", nm_ip_address_get_prefix (a));
    *gateway = g_strdup (nm_setting_ip_config_get_gateway (s));
    g_autoptr (GPtrArray) list = g_ptr_array_new ();
    for (guint i = 0; i < nm_setting_ip_config_get_num_dns (s); i++)
      g_ptr_array_add (list, (gpointer) nm_setting_ip_config_get_dns (s, i));
    g_ptr_array_add (list, NULL);
    *dns = join_dns ((const char *const *) list->pdata);
    return;
  }
  if (!now)
    return;
  GPtrArray *addrs = nm_ip_config_get_addresses (now);
  NMIPAddress *pick = NULL;
  if (!v6) {
    pick = addrs && addrs->len ? addrs->pdata[0] : NULL;
  } else if (addrs && addrs->len) {
    g_autofree const char **text = g_new0 (const char *, addrs->len + 1);
    for (guint i = 0; i < addrs->len; i++)
      text[i] = nm_ip_address_get_address (addrs->pdata[i]);
    const char *best = ns_ip_pick_v6 (text);
    for (guint i = 0; best && i < addrs->len && !pick; i++)
      if (text[i] == best)
        pick = addrs->pdata[i];
  }
  if (pick) {
    *address = g_strdup (nm_ip_address_get_address (pick));
    *prefix = g_strdup_printf ("%u", nm_ip_address_get_prefix (pick));
  }
  *gateway = g_strdup (nm_ip_config_get_gateway (now));
  *dns = join_dns (nm_ip_config_get_nameservers (now));
}

static void
not_null (char **field)
{
  if (!*field)
    *field = g_strdup ("");
}

NsWired *
ns_wired_read (NMConnection *conn, NMDevice *dev)
{
  NsWired *w = g_new0 (NsWired, 1);
  w->method4 = g_strdup (method_of (conn, FALSE));
  w->method6 = g_strdup (method_of (conn, TRUE));
  /* what the adapter has now is this profile's only while the profile is in use there */
  gboolean in_use = conn && ns_wired_active (conn, dev);
  fill_static (ip_setting (conn, FALSE), in_use ? nm_device_get_ip4_config (dev) : NULL, FALSE, &w->address4,
               &w->prefix4, &w->gateway4, &w->dns4);
  fill_static (ip_setting (conn, TRUE), in_use ? nm_device_get_ip6_config (dev) : NULL, TRUE, &w->address6,
               &w->prefix6, &w->gateway6, &w->dns6);
  char **fields[] = { &w->address4, &w->prefix4, &w->gateway4, &w->dns4, &w->address6, &w->prefix6, &w->gateway6,
                      &w->dns6 };
  for (guint i = 0; i < G_N_ELEMENTS (fields); i++)
    not_null (fields[i]);
  return w;
}

void
ns_wired_free (NsWired *w)
{
  if (!w)
    return;
  g_free (w->method4);
  g_free (w->method6);
  g_free (w->address4);
  g_free (w->prefix4);
  g_free (w->gateway4);
  g_free (w->dns4);
  g_free (w->address6);
  g_free (w->prefix6);
  g_free (w->gateway6);
  g_free (w->dns6);
  g_free (w);
}

/* one family of `copy`: left as it is when its method did not change and is not manual; else the method, and the
 * static address (`st`, for manual) in place of any the profile had */
static gboolean
family_apply (NMConnection *copy, gboolean v6, const char *method, const NsIpStatic *st, const char *before,
              GError **error)
{
  if (!g_strcmp0 (method, before) && g_strcmp0 (method, "manual"))
    return TRUE;
  NMSettingIPConfig *s = ip_setting (copy, v6);
  if (!s) {
    s = NM_SETTING_IP_CONFIG (v6 ? nm_setting_ip6_config_new () : nm_setting_ip4_config_new ());
    nm_connection_add_setting (copy, NM_SETTING (s));
  }
  g_object_set (s, NM_SETTING_IP_CONFIG_METHOD, method, NM_SETTING_IP_CONFIG_GATEWAY, NULL, NULL);
  nm_setting_ip_config_clear_addresses (s);
  nm_setting_ip_config_clear_dns (s);
  if (!st)
    return TRUE;
  NMIPAddress *a = nm_ip_address_new (v6 ? AF_INET6 : AF_INET, st->address, st->prefix, error);
  if (!a)
    return FALSE;
  nm_setting_ip_config_add_address (s, a);
  nm_ip_address_unref (a);
  if (st->gateway)
    g_object_set (s, NM_SETTING_IP_CONFIG_GATEWAY, st->gateway, NULL);
  for (guint i = 0; st->dns[i]; i++)
    nm_setting_ip_config_add_dns (s, st->dns[i]);
  return TRUE;
}

static const char *
permanent_mac (NMDevice *dev)
{
  if (!dev || nm_device_get_device_type (dev) != NM_DEVICE_TYPE_ETHERNET || ns_wired_is_gadget (dev))
    return NULL;
  const char *perm = nm_device_ethernet_get_permanent_hw_address (NM_DEVICE_ETHERNET (dev));
  return perm && *perm ? perm : NULL;
}

/* bound to the adapter's permanent MAC address, if it is bound to nothing yet (no MAC address, no interface name) */
static void
bind_to (NMConnection *copy, NMDevice *dev)
{
  const char *perm = permanent_mac (dev);
  NMSettingConnection *sc = nm_connection_get_setting_connection (copy);
  NMSettingWired *sw = nm_connection_get_setting_wired (copy);
  if (!perm || (sc && nm_setting_connection_get_interface_name (sc)) || (sw && nm_setting_wired_get_mac_address (sw)))
    return;
  if (!sw) {
    sw = NM_SETTING_WIRED (nm_setting_wired_new ());
    nm_connection_add_setting (copy, NM_SETTING (sw));
  }
  g_object_set (sw, NM_SETTING_WIRED_MAC_ADDRESS, perm, NULL);
}

gboolean
ns_wired_apply (const NsWired *w, NMConnection *conn, NMDevice *dev, NsIpProblem *problem, GSocketFamily *family,
                GError **error)
{
  NsIpStatic v4 = { 0 }, v6 = { 0 };
  gboolean manual4 = !g_strcmp0 (w->method4, "manual"), manual6 = !g_strcmp0 (w->method6, "manual");

  *problem = NS_IP_OK;
  if (manual4 && (*problem = ns_ip_static_check (G_SOCKET_FAMILY_IPV4, w->address4, w->prefix4, w->gateway4, w->dns4,
                                                 &v4))) {
    *family = G_SOCKET_FAMILY_IPV4;
    return FALSE;
  }
  if (manual6 && (*problem = ns_ip_static_check (G_SOCKET_FAMILY_IPV6, w->address6, w->prefix6, w->gateway6, w->dns6,
                                                 &v6))) {
    ns_ip_static_clear (&v4);
    *family = G_SOCKET_FAMILY_IPV6;
    return FALSE;
  }
  g_autoptr (NMConnection) copy = nm_simple_connection_new_clone (conn);
  gboolean ok = family_apply (copy, FALSE, w->method4, manual4 ? &v4 : NULL, method_of (conn, FALSE), error) &&
                family_apply (copy, TRUE, w->method6, manual6 ? &v6 : NULL, method_of (conn, TRUE), error);
  ns_ip_static_clear (&v4);
  ns_ip_static_clear (&v6);
  if (!ok)
    return FALSE;
  bind_to (copy, dev);
  if (!nm_connection_normalize (copy, NULL, NULL, error))
    return FALSE;
  nm_connection_replace_settings_from_connection (conn, copy);
  return TRUE;
}

NMConnection *
ns_wired_new_profile (const NsWired *w, NMDevice *dev, NsIpProblem *problem, GSocketFamily *family, GError **error)
{
  NMConnection *conn = nm_simple_connection_new ();
  g_autofree char *uuid = nm_utils_uuid_generate ();
  NMSetting *s = nm_setting_connection_new ();
  g_object_set (s, NM_SETTING_CONNECTION_ID, "Ethernet", NM_SETTING_CONNECTION_UUID, uuid,
                NM_SETTING_CONNECTION_TYPE, NM_SETTING_WIRED_SETTING_NAME, NM_SETTING_CONNECTION_AUTOCONNECT, TRUE,
                NULL);
  nm_connection_add_setting (conn, s);
  nm_connection_add_setting (conn, nm_setting_wired_new ());
  s = nm_setting_ip4_config_new ();
  g_object_set (s, NM_SETTING_IP_CONFIG_METHOD, NM_SETTING_IP4_CONFIG_METHOD_AUTO, NULL);
  nm_connection_add_setting (conn, s);
  s = nm_setting_ip6_config_new ();
  g_object_set (s, NM_SETTING_IP_CONFIG_METHOD, NM_SETTING_IP6_CONFIG_METHOD_AUTO, NULL);
  nm_connection_add_setting (conn, s);
  if (!ns_wired_apply (w, conn, dev, problem, family, error))
    g_clear_object (&conn);
  return conn;
}

gboolean
ns_wired_gadget_kind (const char *driver, const char *uevent)
{
  /* the driver NetworkManager names: the legacy g_ether module's, or configfs's gadget driver, "configfs-gadget" or,
   * on newer kernels, "configfs-gadget.<the gadget's name>" (the S20 FE's configfs-gadget.g1) */
  if (driver && (!g_strcmp0 (driver, "g_ether") || g_str_has_prefix (driver, "configfs-gadget")))
    return TRUE;
  /* every u_ether function (ECM, NCM, RNDIS, EEM, subset) marks its net device DEVTYPE=gadget, whatever the driver */
  if (!uevent)
    return FALSE;
  g_auto (GStrv) lines = g_strsplit (uevent, "\n", -1);
  for (guint i = 0; lines[i]; i++) {
    if (!g_strcmp0 (lines[i], "DEVTYPE=gadget"))
      return TRUE;
  }
  return FALSE;
}

gboolean
ns_wired_is_gadget (NMDevice *dev)
{
  if (!dev)
    return FALSE;
  if (ns_wired_gadget_kind (nm_device_get_driver (dev), NULL))
    return TRUE;
  const char *iface = nm_device_get_iface (dev);
  if (!iface || !*iface || strchr (iface, '/'))
    return FALSE;
  g_autofree char *path = g_build_filename ("/sys/class/net", iface, "uevent", NULL);
  g_autofree char *uevent = NULL;
  return g_file_get_contents (path, &uevent, NULL, NULL) && ns_wired_gadget_kind (NULL, uevent);
}

static int
adapter_rank (NMDevice *dev)
{
  NMDeviceState st = nm_device_get_state (dev);
  if (st == NM_DEVICE_STATE_ACTIVATED)
    return 3;
  if (st > NM_DEVICE_STATE_DISCONNECTED && st < NM_DEVICE_STATE_ACTIVATED)
    return 2;
  return st >= NM_DEVICE_STATE_DISCONNECTED ? 1 : 0;   /* a cable in, or none (unavailable) */
}

NMDevice *
ns_wired_adapter (NMClient *client)
{
  const GPtrArray *devs = nm_client_get_devices (client);
  NMDevice *best = NULL;
  int best_rank = -1;
  for (guint i = 0; i < devs->len; i++) {
    NMDevice *dev = devs->pdata[i];
    if (nm_device_get_device_type (dev) != NM_DEVICE_TYPE_ETHERNET || ns_wired_is_gadget (dev) ||
        !nm_device_get_managed (dev))
      continue;
    int r = adapter_rank (dev);
    if (r > best_rank) {
      best = dev;
      best_rank = r;
    }
  }
  return best;
}

static gboolean
bound_to (NMConnection *conn, NMDevice *dev)
{
  NMSettingConnection *sc = nm_connection_get_setting_connection (conn);
  const char *ifname = sc ? nm_setting_connection_get_interface_name (sc) : NULL;
  if (ifname)
    return !g_strcmp0 (ifname, nm_device_get_iface (dev));
  NMSettingWired *sw = nm_connection_get_setting_wired (conn);
  const char *mac = sw ? nm_setting_wired_get_mac_address (sw) : NULL;
  const char *perm = permanent_mac (dev);
  return mac && perm && nm_utils_hwaddr_matches (mac, -1, perm, -1);
}

static guint64
timestamp (NMConnection *conn)
{
  NMSettingConnection *sc = nm_connection_get_setting_connection (conn);
  return sc ? nm_setting_connection_get_timestamp (sc) : 0;
}

NMRemoteConnection *
ns_wired_profile (NMClient *client, NMDevice *dev)
{
  NMActiveConnection *ac = nm_device_get_active_connection (dev);
  NMRemoteConnection *cur = ac ? nm_active_connection_get_connection (ac) : NULL;
  if (is_wired (NM_CONNECTION (cur)))
    return cur;
  const GPtrArray *all = nm_client_get_connections (client);
  NMRemoteConnection *bound = NULL, *last = NULL;
  for (guint i = 0; i < all->len; i++) {
    NMConnection *conn = all->pdata[i];
    if (!is_wired (conn) || !nm_device_connection_compatible (dev, conn, NULL))
      continue;
    if (bound_to (conn, dev)) {
      if (!bound)
        bound = all->pdata[i];
    } else if (!last || timestamp (conn) > timestamp (NM_CONNECTION (last))) {
      last = all->pdata[i];
    }
  }
  return bound ? bound : last;
}

NMDevice *
ns_wired_device (NMClient *client, NMConnection *conn)
{
  const GPtrArray *acs = nm_client_get_active_connections (client);
  for (guint i = 0; i < acs->len; i++) {
    const GPtrArray *devs = nm_active_connection_get_devices (acs->pdata[i]);
    if ((NMConnection *) nm_active_connection_get_connection (acs->pdata[i]) == conn && devs->len)
      return devs->pdata[0];
  }
  const GPtrArray *devs = nm_client_get_devices (client);
  NMDevice *mine = NULL;
  for (guint i = 0; i < devs->len; i++) {
    NMDevice *dev = devs->pdata[i];
    if (!NM_IS_DEVICE_ETHERNET (dev) || !nm_device_connection_compatible (dev, conn, NULL))
      continue;
    if (bound_to (conn, dev))
      return dev;
    /* an unbound profile is the one of the device whose profile it is now: an adapter before the USB port */
    if ((NMConnection *) ns_wired_profile (client, dev) == conn && (!mine || ns_wired_is_gadget (mine)))
      mine = dev;
  }
  return mine;
}

NMActiveConnection *
ns_wired_active (NMConnection *conn, NMDevice *dev)
{
  NMActiveConnection *ac = dev && conn ? nm_device_get_active_connection (dev) : NULL;
  if (!ac || (NMConnection *) nm_active_connection_get_connection (ac) != conn)
    return NULL;
  NMActiveConnectionState st = nm_active_connection_get_state (ac);
  return st == NM_ACTIVE_CONNECTION_STATE_ACTIVATING || st == NM_ACTIVE_CONNECTION_STATE_ACTIVATED ? ac : NULL;
}

/* ---- saving ---- */

typedef struct {
  NMClient           *client;
  NMRemoteConnection *conn;
  NMDevice           *dev;
  gboolean            again;   /* it was in use on dev: activated there again once saved */
} Save;

static void
save_free (Save *s)
{
  g_clear_object (&s->client);
  g_clear_object (&s->conn);
  g_clear_object (&s->dev);
  g_free (s);
}

static void
reactivated (GObject *src, GAsyncResult *res, gpointer task)
{
  g_autoptr (GError) err = NULL;
  g_autoptr (NMActiveConnection) ac = nm_client_activate_connection_finish (NM_CLIENT (src), res, &err);
  if (ac)
    g_task_return_boolean (task, TRUE);
  else
    g_task_return_error (task, g_steal_pointer (&err));
  g_object_unref (task);
}

static void
committed (GObject *src, GAsyncResult *res, gpointer task)
{
  Save *s = g_task_get_task_data (task);
  g_autoptr (GError) err = NULL;
  if (!nm_remote_connection_commit_changes_finish (NM_REMOTE_CONNECTION (src), res, &err)) {
    g_task_return_error (task, g_steal_pointer (&err));
    g_object_unref (task);
    return;
  }
  if (!s->again) {
    g_task_return_boolean (task, TRUE);
    g_object_unref (task);
    return;
  }
  nm_client_activate_connection_async (s->client, NM_CONNECTION (s->conn), s->dev, NULL, g_task_get_cancellable (task),
                                       reactivated, task);
}

void
ns_wired_save_async (NMClient *client, NMRemoteConnection *conn, NMDevice *dev, GCancellable *cancellable,
                     GAsyncReadyCallback done, gpointer data)
{
  GTask *task = g_task_new (client, cancellable, done, data);
  Save *s = g_new0 (Save, 1);
  s->client = g_object_ref (client);
  s->conn = g_object_ref (conn);
  s->dev = dev ? g_object_ref (dev) : NULL;
  s->again = ns_wired_active (NM_CONNECTION (conn), dev) != NULL;
  g_task_set_task_data (task, s, (GDestroyNotify) save_free);
  nm_remote_connection_commit_changes_async (conn, TRUE, cancellable, committed, task);
}

static void
added_activated (GObject *src, GAsyncResult *res, gpointer task)
{
  g_autoptr (GError) err = NULL;
  g_autoptr (NMActiveConnection) ac = nm_client_add_and_activate_connection_finish (NM_CLIENT (src), res, &err);
  if (ac)
    g_task_return_boolean (task, TRUE);
  else
    g_task_return_error (task, g_steal_pointer (&err));
  g_object_unref (task);
}

static void
added (GObject *src, GAsyncResult *res, gpointer task)
{
  g_autoptr (GError) err = NULL;
  g_autoptr (NMRemoteConnection) conn = nm_client_add_connection_finish (NM_CLIENT (src), res, &err);
  if (conn)
    g_task_return_boolean (task, TRUE);
  else
    g_task_return_error (task, g_steal_pointer (&err));
  g_object_unref (task);
}

void
ns_wired_add_async (NMClient *client, NMConnection *conn, NMDevice *dev, GCancellable *cancellable,
                    GAsyncReadyCallback done, gpointer data)
{
  GTask *task = g_task_new (client, cancellable, done, data);
  /* a cable in (disconnected or further): it can be activated now; else it waits for one, saved */
  if (dev && nm_device_get_state (dev) >= NM_DEVICE_STATE_DISCONNECTED)
    nm_client_add_and_activate_connection_async (client, conn, dev, NULL, cancellable, added_activated, task);
  else
    nm_client_add_connection_async (client, conn, TRUE, cancellable, added, task);
}

gboolean
ns_wired_save_finish (GAsyncResult *res, GError **error)
{
  return g_task_propagate_boolean (G_TASK (res), error);
}
