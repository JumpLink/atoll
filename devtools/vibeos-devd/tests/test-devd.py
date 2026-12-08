#!/usr/bin/env python3
"""vibeos-devd and vibe-sdk end to end, on a private session bus (run under dbus-run-session): a project from the
template, its checks, builds that succeed, fail, queue, are cancelled and time out, runs, and a daemon that is
stopped under a job. Usage: test-devd.py VIBEOS-DEVD VIBE-SDK TEMPLATES"""
import os
import shutil
import signal
import subprocess
import sys
import tempfile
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
    "  command: ['sh', '-c', 'echo sleeping; sleep %d; echo done > @OUTPUT@'])\n")


class Env:
    """a daemon on the private bus, with its own root"""

    def __init__(self, **extra):
        self.root = tempfile.mkdtemp(prefix='devd-test-')
        self.env = dict(os.environ, VIBEOS_DEVD_ROOT=self.root, VIBEOS_SDK_TEMPLATES=TEMPLATES,
                        VIBEOS_DEVD_IDLE='0')
        self.env.update(extra)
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

    def project(self, app_id):
        return os.path.join(self.root, 'projects', app_id)

    def write(self, app_id, relative, text):
        with open(os.path.join(self.project(app_id), relative), 'w') as f:
            f.write(text)

    def init_plain(self, app_id, source=HELLO % 0):
        """a project with no dependencies, so it builds anywhere"""
        self.sdk('init', app_id, check=0)
        self.write(app_id, 'meson.build', PLAIN_MESON)
        self.write(app_id, 'src/meson.build', PLAIN_SRC_MESON % app_id.split('.')[-1].lower())
        self.write(app_id, 'src/main.c', source)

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
        subprocess.run(['pkill', '-KILL', '-f', self.root], capture_output=True)
        shutil.rmtree(self.root, ignore_errors=True)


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
        for f in ('vibeos-app.yaml', 'meson.build', 'src/main.c', 'src/meson.build', 'AGENTS.md',
                  'data/top.example.notes.desktop', 'data/top.example.notes.metainfo.xml', 'data/top.example.notes.svg'):
            self.assertTrue(os.path.isfile(os.path.join(root, f)), f)
        for dirpath, _, files in os.walk(root):
            for name in files:
                self.assertNotIn('@APP_', name)
                with open(os.path.join(dirpath, name)) as f:
                    self.assertNotIn('@APP_', f.read(), name)
        with open(os.path.join(root, 'vibeos-app.yaml')) as f:
            text = f.read()
        self.assertIn('id: top.example.notes', text)
        self.assertIn('name: "Vibe Notes"', text)
        self.assertTrue(os.listdir(os.path.join(self.e.root, 'projects')) == ['top.example.notes'])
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
        self.assertFalse(os.path.exists(os.path.join(self.e.root, 'projects')) and
                         os.listdir(os.path.join(self.e.root, 'projects')))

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
        os.remove(os.path.join(self.e.project('top.example.a'), 'meson.build'))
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
        other = os.path.join(self.e.root, 'copy')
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
            p = subprocess.run(['busctl', '--user', 'call', 'vibeos.Devd', '/vibeos/Devd', *call],
                               capture_output=True, text=True)
            self.assertNotEqual(p.returncode, 0, call)

    # ---- jobs ----

    def test_build_and_run(self):
        self.e.init_plain('top.example.hello')
        p = self.e.sdk('build', 'top.example.hello')
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('$ meson setup', p.stdout)
        self.assertIn('$ meson compile', p.stdout)
        self.assertIn('[succeeded, exit status 0]', p.stdout)
        p = self.e.sdk('run', '--follow', 'top.example.hello')
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('hello from run', p.stdout)
        self.assertEqual([j[1:] for j in self.e.jobs('top.example.hello')], [['run', 'succeeded', '0'], ['build', 'succeeded', '0']])
        # a second build only compiles
        p = self.e.sdk('build', 'top.example.hello')
        self.assertEqual(p.returncode, 0)
        self.assertNotIn('meson setup', p.stdout)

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
        full = self.e.sdk('log', '1', check=0).stdout
        self.assertIn('[succeeded, exit status 0]', full)
        p = subprocess.run(['busctl', '--user', 'call', 'vibeos.Devd', '/vibeos/Devd', 'vibeos.Devd1.Builds',
                            'GetJobLog', 'ut', '1', str(len(full) - 4)], capture_output=True, text=True)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertTrue(p.stdout.startswith('ayt 4 '), p.stdout)

    def test_cancel_a_build(self):
        self.e.init_slow('top.example.slow', 30)
        b = self.e.sdk_bg('build', 'top.example.slow')
        self.e.wait_state('top.example.slow', 'running')
        start = time.time()
        self.e.sdk('cancel', '1', check=0)
        out, _ = b.communicate(timeout=20)
        self.assertEqual(b.returncode, 1, out)
        self.assertLess(time.time() - start, 15, 'the sleeping children were not stopped with it')
        self.assertEqual(self.e.jobs('top.example.slow')[0][2], 'cancelled')
        self.assertIn('[cancelled', out)
        # and nothing of it is left running
        self.assertNotEqual(subprocess.run(['pgrep', '-f', 'sleep 30'], capture_output=True).returncode, 0)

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
        r = subprocess.run(['busctl', '--user', 'call', 'vibeos.Devd', '/vibeos/Devd', 'vibeos.Devd1.Builds',
                            'StartBuild', 's', 'top.example.slow'], capture_output=True, text=True)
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
        e.init_slow('top.example.slow', 8)
        b = e.sdk_bg('build', 'top.example.slow')
        e.wait_state('top.example.slow', 'running')
        e.devd.kill()
        e.devd.wait()
        b.communicate(timeout=30)
        e.start()
        self.assertEqual(e.jobs('top.example.slow')[0][2], 'failed')
        # and the project builds again
        e.write('top.example.slow', 'meson.build', SLOW_MESON % 1)
        p = e.sdk('build', 'top.example.slow', timeout=120)
        self.assertEqual(p.returncode, 0, p.stdout)
        self.assertEqual([j[0] for j in e.jobs('top.example.slow')], ['2', '1'])

    def test_a_terminated_daemon_takes_its_jobs_with_it(self):
        e = Env()
        self.addCleanup(e.cleanup)
        e.start()
        e.init_slow('top.example.slow', 30)
        b = e.sdk_bg('build', 'top.example.slow')
        e.wait_state('top.example.slow', 'running')
        e.stop()
        b.communicate(timeout=30)
        e.start()
        self.assertEqual(e.jobs('top.example.slow')[0][2], 'cancelled')
        time.sleep(0.5)
        self.assertNotEqual(subprocess.run(['pgrep', '-f', 'sleep 30'], capture_output=True).returncode, 0)


@unittest.skipUnless(subprocess.run(['pkg-config', '--exists', 'vibeos-1']).returncode == 0, 'libvibeos is not installed')
class RealTemplate(unittest.TestCase):
    def test_the_template_builds(self):
        e = Env()
        self.addCleanup(e.cleanup)
        e.start()
        e.sdk('init', 'top.example.notes', '--name', 'Vibe Notes', check=0)
        p = e.sdk('build', 'top.example.notes', timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertNotIn('warning', p.stdout)
        exe = os.path.join(e.root, 'cache', 'build', 'top.example.notes', 'src', 'notes')
        self.assertTrue(os.access(exe, os.X_OK), exe)
        info = subprocess.run(['busctl', '--user', 'call', 'vibeos.Devd', '/vibeos/Devd', 'vibeos.Devd1.Projects',
                               'GetProject', 's', 'top.example.notes'], capture_output=True, text=True).stdout
        self.assertIn('"built" b true', info)
        self.assertIn('"valid" b true', info)


if __name__ == '__main__':
    unittest.main(verbosity=2)
