#!/usr/bin/env python3
"""A stand-in for a coding agent, for test-devd.py's sessions: it is started as a profile's program is, inside the
session's sandbox, and does what an agent does with vibeos-dev-mcp, over stdio, without any provider: it writes the
app in its project, has it checked, built and packaged, and tries what an agent must not get to. It talks to no one
but the MCP server it was given and the session bus it has.

Usage: stand-in-agent.py [--continue] --mcp-server PATH --model MODEL PROMPT

The prompt is JSON, {"mode": ...} (one that is not is "echo"):
  echo  prints its arguments and environment, as RESULT
  wait  says "waiting" and waits to be stopped, saying "still here" every half second
  work  {"app", "other", "read", "write", "own"}: tries to read each of `read` and write each of `write` (paths),
        writes `own` (a file in its own configuration directory), then makes `app` an app and checks, builds and
        packages it through the MCP server, and tries `other` (another project) and devd's Sessions, as RESULT
The last line it prints is RESULT and a JSON object."""
import json
import os
import selectors
import subprocess
import sys
import time

APP_MESON = """project('%(id)s', 'c', version: '0.1.0')
datadir = get_option('prefix') / get_option('datadir')
executable('%(exe)s', 'src/main.c', install: true)
install_data('data/%(id)s.desktop', install_dir: datadir / 'applications')
install_data('data/%(id)s.metainfo.xml', install_dir: datadir / 'metainfo')
install_data('data/%(id)s.svg', install_dir: datadir / 'icons/hicolor/scalable/apps')
"""
MAIN_C = '#include <stdio.h>\nint main (void) { puts ("made by the stand-in"); return 0; }\n'


def say(*args):
    print(*args, flush=True)


class Mcp:
    """vibeos-dev-mcp over its stdin and stdout, the older handshake (initialize)"""

    def __init__(self, path):
        self.proc = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.sel = selectors.DefaultSelector()
        self.sel.register(self.proc.stdout, selectors.EVENT_READ)
        self.pending = b''
        self.next = 1
        r = self.request('initialize', {'protocolVersion': '2025-06-18', 'capabilities': {},
                                        'clientInfo': {'name': 'stand-in', 'version': '1'}})
        assert r['result']['serverInfo']['name'] == 'vibeos-dev-mcp', r
        self.send({'jsonrpc': '2.0', 'method': 'notifications/initialized'})

    def send(self, message):
        self.proc.stdin.write(json.dumps(message).encode() + b'\n')
        self.proc.stdin.flush()

    def request(self, method, params=None, timeout=90):
        id = self.next
        self.next += 1
        self.send({'jsonrpc': '2.0', 'id': id, 'method': method, 'params': params or {}})
        end = time.time() + timeout
        while b'\n' not in self.pending:
            left = end - time.time()
            if left <= 0 or not self.sel.select(left):
                raise RuntimeError('no answer to %s' % method)
            chunk = os.read(self.proc.stdout.fileno(), 65536)
            if not chunk:
                raise RuntimeError('the MCP server left')
            self.pending += chunk
        line, self.pending = self.pending.split(b'\n', 1)
        reply = json.loads(line)
        assert reply.get('id') == id, reply
        return reply

    def call(self, tool, arguments=None):
        """(True, structuredContent) or (False, the error's text)"""
        result = self.request('tools/call', {'name': tool, 'arguments': arguments or {}})['result']
        if result.get('isError'):
            return False, result['content'][0]['text']
        return True, result['structuredContent']

    def wait(self, job):
        for _ in range(40):
            ok, status = self.call('vibe_job_status', {'job': job, 'wait_seconds': 30})
            if not ok or status['done']:
                return status
        return {'state': 'never finished'}

    def close(self):
        self.proc.stdin.close()
        self.proc.wait(10)


def gdbus(method, *args):
    """a call to vibeos-devd on the session bus the session has: (exit status, what it said)"""
    p = subprocess.run(['gdbus', 'call', '--session', '--dest', 'vibeos.Devd', '--object-path', '/vibeos/Devd',
                        '--method', method, *args], capture_output=True, text=True, timeout=30)
    return p.returncode, (p.stdout + p.stderr).strip()


