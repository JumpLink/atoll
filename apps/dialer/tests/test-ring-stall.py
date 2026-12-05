#!/usr/bin/python3
# vibeos-dialer-calls' ringer when a ring step hangs. A step has 2 s to open (its sound decoded and at the sink), else
# the file or its decoder is at fault and the next step rings; once open, 8 s more to start playing, as that is the
# sink coming up (a phone woken by the call), the same for every step, so the same ringtone waits for it. The
# ringer's test seams make the steps that hang (VIBEOS_DIALER_TEST_RING_URI swaps Orion, the default ringtone, for a
# URI played into VIBEOS_DIALER_TEST_RING_SINK, VIBEOS_DIALER_TEST_RING_TONE replaces the tone's pipeline); the sound
# theme's ring between them fails at once, as there is no sound server. Each case is a service of its own:
#  - a decoder that never prerolls: Orion and the tone read a pipe the test holds open and never writes, and are given
#    up on 2 s after each began; on a second call the test closes the pipe once the chain has ended, which would end
#    the wait of any pipeline given up on that was still there (a late PLAYING or a late error): nothing follows
#  - a sink that never goes to PLAYING: Orion decoded into a sink that drops it, and a tone from a live source that
#    sends nothing, are each given up on 8 s after they opened, not before
#  - a sink that comes up 4 s late: Orion plays then, and nothing else rings
# Buses, mock phone and data dirs as test-ringtone.py has them.
#
# usage: test-ring-stall.py BUILD_DIR SOURCE_DIR
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('ringtone_test', os.path.join(here, 'test-ringtone.py'))
ringtone = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ringtone)
base = ringtone.base
check, Test, Log, order = base.check, base.Test, ringtone.Log, ringtone.order

# the ringer's limits, ms (ringer.c: RING_STEP_OPEN_MS, RING_STEP_START_MS)
OPEN_MS, START_MS = 2000, 8000
NOT_OPENED = 'did not open within %d ms' % OPEN_MS
NOT_STARTED = 'did not start within %d ms of opening' % START_MS
TONE_GONE = 'cannot play the ring tone either: it '


def call(t, log, what, until, timeout):
    """an incoming call, till @until(the log since it came) holds; the log since, and the seconds that took"""
    t.wait('no call left', lambda: not t.calls(), timeout=10)
    t.phone('Clear')
    log.start()
    began = time.time()
    path = t.phone('Incoming', ('+491701234567',), '(s)')[0]
    t.wait('%s: INCOMING' % what, lambda: next((c['id'] for c in t.calls() if c['state'] == base.INCOMING), 0),
           timeout=30)
    if not t.wait(what, lambda: until(log.since()), timeout=timeout):
        print('the service\'s log since the call:\n' + log.since()[-3000:])
    return path, time.time() - began


def hang_up(t, what, path):
    t.phone('RemoteHangup', (path, base.R_TERMINATED), '(oi)')
    t.wait('%s: hung up' % what, lambda: not t.calls(), timeout=10)


def chain(t, log, what, orion, theme, gone, limit_s, after=None):
    """a call whose Orion and tone hang, each given up on with @gone: in order, within @limit_s, then nothing; @after(),
    if any, runs once the chain has ended"""
    path, took = call(t, log, '%s: the chain ended' % what, lambda s: TONE_GONE + gone in s, 30)
    check('%s: within %d s' % (what, limit_s), took < limit_s, '%.1f s' % took)
    print('info %s: the chain took %.1f s' % (what, took), flush=True)
    if after:
        after()
    t.settle(3)
    text = log.since()
    check('%s: Orion given up on, then the theme\'s ring, then the tone given up on' % what, order(
        text, 'ringer: ringing (ring)', '%s %s' % (orion, gone), 'ringing %s instead' % theme,
        ringtone.failed(theme), 'ringing with a tone', TONE_GONE + gone), text[-2000:])
    check('%s: Orion never fails, nor plays' % what, 'cannot play %s' % orion not in text and ' plays, ' not in text,
          text[-2000:])
    end = TONE_GONE + gone
    late = text[text.find(end) + len(end):] if end in text else ''
    check('%s: nothing rings or fails after the chain' % what, 'ringer:' not in late, late[-2000:])
    hang_up(t, what, path)
    return text


def never_opens(t, log, share, writer):
    orion, theme = sounds(share)
    chain(t, log, 'a decoder that never prerolls', orion, theme, NOT_OPENED, 15)
    # the tone's pipeline given up on is made again for the next call; the pipe closed once its chain has ended: an
    # abandoned step that still waited on it would now end its wait, late
    chain(t, log, 'a decoder that never prerolls, the next call', orion, theme, NOT_OPENED, 15,
          after=lambda: os.close(writer))


def logged_at(text, line):
    """when the service logged @line (a regular expression) first, in s of the day, else None"""
    found = re.search(r'(\d\d):(\d\d):(\d\d\.\d+): ' + line, text)
    return sum(float(x) * m for x, m in zip(found.groups(), (3600, 60, 1))) if found else None


def never_starts(t, log, share):
    orion, theme = sounds(share)
    text = chain(t, log, 'a sink that never goes to PLAYING', orion, theme, NOT_STARTED, 30)
    # the same ringtone kept while the sink comes up: Orion given up on no sooner than 8 s after it opened
    at = logged_at(text, re.escape('ringer: ringing (ring)'))
    gone = logged_at(text, re.escape('ringer: %s %s' % (orion, NOT_STARTED)))
    waited = gone - at if at is not None and gone is not None else None
    check('Orion rang on for 8 s once open', waited is not None and waited >= START_MS / 1000, '%s s' % waited)
    if waited is not None:
        print('info Orion was given up on %.1f s after the call came' % waited, flush=True)


