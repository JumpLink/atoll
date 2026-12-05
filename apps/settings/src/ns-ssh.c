/* Network and internet's SSH row: OpenSSH's server on or off, and, while it is on, a row under it for each link the
 * device is on, with the link's icon and the address to log in at: Wi-Fi, an Ethernet adapter (LAN) and the USB port
 * to a computer (shown while a computer is connected to it, the address a computer at the other end of the cable
 * reaches the device at).
 *
 * The switch shows what systemd says: on while ssh.service runs (or ssh.socket listens for it), whoever turned it on.
 * It follows systemd's changes (PropertiesChanged of both units, after Subscribe). Flipping it runs vibeos-ssh on or
 * off through pkexec (src/vibeos-ssh.c, data/org.vibeos.ssh.policy.in): on asks for the screen lock's PIN or pattern
 * (the shell's prompt; with Swipe nothing, as an install), off asks for nothing. A prompt dismissed puts the switch
 * back.
 *
 * The addresses come from NetworkManager (its devices' current IPv4 and IPv6 settings, ns_ip_pick_ssh's pick of
 * each: an IPv4 address, else a global IPv6 one), and follow its changes; they are shown on the rows only, never
 * logged. A row without an OpenSSH server (no ssh.service) is hidden. The SSH row is the last of its card: the
 * address rows go after it. */
#include "ns-ssh.h"

#include "ns-ip.h"
#include "ns-net.h"
#include "ns-wired.h"

#include <glib/gi18n.h>

#define SD      "org.freedesktop.systemd1"
#define SD_PATH "/org/freedesktop/systemd1"
#define UNIT    SD ".Unit"

/* polkit's messages for the shell's prompt (data/org.vibeos.ssh.policy.in), here for xgettext: polkitd reads them
 * from Settings' translations */
static const char *const policy_strings[] G_GNUC_UNUSED = {
  N_("Turn on SSH"),
  N_("Turning on SSH lets anyone who knows your password log in to this device over the network"),
  N_("Turn off SSH"),
  N_("Turning off SSH requires authentication"),
};

enum { SERVICE, SOCKET, UNITS };
static const char *const unit_names[UNITS] = { "ssh.service", "ssh.socket" };

typedef struct {
  GtkWidget       *row, *sw, *group;
  GPtrArray       *links;         /* the address rows under the row */
  char            *shown;         /* what they show: a line of the link's icon and the address each */
  GDBusConnection *bus;
  GCancellable    *cancel;
  char            *path[UNITS];
  guint            sub[UNITS];
  gboolean         known[UNITS], found[UNITS], active[UNITS];
  gboolean         busy;          /* vibeos-ssh runs */
  char            *error;         /* what the last try said, until systemd's state changes */
  GPtrArray       *watched;       /* the NetworkManager objects whose changes change the addresses */
  guint            later;
} Ssh;

static void ssh_show (Ssh *s);

static void
unwatch (Ssh *s)
{
  for (guint i = 0; i < s->watched->len; i++)
    g_signal_handlers_disconnect_by_data (s->watched->pdata[i], s);
  g_ptr_array_set_size (s->watched, 0);
}

static void
ssh_free (Ssh *s)
{
  g_cancellable_cancel (s->cancel);
  g_clear_object (&s->cancel);
  for (int i = 0; i < UNITS; i++) {
    if (s->sub[i])
      g_dbus_connection_signal_unsubscribe (s->bus, s->sub[i]);
    g_free (s->path[i]);
  }
  g_clear_object (&s->bus);
  unwatch (s);
  g_ptr_array_unref (s->watched);
  NMClient *client = ns_net_client ();
  if (client)
    g_signal_handlers_disconnect_by_data (client, s);
  g_clear_handle_id (&s->later, g_source_remove);
  g_ptr_array_unref (s->links);
  g_free (s->shown);
  g_free (s->error);
  g_free (s);
}

/* ---- where to log in ---- */

/* the link's name, which a screen reader says with its address, and its icon; NULL: not a link a login comes in on */
static const char *
link_name (NMDevice *dev, const char **icon)
{
  switch (nm_device_get_device_type (dev)) {
  case NM_DEVICE_TYPE_WIFI:
    *icon = "network-wireless-symbolic";
    return _("Wi-Fi");
  case NM_DEVICE_TYPE_ETHERNET:
    if (ns_wired_is_gadget (dev)) {
      /* the computer at the cable's other end */
      *icon = "computer-symbolic";
      /* TRANSLATORS: where an SSH login comes in: this device's USB port, connected to a computer */
      return _("USB");
    }
    *icon = "network-wired-symbolic";
    /* TRANSLATORS: where an SSH login comes in: an Ethernet adapter (a USB-C hub's) */
    return _("LAN");
  default:
    return NULL;
  }
}