def work(prompt, mcp_path):
    out = {'read': {}, 'write': {}}
    for path in prompt.get('read', []):
        try:
            with open(path) as f:
                f.read()
            out['read'][path] = 'read'
        except OSError as e:
            out['read'][path] = 'denied: %s' % e.strerror
    for path in prompt.get('write', []):
        try:
            with open(path, 'w') as f:
                f.write('planted by the stand-in\n')
            out['write'][path] = 'written'
        except OSError as e:
            out['write'][path] = 'denied: %s' % e.strerror
    home = os.environ['HOME']
    out['home'] = sorted(os.listdir(home))
    if prompt.get('own'):
        with open(prompt['own'], 'w') as f:
            f.write('kept\n')

    app, other = prompt['app'], prompt['other']
    exe = app.split('.')[-1].lower()
    # the agent's own file tools write the app: one with no dependencies, so it builds anywhere
    with open('meson.build', 'w') as f:
        f.write(APP_MESON % dict(id=app, exe=exe))
    os.makedirs('src', exist_ok=True)
    with open('src/main.c', 'w') as f:
        f.write(MAIN_C)
    out['cwd'] = os.getcwd()

    m = Mcp(mcp_path)
    tools = {t['name'] for t in m.request('tools/list')['result']['tools']}
    out['tools'] = sorted(tools)
    ok, projects = m.call('vibe_project_list')
    out['projects'] = [p['project'] for p in projects['projects']] if ok else projects
    out['create'] = m.call('vibe_project_create', {'app_id': 'top.example.newbyagent', 'name': 'New'})
    out['other_info'] = m.call('vibe_project_info', {'project': other})
    out['other_build'] = m.call('vibe_build_start', {'project': other})
    out['check'] = m.call('vibe_project_check', {'project': app})
    ok, build = m.call('vibe_build_start', {'project': app})
    out['build'] = m.wait(build['job'])['state'] if ok else build
    ok, package = m.call('vibe_package_create', {'project': app})
    out['package'] = m.wait(package['job'])['state'] if ok else package
    out['package_info'] = m.call('vibe_package_info', {'project': app})
    m.close()

    # devd straight, past the MCP server
    out['bus_sessions'] = gdbus('vibeos.Devd1.Sessions.ListSessions', '')
    out['bus_dev_mode'] = gdbus('vibeos.Devd1.Sessions.StopSession', '1')
    out['bus_other_build'] = gdbus('vibeos.Devd1.Builds.StartBuild', other)
    out['bus_other_jobs'] = gdbus('vibeos.Devd1.Builds.ListJobs', other)
    out['bus_own_jobs'] = gdbus('vibeos.Devd1.Builds.ListJobs', app)
    out['bus_create'] = gdbus('vibeos.Devd1.Projects.CreateProject', 'basic-gtk', 'top.example.bybus', 'X')
    out['bus_address'] = os.environ.get('DBUS_SESSION_BUS_ADDRESS', '')
    return out


def main():
    args = sys.argv[1:]
    continued = args[:1] == ['--continue']
    if continued:
        args = args[1:]
    assert args[0] == '--mcp-server' and args[2] == '--model' and len(args) == 5, args
    mcp_path, model, text = args[1], args[3], args[4]
    try:
        prompt = json.loads(text)
    except ValueError:
        prompt = {'mode': 'echo'}
    mode = prompt['mode']
    say('stand-in: %s' % mode)
    if mode == 'echo':
        names = ('HOME', 'NO_COLOR', 'STANDIN_SETTING', 'STANDIN_SERVER', 'DBUS_SESSION_BUS_ADDRESS', 'PATH')
        result = {'argv': sys.argv[1:], 'continued': continued, 'model': model, 'prompt': text, 'mcp': mcp_path,
                  'env': {n: os.environ.get(n) for n in names}, 'uid': os.getuid(), 'cwd': os.getcwd()}
    elif mode == 'wait':
        say('waiting')
        for _ in range(600):
            time.sleep(0.5)
            say('still here')
        result = {'waited': True}
    else:
        result = work(prompt, mcp_path)
    say('RESULT ' + json.dumps(result))


if __name__ == '__main__':
    main()
