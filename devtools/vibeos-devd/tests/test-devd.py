#!/usr/bin/env python3
"""vibeos-devd and vibe-sdk end to end, on a private session bus (run under dbus-run-session): a project from the
template, its checks, builds that succeed, fail, queue, are cancelled and time out, runs, a daemon that is stopped
under a job, the developer sandbox (a hostile project, a sandbox that is missing or turned off), the fetch step of a
project with Meson wraps, and the resource caps (a user manager that is there, missing or turned off).
Usage: test-devd.py VIBEOS-DEVD VIBE-SDK TEMPLATES

VIBEOS_SANDBOX names the vibeos-sandbox to test with (the build tree's); without one that works here (no user
namespaces, in a chroot) the jobs run with VIBEOS_DEVD_SANDBOX=off and the sandbox's own tests are skipped. The caps
need the user's systemd (systemd-run, a user manager with the memory, pids and cpu controllers); without it they are
off and their own tests are skipped. VIBEOS_DEVD_TEST_KEEP=1 keeps each test's directory for a look afterwards."""
import functools
import hashlib
import http.server
import io
import os
import re
import shutil
import signal
import socket
import sqlite3
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import unittest

DEVD, SDK, TEMPLATES = (os.path.abspath(p) for p in sys.argv[1:4])
del sys.argv[1:4]

PLAIN_MESON = "project('plain', 'c', version: '0.1.0')\nsubdir('src')\n"
PLAIN_SRC_MESON = "executable('%s', 'main.c')\n"
HELLO = '#include <stdio.h>\nint main (void) { puts ("hello from run"); return %d; }\n'
SLOW_MESON = (
    "project('slow', 'c')\n"
    "custom_target('slow', output: 'slow.txt', build_by_default: true,\n"
    "  command: ['sh', '-c', 'echo sleeping; sleep %s; echo done > @OUTPUT@'])\n")
KEEP = os.environ.get('VIBEOS_DEVD_TEST_KEEP') == '1'


def probe_sandbox():
    """the vibeos-sandbox to test with, and why not when there is none"""
    path = os.environ.get('VIBEOS_SANDBOX') or shutil.which('vibeos-sandbox') or ''
    if not path or not os.access(path, os.X_OK):
        return None, 'no vibeos-sandbox (VIBEOS_SANDBOX names the one to test)'
    p = subprocess.run([path, 'dev', '--', 'true'], capture_output=True, text=True, timeout=60)
    if p.returncode != 0:
        return None, '%s dev cannot run here: %s' % (path, (p.stderr.strip().splitlines() or ['?'])[-1])
    return os.path.abspath(path), ''


def probe_caps():
    """whether the resource caps can be applied here, and why not"""
    runtime = os.environ.get('XDG_RUNTIME_DIR', '')
    if not shutil.which('systemd-run'):
        return False, 'no systemd-run'
    if not runtime or not os.path.exists(os.path.join(runtime, 'systemd', 'private')):
        return False, 'no systemd user manager'
    p = subprocess.run(['systemctl', '--user', 'show', '--property=ControlGroup', '--value'], capture_output=True,
                       text=True)
    try:
        with open('/sys/fs/cgroup%s/cgroup.controllers' % p.stdout.strip()) as f:
            have = f.read().split()
    except OSError as e:
        return False, 'the user manager\'s cgroup: %s' % e
    missing = [c for c in ('memory', 'pids', 'cpu') if c not in have]
    if missing:
        return False, 'the user manager has no %s controller' % ', '.join(missing)
    return True, ''


SANDBOX, NO_SANDBOX = probe_sandbox()
CAPS, NO_CAPS = probe_caps()
print('sandbox: %s; caps: %s' % (SANDBOX or 'off (%s)' % NO_SANDBOX, 'on' if CAPS else 'off (%s)' % NO_CAPS),
      file=sys.stderr)


def processes_under(path):
    """the processes whose command line names `path` (a test's own directory)"""
    found = []
    for pid in os.listdir('/proc'):
        if not pid.isdigit() or int(pid) == os.getpid():
            continue
        try:
            with open('/proc/%s/cmdline' % pid, 'rb') as f:
                if path.encode() in f.read():
                    found.append(int(pid))
        except OSError:
            pass
    return found


