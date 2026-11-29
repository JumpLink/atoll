#!/usr/bin/python3
# keyring-check.py: what keyring-rekey.sh asks of the gnome-keyring it runs (the login keyring over the Secret
# Service, and gnome-keyring's own interface for its password):
#   add LABEL VALUE     a secret in the login keyring
#   value LABEL         prints that secret's value (the keyring unlocked first, if it is not)
#   opens-with PW       exit 0 when the login keyring, locked, unlocks with PW; 1 when it does not
#   lock                the login keyring locked
import sys

import gi
gi.require_version("Gio", "2.0")
from gi.repository import Gio, GLib

BUS, SERVICE = "org.freedesktop.secrets", "/org/freedesktop/secrets"
LOGIN = SERVICE + "/collection/login"
GNOME = "org.gnome.keyring.InternalUnsupportedGuiltRiddenInterface"
bus = Gio.bus_get_sync(Gio.BusType.SESSION)


def call(path, iface, method, args=None):
    return bus.call_sync(BUS, path, iface, method, args, None, Gio.DBusCallFlags.NONE, -1, None).unpack()


session = call(SERVICE, "org.freedesktop.Secret.Service", "OpenSession",
               GLib.Variant("(sv)", ("plain", GLib.Variant("s", ""))))[1]
secret = lambda value: GLib.Variant("(oayays)", (session, b"", value, "text/plain"))


def lock():
    call(SERVICE, "org.freedesktop.Secret.Service", "Lock", GLib.Variant("(ao)", ([LOGIN],)))


def unlock(password):
    call(SERVICE, GNOME, "UnlockWithMasterPassword", GLib.Variant.new_tuple(GLib.Variant("o", LOGIN), secret(password)))


cmd = sys.argv[1]
if cmd == "add":
    props = {"org.freedesktop.Secret.Item.Label": GLib.Variant("s", sys.argv[2]),
             "org.freedesktop.Secret.Item.Attributes": GLib.Variant("a{ss}", {"test": sys.argv[2]})}
    call(LOGIN, "org.freedesktop.Secret.Collection", "CreateItem",
         GLib.Variant.new_tuple(GLib.Variant("a{sv}", props), secret(sys.argv[3].encode()), GLib.Variant("b", True)))
elif cmd == "value":
    items = call(SERVICE, "org.freedesktop.Secret.Service", "SearchItems",
                 GLib.Variant("(a{ss})", ({"test": sys.argv[2]},)))
    found = items[0] + items[1]
    values = call(SERVICE, "org.freedesktop.Secret.Service", "GetSecrets", GLib.Variant("(aoo)", (found, session)))[0]
    print(bytes(values[found[0]][2]).decode() if found else "")
elif cmd == "opens-with":
    lock()
    try:
        unlock(sys.argv[2].encode())
    except GLib.Error:
        sys.exit(1)
elif cmd == "lock":
    lock()