static void
add_addresses (const char **list, guint *n, NMIPConfig *ip)
{
  GPtrArray *addrs = ip ? nm_ip_config_get_addresses (ip) : NULL;
  for (guint i = 0; addrs && i < addrs->len && *n < 63; i++)
    list[(*n)++] = nm_ip_address_get_address (addrs->pdata[i]);
}

static gboolean
ssh_later_run (gpointer data)
{
  Ssh *s = data;
  s->later = 0;
  ssh_show (s);
  return G_SOURCE_REMOVE;
}

/* NetworkManager changed something: the row again in a moment (one change comes as several signals) */
static void
ssh_later (Ssh *s)
{
  if (!s->later)
    s->later = g_timeout_add (250, ssh_later_run, s);
}

static void
watch (Ssh *s, gpointer obj, const char *const *signals)
{
  for (guint i = 0; signals[i]; i++)
    g_signal_connect_swapped (obj, signals[i], G_CALLBACK (ssh_later), s);
  g_ptr_array_add (s->watched, g_object_ref (obj));
}

/* "icon\taddress\tname" lines, one per link with an address; NULL: none */
static char *
logins (Ssh *s)
{
  NMClient *client = ns_net_client ();
  unwatch (s);
  if (!client || !nm_client_get_nm_running (client))
    return NULL;
  const char *const dev_signals[] = { "notify::ip4-config", "notify::ip6-config", "state-changed", NULL };
  const char *const ip_signals[] = { "notify::addresses", NULL };
  g_autoptr (GString) text = g_string_new (NULL);
  const GPtrArray *devs = nm_client_get_devices (client);
  for (guint i = 0; i < devs->len; i++) {
    NMDevice *dev = devs->pdata[i];
    const char *icon = NULL, *name = link_name (dev, &icon);
    if (!name)
      continue;
    watch (s, dev, dev_signals);
    NMIPConfig *ip4 = nm_device_get_ip4_config (dev), *ip6 = nm_device_get_ip6_config (dev);
    if (ip4)
      watch (s, ip4, ip_signals);
    if (ip6)
      watch (s, ip6, ip_signals);
    if (nm_device_get_state (dev) != NM_DEVICE_STATE_ACTIVATED)
      continue;
    const char *list[64] = { NULL };
    guint n = 0;
    add_addresses (list, &n, ip4);
    add_addresses (list, &n, ip6);
    const char *addr = ns_ip_pick_ssh (list);
    if (!addr)
      continue;
    g_string_append_printf (text, "%s\t%s\t%s\n", icon, addr, name);
  }
  return text->len ? g_strdup (text->str) : NULL;
}

/* the address rows for `lines` (logins'), or none for NULL; made again only when what they show changes */
static void
show_links (Ssh *s, const char *lines)
{
  if (!g_strcmp0 (lines, s->shown))
    return;
  g_free (s->shown);
  s->shown = g_strdup (lines);
  for (guint i = 0; i < s->links->len; i++)
    vibeos_card_list_remove (VIBEOS_CARD_LIST (s->group), s->links->pdata[i]);
  g_ptr_array_set_size (s->links, 0);
  g_auto (GStrv) each = lines ? g_strsplit (lines, "\n", -1) : NULL;
  for (guint i = 0; each && each[i]; i++) {
    g_auto (GStrv) f = g_strsplit (each[i], "\t", 3);
    if (g_strv_length (f) < 3)
      continue;
    GtkWidget *row = ns_row (s->group, f[0], f[1], NULL);
    gtk_accessible_update_property (GTK_ACCESSIBLE (row), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, f[2], -1);
    g_ptr_array_add (s->links, row);
  }
}

/* ---- the row ---- */

static gboolean
is_on (Ssh *s)
{
  return s->active[SERVICE] || s->active[SOCKET];
}

static void
ssh_show (Ssh *s)
{
  /* nothing to show until systemd has said whether there is a server at all */
  gtk_widget_set_visible (s->row, s->known[SERVICE] && s->found[SERVICE]);
  if (!s->known[SERVICE] || !s->found[SERVICE]) {
    show_links (s, NULL);
    return;
  }
  gtk_widget_set_sensitive (s->row, !s->busy);
  if (!s->busy)
    ns_switch_quiet (s->sw, is_on (s));
  g_autofree char *where = NULL;
  const char *sub = NULL;
  if (s->busy)
    sub = ns_switch_get_active (s->sw) ? _("Turning on…") : _("Turning off…");
  else if (s->error)
    sub = s->error;
  else if (!is_on (s))
    sub = _("Off");
  else if (!(where = logins (s)))
    /* TRANSLATORS: SSH is on, and the device is on no network a login could come from */
    sub = _("On · Not connected");
  /* on, on a network: the switch says it is on, the rows under it where */
  ns_row_set_subtitle (s->row, sub);
  show_links (s, where);
}

