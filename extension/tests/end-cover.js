// The end cover (endcover.js, end-cover.sh runs this on a copy with stand-ins): where the boot splash's pictures go on
// each monitor, and the order of a power off: the cover up and every input taken at once, the system asked once it has
// been on screen SHOWN_MS, the cover kept while the system goes down, and gone when the system says no or nothing came
// of it after GIVE_UP_MS (300 ms here).
import GdkPixbuf from 'gi://GdkPixbuf';
import GLib from 'gi://GLib';
import System from 'system';

import {Main, state} from './stand-ins.js';
import {chosenThemeDir, EndCover, GIVE_UP_MS, placePicture, SHOWN_MS, THEME_DIR} from './endcover.js';

const dir = ARGV[0];
let failed = 0;

function check(ok, what) {
    print(`${ok ? 'ok' : 'not ok'} - ${what}`);
    if (!ok)
        failed++;
}

function same(a, b, what) {
    const ok = JSON.stringify(a) === JSON.stringify(b);
    check(ok, ok ? what : `${what}: ${JSON.stringify(a)}, not ${JSON.stringify(b)}`);
}

// ---- the pictures' places: vibeos.script's rule, in logical pixels

const S10E_BOOT = {width: 1080, height: 2280}, POCO_BOOT = {width: 1080, height: 2400};
const PHONE_LOGO = {width: 181, height: 194};
const S5E_BOOT = {width: 2560, height: 1600}, TABLET_LOGO = {width: 281, height: 301};

same(placePicture({x: 0, y: 0, width: 360, height: 760}, 3, S10E_BOOT, PHONE_LOGO),
    {picture: 'boot', x: 0, y: 0, width: 360, height: 760}, 'the S10e upright: boot.png over the panel');
same(placePicture({x: 0, y: 0, width: 360, height: 800}, 3, POCO_BOOT, PHONE_LOGO),
    {picture: 'boot', x: 0, y: 0, width: 360, height: 800},
    'the POCO upright: boot.png, its logo where the bootloader has it (not the middle)');
same(placePicture({x: 0, y: 0, width: 800, height: 360}, 3, POCO_BOOT, PHONE_LOGO),
    {picture: 'logo', x: 1109 / 3, y: 443 / 3, width: 181 / 3, height: 194 / 3},
    'the POCO turned: logo.png in the middle at its own pixels, as Plymouth places it');
same(placePicture({x: 0, y: 0, width: 1280, height: 800}, 2, S5E_BOOT, TABLET_LOGO),
    {picture: 'boot', x: 0, y: 0, width: 1280, height: 800}, 'the Tab S5e in landscape (scale 2): boot.png');
same(placePicture({x: 0, y: 0, width: 800, height: 1280}, 2, S5E_BOOT, TABLET_LOGO),
    {picture: 'logo', x: 659 / 2, y: 1129 / 2, width: 281 / 2, height: 301 / 2}, 'the Tab S5e upright: logo.png');
same(placePicture({x: 360, y: 0, width: 1920, height: 1080}, 1, S10E_BOOT, PHONE_LOGO),
    {picture: 'logo', x: 360 + 869, y: 443, width: 181, height: 194}, 'a TV beside the phone: the logo in its middle');
same(placePicture({x: 0, y: 0, width: 360, height: 760}, 3, null, PHONE_LOGO).picture, 'logo',
    'no boot.png: the logo');
same(placePicture({x: 0, y: 0, width: 800, height: 360}, 3, POCO_BOOT, null), null,
    'no logo.png on a panel boot.png does not fit: black alone');
same(placePicture({x: 0, y: 0, width: 360, height: 760}, 3, null, null), null, 'no theme: black alone');
same(placePicture({x: 0, y: 0, width: 360, height: 760}, 0, S10E_BOOT, PHONE_LOGO).picture, 'logo',
    'no scale known: taken as 1, so the phone\'s boot.png does not fit');
