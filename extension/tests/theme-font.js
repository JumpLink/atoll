// The shell's text following the font picked in Settings (theme.js, palette.js fonts), on settings of the test's own
// (vibeos.Interface's schema): a font picked comes first in every description the shell makes (font(), fontName() on
// one made before, AndroidText's), with VibeOS Roboto after it and its weight named; the shell's texts on the stage
// take it at once and nothing else's does; the text modules measure themselves is measured again (fonted()) and
// everything is drawn again; a second font replaces the first, a name no font has is the system's font, and "system"
// gives every text back its description to the character. theme-colors.sh runs it.
import GLib from 'gi://GLib';
import Gio from 'gi://Gio';
import System from 'system';

import {stage, Text, DrawingArea} from './gi-St.js';
import * as P from './palette.js';
import {SystemTheme} from './theme.js';

let failed = 0;
function check(ok, what) {
    if (!ok) {
        failed++;
        printerr(`theme-font: FAIL: ${what}`);
    }
}

function settle() {
    const ctx = GLib.MainContext.default();
    for (let i = 0; i < 50; i++) {
        while (ctx.iteration(false))
            ;
        GLib.usleep(2000);
    }
}

const fonts = new Gio.Settings({schema_id: 'vibeos.Interface'});
const SYSTEM = 'Google Sans Flex, VibeOS Roboto';

// made at load, as the modules' constants are, in the system's font
const TITLE = P.font(14, 600);
const BODY = P.font(14, 400, {opsz: 16});
check(TITLE === `${SYSTEM} 14.000px @wght=600,wdth=100,ROND=100,opsz=14`, `the system's description changed: ${TITLE}`);

// the stage: one of the shell's texts, one of GNOME Shell's own, a drawing area
const ours = new Text(TITLE);
const theirs = new Text('Cantarell 11');
const area = new DrawingArea();
stage.add_child(ours);
stage.add_child(area);
area.add_child(theirs);
let measured = 0;
P.fonted(null, () => measured++);

// 1. nothing picked: the system's
const system = new SystemTheme({tool: null});
check(P.fontFamily() === SYSTEM && P.pickedFont() === null, `the system's font is ${P.fontFamily()}`);
check(ours.font_name === TITLE && measured === 0, 'the system font changed something at the start');

// 2. a font picked
let repaints = area.repaints;
fonts.set_string('font', 'DejaVu Serif');
settle();
check(P.pickedFont() === 'DejaVu Serif', `the font picked is ${P.pickedFont()}`);
check(P.fontFamily() === 'DejaVu Serif, VibeOS Roboto', `the families are ${P.fontFamily()}`);
check(ours.font_name === 'DejaVu Serif, VibeOS Roboto Semi-Bold 14.000px @wght=600,wdth=100,ROND=100,opsz=14',
    `the shell's text on the stage is in ${ours.font_name}`);
check(theirs.font_name === 'Cantarell 11', `GNOME Shell's own text changed: ${theirs.font_name}`);
check(measured === 1, `the modules' own text was measured ${measured} times, once expected`);
check(area.repaints > repaints, 'nothing was drawn again');
check(P.fontName(BODY) === 'DejaVu Serif, VibeOS Roboto 14.000px @wght=400,wdth=100,ROND=100,opsz=16',
    `a description made before is ${P.fontName(BODY)}`);
check(P.font(12, 500) === 'DejaVu Serif, VibeOS Roboto Medium 12.000px @wght=500,wdth=100,ROND=100,opsz=12',
    `a description made now is ${P.font(12, 500)}`);
check(P.fontName('Cantarell 11') === 'Cantarell 11', 'fontName changed a description that is not the shell\'s');

// 3. another: it replaces the first, weight and all
fonts.set_string('font', 'Quicksand');
settle();
check(ours.font_name === 'Quicksand, VibeOS Roboto Semi-Bold 14.000px @wght=600,wdth=100,ROND=100,opsz=14',
    `after a second font the text is in ${ours.font_name}`);
check(measured === 2, `measured ${measured} times, 2 expected`);

// 4. a name no font has: the system's
fonts.set_string('font', 'x"; } * { color: red');
settle();
check(P.pickedFont() === null && ours.font_name === TITLE, `a name no font has gave ${ours.font_name}`);

// 5. picked, then the system's again: every text as it was, to the character
fonts.set_string('font', 'Nimbus Sans');
settle();
check(ours.font_name.startsWith('Nimbus Sans, VibeOS Roboto Semi-Bold '), `Nimbus Sans gave ${ours.font_name}`);
fonts.set_string('font', 'system');
settle();
check(ours.font_name === TITLE, `the system's font again gave ${ours.font_name}`);
check(P.fontName(BODY) === BODY, 'a description made before is not the system\'s again');

// 6. a shell that starts with a font picked has it before anything is drawn; and ends in the system's
system.destroy();
fonts.set_string('font', 'P052');
Gio.Settings.sync();
const again = new SystemTheme({tool: null});
check(P.pickedFont() === 'P052', `a shell starting with P052 picked has ${P.pickedFont()}`);
again.destroy();
check(P.pickedFont() === null && P.fontFamily() === SYSTEM, 'the system\'s font did not come back when it ended');

if (failed) {
    printerr(`theme-font: ${failed} failed`);
    System.exit(1);
}
print('theme-font: ok');
