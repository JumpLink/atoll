#!/usr/bin/python3
# vibeos-clock-alarms' alarm sound, through PlaySound (the picker's preview, which plays what an alarm without a sound
# of its own rings): the default-alarm-ringtone key read at each sound, the default (Hassium, from vibeos-sounds), a
# sound chosen that is not there (the default instead), one that does not play (the default, then the Clock's own
# alarm_expire), and Silent. There is no sound server (PULSE_SERVER names none), so every sound fails to play and each
# step shows in the service's log. Buses as test-service-gst-hang.py has them; the data dirs are the test's own.
#
# usage: test-alarm-sound.py BUILD_DIR SOURCE_DIR
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import time

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('clock_test', os.path.join(here, 'test-service-gst-hang.py'))
base = importlib.util.module_from_spec(spec)
spec.loader.exec_module(base)
check = base.check

from gi.repository import Gio, GLib  # noqa: E402  (after the base, which loads it)

# PlaySound and StopSound: the app's interface, on the service's name
APP_PATH, APP_IFACE = '/vibeos/Clock/App', 'vibeos.Clock.App'


def app_call(bus, method, args=None, signature=None):
    return bus.call_sync(base.NAME, APP_PATH, APP_IFACE, method, GLib.Variant(signature, args) if signature else None,
                         None, Gio.DBusCallFlags.NONE, 5000, None)


def order(text, *steps):
    at = 0
    for step in steps:
        at = text.find(step, at)
        if at < 0:
            return False
        at += len(step)
    return True


class Service:
    def __init__(self, bus, log, config_home):
        self.bus, self.log, self.config_home, self.mark = bus, log, config_home, 0

    def text(self):
        with open(self.log, errors='replace') as f:
            return f.read()

    def set_key(self, value):
        # the keyfile backend's file, which the service watches
        path = os.path.join(self.config_home, 'glib-2.0', 'settings', 'keyfile')
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write("[vibeos/Clock]\ndefault-alarm-ringtone='%s'\n" % value)
        base.pump(1)

    def play(self, what, sound, until, hold=0.0, timeout=30):
        """PlaySound(@sound) until @until(the log since) holds, and @hold s more; then StopSound"""
        self.mark = len(self.text())
        app_call(self.bus, 'PlaySound', (sound, 0), '(su)')
        base.wait(what, lambda: until(self.text()[self.mark:]), timeout)
        base.pump(hold)
        text = self.text()[self.mark:]
        app_call(self.bus, 'StopSound')
        base.pump(0.5)
        return text


def run(s, share):
    alarms = os.path.join(share, 'sounds', 'vibeos', 'alarms')
    hassium = 'file://' + os.path.join(alarms, 'Hassium.ogg')
    own = 'file://' + os.path.join(share, 'vibeos-clock', 'sounds', 'alarm_expire.ogg')
    gone = 'file://' + os.path.join(alarms, 'Gone.ogg')
    base.wait('the service answers', lambda: base.call(s.bus, 'GetAlarms'), 120)

    # (the wait is for the next sound to be started: with no sound server, the next one's own failure is not always
    # reported, which is GStreamer's and not what is tested)
    text = s.play('the default sound plays, then the Clock\'s own', '', lambda t: 'playing %s instead' % own in t)
    check('Hassium first, then alarm_expire', order(text, 'cannot play %s' % hassium, 'playing %s instead' % own),
          text[-1500:])

    s.set_key(gone)
    text = s.play('a default sound that is not there plays Hassium', '', lambda t: 'playing %s instead' % own in t)
    check('the missing file is not played; Hassium is, then alarm_expire', order(
        text, '%s is not there: the default sound instead' % gone, 'cannot play %s' % hassium,
        'playing %s instead' % own) and 'cannot play %s' % gone not in text, text[-1500:])

    s.set_key('')
    text = s.play('a sound named that is not there plays Hassium', gone, lambda t: 'playing %s instead' % own in t)
    check('the named missing file: Hassium, then alarm_expire', order(
        text, '%s is not there: the default sound instead' % gone, 'cannot play %s' % hassium,
        'playing %s instead' % own), text[-1500:])

    text = s.play('a sound named that does not play: Hassium after it', own,
                  lambda t: 'playing %s instead' % hassium in t, hold=2)
    check('alarm_expire, then Hassium, and alarm_expire not again', order(
        text, 'cannot play %s' % own, 'playing %s instead' % hassium)
        and 'playing %s instead' % own not in text, text[-1500:])

    s.set_key('silent')
    text = s.play('Silent', '', lambda t: True, hold=3)
    check('Silent: nothing plays', 'cannot play' not in text, text[-1500:])

    os.unlink(os.path.join(alarms, 'Hassium.ogg'))
    s.set_key('')
    text = s.play('without vibeos-sounds: the Clock\'s own', '', lambda t: 'cannot play %s' % own in t, hold=1)
    check('alarm_expire alone', 'cannot play %s' % own in text and 'instead' not in text, text[-1500:])


