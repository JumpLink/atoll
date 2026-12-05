// The shell's colours following the system theme (theme.js, palette.js, contrast.js), on settings of the test's own
// (GSettings' keyfile backend, vibeos.Theme's schema): every colour of the palette is the stored palettes' tone it is
// named for, in place (the same arrays), with the colours baked into actors (themed()) set again and everything drawn
// again, at once; the colours that are not the theme's never change; a seed set without vibeos-theme --apply has the
// shell run it (once for that seed, even when it fails); High contrast over the theme takes its own tones. With the
// real vibeos-theme (VIBEOS_THEME_TOOL), also: the colours the shell has before it knows the theme's are the default
// seed's to the byte. theme-colors.sh runs it.
import GLib from 'gi://GLib';
import Gio from 'gi://Gio';
import System from 'system';

import {stage, DrawingArea, Widget} from './gi-St.js';
import * as P from './palette.js';
import {SystemTheme} from './theme.js';
import {HighContrast} from './contrast.js';

let failed = 0;
function check(ok, what) {
    if (!ok) {
        failed++;
        printerr(`theme-colors: FAIL: ${what}`);
    }
}

const tool = ARGV[0];
const real = ARGV[1] === 'real';
const counter = ARGV[2];
const theme = new Gio.Settings({schema_id: 'vibeos.Theme'});
const a11y = new Gio.Settings({schema_id: 'org.gnome.desktop.a11y.interface'});

const GROUPS = {Color: P.Color, TabletShade: P.TabletShade, TabletTaskbar: P.TabletTaskbar, BackGesture: P.BackGesture};
const FIXED = ['white', 'black', 'batteryGood', 'batteryMedium', 'batteryLow', 'batteryCritical'];

// the stage: drawing areas and plain actors, all of which must be drawn again after a change
const areas = [new DrawingArea(), new DrawingArea()];
const plain = new Widget();
stage.add_child(areas[0]);
stage.add_child(plain);
plain.add_child(areas[1]);
const repaints = () => areas.map(a => a.repaints).join(',') + `/${plain.redraws}`;

// a baked colour: an actor's style made from Color.primary, set again by themed()
const actor = new Widget();
P.themed(actor, () => (actor.style = `background-color: ${P.rgba(P.Color.primary)};`));
const gone = new Widget();
let goneRuns = 0;
P.themed(gone, () => goneRuns++);
gone.destroy();

function settle(ms = 0) {
    const ctx = GLib.MainContext.default();
    const end = GLib.get_monotonic_time() + ms * 1000;
    do {
        while (ctx.iteration(false))
            ;
        if (ms)
            GLib.usleep(10000);
    } while (GLib.get_monotonic_time() < end);
}

// waits until `cond`, at most `s` seconds
function until(cond, s = 20) {
    const end = GLib.get_monotonic_time() + s * 1e6;
    while (!cond() && GLib.get_monotonic_time() < end)
        settle(20);
    return cond();
}

function runs() {
    try {
        return new TextDecoder().decode(GLib.file_get_contents(counter)[1]).split('\n').filter(l => l).length;
    } catch {
        return 0;
    }
}

function apply(args = []) {
    const proc = Gio.Subprocess.new([tool, ...args, '--apply'], Gio.SubprocessFlags.NONE);
    proc.wait_check(null);
}

const stored = () => theme.get_value('dark-tones').deepUnpack();
const snapshot = () => Object.fromEntries(Object.entries(GROUPS).flatMap(([g, group]) =>
    Object.entries(group).map(([k, v]) => [`${g}.${k}`, v.slice(0, 3).join(',')])));
const identity = Object.fromEntries(Object.entries(GROUPS).flatMap(([g, group]) =>
    Object.entries(group).map(([k, v]) => [`${g}.${k}`, v])));

// every colour is its tone of the stored palettes (High contrast's where it has one), the fixed ones as they were
function checkColors(what, highContrast = false) {
    const tones = stored();
    for (const [g, group] of Object.entries(GROUPS)) {
        for (const [k, v] of Object.entries(group)) {
            if (v !== identity[`${g}.${k}`])
                check(false, `${what}: ${g}.${k} is a new array: a module that took it keeps the old one`);
            const spec = g === 'Color' && highContrast && P.HIGH_CONTRAST_TONES[k] || P.TONES[g]?.[k];
            if (!spec)
                continue;
            const want = P.toneColor(tones, spec).join(',');
            check(v.slice(0, 3).join(',') === want, `${what}: ${g}.${k} is ${v.slice(0, 3)}, not ${want} (${spec})`);
        }
    }
    check(P.TabletShade.card === P.Color.surfaceContainer, `${what}: the tablet's card is no longer the container`);
    check(P.SurfaceEffect[1][0] === P.Color.neutral1_500_l6, `${what}: a surface effect lost its colour`);
    check(actor.style === `background-color: ${P.rgba(P.Color.primary)};`,
        `${what}: the baked style was not set again: ${actor.style}`);
}

