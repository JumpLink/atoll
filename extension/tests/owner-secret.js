// secret.js against files of the test's own: an /etc/group, the throttle's state file, stand-ins of vibeos-auth (a
// script that takes 1478 and nothing else, and one that cannot run PAM), and a stand-in of vibeos.Shell's lock-type.
// owner-secret.sh runs it.
//
//   A  /etc/group read: a member of vibeos-swipe is Swipe (no secret), one who is not has one, and without the group
//      lock-type alone says ("swipe" is Swipe there, and only there)
//   B  the group file changing (gpasswd's rename over it) is followed, with 'changed'; lock-type changing too
//   C  how it is asked: the pattern by name, anything else the PIN pad
//   D  the count: four wrong are free, the fifth locks out for 30 s, the tenth again, from 11 on every one; the right
//      one starts again; a PIN of 6 digits or more is the length auto-confirm goes by, a shorter one or a pattern not
//   E  the count is kept: a second OwnerSecret (the shell started again) reads it
//   F  check(): vibeos-auth's exit status, 2 without a helper
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import System from 'system';

import {lockoutSeconds, OwnerSecret, swipeMember} from './secret.js';

let failures = 0;
function check(name, ok, detail = '') {
    print(`${ok ? 'PASS' : 'FAIL'} ${name}${detail ? ` (${detail})` : ''}`);
    if (!ok)
        failures++;
}

const dir = GLib.dir_make_tmp('owner-secret-XXXXXX');
const path = name => GLib.build_filenamev([dir, name]);
const write = (name, text) => GLib.file_set_contents(path(name), text);
// gpasswd's way: a new file renamed over the old one
function writeGroup(text) {
    write('group+', text);
    GLib.rename(path('group+'), path('group'));
}
const GROUP = 'root:x:0:\nsudo:x:27:user\nuser:x:1000:\n';

class Settings {
    constructor(type) {
        this.type = type;
        this._handlers = new Map();
        this._next = 1;
    }

    get_string() {
        return this.type;
    }

    connect(_signal, handler) {
        this._handlers.set(this._next, handler);
        return this._next++;
    }

    disconnect(id) {
        this._handlers.delete(id);
    }

    set(type) {
        this.type = type;
        this._handlers.forEach(h => h());
    }
}

function spin(ms) {
    const loop = new GLib.MainLoop(null, false);
    GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
        loop.quit();
        return GLib.SOURCE_REMOVE;
    });
    loop.run();
}

const wait = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));

async function untilTrue(cond, ms) {
    const end = Date.now() + ms;
    while (Date.now() < end && !cond())
        spin(20);
    return cond();
}

