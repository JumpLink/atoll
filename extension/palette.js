// Colours and type of the shell's system UI: the colours it draws with, each a tone of one of the system theme's
// palettes as Android's system UI takes them, and the variable Google Sans Flex its text is set in, or the font
// picked in Settings (below: fonts).
//
// The colours follow the theme (Settings' Wallpaper and style: vibeos.Theme) and Accessibility's High contrast as they
// change, in place: every array below stays the same object and takes the new values (setThemeTones, setHighContrast),
// so a module that took one at load (qs.js PHONE_TILE = SurfaceEffect[1]) or keeps one (a VectorIcon, an AndroidText)
// draws with the new colour when it is drawn again. A colour baked into an actor when it was made (a style string, a
// Clutter colour) is set again by the function the module gave themed(): theme.js runs them all, then has everything
// drawn again (colorsChanged).
import Cogl from 'gi://Cogl';

import {sp} from './units.js';

// [r, g, b] 0..255, the dark scheme's: the values here are the default seed's (vibeos.Theme seed 0x007c88), until the
// theme's are known
export const Color = {
    primary: [156, 207, 215],               // sliders, active tiles, actions
    onPrimary: [13, 71, 77],
    primaryContainer: [20, 75, 82],         // the PIN pad's key pressed
    surface: [10, 15, 16],                  // the volume pill
    surfaceContainerLow: [15, 20, 21],      // the power menu's panel
    surfaceContainer: [21, 25, 26],         // a heads-up's card
    surfaceContainerHigh: [22, 32, 34],
    surfaceContainerHighest: [30, 39, 41],  // the inactive volume track
    onSurface: [221, 231, 233],             // all notification text
    onSurfaceVariant: [190, 200, 202],
    tertiary: [168, 202, 237],
    accent1_100: [184, 235, 243],
    accent1_800: [0, 54, 60],               // the shade's tint
    neutral1_500_l4: [10, 15, 16],          // a near-black neutral, under the shade's tint
    neutral1_500_l6: [15, 20, 21],          // ... a shade lighter: the cards and inactive tiles
    notificationScrim: [2, 28, 31],         // behind the notification stack
    notificationPill: [42, 52, 54],         // a notification's expand pill, pre-blended onto the card
    notificationGlyph: [15, 25, 27],        // a notification circle's glyph, punched out in the card's colour
    lockPill: [17, 27, 29],                 // the lock screen's pills (the unlock hint, the shortcuts)
    recentsChip: [34, 44, 45],              // a recents card's app chip and its menu
    recentsButton: [31, 41, 42],            // recents' Clear all and Select
    white: [255, 255, 255],
    black: [0, 0, 0],
    // the battery's fill by its charge, saturated mid-tones that read on the dark bar and over a light app
    batteryGood: [0x18, 0xcc, 0x47],        // above 50 %: Android's charging green
    batteryMedium: [0xf5, 0xb8, 0x00],      // 30 to 50 %
    batteryLow: [0xff, 0x7a, 0x00],         // 15 to 29 %
    batteryCritical: [0xff, 0x0e, 0x01],    // below 15 %: Android's battery error red
};

// translucent fills drawn over the blurred shade
export const SurfaceEffect = {
    0: [Color.accent1_800, 0.50],
    1: [Color.neutral1_500_l6, 0.54],
    2: [Color.accent1_100, 0.15],
    3: [Color.accent1_100, 0.10],
};

export function rgba(c, a = 1) {
    return `rgba(${c[0]}, ${c[1]}, ${c[2]}, ${a})`;
}

export function cogl(c, a = 1) {
    return new Cogl.Color({red: c[0], green: c[1], blue: c[2], alpha: Math.round(a * 255)});
}

export function setSource(cr, c, a = 1) {
    cr.setSourceRGBA(c[0] / 255, c[1] / 255, c[2] / 255, a);
}

// a over b, both [rgb, alpha]: the opaque-equivalent colour and the combined alpha
export function over([ca, aa], [cb, ab]) {
    const a = aa + ab * (1 - aa);
    if (a === 0)
        return [[0, 0, 0], 0];
    return [ca.map((v, i) => (v * aa + cb[i] * ab * (1 - aa)) / a), a];
}

export function mix(a, b, t) {
    return a.map((v, i) => v + (b[i] - v) * t);
}

// A tablet's shade: an opaque scrim under the quick settings, their tiles (a two-target tile's icon square when off,
// a tile that is unavailable) and the notification cards
export const TabletShade = {
    scrim: [25, 50, 53],
    tile: [11, 37, 41],
    tileTarget: [40, 64, 68],
    unavailable: [21, 46, 49],
    card: Color.surfaceContainer,
};

