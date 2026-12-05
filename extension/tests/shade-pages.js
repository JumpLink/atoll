// A phone's shade turned sideways (shade-pages.sh): its layout's two pages and the swipe between them.
//
//   upright   a phone's upright layout is the column it was: no pages, the same travel, second pull and panel
//   sideways  the S10e's 2280x1080 and the S20 FE's and POCO X3 NFC's 2400x1080: the quick settings' column 82 % of
//             the width and the notifications' 60 %, centred; the pull the height under the status bar, no second
//             one; the stack ends over the pinned buttons, which end over the gesture handle's room
//   cutout    a hole at either end keeps both columns clear of it
//   tablet    a tablet keeps its own layout, sideways too
//   offsets   where each page is while a swipe moves it, either way, from either page
//   release   past halfway or flung the other page settles, else the one shown goes back
//   turn      a turn with the shade open shows what it showed
import System from 'system';

import {shadeLayout} from './shadelayout.js';
import {NOTIFICATIONS_PAGE, pageAfter, pageOffsets, pageTarget, QS_PAGE, turnedState} from './shadepages.js';
import {setScreen} from './units.js';

let failures = 0;
function check(name, got, want) {
    const ok = JSON.stringify(got) === JSON.stringify(want);
    print(ok ? 'PASS' : 'FAIL', name, ok ? '' : `got ${JSON.stringify(got)}, want ${JSON.stringify(want)}`);
    if (!ok)
        failures++;
}

const BAR = 116, LAND_BAR = 84, DP = 3;
const none = {top: 0, right: 0, bottom: 0, left: 0};

// upright, as before the pages
setScreen(1080, 2280);
let l = shadeLayout(BAR, none);
check('upright: no pages', !!l.pages, false);
check('upright: not sideways', l.landscape, false);
check('upright: the pull', l.travel, 2190);
check('upright: the panel under two rows of tiles', l.panel.top, BAR + 2 * 80 * DP - 8 * DP + 24 * DP);
check('upright: the second pull', l.qsTravel, 2280 - l.panel.top);
check('upright: the column', [l.qs.left, l.qs.width], [16 * DP, 1080 - 32 * DP]);
check('upright: the stack\'s footer under the last card', !!l.rows.pinnedFooter, false);

for (const [name, w] of [['S10e', 2280], ['S20 FE, POCO X3 NFC', 2400]]) {
    setScreen(w, 1080);
    l = shadeLayout(LAND_BAR, none);
    check(`${name}: pages`, [l.pages, l.landscape, l.phone], [true, true, true]);
    check(`${name}: the pull, no second`, [l.travel, l.qsTravel], [1080 - LAND_BAR, 0]);
    const qsW = Math.round(w * 0.82), rowsW = Math.round(w * 0.6);
    check(`${name}: the quick settings' column`, [l.qs.left, l.qs.width], [(w - qsW) / 2, qsW]);
    check(`${name}: the notifications' column`, [l.rows.left, l.rows.width], [(w - rowsW) / 2, rowsW]);
    check(`${name}: the clock over the cards`, [l.notifications.left, l.notifications.width],
        [l.rows.left, l.rows.width]);
    check(`${name}: the buttons over the gesture handle's room`,
        l.notifications.footerY + l.notifications.footerH, 1080 - 24 * DP);
    check(`${name}: the stack ends over the buttons`, l.rows.end < l.notifications.footerY, true);
    check(`${name}: the stack's footer pinned`, l.rows.pinnedFooter, true);
    check(`${name}: the cards' clip the whole width`, [l.rows.clipX, l.rows.clipW], [0, w]);
    check(`${name}: the column scrolls to the handle's room`, l.qs.end, 1080 - 24 * DP);
    check(`${name}: four large tiles, eight toggles a row`, [l.qs.large, l.qs.perRow], [4, 8]);
    check(`${name}: power at the column's end, settings before it`,
        [l.qs.powerCX, l.qs.settingsCX], [l.qs.left + qsW - 20 * DP, l.qs.left + qsW - 68 * DP]);
}

// a hole at the left end, or a deep one at the right
setScreen(2280, 1080);
l = shadeLayout(LAND_BAR, {...none, left: 100});
check('cutout: a small hole leaves the column as it is', [l.qs.left, l.qs.width], [205, 1870]);
l = shadeLayout(LAND_BAR, {...none, right: 300});
check('cutout: a deep hole narrows both columns, centred', [l.qs.left, l.qs.width], [348, 2280 - 2 * 348]);
check('cutout: the notifications\' column inside the other', l.rows.width <= l.qs.width, true);

setScreen(2560, 1600, true);
l = shadeLayout(LAND_BAR, none);
check('tablet: sideways, no pages', [!!l.pages, l.landscape], [false, true]);

// a swipe moves the page shown with the finger, the other comes in from the side it leaves
check('offsets: at rest', pageOffsets(QS_PAGE, 0, 1000), {qs: 0, notifications: null});
check('offsets: quick settings swiped left', pageOffsets(QS_PAGE, -0.3, 1000), {qs: -300, notifications: 700});
check('offsets: quick settings swiped right', pageOffsets(QS_PAGE, 0.3, 1000), {qs: 300, notifications: -700});
check('offsets: notifications swiped left', pageOffsets(NOTIFICATIONS_PAGE, -0.25, 1000),
    {qs: 750, notifications: -250});
check('offsets: notifications at rest', pageOffsets(NOTIFICATIONS_PAGE, 0, 1000), {qs: null, notifications: 0});

check('release: past halfway', pageTarget(-0.6, 0, 750), -1);
check('release: short of halfway', pageTarget(0.4, 0, 750), 0);
check('release: flung on', pageTarget(0.2, 800, 750), 1);
check('release: flung back', pageTarget(0.7, -800, 750), 0);
check('release: flung left', pageTarget(-0.1, -2000, 750), -1);
check('release: not moved', pageTarget(0, 3000, 750), 0);
check('release: the other page', [pageAfter(QS_PAGE, -1), pageAfter(NOTIFICATIONS_PAGE, 1)],
    [NOTIFICATIONS_PAGE, QS_PAGE]);
check('release: the same page', pageAfter(NOTIFICATIONS_PAGE, 0), NOTIFICATIONS_PAGE);

check('turn: quick settings page upright is the second pull',
    turnedState({pages: true, page: QS_PAGE, q: 0}, false), {page: QS_PAGE, q: 1});
check('turn: notifications page upright is the first pull',
    turnedState({pages: true, page: NOTIFICATIONS_PAGE, q: 0}, false), {page: QS_PAGE, q: 0});
check('turn: upright to sideways, all the quick settings', turnedState({pages: false, page: QS_PAGE, q: 1}, true),
    {page: QS_PAGE, q: 0});
check('turn: upright to sideways, the first pull', turnedState({pages: false, page: QS_PAGE, q: 0}, true),
    {page: QS_PAGE, q: 0});
check('turn: upright stays upright', turnedState({pages: false, page: QS_PAGE, q: 0.4}, false),
    {page: QS_PAGE, q: 0.4});

if (failures)
    System.exit(1);
