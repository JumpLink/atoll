// The quick settings edit mode's grid (tileedit.js): where each tile goes, upright and sideways, and what a drop
// would make of the order. Screen px. Needs no shell (tests/tile-order.sh).
import {placeAt, remove, resolve, sized} from './tileorder.js';

const DP = 3;
const TITLE_GAP = 12 * DP;              // upright: the title's row this far under the status bar's line...
const TITLE_ROW = 56 * DP;              // ... this tall, the title at its start and Reset and Done at its end
export const HINT_ROW = 44 * DP;        // upright: "Hold and drag to rearrange tiles" under it, on up to two lines
export const SECTION_ROW = 56 * DP;     // "Hold and drag to add tiles" over the available tiles...
export const SECTION_LINE = 12 * DP;    // ... under a line this far under the tiles shown
export const NAME_GAP = 6 * DP;         // a small tile's name under it, on up to two lines
const BOTTOM = 24 * DP;                 // over the screen's bottom: the gesture handle's room

// The page's geometry for @layout (shadelayout.js); @look: the tiles' sizes (qs.js: tileH). Upright the columns of
// the quick settings (two large tiles a row, four small), the title's row under the status bar's line and the hint
// under it; sideways the column's (four large, the toggles' eight a row, as round as they are), the title on the
// buttons' line.
export function editGeometry(layout, look) {
    const {qs} = layout;
    if (layout.pages) {
        const cellW = qs.width / qs.perRow;
        return {
            left: qs.left, width: qs.width, gap: qs.gap, height: layout.height,
            titleCY: qs.actionsCY, titleBottom: qs.top - qs.gap, hint: false, top: qs.top,
            largePerRow: qs.large, largeH: look.tileH,
            smallPerRow: qs.perRow, cellW, smallW: qs.toggle, smallH: qs.toggle, smallX: (cellW - qs.toggle) / 2,
            smallRound: true, end: layout.height - BOTTOM,
        };
    }
    const titleTop = layout.header.height + TITLE_GAP;
    const smallW = (qs.width - (qs.smallColumns - 1) * qs.gap) / qs.smallColumns;
    return {
        left: qs.left, width: qs.width, gap: qs.gap, height: layout.height,
        titleCY: titleTop + TITLE_ROW / 2, titleBottom: titleTop + TITLE_ROW, hint: true,
        top: titleTop + TITLE_ROW + HINT_ROW,
        largePerRow: qs.columns, largeH: look.tileH,
        smallPerRow: qs.smallColumns, cellW: smallW + qs.gap, smallW, smallH: look.tileH, smallX: 0,
        smallRound: false, end: layout.height - BOTTOM,
    };
}

// Where each tile goes: @current [[id, 'large' | 'small'], ...] in order, @available [id, ...]; @nameH a small tile's
// name's height. {pos: Map id -> {x, y, w, h, kind ('large', 'small' or 'available')}, sectionY (the shown tiles'
// end), end (the available ones')}, screen px of the scrolled content.
export function placeTiles(g, current, available, nameH) {
    const pos = new Map();
    let y = g.top;
    const large = current.filter(([, kind]) => kind === 'large').map(([id]) => id);
    const small = current.filter(([, kind]) => kind === 'small').map(([id]) => id);
    const largeW = (g.width - (g.largePerRow - 1) * g.gap) / g.largePerRow;
    large.forEach((id, i) => {
        const row = Math.floor(i / g.largePerRow), column = i % g.largePerRow;
        pos.set(id, {x: g.left + column * (largeW + g.gap), y: y + row * (g.largeH + g.gap), w: largeW, h: g.largeH,
            kind: 'large'});
    });
    y += Math.ceil(large.length / g.largePerRow) * (g.largeH + g.gap);
    const cellH = g.smallH + NAME_GAP + nameH + g.gap;
    const grid = (ids, top, kind) => ids.forEach((id, i) => {
        const row = Math.floor(i / g.smallPerRow), column = i % g.smallPerRow;
        pos.set(id, {x: g.left + column * g.cellW + g.smallX, y: top + row * cellH, w: g.smallW, h: g.smallH, kind});
    });
    grid(small, y, 'small');
    y += Math.ceil(small.length / g.smallPerRow) * cellH;
    const sectionY = y;
    y += SECTION_ROW;
    grid(available, y, 'available');
    y += Math.ceil(available.length / g.smallPerRow) * cellH;
    return {pos, sectionY, end: y};
}

// the tiles shown (with their sizes) and the ones available, of those there now
export function arrangement(shown, known, present) {
    const {available} = resolve(shown, known);
    return {current: sized(shown, present), available: available.filter(present)};
}

// The order a drop of tile @id with its centre at (@x, @y) would make, in the page as @shown lays it out: removed
// when the centre is down among the available tiles (past the line over them), else at the slot whose place is
// nearest. @ctx: {g, shown, known, present(id), nameH}.
export function previewOrder({g, shown, known, present, nameH}, id, x, y) {
    const {current, available} = arrangement(shown, known, present);
    if (y > placeTiles(g, current, available, nameH).sectionY + SECTION_LINE)
        return remove(shown, id);
    const count = shown.filter(other => other !== id && present(other)).length;
    let best = null, bestD = Infinity;
    for (let i = 0; i <= count; i++) {
        const order = placeAt(shown, id, i, present);
        const a = arrangement(order, known, present);
        const p = placeTiles(g, a.current, a.available, nameH).pos.get(id);
        const d = (p.x + p.w / 2 - x) ** 2 + (p.y + p.h / 2 - y) ** 2;
        if (d < bestD) {
            bestD = d;
            best = order;
        }
    }
    return best;
}