// A tablet's taskbar: the stashed handle, the pill's fill and outline, its dividers and the all-apps glyph
export const TabletTaskbar = {
    handleLight: [255, 255, 255, 0.92],     // the handle over a dark app
    handleDark: [0, 0, 0, 0.6],             // over a light one
    fill: [15, 20, 21],
    outline: [50, 60, 61],
    divider: [138, 148, 150],
    glyph: [190, 200, 202],
};

// The back gesture's panel and its arrow (backpanel.js)
export const BackGesture = {
    background: [38, 62, 66],
    arrow: [168, 194, 198],
};

// The shade panel (behind the scrim): three translucent layers flattened into one colour and alpha
const shadePanel = () => over([Color.accent1_800, 0.32], over([Color.neutral1_500_l4, 0.32], [[64, 64, 64], 0.40]));
export const SHADE_PANEL = shadePanel();

// Where each colour comes from: [palette, tone] of the theme's dark palettes (vibeos.Theme dark-tones, which
// vibeos-theme --apply stores), as Android's system UI takes its colours from the palettes: system_accent1_200 is
// accent1 at tone 80, "system_neutral1_500 at lStar 4" neutral1 at tone 4. A fractional tone lies between two whole
// ones. The colours not listed (white, black, the battery's, the taskbar's handle) are not the theme's.
export const TONES = {
    Color: {
        primary: ['accent1', 80],
        onPrimary: ['accent1', 27],
        primaryContainer: ['accent1', 29],
        surface: ['neutral1', 4],
        surfaceContainerLow: ['neutral1', 6],
        surfaceContainer: ['neutral1', 8.7],
        surfaceContainerHigh: ['neutral2', 11.6],
        surfaceContainerHighest: ['neutral2', 15],
        onSurface: ['neutral2', 91],
        onSurfaceVariant: ['neutral2', 80],
        tertiary: ['accent3', 80],
        accent1_100: ['accent1', 90],
        accent1_800: ['accent1', 20],
        neutral1_500_l4: ['neutral1', 4],
        neutral1_500_l6: ['neutral1', 6],
        notificationScrim: ['accent2', 8.3],
        notificationPill: ['neutral2', 20.9],
        notificationGlyph: ['neutral2', 7.9],
        lockPill: ['neutral2', 9.1],
        recentsChip: ['neutral2', 17],
        recentsButton: ['neutral2', 15.6],
    },
    TabletShade: {
        scrim: ['accent2', 18.9],
        tile: ['accent2', 13.1],
        tileTarget: ['accent2', 25.6],
        unavailable: ['accent2', 17.2],
    },
    TabletTaskbar: {
        fill: ['neutral1', 5.9],
        outline: ['neutral2', 24.3],
        divider: ['neutral2', 60.5],
        glyph: ['neutral2', 80],
    },
    BackGesture: {
        background: ['accent2', 24.5],
        arrow: ['accent2', 76.6],
    },
};

// High contrast (Accessibility: org.gnome.desktop.a11y.interface high-contrast, followed by contrast.js): the same
// roles with the text at full strength, the surfaces under it black or nearly, the tracks and the primary colour
// lighter, and the translucent fills over the blurred shade nearly opaque, so that text and icons stand out from
// whatever is behind them. Tone 0 is black and 100 white in every palette.
export const HIGH_CONTRAST_TONES = {
    primary: ['accent1', 91.4],
    onPrimary: ['accent1', 13],
    surface: ['neutral1', 0],
    surfaceContainerLow: ['neutral1', 0],
    surfaceContainer: ['neutral1', 2.1],
    surfaceContainerHigh: ['neutral1', 3.5],
    surfaceContainerHighest: ['neutral2', 40.6],
    onSurface: ['neutral1', 100],
    onSurfaceVariant: ['neutral1', 96.3],
    neutral1_500_l4: ['neutral1', 0],
    neutral1_500_l6: ['neutral1', 1.8],
    notificationScrim: ['neutral1', 0],
};
// ... and, until the theme's are known, the default seed's
const HIGH_CONTRAST = {
    primary: [188, 239, 247],
    onPrimary: [0, 38, 43],
    surface: [0, 0, 0],
    surfaceContainerLow: [0, 0, 0],
    surfaceContainer: [4, 8, 9],
    surfaceContainerHigh: [9, 14, 15],
    surfaceContainerHighest: [87, 98, 99],
    onSurface: [255, 255, 255],
    onSurfaceVariant: [241, 245, 246],
    neutral1_500_l4: [0, 0, 0],
    neutral1_500_l6: [4, 7, 8],
    notificationScrim: [0, 0, 0],
};
const HIGH_CONTRAST_EFFECT = {0: 0.88, 1: 0.92, 2: 0.30, 3: 0.24};

