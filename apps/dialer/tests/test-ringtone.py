#!/usr/bin/python3
# vibeos-dialer-calls' ringtone: the "ringtone" key read at each call (changed while the service runs), and what rings
# when the sound chosen cannot: a file that is not there rings the default (Orion, from vibeos-sounds), one that does
# not play the default and then the sound theme's ring, and with none of them playing a tone of the ringer's own; None
# rings without a sound. There is no sound server (PULSE_SERVER names none), so every sound fails to play (or, under
# emulation now and then, hangs and is given up on after the ringer's limits: test-ring-stall.py), and
# each step of the fallback shows in the service's log. Buses and mock phone as test-calls.py has them; the data dirs
# are the test's own: vibeos-sounds' Orion and index, and a sound theme's ring. While each call rings, the Phone's
# notifications ask for no sound (the mock notification server has the hints): it never rings twice. Each of these
# calls is missed: its notification asks for the default notification sound once, after the ring stopped, with the
# Calls property already saying no call is up (what the shell reads: it sounds only then). A call missed while
# another is up asks too, with that call up, so the shell keeps it silent; shown again after the shell restarted,
# the missed calls ask for no sound.
#
# usage: test-ringtone.py BUILD_DIR SOURCE_DIR
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import time

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('calls_test', os.path.join(here, 'test-calls.py'))
base = importlib.util.module_from_spec(spec)
spec.loader.exec_module(base)
check, Test = base.check, base.Test


class Log:
    def __init__(self, path):
        self.path = path
        self.mark = 0

    def text(self):
        with open(self.path, errors='replace') as f:
            return f.read()

    def since(self):
        return self.text()[self.mark:]

    def start(self):
        self.mark = len(self.text())


# a missed call's notification's sound: the theme name the shell plays as the default notification sound
MISSED_SOUND = {'sound-name': 'message-new-instant'}


def no_second_ring(t, what):
    """the Phone's notifications while it rings ask the shell for no sound: the ringer is the only one that rings
    (the shell plays what a notification asks for, extension/notifysound.js)"""
    report = t.report()
    incoming = [n for n in report['notifications'].values() if n['body'] == 'Incoming call']
    check('%s: the incoming call\'s notification is up' % what, bool(incoming), report['notifications'])
    check('%s: no notification asked for a sound while it rang' % what, not report['sounded'], report['sounded'])


def missed_sounds_once(t, what, live):
    """the call just missed: its notification asks for the default notification sound once, the Calls property
    saying @live (a call up) when it came"""
    t.wait('%s: the missed call\'s notification asks for a sound' % what,
           lambda: any(s['title'] == 'Missed call' for s in t.report()['sounded']), timeout=10)
    t.settle(1)
    sounded = t.report()['sounded']
    check('%s: once, the default notification sound, and nothing else' % what,
          len(sounded) == 1 and sounded[0]['title'] == 'Missed call' and sounded[0]['sound'] == MISSED_SOUND,
          sounded)
    check('%s: %s' % (what, 'a call was up then (the shell keeps it silent)' if live else
                      'no call was up any more (the shell sounds it)'),
          bool(sounded) and sounded[0]['live'] == live, sounded)


def ring(t, log, what, until, timeout=30, hold=0):
    """an incoming call that rings until @until(the log since it came) holds, and @hold s more, then is hung up"""
    t.wait('no call left', lambda: not t.calls(), timeout=10)
    t.phone('Clear')
    log.start()
    path = t.phone('Incoming', ('+491701234567',), '(s)')[0]
    t.wait('%s: INCOMING' % what, lambda: next((c['id'] for c in t.calls() if c['state'] == base.INCOMING), 0),
           timeout=timeout)
    t.wait(what, lambda: until(log.since()), timeout=timeout)
    t.settle(hold)
    no_second_ring(t, what)
    text = log.since()
    t.phone('RemoteHangup', (path, base.R_TERMINATED), '(oi)')
    t.wait('%s: hung up' % what, lambda: not t.calls(), timeout=10)
    missed_sounds_once(t, what, False)
    return text