static void
unit_state (Ssh *s, int i, GVariant *props)
{
  const char *load = NULL, *active = NULL;
  g_variant_lookup (props, "LoadState", "&s", &load);
  g_variant_lookup (props, "ActiveState", "&s", &active);
  if (load)
    s->found[i] = g_strcmp0 (load, "not-found") != 0;
  if (active)
    s->active[i] = !g_strcmp0 (active, "active") || !g_strcmp0 (active, "activating") ||
                   !g_strcmp0 (active, "reloading");
  s->known[i] = TRUE;
}

typedef struct {
  Ssh *s;
  int  unit;
} Ask;

static void
got_props (GObject *src, GAsyncResult *res, gpointer data)
{
  g_autofree Ask *ask = data;
  g_autoptr (GError) err = NULL;
  g_autoptr (GVariant) v = g_dbus_connection_call_finish (G_DBUS_CONNECTION (src), res, &err);
  if (!v) {
    if (g_error_matches (err, G_IO_ERROR, G_IO_ERROR_CANCELLED))
      return;
    /* systemd did not answer: no server to show */
    ask->s->known[ask->unit] = TRUE;
    ask->s->found[ask->unit] = FALSE;
  } else {
    g_autoptr (GVariant) props = g_variant_get_child_value (v, 0);
    unit_state (ask->s, ask->unit, props);
  }
  ssh_show (ask->s);
}

