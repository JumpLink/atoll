// admin-agent-polkitd.js (admin-agent.sh runs it beside the shell): polkitd's org.freedesktop.PolicyKit1 on the test's
// own system bus, as far as an agent sees it. Each agent registered and unregistered is written to the file ARGV[0]
// ("register SENDER PATH", "unregister SENDER PATH", one line each), and a second one for the session is refused, as
// polkitd refuses it. At /vibeos/test, vibeos.test.Polkitd.Begin(action, message) asks the agent registered for the
// owner's authorization (BeginAuthentication, as polkitd does for Software or pkexec); its answer is written to the
// file too ("answered ok", "answered error MESSAGE"). With a number ARGV[1], that many registrations after the first
// agent unregistered are refused ("refused SENDER PATH"), as when polkitd is starting again.
// vibeos.test.Polkitd.Check(action, program) is a pkexec of program under action as polkitd decides it, for the test's
// user in the active local session on seat0: 45-vibeos-swipe.rules in this file's directory first (as polkitd runs
// it, the user's groups from the group file there), then the action's allow_active from org.vibeos.ssh.policy there.
// Its decision is written ("check ACTION: the rules say yes", "check ACTION: the policy says auth_admin"); yes is
// "answered ok" at once, no "answered error not authorized", and auth_* asks the agent as Begin does, with the
// policy's message.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

const [logFile, refusals = '0'] = ARGV;
const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const read = name => new TextDecoder().decode(GLib.file_get_contents(`${DIR}/${name}`)[1]);
let refuse = Number(refusals);
let unregistered = false;
// the exported objects, kept: one only a block holds is collected, and its path is gone from the bus
const exported = [];
// the agent registered: {sender, path}
let agent = null;
let cookies = 0;

function append(line) {
    const stream = Gio.File.new_for_path(logFile).append_to(Gio.FileCreateFlags.NONE, null);
    stream.write_all(new TextEncoder().encode(`${line}\n`), null);
    stream.close(null);
}

const SUBJECT = '(sa{sv})';
const AUTHORITY_IFACE = `<node>
  <interface name="org.freedesktop.PolicyKit1.Authority">
    <method name="RegisterAuthenticationAgent">
      <arg type="${SUBJECT}" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/>
    </method>
    <method name="RegisterAuthenticationAgentWithOptions">
      <arg type="${SUBJECT}" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/>
      <arg type="a{sv}" direction="in"/>
    </method>
    <method name="UnregisterAuthenticationAgent">
      <arg type="${SUBJECT}" direction="in"/><arg type="s" direction="in"/>
    </method>
  </interface>
</node>`;

function register(invocation, path) {
    const sender = invocation.get_sender();
    if (agent) {
        append(`refused ${sender} ${path}`);
        invocation.return_dbus_error('org.freedesktop.PolicyKit1.Error.Failed',
            'An authentication agent already exists for the given subject');
        return;
    }
    if (unregistered && refuse > 0) {
        refuse--;
        append(`refused ${sender} ${path}`);
        invocation.return_dbus_error('org.freedesktop.PolicyKit1.Error.Failed', 'polkitd is starting (a stand-in)');
        return;
    }
    agent = {sender, path};
    append(`register ${sender} ${path}`);
    invocation.return_value(null);
}

const authority = Gio.DBusExportedObject.wrapJSObject(AUTHORITY_IFACE, {
    RegisterAuthenticationAgentAsync([, , path], invocation) {
        register(invocation, path);
    },
    RegisterAuthenticationAgentWithOptionsAsync([, , path], invocation) {
        register(invocation, path);
    },
    UnregisterAuthenticationAgentAsync([, path], invocation) {
        const sender = invocation.get_sender();
        if (agent?.sender !== sender || agent?.path !== path) {
            invocation.return_dbus_error('org.freedesktop.PolicyKit1.Error.Failed', 'No such authentication agent');
            return;
        }
        agent = null;
        unregistered = true;
        append(`unregister ${sender} ${path}`);
        invocation.return_value(null);
    },
});
authority.export(Gio.DBus.system, '/org/freedesktop/PolicyKit1/Authority');
exported.push(authority);