const GROUPS = {Color, TabletShade, TabletTaskbar, BackGesture};
const copy = group => Object.fromEntries(Object.entries(group).map(([k, c]) => [k, [...c]]));
// the default seed's, as above
const DEFAULT = Object.fromEntries(Object.entries(GROUPS).map(([name, group]) => [name, copy(group)]));
const normalEffect = Object.fromEntries(Object.entries(SurfaceEffect).map(([k, [, a]]) => [k, a]));
const PALETTES = ['accent1', 'accent2', 'accent3', 'neutral1', 'neutral2', 'error'];
let highContrast = false;
let tones = null;               // the theme's dark palettes by tone, null for the default seed's colours

// [r, g, b] of a tone of `palettes` ({accent1: [101 0xAARRGGBB by tone], ...}): between two whole tones, the two mixed
export function toneColor(palettes, [palette, tone]) {
    const ramp = palettes[palette];
    const lo = Math.floor(tone), hi = Math.ceil(tone), t = tone - lo;
    const rgb = v => [(v >>> 16) & 255, (v >>> 8) & 255, v & 255];
    const a = rgb(ramp[lo]), b = rgb(ramp[hi]);
    return a.map((v, i) => Math.round(v + (b[i] - v) * t));
}

// every colour as the theme and High contrast have it now
function refresh() {
    const own = new Set(Object.values(Color));
    for (const [name, group] of Object.entries(GROUPS)) {
        for (const [key, rgb] of Object.entries(group)) {
            // a group's entry that is one of Color's (TabletShade.card) is set as Color's
            if (name !== 'Color' && own.has(rgb))
                continue;
            const hc = name === 'Color' && highContrast && key in HIGH_CONTRAST_TONES;
            let value;
            if (tones && (hc || TONES[name]?.[key]))
                value = toneColor(tones, hc ? HIGH_CONTRAST_TONES[key] : TONES[name][key]);
            else
                value = hc ? HIGH_CONTRAST[key] : DEFAULT[name][key];
            rgb.splice(0, 3, ...value.slice(0, 3));
        }
    }
    for (const key of Object.keys(SurfaceEffect))
        SurfaceEffect[key][1] = highContrast ? HIGH_CONTRAST_EFFECT[key] : normalEffect[key];
    const [rgb, a] = shadePanel();
    SHADE_PANEL[0].splice(0, 3, ...rgb);
    SHADE_PANEL[1] = a;
}

// the theme's palettes, as vibeos.Theme dark-tones holds them ({name: [101 colours]}), or null (or a value without
// every palette at every tone: a theme stored before it had them) for the default seed's colours; true when they
// changed
export function setThemeTones(palettes) {
    const valid = palettes && PALETTES.every(p => palettes[p]?.length === 101);
    const next = valid ? Object.fromEntries(PALETTES.map(p => [p, [...palettes[p]]])) : null;
    if (JSON.stringify(next) === JSON.stringify(tones))
        return false;
    tones = next;
    refresh();
    return true;
}

export function isHighContrast() {
    return highContrast;
}

// true when it changed
export function setHighContrast(on) {
    on = !!on;
    if (on === highContrast)
        return false;
    highContrast = on;
    refresh();
    return true;
}

// ---- colours baked into actors

const themedFns = new Set();

// fn() now (unless `now` is false: the module sets them itself first), and again whenever the colours change
// (colorsChanged in theme.js), for as long as `actor` lives: the colours an actor took when it was made (a style
// string, a Clutter colour) set again. `actor` null: for as long as the shell runs. Returns fn.
export function themed(actor, fn, now = true) {
    if (now)
        fn();
    themedFns.add(fn);
    actor?.connect('destroy', () => themedFns.delete(fn));
    return fn;
}

// `actor`'s style from styleOf () (a style with palette colours in it), now and as the colours change
export function themedStyle(actor, styleOf) {
    return themed(actor, () => (actor.style = styleOf()));
}

// every themed() function, after the colours changed (theme.js, contrast.js)
export function runThemed() {
    for (const fn of [...themedFns]) {
        try {
            fn();
        } catch (e) {
            logError(e, 'vibeos: a colour set again');
        }
    }
}