class Env:
    """a daemon on the private bus. Its files are under a directory of its own: VIBEOS_DEVD_ROOT, or with home=True
    a home of its own (HOME), where they are where they are on a phone (~/.local/share/vibeos/projects…)"""

    def __init__(self, home=False, **extra):
        self.base = tempfile.mkdtemp(prefix='devd-test-')
        self.home = os.path.join(self.base, 'home') if home else None
        env = {k: v for k, v in os.environ.items() if not k.startswith('VIBEOS_DEVD_')}
        env.update(VIBEOS_SDK_TEMPLATES=TEMPLATES, VIBEOS_DEVD_IDLE='0')
        if home:
            os.mkdir(self.home)
            env['HOME'] = self.home
            for k in ('XDG_DATA_HOME', 'XDG_STATE_HOME', 'XDG_CACHE_HOME', 'XDG_CONFIG_HOME'):
                env.pop(k, None)
        else:
            env['VIBEOS_DEVD_ROOT'] = self.base
        if SANDBOX:
            env['VIBEOS_SANDBOX'] = SANDBOX
        else:
            env['VIBEOS_DEVD_SANDBOX'] = 'off'
        if not CAPS:
            env['VIBEOS_DEVD_CAPS'] = 'off'
        env.update(extra)
        self.env = env
        self.devd = None

    def start(self, **extra):
        self.env.update(extra)
        self.devd = subprocess.Popen([DEVD], env=self.env)
        for _ in range(100):
            if subprocess.run(['busctl', '--user', 'status', 'vibeos.Devd'], capture_output=True).returncode == 0:
                return
            if self.devd.poll() is not None:
                raise RuntimeError('vibeos-devd exited with %s' % self.devd.returncode)
            time.sleep(0.1)
        raise RuntimeError('vibeos-devd never took its name')

    def stop(self):
        if self.devd and self.devd.poll() is None:
            self.devd.terminate()
            try:
                self.devd.wait(10)
            except subprocess.TimeoutExpired:
                self.devd.kill()
        self.devd = None

    def sdk(self, *args, check=None, timeout=60):
        p = subprocess.run([SDK, *args], env=self.env, capture_output=True, text=True, timeout=timeout)
        if check is not None:
            assert p.returncode == check, 'vibe-sdk %s: rc %d\n%s%s' % (' '.join(args), p.returncode, p.stdout, p.stderr)
        return p

    def sdk_bg(self, *args):
        return subprocess.Popen([SDK, *args], env=self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

    def call(self, *args):
        return subprocess.run(['busctl', '--user', 'call', 'vibeos.Devd', '/vibeos/Devd', *args], capture_output=True,
                              text=True)

    def project(self, app_id):
        if self.home:
            return os.path.join(self.home, '.local', 'share', 'vibeos', 'projects', app_id)
        return os.path.join(self.base, 'projects', app_id)

    def build_dir(self, app_id):
        if self.home:
            return os.path.join(self.home, '.cache', 'vibeos', 'devd', 'build', app_id)
        return os.path.join(self.base, 'cache', 'build', app_id)

    def db(self):
        state = os.path.join(self.home, '.local', 'state', 'vibeos', 'devd') if self.home else \
            os.path.join(self.base, 'state')
        return sqlite3.connect(os.path.join(state, 'devd.db'))

    def audit(self):
        with self.db() as db:
            return [tuple(r) for r in db.execute('SELECT event, project, detail FROM audit ORDER BY id')]

    def write(self, app_id, relative, text):
        path = os.path.join(self.project(app_id), relative)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write(text)

    def init_plain(self, app_id, source=HELLO % 0):
        """a project with no dependencies, so it builds anywhere"""
        self.sdk('init', app_id, check=0)
        self.write(app_id, 'meson.build', PLAIN_MESON)
        self.write(app_id, 'src/meson.build', PLAIN_SRC_MESON % app_id.split('.')[-1].lower())
        self.write(app_id, 'src/main.c', source)

    def slow_seconds(self, seconds):
        """`seconds` written so that no other process's command line has it: what to look for once it is stopped"""
        return '%d.%06d' % (seconds, int(time.time() * 1e6) % 1000000)

    def init_slow(self, app_id, seconds):
        self.sdk('init', app_id, check=0)
        self.write(app_id, 'meson.build', SLOW_MESON % seconds)

    def jobs(self, app_id):
        out = self.sdk('jobs', app_id, check=0).stdout.strip().splitlines()
        return [line.split('\t') for line in out]

    def wait_state(self, app_id, wanted, timeout=20):
        end = time.time() + timeout
        while time.time() < end:
            jobs = self.jobs(app_id)
            if jobs and jobs[0][2] == wanted:
                return jobs[0]
            time.sleep(0.1)
        raise AssertionError('%s: no job reached %s, jobs: %s' % (app_id, wanted, self.jobs(app_id)))

    def cleanup(self):
        self.stop()
        for pid in processes_under(self.base):
            try:
                os.kill(pid, signal.SIGKILL)
            except OSError:
                pass
        if KEEP:
            print('kept %s' % self.base, file=sys.stderr)
        else:
            shutil.rmtree(self.base, ignore_errors=True)


def compile_command(build):
    """the compile step's command: with the caps on, as many jobs as the default memory cap (1G) holds, one per
    160 MiB and at most the processors and two (devd-caps.h)"""
    if not CAPS:
        return 'meson compile -C %s' % build
    return 'meson compile -C %s -j %d' % (build, min(1024 // 160, len(os.sched_getaffinity(0)) + 2))


def commands(log):
    """the commands a job's log shows, each as it was asked for (what follows the sandbox's and the scope's "--")"""
    return [line[2:].split(' -- ')[-1] for line in log.splitlines() if line.startswith('$ ')]


class DevdTest(unittest.TestCase):
    def setUp(self):
        self.e = Env()
        self.addCleanup(self.e.cleanup)
        self.e.start()

    # ---- projects ----

    def test_templates(self):
        self.assertEqual(self.e.sdk('templates', check=0).stdout.split(), ['basic-gtk'])

    def test_init_from_the_template(self):
        out = self.e.sdk('init', 'top.example.notes', '--name', 'Vibe Notes', check=0).stdout.strip()
        self.assertEqual(out, self.e.project('top.example.notes'))
        root = self.e.project('top.example.notes')
        for f in ('vibeos-app.yaml', 'meson.build', 'src/main.c', 'src/meson.build', 'AGENTS.md', '.gitignore',
                  '.vibeosignore', 'data/top.example.notes.desktop', 'data/top.example.notes.metainfo.xml',
                  'data/top.example.notes.svg'):
            self.assertTrue(os.path.isfile(os.path.join(root, f)), f)
        self.assertFalse(os.path.exists(os.path.join(root, 'gitignore')))
        for dirpath, _, files in os.walk(root):
            for name in files:
                self.assertNotIn('@APP_', name)
                with open(os.path.join(dirpath, name)) as f:
                    self.assertNotIn('@APP_', f.read(), name)
        with open(os.path.join(root, 'vibeos-app.yaml')) as f:
            text = f.read()
        self.assertIn('id: top.example.notes', text)
        self.assertIn('name: "Vibe Notes"', text)
        self.assertTrue(os.listdir(os.path.join(self.e.base, 'projects')) == ['top.example.notes'])
        self.assertIn('top.example.notes\tVibe Notes\t0.1.0\t', self.e.sdk('list', check=0).stdout)
        self.assertIn('no problems', self.e.sdk('check', 'top.example.notes', check=0).stdout)

    def test_init_refuses_what_is_not_an_id_or_a_name(self):
        for bad in ('../x', 'notes', 'top.1a.b', 'top.a/b.c', 'top.my-app.x', '', '/etc/passwd', 'top..a'):
            p = self.e.sdk('init', bad)
            self.assertNotEqual(p.returncode, 0, bad)
        for bad in ('a"b', 'a\\b', '<b>', 'x' * 65):
            p = self.e.sdk('init', 'top.example.a', '--name', bad)
            self.assertNotEqual(p.returncode, 0, bad)
        p = self.e.sdk('init', 'top.example.a', '--template', '../x')
        self.assertNotEqual(p.returncode, 0)
        p = self.e.sdk('init', 'top.example.a', '--template', 'nope')
        self.assertNotEqual(p.returncode, 0)
        self.assertFalse(os.path.exists(os.path.join(self.e.base, 'projects')) and
                         os.listdir(os.path.join(self.e.base, 'projects')))

    def test_init_twice(self):
        self.e.sdk('init', 'top.example.a', check=0)
        p = self.e.sdk('init', 'top.example.a')
        self.assertEqual(p.returncode, 1)
        self.assertIn('already', p.stderr)

    def test_check_finds_what_is_wrong(self):
        self.e.sdk('init', 'top.example.a', check=0)
        self.e.write('top.example.a', 'vibeos-app.yaml',
                     'schema: 1\napp:\n  id: top.example.b\n  name: A\n  version: 1\n  summary: S\n  colour: red\n'
                     'permissions: [root]\nmarket:\n  icon: assets/icon.png\n')
        meson_build = os.path.join(self.e.project('top.example.a'), 'meson.build')
        os.rename(meson_build, meson_build + '.aside')      # (moved, not deleted: nothing in this run deletes a file)
        p = self.e.sdk('check', 'top.example.a')
        self.assertEqual(p.returncode, 1)
        for part in ('app.colour: unknown key', '"root" is not a permission', 'assets/icon.png is not in the project',
                     'is not the project\'s directory name', 'meson.build: is not in the project'):
            self.assertIn(part, p.stdout)

    def test_check_a_broken_file(self):
        self.e.sdk('init', 'top.example.a', check=0)
        self.e.write('top.example.a', 'vibeos-app.yaml', 'schema: 1\napp: [unclosed\n')
        p = self.e.sdk('check', 'top.example.a')
        self.assertEqual(p.returncode, 1)
        self.assertIn('vibeos-app.yaml', p.stdout)

    def test_the_current_directory_is_the_project(self):
        self.e.sdk('init', 'top.example.a', check=0)
        here = self.e.project('top.example.a')
        for arg in ([], ['.'], [here]):
            p = subprocess.run([SDK, 'check', *arg], env=self.e.env, cwd=here, capture_output=True, text=True)
            self.assertEqual(p.returncode, 0, p.stderr)
        # another directory with the same manifest is not the project: it would build the daemon's own
        other = os.path.join(self.e.base, 'copy')
        shutil.copytree(here, other)
        p = subprocess.run([SDK, 'check', '.'], env=self.e.env, cwd=other, capture_output=True, text=True)
        self.assertEqual(p.returncode, 1)
        self.assertIn('work in that one', p.stderr)
        p = subprocess.run([SDK, 'check'], env=self.e.env, cwd=tempfile.gettempdir(), capture_output=True, text=True)
        self.assertEqual(p.returncode, 1)

    def test_other_ids_are_not_paths(self):
        for call in (['vibeos.Devd1.Projects', 'GetProject', 's', '../x'],
                     ['vibeos.Devd1.Projects', 'ValidateProject', 's', '/etc'],
                     ['vibeos.Devd1.Builds', 'StartBuild', 's', '../../x'],
                     ['vibeos.Devd1.Runtime', 'Launch', 's', 'top.example.nothing'],
                     ['vibeos.Devd1.Builds', 'GetJob', 'u', '999'],
                     ['vibeos.Devd1.Builds', 'GetJobLog', 'ut', '999', '0']):
            self.assertNotEqual(self.e.call(*call).returncode, 0, call)

    def test_how_the_code_runs_is_in_the_project_info(self):
        self.e.init_plain('top.example.hello')
        info = self.e.call('vibeos.Devd1.Projects', 'GetProject', 's', 'top.example.hello').stdout
        self.assertIn('"sandbox" s "%s"' % ('on' if SANDBOX else 'off'), info)
        self.assertIn('"caps" s "%s"' % ('on' if CAPS else 'off'), info)

    # ---- jobs ----

    def test_build_and_run(self):
        self.e.init_plain('top.example.hello')
        p = self.e.sdk('build', 'top.example.hello')
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        build, src = self.e.build_dir('top.example.hello'), self.e.project('top.example.hello')
        self.assertEqual(commands(p.stdout), ['meson setup %s %s' % (build, src), compile_command(build)])
        self.assertIn('[succeeded, exit status 0]', p.stdout)
        p = self.e.sdk('run', '--follow', 'top.example.hello')
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('hello from run', p.stdout)
        self.assertEqual([j[1:] for j in self.e.jobs('top.example.hello')], [['run', 'succeeded', '0'], ['build', 'succeeded', '0']])
        # a second build only compiles
        p = self.e.sdk('build', 'top.example.hello')
        self.assertEqual(p.returncode, 0)
        self.assertEqual(commands(p.stdout), [compile_command(build)])

    def test_each_step_runs_through_the_sandbox_and_the_scope(self):
        self.e.init_plain('top.example.hello')
        p = self.e.sdk('build', 'top.example.hello', check=0)
        lines = [line for line in p.stdout.splitlines() if line.startswith('$ ')]
        self.assertEqual(len(lines), 2)
        for line in lines:
            if CAPS:
                self.assertRegex(line, r'^\$ \S*systemd-run --user --scope ')
            if SANDBOX:
                self.assertIn(' %s dev ' % SANDBOX, line)
        p = self.e.sdk('run', '--follow', 'top.example.hello', check=0)
        if SANDBOX:
            self.assertIn(' %s run ' % SANDBOX, p.stdout)
            self.assertIn("--declared ''", p.stdout)

    def test_a_program_that_fails_is_a_failed_job(self):
        self.e.init_plain('top.example.fails', HELLO % 3)
        self.e.sdk('build', 'top.example.fails', check=0)
        p = self.e.sdk('run', '--follow', 'top.example.fails')
        self.assertEqual(p.returncode, 1)
        self.assertIn('[failed, exit status 3]', p.stdout)

    def test_run_before_build(self):
        self.e.init_plain('top.example.early')
        p = self.e.sdk('run', 'top.example.early')
        self.assertEqual(p.returncode, 1)
        self.assertIn('not built', p.stderr)

    def test_a_build_that_fails(self):
        self.e.init_plain('top.example.broken', 'int main (void) { return nonsense; }\n')
        p = self.e.sdk('build', 'top.example.broken')
        self.assertEqual(p.returncode, 1)
        self.assertIn('nonsense', p.stdout)
        self.assertEqual(self.e.jobs('top.example.broken')[0][2], 'failed')

    def test_the_log_is_read_by_offset(self):
        self.e.init_plain('top.example.hello')
        self.e.sdk('build', 'top.example.hello', check=0)
        full = subprocess.run([SDK, 'log', '1'], env=self.e.env, capture_output=True, check=True).stdout   # bytes
        self.assertIn(b'[succeeded, exit status 0]', full)
        p = self.e.call('vibeos.Devd1.Builds', 'GetJobLog', 'ut', '1', str(len(full) - 4))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertTrue(p.stdout.startswith('ayt 4 '), p.stdout)

    def test_cancel_a_build(self):
        seconds = self.e.slow_seconds(30)
        self.e.init_slow('top.example.slow', seconds)
        b = self.e.sdk_bg('build', 'top.example.slow')
        self.e.wait_state('top.example.slow', 'running')
        start = time.time()
        self.e.sdk('cancel', '1', check=0)
        out, _ = b.communicate(timeout=20)
        self.assertEqual(b.returncode, 1, out)
        self.assertLess(time.time() - start, 15, 'the sleeping children were not stopped with it')
        self.assertEqual(self.e.jobs('top.example.slow')[0][2], 'cancelled')
        self.assertIn('[cancelled', out)
        # and nothing of it is left running, in the sandbox or outside it
        time.sleep(0.5)
        self.assertNotEqual(subprocess.run(['pgrep', '-f', 'sleep ' + seconds], capture_output=True).returncode, 0)

    def test_builds_go_one_at_a_time(self):
        self.e.init_slow('top.example.slow', 30)
        self.e.init_plain('top.example.quick')
        slow = self.e.sdk_bg('build', 'top.example.slow')
        self.e.wait_state('top.example.slow', 'running')
        quick = self.e.sdk_bg('build', 'top.example.quick')
        self.e.wait_state('top.example.quick', 'queued')
        time.sleep(0.5)
        self.assertEqual(self.e.jobs('top.example.quick')[0][2], 'queued')
        # asking again for a build already there is that build
        self.assertEqual(self.e.sdk('build', '--help').returncode, 1)   # (not an app id: refused)
        self.e.sdk('cancel', '1', check=0)
        slow.communicate(timeout=20)
        out, _ = quick.communicate(timeout=60)
        self.assertEqual(quick.returncode, 0, out)
        self.assertEqual(self.e.jobs('top.example.quick')[0][2], 'succeeded')

    def test_cancel_a_queued_build(self):
        self.e.init_slow('top.example.slow', 30)
        self.e.init_plain('top.example.quick')
        slow = self.e.sdk_bg('build', 'top.example.slow')
        self.e.wait_state('top.example.slow', 'running')
        quick = self.e.sdk_bg('build', 'top.example.quick')
        self.e.wait_state('top.example.quick', 'queued')
        self.e.sdk('cancel', '2', check=0)
        quick.communicate(timeout=20)
        self.assertEqual(quick.returncode, 1)
        self.assertEqual(self.e.jobs('top.example.quick')[0][2], 'cancelled')
        self.e.sdk('cancel', '1', check=0)
        slow.communicate(timeout=20)

    def test_a_second_request_for_a_build_is_that_build(self):
        self.e.init_slow('top.example.slow', 30)
        slow = self.e.sdk_bg('build', 'top.example.slow')
        self.e.wait_state('top.example.slow', 'running')
        p = self.e.sdk('run', 'top.example.slow')           # not built: no new job either
        self.assertEqual(p.returncode, 1)
        r = self.e.call('vibeos.Devd1.Builds', 'StartBuild', 's', 'top.example.slow')
        self.assertEqual(r.stdout.strip(), 'u 1')
        self.assertEqual(len(self.e.jobs('top.example.slow')), 1)
        self.e.sdk('cancel', '1', check=0)
        slow.communicate(timeout=20)

    def test_cancelling_a_finished_or_unknown_job(self):
        self.e.init_plain('top.example.hello')
        self.e.sdk('build', 'top.example.hello', check=0)
        self.e.sdk('cancel', '1', check=0)                   # finished: nothing to do
        self.assertEqual(self.e.sdk('cancel', '77').returncode, 1)
        self.assertEqual(self.e.sdk('cancel', 'x').returncode, 1)

    def test_idle_daemon_leaves(self):
        self.e.stop()
        self.e.start(VIBEOS_DEVD_IDLE='1')
        self.e.sdk('list', check=0)
        self.assertIsNotNone(self.e.devd.wait(10), 'it should have left')
        self.assertEqual(self.e.devd.returncode, 0)


class Timeout(unittest.TestCase):
    def test_a_build_that_takes_too_long(self):
        e = Env(VIBEOS_DEVD_BUILD_TIMEOUT='2')
        self.addCleanup(e.cleanup)
        e.start()
        e.init_slow('top.example.slow', 30)
        start = time.time()
        p = e.sdk('build', 'top.example.slow')
        self.assertEqual(p.returncode, 1, p.stdout)
        self.assertLess(time.time() - start, 20)
        self.assertEqual(e.jobs('top.example.slow')[0][2], 'failed')
        self.assertIn('[failed', p.stdout)


class Restart(unittest.TestCase):
    def test_a_stopped_daemon_leaves_no_job_running(self):
        e = Env()
        self.addCleanup(e.cleanup)
        e.start()
        seconds = e.slow_seconds(8)
        e.init_slow('top.example.slow', seconds)
        b = e.sdk_bg('build', 'top.example.slow')
        e.wait_state('top.example.slow', 'running')
        e.devd.kill()
        e.devd.wait()
        b.communicate(timeout=30)
        e.start()
        self.assertEqual(e.jobs('top.example.slow')[0][2], 'failed')
        time.sleep(0.5)
        self.assertNotEqual(subprocess.run(['pgrep', '-f', 'sleep ' + seconds], capture_output=True).returncode, 0)
        # and the project builds again
        e.write('top.example.slow', 'meson.build', SLOW_MESON % 1)
        p = e.sdk('build', 'top.example.slow', timeout=120)
        self.assertEqual(p.returncode, 0, p.stdout)
        self.assertEqual([j[0] for j in e.jobs('top.example.slow')], ['2', '1'])

    def test_a_terminated_daemon_takes_its_jobs_with_it(self):
        e = Env()
        self.addCleanup(e.cleanup)
        e.start()
        seconds = e.slow_seconds(30)
        e.init_slow('top.example.slow', seconds)
        b = e.sdk_bg('build', 'top.example.slow')
        e.wait_state('top.example.slow', 'running')
        e.stop()
        b.communicate(timeout=30)
        e.start()
        self.assertEqual(e.jobs('top.example.slow')[0][2], 'cancelled')
        time.sleep(0.5)
        self.assertNotEqual(subprocess.run(['pgrep', '-f', 'sleep ' + seconds], capture_output=True).returncode, 0)


# ---- the developer sandbox ---------------------------------------------------------------------------------------

HOSTILE_MESON = '''project('hostile', 'c')
sh = find_program('sh')
foreach path : [@SECRETS@]
  r = run_command(sh, '-c', 'cat "$1" 2>&1 || echo "blocked: $1"', 'sh', path, check: false)
  message('read ' + path + ': ' + r.stdout().strip())
endforeach
foreach path : [@WRITES@]
  w = run_command(sh, '-c', '(echo planted > "$1") 2>/dev/null && echo "wrote: $1" || echo "blocked write: $1"', 'sh',
                  path, check: false)
  message(w.stdout().strip())
endforeach
n = run_command('python3', '-c', 'import socket, sys\\ntry:\\n  socket.create_connection(("127.0.0.1", int(sys.argv[1])), 3)\\n  print("network: connected")\\nexcept OSError as e:\\n  print("network: blocked", e)', '@PORT@', check: false)
message(n.stdout().strip())
'''


@unittest.skipUnless(SANDBOX, NO_SANDBOX)
class Sandbox(unittest.TestCase):
    """a project's code sees the project and its build, and nothing else of the user's"""

    def setUp(self):
        self.e = Env(home=True)
        self.addCleanup(self.e.cleanup)
        self.e.start()
        self.listener = socket.socket()
        self.listener.bind(('127.0.0.1', 0))
        self.listener.listen(5)
        self.listener.settimeout(0.5)
        self.addCleanup(self.listener.close)

    def secrets(self):
        """files the project's code must not read, each holding a token of its own"""
        e = self.e
        other = e.project('top.example.other')
        files = {
            os.path.join(e.home, '.ssh', 'id_ed25519'): 'SECRET-HOME-KEY',
            os.path.join(e.home, '.config', 'tokens.txt'): 'SECRET-HOME-CONFIG',
            os.path.join(e.base, 'outside.txt'): 'SECRET-OUTSIDE-HOME',
            os.path.join(other, 'secret.txt'): 'SECRET-OTHER-PROJECT',
        }
        for path, token in files.items():
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'w') as f:
                f.write(token + '\n')
        return files

    def test_a_hostile_build_reads_nothing_outside_its_project(self):
        e = self.e
        e.sdk('init', 'top.example.other', check=0)
        secrets = self.secrets()
        e.sdk('init', 'top.example.hostile', check=0)
        project = e.project('top.example.hostile')
        writes = [os.path.join(project, 'planted.txt'), os.path.join(e.home, 'planted.txt'),
                  os.path.join(e.project('top.example.other'), 'planted.txt'), os.path.join(e.base, 'planted.txt')]
        quote = lambda paths: ', '.join("'%s'" % p for p in paths)
        e.write('top.example.hostile', 'meson.build',
                HOSTILE_MESON.replace('@SECRETS@', quote(list(secrets) + [os.path.join(e.home, '.local', 'state')]))
                .replace('@WRITES@', quote(writes)).replace('@PORT@', str(self.listener.getsockname()[1])))
        p = e.sdk('build', 'top.example.hostile', timeout=120)
        log = p.stdout
        for path, token in secrets.items():
            self.assertNotIn(token, log, path)
            self.assertIn('blocked: %s' % path, log)
        for path in writes:
            if path.startswith(project + '/'):
                self.assertIn('blocked write: %s' % path, log)
            self.assertFalse(os.path.exists(path), path)
        self.assertIn('network: blocked', log)
        with self.assertRaises(socket.timeout):
            self.listener.accept()
        # the build directory is the one place it writes
        for dirpath, _, files in os.walk(e.build_dir('top.example.hostile')):
            for name in files:
                with open(os.path.join(dirpath, name), 'rb') as f:
                    data = f.read()
                for token in secrets.values():
                    self.assertNotIn(token.encode(), data, os.path.join(dirpath, name))

    def test_a_preview_reads_nothing_outside_its_project(self):
        e = self.e
        secrets = self.secrets()
        tries = ''.join('  try ("%s");\n' % path for path in secrets)
        e.init_plain('top.example.peek',
                     '#include <stdio.h>\n'
                     'static void try (const char *path) {\n'
                     '  char line[200]; FILE *f = fopen (path, "r");\n'
                     '  if (f && fgets (line, sizeof line, f)) printf ("read %s: %s", path, line);\n'
                     '  else printf ("blocked: %s\\n", path);\n'
                     '}\n'
                     'int main (void) {\n' + tries + '  return 0;\n}\n')
        e.sdk('build', 'top.example.peek', check=0, timeout=120)
        p = e.sdk('run', '--follow', 'top.example.peek', check=0)
        for path, token in secrets.items():
            self.assertNotIn(token, p.stdout, path)
            self.assertIn('blocked: %s' % path, p.stdout)


class FailClosed(unittest.TestCase):
    """without the sandbox it was asked for, nothing runs; turned off, it runs and says so"""

    def marker_project(self, e, app_id, marker):
        """a project whose configure leaves `marker` where only code outside the sandbox can"""
        e.init_plain(app_id)
        e.write(app_id, 'meson.build', PLAIN_MESON + "run_command('touch', '%s', check: false)\n" % marker)

    def test_a_missing_sandbox_runs_nothing(self):
        e = Env(VIBEOS_DEVD_SANDBOX='off')
        self.addCleanup(e.cleanup)
        # built and with its program there (by a daemon with the sandbox off)
        e.start()
        ran = os.path.join(e.base, 'ran')
        e.init_plain('top.example.built', '#include <stdio.h>\nint main (void) { fclose (fopen ("%s", "w")); '
                     'return 0; }\n' % ran)
        e.sdk('build', 'top.example.built', check=0, timeout=120)
        e.stop()
        del e.env['VIBEOS_DEVD_SANDBOX']
        e.start(VIBEOS_SANDBOX=os.path.join(e.base, 'no-such-sandbox'))
        marker = os.path.join(e.base, 'configured')
        self.marker_project(e, 'top.example.markers', marker)
        p = e.sdk('build', 'top.example.markers')
        self.assertEqual(p.returncode, 1)
        self.assertIn('the developer sandbox is not installed', p.stderr)
        p = e.sdk('run', 'top.example.built')
        self.assertEqual(p.returncode, 1)
        self.assertIn('the developer sandbox is not installed', p.stderr)
        time.sleep(1)
        self.assertFalse(os.path.exists(marker))
        self.assertFalse(os.path.exists(ran))
        self.assertEqual(e.jobs('top.example.markers'), [])
        self.assertEqual([j[1] for j in e.jobs('top.example.built')], ['build'])
        info = e.call('vibeos.Devd1.Projects', 'GetProject', 's', 'top.example.markers').stdout
        self.assertIn('"sandbox" s "missing"', info)

    def test_a_sandbox_turned_off_is_audited_and_in_the_log(self):
        e = Env(VIBEOS_DEVD_SANDBOX='off')
        self.addCleanup(e.cleanup)
        e.start()
        marker = os.path.join(e.base, 'configured')
        self.marker_project(e, 'top.example.mine', marker)
        p = e.sdk('build', 'top.example.mine', check=0, timeout=120)
        self.assertTrue(p.stdout.startswith('[the developer sandbox is off: this runs with your own rights]\n'),
                        p.stdout[:200])
        self.assertTrue(os.path.exists(marker), 'it ran with the user\'s own rights')
        p = e.sdk('run', '--follow', 'top.example.mine', check=0)
        self.assertIn('[the developer sandbox is off', p.stdout)
        audit = e.audit()
        self.assertIn(('sandbox-off', 'top.example.mine', 'build'), audit)
        self.assertIn(('sandbox-off', 'top.example.mine', 'run'), audit)
        self.assertIn('"sandbox" s "off"',
                      e.call('vibeos.Devd1.Projects', 'GetProject', 's', 'top.example.mine').stdout)


# ---- Meson wraps -------------------------------------------------------------------------------------------------

GREET_MESON = "project('greet', 'c', version: '1.0')\ngreet_dep = declare_dependency(sources: files('greet.c'), " \
              "include_directories: include_directories('.'))\n"
GREET_C = '#include <stdio.h>\n#include "greet.h"\nvoid greet (void) { puts ("hello from the wrap"); }\n'
GREET_H = 'void greet (void);\n'
WRAP_MESON = "project('withwrap', 'c', version: '0.1.0')\ngreet = subproject('greet')\nsubdir('src')\n"
WRAP_SRC_MESON = "executable('%s', 'main.c', dependencies: greet.get_variable('greet_dep'))\n"
WRAP_MAIN = '#include "greet.h"\nint main (void) { greet (); return 0; }\n'
WRAP_FILE = '[wrap-file]\ndirectory = greet-1.0\nsource_url = http://127.0.0.1:%d/greet-1.0.tar.gz\n' \
            'source_filename = greet-1.0.tar.gz\nsource_hash = %s\n'


def tarball(files):
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode='w:gz') as tf:
        for name, text in files.items():
            data = text.encode()
            info = tarfile.TarInfo(name)
            info.size, info.mtime = len(data), 0
            tf.addfile(info, io.BytesIO(data))
    return out.getvalue()


class Served(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.requests.append(self.path)
        super().do_GET()


def tree(root, skip):
    """every file under `root` but `skip`, with its hash"""
    out = {}
    for dirpath, dirs, files in os.walk(root):
        dirs[:] = [d for d in dirs if os.path.join(dirpath, d) != skip]
        for name in files:
            with open(os.path.join(dirpath, name), 'rb') as f:
                out[os.path.relpath(os.path.join(dirpath, name), root)] = hashlib.sha256(f.read()).hexdigest()
    return out


class Wraps(unittest.TestCase):
    """a project with a Meson wrap is fetched in a step of its own, with the network; the build stays offline; a project
    without wraps builds as before"""

    def setUp(self):
        self.e = Env()
        self.addCleanup(self.e.cleanup)
        self.e.start()
        served = os.path.join(self.e.base, 'served')
        os.mkdir(served)
        self.archive = tarball({'greet-1.0/meson.build': GREET_MESON, 'greet-1.0/greet.c': GREET_C,
                                'greet-1.0/greet.h': GREET_H})
        with open(os.path.join(served, 'greet-1.0.tar.gz'), 'wb') as f:
            f.write(self.archive)
        self.server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Served, directory=served))
        self.server.requests = []
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)

    def wrap_project(self, app_id, sha256=None):
        e = self.e
        e.init_plain(app_id)
        e.write(app_id, 'meson.build', WRAP_MESON)
        e.write(app_id, 'src/meson.build', WRAP_SRC_MESON % app_id.split('.')[-1])
        e.write(app_id, 'src/main.c', WRAP_MAIN)
        e.write(app_id, 'subprojects/greet.wrap',
                WRAP_FILE % (self.server.server_address[1], sha256 or hashlib.sha256(self.archive).hexdigest()))

    def test_a_project_with_a_wrap_is_fetched_then_built_offline(self):
        e = self.e
        self.wrap_project('top.example.wrap')
        src, build = e.project('top.example.wrap'), e.build_dir('top.example.wrap')
        before = tree(src, os.path.join(src, 'subprojects'))
        p = e.sdk('build', 'top.example.wrap', timeout=180)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(commands(p.stdout), ['meson subprojects download --sourcedir %s' % src,
                                              'meson setup --wrap-mode=nodownload %s %s' % (build, src),
                                              compile_command(build)])
        fetch = [line for line in p.stdout.splitlines() if line.startswith('$ ')][0]
        if SANDBOX:
            self.assertIn(' --ro-bind %s --bind %s --network ' % (src, os.path.join(src, 'subprojects')), fetch)
            compile_ = [line for line in p.stdout.splitlines() if line.startswith('$ ')][2]
            self.assertNotIn('--network', compile_)
        self.assertEqual(self.server.requests, ['/greet-1.0.tar.gz'])
        self.assertTrue(os.path.isfile(os.path.join(src, 'subprojects', 'packagecache', 'greet-1.0.tar.gz')))
        self.assertTrue(os.path.isfile(os.path.join(src, 'subprojects', 'greet-1.0', 'greet.c')))
        self.assertEqual(tree(src, os.path.join(src, 'subprojects')), before, 'it wrote outside subprojects/')
        p = e.sdk('run', '--follow', 'top.example.wrap', check=0)
        self.assertIn('hello from the wrap', p.stdout)
        # the next build fetches nothing new
        p = e.sdk('build', 'top.example.wrap', timeout=180)
        self.assertEqual(p.returncode, 0, p.stdout)
        self.assertEqual(commands(p.stdout), ['meson subprojects download --sourcedir %s' % src,
                                              compile_command(build)])
        self.assertEqual(self.server.requests, ['/greet-1.0.tar.gz'])

    def test_a_fetch_that_fails_stops_the_build(self):
        e = self.e
        self.wrap_project('top.example.badwrap', sha256='0' * 64)
        p = e.sdk('build', 'top.example.badwrap', timeout=180)
        self.assertEqual(p.returncode, 1, p.stdout)
        self.assertEqual(len(commands(p.stdout)), 1, p.stdout)
        self.assertFalse(os.path.exists(os.path.join(e.build_dir('top.example.badwrap'), 'build.ninja')))
        self.assertEqual(e.jobs('top.example.badwrap')[0][2], 'failed')

    def test_a_project_without_wraps_builds_as_before(self):
        e = self.e
        e.init_plain('top.example.plain')
        os.mkdir(os.path.join(e.project('top.example.plain'), 'subprojects'))   # a subprojects with no wrap in it
        src, build = e.project('top.example.plain'), e.build_dir('top.example.plain')
        p = e.sdk('build', 'top.example.plain', timeout=120)
        self.assertEqual(p.returncode, 0, p.stdout)
        self.assertEqual(commands(p.stdout), ['meson setup %s %s' % (build, src), compile_command(build)])
        self.assertNotIn('--network', p.stdout)
        self.assertEqual(os.listdir(os.path.join(src, 'subprojects')), [])
        self.assertEqual(self.server.requests, [])

    def test_subprojects_that_is_a_link_is_refused(self):
        e = self.e
        self.wrap_project('top.example.linked')
        src = e.project('top.example.linked')
        elsewhere = os.path.join(e.base, 'elsewhere')
        os.rename(os.path.join(src, 'subprojects'), elsewhere)
        os.symlink(elsewhere, os.path.join(src, 'subprojects'))
        p = e.sdk('build', 'top.example.linked')
        self.assertEqual(p.returncode, 1)
        self.assertIn('not a directory of the project\'s own', p.stderr)
        self.assertEqual(os.listdir(elsewhere), ['greet.wrap'])
        self.assertEqual(self.server.requests, [])