const fractional = placePicture({x: 0, y: 0, width: 1536, height: 864}, 1.25, S10E_BOOT, PHONE_LOGO);
check(Math.abs(fractional.x * 1.25 - Math.round(fractional.x * 1.25)) < 1e-9 &&
    Math.abs(fractional.y * 1.25 - Math.round(fractional.y * 1.25)) < 1e-9,
'at a fractional scale the logo starts on a screen pixel');

// ---- the theme: the one plymouthd.conf names, as plymouthd finds it

const confs = GLib.build_filenamev([dir, 'confs']);
GLib.mkdir_with_parents(confs, 0o755);
const conf = (name, text) => {
    const path = GLib.build_filenamev([confs, name]);
    GLib.file_set_contents(path, text);
    return path;
};
const themes = '/themes';
same(THEME_DIR, '/usr/share/plymouth/themes/vibeos', 'the default: the vibeos theme');
same(chosenThemeDir([conf('vibeos.conf', '[Daemon]\nTheme=vibeos\nDeviceScale=1\n')], themes), '/themes/vibeos',
    'plymouthd.conf names vibeos: its folder');
same(chosenThemeDir([conf('earlier.conf', '[Daemon]\nTheme=earlier\nDeviceScale=1\n')], themes), '/themes/earlier',
    'an earlier release\'s device package, its theme named otherwise: that folder, until the package is upgraded');
same(chosenThemeDir([conf('none.conf', '[Daemon]\nDeviceScale=1\n'), conf('defaults', '[Daemon]\nTheme=spinner\n')],
    themes), '/themes/spinner', 'no Theme= in plymouthd.conf: the system\'s defaults');
same(chosenThemeDir([GLib.build_filenamev([confs, 'missing.conf']), conf('spaced', '[Daemon]\n Theme = bgrt \n')],
    themes), '/themes/bgrt', 'no plymouthd.conf: the defaults, with spaces around the name');
same(chosenThemeDir([GLib.build_filenamev([confs, 'missing.conf'])], themes), THEME_DIR, 'no conf at all: THEME_DIR');

// ---- a power off

function picture(path, width, height) {
    const pixbuf = GdkPixbuf.Pixbuf.new(GdkPixbuf.Colorspace.RGB, true, 8, width, height);
    pixbuf.fill(0x00000000);
    pixbuf.savev(path, 'png', [], []);
}

const theme = GLib.build_filenamev([dir, 'vibeos']);
GLib.mkdir_with_parents(theme, 0o755);
picture(GLib.build_filenamev([theme, 'boot.png']), 1080, 2280);
picture(GLib.build_filenamev([theme, 'logo.png']), 181, 194);
const phone = {index: 0, x: 0, y: 0, width: 360, height: 760, geometry_scale: 3};
const tv = {index: 1, x: 360, y: 0, width: 1920, height: 1080, geometry_scale: 1};

const loop = new GLib.MainLoop(null, false);
const wait = ms => new Promise(resolve => GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
    resolve();
    return GLib.SOURCE_REMOVE;
}));
const now = () => GLib.get_monotonic_time() / 1000;
const stage = global.stage;
const topModal = () => state.modal[state.modal.length - 1] ?? null;