// how many there are, for the tests
export function themedCount() {
    return themedFns.size;
}

// ---- fonts
//
// The system's: Google Sans Flex, and for the letters it has none of (Cyrillic) VibeOS Roboto, as Android's system UI
// falls back to Roboto. The font picked in Settings' Wallpaper and style (vibeos.Interface font: theme.js follows it)
// comes first instead, with VibeOS Roboto for the letters it lacks. The variable axes stay: a variable font takes them,
// and the weight is named too, for a font of separate weights (most have Regular and Bold only).
//
// A description made with font() has the font of the moment; fontName() gives one made earlier (a module's constant)
// the font of now. When the font changes, theme.js gives every Clutter.Text on the stage that is in one of these
// families the new one (refont) and runs every fonted() function: text measured or laid out by a module itself.
const SYSTEM_FAMILY = 'Google Sans Flex, VibeOS Roboto';
let family = SYSTEM_FAMILY;
let picked = null;
// every family list the shell's text has been in: a description in one of them is the shell's own
const families = new Set([SYSTEM_FAMILY]);
const fontedFns = new Set();

// Pango's weight names (400 has none: Regular), for a description with the font picked
const WEIGHTS = [[100, 'Thin'], [200, 'Ultra-Light'], [300, 'Light'], [400, ''], [500, 'Medium'], [600, 'Semi-Bold'],
    [700, 'Bold'], [800, 'Ultra-Bold'], [900, 'Heavy'], [1000, 'Ultra-Heavy']];

function weightWord(wght) {
    let best = WEIGHTS[0];
    for (const w of WEIGHTS) {
        if (Math.abs(w[0] - wght) <= Math.abs(best[0] - wght))
            best = w;
    }
    return best[1] ? ` ${best[1]}` : '';
}

// the families text is set in now, a Pango family list
export function fontFamily() {
    return family;
}

// the font picked, null for the system's
export function pickedFont() {
    return picked;
}

// the font picked in Settings (a family's name), null for the system's: true when that changed
export function setFontFamily(name) {
    name = name || null;
    if (name === picked)
        return false;
    picked = name;
    family = name ? `${name}, VibeOS Roboto` : SYSTEM_FAMILY;
    families.add(family);
    return true;
}

// A Pango font description for a Clutter.Text: size in sp, the variable axes set for rounded terminals
export function font(sizeSp, wght, {wdth = 100, rond = 100, opsz = sizeSp} = {}) {
    return `${family}${picked ? weightWord(wght) : ''} ${sp(sizeSp).toFixed(3)}px ` +
        `@wght=${wght},wdth=${wdth},ROND=${rond},opsz=${opsz}`;
}

// A description `name` that is the shell's own (made by font(), in a font of before) in the font of now; anything else
// as it is
export function fontName(name) {
    if (!name)
        return name;
    let rest = null;
    for (const f of families) {
        if (name.startsWith(`${f} `) && (rest === null || f.length > name.length - rest.length - 1))
            rest = name.slice(f.length + 1);
    }
    if (rest === null)
        return name;
    // its weight word (a font picked before), then the size and the axes
    const word = WEIGHTS.find(([, w]) => w && rest.startsWith(`${w} `));
    if (word)
        rest = rest.slice(word[1].length + 1);
    const wght = Number(/@wght=(\d+(?:\.\d+)?)/.exec(rest)?.[1] ?? 400);
    return `${family}${picked ? weightWord(wght) : ''} ${rest}`;
}

// fn() whenever the font changes, for as long as `actor` lives (null: as long as the shell runs): text a module
// measured or laid out itself, in fontFamily()
export function fonted(actor, fn) {
    fontedFns.add(fn);
    actor?.connect('destroy', () => fontedFns.delete(fn));
    return fn;
}

// every fonted() function, after the font changed (theme.js)
export function runFonted() {
    for (const fn of [...fontedFns]) {
        try {
            fn();
        } catch (e) {
            logError(e, 'vibeos: text set again in the font');
        }
    }
}

// The type scale of the shell's text roles: [size (sp(), units of 3 screen px), weight, variable axes]
export const Type = {
    labelLarge: [14, 500],
    labelLargeEmphasized: [14, 700, {opsz: 16}],
    labelMedium: [12, 500],
    labelSmallEmphasized: [11, 600],
    bodySmall: [12, 400],
    bodyMedium: [14, 400],
    bodyMediumEmphasized: [14, 500],
    titleSmallEmphasized: [14, 600],
    titleMediumEmphasized: [16, 600],
    displaySmallEmphasized: [36, 500],
};