# ---- resource caps -----------------------------------------------------------------------------------------------

def cgroup_of(pid):
    with open('/proc/%d/cgroup' % pid) as f:
        return '/sys/fs/cgroup' + f.read().strip().split('::', 1)[1]


def read(path):
    with open(path) as f:
        return f.read().strip()


def kernel_keeps_cpu_weight():
    """whether this kernel's scheduler keeps a cgroup's cpu.weight (one that is not CFS/EEVDF, as liquorix's, takes
    the value and reads back 100)"""
    p = subprocess.run(['systemd-run', '--user', '--scope', '--quiet', '--collect', '--property=CPUWeight=15', '--',
                        'sh', '-c', 'cat /sys/fs/cgroup$(cut -d: -f3 /proc/self/cgroup)/cpu.weight'],
                       capture_output=True, text=True)
    return p.stdout.strip() == '15'


KERNEL_KEEPS_CPU_WEIGHT = CAPS and kernel_keeps_cpu_weight()


@unittest.skipUnless(CAPS, NO_CAPS)
class Caps(unittest.TestCase):
    """each step runs in a scope of the user's systemd, with its limits"""

    def test_a_build_runs_in_a_scope_with_the_caps(self):
        e = Env(VIBEOS_DEVD_MEMORY_MAX='900M', VIBEOS_DEVD_SWAP_MAX='100M', VIBEOS_DEVD_TASKS_MAX='77',
                VIBEOS_DEVD_CPU_WEIGHT='15')
        self.addCleanup(e.cleanup)
        e.start()
        e.init_slow('top.example.slow', 30)
        b = e.sdk_bg('build', 'top.example.slow')
        e.wait_state('top.example.slow', 'running')
        with e.db() as db:
            pid = db.execute('SELECT pid FROM jobs WHERE id = 1').fetchone()[0]
        # (systemd-run moves itself into the scope a moment after it starts, in the daemon's cgroup)
        for _ in range(100):
            cgroup = cgroup_of(pid)
            if cgroup != cgroup_of(e.devd.pid):
                break
            time.sleep(0.1)
        self.assertTrue(cgroup.endswith('.scope'), cgroup)
        self.assertEqual(read(cgroup + '/memory.max'), str(900 << 20))
        self.assertEqual(read(cgroup + '/memory.swap.max'), str(100 << 20))
        self.assertEqual(read(cgroup + '/pids.max'), '77')
        # over its memory, all of it is killed at once
        self.assertEqual(read(cgroup + '/memory.oom.group'), '1')
        # and when the whole machine runs out of memory, what is in it goes first (raised to 500, never lowered)
        score = str(max(500, int(read('/proc/self/oom_score_adj'))))
        self.assertEqual(read('/proc/%d/oom_score_adj' % pid), score)
        for proc in read(cgroup + '/cgroup.procs').split():
            try:
                self.assertEqual(read('/proc/%s/oom_score_adj' % proc), score)
            except (FileNotFoundError, ProcessLookupError):
                pass        # gone since the list was read
        unit = os.path.basename(cgroup)
        self.assertEqual(subprocess.run(['systemctl', '--user', 'show', '--property=CPUWeight', '--value', unit],
                                        capture_output=True, text=True).stdout.strip(), '15')
        if KERNEL_KEEPS_CPU_WEIGHT:
            self.assertEqual(read(cgroup + '/cpu.weight'), '15')
        # the sandbox's processes are in it too
        self.assertGreater(len(read(cgroup + '/cgroup.procs').split()), 1 if SANDBOX else 0)
        e.sdk('cancel', '1', check=0)
        b.communicate(timeout=20)

    def test_a_build_over_its_memory_is_stopped(self):
        e = Env(VIBEOS_DEVD_MEMORY_MAX='64M', VIBEOS_DEVD_SWAP_MAX='0')
        self.addCleanup(e.cleanup)
        e.start()
        e.sdk('init', 'top.example.hog', check=0)
        e.write('top.example.hog', 'meson.build', "project('hog', 'c')\n"
                "custom_target('hog', output: 'hog.txt', build_by_default: true,\n"
                "  command: ['python3', '-c', 'b = b\"x\" * (512 << 20); open(\"@OUTPUT@\", \"w\").write(\"done\")'])\n")
        p = e.sdk('build', 'top.example.hog', timeout=120)
        self.assertEqual(p.returncode, 1, p.stdout)
        self.assertEqual(e.jobs('top.example.hog')[0][2], 'failed')
        self.assertIn('the job was stopped by signal', p.stdout)
        self.assertFalse(os.path.exists(os.path.join(e.build_dir('top.example.hog'), 'hog.txt')))

    def compile_line(self, **caps):
        e = Env(**caps)
        try:
            e.start()
            e.init_plain('top.example.jobs')
            p = e.sdk('build', 'top.example.jobs')
        finally:
            e.cleanup()
        lines = [line for line in p.stdout.splitlines() if line.startswith('$ ') and '(compile)' in line]
        self.assertEqual(len(lines), 1, p.stdout)
        return lines[0]

    def test_the_compile_runs_as_many_jobs_as_the_memory_holds(self):
        # one per 160 MiB of the cap (and never more than ninja's own number, the processors and two): 480M is three
        self.assertTrue(self.compile_line(VIBEOS_DEVD_MEMORY_MAX='480M').endswith(' -j 3'))
        jobs = min((4 << 10) // 160, len(os.sched_getaffinity(0)) + 2)
        self.assertTrue(self.compile_line(VIBEOS_DEVD_MEMORY_MAX='4G').endswith(' -j %d' % jobs))
        # no memory cap: ninja decides
        self.assertNotIn(' -j ', self.compile_line(VIBEOS_DEVD_MEMORY_MAX='infinity'))

    def test_a_build_over_its_tasks_cannot_start_more(self):
        e = Env(VIBEOS_DEVD_TASKS_MAX='24')
        self.addCleanup(e.cleanup)
        e.start()
        e.sdk('init', 'top.example.forks', check=0)
        e.write('top.example.forks', 'meson.build', "project('forks', 'c')\n"
                "custom_target('forks', output: 'forks.txt', build_by_default: true,\n"
                "  command: ['sh', '-c', 'n=0; while [ $n -lt 60 ]; do sleep 5 & n=$((n+1)); done; wait; "
                "echo $n > @OUTPUT@'])\n")
        p = e.sdk('build', 'top.example.forks', timeout=120)
        self.assertRegex(p.stdout, r'(?i)resource temporarily unavailable|cannot fork|fork:')
        self.assertFalse(os.path.exists(os.path.join(e.build_dir('top.example.forks'), 'forks.txt')))


class CapsFailClosed(unittest.TestCase):
    """without a user manager that can apply the caps, nothing runs; turned off, it runs and says so"""

    def test_no_user_manager_runs_nothing(self):
        runtime = tempfile.mkdtemp(prefix='devd-test-runtime-')
        self.addCleanup(lambda: KEEP or shutil.rmtree(runtime, ignore_errors=True))
        e = Env(XDG_RUNTIME_DIR=runtime)
        e.env.pop('VIBEOS_DEVD_CAPS', None)     # asked for, wherever this runs
        self.addCleanup(e.cleanup)
        e.start()
        marker = os.path.join(e.base, 'configured')
        e.init_plain('top.example.capped')
        e.write('top.example.capped', 'meson.build', PLAIN_MESON + "run_command('touch', '%s', check: false)\n" % marker)
        p = e.sdk('build', 'top.example.capped')
        self.assertEqual(p.returncode, 1)
        self.assertIn('resource limits for builds cannot be applied (there is no systemd user manager)', p.stderr)
        time.sleep(1)
        self.assertFalse(os.path.exists(marker))
        self.assertEqual(e.jobs('top.example.capped'), [])
        self.assertIn('"caps" s "missing"',
                      e.call('vibeos.Devd1.Projects', 'GetProject', 's', 'top.example.capped').stdout)

    def test_a_bad_limit_runs_nothing(self):
        e = Env(VIBEOS_DEVD_MEMORY_MAX='1G -p Delegate=yes')
        self.addCleanup(e.cleanup)
        if e.env.get('VIBEOS_DEVD_CAPS') == 'off':
            self.skipTest(NO_CAPS)
        e.start()
        e.init_plain('top.example.capped')
        p = e.sdk('build', 'top.example.capped')
        self.assertEqual(p.returncode, 1)
        self.assertIn('is not a limit', p.stdout)

    def test_caps_turned_off_are_audited_and_in_the_log(self):
        e = Env(VIBEOS_DEVD_CAPS='off')
        self.addCleanup(e.cleanup)
        e.start()
        e.init_plain('top.example.uncapped')
        p = e.sdk('build', 'top.example.uncapped', check=0, timeout=120)
        self.assertIn('[the resource limits are off: this may use all of the memory and the processor]\n', p.stdout)
        self.assertNotIn('systemd-run', p.stdout)
        e.sdk('run', '--follow', 'top.example.uncapped', check=0)
        audit = e.audit()
        self.assertIn(('caps-off', 'top.example.uncapped', 'build'), audit)
        self.assertIn(('caps-off', 'top.example.uncapped', 'run'), audit)
        self.assertIn('"caps" s "off"',
                      e.call('vibeos.Devd1.Projects', 'GetProject', 's', 'top.example.uncapped').stdout)


# ---- the template, against libvibeos -----------------------------------------------------------------------------

def outside_usr(paths):
    """the directories of a library that is not installed (its build and source trees), for the sandbox to bind"""
    return sorted({p for p in paths if p and not p.startswith('/usr/') and os.path.isdir(p)})


@unittest.skipUnless(subprocess.run(['pkg-config', '--exists', 'vibeos-1']).returncode == 0, 'libvibeos is not installed')
class RealTemplate(unittest.TestCase):
    def test_the_template_builds(self):
        flags = subprocess.run(['pkg-config', '--cflags', '--libs', 'vibeos-1'], capture_output=True,
                               text=True).stdout.split()
        pc_dirs = [d for d in os.environ.get('PKG_CONFIG_PATH', '').split(':') if d]
        dirs = outside_usr([f[2:] for f in flags if f.startswith(('-I', '-L'))] + pc_dirs +
                           [os.path.dirname(d) for d in pc_dirs])
        e = Env(VIBEOS_DEVD_SANDBOX_RO=':'.join(dirs))
        self.addCleanup(e.cleanup)
        e.start()
        e.sdk('init', 'top.example.notes', '--name', 'Vibe Notes', check=0)
        p = e.sdk('build', 'top.example.notes', timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertNotIn('warning', p.stdout)
        exe = os.path.join(e.build_dir('top.example.notes'), 'src', 'notes')
        self.assertTrue(os.access(exe, os.X_OK), exe)
        info = e.call('vibeos.Devd1.Projects', 'GetProject', 's', 'top.example.notes').stdout
        self.assertIn('"built" b true', info)
        self.assertIn('"valid" b true', info)


if __name__ == '__main__':
    unittest.main(verbosity=2)