def main():
    build, source = sys.argv[1], sys.argv[2]
    sounds_src = os.path.join(source, '..', '..', 'sounds')
    tmp = tempfile.mkdtemp(prefix='test-alarm-sound-')
    procs = []
    try:
        subprocess.run(['glib-compile-schemas', '--targetdir', tmp, os.path.join(source, 'data')], check=True)
        share = os.path.join(tmp, 'share')
        os.makedirs(os.path.join(share, 'sounds', 'vibeos', 'alarms'))
        os.makedirs(os.path.join(share, 'vibeos-clock', 'sounds'))
        shutil.copy(os.path.join(sounds_src, 'index'), os.path.join(share, 'sounds', 'vibeos'))
        shutil.copy(os.path.join(sounds_src, 'alarms', 'Hassium.ogg'),
                    os.path.join(share, 'sounds', 'vibeos', 'alarms'))
        shutil.copy(os.path.join(source, 'data', 'sounds', 'alarm_expire.ogg'), os.path.join(share, 'vibeos-clock',
                                                                                            'sounds'))
        system, system_address = base.start_bus(tmp, 'system')
        session, session_address = base.start_bus(tmp, 'session')
        procs += [system, session]
        config_home = os.path.join(tmp, 'config')
        env = dict(os.environ, DBUS_SESSION_BUS_ADDRESS=session_address, DBUS_SYSTEM_BUS_ADDRESS=system_address,
                   XDG_DATA_HOME=os.path.join(tmp, 'data'), XDG_STATE_HOME=os.path.join(tmp, 'state'),
                   XDG_CONFIG_HOME=config_home, XDG_CACHE_HOME=os.path.join(tmp, 'cache'),
                   HOME=os.path.join(tmp, 'home'), GSETTINGS_BACKEND='keyfile', GSETTINGS_SCHEMA_DIR=tmp,
                   XDG_DATA_DIRS=share, PULSE_SERVER='unix:' + os.path.join(tmp, 'no-sound'), **base.gst_env(tmp))
        log = os.path.join(tmp, 'service.log')
        procs.append(subprocess.Popen([os.path.join(build, 'vibeos-clock-alarms')], env=env, stderr=open(log, 'w')))
        bus = Gio.DBusConnection.new_for_address_sync(
            session_address,
            Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION, None, None)
        run(Service(bus, log, config_home), share)
        if base.failures:
            print('the service\'s log, its end:\n' + open(log, errors='replace').read()[-4000:])
    finally:
        for p in reversed(procs):
            p.terminate()
            try:
                p.wait(3)
            except subprocess.TimeoutExpired:
                p.kill()
        shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % len(base.failures) if base.failures else 'all passed')
    return 1 if base.failures else 0


if __name__ == '__main__':
    sys.exit(main())
