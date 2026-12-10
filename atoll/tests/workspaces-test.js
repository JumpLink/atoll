// workspaces.sh's test: shell-atoll/workspaces.js with settings of its own (a stand-in per schema), on gjs alone.
//   A  the values VibeOS's stack.js leaves (dynamic-workspaces false, num-workspaces 1) are reset, logged, and the
//      shell asked to lay out again
//   B  values the user set otherwise (dynamic true, num-workspaces 6) stay, and keys never set stay unset
//   C  only the stale key is reset when the other one is the user's
import GLib from 'gi://GLib';

import {resetStackLeftovers} from '../shell-atoll/workspaces.js';

let failures = 0;
function check(name, ok, detail = '') {
    console.log(`TEST ${ok ? 'PASS' : 'FAIL'} ${name} ${detail}`);
    if (!ok)
        failures++;
}

function fake(initial) {
    const user = {...initial};
    const settingsFor = schema => ({
        get_user_value: key => user[`${schema} ${key}`] ?? null,
        reset: key => delete user[`${schema} ${key}`],
    });
    return {user, settingsFor};
}
const bool = b => GLib.Variant.new_boolean(b);
const int = i => GLib.Variant.new_int32(i);
const DYN = 'org.gnome.mutter dynamic-workspaces';
const NUM = 'org.gnome.desktop.wm.preferences num-workspaces';

let s = fake({[DYN]: bool(false), [NUM]: int(1)});
let relayouts = 0;
let reset = resetStackLeftovers(s.settingsFor, () => relayouts++);
check('A: VibeOS\'s stack values are reset', reset.length === 2 && !s.user[DYN] && !s.user[NUM], reset.join(','));
check('A: the shell lays out again, once', relayouts === 1, `${relayouts}`);

s = fake({[DYN]: bool(true), [NUM]: int(6)});
relayouts = 0;
reset = resetStackLeftovers(s.settingsFor, () => relayouts++);
check('B: nothing reset, no layout', relayouts === 0, `${relayouts}`);
check('B: the user\'s own values stay', reset.length === 0 && s.user[DYN].get_boolean() && s.user[NUM].get_int32() === 6);

s = fake({});
reset = resetStackLeftovers(s.settingsFor);
check('B: unset keys stay unset', reset.length === 0 && Object.keys(s.user).length === 0);

s = fake({[DYN]: bool(false), [NUM]: int(6)});
reset = resetStackLeftovers(s.settingsFor);
check('C: only the stale key is reset', reset.length === 1 && !s.user[DYN] && s.user[NUM].get_int32() === 6);

console.log(failures ? `${failures} FAILED` : 'ALL PASSED');
imports.system.exit(failures ? 1 : 0);