const initial = snapshot();
const fixed = FIXED.map(k => P.Color[k].join(',')).join(' ');

// 1. a system whose theme was never stored: the default colours, and the shell stores the theme itself
check(stored().accent1 === undefined, 'the test starts with a theme stored');
const system = new SystemTheme({tool, wait: 300});
const contrast = new HighContrast();
check(JSON.stringify(snapshot()) === JSON.stringify(initial), 'colours changed with nothing stored');
check(system.stale, 'nothing stored, yet the stored colours are not stale');
const before = repaints();
check(until(() => stored().accent1?.length === 101), 'the shell never stored the theme (vibeos-theme --apply)');
check(until(() => !system.stale), 'the stored theme is still stale');
settle(100);
check(runs() === 1, `vibeos-theme ran ${runs()} times for one stale theme`);
checkColors('the first theme');
check(repaints() !== before, 'nothing was drawn again after the colours changed');
if (real) {
    // the default seed's colours, computed, are the ones the shell has before it knows them
    const now = snapshot();
    for (const [k, v] of Object.entries(initial))
        check(now[k] === v, `the default seed's ${k} is ${now[k]}, but the shell starts with ${v}`);
}

// 2. Settings: the seed set, then vibeos-theme --apply run (as ns-pages.c does): the shell runs nothing of its own
const primaryBefore = P.Color.primary.join(',');
const repaintsBefore = repaints();
theme.set_uint('seed', 0xe62d42);
Gio.Settings.sync();
apply();
check(until(() => P.Color.primary.join(',') !== primaryBefore), 'a new seed never reached the shell');
settle(600);
check(runs() === 2, `the shell ran vibeos-theme itself after Settings had (${runs()} runs, 2 expected)`);
checkColors('a preset picked');
check(repaints() !== repaintsBefore, 'nothing was drawn again after a new seed');
check(goneRuns === 1, `a destroyed actor's colours were set again (${goneRuns} runs)`);
check(FIXED.map(k => P.Color[k].join(',')).join(' ') === fixed, 'a fixed colour changed with the theme');

// 3. the seed set some other way (gsettings): stale, and the shell runs vibeos-theme once for it
const primaryRed = P.Color.primary.join(',');
theme.set_uint('seed', 0x3a944a);
check(until(() => P.Color.primary.join(',') !== primaryRed), 'a seed set without --apply never reached the shell');
check(until(() => !system.stale), 'a seed set without --apply stayed stale');
settle(600);
check(runs() === 3, `vibeos-theme ran ${runs()} times, 3 expected`);
checkColors('a seed set without --apply');

// 4. High contrast over the theme: its own tones of the same palettes, and back
a11y.set_boolean('high-contrast', true);
check(until(() => P.isHighContrast()), 'High contrast never reached the shell');
checkColors('High contrast', true);
check(P.SurfaceEffect[1][1] > 0.9, 'High contrast left the translucent fills translucent');
a11y.set_boolean('high-contrast', false);
check(until(() => !P.isHighContrast()), 'High contrast never went');
checkColors('High contrast off');

// 5. a vibeos-theme that fails, then one that stores what it computed from other inputs (a newer `applied` each
// time, so every run is a change): each tried once for the seed, never again in a loop
const dir = GLib.path_get_dirname(counter);
const broken = GLib.build_filenamev([dir, 'broken-tool']);
GLib.file_set_contents(broken, `#!/bin/sh\necho run >> "${counter}"\nexit 1\n`);
GLib.chmod(broken, 0o755);
system._tool = broken;
theme.set_uint('seed', 0x9141ac);
settle(2500);
check(runs() === 4, `a failing vibeos-theme ran ${runs()} times, once expected`);
check(system.stale, 'a failed vibeos-theme left the theme not stale');
const wrong = GLib.build_filenamev([dir, 'wrong-tool.js']);
GLib.file_set_contents(wrong, `import Gio from 'gi://Gio'; import GLib from 'gi://GLib';
const s = new Gio.Settings({schema_id: 'vibeos.Theme'});
s.set_value('applied', new GLib.Variant('(usdb)', [GLib.get_monotonic_time() % 1000000, 'other', 0, false]));
Gio.Settings.sync();`);
GLib.file_set_contents(broken, `#!/bin/sh\necho run >> "${counter}"\nexec gjs -m "${wrong}"\n`);
theme.set_uint('seed', 0xb5835a);
settle(4000);
check(runs() === 5, `a vibeos-theme storing other inputs ran ${runs()} times, once expected`);
check(system.stale, 'colours for other inputs were taken as the theme\'s');

// 6. taken down: the default colours again
system.destroy();
contrast.destroy();
check(JSON.stringify(snapshot()) === JSON.stringify(initial), 'the default colours did not come back when it ended');

if (failed) {
    printerr(`theme-colors: ${failed} failed`);
    System.exit(1);
}
print(`theme-colors: ok (${real ? 'vibeos-theme' : 'a stand-in for vibeos-theme'}, ${P.themedCount()} baked colours)`);