async function powerOff() {
    const {layoutManager} = Main;
    Object.assign(stage, {width: 360, height: 760});
    layoutManager.monitors = [phone];

    // the system says yes: the cover stays
    const cover = new EndCover({themeDir: theme});
    let asked = null, coverWhenAsked = null;
    const t0 = now();
    cover.end(async () => {
        asked = now();
        coverWhenAsked = {showing: cover.showing, last: stage.children[stage.children.length - 1] === cover.actor,
            modal: topModal()?.actor === cover.actor};
    });
    check(cover.showing && stage.children[stage.children.length - 1] === cover.actor,
        'the cover is up at once, the last of the stage\'s children (over uiGroup: everything the shell draws)');
    check(cover.actor.reactive && topModal()?.actor === cover.actor && topModal().params.actionMode === 0,
        'every touch and key goes to it (modal, no action mode)');
    check(cover.actor.overWindows === true, 'no window goes straight to the display over it');
    same([cover.actor.x, cover.actor.y, cover.actor.width, cover.actor.height], [0, 0, 360, 760],
        'it covers the whole stage');
    same(cover.actor.background_color, [0, 0, 0, 1], 'black');
    same(cover.actor.children.map(c => [c.x, c.y, c.width, c.height, c.content.width, c.content.height]),
        [[0, 0, 360, 760, 1080, 2280]], 'boot.png over the panel, pixel for pixel');
    check(asked === null, 'the system is not asked before the cover was on screen');
    await wait(SHOWN_MS + 100);
    check(asked !== null && asked - t0 >= SHOWN_MS - 5, `the system asked after ${SHOWN_MS} ms`);
    same(coverWhenAsked, {showing: true, last: true, modal: true}, '... with the cover up and holding the input');
    check(cover.showing, 'the system said yes: the cover stays');
    // a TV plugged in meanwhile
    layoutManager.monitors = [phone, tv];
    Object.assign(stage, {width: 2280, height: 1080});
    state.monitorsChanged?.();
    same([cover.actor.width, cover.actor.height, cover.actor.children.length], [2280, 1080, 2],
        'monitors changed: the cover covers them all, a picture on each');
    same([cover.actor.children[1].x, cover.actor.children[1].y, cover.actor.children[1].content.width],
        [360 + 869, 443, 181], '... the TV the logo in its middle');
    // a second Restart while it is up asks nothing more
    let again = false;
    cover.end(async () => {
        again = true;
    });
    await wait(GIVE_UP_MS + 100);
    check(!again, 'a second end while the cover is up asks nothing');
    check(!cover.showing && stage.children.length === 0 && state.modal.length === 0 && state.monitorsChanged === null,
        `nothing came of it after ${GIVE_UP_MS} ms: the cover gone, its grab and its handler with it`);

    // the system says no: the shell is back
    layoutManager.monitors = [phone];
    Object.assign(stage, {width: 360, height: 760});
    const refused = new EndCover({themeDir: theme});
    refused.end(async () => {
        throw new Error('Access denied');
    });
    check(refused.showing, 'refused: up first all the same');
    await wait(SHOWN_MS + 100);
    check(!refused.showing && stage.children.length === 0 && state.modal.length === 0,
        'refused: the cover gone and the input back, at once');

    // gone before the system was asked (the extension disabled): it is not asked
    const early = new EndCover({themeDir: theme});
    let earlyAsked = false;
    early.end(async () => {
        earlyAsked = true;
    });
    early.destroy();
    await wait(SHOWN_MS + 100);
    check(!earlyAsked && stage.children.length === 0 && state.modal.length === 0,
        'destroyed before the system was asked: nothing asked, nothing left');

    // a cover that cannot go up: the system is asked all the same, at once
    const addChild = stage.add_child;
    stage.add_child = () => {
        throw new Error('no stage');
    };
    const broken = new EndCover({themeDir: theme});
    let brokenAsked = false;
    broken.end(async () => {
        brokenAsked = true;
    });
    stage.add_child = addChild;
    await wait(10);
    check(brokenAsked && !broken.showing && state.modal.length === 0,
        'a cover that cannot go up: the system asked all the same, nothing left behind');

    // no theme installed: black alone, the rest the same
    const plain = new EndCover({themeDir: GLib.build_filenamev([dir, 'none'])});
    plain.end(async () => {});
    check(plain.showing && plain.actor.children.length === 0, 'no theme: black alone');
    plain.destroy();
}

powerOff().catch(e => {
    logError(e);
    failed++;
}).finally(() => loop.quit());
loop.run();
print(failed ? `${failed} failed` : 'all passed');
System.exit(failed ? 1 : 0);