def order(text, *steps):
    """@steps in @text in this order; a tuple is any one of its strings"""
    at = 0
    for step in steps:
        found = [(text.find(s, at), s) for s in (step if isinstance(step, tuple) else (step,))]
        found = [(i, s) for i, s in found if i >= 0]
        if not found:
            return False
        i, s = min(found)
        at = i + len(s)
    return True


def failed(uri):
    """a step that did not ring: it failed, or it hung and was given up on (did not open, or did not start)"""
    return ('cannot play %s' % uri, '%s did not ' % uri)


def run(t, log, share):
    if not t.wait('the service is ready', lambda: t.prop('Status') == 'ready', timeout=120):
        return
    orion = 'file://' + os.path.join(share, 'sounds', 'vibeos', 'ringtones', 'Orion.ogg')
    theme = 'file://' + os.path.join(share, 'sounds', 'freedesktop', 'stereo', 'phone-incoming-call.oga')
    gone = 'file://' + os.path.join(share, 'sounds', 'vibeos', 'ringtones', 'Gone.ogg')
    done = 'cannot play the ring tone either'

    # the default: Orion, then the theme's ring, then the tone
    text = ring(t, log, 'the default rings, and each fallback after it', lambda s: done in s)
    check('Orion first, then the sound theme\'s ring, then the tone', order(
        text, 'ringer: ringing (ring)', failed(orion), 'ringing %s instead' % theme,
        failed(theme), 'ringing with a tone', done), text[-1500:])

    # a ringtone that is not there: the default instead, changed while the service runs
    t.set_setting('ringtone', "'%s'" % gone)
    time.sleep(1)
    text = ring(t, log, 'a missing ringtone rings the default', lambda s: done in s)
    check('the missing file is not played; Orion is, then the rest', order(
        text, '%s is not there: the default sound instead' % gone, failed(orion),
        'ringing %s instead' % theme, 'ringing with a tone', done) and 'cannot play %s' % gone not in text,
        text[-1500:])

    # None: rings without a sound
    t.set_setting('ringtone', "'none'")
    time.sleep(1)
    text = ring(t, log, 'None rings', lambda s: 'ringer: ringing (ring)' in s, hold=3)
    check('None: no sound at all', 'cannot play' not in text and 'ringing with a tone' not in text, text[-1500:])

    # the theme's ring chosen by its URI: it fails, then Orion, then the tone (the theme's is not tried twice)
    t.set_setting('ringtone', "'%s'" % theme)
    time.sleep(1)
    text = ring(t, log, 'a chosen ringtone rings first', lambda s: done in s)
    check('the chosen one, then Orion, then the tone', order(
        text, failed(theme), 'ringing %s instead' % orion, failed(orion), 'ringing with a tone',
        done) and text.count('cannot play %s' % theme) + text.count('%s did not ' % theme) == 1, text[-1500:])

    # no vibeos-sounds: the sound theme's ring if the system has one (sound-theme-freedesktop), then the tone; with
    # neither, the tone at once
    os.unlink(os.path.join(share, 'sounds', 'vibeos', 'ringtones', 'Orion.ogg'))
    os.unlink(os.path.join(share, 'sounds', 'freedesktop', 'stereo', 'phone-incoming-call.oga'))
    t.set_setting('ringtone', "''")
    time.sleep(1)
    text = ring(t, log, 'without vibeos-sounds it still rings', lambda s: done in s)
    check('without vibeos-sounds: the theme\'s ring or none, then the tone', order(text, 'ringing with a tone', done)
          and ('no ringtone installed' in text or 'phone-incoming-call.oga' in text) and 'Orion' not in text,
          text[-1500:])

    # a call missed while another is up: it asks, and the Calls property has the call that is up (so the shell is
    # silent: nothing sounds during a call)
    t.wait('no call left', lambda: not t.calls(), timeout=10)
    t.phone('Incoming', ('+491701234567',), '(s)')
    first = t.wait('the first call: INCOMING',
                   lambda: next((c['id'] for c in t.calls() if c['state'] == base.INCOMING), 0), timeout=30)
    t.service('Answer', (first,), '(u)')
    t.wait('the first call is up', lambda: t.call(first)['state'] == base.ACTIVE, timeout=30)
    t.phone('Clear')
    path = t.phone('Incoming', ('+493023575124',), '(s)')[0]
    t.wait('a second call waits', lambda: any(c['state'] == base.CALL_WAITING for c in t.calls()), timeout=30)
    t.phone('RemoteHangup', (path, base.R_TERMINATED), '(oi)')
    missed_sounds_once(t, 'missed while a call is up', True)
    t.service('Hangup', (first,), '(u)')
    t.wait('the call that was up is over', lambda: not t.calls(), timeout=10)

    # the shell restarted: every missed call's notification is shown again, without a sound
    t.phone('Clear')
    t.phone('RestartNotifications')
    t.wait('the missed calls are shown again', lambda: sum(
        1 for entry in t.report()['log'] if entry[0] == 'Notify' and entry[4] == 'Missed call') >= 6, timeout=10)
    t.settle(1)
    check('shown again: no sound', not t.report()['sounded'], t.report()['sounded'])


