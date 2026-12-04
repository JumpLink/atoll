// admin-agent-polkitd.js (admin-agent.sh runs it beside the shell): polkitd's org.freedesktop.PolicyKit1 on the test's
// own system bus, as far as an agent sees it. Each agent registered and unregistered is written to the file ARGV[0]
// ("register SENDER PATH", "unregister SENDER PATH", one line each), and a second one for the session is refused, as
// polkitd refuses it. At /vibeos/test, vibeos.test.Polkitd.Begin(action, message) asks the agent registered for the
// owner's authorization (BeginAuthentication, as polkitd does for Software or pkexec); its answer is written to the
// file too ("answered ok", "answered error MESSAGE"). With a number ARGV[1], that many registrations after the first
// agent unregistered are refused ("refused SENDER PATH"), as when polkitd is starting again.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

const [logFile, refusals = '0'] = ARGV;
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
  </interface>
</node>`;

const test = Gio.DBusExportedObject.wrapJSObject(TEST_IFACE, {
    Begin(action, message) {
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
    },
});
test.export(Gio.DBus.system, '/vibeos/test');
exported.push(test);

Gio.bus_own_name_on_connection(Gio.DBus.system, 'org.freedesktop.PolicyKit1', Gio.BusNameOwnerFlags.NONE, null, null);

new GLib.MainLoop(null, false).run();