const TEST_IFACE = `<node>
  <interface name="vibeos.test.Polkitd">
    <method name="Begin"><arg type="s" direction="in"/><arg type="s" direction="in"/></method>
    <method name="Check"><arg type="s" direction="in"/><arg type="s" direction="in"/></method>
  </interface>
</node>`;

// the agent registered asked for the owner's authorization, as polkitd asks it
function begin(action, message) {
    if (!agent)
        throw new Error('no authentication agent');
    append(`begin ${action}`);
    const identity = ['unix-user', {uid: new GLib.Variant('u', new Gio.Credentials().get_unix_user())}];
    Gio.DBus.system.call(agent.sender, agent.path, 'org.freedesktop.PolicyKit1.AuthenticationAgent',
        'BeginAuthentication', new GLib.Variant('(sssa{ss}sa(sa{sv}))',
            [action, message, 'dialog-password', {}, `cookie-${++cookies}`, [identity]]),
        null, Gio.DBusCallFlags.NONE, 600000, null, (bus, res) => {
            try {
                bus.call_finish(res);
                append('answered ok');
            } catch (e) {
                append(`answered error ${e.message}`);
            }
        });
}

// polkitd's decision on pkexec running @program under @actionId: {by, result, message}
const Result = {NOT_HANDLED: 'not_handled', YES: 'yes', NO: 'no', AUTH_SELF: 'auth_self',
    AUTH_SELF_KEEP: 'auth_self_keep', AUTH_ADMIN: 'auth_admin', AUTH_ADMIN_KEEP: 'auth_admin_keep'};
function decide(actionId, program) {
    const rules = [];
    // eslint-disable-next-line no-new-func
    new Function('polkit', read('45-vibeos-swipe.rules'))({Result, addRule: f => rules.push(f), addAdminRule() {},
        log() {}, spawn() {
            throw new Error('the rules spawn nothing');
        }});
    const user = GLib.get_user_name();
    const groups = read('group').split('\n').map(l => l.split(':')).filter(f => f.length >= 4);
    const subject = {user, local: true, active: true, seat: 'seat0', session: 'c1', pid: 1,
        isInGroup: g => groups.some(f => f[0] === g && f[3].split(',').includes(user)), isInNetGroup: () => false};
    const details = {program, command_line: program};
    const action = {id: actionId, lookup: k => details[k]};
    for (const rule of rules) {
        const result = rule(action, subject);
        if (result !== undefined && result !== Result.NOT_HANDLED)
            return {by: 'the rules', result};
    }
    const policy = read('org.vibeos.ssh.policy');
    const block = [...policy.matchAll(/<action id="([^"]+)">([\s\S]*?)<\/action>/g)].find(m => m[1] === actionId)?.[2];
    if (!block)
        return {by: 'no policy', result: Result.NO};
    return {by: 'the policy', result: /<allow_active>\s*(\S+?)\s*<\/allow_active>/.exec(block)?.[1] ?? Result.NO,
        message: /<message[^>]*>([^<]*)<\/message>/.exec(block)?.[1] ?? ''};
}

const test = Gio.DBusExportedObject.wrapJSObject(TEST_IFACE, {
    Begin(action, message) {
        begin(action, message);
    },
    Check(action, program) {
        const {by, result, message} = decide(action, program);
        append(`check ${action}: ${by} say${by === 'the rules' ? '' : 's'} ${result}`);
        if (result === Result.YES)
            append('answered ok');
        else if (!result.startsWith('auth_'))
            append('answered error not authorized');
        else
            begin(action, message);
    },
});
test.export(Gio.DBus.system, '/vibeos/test');
exported.push(test);

Gio.bus_own_name_on_connection(Gio.DBus.system, 'org.freedesktop.PolicyKit1', Gio.BusNameOwnerFlags.NONE, null, null);

new GLib.MainLoop(null, false).run();