def main():
    build, source = sys.argv[1], sys.argv[2]
    sounds_src = os.path.join(source, '..', '..', 'sounds')
    tmp = tempfile.mkdtemp(prefix='test-ringtone-')
    procs = []
    try:
        subprocess.run(['glib-compile-schemas', '--targetdir', tmp, os.path.join(source, 'data')], check=True)
        share = os.path.join(tmp, 'share')
        os.makedirs(os.path.join(share, 'sounds', 'vibeos', 'ringtones'))
        os.makedirs(os.path.join(share, 'sounds', 'freedesktop', 'stereo'))
        shutil.copy(os.path.join(sounds_src, 'index'), os.path.join(share, 'sounds', 'vibeos'))
        shutil.copy(os.path.join(sounds_src, 'ringtones', 'Orion.ogg'), os.path.join(share, 'sounds', 'vibeos',
                                                                                     'ringtones'))
        shutil.copy(os.path.join(sounds_src, 'ringtones', 'Zeta.ogg'),
                    os.path.join(share, 'sounds', 'freedesktop', 'stereo', 'phone-incoming-call.oga'))
        system, system_address = base.start_bus(tmp, 'system')
        session, session_address = base.start_bus(tmp, 'session')
        procs += [system, session]
        env = dict(os.environ, DBUS_SESSION_BUS_ADDRESS=session_address, VIBEOS_DIALER_SYSTEM_BUS=system_address,
                   XDG_DATA_HOME=os.path.join(tmp, 'data'), XDG_STATE_HOME=os.path.join(tmp, 'state'),
                   XDG_CONFIG_HOME=os.path.join(tmp, 'config'), GSETTINGS_BACKEND='keyfile',
                   GSETTINGS_SCHEMA_DIR=tmp, PULSE_SERVER='unix:' + os.path.join(tmp, 'no-sound'),
                   HOME=os.path.join(tmp, 'home'), XDG_CACHE_HOME=os.path.join(tmp, 'cache'),
                   # the test's sounds first; the system's schemas (Evolution's, for the contacts) after them
                   XDG_DATA_DIRS=share + ':' + os.environ.get('XDG_DATA_DIRS', '/usr/local/share:/usr/share'),
                   ALSA_CONFIG_UCM2=os.path.join(source, 'tests', 'ucm2'), VIBEOS_DIALER_UCM_CARD='RecordingPhone',
                   **base.gst_env(tmp))
        base.gst_warm(env)
        log = os.path.join(tmp, 'service.log')
        mock = subprocess.Popen([sys.executable, os.path.join(source, 'tests', 'mock-phone.py'), system_address],
                                env=env, stdout=subprocess.PIPE, text=True)
        procs.append(mock)
        if mock.stdout.readline().strip() != 'ready':
            print('FAIL the mock phone did not start')
            return 1
        procs.append(subprocess.Popen([os.path.join(build, 'vibeos-dialer-calls')], env=env, stderr=open(log, 'w')))
        run(Test(session_address, env['XDG_DATA_HOME'], env['HOME'], env['XDG_CONFIG_HOME']), Log(log), share)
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