def starts_late(t, log, share):
    orion, theme = sounds(share)
    path, took = call(t, log, 'a sink that comes up 4 s late: Orion plays', lambda s: '%s plays, ' % orion in s, 30)
    t.settle(max(0.0, 12 - took))
    text = log.since()
    plays = re.search(r'%s plays, (\d+) ms after it began' % re.escape(orion), text)
    check('Orion played once its sink came up, past the 2 s to open', plays and int(plays.group(1)) >= 3500,
          plays.group(0) if plays else text[-1500:])
    if plays:
        print('info Orion played %s ms after it began' % plays.group(1), flush=True)
    check('nothing else rang', 'instead' not in text and 'did not' not in text and 'cannot play' not in text
          and 'with a tone' not in text, text[-1500:])
    hang_up(t, 'a sink that comes up late', path)


def sounds(share):
    return ('file://' + os.path.join(share, 'sounds', 'vibeos', 'ringtones', 'Orion.ogg'),
            'file://' + os.path.join(share, 'sounds', 'freedesktop', 'stereo', 'phone-incoming-call.oga'))


def main():
    build, source = sys.argv[1], sys.argv[2]
    sounds_src = os.path.join(source, '..', '..', 'sounds')
    tmp = tempfile.mkdtemp(prefix='test-ring-stall-')
    procs = []
    reader, writer = os.pipe()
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
        orion = sounds(share)[0]
        system, system_address = base.start_bus(tmp, 'system')
        session, session_address = base.start_bus(tmp, 'session')
        procs += [system, session]
        env = dict(os.environ, DBUS_SESSION_BUS_ADDRESS=session_address, VIBEOS_DIALER_SYSTEM_BUS=system_address,
                   XDG_DATA_HOME=os.path.join(tmp, 'data'), XDG_STATE_HOME=os.path.join(tmp, 'state'),
                   XDG_CONFIG_HOME=os.path.join(tmp, 'config'), GSETTINGS_BACKEND='keyfile',
                   GSETTINGS_SCHEMA_DIR=tmp, PULSE_SERVER='unix:' + os.path.join(tmp, 'no-sound'),
                   HOME=os.path.join(tmp, 'home'), XDG_CACHE_HOME=os.path.join(tmp, 'cache'),
                   XDG_DATA_DIRS=share + ':' + os.environ.get('XDG_DATA_DIRS', '/usr/local/share:/usr/share'),
                   ALSA_CONFIG_UCM2=os.path.join(source, 'tests', 'ucm2'), VIBEOS_DIALER_UCM_CARD='RecordingPhone',
                   **base.gst_env(tmp))
        base.gst_warm(env)
        mock = subprocess.Popen([sys.executable, os.path.join(source, 'tests', 'mock-phone.py'), system_address],
                                env=env, stdout=subprocess.PIPE, text=True)
        procs.append(mock)
        if mock.stdout.readline().strip() != 'ready':
            print('FAIL the mock phone did not start')
            return 1
        t = Test(session_address, env['XDG_DATA_HOME'], env['HOME'], env['XDG_CONFIG_HOME'])
        cases = [
            # a decoder that never prerolls: Orion and the tone wait on a pipe nobody writes
            ('opens', dict(VIBEOS_DIALER_TEST_RING_URI='%s=fd://%d' % (orion, reader),
                           VIBEOS_DIALER_TEST_RING_TONE='fdsrc fd=%d ! volume name=tone ! fakesink name=sink' % reader),
             (reader,), lambda log: never_opens(t, log, share, writer)),
            # a sink that never goes to PLAYING: Orion decoded and dropped before the sink (the identity keeps the
            # decoder at the pace of a ringtone), a live tone that sends nothing
            ('starts', dict(VIBEOS_DIALER_TEST_RING_URI='%s=%s' % (orion, orion),
                            VIBEOS_DIALER_TEST_RING_SINK='identity sleep-time=100000 ! valve drop=true ! fakesink',
                            VIBEOS_DIALER_TEST_RING_TONE='appsrc is-live=true ! volume name=tone ! fakesink name=sink'),
             (), lambda log: never_starts(t, log, share)),
            # a sink that comes up 4 s late: the first buffer held 4 s on its way
            ('late', dict(VIBEOS_DIALER_TEST_RING_URI='%s=%s' % (orion, orion),
                          VIBEOS_DIALER_TEST_RING_SINK='identity sleep-time=4000000 ! fakesink'),
             (), lambda log: starts_late(t, log, share)),
        ]
        for name, seams, fds, run in cases:
            log = os.path.join(tmp, 'service-%s.log' % name)
            service = subprocess.Popen([os.path.join(build, 'vibeos-dialer-calls')], env=dict(env, **seams),
                                       stderr=open(log, 'w'), pass_fds=fds)
            if fds:
                os.close(reader)
            failures = len(base.failures)
            try:
                if t.wait('%s: the service is ready' % name, lambda: t.prop('Status') == 'ready', timeout=120):
                    run(Log(log))
            finally:
                service.terminate()
                try:
                    service.wait(10)
                except subprocess.TimeoutExpired:
                    service.kill()
                    service.wait()
            if len(base.failures) > failures:
                print('the service\'s log (%s), its end:\n' % name + open(log, errors='replace').read()[-4000:])
    finally:
        for p in reversed(procs):
            p.terminate()
            try:
                p.wait(3)
            except subprocess.TimeoutExpired:
                p.kill()
        for fd in (reader, writer):
            try:
                os.close(fd)
            except OSError:
                pass
        shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % len(base.failures) if base.failures else 'all passed')
    return 1 if base.failures else 0


if __name__ == '__main__':
    sys.exit(main())