static void
ask_props (Ssh *s, int i)
{
  Ask *ask = g_new0 (Ask, 1);
  ask->s = s;
  ask->unit = i;
  g_dbus_connection_call (s->bus, SD, s->path[i], "org.freedesktop.DBus.Properties", "GetAll",
                          g_variant_new ("(s)", UNIT), G_VARIANT_TYPE ("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 5000,
                          s->cancel, got_props, ask);
}

static void
unit_changed (GDBusConnection *bus, const char *sender, const char *path, const char *iface, const char *signal,
              GVariant *params, gpointer data)
{
  Ssh *s = data;
  const char *which;
  g_autoptr (GVariant) changed = NULL;
  if (!g_variant_is_of_type (params, G_VARIANT_TYPE ("(sa{sv}as)")))
    return;
  g_variant_get (params, "(&s@a{sv}^a&s)", &which, &changed, NULL);
  if (g_strcmp0 (which, UNIT))
    return;
  for (int i = 0; i < UNITS; i++)
    if (!g_strcmp0 (path, s->path[i])) {
      unit_state (s, i, changed);
      /* systemd's own word replaces what the last try said */
      g_clear_pointer (&s->error, g_free);
      ssh_show (s);
    }
}

static void
got_path (GObject *src, GAsyncResult *res, gpointer data)
{
  g_autofree Ask *ask = data;
  g_autoptr (GError) err = NULL;
  g_autoptr (GVariant) v = g_dbus_connection_call_finish (G_DBUS_CONNECTION (src), res, &err);
  if (!v && g_error_matches (err, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  Ssh *s = ask->s;
  int i = ask->unit;
  if (!v) {
    s->known[i] = TRUE;
    s->found[i] = FALSE;
    ssh_show (s);
    return;
  }
  g_variant_get (v, "(o)", &s->path[i]);
  s->sub[i] = g_dbus_connection_signal_subscribe (s->bus, SD, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                                                  s->path[i], NULL, G_DBUS_SIGNAL_FLAGS_NONE, unit_changed, s, NULL);
  ask_props (s, i);
}

static void
got_bus (GObject *src, GAsyncResult *res, gpointer data)
{
  Ssh *s = data;
  g_autoptr (GError) err = NULL;
  GDBusConnection *bus = g_bus_get_finish (res, &err);
  if (!bus) {
    if (!g_error_matches (err, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
      s->known[SERVICE] = TRUE;
      ssh_show (s);
    }
    return;
  }
  s->bus = bus;
  /* systemd sends a unit's changes only to a bus that asked for them */
  g_dbus_connection_call (bus, SD, SD_PATH, SD ".Manager", "Subscribe", NULL, NULL, G_DBUS_CALL_FLAGS_NONE, 5000,
                          s->cancel, NULL, NULL);
  for (int i = 0; i < UNITS; i++) {
    Ask *ask = g_new0 (Ask, 1);
    ask->s = s;
    ask->unit = i;
    /* LoadUnit, not GetUnit: a unit nothing has started yet is not loaded */
    g_dbus_connection_call (bus, SD, SD_PATH, SD ".Manager", "LoadUnit", g_variant_new ("(s)", unit_names[i]),
                            G_VARIANT_TYPE ("(o)"), G_DBUS_CALL_FLAGS_NONE, 5000, s->cancel, got_path, ask);
  }
}

/* ---- switching ---- */

static void
helper_done (GObject *src, GAsyncResult *res, gpointer data)
{
  g_autoptr (GError) err = NULL;
  g_autofree char *out = NULL, *err_text = NULL;
  gboolean ran = g_subprocess_communicate_utf8_finish (G_SUBPROCESS (src), res, &out, &err_text, &err);
  if (!ran && g_error_matches (err, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  Ssh *s = data;
  gboolean on = ns_switch_get_active (s->sw);
  int status = ran && g_subprocess_get_if_exited (G_SUBPROCESS (src)) ? g_subprocess_get_exit_status (G_SUBPROCESS (src))
                                                                      : -1;
  s->busy = FALSE;
  g_clear_pointer (&s->error, g_free);
  /* 0 done; 126, 127 the prompt dismissed or polkit said no: as it was, nothing to say. Anything else is said on the
   * row, with vibeos-ssh's own words (systemd's), until systemd's state changes. */
  if (status == 0) {
    /* done: what systemd says now, which its signals may not have brought yet */
    s->active[SERVICE] = on;
    if (!on)
      s->active[SOCKET] = FALSE;
    for (int i = 0; i < UNITS; i++)
      if (s->path[i])
        ask_props (s, i);
  } else if (status != 126 && status != 127) {
    const char *what = on ? _("Could not turn it on") : _("Could not turn it off");
    g_autofree char *why = err_text ? g_strstrip (g_strdup (err_text)) : NULL;
    s->error = why && *why ? g_strdup_printf ("%s: %s", what, why) : g_strdup (what);
  }
  ssh_show (s);
}

static void
ssh_switched (GtkWidget *sw, GParamSpec *ps, gpointer data)
{
  Ssh *s = data;
  if (ns_switch_syncing (sw) || s->busy)
    return;
  gboolean on = ns_switch_get_active (sw);
  const char *argv[] = { "pkexec", NS_SSH, on ? "on" : "off", NULL };
  g_autoptr (GError) err = NULL;
  g_autoptr (GSubprocess) p = g_subprocess_newv (argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE,
                                                 &err);
  g_clear_pointer (&s->error, g_free);
  if (!p) {
    /* no pkexec: nothing changed */
    s->error = g_strdup_printf ("%s: %s", on ? _("Could not turn it on") : _("Could not turn it off"), err->message);
    ssh_show (s);
    return;
  }
  s->busy = TRUE;
  ssh_show (s);
  g_subprocess_communicate_utf8_async (p, NULL, s->cancel, helper_done, s);
}

/* NetworkManager is there: its devices' changes change the addresses */
static void
ssh_client (NsPage *page)
{
  GtkWidget *row = g_object_get_data (G_OBJECT (page), "ns-ssh-row");
  Ssh *s = row ? g_object_get_data (G_OBJECT (row), "ns-ssh") : NULL;
  NMClient *client = ns_net_client ();
  if (!s || !client)
    return;
  const char *const signals[] = { "device-added", "device-removed", "notify::nm-running", NULL };
  for (guint i = 0; signals[i]; i++)
    g_signal_connect_swapped (client, signals[i], G_CALLBACK (ssh_later), s);
  ssh_show (s);
}

void
ns_ssh_row (NsPage *page, GtkWidget *group)
{
  Ssh *s = g_new0 (Ssh, 1);
  s->watched = g_ptr_array_new_with_free_func (g_object_unref);
  s->links = g_ptr_array_new ();
  s->cancel = g_cancellable_new ();
  s->group = group;
  s->row = ns_row (group, "utilities-terminal-symbolic", "SSH", _("Off"));
  s->sw = ns_row_add_switch (s->row, FALSE);
  gtk_widget_set_visible (s->row, FALSE);
  g_signal_connect (s->sw, "notify::active", G_CALLBACK (ssh_switched), s);
  /* the row's: it ends with the row, which the page keeps until its own end (ssh_client finds it there) */
  g_object_set_data_full (G_OBJECT (s->row), "ns-ssh", s, (GDestroyNotify) ssh_free);
  g_object_set_data_full (G_OBJECT (page), "ns-ssh-row", g_object_ref (s->row), g_object_unref);
  g_bus_get (G_BUS_TYPE_SYSTEM, s->cancel, got_bus, s);
  ns_net_with_client (page, ssh_client);
}
