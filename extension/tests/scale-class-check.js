// scale-class-check.js (run by scale-class.sh): units.js's TABLET across Display size steps made while the shell runs.
//
//   phone     a Galaxy S20 FE's panel (1080 x 2400) at 300 %, then 150 % (720 x 1600 logical: 720 dp, a tablet's
//             smallest width), turned, 250 % and 300 % again: TABLET stays the class start() found, the sizes follow
//             each step with a 'changed', and the shade's layout (shadelayout.js) stays a phone's, which is what its
//             quick settings were built for (2026-12-02: the shade took a tablet's layout and threw, and stayed broken)
//   restart   stopped and started again at 150 %: the new class
//   tablet    a Galaxy Tab S5e's panel (1600 x 2560) at 200 %, then made larger (500 dp): still a tablet's layout
//   device    deviceIsTablet() with no monitor manager answers the kept class
import System from 'system';

// the primary monitor, logical px and mutter's scale; units.js reads it as it loads, and on start() and every
// monitors-changed after that
const monitor = {width: 360, height: 800, scale: 3};
globalThis.global = {
    display: {
        get_primary_monitor: () => 0,
        get_monitor_geometry: () => ({x: 0, y: 0, width: monitor.width, height: monitor.height}),
        get_monitor_scale: () => monitor.scale,
    },
    backend: {get_monitor_manager: () => null},
};
const units = await import('./units.js');
const {shadeLayout} = await import('./shadelayout.js');
const {handlerCount, monitorsChanged} = await import('./main.js');
const {geometry, deviceIsTablet} = units;

let failures = 0;
function check(name, ok, detail = '') {
    print(ok ? 'PASS' : 'FAIL', name, ok ? '' : detail);
    if (!ok)
        failures++;
}

let changes = 0;
geometry.connect('changed', () => changes++);

// a Display size step (or a turn): mutter's new logical size and scale, then monitors-changed
function step(width, height, scale) {
    Object.assign(monitor, {width, height, scale});
    monitorsChanged();
}

const BAR = 116;
const now = () => `TABLET ${units.TABLET}, ${units.WIDTH}x${units.HEIGHT}, sw ${units.SMALLEST_WIDTH_DP} dp`;

// ---- phone ----------------------------------------------------------------------------------------------------------

geometry.start();
check('phone: started at 300 %: a phone, 360 dp', units.TABLET === false && units.SMALLEST_WIDTH_DP === 360 &&
    units.WIDTH === 1080 && units.HEIGHT === 2400, now());
check('phone: its shade\'s layout is a phone\'s', shadeLayout(BAR).phone === true);

step(720, 1600, 1.5);
check('phone: 150 %: the new size, a change', units.WIDTH === 2160 && units.HEIGHT === 4800 &&
    units.SMALLEST_WIDTH_DP === 720 && changes === 1, `${now()}, ${changes} changes`);
check('phone: 150 % (720 dp): still a phone', units.TABLET === false, now());
const at150 = shadeLayout(BAR);
check('phone: 150 %: the shade\'s layout is still a phone\'s, across the new width',
    at150.phone === true && at150.width === 2160 && at150.qs.qqsTop === BAR, JSON.stringify(at150.qs));

step(1600, 720, 1.5);
check('phone: 150 %, turned: still a phone, the layout sideways', units.TABLET === false &&
    shadeLayout(BAR).phone === true && shadeLayout(BAR).landscape === true && changes === 2, now());

step(432, 960, 2.5);
check('phone: 250 %: still a phone, 432 dp', units.TABLET === false && units.SMALLEST_WIDTH_DP === 432 &&
    units.WIDTH === 1296 && changes === 3, now());

step(360, 800, 3);
check('phone: 300 % again: a phone, the size it started with', units.TABLET === false && units.WIDTH === 1080 &&
    units.HEIGHT === 2400 && changes === 4 && shadeLayout(BAR).phone === true, now());

step(360, 800, 3);
check('phone: monitors-changed with nothing changed: no change', changes === 4, `${changes} changes`);

// ---- restart --------------------------------------------------------------------------------------------------------

step(720, 1600, 1.5);
geometry.stop();
check('restart: stopped: monitors-changed let go of', handlerCount() === 0, `${handlerCount()} handlers`);
geometry.start();
check('restart: started again at 150 %: the new class, a tablet', units.TABLET === true &&
    shadeLayout(BAR).phone === undefined, now());
step(360, 800, 3);
check('restart: back to 300 %: kept a tablet until the next start', units.TABLET === true, now());
geometry.stop();

// ---- tablet ---------------------------------------------------------------------------------------------------------

step(800, 1280, 2);
geometry.start();
check('tablet: started at 200 %: a tablet, 800 dp', units.TABLET === true && units.SMALLEST_WIDTH_DP === 800, now());
step(500, 800, 3.2);
check('tablet: made larger (500 dp): still a tablet, the tablet\'s layout at the new size',
    units.TABLET === true && units.SMALLEST_WIDTH_DP === 500 && shadeLayout(BAR).phone === undefined &&
    shadeLayout(BAR).width === 1500, now());

// ---- device ---------------------------------------------------------------------------------------------------------

check('device: no monitor manager: deviceIsTablet() is the kept class', deviceIsTablet(global.display, null) === true);
geometry.stop();

print(failures ? `FAILED: ${failures}` : 'ALL PASSED');
System.exit(failures ? 1 : 0);