async function main() {
    // A
    check('A a member of vibeos-swipe', swipeMember('vibeos-swipe:x:990:other,user\n', 'user') === 1);
    check('A not a member', swipeMember('vibeos-swipe:x:990:other\n', 'user') === 0);
    check('A an empty group', swipeMember('vibeos-swipe:x:990:\n', 'user') === 0);
    check('A a name that only starts the same', swipeMember('vibeos-swipe:x:990:user2\n', 'user') === 0);
    check('A no group', swipeMember(GROUP, 'user') === -1);
    check('A another group with the user', swipeMember('vibeos-swipe-x:x:1:user\n', 'user') === -1);

    writeGroup(`${GROUP}vibeos-swipe:x:990:user\n`);
    const settings = new Settings('pin');
    const secret = new OwnerSecret({groupFile: path('group'), stateFile: path('state/keyguard.json'),
        helpers: [path('auth')], user: 'user', settings});
    check('A in the group: Swipe, no secret', !secret.secure && secret.swipe === 1);
    settings.set('swipe');
    check('A lock-type does not make it secure while in the group', !secret.secure);

    // B
    let changes = 0;
    secret.connect('changed', () => changes++);
    writeGroup(`${GROUP}vibeos-swipe:x:990:\n`);
    check('B out of the group: a secret, followed by the file monitor',
        await untilTrue(() => secret.secure, 3000), `secure ${secret.secure}`);
    check('B ... with changed', changes >= 1, `${changes}`);
    check('B lock-type "swipe" is no Swipe while the group exists', secret.secure);
    writeGroup(GROUP);
    check('B no group: lock-type "swipe" is Swipe', await untilTrue(() => !secret.secure, 3000));
    settings.set('pin');
    check('B no group, lock-type pin: a secret', secret.secure);
    const before = changes;
    settings.set('pattern');
    check('B lock-type changing: changed', changes > before);

    // C
    check('C pattern', secret.kind === 'pattern');
    settings.set('pin');
    check('C pin', secret.kind === 'pin');
    settings.set('something else');
    check('C anything else: the PIN pad', secret.kind === 'pin');
    settings.set('pin');

    // D
    check('D the gatekeeper: 4 free, 30 s at 5 and 10, from 11 each',
        [1, 2, 3, 4].every(n => lockoutSeconds(n) === 0) && lockoutSeconds(5) === 30 && lockoutSeconds(6) === 0 &&
        lockoutSeconds(10) === 30 && lockoutSeconds(11) === 30 && lockoutSeconds(40) === 60 &&
        lockoutSeconds(140) === 86400);
    const timeouts = [1, 2, 3, 4, 5].map(() => secret.failed());
    check('D four wrong are free', timeouts.slice(0, 4).every(t => t === 0), timeouts.join());
    check('D the fifth locks out for 30 s', timeouts[4] === 30 && secret.lockedOut &&
        secret.secondsLeft > 28 && secret.secondsLeft <= 30, `${secret.secondsLeft}`);
    await secret.succeeded('123456', 'pin');
    check('D the right one: the count starts again', secret.failures === 0 && !secret.lockedOut);
    check('D a 6-digit PIN: auto-confirm goes by 6', secret.pinLength === 6);
    await secret.succeeded('1234', 'pin');
    check('D a 4-digit PIN: no auto-confirm', secret.pinLength === 0);
    await secret.succeeded('1234567', 'pin');
    await secret.succeeded('14789', 'pattern');
    check('D a pattern leaves the PIN length', secret.pinLength === 7);
    secret.failed();
    secret.failed();
    // (the writes are async, one after the other: let them finish, away from this job, so theirs can run)
    await wait(200);

    // E
    const again = new OwnerSecret({groupFile: path('group'), stateFile: path('state/keyguard.json'),
        helpers: [path('auth')], user: 'user', settings});
    check('E the count kept across a restart', again.failures === 2 && again.pinLength === 7,
        `${again.failures} ${again.pinLength}`);
    const mode = Gio.File.new_for_path(path('state/keyguard.json')).query_info('unix::mode',
        Gio.FileQueryInfoFlags.NONE, null).get_attribute_uint32('unix::mode') & 0o777;
    check('E the state file is private', mode === 0o600, mode.toString(8));
    again.destroy();

    // F
    write('auth', '#!/bin/sh\nread s\n[ "$s" = 1478 ]\n');
    GLib.spawn_command_line_sync(`chmod 755 ${path('auth')}`);
    check('F the right secret: 0', await secret.check('1478') === 0);
    check('F a wrong one: 1', await secret.check('1479') === 1);
    write('auth', '#!/bin/sh\nexit 2\n');
    check('F PAM could not run: 2', await secret.check('1478') === 2);
    GLib.unlink(path('auth'));
    check('F no vibeos-auth: 2', await secret.check('1478') === 2);
    secret.destroy();
}

let done = false;
main().catch(e => {
    logError(e);
    failures++;
}).finally(() => {
    done = true;
});
while (!done)
    spin(20);
GLib.spawn_command_line_sync(`rm -rf ${dir}`);
print(failures ? `${failures} FAILED` : 'ALL PASSED');
System.exit(failures ? 1 : 0);
